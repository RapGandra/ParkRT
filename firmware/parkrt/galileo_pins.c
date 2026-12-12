/*
 * Driver de GPIO nativo para Intel Galileo Gen 2 (D2..D13)
 * Mapeamento verificado a partir da tabela oficial intel_galileo_rev_g.c (MRAA)
 * e do BSP oficial Intel GPIO_I2C.c.
 *
 * Faixas de Linux GPIO da Galileo Gen 2:
 *   0..1   -> Quark Legacy GPIO Core-Well   (bit = gpio)
 *   2..7   -> Quark Legacy GPIO Resume-Well (bit = gpio - 2)
 *   8..15  -> Quark IOH GPIO                (bit = gpio - 8)
 *   16..31 -> PCAL9535A EXP0 (0x25)         (bit = gpio - 16)
 *   32..47 -> PCAL9535A EXP1 (0x26)         (bit = gpio - 32)
 *   48..63 -> PCAL9535A EXP2 (0x27)         (bit = gpio - 48)
 *   64..79 -> PCA9685 PWM    (0x47)         (canal = gpio - 64; 0 = GPIO mode)
 */

#include "galileo_pins.h"
#include "GPIO_I2C.h"

#define PCA9685_SLAVE_ADDR  0x47U
#define QUARK_CPU_MHZ       400ULL

static uint64_t s_tsc_boot = 0;

typedef enum {
    BANK_NONE = 0,
    BANK_CORE,
    BANK_SUS,
    BANK_IOH,
    BANK_EXP1
} PinBank;

typedef struct {
    PinBank bank;
    uint8_t bit;
    int8_t  oe_gpio;    /* pino Linux do PCAL9535A para OE_N (0=OUT, 1=IN), ou -1 */
    int8_t  pu_gpio;    /* pino Linux do PCAL9535A para pull-up (configurar como INPUT) */
    int8_t  mux_gpio;   /* pino Linux extra no PCAL9535A (colocar em LOW para GPIO), ou -1 */
} GalileoPinMap;

/* Indice = numero do pino Arduino (0..13) */
static const GalileoPinMap s_pin_map[14] = {
    /* D0  */ { BANK_NONE, 0, -1, -1, -1 },
    /* D1  */ { BANK_NONE, 0, -1, -1, -1 },
    /* D2  -> pinmap 13 (IOH 5),  OE=34, PU=35, PCA77=0 */
    { BANK_IOH,  5, 34, 35, -1 },
    /* D3  -> pinmap 14 (IOH 6),  OE=16, PU=17, PCA76=0, PCA64=0 */
    { BANK_IOH,  6, 16, 17, -1 },
    /* D4  -> pinmap 6  (SUS 4),  OE=36, PU=37 */
    { BANK_SUS,  4, 36, 37, -1 },
    /* D5  -> pinmap 0  (CORE 0), OE=18, PU=19, PCA66=0 */
    { BANK_CORE, 0, 18, 19, -1 },
    /* D6  -> pinmap 1  (CORE 1), OE=20, PU=21, PCA68=0 */
    { BANK_CORE, 1, 20, 21, -1 },
    /* D7  -> pinmap 38 (EXP1 6), sem OE, PU=39 */
    { BANK_EXP1, 6, -1, 39, -1 },
    /* D8  -> pinmap 40 (EXP1 8), sem OE, PU=41 */
    { BANK_EXP1, 8, -1, 41, -1 },
    /* D9  -> pinmap 4  (SUS 2),  OE=22, PU=23, PCA70=0 */
    { BANK_SUS,  2, 22, 23, -1 },
    /* D10 -> pinmap 10 (IOH 2),  OE=26, PU=27, PCA74=0 */
    { BANK_IOH,  2, 26, 27, -1 },
    /* D11 -> pinmap 5  (SUS 3),  OE=24, PU=25, MUX=44(0), PCA72=0 */
    { BANK_SUS,  3, 24, 25, 44 },
    /* D12 -> pinmap 15 (IOH 7),  OE=42, PU=43 */
    { BANK_IOH,  7, 42, 43, -1 },
    /* D13 -> pinmap 7  (SUS 5),  OE=30, PU=31, MUX=46(0) */
    { BANK_SUS,  5, 30, 31, 46 }
};

static void prvSetExpanderLinuxGpio(int8_t linux_gpio, uint8_t is_input, uint8_t level)
{
    uint32_t addr;
    uint32_t bit;
    if (linux_gpio < 16 || linux_gpio > 63) return;
    if (linux_gpio < 32) {
        addr = GALILEO_GEN2_IOEXP0_7BIT_SLAVE_ADDR;
        bit  = (uint32_t)(linux_gpio - 16);
    } else if (linux_gpio < 48) {
        addr = GALILEO_GEN2_IOEXP1_7BIT_SLAVE_ADDR;
        bit  = (uint32_t)(linux_gpio - 32);
    } else {
        addr = GALILEO_GEN2_IOEXP2_7BIT_SLAVE_ADDR;
        bit  = (uint32_t)(linux_gpio - 48);
    }
    vGalileoPcal9555ConfigPin(addr, bit, is_input, level, 0);
}

/* Coloca todos os 16 canais do PCA9685 (0x47) em nivel LOW (0) para rotear muxes para GPIO */
static void prvInitPca9685AllLow(void)
{
    uint8_t cmd[2];
    /* MODE1 (0x00) = 0x00 (acorda o chip) */
    cmd[0] = 0x00; cmd[1] = 0x00;
    vGalileoI2CWriteRaw(PCA9685_SLAVE_ADDR, cmd, 2);
    /* ALL_LED_ON_L/H = 0x00, ALL_LED_OFF_L = 0x00, ALL_LED_OFF_H = 0x10 (FULL OFF = LOW) */
    cmd[0] = 0xFA; cmd[1] = 0x00; vGalileoI2CWriteRaw(PCA9685_SLAVE_ADDR, cmd, 2);
    cmd[0] = 0xFB; cmd[1] = 0x00; vGalileoI2CWriteRaw(PCA9685_SLAVE_ADDR, cmd, 2);
    cmd[0] = 0xFC; cmd[1] = 0x00; vGalileoI2CWriteRaw(PCA9685_SLAVE_ADDR, cmd, 2);
    cmd[0] = 0xFD; cmd[1] = 0x10; vGalileoI2CWriteRaw(PCA9685_SLAVE_ADDR, cmd, 2);
}

void parkrt_pin_mode(uint8_t dpin, uint8_t is_output)
{
    if (dpin < 2 || dpin > 13) return;
    const GalileoPinMap *m = &s_pin_map[dpin];

    /* Desabilita pull-up externo (coloca pino PU em INPUT sem pull-up) */
    if (m->pu_gpio >= 0) {
        prvSetExpanderLinuxGpio(m->pu_gpio, 1, 0);
    }
    /* Roteia mux para funcao GPIO (nivel 0) */
    if (m->mux_gpio >= 0) {
        prvSetExpanderLinuxGpio(m->mux_gpio, 0, 0);
    }
    /* Configura direcao do level-shifter (OE_N: 0 = OUTPUT, 1 = INPUT) */
    if (m->oe_gpio >= 0) {
        prvSetExpanderLinuxGpio(m->oe_gpio, 0, is_output ? 0 : 1);
    }

    /* Configura direcao no controlador nativo do SoC (ou EXP1 para D7/D8) */
    switch (m->bank) {
        case BANK_CORE:
            vGalileoLegacyGpioSetDir(0, m->bit, is_output ? GPIO_OUTPUT : GPIO_INPUT);
            break;
        case BANK_SUS:
            vGalileoLegacyGpioSetDir(1, m->bit, is_output ? GPIO_OUTPUT : GPIO_INPUT);
            break;
        case BANK_IOH:
            vGalileoSetGPIOBitDirection(m->bit, is_output ? GPIO_OUTPUT : GPIO_INPUT);
            break;
        case BANK_EXP1:
            vGalileoPcal9555ConfigPin(GALILEO_GEN2_IOEXP1_7BIT_SLAVE_ADDR,
                                      m->bit, is_output ? 0 : 1, 0, 0);
            break;
        default:
            break;
    }
}

void parkrt_pin_write(uint8_t dpin, uint8_t level)
{
    if (dpin < 2 || dpin > 13) return;
    const GalileoPinMap *m = &s_pin_map[dpin];
    uint8_t lv = level ? HIGH : LOW;

    switch (m->bank) {
        case BANK_CORE:
            vGalileoLegacyGpioSetLevel(0, m->bit, lv);
            break;
        case BANK_SUS:
            vGalileoLegacyGpioSetLevel(1, m->bit, lv);
            break;
        case BANK_IOH:
            vGalileoSetGPIOBitLevel(m->bit, lv);
            break;
        case BANK_EXP1:
            vGalileoPcal9555WriteBit(GALILEO_GEN2_IOEXP1_7BIT_SLAVE_ADDR, m->bit, lv);
            break;
        default:
            break;
    }
}

uint8_t parkrt_pin_read(uint8_t dpin)
{
    if (dpin < 2 || dpin > 13) return 0;
    const GalileoPinMap *m = &s_pin_map[dpin];

    switch (m->bank) {
        case BANK_CORE:
            return ucGalileoLegacyGpioGetLevel(0, m->bit);
        case BANK_SUS:
            return ucGalileoLegacyGpioGetLevel(1, m->bit);
        case BANK_IOH:
            return ucGalileoGetGPIOBitLevel(m->bit);
        default:
            return 0;
    }
}

void parkrt_pins_init(void)
{
    s_tsc_boot = ullGalileoRdtsc();

    /* Coloca todos os muxes do PCA9685 em modo GPIO (LOW) */
    prvInitPca9685AllLow();

    /* Entradas */
    parkrt_pin_mode(PIN_IR_ENTRADA, PARKRT_PIN_INPUT);
    parkrt_pin_mode(PIN_V1_ECHO,    PARKRT_PIN_INPUT);
    parkrt_pin_mode(PIN_V2_ECHO,    PARKRT_PIN_INPUT);

    /* Saidas: TRIG dos HC-SR04 */
    parkrt_pin_mode(PIN_V1_TRIG, PARKRT_PIN_OUTPUT); parkrt_pin_write(PIN_V1_TRIG, 0);
    parkrt_pin_mode(PIN_V2_TRIG, PARKRT_PIN_OUTPUT); parkrt_pin_write(PIN_V2_TRIG, 0);

    /* Saidas: 4 LEDs das vagas + LED onboard D13 */
    parkrt_pin_mode(PIN_V1_LED_VERDE, PARKRT_PIN_OUTPUT); parkrt_pin_write(PIN_V1_LED_VERDE, 0);
    parkrt_pin_mode(PIN_V1_LED_VERM,  PARKRT_PIN_OUTPUT); parkrt_pin_write(PIN_V1_LED_VERM,  0);
    parkrt_pin_mode(PIN_V2_LED_VERDE, PARKRT_PIN_OUTPUT); parkrt_pin_write(PIN_V2_LED_VERDE, 0);
    parkrt_pin_mode(PIN_V2_LED_VERM,  PARKRT_PIN_OUTPUT); parkrt_pin_write(PIN_V2_LED_VERM,  0);
    parkrt_pin_mode(PIN_ENT_LED,      PARKRT_PIN_OUTPUT); parkrt_pin_write(PIN_ENT_LED,      0);

    /* Saidas: LCD soft-I2C em D11/D12 */
    parkrt_pin_mode(PIN_LCD_SDA, PARKRT_PIN_OUTPUT); parkrt_pin_write(PIN_LCD_SDA, 1);
    parkrt_pin_mode(PIN_LCD_SCL, PARKRT_PIN_OUTPUT); parkrt_pin_write(PIN_LCD_SCL, 1);
}

uint64_t parkrt_rdtsc(void)
{
    return ullGalileoRdtsc();
}

uint32_t parkrt_micros(void)
{
    return (uint32_t)((ullGalileoRdtsc() - s_tsc_boot) / QUARK_CPU_MHZ);
}

uint32_t parkrt_millis(void)
{
    return (uint32_t)((ullGalileoRdtsc() - s_tsc_boot) / (QUARK_CPU_MHZ * 1000ULL));
}

void parkrt_delay_us(uint32_t us)
{
    uint64_t start = ullGalileoRdtsc();
    uint64_t wait  = (uint64_t)us * QUARK_CPU_MHZ;
    while ((ullGalileoRdtsc() - start) < wait) {
        /* espera ativa precisa via RDTSC */
    }
}

void parkrt_delay_ms(uint32_t ms)
{
    parkrt_delay_us(ms * 1000UL);
}
