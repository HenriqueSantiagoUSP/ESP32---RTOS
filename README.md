# UART 8N1 por Software no ESP32-S3 (FreeRTOS)

Entrega da disciplina **0323220 — Projeto Integrativo 2** (Prof. Dr. Wesley Beccaro, EPUSP).
O enunciado e o conteúdo da aula estão em [`ESP32 - RTOS.pdf`](ESP32%20-%20RTOS.pdf).

## A tarefa

> Implementar uma comunicação serial **UART 8N1 inteiramente por software**, sem usar o
> periférico UART do ESP32-S3. Dois pinos GPIO são controlados diretamente, bit a bit,
> usando **busy-wait** para manter o timing de **9600 bps**.

**Fase 1 — TX e RX em cores separados (protocolo ping-pong):**

1. A task **TX (Core 0)** transmite o caractere `'a'` a cada 1000 ms.
2. A task **RX (Core 1)** aguarda, recebe e imprime o caractere no monitor serial.
3. Ao receber `'a'`, o Core 1 responde `'A'` pelo mesmo barramento.
4. O Core 0 recebe o `'A'` e imprime no monitor serial.

## Hardware

| Item | Função |
|------|--------|
| 1 placa ESP32-S3 | roda as duas tasks, uma em cada core |
| 1 jumper entre **GPIO4** e **GPIO5** | loopback na mesma placa |
| 1 resistor de **47 kΩ** entre a linha e **3V3** | pull-up externo do barramento |

Os dois pinos são configurados como **open-drain** (`GPIO_MODE_INPUT_OUTPUT_OD`), **sem
pull-up/pull-down interno**. Em open-drain o pino só consegue drenar a linha para GND
(nível 0); o nível 1 ocorre quando o pino fica em alta impedância e o resistor externo puxa a
linha para 3V3. Isso evita curto-circuito entre os pinos (que ocorreria em push-pull) e forma
um barramento *wired-AND*, como em I²C/CAN.

Os pinos são `#define`s no topo de [`main/main.c`](main/main.c) (`PIN_UART_CORE0` e
`PIN_UART_CORE1`) — basta alterá-los se a montagem usar outros GPIOs.

## Estrutura do repositório

```
├── CMakeLists.txt          # projeto ESP-IDF (target: esp32s3)
├── ESP32 - RTOS.pdf        # slides da aula + enunciado da tarefa
├── sdkconfig               # configuração do ESP-IDF (FreeRTOS dual-core, tick 100 Hz)
└── main/
    ├── CMakeLists.txt      # registra os fontes do componente main
    ├── soft_uart.h         # API do driver UART por software
    ├── soft_uart.c         # implementação do driver (bit-bang 8N1)
    └── main.c              # aplicação: tasks TX/RX pinadas nos cores + protocolo
```

## Como funciona

### A trama 8N1 (driver `soft_uart`)

```
 idle ──┐ start ┌─ b0 ─ b1 ─ b2 ─ b3 ─ b4 ─ b5 ─ b6 ─ b7 ─┐ stop ┌── idle
    1   └───0───┘              (LSB first)                 └──1───┘
```

- A 9600 bps cada bit dura `1 000 000 / 9600 ≈ 104 µs`.
- O intervalo entre os bits é mantido por **busy-wait** com `esp_rom_delay_us()`.
  `vTaskDelay` não serve aqui: sua resolução é a do tick do FreeRTOS (10 ms) e destruiria o
  timing da trama.
- **TX**: derruba a linha (start bit), escreve os 8 bits de dados LSB first e solta a linha
  (stop bit), cada um com 104 µs.
- **RX**: faz polling da linha até a borda de descida do start bit; espera 1,5 período (centro
  do primeiro bit de dados) e amostra os 8 bits sempre no **centro** de cada bit; por fim
  valida o stop bit (framing error se a linha não estiver em 1).

### Conceitos de RTOS utilizados

- **Tasks com afinidade de core** — `xTaskCreatePinnedToCore()` fixa `task_tx_core0` no
  Core 0 e `task_rx_core1` no Core 1, como pede o enunciado.
- **Mutex protegendo recurso compartilhado** — a linha serial é um recurso que as duas
  tasks (em cores diferentes) podem dirigir. Um mutex do FreeRTOS
  (`xSemaphoreCreateMutex`, com herança de prioridade) garante um único transmissor por
  vez, evitando colisão de tramas.
- **Seções críticas** — durante a transmissão/recepção de uma trama (~1 ms),
  `portENTER_CRITICAL()` mascara as interrupções do core local para que o tick e outras
  ISRs não distorçam o timing dos bits. TX e RX usam *spinlocks separados* de propósito:
  com um único spinlock, o RX do Core 1 ficaria preso esperando o TX do Core 0 terminar e
  perderia exatamente a trama que está chegando.
- **Task Watchdog** — o busy-wait pelo start bit monopoliza o Core 1, então a idle task de
  lá nunca executa; ela é removida do Task WDT (`esp_task_wdt_delete`) para não disparar
  timeout a cada 5 s.
- **Bloqueio sem desperdício de CPU** — fora da trama, a task TX dorme com
  `vTaskDelay(pdMS_TO_TICKS(1000))`, liberando o Core 0 para outras tasks.

## Como compilar e gravar

Pré-requisito: **ESP-IDF v6.0.1** (instalado em `C:\esp\v6.0.1\esp-idf`).

```powershell
# Ativar o ambiente (PowerShell)
& "$env:USERPROFILE\.espressif\python_env\idf6.0_py3.14_env\Scripts\Activate.ps1"
& 'C:\esp\v6.0.1\esp-idf\export.ps1'

# Compilar, gravar e abrir o monitor serial (ajuste a porta COM)
idf.py build
idf.py -p COMx flash monitor
```

## Saída esperada

Com o jumper e o pull-up montados, o monitor serial mostra a cada 1 s:

```
I (...) TX0: enviado 'a' (Core 0)
I (...) RX1: recebido 'a' (Core 1)
I (...) RX1: resposta 'A' enviada
I (...) TX0: resposta recebida 'A'
```

Sem o loopback (jumper/resistor ausentes), o Core 0 avisa:

```
W (...) TX0: sem resposta em 100 ms (verifique o loopback)
```

## Referência

- ESPRESSIF. *ESP-IDF Programming Guide (ESP32-S3)*.
  <https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/index.html>
