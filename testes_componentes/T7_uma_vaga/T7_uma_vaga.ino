/*
 * ParkRT - Simulacao de 1 vaga sendo ocupada (logica oficial da proposta)
 *
 * Ligacao:
 *   HC-SR04 Vaga 1 : VCC -> 5V, GND -> GND, TRIG -> D4, ECHO -> D3
 *   LED verde      : D7 -> resistor 330 ohm -> anodo (+) -> catodo (-) -> GND
 *   LED vermelho   : D8 -> resistor 330 ohm -> anodo (+) -> catodo (-) -> GND
 *   (O LED onboard D13 tambem acende quando a vaga estiver OCUPADA, caso
 *    ainda nao tenha ligado os LEDs externos.)
 *
 * Logica (identica a Secao 4 da proposta):
 *   - Leitura periodica a cada 300 ms (T_S = 300 ms);
 *   - Limite de subida do ECHO = 2000 us (falha se nao subir);
 *   - Limite de descida do ECHO = 30000 us (~5 m -> valido e LIVRE);
 *   - Filtro de confirmacao: N = 3 leituras validas consecutivas iguais;
 *   - 5 leituras invalidas consecutivas -> estado FALHA (LEDs piscando).
 *
 * Comandos no Monitor Serial (115200 baud):
 *   '+' : aumenta o limiar em 2 cm
 *   '-' : diminui o limiar em 2 cm
 */

const uint8_t PIN_TRIG      = 4;
const uint8_t PIN_ECHO      = 3;
const uint8_t PIN_LED_VERDE = 7;
const uint8_t PIN_LED_VERM  = 8;
const uint8_t PIN_LED_BOARD = 13;

const unsigned long PERIODO_MS        = 300;
const uint8_t       N_FILTRO          = 3;
const uint8_t       N_INVALIDAS_FALHA = 5;
const unsigned long T_SUBIDA_US       = 2000;
const unsigned long T_ECO_US          = 30000;

float limiarCm = 15.0;  // ajuste com '+' e '-' conforme a maquete

enum EstadoVaga { LIVRE = 0, OCUPADA = 1, FALHA = 2 };
enum Leitura    { L_LIVRE, L_OCUPADA, L_INVALIDA };

EstadoVaga estado      = LIVRE;
Leitura    candidato   = L_LIVRE;
uint8_t    contFiltro  = 0;
uint8_t    contInv     = 0;
unsigned long tCiclo   = 0;
unsigned long tInicioMudanca = 0;

const char* nomeEstado(EstadoVaga e) {
  if (e == LIVRE)   return "LIVRE";
  if (e == OCUPADA) return "OCUPADA";
  return "FALHA";
}

Leitura lerSensor(float &distCm) {
  unsigned long tw = micros();
  while (digitalRead(PIN_ECHO) == HIGH && micros() - tw < 40000) {}

  digitalWrite(PIN_TRIG, LOW);
  delayMicroseconds(4);
  digitalWrite(PIN_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);

  unsigned long t0 = micros();
  while (digitalRead(PIN_ECHO) == LOW) {
    if (micros() - t0 > T_SUBIDA_US) { distCm = -1.0; return L_INVALIDA; }
  }
  unsigned long t1 = micros();
  while (digitalRead(PIN_ECHO) == HIGH) {
    if (micros() - t1 > T_ECO_US) { distCm = 999.0; return L_LIVRE; }
  }
  distCm = (micros() - t1) / 58.0;
  return (distCm < limiarCm) ? L_OCUPADA : L_LIVRE;
}

void atualizarLeds() {
  if (estado == FALHA) {
    bool pisca = (millis() / 250) % 2;
    digitalWrite(PIN_LED_VERDE, pisca);
    digitalWrite(PIN_LED_VERM,  pisca);
    digitalWrite(PIN_LED_BOARD, pisca);
  } else if (estado == LIVRE) {
    digitalWrite(PIN_LED_VERDE, HIGH);
    digitalWrite(PIN_LED_VERM,  LOW);
    digitalWrite(PIN_LED_BOARD, LOW);
  } else {
    digitalWrite(PIN_LED_VERDE, LOW);
    digitalWrite(PIN_LED_VERM,  HIGH);
    digitalWrite(PIN_LED_BOARD, HIGH);
  }
}

void setup() {
  Serial.begin(115200);
  delay(2000);
  pinMode(PIN_TRIG,      OUTPUT); digitalWrite(PIN_TRIG, LOW);
  pinMode(PIN_ECHO,      INPUT);
  pinMode(PIN_LED_VERDE, OUTPUT);
  pinMode(PIN_LED_VERM,  OUTPUT);
  pinMode(PIN_LED_BOARD, OUTPUT);

  atualizarLeds();
  Serial.println(F("=== ParkRT: Simulacao de 1 Vaga ==="));
  Serial.print(F("Limiar inicial: ")); Serial.print(limiarCm, 1);
  Serial.println(F(" cm  (envie '+' ou '-' para ajustar)"));
  tCiclo = millis();
}

void loop() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '+') { limiarCm += 2.0; Serial.print(F("[limiar = ")); Serial.print(limiarCm, 1); Serial.println(F(" cm]")); }
    if (c == '-' && limiarCm > 4.0) { limiarCm -= 2.0; Serial.print(F("[limiar = ")); Serial.print(limiarCm, 1); Serial.println(F(" cm]")); }
  }

  atualizarLeds();

  if (millis() - tCiclo < PERIODO_MS) return;
  tCiclo += PERIODO_MS;

  float cm = 0;
  Leitura l = lerSensor(cm);

  Serial.print(millis()); Serial.print(F(" ms | "));
  if (l == L_INVALIDA) {
    Serial.print(F("dist=FALHA  "));
    if (++contInv >= N_INVALIDAS_FALHA && estado != FALHA) {
      estado = FALHA;
      atualizarLeds();
      Serial.println(F("--> MUDOU PARA: FALHA (5 leituras invalidas)"));
      return;
    }
    Serial.print(F("invalidas=")); Serial.print(contInv); Serial.print('/'); Serial.print(N_INVALIDAS_FALHA);
    Serial.print(F(" | estado=")); Serial.println(nomeEstado(estado));
    return;
  }

  contInv = 0;
  if (cm > 500.0) Serial.print(F("dist=>5m    "));
  else { Serial.print(F("dist=")); Serial.print(cm, 1); Serial.print(F(" cm  ")); }

  if (l != candidato) {
    candidato = l;
    contFiltro = 1;
    tInicioMudanca = millis();
  } else if (contFiltro < N_FILTRO) {
    contFiltro++;
  }

  EstadoVaga desejado = (l == L_OCUPADA) ? OCUPADA : LIVRE;
  if (contFiltro >= N_FILTRO && desejado != estado) {
    estado = desejado;
    atualizarLeds();
    unsigned long dtConfirm = millis() - tInicioMudanca;
    Serial.print(F("--> CONFIRMADO: ")); Serial.print(nomeEstado(estado));
    Serial.print(F(" (filtro em ")); Serial.print(dtConfirm); Serial.println(F(" ms)"));
    Serial.print(F("{\"vaga1\":\"")); Serial.print(nomeEstado(estado));
    Serial.print(F("\",\"dist_cm\":")); Serial.print(cm, 1);
    Serial.println(F("}"));
  } else {
    Serial.print(F("filtro=")); Serial.print(contFiltro); Serial.print('/'); Serial.print(N_FILTRO);
    Serial.print(F(" | estado=")); Serial.println(nomeEstado(estado));
  }
}
