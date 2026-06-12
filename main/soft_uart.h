/*
 * soft_uart.h — UART 8N1 por software (bit-bang) sobre GPIO open-drain.
 *
 * O periférico UART do ESP32-S3 não é utilizado: os níveis lógicos são
 * gerados/lidos diretamente no pino, bit a bit, com busy-wait para manter
 * o timing de 9600 bps.
 *
 * Hardware esperado: os pinos ligados entre si (loopback) e um resistor de
 * pull-up externo de 47 kΩ entre a linha e 3V3. Em open-drain o pino só
 * drena para GND (nível 0); o nível 1 é dado pelo pull-up externo.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "driver/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SOFT_UART_BAUD_RATE 9600
#define SOFT_UART_BIT_US    (1000000 / SOFT_UART_BAUD_RATE) /* ~104 us por bit */

/* Configura o pino como open-drain (sem pull-up/pull-down interno) e deixa a
 * linha solta (nível 1). Cria o mutex do barramento na primeira chamada. */
void soft_uart_init(gpio_num_t pin);

/* Transmite um byte no formato 8N1 (start + 8 bits LSB first + stop).
 * Bloqueia no mutex do barramento até ter acesso exclusivo à linha. */
void soft_uart_send_byte(gpio_num_t pin, uint8_t data);

/* Aguarda e recebe um byte 8N1 pelo pino. timeout_ms < 0 = espera infinita.
 * Retorna false em timeout ou framing error (stop bit inválido). */
bool soft_uart_receive_byte(gpio_num_t pin, uint8_t *data, int32_t timeout_ms);

#ifdef __cplusplus
}
#endif
