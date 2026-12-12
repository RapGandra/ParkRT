/*
 * ParkRT - Teste T0: placa Intel Galileo Gen 2, upload e Monitor Serial
 *
 * O que verifica:
 *  - o upload pela IDE Arduino funciona;
 *  - o Monitor Serial (115200) recebe mensagens pela porta USB client;
 *  - o LED onboard (pino 13) pisca a cada 500 ms;
 *  - micros()/millis() avancam de forma coerente.
 *
 * Passa se: o LED pisca e o Monitor Serial mostra uma linha por segundo,
 * com "dt" proximo de 1000 ms.
 */

const uint8_t PIN_LED_ONBOARD = 13;

unsigned long ultimoPrint = 0;
unsigned long contador = 0;

void setup() {
  pinMode(PIN_LED_ONBOARD, OUTPUT);
  Serial.begin(115200);
  delay(2000);  // tempo para abrir o Monitor Serial
  Serial.println(F("=== ParkRT T0: placa OK, Monitor Serial OK ==="));
}

void loop() {
  digitalWrite(PIN_LED_ONBOARD, (millis() / 500) % 2);

  unsigned long agora = millis();
  if (agora - ultimoPrint >= 1000) {
    unsigned long dt = agora - ultimoPrint;
    ultimoPrint = agora;
    contador++;
    Serial.print(F("T0 #"));
    Serial.print(contador);
    Serial.print(F("  millis="));
    Serial.print(agora);
    Serial.print(F("  micros="));
    Serial.print(micros());
    Serial.print(F("  dt="));
    Serial.print(dt);
    Serial.println(F(" ms"));
  }
}
