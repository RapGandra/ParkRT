/*
 * ParkRT - Versao Oficial com FreeRTOS (Intel Galileo Gen 2 / Quark X1000)
 *
 * Arquitetura da Tabela 2 da proposta:
 *   - TaskEntrada  (prior. 4): esporadica, acordada por semaforo binario a partir
 *                              da ISR de tick de 1 ms ao detectar borda no sensor IR (D2).
 *                              Copia o estado sob mutex (heranca de prioridade), reserva
 *                              vaga livre, aciona LED onboard (D13) e acorda TaskPainel.
 *   - TaskSensores (prior. 3): periodica 300 ms (vTaskDelayUntil), le Vaga 1 e Vaga 2
 *                              (timeout 30 ms cada, pausa 15 ms entre sensores), aplica
 *                              filtro N=3, atualiza estado sob mutex e envia pela fila.
 *   - TaskPainel   (prior. 2): bloqueada na fila de mudancas (timeout 500 ms), atualiza
 *                              os 4 LEDs das vagas e o LCD 16x2 (D11/D12, sem solda).
 *   - TaskApp      (prior. 1): periodica 1 s, envia JSON pela UART1 (FTDI) quando ativa.
 *   - TaskLog      (prior. 1): comandos UART1 ('+', '-', 'm', 'a', 'r', 's', 'z', 'i')
 *                              e descarga do buffer de amostras E1/E2/E5 fora da medicao.
 */

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

#include "galileo_support.h"
#include "galileo_pins.h"
#include "galileo_eth.h"
#include "lcd_softi2c.h"
#include "parkrt_common.h"

/* Prioridades (ordem inversa dos prazos) */
#define PRIO_ENTRADA    ( tskIDLE_PRIORITY + 4 )
#define PRIO_SENSORES   ( tskIDLE_PRIORITY + 3 )
#define PRIO_PAINEL     ( tskIDLE_PRIORITY + 2 )
#define PRIO_APP        ( tskIDLE_PRIORITY + 1 )
#define PRIO_LOG        ( tskIDLE_PRIORITY + 1 )

#define STACK_WORDS     ( 512 )

/* Objetos FreeRTOS */
static SemaphoreHandle_t s_mtxEstado  = NULL; /* mutex com heranca de prioridade */
static SemaphoreHandle_t s_semEntrada = NULL; /* semaforo binario ISR -> TaskEntrada */
static QueueHandle_t     s_filaPainel = NULL; /* acorda TaskPainel em mudancas */

static TaskHandle_t s_hEntrada  = NULL;
static TaskHandle_t s_hSensores = NULL;
static TaskHandle_t s_hPainel   = NULL;
static TaskHandle_t s_hApp      = NULL;
static TaskHandle_t s_hLog      = NULL;

/* Estado compartilhado protegido por s_mtxEstado */
static ParkState s_estado;

/* Variaveis compartilhadas entre a ISR de 1 ms (vApplicationTickHook) e TaskEntrada */
static volatile uint8_t  s_ir_ultimo         = 1;
static volatile uint32_t s_ir_ultimo_evt_ms  = 0;
static volatile uint32_t s_evento_t0_us      = 0;
static volatile uint8_t  s_evento_durante_eco = 0;
static volatile uint8_t  s_evento_sensor_idx  = 0xFF;
static volatile uint8_t  s_evento_eco_to      = 0;
static volatile uint8_t  s_ent_lcd_pendente   = 0;
static volatile AmostraEntrada s_amostra_pend;

/* Prototipos exigidos pelo startup.S e FreeRTOS */
int  main(void);
void CRT_Init(void);
void vApplicationMallocFailedHook(void);
void vApplicationIdleHook(void);
void vApplicationStackOverflowHook(TaskHandle_t pxTask, char *pcTaskName);
void vApplicationTickHook(void);
void vAssertCalled(const char *pcFile, unsigned long ulLine);

/* -------------------------------------------------------------------------
 * ISR de 1 ms (executada dentro de FreeRTOS_Tick_Handler)
 * Le o pino nativo D2 (~150 ns) e sinaliza TaskEntrada imediatamente!
 * ------------------------------------------------------------------------- */
void vApplicationTickHook(void)
{
#ifdef PARKRT_DEFAULT_MODO_REAL
    /* No ensaio de campo UFOP (E4), apenas as 2 vagas ultrassonicas sao usadas:
     * desabilita o disparo do IR (D2) para evitar reservas falsas sob luz solar. */
    return;
#endif
    uint8_t nivel = parkrt_pin_read(PIN_IR_ENTRADA);
    if (nivel != s_ir_ultimo) {
        uint32_t nowUs = parkrt_micros();
        uint32_t nowMs = nowUs / 1000UL;
        s_ir_ultimo = nivel;

        if (nivel == g_cfg.irNivelObstaculo &&
            (nowMs - s_ir_ultimo_evt_ms) >= PARKRT_IR_MIN_INT_MS) {
            BaseType_t xHigherPriorityTaskWoken = pdFALSE;
            s_ir_ultimo_evt_ms   = nowMs;
            s_evento_t0_us       = nowUs;
            s_evento_durante_eco = g_eco_em_andamento;
            s_evento_sensor_idx  = g_eco_sensor_idx;
            s_evento_eco_to      = g_eco_ultimo_timeout;
            if (g_eco_em_andamento) {
                g_eco_teve_preempcao = 1;
            }
            if (s_semEntrada != NULL) {
                xSemaphoreGiveFromISR(s_semEntrada, &xHigherPriorityTaskWoken);
                portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
            }
        }
    }
}

/* -------------------------------------------------------------------------
 * TaskEntrada (Prioridade 4 - maxima): prazo D_E = 50 ms (LED D13)
 * ------------------------------------------------------------------------- */
static void vTaskEntrada(void *pvParameters)
{
    (void)pvParameters;
    uint8_t evtPainel = 1;

    for (;;) {
        if (xSemaphoreTake(s_semEntrada, portMAX_DELAY) == pdTRUE) {
            uint32_t t0Us   = s_evento_t0_us;
            uint32_t nowMs  = parkrt_millis();
            uint32_t versao = 0;
            int8_t   sug    = -1;

            /* Secao critica curta (apenas copia/reserva em RAM, zero E/S!) */
            if (xSemaphoreTake(s_mtxEstado, pdMS_TO_TICKS(10)) == pdTRUE) {
                sug = parkrt_decidir_entrada(&s_estado, nowMs, &versao);
                xSemaphoreGive(s_mtxEstado);
            }

            /* Reacao primaria: escrita no GPIO nativo do LED de entrada (D13) */
            parkrt_pin_write(PIN_ENT_LED, (sug >= 0) ? 1U : 0U);
            uint32_t tLedUs = parkrt_micros() - t0Us;

            /* Prepara registro da amostra (tLcdUs sera fechado pela TaskPainel) */
            s_amostra_pend.reacaoLedUs  = tLedUs;
            s_amostra_pend.reacaoLcdUs  = tLedUs;
            s_amostra_pend.versaoUsada  = versao;
            s_amostra_pend.vagaSugerida = sug;
            s_amostra_pend.duranteEco   = s_evento_durante_eco;
            s_amostra_pend.sensorAtivo  = s_evento_sensor_idx;
            s_amostra_pend.ecoTimeout   = s_evento_eco_to;
            s_ent_lcd_pendente          = 1;

            /* Acorda TaskPainel imediatamente pela fila */
            xQueueSend(s_filaPainel, &evtPainel, 0);
        }
    }
}

/* -------------------------------------------------------------------------
 * TaskSensores (Prioridade 3): periodica 300 ms (vTaskDelayUntil)
 * ------------------------------------------------------------------------- */
static void vTaskSensores(void *pvParameters)
{
    (void)pvParameters;
    TickType_t xLastWake = xTaskGetTickCount();
    uint32_t tPrevUs = parkrt_micros();
    uint8_t  evtPainel = 2;

    for (;;) {
        vTaskDelayUntil(&xLastWake, pdMS_TO_TICKS(PARKRT_PERIODO_SENS_MS));

        uint32_t tNowUs = parkrt_micros();
        int32_t  jitter = (int32_t)(tNowUs - tPrevUs) - (int32_t)(PARKRT_PERIODO_SENS_MS * 1000UL);
        if (jitter < 0) jitter = -jitter;
        if (g_stats.ciclosSens > 0 && jitter > g_stats.maxJitterSensUs) {
            g_stats.maxJitterSensUs = jitter;
        }
        tPrevUs = tNowUs;
        g_stats.ciclosSens++;

        uint8_t i, mudouTotal = 0;
        for (i = 0; i < PARKRT_NUM_VAGAS; i++) {
            EstadoVaga estAtual = VAGA_LIVRE;
            uint32_t distMm = 0;
            uint8_t  toFlag = 0;

            if (xSemaphoreTake(s_mtxEstado, pdMS_TO_TICKS(10)) == pdTRUE) {
                estAtual = s_estado.estado[i];
                xSemaphoreGive(s_mtxEstado);
            }

            /* Aquisicao ultrassonica FORA do mutex (pode ser preemptada pela TaskEntrada!) */
            TipoLeitura l = parkrt_ler_vaga(i, estAtual, &distMm, &toFlag);

            if (xSemaphoreTake(s_mtxEstado, pdMS_TO_TICKS(10)) == pdTRUE) {
                if (parkrt_aplicar_filtro(&s_estado, i, l, distMm, parkrt_millis())) {
                    mudouTotal = 1;
                }
                xSemaphoreGive(s_mtxEstado);
            }

            if (i + 1U < PARKRT_NUM_VAGAS) {
                vTaskDelay(pdMS_TO_TICKS(PARKRT_PAUSA_SENS_MS));
            }
        }

        /* Verifica expiracao de reservas */
        if (xSemaphoreTake(s_mtxEstado, pdMS_TO_TICKS(10)) == pdTRUE) {
            if (parkrt_expirar_reservas(&s_estado, parkrt_millis())) {
                mudouTotal = 1;
            }
            xSemaphoreGive(s_mtxEstado);
        }

        if (mudouTotal) {
            xQueueSend(s_filaPainel, &evtPainel, 0);
        }
    }
}

/* -------------------------------------------------------------------------
 * TaskPainel (Prioridade 2): acordada pela fila (timeout 500 ms)
 * ------------------------------------------------------------------------- */
static void vTaskPainel(void *pvParameters)
{
    (void)pvParameters;
    uint8_t evt;
    ParkState copia;

    for (;;) {
        xQueueReceive(s_filaPainel, &evt, pdMS_TO_TICKS(500));
        uint32_t nowMs = parkrt_millis();

        if (xSemaphoreTake(s_mtxEstado, pdMS_TO_TICKS(10)) == pdTRUE) {
            copia = s_estado;
            /* Apaga LED de entrada apos 3 s da mensagem */
            if (s_estado.msgEntradaAteMs != 0 && (int32_t)(nowMs - s_estado.msgEntradaAteMs) >= 0) {
                parkrt_pin_write(PIN_ENT_LED, 0);
                s_estado.msgEntradaAteMs = 0;
                copia.msgEntradaAteMs    = 0;
            }
            xSemaphoreGive(s_mtxEstado);
        }

        parkrt_atualizar_leds(&copia, nowMs);
        parkrt_atualizar_lcd(&copia, nowMs);

        if (s_ent_lcd_pendente) {
            AmostraEntrada a = s_amostra_pend;
            a.reacaoLcdUs = parkrt_micros() - s_evento_t0_us;
            s_ent_lcd_pendente = 0;
            parkrt_registrar_amostra(&g_stats, &a);

            if (!g_cfg.emMedicao && g_cfg.appAtivo) {
                char msg[96];
                sprintf(msg, "# ENTRADA: %s  versao=%lu  reacao LED=%lu us  LCD=%lu us\r\n",
                        copia.msgEntrada, (unsigned long)a.versaoUsada,
                        (unsigned long)a.reacaoLedUs, (unsigned long)a.reacaoLcdUs);
                parkrt_telemetry_puts(msg);
            }
        }
    }
}

/* -------------------------------------------------------------------------
 * TaskApp (Prioridade 1): envia JSON para app_web a cada 1 s (fator experimental)
 * ------------------------------------------------------------------------- */
static void vTaskApp(void *pvParameters)
{
    (void)pvParameters;
    char json[128];
    ParkState copia;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (!g_cfg.appAtivo || g_cfg.emMedicao) continue;

        if (xSemaphoreTake(s_mtxEstado, pdMS_TO_TICKS(10)) == pdTRUE) {
            copia = s_estado;
            xSemaphoreGive(s_mtxEstado);
        }
        parkrt_formatar_json(&copia, parkrt_millis(), json);
        parkrt_telemetry_puts(json);
    }
}

/* -------------------------------------------------------------------------
 * TaskLog (Prioridade 1): comandos UART1/Ethernet UDP e metricas E5 (memoria)
 * ------------------------------------------------------------------------- */
static void prvImprimirMemoriaE5(void)
{
    char buf[128];
    parkrt_telemetry_puts("\r\n--- E5 MEMORIA (FreeRTOS / heap_4) ---\r\n");
    parkrt_delay_ms(3);
    sprintf(buf, "Heap livre atual : %u bytes | Minimo ja observado: %u bytes\r\n",
            (unsigned)xPortGetFreeHeapSize(),
            (unsigned)xPortGetMinimumEverFreeHeapSize());
    parkrt_telemetry_puts(buf);
    parkrt_delay_ms(3);
    sprintf(buf, "Menor folga pilha (bytes): Entrada=%u Sens=%u Painel=%u App=%u Log=%u\r\n",
            (unsigned)(uxTaskGetStackHighWaterMark(s_hEntrada)  * sizeof(StackType_t)),
            (unsigned)(uxTaskGetStackHighWaterMark(s_hSensores) * sizeof(StackType_t)),
            (unsigned)(uxTaskGetStackHighWaterMark(s_hPainel)   * sizeof(StackType_t)),
            (unsigned)(uxTaskGetStackHighWaterMark(s_hApp)      * sizeof(StackType_t)),
            (unsigned)(uxTaskGetStackHighWaterMark(s_hLog)      * sizeof(StackType_t)));
    parkrt_telemetry_puts(buf);
    parkrt_delay_ms(3);
    parkrt_telemetry_puts("--------------------------------------\r\n");
}

static void vTaskLog(void *pvParameters)
{
    (void)pvParameters;
    for (;;) {
        uint8_t c = ucGalileoGetchar();
        if (c == 0) {
            c = parkrt_eth_poll_cmd();
        }
        if (c != 0) {
            char buf[96];
            if (c == '+') {
                g_cfg.limiarOcupaMm += g_cfg.modoReal ? 100UL : 10UL;
                sprintf(buf, "# limiar=%lu.%lu cm\r\n",
                        (unsigned long)(g_cfg.limiarOcupaMm / 10UL),
                        (unsigned long)(g_cfg.limiarOcupaMm % 10UL));
                parkrt_telemetry_puts(buf);
            } else if (c == '-') {
                uint32_t passo = g_cfg.modoReal ? 100UL : 10UL;
                if (g_cfg.limiarOcupaMm > passo + 20UL) g_cfg.limiarOcupaMm -= passo;
                sprintf(buf, "# limiar=%lu.%lu cm\r\n",
                        (unsigned long)(g_cfg.limiarOcupaMm / 10UL),
                        (unsigned long)(g_cfg.limiarOcupaMm % 10UL));
                parkrt_telemetry_puts(buf);
            } else if (c == 'm') {
                g_cfg.modoReal = !g_cfg.modoReal;
                if (g_cfg.modoReal) {
                    g_cfg.limiarOcupaMm  = PARKRT_LIMIAR_REAL_MM;
                    g_cfg.histereseMm    = PARKRT_HIST_REAL_MM;
                    g_cfg.tempoReservaMs = PARKRT_RES_REAL_MS;
                    parkrt_telemetry_puts("# MODO REAL (UFOP): ocupa < 100 cm, libera > 120 cm\r\n");
                } else {
                    g_cfg.limiarOcupaMm  = PARKRT_LIMIAR_MAQUETE_MM;
                    g_cfg.histereseMm    = PARKRT_HIST_MAQUETE_MM;
                    g_cfg.tempoReservaMs = PARKRT_RES_MAQUETE_MS;
                    parkrt_telemetry_puts("# MODO MAQUETE: ocupa < 15 cm, libera > 17 cm\r\n");
                }
            } else if (c == 'a') {
                g_cfg.appAtivo = !g_cfg.appAtivo;
                parkrt_telemetry_puts(g_cfg.appAtivo ? "# App JSON: LIGADO\r\n" : "# App JSON: DESLIGADO\r\n");
            } else if (c == 'e') {
                g_cfg.emMedicao = !g_cfg.emMedicao;
                if (g_cfg.emMedicao) {
                    parkrt_stats_reset(&g_stats);
                    parkrt_lcd_reset_stats();
                    parkrt_telemetry_puts("# RODADA DE MEDICAO INICIADA (telemetria silenciosa ate enviar 'e' novamente)\r\n");
                } else {
                    parkrt_imprimir_relatorio_uart("FreeRTOS", &g_stats);
                    prvImprimirMemoriaE5();
                }
            } else if (c == 'r') {
                parkrt_imprimir_relatorio_uart("FreeRTOS", &g_stats);
                prvImprimirMemoriaE5();
            } else if (c == 'i') {
                g_cfg.irNivelObstaculo = !g_cfg.irNivelObstaculo;
                parkrt_telemetry_puts(g_cfg.irNivelObstaculo ? "# IR: HIGH\r\n" : "# IR: LOW\r\n");
            } else if (c == 'l') {
                parkrt_mostrar_resumo_lcd(&g_stats, (uint32_t)xPortGetFreeHeapSize());
                vTaskDelay(pdMS_TO_TICKS(4000));
                parkrt_lcd_force_redraw();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

/* -------------------------------------------------------------------------
 * Inicializacao de hardware (identica a main.c oficial da Galileo Gen 2)
 * ------------------------------------------------------------------------- */
static void prvCalibrateLVTimer(void)
{
    uint32_t uiInitialTimerCounts, uiCalibratedTimerCounts;
    portAPIC_LVT_TIMER = portAPIC_DISABLE;
    uiInitialTimerCounts = ((configCPU_CLOCK_HZ >> 4UL) / configTICK_RATE_HZ);
    uiCalibratedTimerCounts = uiCalibrateTimer(0, hpetLVTIMER);
    if (uiCalibratedTimerCounts != 0) uiInitialTimerCounts = uiCalibratedTimerCounts;
    portAPIC_TMRDIV = portAPIC_DIV_16;
    portAPIC_TIMER_INITIAL_COUNT = uiInitialTimerCounts;
    portAPIC_LVT_TIMER = portAPIC_TIMER_PERIODIC | portAPIC_TIMER_INT_VECTOR;
    portAPIC_TMRDIV = portAPIC_DIV_16;
}

static void prvSetupHardware(void)
{
    vInitializeGalileoSerialPort(DEBUG_SERIAL_PORT);
    vGalileoInitializeGpioController();
    vGalileoInitializeLegacyGPIO();
    prvCalibrateLVTimer();

    parkrt_pins_init();
    parkrt_config_default(&g_cfg);
    parkrt_state_init(&s_estado);
    parkrt_stats_reset(&g_stats);

    s_ir_ultimo = parkrt_pin_read(PIN_IR_ENTRADA);

    parkrt_lcd_init();
#ifdef PARKRT_DEFAULT_MODO_REAL
    parkrt_lcd_write_line(0, "ParkRT UFOP 1m");
#else
    parkrt_lcd_write_line(0, "ParkRT FreeRTOS");
#endif
    parkrt_lcd_write_line(1, "Iniciando rede..");

    parkrt_eth_init();
    parkrt_lcd_write_line(1, parkrt_eth_link_up() ? "Ethernet OK" : "Sem cabo rede");

    parkrt_telemetry_puts("\r\n=== ParkRT (FreeRTOS V11.3.3 - Intel Galileo Gen 2) ===\r\n");
    parkrt_telemetry_puts("Comandos: '+'/'-' limiar | 'm' maquete/real | 'a' app | 'e' medir | 'r' relatorio | 'l' LCD stats\r\n");
}

int main(void)
{
    prvSetupHardware();

    s_mtxEstado  = xSemaphoreCreateMutex();
    s_semEntrada = xSemaphoreCreateBinary();
    s_filaPainel = xQueueCreate(8, sizeof(uint8_t));

    if (s_mtxEstado != NULL && s_semEntrada != NULL && s_filaPainel != NULL) {
        xTaskCreate(vTaskEntrada,  "Entrada",  STACK_WORDS, NULL, PRIO_ENTRADA,  &s_hEntrada);
        xTaskCreate(vTaskSensores, "Sensores", STACK_WORDS, NULL, PRIO_SENSORES, &s_hSensores);
        xTaskCreate(vTaskPainel,   "Painel",   STACK_WORDS, NULL, PRIO_PAINEL,   &s_hPainel);
        xTaskCreate(vTaskApp,      "App",      STACK_WORDS, NULL, PRIO_APP,      &s_hApp);
        xTaskCreate(vTaskLog,      "Log",      STACK_WORDS, NULL, PRIO_LOG,      &s_hLog);

        vTaskStartScheduler();
    }

    for (;;) {
    }
    return 0;
}

/* Hooks padrao FreeRTOS */
void vApplicationMallocFailedHook(void)
{
    taskDISABLE_INTERRUPTS();
    vGalileoPuts("ERRO: FreeRTOS Malloc Failed!\r\n");
    for (;;) {}
}

void vApplicationStackOverflowHook(TaskHandle_t pxTask, char *pcTaskName)
{
    (void)pxTask;
    taskDISABLE_INTERRUPTS();
    vGalileoPuts("ERRO: Stack Overflow em ");
    vGalileoPuts(pcTaskName);
    vGalileoPuts("\r\n");
    for (;;) {}
}

void vApplicationIdleHook(void)
{
    volatile size_t xFree = xPortGetFreeHeapSize();
    (void)xFree;
}

void vAssertCalled(const char *pcFile, unsigned long ulLine)
{
    char buf[96];
    taskDISABLE_INTERRUPTS();
    sprintf(buf, "ASSERT: %s:%lu\r\n", pcFile, ulLine);
    vGalileoPuts(buf);
    for (;;) {}
}

void CRT_Init(void)
{
    extern uint32_t __bss_start[];
    extern uint32_t __bss_end[];
    extern uint32_t __data_vma[];
    extern uint32_t __data_lma[];
    extern uint32_t __data_start[];
    extern uint32_t __data_end[];
    uint32_t x = 255;
    size_t xSize;

    xSize = ((size_t)__bss_end) - ((size_t)__bss_start);
    memset((void *)__bss_start, 0x00, xSize);

    xSize = ((size_t)__data_end) - ((size_t)__data_start);
    memcpy((void *)__data_vma, __data_lma, xSize);

    do {
        portAPIC_EOI = 0;
        x--;
    } while (x > 0);
}
