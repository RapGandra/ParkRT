/*
 * Driver LCD 16x2 PCF8574T (0x27) por I2C em software nos pinos nativos D11/D12.
 * Mesma logica validada no T5_lcd_softi2c.ino (sem soldar A2 no modulo I2C),
 * agora operando direto nos GPIOs nativos do Quark X1000 (~100 kHz, ~10-15 ms/2 linhas).
 */

#include "lcd_softi2c.h"
#include "galileo_pins.h"
#include <stddef.h>
#include <string.h>

#define LCD_I2C_ADDR  0x27U
#define LCD_RS        0x01U
#define LCD_EN        0x04U
#define LCD_BL        0x08U
#define I2C_HALF_US   5U      /* ~100 kHz no barramento I2C por software */

static char     s_cache[2][17];
static uint32_t s_last_write_us = 0;
static uint32_t s_max_write_us  = 0;

static void prvI2cDelay(void) { parkrt_delay_us(I2C_HALF_US); }

static void prvI2cStart(void)
{
    parkrt_pin_write(PIN_LCD_SDA, 1);
    parkrt_pin_write(PIN_LCD_SCL, 1);
    prvI2cDelay();
    parkrt_pin_write(PIN_LCD_SDA, 0);
    prvI2cDelay();
    parkrt_pin_write(PIN_LCD_SCL, 0);
    prvI2cDelay();
}

static void prvI2cStop(void)
{
    parkrt_pin_write(PIN_LCD_SDA, 0);
    prvI2cDelay();
    parkrt_pin_write(PIN_LCD_SCL, 1);
    prvI2cDelay();
    parkrt_pin_write(PIN_LCD_SDA, 1);
    prvI2cDelay();
}

static void prvI2cWriteByte(uint8_t b)
{
    uint8_t i;
    for (i = 0; i < 8; i++) {
        parkrt_pin_write(PIN_LCD_SDA, (b & 0x80U) ? 1U : 0U);
        prvI2cDelay();
        parkrt_pin_write(PIN_LCD_SCL, 1);
        prvI2cDelay();
        parkrt_pin_write(PIN_LCD_SCL, 0);
        prvI2cDelay();
        b <<= 1;
    }
    /* 9o pulso (ACK): SDA em HIGH (limitado pelo resistor de 330 ohm em serie) */
    parkrt_pin_write(PIN_LCD_SDA, 1);
    prvI2cDelay();
    parkrt_pin_write(PIN_LCD_SCL, 1);
    prvI2cDelay();
    parkrt_pin_write(PIN_LCD_SCL, 0);
    prvI2cDelay();
}

static void prvPcfWrite(uint8_t val)
{
    prvI2cStart();
    prvI2cWriteByte((uint8_t)((LCD_I2C_ADDR << 1) | 0U));
    prvI2cWriteByte(val);
    prvI2cStop();
}

static void prvLcdSend4(uint8_t v)
{
    uint8_t base = (uint8_t)((v | LCD_BL) & (uint8_t)(~LCD_EN));
    prvPcfWrite(base);
    prvPcfWrite((uint8_t)(base | LCD_EN));
    parkrt_delay_us(2);
    prvPcfWrite(base);
    parkrt_delay_us(40);
}

static void prvLcdSend(uint8_t val, uint8_t mode)
{
    prvLcdSend4((uint8_t)((val & 0xF0U) | mode));
    prvLcdSend4((uint8_t)(((val << 4) & 0xF0U) | mode));
}

static void prvLcdCmd(uint8_t c)
{
    prvLcdSend(c, 0);
    if (c <= 0x02U) {
        parkrt_delay_ms(3);
    }
}

void parkrt_lcd_init(void)
{
    s_cache[0][0] = '\0';
    s_cache[1][0] = '\0';
    s_last_write_us = 0;
    s_max_write_us  = 0;

    parkrt_delay_ms(50);
    prvPcfWrite(LCD_BL);
    parkrt_delay_ms(20);
    prvLcdSend4(0x30); parkrt_delay_ms(5);
    prvLcdSend4(0x30); parkrt_delay_ms(2);
    prvLcdSend4(0x30); parkrt_delay_ms(2);
    prvLcdSend4(0x20); parkrt_delay_ms(2); /* modo 4 bits */
    prvLcdCmd(0x28);                       /* 2 linhas, 5x8 */
    prvLcdCmd(0x0C);                       /* display ligado, sem cursor */
    prvLcdCmd(0x06);                       /* incrementa cursor */
    prvLcdCmd(0x01);                       /* limpa */
}

void parkrt_lcd_force_redraw(void)
{
    s_cache[0][0] = '\0';
    s_cache[1][0] = '\0';
}

void parkrt_lcd_write_line(uint8_t row, const char *text)
{
    char buf[17];
    uint8_t i;
    uint32_t t0, dt;

    if (row > 1 || text == NULL) return;

    for (i = 0; i < 16 && text[i] != '\0'; i++) buf[i] = text[i];
    for (; i < 16; i++) buf[i] = ' ';
    buf[16] = '\0';

    if (memcmp(s_cache[row], buf, 16) == 0) return;
    memcpy(s_cache[row], buf, 17);

    t0 = parkrt_micros();
    prvLcdCmd((uint8_t)(0x80U | (row ? 0x40U : 0x00U)));
    for (i = 0; i < 16; i++) {
        prvLcdSend((uint8_t)buf[i], LCD_RS);
    }
    dt = parkrt_micros() - t0;
    s_last_write_us = dt;
    if (dt > s_max_write_us) s_max_write_us = dt;
}

uint32_t parkrt_lcd_last_write_us(void) { return s_last_write_us; }
uint32_t parkrt_lcd_max_write_us(void)  { return s_max_write_us;  }
void     parkrt_lcd_reset_stats(void)   { s_last_write_us = 0; s_max_write_us = 0; }
