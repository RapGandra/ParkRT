#ifndef PARKRT_COMMON_H
#define PARKRT_COMMON_H

#include <stdint.h>

/* =========================================================================
 * Parametros compartilhados entre as versoes FreeRTOS e Laco Sequencial
 * (mesmo hardware, mesmos filtros, mesmo timeout e mesma instrumentacao)
 * ========================================================================= */
#define PARKRT_NUM_VAGAS            2U
#define PARKRT_PERIODO_SENS_MS      300UL
#define PARKRT_PAUSA_SENS_MS        15UL
#define PARKRT_N_FILTRO             3U
#define PARKRT_N_INV_FALHA          5U

#define PARKRT_T_SUBIDA_US          2000UL   /* falha se ECHO nao subir em 2 ms */
#define PARKRT_T_ECO_US             30000UL  /* limite 30 ms (~5 m -> valido e livre) */
#define PARKRT_DIST_MIN_MM          20UL     /* zona morta < 2,0 cm ignorada */

#define PARKRT_LIMIAR_MAQUETE_MM    150UL    /* ocupa < 15,0 cm */
#define PARKRT_HIST_MAQUETE_MM      20UL     /* libera > 17,0 cm */
#define PARKRT_LIMIAR_REAL_MM       1000UL   /* ocupa < 100,0 cm (UFOP) */
#define PARKRT_HIST_REAL_MM         200UL    /* libera > 120,0 cm (UFOP) */

#define PARKRT_RES_MAQUETE_MS       20000UL  /* reserva 20 s na maquete */
#define PARKRT_RES_REAL_MS          60000UL  /* reserva 60 s no estacionamento */
#define PARKRT_MSG_ENTRADA_MS       3000UL   /* mensagem na linha 2 do LCD */
#define PARKRT_IR_MIN_INT_MS        2000UL   /* intervalo minimo entre chegadas */

/* Prazos da Secao 4.2 da proposta (em microssegundos) */
#define PARKRT_PRAZO_LED_US         50000UL  /* D_E = 50 ms (LED de entrada) */
#define PARKRT_PRAZO_LCD_US         100000UL /* D_{E,LCD} = 100 ms */
#define PARKRT_PRAZO_PAINEL_US      1200000UL /* D_P = 1,2 s */

#define PARKRT_MAX_AMOSTRAS         256U

typedef enum {
    VAGA_LIVRE   = 0,
    VAGA_OCUPADA = 1,
    VAGA_FALHA   = 2
} EstadoVaga;

typedef enum {
    LEITURA_LIVRE    = 0,
    LEITURA_OCUPADA  = 1,
    LEITURA_INVALIDA = 2
} TipoLeitura;

typedef struct {
    EstadoVaga  estado[PARKRT_NUM_VAGAS];
    TipoLeitura candidato[PARKRT_NUM_VAGAS];
    uint8_t     contFiltro[PARKRT_NUM_VAGAS];
    uint8_t     contInvalidas[PARKRT_NUM_VAGAS];
    uint32_t    reservaAteMs[PARKRT_NUM_VAGAS];
    uint32_t    ultimaDistMm[PARKRT_NUM_VAGAS];
    uint32_t    versao;
    uint32_t    ultimaAtualizacaoMs;
    char        msgEntrada[17];
    uint32_t    msgEntradaAteMs;
} ParkState;

typedef struct {
    uint32_t reacaoLedUs;     /* t_led - t_evento (us) */
    uint32_t reacaoLcdUs;     /* t_lcd - t_evento (us) */
    uint32_t versaoUsada;     /* versao do estado usado na decisao */
    int8_t   vagaSugerida;    /* 0, 1 ou -1 (LOTADO) */
    uint8_t  duranteEco;      /* 1 se chegou durante leitura HC-SR04 */
    uint8_t  sensorAtivo;     /* 0, 1 ou 0xFF */
    uint8_t  ecoTimeout;      /* 1 se a leitura ativa terminou por timeout */
} AmostraEntrada;

typedef struct {
    uint32_t limiarOcupaMm;
    uint32_t histereseMm;
    uint32_t tempoReservaMs;
    uint8_t  modoReal;
    uint8_t  irNivelObstaculo; /* 0 = LOW (padrao), 1 = HIGH */
    uint8_t  appAtivo;         /* fator experimental: 1 = envia JSON pela UART */
    uint8_t  emMedicao;        /* 1 = log serial desligado durante rodada */
} ParkConfig;

typedef struct {
    AmostraEntrada amostras[PARKRT_MAX_AMOSTRAS];
    uint32_t       count;
    uint32_t       violLed;
    uint32_t       violLcd;
    uint32_t       maxLedUs;
    uint32_t       maxLcdUs;
    uint32_t       somaLedUs;
    uint32_t       somaLcdUs;

    /* Metricas E2 (ciclo de sensores e preempcao durante eco) */
    uint32_t       ciclosSens;
    int32_t        maxJitterSensUs;
    uint32_t       leiturasEcoTotal;
    uint32_t       leiturasComPreempcao;
    uint32_t       leiturasTimeout;
} ParkStats;

/* Estado de aquisicao ativa (para correlacionar E1/E2) */
extern volatile uint8_t  g_eco_em_andamento;
extern volatile uint8_t  g_eco_sensor_idx;
extern volatile uint8_t  g_eco_teve_preempcao;
extern volatile uint8_t  g_eco_ultimo_timeout;

extern ParkConfig g_cfg;
extern ParkStats  g_stats;

void        parkrt_config_default(ParkConfig *cfg);
void        parkrt_state_init(ParkState *st);
void        parkrt_stats_reset(ParkStats *st);

/* Leitura HC-SR04 identica nas duas versoes */
TipoLeitura parkrt_ler_vaga(uint8_t idx, EstadoVaga estadoAtual, uint32_t *distMmOut, uint8_t *timeoutOut);

/* Filtro N=3 + falha + liberacao de reserva */
uint8_t     parkrt_aplicar_filtro(ParkState *st, uint8_t idx, TipoLeitura l, uint32_t distMm, uint32_t nowMs);
uint8_t     parkrt_expirar_reservas(ParkState *st, uint32_t nowMs);
uint8_t     parkrt_vaga_reservada(const ParkState *st, uint8_t idx, uint32_t nowMs);
uint8_t     parkrt_vagas_disponiveis(const ParkState *st, uint32_t nowMs);

/* Decisao atomica de entrada (chamada sob mutex no FreeRTOS ou direta no superloop) */
int8_t      parkrt_decidir_entrada(ParkState *st, uint32_t nowMs, uint32_t *versaoOut);

/* Atualizacao de LEDs e LCD */
void        parkrt_atualizar_leds(const ParkState *st, uint32_t nowMs);
void        parkrt_atualizar_lcd(const ParkState *st, uint32_t nowMs);

/* Registro de amostra E1 em RAM (sem E/S serial) */
void        parkrt_registrar_amostra(ParkStats *stats, const AmostraEntrada *a);

/* Formata linha JSON compativel com app_web/index.html */
void        parkrt_formatar_json(const ParkState *st, uint32_t nowMs, char *outBuf);

/* Envia telemetria/relatorio simultaneamente por UART1 (se FTDI) e Ethernet UDP :5005 */
void        parkrt_telemetry_puts(const char *str);

/* Descarrega relatorio completo de E1/E2 pela UART e Ethernet UDP (fora da medicao) */
void        parkrt_imprimir_relatorio_uart(const char *versaoNome, const ParkStats *stats);
/* Exibe resumo compacto no LCD (util quando rodando sem cabo FTDI) */
void        parkrt_mostrar_resumo_lcd(const ParkStats *stats, uint32_t memLivreBytes);

#endif /* PARKRT_COMMON_H */
