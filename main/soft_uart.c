/*
 * soft_uart.c — implementação da UART 8N1 por software.
 *
 * Trama 8N1 a 9600 bps (1 bit ~= 104 us):
 *
 *   idle ──┐ start ┌─ b0 ─ b1 ─ ... ─ b7 ─┐ stop ┌── idle
 *      1   └───0───┘     (LSB first)      └──1───┘
 *
 * O busy-wait entre os bits usa esp_rom_delay_us(); vTaskDelay não serve
 * aqui porque sua resolução é a do tick (10 ms) e destruiria o timing.
 */
#include "soft_uart.h"

#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

/* O barramento é um recurso compartilhado: as tasks dos dois cores podem
 * dirigir a mesma linha. O mutex (com herança de prioridade) garante um
 * único transmissor por vez, evitando colisão de tramas. */
static SemaphoreHandle_t s_bus_mutex;

/* Spinlocks usados apenas para mascarar interrupções no core local durante
 * uma trama (~1 ms), para que tick/ISRs não distorçam o timing dos bits.
 * São propositalmente separados: com um spinlock único, o RX no Core 1
 * ficaria preso esperando o TX do Core 0 e perderia a trama em trânsito. */
static portMUX_TYPE s_tx_spinlock = portMUX_INITIALIZER_UNLOCKED;
static portMUX_TYPE s_rx_spinlock = portMUX_INITIALIZER_UNLOCKED;

void soft_uart_init(gpio_num_t pin)
{
    if (s_bus_mutex == NULL) {
        s_bus_mutex = xSemaphoreCreateMutex();
        configASSERT(s_bus_mutex != NULL);
    }

    /* Linha solta (nível 1) antes de habilitar a saída, para não dar um
     * pulso de 0 espúrio no barramento durante a configuração. */
    gpio_set_level(pin, 1);

    gpio_config_t cfg = {
        .pin_bit_mask = BIT64(pin),
        .mode = GPIO_MODE_INPUT_OUTPUT_OD, /* open-drain com leitura da linha */
        .pull_up_en = GPIO_PULLUP_DISABLE, /* pull-up é o resistor externo de 47k */
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&cfg));
}

void soft_uart_send_byte(gpio_num_t pin, uint8_t data)
{
    xSemaphoreTake(s_bus_mutex, portMAX_DELAY);
    portENTER_CRITICAL(&s_tx_spinlock);

    gpio_set_level(pin, 0); /* start bit */
    esp_rom_delay_us(SOFT_UART_BIT_US);

    for (int i = 0; i < 8; i++) { /* 8 bits de dados, LSB first */
        gpio_set_level(pin, (data >> i) & 1);
        esp_rom_delay_us(SOFT_UART_BIT_US);
    }

    gpio_set_level(pin, 1); /* stop bit (linha volta a idle) */
    esp_rom_delay_us(SOFT_UART_BIT_US);

    portEXIT_CRITICAL(&s_tx_spinlock);
    xSemaphoreGive(s_bus_mutex);
}

bool soft_uart_receive_byte(gpio_num_t pin, uint8_t *data, int32_t timeout_ms)
{
    int64_t deadline_us = (timeout_ms < 0)
                              ? INT64_MAX
                              : esp_timer_get_time() + (int64_t)timeout_ms * 1000;

    /* Busy-wait pela borda de descida do start bit. Fica fora da seção
     * crítica: a espera pode ser longa e não pode bloquear interrupções. */
    while (gpio_get_level(pin) != 0) {
        if (esp_timer_get_time() > deadline_us) {
            return false;
        }
    }

    portENTER_CRITICAL(&s_rx_spinlock);

    /* 1,5 período após a borda do start bit = centro do primeiro bit de
     * dados; daí em diante amostra-se sempre no centro de cada bit. */
    esp_rom_delay_us(SOFT_UART_BIT_US + SOFT_UART_BIT_US / 2);

    uint8_t byte = 0;
    for (int i = 0; i < 8; i++) { /* 8 bits de dados, LSB first */
        byte |= (uint8_t)gpio_get_level(pin) << i;
        esp_rom_delay_us(SOFT_UART_BIT_US);
    }

    bool stop_ok = (gpio_get_level(pin) == 1); /* centro do stop bit */

    portEXIT_CRITICAL(&s_rx_spinlock);

    if (!stop_ok) {
        return false; /* framing error: descarta a trama */
    }
    *data = byte;
    return true;
}
