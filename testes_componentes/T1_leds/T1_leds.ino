/*
 * ParkRT - Teste T1: 4 LEDs das 2 vagas + LED onboard (D13) da entrada
 *
 * Ligacao (cada LED externo com resistor de 330 ohm em serie, catodo no GND):
 *   Vaga 1 : verde D7, vermelho D8
 *   Vaga 2 : verde D9, vermelho D6
 *   Entrada: LED onboard da Galileo (D13, nao precisa de fio)
 *
 * Funcionamento:
 *   - acende um LED por vez, na ordem da tabela, e informa no Serial qual
 *     deveria estar aceso;
 *   - depois acende todos juntos por 2 s e apaga todos por 1 s.
 *   - Comandos pelo Monitor Serial: 'p' pausa/continua a sequencia.
 *
 * Passa se: cada LED acende sozinho, na cor e posicao indicadas no Serial.
 */

struct Led { uint8_t pino; const char *nome; };

const Led LEDS[] = {
  {7,  "Vaga 1 VERDE"},
  {8,  "Vaga 1 VERMELHO"},
  {9,  "Vaga 2 VERDE"},
  {6,  "Vaga 2 VERMELHO"},
  {13, "Entrada (LED onboard D13)"},
};
const uint8_t N_LEDS = sizeof(LEDS) / sizeof(LEDS[0]);

bool pausado = false;

void todos(uint8_t nivel) {
  for (uint8_t i = 0; i < N_LEDS; i++) digitalWrite(LEDS[i].pino, nivel);
}

void esperar(unsigned long ms) {
  unsigned long t0 = millis();
  while (millis() - t0 < ms || pausado) {
    if (Serial.available()) {
      char c = Serial.read();
      if (c == 'p') {
        pausado = !pausado;
        Serial.println(pausado ? F("[pausado]") : F("[continuando]"));
      }
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(2000);
  for (uint8_t i = 0; i < N_LEDS; i++) {
    pinMode(LEDS[i].pino, OUTPUT);
    digitalWrite(LEDS[i].pino, LOW);
  }
  Serial.println(F("=== ParkRT T1: teste dos LEDs ('p' pausa) ==="));
}

void loop() {
  for (uint8_t i = 0; i < N_LEDS; i++) {
    todos(LOW);
    digitalWrite(LEDS[i].pino, HIGH);
    Serial.print(F("Aceso agora: "));
    Serial.print(LEDS[i].nome);
    Serial.print(F(" (pino "));
    Serial.print(LEDS[i].pino);
    Serial.println(F(")"));
    esperar(1000);
  }
  Serial.println(F("Todos acesos"));
  todos(HIGH);
  esperar(2000);
  Serial.println(F("Todos apagados"));
  todos(LOW);
  esperar(1000);
}
