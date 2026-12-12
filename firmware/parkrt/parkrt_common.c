/*
 * Logica, filtros, reservas, decisao de entrada e instrumentacao compartilhados
 * entre as versoes FreeRTOS e Laco Sequencial do ParkRT.
 */

#include "parkrt_common.h"
#include "galileo_pins.h"
#include "galileo_eth.h"
#include "lcd_softi2c.h"
#include "galileo_support.h"
#include <stdio.h>
#include <string.h>

static const uint8_t s_trig_pin[PARKRT_NUM_VAGAS]  = { PIN_V1_TRIG,      PIN_V2_TRIG      };
static const uint8_t s_echo_pin[PARKRT_NUM_VAGAS]  = { PIN_V1_ECHO,      PIN_V2_ECHO      };
static const uint8_t s_led_verde[PARKRT_NUM_VAGAS] = { PIN_V1_LED_VERDE, PIN_V2_LED_VERDE };
static const uint8_t s_led_verm[PARKRT_NUM_VAGAS]  = { PIN_V1_LED_VERM,  PIN_V2_LED_VERM  };

volatile uint8_t g_eco_em_andamento   = 0;
volatile uint8_t g_eco_sensor_idx     = 0xFF;
volatile uint8_t g_eco_teve_preempcao = 0;
volatile uint8_t g_eco_ultimo_timeout = 0;

ParkConfig g_cfg;
ParkStats  g_stats;

void parkrt_config_default(ParkConfig *cfg)
{
#ifdef PARKRT_DEFAULT_MODO_REAL
    cfg->limiarOcupaMm    = PARKRT_LIMIAR_REAL_MM;
    cfg->histereseMm      = PARKRT_HIST_REAL_MM;
    cfg->tempoReservaMs   = PARKRT_RES_REAL_MS;
    cfg->modoReal         = 1;
#else
    cfg->limiarOcupaMm    = PARKRT_LIMIAR_MAQUETE_MM;
    cfg->histereseMm      = PARKRT_HIST_MAQUETE_MM;
    cfg->tempoReservaMs   = PARKRT_RES_MAQUETE_MS;
    cfg->modoReal         = 0;
#endif
    cfg->irNivelObstaculo = 0; /* LOW = obstaculo */
    cfg->appAtivo         = 1;
    cfg->emMedicao        = 0;
}

void parkrt_state_init(ParkState *st)
{
    uint8_t i;
    memset(st, 0, sizeof(*st));
    for (i = 0; i < PARKRT_NUM_VAGAS; i++) {
        st->estado[i]    = VAGA_LIVRE;
        st->candidato[i] = LEITURA_LIVRE;
    }
    memcpy(st->msgEntrada, "ParkRT", 7);
    st->msgEntradaAteMs = 0;
}

void parkrt_stats_reset(ParkStats *st)
{
    memset(st, 0, sizeof(*st));
}

TipoLeitura parkrt_ler_vaga(uint8_t idx, EstadoVaga estadoAtual, uint32_t *distMmOut, uint8_t *timeoutOut)
{
    uint8_t trig = s_trig_pin[idx];
    uint8_t echo = s_echo_pin[idx];
    uint32_t tw, t0, t1, larguraUs, distMm, limiarEfetivo;

    if (timeoutOut) *timeoutOut = 0;

    /* Garante que o eco anterior terminou (max 40 ms) */
    tw = parkrt_micros();
    while (parkrt_pin_read(echo) != 0 && (parkrt_micros() - tw) < 40000UL) {
    }

    g_eco_sensor_idx     = idx;
    g_eco_teve_preempcao = 0;
    g_eco_ultimo_timeout = 0;
    g_eco_em_andamento   = 1;

    /* Pulso de disparo de 10 us */
    parkrt_pin_write(trig, 0);
    parkrt_delay_us(4);
    parkrt_pin_write(trig, 1);
    parkrt_delay_us(10);
    parkrt_pin_write(trig, 0);

    /* Aguarda borda de subida do ECHO (max 2 ms -> falha se nao subir) */
    t0 = parkrt_micros();
    while (parkrt_pin_read(echo) == 0) {
        if ((parkrt_micros() - t0) > PARKRT_T_SUBIDA_US) {
            g_eco_em_andamento = 0;
            g_stats.leiturasEcoTotal++;
            if (g_eco_teve_preempcao) g_stats.leiturasComPreempcao++;
            if (distMmOut) *distMmOut = 0xFFFFFFFFUL;
            return LEITURA_INVALIDA;
        }
    }

    /* Mede largura do pulso ECHO (max 30 ms -> nada ao alcance = livre) */
    t1 = parkrt_micros();
    while (parkrt_pin_read(echo) != 0) {
        if ((parkrt_micros() - t1) > PARKRT_T_ECO_US) {
            g_eco_ultimo_timeout = 1;
            g_eco_em_andamento   = 0;
            g_stats.leiturasEcoTotal++;
            g_stats.leiturasTimeout++;
            if (g_eco_teve_preempcao) g_stats.leiturasComPreempcao++;
            if (timeoutOut) *timeoutOut = 1;
            if (distMmOut)  *distMmOut  = 9990UL;
            return LEITURA_LIVRE;
        }
    }

    larguraUs = parkrt_micros() - t1;
    g_eco_em_andamento = 0;
    g_stats.leiturasEcoTotal++;
    if (g_eco_teve_preempcao) g_stats.leiturasComPreempcao++;

    /* Conversao inteira: 58 us = 10 mm -> dist_mm = (larguraUs * 10) / 58 */
    distMm = (larguraUs * 10UL) / 58UL;
    if (distMmOut) *distMmOut = distMm;

    /* Zona morta < 2,0 cm = pulso espurio -> ignora */
    if (distMm < PARKRT_DIST_MIN_MM) {
        return LEITURA_INVALIDA;
    }

    /* Histerese */
    limiarEfetivo = (estadoAtual == VAGA_OCUPADA)
                        ? (g_cfg.limiarOcupaMm + g_cfg.histereseMm)
                        : g_cfg.limiarOcupaMm;

    return (distMm < limiarEfetivo) ? LEITURA_OCUPADA : LEITURA_LIVRE;
}

uint8_t parkrt_vaga_reservada(const ParkState *st, uint8_t idx, uint32_t nowMs)
{
    if (idx >= PARKRT_NUM_VAGAS) return 0;
    if (st->reservaAteMs[idx] == 0) return 0;
    return ((int32_t)(st->reservaAteMs[idx] - nowMs) > 0) ? 1U : 0U;
}

uint8_t parkrt_vagas_disponiveis(const ParkState *st, uint32_t nowMs)
{
    uint8_t i, n = 0;
    for (i = 0; i < PARKRT_NUM_VAGAS; i++) {
        if (st->estado[i] == VAGA_LIVRE && !parkrt_vaga_reservada(st, i, nowMs)) {
            n++;
        }
    }
    return n;
}

uint8_t parkrt_aplicar_filtro(ParkState *st, uint8_t idx, TipoLeitura l, uint32_t distMm, uint32_t nowMs)
{
    uint8_t mudou = 0;
    st->ultimaDistMm[idx] = distMm;

    if (l == LEITURA_INVALIDA) {
        if (++st->contInvalidas[idx] >= PARKRT_N_INV_FALHA && st->estado[idx] != VAGA_FALHA) {
            st->estado[idx] = VAGA_FALHA;
            st->reservaAteMs[idx] = 0;
            st->versao++;
            st->ultimaAtualizacaoMs = nowMs;
            mudou = 1;
        }
        return mudou;
    }

    st->contInvalidas[idx] = 0;
    if (l != st->candidato[idx]) {
        st->candidato[idx]  = l;
        st->contFiltro[idx] = 1;
    } else if (st->contFiltro[idx] < PARKRT_N_FILTRO) {
        st->contFiltro[idx]++;
    }

    if (st->contFiltro[idx] >= PARKRT_N_FILTRO) {
        EstadoVaga novo = (l == LEITURA_OCUPADA) ? VAGA_OCUPADA : VAGA_LIVRE;
        if (novo != st->estado[idx]) {
            if (novo == VAGA_OCUPADA) {
                if (st->reservaAteMs[idx] != 0) {
                    st->reservaAteMs[idx] = 0;
                } else {
                    /* Outra vaga livre foi ocupada: libera a reserva mais antiga */
                    int8_t k, maisAntiga = -1;
                    for (k = 0; k < (int8_t)PARKRT_NUM_VAGAS; k++) {
                        if (st->reservaAteMs[k] != 0) {
                            if (maisAntiga < 0 ||
                                (int32_t)(st->reservaAteMs[k] - st->reservaAteMs[maisAntiga]) < 0) {
                                maisAntiga = k;
                            }
                        }
                    }
                    if (maisAntiga >= 0) st->reservaAteMs[maisAntiga] = 0;
                }
            }
            st->estado[idx] = novo;
            st->versao++;
            st->ultimaAtualizacaoMs = nowMs;
            mudou = 1;
        }
    }
    return mudou;
}

uint8_t parkrt_expirar_reservas(ParkState *st, uint32_t nowMs)
{
    uint8_t i, mudou = 0;
    for (i = 0; i < PARKRT_NUM_VAGAS; i++) {
        if (st->reservaAteMs[i] != 0 && !parkrt_vaga_reservada(st, i, nowMs)) {
            st->reservaAteMs[i] = 0;
            st->versao++;
            st->ultimaAtualizacaoMs = nowMs;
            mudou = 1;
        }
    }
    return mudou;
}

int8_t parkrt_decidir_entrada(ParkState *st, uint32_t nowMs, uint32_t *versaoOut)
{
    uint8_t i;
    int8_t sugerida = -1;

    if (versaoOut) *versaoOut = st->versao;

    for (i = 0; i < PARKRT_NUM_VAGAS; i++) {
        if (st->estado[i] == VAGA_LIVRE && !parkrt_vaga_reservada(st, i, nowMs)) {
            sugerida = (int8_t)i;
            break;
        }
    }

    if (sugerida >= 0) {
        st->reservaAteMs[sugerida] = nowMs + g_cfg.tempoReservaMs;
        sprintf(st->msgEntrada, "Vaga %d livre", (int)(sugerida + 1));
    } else {
        memcpy(st->msgEntrada, "LOTADO", 7);
    }
    st->msgEntradaAteMs = nowMs + PARKRT_MSG_ENTRADA_MS;
    st->versao++;
    st->ultimaAtualizacaoMs = nowMs;
    return sugerida;
}

void parkrt_atualizar_leds(const ParkState *st, uint32_t nowMs)
{
    uint8_t i;
    uint8_t pisca = (uint8_t)((nowMs / 250UL) & 1UL);
    for (i = 0; i < PARKRT_NUM_VAGAS; i++) {
        if (st->estado[i] == VAGA_FALHA) {
            parkrt_pin_write(s_led_verde[i], pisca);
            parkrt_pin_write(s_led_verm[i],  pisca);
        } else if (st->estado[i] == VAGA_LIVRE) {
            parkrt_pin_write(s_led_verde[i], 1);
            parkrt_pin_write(s_led_verm[i],  0);
        } else {
            parkrt_pin_write(s_led_verde[i], 0);
            parkrt_pin_write(s_led_verm[i],  1);
        }
    }
}

void parkrt_atualizar_lcd(const ParkState *st, uint32_t nowMs)
{
    char linha0[24];
    uint8_t livres = parkrt_vagas_disponiveis(st, nowMs);
    sprintf(linha0, "Livres: %u/%u", (unsigned)livres, (unsigned)PARKRT_NUM_VAGAS);
    parkrt_lcd_write_line(0, linha0);

    if (st->msgEntradaAteMs != 0 && (int32_t)(st->msgEntradaAteMs - nowMs) > 0) {
        parkrt_lcd_write_line(1, st->msgEntrada);
    } else {
#ifdef PARKRT_DEFAULT_MODO_REAL
        char linha1[24], s1[10], s2[10];
        if (st->estado[0] == VAGA_FALHA || st->ultimaDistMm[0] == 0xFFFFFFFFUL) {
            memcpy(s1, "ERR", 4);
        } else if (st->ultimaDistMm[0] >= 5000UL) {
            memcpy(s1, "---", 4);
        } else {
            sprintf(s1, "%ucm", (unsigned)(st->ultimaDistMm[0] / 10UL));
        }
        if (st->estado[1] == VAGA_FALHA || st->ultimaDistMm[1] == 0xFFFFFFFFUL) {
            memcpy(s2, "ERR", 4);
        } else if (st->ultimaDistMm[1] >= 5000UL) {
            memcpy(s2, "---", 4);
        } else {
            sprintf(s2, "%ucm", (unsigned)(st->ultimaDistMm[1] / 10UL));
        }
        sprintf(linha1, "1:%s 2:%s", s1, s2);
        parkrt_lcd_write_line(1, linha1);
#else
        parkrt_lcd_write_line(1, "ParkRT");
#endif
    }
}

void parkrt_registrar_amostra(ParkStats *stats, const AmostraEntrada *a)
{
    if (stats->count < PARKRT_MAX_AMOSTRAS) {
        stats->amostras[stats->count] = *a;
    }
    stats->count++;
    stats->somaLedUs += a->reacaoLedUs;
    stats->somaLcdUs += a->reacaoLcdUs;
    if (a->reacaoLedUs > stats->maxLedUs) stats->maxLedUs = a->reacaoLedUs;
    if (a->reacaoLcdUs > stats->maxLcdUs) stats->maxLcdUs = a->reacaoLcdUs;
    if (a->reacaoLedUs > PARKRT_PRAZO_LED_US) stats->violLed++;
    if (a->reacaoLcdUs > PARKRT_PRAZO_LCD_US) stats->violLcd++;
}

void parkrt_formatar_json(const ParkState *st, uint32_t nowMs, char *outBuf)
{
    sprintf(outBuf,
            "{\"t\":%lu,\"v\":[%u,%u],\"r\":[%u,%u],\"livres\":%u,\"versao\":%lu}\r\n",
            (unsigned long)nowMs,
            (unsigned)st->estado[0],
            (unsigned)st->estado[1],
            (unsigned)parkrt_vaga_reservada(st, 0, nowMs),
            (unsigned)parkrt_vaga_reservada(st, 1, nowMs),
            (unsigned)parkrt_vagas_disponiveis(st, nowMs),
            (unsigned long)st->versao);
}

void parkrt_telemetry_puts(const char *str)
{
    if (str == NULL) return;
    vGalileoPuts(str);
    parkrt_eth_send_str(str);
}

void parkrt_imprimir_relatorio_uart(const char *versaoNome, const ParkStats *stats)
{
    char buf[128];
    uint32_t mediaLed = stats->count ? (stats->somaLedUs / stats->count) : 0;
    uint32_t mediaLcd = stats->count ? (stats->somaLcdUs / stats->count) : 0;
    uint32_t i, n;

    parkrt_telemetry_puts("\r\n================ RELATORIO PARKRT ================\r\n");
    parkrt_delay_ms(3);
    sprintf(buf, "Versao: %s | Amostras E1: %lu\r\n", versaoNome, (unsigned long)stats->count);
    parkrt_telemetry_puts(buf);
    parkrt_delay_ms(3);
    sprintf(buf, "LED Entrada (D_E=50ms): max=%lu us | media=%lu us | viol=%lu\r\n",
            (unsigned long)stats->maxLedUs, (unsigned long)mediaLed, (unsigned long)stats->violLed);
    parkrt_telemetry_puts(buf);
    parkrt_delay_ms(3);
    sprintf(buf, "LCD Entrada (100ms)   : max=%lu us | media=%lu us | viol=%lu\r\n",
            (unsigned long)stats->maxLcdUs, (unsigned long)mediaLcd, (unsigned long)stats->violLcd);
    parkrt_telemetry_puts(buf);
    parkrt_delay_ms(3);
    sprintf(buf, "LCD escrita 1 linha   : ult=%lu us | max=%lu us\r\n",
            (unsigned long)parkrt_lcd_last_write_us(), (unsigned long)parkrt_lcd_max_write_us());
    parkrt_telemetry_puts(buf);
    parkrt_delay_ms(3);
    sprintf(buf, "E2 Sensores: ciclos=%lu | maxJitter=%ld us | ecoTotal=%lu | preemp=%lu | timeout=%lu\r\n",
            (unsigned long)stats->ciclosSens, (long)stats->maxJitterSensUs,
            (unsigned long)stats->leiturasEcoTotal, (unsigned long)stats->leiturasComPreempcao,
            (unsigned long)stats->leiturasTimeout);
    parkrt_telemetry_puts(buf);
    parkrt_delay_ms(3);

    parkrt_telemetry_puts("CSV: idx,led_us,lcd_us,versao,vaga,durante_eco,sensor,timeout\r\n");
    parkrt_delay_ms(3);
    n = (stats->count < PARKRT_MAX_AMOSTRAS) ? stats->count : PARKRT_MAX_AMOSTRAS;
    for (i = 0; i < n; i++) {
        const AmostraEntrada *a = &stats->amostras[i];
        sprintf(buf, "%lu,%lu,%lu,%lu,%d,%u,%u,%u\r\n",
                (unsigned long)i, (unsigned long)a->reacaoLedUs, (unsigned long)a->reacaoLcdUs,
                (unsigned long)a->versaoUsada, (int)a->vagaSugerida,
                (unsigned)a->duranteEco, (unsigned)a->sensorAtivo, (unsigned)a->ecoTimeout);
        parkrt_telemetry_puts(buf);
        parkrt_delay_ms(3);
    }
    parkrt_telemetry_puts("==================================================\r\n");
}

void parkrt_mostrar_resumo_lcd(const ParkStats *stats, uint32_t memLivreBytes)
{
    char l0[24], l1[24];
    sprintf(l0, "N:%lu M:%luus", (unsigned long)stats->count, (unsigned long)stats->maxLedUs);
    sprintf(l1, "V:%lu H:%luB", (unsigned long)stats->violLed, (unsigned long)memLivreBytes);
    parkrt_lcd_write_line(0, l0);
    parkrt_lcd_write_line(1, l1);
}
