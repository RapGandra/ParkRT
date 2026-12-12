/*
 * ParkRT - Teste T4: varredura do barramento I2C
 *
 * ATENCAO (Galileo Gen 2): o barramento I2C dos pinos SDA/SCL e o mesmo
 * usado pelos chips internos da placa (expansores de E/S e controlador PWM).
 * Por isso, faca a varredura DUAS vezes:
 *   1) SEM o LCD conectado  -> anote os enderecos internos da placa;
 *   2) COM o LCD conectado  -> o endereco NOVO que aparecer e o do LCD.
 *
 * Se o seu modulo LCD usar um endereco que ja aparece na varredura 1
 * (por exemplo 0x27), ha conflito com um chip interno: NAO use o LCD
 * nesse endereco. Mude o endereco do modulo (jumpers A0/A1/A2 da placa
 * PCF8574) ou use um modulo PCF8574A (enderecos 0x38-0x3F).
 *
 * Ligacao do LCD: VCC -> 5V, GND -> GND, SDA -> SDA, SCL -> SCL.
 * Envie qualquer caractere no Monitor Serial para repetir a varredura.
 */

#include <Wire.h>

void varrer() {
  Serial.println(F("Varrendo enderecos 0x03 a 0x77..."));
  uint8_t encontrados = 0;
  for (uint8_t addr = 0x03; addr <= 0x77; addr++) {
    Wire.beginTransmission(addr);
    uint8_t erro = Wire.endTransmission();
    if (erro == 0) {
      Serial.print(F("  dispositivo em 0x"));
      if (addr < 16) Serial.print('0');
      Serial.println(addr, HEX);
      encontrados++;
    }
  }
  Serial.print(F("Total: "));
  Serial.println(encontrados);
  Serial.println(F("(envie qualquer tecla para varrer de novo)"));
}

void setup() {
  Serial.begin(115200);
  delay(2000);
  Wire.begin();
  Serial.println(F("=== ParkRT T4: scanner I2C ==="));
  varrer();
}

void loop() {
  if (Serial.available()) {
    while (Serial.available()) Serial.read();
    varrer();
  }
}
