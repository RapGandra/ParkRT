/*
 * ParkRT - Teste T5: display LCD 16x2 com modulo I2C (PCF8574)
 *
 * Antes deste teste, rode o T4 e ajuste LCD_ADDR abaixo para o endereco
 * NOVO que apareceu ao conectar o LCD (que nao seja de um chip interno).
 *
 * O driver do LCD esta neste arquivo (sem bibliotecas externas), para
 * evitar incompatibilidades de bibliotecas AVR com a Galileo (x86) e para
 * ser reaproveitado depois no firmware com FreeRTOS.
 *
 * Mapeamento padrao dos modulos PCF8574: P0=RS P1=RW P2=EN P3=luz P4..P7=D4..D7
 *
 * Passa se: a linha 1 mostra "ParkRT LCD OK" e a linha 2 um contador que
 * muda a cada segundo. Se a luz acender mas nao aparecer texto, gire o
 * trimpot de contraste atras do modulo.
 *
 * O Serial mostra quanto tempo leva para escrever as duas linhas (C_LCD),
 * valor usado no calculo do prazo do painel na proposta.
 */

#include <Wire.h>

uint8_t LCD_ADDR = 0x23;   // <-- 0x23 apos fechar A2 no PCF8574T (confirme com T4)

const uint8_t LCD_RS = 0x01;
const uint8_t LCD_EN = 0x04;
const uint8_t LCD_BL = 0x08;

void lcdExpander(uint8_t v) {
  Wire.beginTransmission(LCD_ADDR);
  Wire.write(v | LCD_BL);
  Wire.endTransmission();
}

void lcdPulso(uint8_t v) {
  lcdExpander(v | LCD_EN);
  delayMicroseconds(1);
  lcdExpander(v & ~LCD_EN);
  delayMicroseconds(50);
}

void lcdEnvia4(uint8_t v) {
  lcdExpander(v);
  lcdPulso(v);
}

void lcdEnvia(uint8_t valor, uint8_t modo) {
  lcdEnvia4((valor & 0xF0) | modo);
  lcdEnvia4(((valor << 4) & 0xF0) | modo);
}

void lcdComando(uint8_t c) {
  lcdEnvia(c, 0);
  if (c == 0x01 || c == 0x02) delay(2);
}

void lcdDado(uint8_t d) { lcdEnvia(d, LCD_RS); }

void lcdInit() {
  delay(50);
  lcdExpander(0);
  delay(10);
  lcdEnvia4(0x30); delay(5);
  lcdEnvia4(0x30); delayMicroseconds(150);
  lcdEnvia4(0x30); delayMicroseconds(150);
  lcdEnvia4(0x20);               // modo 4 bits
  lcdComando(0x28);              // 2 linhas, fonte 5x8
  lcdComando(0x0C);              // display ligado, sem cursor
  lcdComando(0x06);              // incrementa cursor
  lcdComando(0x01);              // limpa
}

void lcdCursor(uint8_t col, uint8_t lin) {
  lcdComando(0x80 | (col + (lin ? 0x40 : 0x00)));
}

// Escreve a linha inteira (16 colunas), completando com espacos
void lcdLinha(uint8_t lin, const char *txt) {
  lcdCursor(0, lin);
  uint8_t i = 0;
  for (; i < 16 && txt[i]; i++) lcdDado(txt[i]);
  for (; i < 16; i++) lcdDado(' ');
}

bool lcdPresente() {
  Wire.beginTransmission(LCD_ADDR);
  return Wire.endTransmission() == 0;
}

unsigned long contador = 0;
unsigned long maxEscritaUs = 0;

void setup() {
  Serial.begin(115200);
  delay(2000);
  Wire.begin();
  Serial.println(F("=== ParkRT T5: LCD 16x2 I2C ==="));

  if (LCD_ADDR >= 0x25 && LCD_ADDR <= 0x27) {
    Serial.println(F("AVISO: 0x25-0x27 podem ser chips internos da Galileo Gen 2."));
    Serial.println(F("Confirme com o T4 (sem e com LCD) antes de continuar."));
  }
  if (!lcdPresente()) {
    Serial.print(F("ERRO: nada respondeu em 0x"));
    Serial.println(LCD_ADDR, HEX);
    Serial.println(F("Verifique fios SDA/SCL/5V/GND e o endereco (rode o T4)."));
    return;
  }
  lcdInit();
  lcdLinha(0, "ParkRT LCD OK");
  lcdLinha(1, "Iniciando...");
  Serial.println(F("LCD inicializado."));
}

void loop() {
  static unsigned long tUlt = 0;
  if (millis() - tUlt < 1000) return;
  tUlt = millis();
  contador++;

  char linha[17];
  snprintf(linha, sizeof(linha), "Contador: %lu", contador);

  unsigned long t0 = micros();
  lcdLinha(0, "ParkRT LCD OK");
  lcdLinha(1, linha);
  unsigned long dt = micros() - t0;
  if (dt > maxEscritaUs) maxEscritaUs = dt;

  Serial.print(F("escrita 2 linhas = "));
  Serial.print(dt);
  Serial.print(F(" us   (max "));
  Serial.print(maxEscritaUs);
  Serial.println(F(" us)"));
}
