/*
 * UART 8N1 por software a 9600 bps — Fase 1: TX e RX em cores separados.
 *
 * Protocolo ping-pong sobre um barramento open-drain compartilhado:
 *   - Task TX (Core 0): transmite 'a' a cada 1000 ms e escuta a resposta.
 *   - Task RX (Core 1): aguarda, recebe, imprime e responde 'A' pela linha.
 *   - O Core 0 recebe o 'A' e imprime no monitor serial.
 *
 * Montagem: jumper entre PIN_UART_CORE0 e PIN_UART_CORE1 e um resistor de
 * 47 kΩ entre a linha e 3V3 (pull-up externo).
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_task_wdt.h"

#include "soft_uart.h"

/* Pinos do barramento — ajustar conforme a montagem na placa. */
#define PIN_UART_CORE0      GPIO_NUM_4 /* dirigido/lido pela task do Core 0 */
#define PIN_UART_CORE1      GPIO_NUM_5 /* dirigido/lido pela task do Core 1 */

#define TASK_STACK_BYTES    4096
#define TASK_PRIORITY       10
#define PERIODO_TX_MS       1000
#define TIMEOUT_RESPOSTA_MS 100

static const char *TAG_TX0 = "TX0";
static const char *TAG_RX1 = "RX1";

/* Core 0: envia 'a' a cada 1 s e aguarda a resposta 'A' pelo barramento. */
static void task_tx_core0(void *pvParameters)
{
    /* Garante que a task RX do Core 1 já esteja escutando a linha antes da
     * primeira trama, para não perder o primeiro 'a'. */
    vTaskDelay(pdMS_TO_TICKS(100));

    while (1) {
        soft_uart_send_byte(PIN_UART_CORE0, 'a');
        ESP_LOGI(TAG_TX0, "enviado 'a' (Core %d)", xPortGetCoreID());

        uint8_t resposta;
        if (soft_uart_receive_byte(PIN_UART_CORE0, &resposta, TIMEOUT_RESPOSTA_MS)) {
            ESP_LOGI(TAG_TX0, "resposta recebida '%c'", resposta);
        } else {
            ESP_LOGW(TAG_TX0, "sem resposta em %d ms (verifique o loopback)",
                     TIMEOUT_RESPOSTA_MS);
        }

        vTaskDelay(pdMS_TO_TICKS(PERIODO_TX_MS));
    }
}

/* Core 1: escuta o barramento; ao receber 'a', responde 'A' pela linha. */
static void task_rx_core1(void *pvParameters)
{
    while (1) {
        uint8_t recebido;
        if (!soft_uart_receive_byte(PIN_UART_CORE1, &recebido, -1)) {
            continue; /* framing error: descarta e volta a escutar */
        }
        ESP_LOGI(TAG_RX1, "recebido '%c' (Core %d)", recebido, xPortGetCoreID());

        if (recebido == 'a') {
            soft_uart_send_byte(PIN_UART_CORE1, 'A');
            ESP_LOGI(TAG_RX1, "resposta 'A' enviada");
        }
    }
}

void app_main(void)
{
    soft_uart_init(PIN_UART_CORE0);
    soft_uart_init(PIN_UART_CORE1);

    /* O busy-wait pelo start bit monopoliza o Core 1 e a idle task de lá
     * nunca roda; retirá-la do Task WDT evita o timeout a cada 5 s. */
    ESP_ERROR_CHECK(esp_task_wdt_delete(xTaskGetIdleTaskHandleForCore(1)));

    BaseType_t ok;
    ok = xTaskCreatePinnedToCore(task_tx_core0, "task_tx_core0",
                                 TASK_STACK_BYTES, NULL, TASK_PRIORITY, NULL, 0);
    configASSERT(ok == pdPASS);

    ok = xTaskCreatePinnedToCore(task_rx_core1, "task_rx_core1",
                                 TASK_STACK_BYTES, NULL, TASK_PRIORITY, NULL, 1);
    configASSERT(ok == pdPASS);
}
