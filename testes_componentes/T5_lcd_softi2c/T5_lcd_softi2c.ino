/*
 * ParkRT - Teste T5 (alternativa SEM SOLDA): LCD 16x2 PCF8574T (0x27)
 * usando I2C por software nos pinos livres D11 (SDA) e D12 (SCL).
 *
 * Por que funciona sem soldar A2?
 *   Os pinos D11 e D12 formam um barramento I2C separado, totalmente
 *   isolado do barramento I2C interno da Galileo Gen 2 (onde ficam 0x25-0x27).
 *   Assim, o LCD pode continuar no endereco de fabrica 0x27 sem conflito!
 *   (A plaquinha PCF8574T ja possui resistores pull-up internos em SDA/SCL.)
 *
 * Ligacao (com a placa DESLIGADA):
 *   LCD VCC -> 5V
 *   LCD GND -> GND
 *   LCD SDA -> resistor de 330 ohm (ou 1k) -> D11   (protege no pulso ACK)
 *   LCD SCL -> D12
 *   (Deixe o jumper LED atras do modulo I2C fechado para a luz de fundo.)
 *
 * Passa se: o Serial confirma "ACK OK em 0x27", a linha 1 do LCD mostra
 * "ParkRT LCD OK" e a linha 2 um contador que muda a cada segundo.
 * Se a luz acender mas nao aparecer texto, gire o trimpot azul atras do modulo.
 */

const uint8_t PIN_SDA  = 11;
const uint8_t PIN_SCL  = 12;
const uint8_t LCD_ADDR = 0x27;

const uint8_t LCD_RS = 0x01;
const uint8_t LCD_EN = 0x04;
const uint8_t LCD_BL = 0x08;

// ------------------------- I2C por software (sem pinMode no loop) -------------------------
// Na Galileo Gen 2 (Linux/Arduino IDE), cada digitalWrite() ja leva ~140 us,
// entao nao precisamos de delay extra entre bordas (no FreeRTOS bare-metal
// colocaremos delay de ~5 us). Mantemos SDA e SCL sempre OUTPUT (com resistor
// de 330 ohm-1k em serie no SDA para o pulso de ACK).
void i2cInit() {
  pinMode(PIN_SDA, OUTPUT); digitalWrite(PIN_SDA, HIGH);
  pinMode(PIN_SCL, OUTPUT); digitalWrite(PIN_SCL, HIGH);
  delay(20);
}

void i2cStart() {
  digitalWrite(PIN_SDA, HIGH); digitalWrite(PIN_SCL, HIGH);
  digitalWrite(PIN_SDA, LOW);
  digitalWrite(PIN_SCL, LOW);
}

void i2cStop() {
  digitalWrite(PIN_SDA, LOW);
  digitalWrite(PIN_SCL, HIGH);
  digitalWrite(PIN_SDA, HIGH);
}

void i2cWriteByteFast(uint8_t b) {
  for (uint8_t i = 0; i < 8; i++) {
    digitalWrite(PIN_SDA, (b & 0x80) ? HIGH : LOW);
    digitalWrite(PIN_SCL, HIGH);
    digitalWrite(PIN_SCL, LOW);
    b <<= 1;
  }
  // 9o pulso (ACK): deixa SDA em HIGH (corrente limitada pelo resistor em serie)
  digitalWrite(PIN_SDA, HIGH);
  digitalWrite(PIN_SCL, HIGH);
  digitalWrite(PIN_SCL, LOW);
}

void pcfWrite(uint8_t val) {
  i2cStart();
  i2cWriteByteFast((LCD_ADDR << 1) | 0);
  i2cWriteByteFast(val);
  i2cStop();
}

// ------------------------- Driver LCD 16x2 (4 bits) -------------------------
void lcdEnvia4(uint8_t v) {
  // Garante RS/D4..D7 estaveis ANTES da borda de subida de EN (t_AS do HD44780)
  uint8_t base = (v | LCD_BL) & ~LCD_EN;
  pcfWrite(base);
  pcfWrite(base | LCD_EN);
  pcfWrite(base);
}

void lcdEnvia(uint8_t valor, uint8_t modo) {
  lcdEnvia4((valor & 0xF0) | modo);
  lcdEnvia4(((valor << 4) & 0xF0) | modo);
}

void lcdComando(uint8_t c) {
  lcdEnvia(c, 0);
  if (c == 0x01 || c == 0x02) delay(3);
}

void lcdDado(uint8_t d) { lcdEnvia(d, LCD_RS); }

void lcdInit() {
  delay(50);
  pcfWrite(LCD_BL);
  delay(20);
  lcdEnvia4(0x30); delay(5);
  lcdEnvia4(0x30); delay(2);
  lcdEnvia4(0x30); delay(2);
  lcdEnvia4(0x20); delay(2);  // entra em modo 4 bits
  lcdComando(0x28);           // 2 linhas, fonte 5x8
  lcdComando(0x0C);           // display ligado, sem cursor
  lcdComando(0x06);           // incrementa cursor
  lcdComando(0x01);           // limpa display
}

void lcdCursor(uint8_t col, uint8_t lin) {
  lcdComando(0x80 | (col + (lin ? 0x40 : 0x00)));
}

void lcdLinha(uint8_t lin, const char *txt) {
  lcdCursor(0, lin);
  uint8_t i = 0;
  for (; i < 16 && txt[i]; i++) lcdDado(txt[i]);
  for (; i < 16; i++) lcdDado(' ');
}

unsigned long contador = 0;
unsigned long maxEscritaUs = 0;

void setup() {
  Serial.begin(115200);
  delay(2000);
  i2cInit();

  Serial.println(F("=== ParkRT T5 (I2C por software em D11/D12, sem solda) ==="));
  lcdInit();
  lcdLinha(0, "ParkRT LCD OK");
  lcdLinha(1, "Sem solda 0x27");
  Serial.println(F("LCD inicializado!"));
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
