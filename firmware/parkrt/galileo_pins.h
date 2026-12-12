#ifndef PARKRT_GALILEO_PINS_H
#define PARKRT_GALILEO_PINS_H

#include <stdint.h>

/* Mapeamento fisico do ParkRT na Intel Galileo Gen 2 (2 vagas + 4 LEDs + IR + LCD sem solda) */
#define PIN_IR_ENTRADA      2   /* IOH GPIO bit 5  (nativo) */
#define PIN_V1_ECHO         3   /* IOH GPIO bit 6  (nativo) */
#define PIN_V1_TRIG         4   /* Legacy SUS bit 4 (nativo) */
#define PIN_V2_ECHO         5   /* Legacy CORE bit 0 (nativo) */
#define PIN_V2_LED_VERM     6   /* Legacy CORE bit 1 (nativo) */
#define PIN_V1_LED_VERDE    7   /* EXP1 (0x26) bit 6 */
#define PIN_V1_LED_VERM     8   /* EXP1 (0x26) bit 8 */
#define PIN_V2_LED_VERDE    9   /* Legacy SUS bit 2 (nativo) */
#define PIN_V2_TRIG         10  /* IOH GPIO bit 2  (nativo) */
#define PIN_LCD_SDA         11  /* Legacy SUS bit 3 (nativo, com resistor 330 ohm) */
#define PIN_LCD_SCL         12  /* IOH GPIO bit 7  (nativo) */
#define PIN_ENT_LED         13  /* Legacy SUS bit 5 (LED onboard L, nativo) */

#define PARKRT_PIN_INPUT    0
#define PARKRT_PIN_OUTPUT   1

/* Inicializa expansores, muxes PCA9685/PCAL9535A e direcao de todos os pinos D2..D13 */
void     parkrt_pins_init(void);
void     parkrt_pin_mode(uint8_t dpin, uint8_t is_output);
void     parkrt_pin_write(uint8_t dpin, uint8_t level);
uint8_t  parkrt_pin_read(uint8_t dpin);

/* Temporizacao de alta resolucao via RDTSC (Intel Quark X1000 @ 400 MHz) */
uint64_t parkrt_rdtsc(void);
uint32_t parkrt_micros(void);
uint32_t parkrt_millis(void);
void     parkrt_delay_us(uint32_t us);
void     parkrt_delay_ms(uint32_t ms);

#endif /* PARKRT_GALILEO_PINS_H */
