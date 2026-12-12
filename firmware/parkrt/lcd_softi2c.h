#ifndef PARKRT_LCD_SOFTI2C_H
#define PARKRT_LCD_SOFTI2C_H

#include <stdint.h>

void     parkrt_lcd_init(void);
void     parkrt_lcd_write_line(uint8_t row, const char *text);
void     parkrt_lcd_force_redraw(void);
uint32_t parkrt_lcd_last_write_us(void);
uint32_t parkrt_lcd_max_write_us(void);
void     parkrt_lcd_reset_stats(void);

#endif /* PARKRT_LCD_SOFTI2C_H */
