/*
 * ParkRT - Versao Equivalente em Laco Sequencial (Superloop)
 *
 * Para comparacao justa (Secao 4.4 da proposta):
 *   - Mesmo hardware (Intel Galileo Gen 2), mesmo GRUB, mesmo CRT_Init;
 *   - Mesmos modulos de codigo: galileo_pins.c, lcd_softi2c.c, parkrt_common.c;
 *   - Mesmo filtro N=3, histerese, timeout 30 ms, pausa 15 ms e instrumentacao RDTSC;
 *   - Nao inicia o escalonador do FreeRTOS;
 *   - Um unico laco com ciclo de 300 ms e pontos de verificacao da entrada entre
 *     as leituras (representando um superloop bem projetado, nao artificialmente ruim);
 *   - Medicao de pilha (E5): pintura da pilha com 0xA5A5A5A5 para estimar o pico de uso.
 */

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "galileo_support.h"
#include "galileo_pins.h"
#include "galileo_eth.h"
#include "lcd_softi2c.h"
#include "parkrt_common.h"

#define STACK_PAINT_WORDS 400U
#define STACK_MAGIC       0xA5A5A5A5UL

static ParkState s_estado;
static uint8_t   s_ir_ultimo         = 1;
static uint32_t  s_ir_ultimo_evt_ms  = 0;
static uint32_t  s_t_ultimo_json_ms  = 0;

/* Pintura de pilha em area dedicada para estimativa E5 */
static volatile uint32_t s_stack_canary_base = 0;

int  main(void);
void CRT_Init(void);

static void prvPintarPilha(void)
{
    volatile uint32_t probe[STACK_PAINT_WORDS];
    uint32_t i;
    for (i = 0; i < STACK_PAINT_WORDS; i++) {
        probe[i] = STACK_MAGIC;
    }
    s_stack_canary_base = (uint32_t)&probe[0];
}

static uint32_t prvMedirPicoPilhaBytes(void)
{
    const volatile uint32_t *p = (const volatile uint32_t *)s_stack_canary_base;
    uint32_t i, intactas = 0;
    if (p == NULL) return 0;
    for (i = 0; i < STACK_PAINT_WORDS; i++) {
        if (p[i] == STACK_MAGIC) intactas++;
        else break;
    }
    return (STACK_PAINT_WORDS - intactas) * 4UL;
}

static void prvVerificarEntrada(uint8_t veioAposEco, uint8_t sensorIdx, uint8_t ecoTimeout, uint32_t tInicioLeituraUs)
{
    uint8_t nivel = parkrt_pin_read(PIN_IR_ENTRADA);
    if (nivel != s_ir_ultimo) {
        uint32_t tDetecUs = parkrt_micros();
        uint32_t nowMs    = tDetecUs / 1000UL;
        s_ir_ultimo = nivel;

        if (nivel == g_cfg.irNivelObstaculo &&
            (nowMs - s_ir_ultimo_evt_ms) >= PARKRT_IR_MIN_INT_MS) {
            AmostraEntrada a;
            uint32_t versao = 0;
            /* Se o veiculo ja estava presente durante a espera bloqueante de eco,
             * o atraso no pior caso inclui o tempo bloqueado na leitura anterior. */
            uint32_t tRefUs = veioAposEco ? tInicioLeituraUs : tDetecUs;
            int8_t   sug;

            s_ir_ultimo_evt_ms = nowMs;
            sug = parkrt_decidir_entrada(&s_estado, nowMs, &versao);

            /* Reacao primaria: LED D13 */
            parkrt_pin_write(PIN_ENT_LED, (sug >= 0) ? 1U : 0U);
            a.reacaoLedUs  = parkrt_micros() - tRefUs;

            /* Reacao secundaria: LCD */
            parkrt_atualizar_lcd(&s_estado, nowMs);
            a.reacaoLcdUs  = parkrt_micros() - tRefUs;

            a.versaoUsada  = versao;
            a.vagaSugerida = sug;
            a.duranteEco   = veioAposEco;
            a.sensorAtivo  = sensorIdx;
            a.ecoTimeout   = ecoTimeout;
            parkrt_registrar_amostra(&g_stats, &a);

            if (!g_cfg.emMedicao && g_cfg.appAtivo) {
                char msg[96];
                sprintf(msg, "# ENTRADA: %s  versao=%lu  reacao LED=%lu us  LCD=%lu us\r\n",
                        s_estado.msgEntrada, (unsigned long)a.versaoUsada,
                        (unsigned long)a.reacaoLedUs, (unsigned long)a.reacaoLcdUs);
                parkrt_telemetry_puts(msg);
            }
        }
    }
}

static void prvProcessarComandosUart(void)
{
    uint8_t c = ucGalileoGetchar();
    if (c == 0) {
        c = parkrt_eth_poll_cmd();
    }
    if (c == 0) return;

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
            parkrt_telemetry_puts("# RODADA DE MEDICAO INICIADA (Superloop, telemetria silenciosa)\r\n");
        } else {
            parkrt_imprimir_relatorio_uart("Superloop", &g_stats);
            parkrt_delay_ms(3);
            sprintf(buf, "E5 Pico pilha estimado (Superloop): %lu bytes\r\n",
                    (unsigned long)prvMedirPicoPilhaBytes());
            parkrt_telemetry_puts(buf);
        }
    } else if (c == 'r') {
        parkrt_imprimir_relatorio_uart("Superloop", &g_stats);
        parkrt_delay_ms(3);
        sprintf(buf, "E5 Pico pilha estimado (Superloop): %lu bytes\r\n",
                (unsigned long)prvMedirPicoPilhaBytes());
        parkrt_telemetry_puts(buf);
    } else if (c == 'i') {
        g_cfg.irNivelObstaculo = !g_cfg.irNivelObstaculo;
        parkrt_telemetry_puts(g_cfg.irNivelObstaculo ? "# IR: HIGH\r\n" : "# IR: LOW\r\n");
    } else if (c == 'l') {
        parkrt_mostrar_resumo_lcd(&g_stats, prvMedirPicoPilhaBytes());
        parkrt_delay_ms(4000);
        parkrt_lcd_force_redraw();
    }
}

static void prvLoopPrincipal(void)
{
    uint32_t tProxCicloMs = parkrt_millis();
    uint32_t tPrevCicloUs = parkrt_micros();
    char json[128];

    for (;;) {
        uint32_t nowMs = parkrt_millis();
        prvProcessarComandosUart();
        prvVerificarEntrada(0, 0xFF, 0, 0);

        if ((int32_t)(nowMs - tProxCicloMs) >= 0) {
            uint32_t tNowUs = parkrt_micros();
            int32_t  jitter = (int32_t)(tNowUs - tPrevCicloUs) - (int32_t)(PARKRT_PERIODO_SENS_MS * 1000UL);
            if (jitter < 0) jitter = -jitter;
            if (g_stats.ciclosSens > 0 && jitter > g_stats.maxJitterSensUs) {
                g_stats.maxJitterSensUs = jitter;
            }
            tPrevCicloUs = tNowUs;
            tProxCicloMs = nowMs + PARKRT_PERIODO_SENS_MS;
            g_stats.ciclosSens++;

            /* Leitura sequencial das 2 vagas, com verificacao de entrada entre elas */
            uint8_t i;
            for (i = 0; i < PARKRT_NUM_VAGAS; i++) {
                uint32_t distMm = 0;
                uint8_t  toFlag = 0;
                uint32_t tLeitStart = parkrt_micros();
                TipoLeitura l = parkrt_ler_vaga(i, s_estado.estado[i], &distMm, &toFlag);
                parkrt_aplicar_filtro(&s_estado, i, l, distMm, parkrt_millis());

                /* Ponto de verificacao entre leituras */
                prvVerificarEntrada(1, i, toFlag, tLeitStart);

                if (i + 1U < PARKRT_NUM_VAGAS) {
                    /* Pausa de 15 ms verificando a entrada durante a espera */
                    uint32_t tPausa = parkrt_millis();
                    while ((parkrt_millis() - tPausa) < PARKRT_PAUSA_SENS_MS) {
                        prvVerificarEntrada(0, 0xFF, 0, 0);
                    }
                }
            }

            nowMs = parkrt_millis();
            parkrt_expirar_reservas(&s_estado, nowMs);

            if (s_estado.msgEntradaAteMs != 0 && (int32_t)(nowMs - s_estado.msgEntradaAteMs) >= 0) {
                parkrt_pin_write(PIN_ENT_LED, 0);
                s_estado.msgEntradaAteMs = 0;
            }

            parkrt_atualizar_leds(&s_estado, nowMs);
            parkrt_atualizar_lcd(&s_estado, nowMs);
            prvVerificarEntrada(0, 0xFF, 0, 0);

            if (g_cfg.appAtivo && !g_cfg.emMedicao && (nowMs - s_t_ultimo_json_ms) >= 1000UL) {
                s_t_ultimo_json_ms = nowMs;
                parkrt_formatar_json(&s_estado, nowMs, json);
                parkrt_telemetry_puts(json);
            }
        }
    }
}

int main(void)
{
    vInitializeGalileoSerialPort(DEBUG_SERIAL_PORT);
    vGalileoInitializeGpioController();
    vGalileoInitializeLegacyGPIO();

    parkrt_pins_init();
    parkrt_config_default(&g_cfg);
    parkrt_state_init(&s_estado);
    parkrt_stats_reset(&g_stats);
    s_ir_ultimo = parkrt_pin_read(PIN_IR_ENTRADA);

    parkrt_lcd_init();
    parkrt_lcd_write_line(0, "ParkRT Superloop");
    parkrt_lcd_write_line(1, "Iniciando rede..");

    parkrt_eth_init();
    parkrt_lcd_write_line(1, parkrt_eth_link_up() ? "Ethernet OK" : "Sem cabo rede");

    parkrt_telemetry_puts("\r\n=== ParkRT (Superloop Equivalente - Intel Galileo Gen 2) ===\r\n");
    parkrt_telemetry_puts("Comandos: '+'/'-' limiar | 'm' maquete/real | 'a' app | 'e' medir | 'r' relatorio | 'l' LCD stats\r\n");

    prvPintarPilha();
    prvLoopPrincipal();
    return 0;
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
