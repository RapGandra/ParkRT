/*
 * ParkRT - Teste T8: 1 vaga + entrada ("catraca" no modelo shopping, sem servo)
 *
 * Mantem a montagem do T7 e acrescenta o sensor IR e os 2 LEDs da entrada:
 *   HC-SR04 Vaga 1 : VCC -> 5V, GND -> GND, TRIG -> D4, ECHO -> D3
 *   LEDs Vaga 1    : verde D7, vermelho D8 (cada um com resistor 330 ohm -> GND)
 *   Sensor IR      : VCC -> 5V, GND -> GND, OUT -> D2
 *   Sinal Entrada  : LED onboard da Galileo (D13, nao precisa de LED externo)
 *
 * Comportamento (igual a proposta revisada):
 *   - Vaga 1 lida a cada 300 ms com filtro N = 3 leituras consecutivas;
 *   - Quando um veiculo aciona o sensor IR (D2):
 *       * se a Vaga 1 estiver LIVRE e nao reservada:
 *           acende o LED onboard (D13) por 3 s, reserva a Vaga 1 por 15 s
 *           e imprime "Vaga 1 livre" + tempo de reacao do LED;
 *       * se a Vaga 1 estiver OCUPADA, RESERVADA ou em FALHA:
 *           mantem o LED onboard apagado e imprime "LOTADO".
 *   - Quando a Vaga 1 e ocupada, a reserva e encerrada automaticamente.
 *
 * Comandos no Monitor Serial (115200 baud):
 *   '+' / '-' : ajusta o limiar da vaga em +/- 2 cm
 *   'i'       : inverte o nivel de deteccao do sensor IR (LOW <-> HIGH)
 */

const uint8_t PIN_TRIG       = 4;
const uint8_t PIN_ECHO       = 3;
const uint8_t PIN_VAGA_VERDE = 7;
const uint8_t PIN_VAGA_VERM  = 8;

const uint8_t PIN_IR        = 2;
const uint8_t PIN_ENT_LED   = 13;  // LED onboard L da Galileo

const unsigned long PERIODO_MS         = 300;
const uint8_t       N_FILTRO           = 3;
const uint8_t       N_INVALIDAS_FALHA  = 5;
const unsigned long T_SUBIDA_US        = 2000;
const unsigned long T_ECO_US           = 30000;
const unsigned long T_RESERVA_MS       = 15000;
const unsigned long T_SINAL_ENTRADA_MS = 3000;
const unsigned long INTERVALO_MIN_IR   = 2000;

float   limiarCm       = 15.0;
uint8_t nivelObstaculo = LOW;  // maioria dos modulos IR coloca LOW com obstaculo

enum EstadoVaga { LIVRE = 0, OCUPADA = 1, FALHA = 2 };
enum Leitura    { L_LIVRE, L_OCUPADA, L_INVALIDA };

EstadoVaga    estado         = LIVRE;
Leitura       candidato      = L_LIVRE;
uint8_t       contFiltro     = 0;
uint8_t       contInv        = 0;
unsigned long versao         = 0;
unsigned long reservaAte     = 0;
unsigned long sinalEntradaAte = 0;

int           irAnterior     = HIGH;
unsigned long irUltimoEvento = 0;
unsigned long tCiclo         = 0;
unsigned long maxReacaoUs    = 0;

bool estaReservada() {
  return reservaAte != 0 && (long)(reservaAte - millis()) > 0;
}

const char* nomeEstado(EstadoVaga e) {
  if (e == LIVRE)   return estaReservada() ? "RESERVADA" : "LIVRE";
  if (e == OCUPADA) return "OCUPADA";
  return "FALHA";
}

Leitura lerSensor(float &distCm) {
  unsigned long tw = micros();
  while (digitalRead(PIN_ECHO) == HIGH && micros() - tw < 40000) {}

  digitalWrite(PIN_TRIG, LOW);  delayMicroseconds(4);
  digitalWrite(PIN_TRIG, HIGH); delayMicroseconds(10);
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

void atualizarLedsVaga() {
  if (estado == FALHA) {
    bool pisca = (millis() / 250) % 2;
    digitalWrite(PIN_VAGA_VERDE, pisca);
    digitalWrite(PIN_VAGA_VERM,  pisca);
  } else if (estado == LIVRE) {
    digitalWrite(PIN_VAGA_VERDE, HIGH);
    digitalWrite(PIN_VAGA_VERM,  LOW);
  } else {
    digitalWrite(PIN_VAGA_VERDE, LOW);
    digitalWrite(PIN_VAGA_VERM,  HIGH);
  }
}

void tratarEntrada(unsigned long tBordaUs) {
  bool disponivel = (estado == LIVRE && !estaReservada());

  digitalWrite(PIN_ENT_LED, disponivel ? HIGH : LOW);
  unsigned long reacaoUs = micros() - tBordaUs;
  if (reacaoUs > maxReacaoUs) maxReacaoUs = reacaoUs;

  sinalEntradaAte = millis() + T_SINAL_ENTRADA_MS;

  Serial.print(F("\n>>> VEICULO NA ENTRADA | estado usado: "));
  Serial.print(nomeEstado(estado));
  Serial.print(F(" (v=")); Serial.print(versao); Serial.print(F(") -> "));
  if (disponivel) {
    reservaAte = millis() + T_RESERVA_MS;
    Serial.print(F("LIBERADO: Vaga 1 livre (reservada por 15 s)"));
  } else {
    Serial.print(F("LOTADO"));
  }
  Serial.print(F(" | reacao LED = ")); Serial.print(reacaoUs);
  Serial.print(F(" us (max ")); Serial.print(maxReacaoUs);
  Serial.println(F(" us)\n"));
}

void verificarEntrada() {
  int v = digitalRead(PIN_IR);
  if (v != irAnterior) {
    unsigned long tBorda = micros();
    irAnterior = v;
    if (v == nivelObstaculo && millis() - irUltimoEvento >= INTERVALO_MIN_IR) {
      irUltimoEvento = millis();
      tratarEntrada(tBorda);
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(2000);

  pinMode(PIN_TRIG,       OUTPUT); digitalWrite(PIN_TRIG, LOW);
  pinMode(PIN_ECHO,       INPUT);
  pinMode(PIN_VAGA_VERDE, OUTPUT);
  pinMode(PIN_VAGA_VERM,  OUTPUT);
  pinMode(PIN_IR,         INPUT);
  pinMode(PIN_ENT_LED,    OUTPUT); digitalWrite(PIN_ENT_LED, LOW);

  irAnterior = digitalRead(PIN_IR);
  atualizarLedsVaga();

  Serial.println(F("=== ParkRT T8: Vaga 1 + Entrada (modelo shopping) ==="));
  Serial.println(F("Comandos: '+'/'-' ajusta limiar | 'i' inverte sensor IR"));
  tCiclo = millis();
}

void loop() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '+') { limiarCm += 2.0; Serial.print(F("[limiar = ")); Serial.print(limiarCm, 1); Serial.println(F(" cm]")); }
    if (c == '-' && limiarCm > 4.0) { limiarCm -= 2.0; Serial.print(F("[limiar = ")); Serial.print(limiarCm, 1); Serial.println(F(" cm]")); }
    if (c == 'i') {
      nivelObstaculo = (nivelObstaculo == LOW) ? HIGH : LOW;
      Serial.print(F("[IR obstaculo = ")); Serial.println(nivelObstaculo == LOW ? F("LOW]") : F("HIGH]"));
    }
  }

  verificarEntrada();

  // Desliga os LEDs da entrada apos 3 s
  if (sinalEntradaAte != 0 && (long)(millis() - sinalEntradaAte) >= 0) {
    digitalWrite(PIN_ENT_LED, LOW);
    sinalEntradaAte = 0;
  }

  // Expira reserva se ninguem estacionou em 15 s
  if (reservaAte != 0 && !estaReservada()) {
    reservaAte = 0;
    Serial.println(F("[reserva da Vaga 1 expirou -> disponivel novamente]"));
  }

  atualizarLedsVaga();

  if (millis() - tCiclo < PERIODO_MS) return;
  tCiclo += PERIODO_MS;

  float cm = 0;
  Leitura l = lerSensor(cm);
  verificarEntrada();  // ponto de verificacao logo apos a leitura

  if (l == L_INVALIDA) {
    if (++contInv >= N_INVALIDAS_FALHA && estado != FALHA) {
      estado = FALHA; versao++;
      Serial.println(F("[Vaga 1 -> FALHA]"));
    }
    return;
  }

  contInv = 0;
  if (l != candidato) { candidato = l; contFiltro = 1; }
  else if (contFiltro < N_FILTRO) contFiltro++;

  EstadoVaga desejado = (l == L_OCUPADA) ? OCUPADA : LIVRE;
  if (contFiltro >= N_FILTRO && desejado != estado) {
    estado = desejado;
    versao++;
    if (estado == OCUPADA && reservaAte != 0) {
      reservaAte = 0;
      Serial.println(F("[Vaga 1 -> OCUPADA (reserva concluida!)]"));
    } else {
      Serial.print(F("[Vaga 1 -> ")); Serial.print(nomeEstado(estado));
      Serial.print(F(" | dist=")); Serial.print(cm, 1); Serial.println(F(" cm]"));
    }
  }
}
