/*
 * ParkRT - Teste T6: integracao de todos os componentes (2 vagas, laco sequencial)
 *
 * Junta os componentes no comportamento descrito na proposta (modelo "shopping"):
 *   - le as 2 vagas a cada 300 ms, com filtro de N=3 leituras iguais;
 *   - LED verde/vermelho de cada vaga mostra o estado confirmado;
 *   - LCD linha 1: "Livres: n/2";
 *   - quando o sensor IR da entrada detecta um veiculo, o sinal de entrada
 *     fica verde e o LCD linha 2 mostra "Vaga X livre" (ou vermelho e
 *     "LOTADO") por 3 s; a vaga sugerida fica reservada por T_RES_MS;
 *   - envia pela serial uma linha JSON por segundo e a cada mudanca, que
 *     sera lida pela ponte do aplicativo web:
 *       {"t":12345,"v":[0,1],"r":[0,1],"livres":1}
 *       v: 0=livre 1=ocupada 2=falha   r: 1=reservada
 *   - mede o tempo entre a deteccao do IR e a escrita no LED de entrada.
 *
 * Esta e tambem a base da versao "laco sequencial" usada na comparacao com
 * o FreeRTOS (sem a instrumentacao completa ainda).
 *
 * LCD 16x2 I2C (PCF8574T em 0x27, SEM SOLDA, por I2C em software):
 *   LCD VCC -> 5V, GND -> GND, SDA --[330 ohm]-- D11, SCL -> D12
 */

// ------------------------- pinos -------------------------
const uint8_t N_VAGAS = 2;
const uint8_t TRIG[N_VAGAS]      = {4, 10};
const uint8_t ECHO[N_VAGAS]      = {3, 5};
const uint8_t LED_VERDE[N_VAGAS] = {7, 9};
const uint8_t LED_VERM[N_VAGAS]  = {8, 6};
const uint8_t PIN_IR             = 2;
const uint8_t PIN_ENT_LED        = 13;    // LED onboard L da Galileo (aceso = liberado)
const uint8_t PIN_LCD_SDA        = 11;    // com resistor 330 ohm em serie
const uint8_t PIN_LCD_SCL        = 12;
const uint8_t NIVEL_OBSTACULO    = LOW;

// ------------------------- parametros -------------------------
const uint8_t LCD_ADDR = 0x27;            // endereco de fabrica, isolado em D11/D12
const float DIST_MIN_VALIDA_CM = 2.0;     // abaixo de 2 cm e ruido/zona morta do HC-SR04

// Perfis de distancia (com histerese para segurar o estado e evitar oscilacao):
//   Maquete : ocupa < 15 cm,  libera > 17 cm
//   Real    : ocupa < 100 cm, libera > 120 cm (calibrar no estacionamento da UFOP)
bool  modoReal      = false;              // false = MAQUETE, true = REAL ('m' alterna)
float limiarOcupaCm = 15.0;               // '+'/'-' ajusta em +/- 1 cm
float histereseCm   = 2.0;
bool  mostrarDist   = true;               // 'd' liga/desliga distancias ao vivo no Serial

uint8_t nivelObstaculo = LOW;             // 'i' inverte (LOW <-> HIGH)
const unsigned long PERIODO_MS = 300;
const unsigned long PAUSA_ENTRE_SENS_MS = 15; // evita eco cruzado entre Vaga 1 e Vaga 2
const uint8_t N_FILTRO = 3;
const uint8_t N_INVALIDAS_FALHA = 5;
const unsigned long T_SUBIDA_US = 2000;
const unsigned long T_ECO_US = 30000;
const unsigned long T_RES_MS = 20000;     // reserva da vaga sugerida (maquete)
const unsigned long T_MSG_ENTRADA_MS = 3000;
const unsigned long INTERVALO_MIN_IR_MS = 2000;

// ------------------------- estado -------------------------
enum EstadoVaga { LIVRE = 0, OCUPADA = 1, FALHA = 2 };
enum Leitura { L_LIVRE, L_OCUPADA, L_INVALIDA };

EstadoVaga estado[N_VAGAS] = {LIVRE, LIVRE};
Leitura candidato[N_VAGAS];
uint8_t contFiltro[N_VAGAS] = {0, 0};
uint8_t contInvalidas[N_VAGAS] = {0, 0};
unsigned long reservaAte[N_VAGAS] = {0, 0};
unsigned long versao = 0;

bool lcdOk = false;
bool mudou = true;
unsigned long tCiclo = 0;
unsigned long tUltimoJson = 0;
unsigned long tFimMsgEntrada = 0;
int irUltima;
unsigned long irTUltimoEvento = 0;
unsigned long maxReacaoUs = 0;

// ------------------------- LCD (I2C por software em D11/D12, validado no T5) -------------------------
const uint8_t LCD_RS = 0x01, LCD_EN = 0x04, LCD_BL = 0x08;
void softI2cInit() {
  pinMode(PIN_LCD_SDA, OUTPUT); digitalWrite(PIN_LCD_SDA, HIGH);
  pinMode(PIN_LCD_SCL, OUTPUT); digitalWrite(PIN_LCD_SCL, HIGH);
  delay(20);
}
void softI2cStart() {
  digitalWrite(PIN_LCD_SDA, HIGH); digitalWrite(PIN_LCD_SCL, HIGH);
  digitalWrite(PIN_LCD_SDA, LOW);  digitalWrite(PIN_LCD_SCL, LOW);
}
void softI2cStop() {
  digitalWrite(PIN_LCD_SDA, LOW);  digitalWrite(PIN_LCD_SCL, HIGH);
  digitalWrite(PIN_LCD_SDA, HIGH);
}
void softI2cByte(uint8_t b) {
  for (uint8_t i = 0; i < 8; i++) {
    digitalWrite(PIN_LCD_SDA, (b & 0x80) ? HIGH : LOW);
    digitalWrite(PIN_LCD_SCL, HIGH); digitalWrite(PIN_LCD_SCL, LOW);
    b <<= 1;
  }
  digitalWrite(PIN_LCD_SDA, HIGH);
  digitalWrite(PIN_LCD_SCL, HIGH); digitalWrite(PIN_LCD_SCL, LOW);
}
void pcfWrite(uint8_t val) {
  softI2cStart(); softI2cByte((LCD_ADDR << 1) | 0); softI2cByte(val); softI2cStop();
}
void lcd4(uint8_t v) {
  uint8_t base = (v | LCD_BL) & ~LCD_EN;
  pcfWrite(base); pcfWrite(base | LCD_EN); pcfWrite(base);
}
void lcdEnvia(uint8_t x, uint8_t m) { lcd4((x & 0xF0) | m); lcd4(((x << 4) & 0xF0) | m); }
void lcdCmd(uint8_t c) { lcdEnvia(c, 0); if (c <= 0x02) delay(3); }
void lcdInit() {
  delay(50); pcfWrite(LCD_BL); delay(20);
  lcd4(0x30); delay(5); lcd4(0x30); delay(2); lcd4(0x30); delay(2);
  lcd4(0x20); delay(2); lcdCmd(0x28); lcdCmd(0x0C); lcdCmd(0x06); lcdCmd(0x01);
}
char cacheLinha[2][17] = {"", ""};

void lcdLinha(uint8_t lin, const char *t) {
  if (!lcdOk || lin > 1) return;
  char buf[17];
  uint8_t i = 0;
  for (; i < 16 && t[i]; i++) buf[i] = t[i];
  for (; i < 16; i++) buf[i] = ' ';
  buf[16] = '\0';
  if (strcmp(cacheLinha[lin], buf) == 0) return;  // so escreve no LCD quando o texto muda!
  strcpy(cacheLinha[lin], buf);
  lcdCmd(0x80 | (lin ? 0x40 : 0));
  for (i = 0; i < 16; i++) lcdEnvia(buf[i], LCD_RS);
}

// ------------------------- sensores -------------------------
float ultimaDistCm[N_VAGAS] = {0, 0};

Leitura lerVaga(uint8_t i) {
  unsigned long tw = micros();
  while (digitalRead(ECHO[i]) == HIGH && micros() - tw < 40000) {}
  digitalWrite(TRIG[i], LOW); delayMicroseconds(4);
  digitalWrite(TRIG[i], HIGH); delayMicroseconds(10);
  digitalWrite(TRIG[i], LOW);
  unsigned long t0 = micros();
  while (digitalRead(ECHO[i]) == LOW) {
    if (micros() - t0 > T_SUBIDA_US) { ultimaDistCm[i] = -1.0; return L_INVALIDA; }
  }
  unsigned long t1 = micros();
  while (digitalRead(ECHO[i]) == HIGH) {
    if (micros() - t1 > T_ECO_US) { ultimaDistCm[i] = 999.0; return L_LIVRE; }
  }
  float cm = (micros() - t1) / 58.0;
  ultimaDistCm[i] = cm;

  // Leituras < 2 cm sao zona morta / pulso espurio do HC-SR04 -> ignora (evita falso positivo)
  if (cm < DIST_MIN_VALIDA_CM) return L_INVALIDA;

  // Histerese: se ja esta ocupada, exige passar de (limiarOcupa + histerese) para liberar
  float limiarEfetivo = (estado[i] == OCUPADA) ? (limiarOcupaCm + histereseCm) : limiarOcupaCm;
  return (cm < limiarEfetivo) ? L_OCUPADA : L_LIVRE;
}

void aplicarFiltro(uint8_t i, Leitura l) {
  if (l == L_INVALIDA) {
    if (++contInvalidas[i] >= N_INVALIDAS_FALHA && estado[i] != FALHA) {
      estado[i] = FALHA; versao++; mudou = true;
    }
    return;                                                  // nao mexe no contador do filtro
  }
  contInvalidas[i] = 0;
  if (l != candidato[i]) { candidato[i] = l; contFiltro[i] = 1; }
  else if (contFiltro[i] < N_FILTRO) contFiltro[i]++;

  if (contFiltro[i] >= N_FILTRO) {
    EstadoVaga novo = (l == L_OCUPADA) ? OCUPADA : LIVRE;
    if (novo != estado[i]) {
      if (novo == OCUPADA) {
        if (reservaAte[i]) reservaAte[i] = 0;                 // vaga sugerida foi ocupada
        else {                                               // ocupada outra vaga: libera reserva mais antiga
          int maisAntiga = -1;
          for (uint8_t k = 0; k < N_VAGAS; k++)
            if (reservaAte[k] && (maisAntiga < 0 || reservaAte[k] < reservaAte[maisAntiga])) maisAntiga = k;
          if (maisAntiga >= 0) reservaAte[maisAntiga] = 0;
        }
      }
      estado[i] = novo; versao++; mudou = true;
    }
  }
}

bool reservada(uint8_t i) { return reservaAte[i] && (long)(reservaAte[i] - millis()) > 0; }

uint8_t vagasDisponiveis() {
  uint8_t n = 0;
  for (uint8_t i = 0; i < N_VAGAS; i++) if (estado[i] == LIVRE && !reservada(i)) n++;
  return n;
}

// ------------------------- saidas -------------------------
void atualizarLeds() {
  bool pisca = (millis() / 250) % 2;
  for (uint8_t i = 0; i < N_VAGAS; i++) {
    if (estado[i] == FALHA) { digitalWrite(LED_VERDE[i], pisca); digitalWrite(LED_VERM[i], pisca); }
    else { digitalWrite(LED_VERDE[i], estado[i] == LIVRE); digitalWrite(LED_VERM[i], estado[i] != LIVRE); }
  }
}

void atualizarPainel() {
  char l[17];
  snprintf(l, sizeof(l), "Livres: %u/%u", vagasDisponiveis(), N_VAGAS);
  lcdLinha(0, l);
  if (millis() >= tFimMsgEntrada) lcdLinha(1, "ParkRT");
}

void enviarJson() {
  Serial.print(F("{\"t\":")); Serial.print(millis());
  Serial.print(F(",\"v\":["));
  for (uint8_t i = 0; i < N_VAGAS; i++) { Serial.print((int)estado[i]); if (i < N_VAGAS - 1) Serial.print(','); }
  Serial.print(F("],\"r\":["));
  for (uint8_t i = 0; i < N_VAGAS; i++) { Serial.print(reservada(i) ? 1 : 0); if (i < N_VAGAS - 1) Serial.print(','); }
  Serial.print(F("],\"livres\":")); Serial.print(vagasDisponiveis());
  Serial.print(F(",\"versao\":")); Serial.print(versao);
  Serial.println('}');
  tUltimoJson = millis();
}

// ------------------------- entrada -------------------------
void tratarEntrada(unsigned long tEventoUs) {
  int sugerida = -1;
  for (uint8_t i = 0; i < N_VAGAS; i++)
    if (estado[i] == LIVRE && !reservada(i)) { sugerida = i; break; }

  digitalWrite(PIN_ENT_LED, sugerida >= 0 ? HIGH : LOW);
  unsigned long reacao = micros() - tEventoUs;               // reacao = escrita no LED onboard (D13)
  if (reacao > maxReacaoUs) maxReacaoUs = reacao;

  char l[17];
  if (sugerida >= 0) {
    reservaAte[sugerida] = millis() + T_RES_MS;
    snprintf(l, sizeof(l), "Vaga %d livre", sugerida + 1);
  } else {
    snprintf(l, sizeof(l), "LOTADO");
  }
  lcdLinha(1, l);
  tFimMsgEntrada = millis() + T_MSG_ENTRADA_MS;
  mudou = true;

  Serial.print(F("# ENTRADA: ")); Serial.print(l);
  Serial.print(F("  versao=")); Serial.print(versao);
  Serial.print(F("  reacao LED=")); Serial.print(reacao);
  Serial.print(F(" us (max ")); Serial.print(maxReacaoUs); Serial.println(F(" us)"));
}

// Trata a PRIMEIRA borda imediatamente (sem esperar debounce, que somaria
// 50 ms ao tempo de reacao); repiques e novas bordas sao ignorados durante
// INTERVALO_MIN_IR_MS, como fara a ISR da versao com FreeRTOS.
void verificarEntrada() {
  int v = digitalRead(PIN_IR);
  if (v != irUltima) {
    unsigned long tBorda = micros();
    irUltima = v;
    if (v == nivelObstaculo && millis() - irTUltimoEvento >= INTERVALO_MIN_IR_MS) {
      irTUltimoEvento = millis();
      tratarEntrada(tBorda);
    }
  }
}

// ------------------------- setup / loop -------------------------
void setup() {
  Serial.begin(115200);
  delay(2000);
  for (uint8_t i = 0; i < N_VAGAS; i++) {
    pinMode(TRIG[i], OUTPUT); digitalWrite(TRIG[i], LOW);
    pinMode(ECHO[i], INPUT);
    pinMode(LED_VERDE[i], OUTPUT); pinMode(LED_VERM[i], OUTPUT);
    candidato[i] = L_LIVRE;
  }
  pinMode(PIN_IR, INPUT);
  pinMode(PIN_ENT_LED, OUTPUT); digitalWrite(PIN_ENT_LED, LOW);
  irUltima = digitalRead(PIN_IR);

  softI2cInit();
  lcdOk = true;
  lcdInit();
  lcdLinha(0, "ParkRT");
  lcdLinha(1, "Iniciando...");
  Serial.println(F("# LCD OK (soft-I2C D11/D12, 0x27)"));
  Serial.println(F("# === ParkRT T6: teste integrado (2 vagas + IR + 4 LEDs + LCD) ==="));
  Serial.println(F("# Modo MAQUETE: ocupa < 15 cm, libera > 17 cm (zona morta < 2 cm ignorada)"));
  Serial.println(F("# Comandos: '+'/'-' limiar | 'm' maquete/real | 'd' ver distancias | 'i' inverte IR"));
  atualizarLeds();
  atualizarPainel();
  tCiclo = millis();
}

void loop() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '+') {
      limiarOcupaCm += modoReal ? 10.0 : 1.0;
      Serial.print(F("# limiar ocupa=")); Serial.print(limiarOcupaCm, 1);
      Serial.print(F(" cm | libera=")); Serial.println(limiarOcupaCm + histereseCm, 1);
    }
    if (c == '-') {
      float passo = modoReal ? 10.0 : 1.0;
      if (limiarOcupaCm - passo >= 3.0) limiarOcupaCm -= passo;
      Serial.print(F("# limiar ocupa=")); Serial.print(limiarOcupaCm, 1);
      Serial.print(F(" cm | libera=")); Serial.println(limiarOcupaCm + histereseCm, 1);
    }
    if (c == 'm') {
      modoReal = !modoReal;
      if (modoReal) { limiarOcupaCm = 100.0; histereseCm = 20.0; Serial.println(F("# MODO REAL (UFOP): ocupa < 100 cm, libera > 120 cm")); }
      else          { limiarOcupaCm = 15.0;  histereseCm = 2.0;  Serial.println(F("# MODO MAQUETE: ocupa < 15 cm, libera > 17 cm")); }
    }
    if (c == 'd') {
      mostrarDist = !mostrarDist;
      Serial.println(mostrarDist ? F("# distancias: LIGADO") : F("# distancias: DESLIGADO"));
    }
    if (c == 'i') {
      nivelObstaculo = (nivelObstaculo == LOW) ? HIGH : LOW;
      Serial.print(F("# IR obstaculo=")); Serial.println(nivelObstaculo == LOW ? F("LOW") : F("HIGH"));
    }
  }

  verificarEntrada();

  if (millis() - tCiclo >= PERIODO_MS) {
    tCiclo = millis();
    for (uint8_t i = 0; i < N_VAGAS; i++) {
      aplicarFiltro(i, lerVaga(i));
      verificarEntrada();                                    // ponto de verificacao entre leituras
      if (i + 1 < N_VAGAS) delay(PAUSA_ENTRE_SENS_MS);       // silencio acustico contra eco cruzado
    }
    if (mostrarDist) {
      Serial.print(F("# dist: V1=")); Serial.print(ultimaDistCm[0], 1);
      Serial.print(F(" cm  V2=")); Serial.print(ultimaDistCm[1], 1);
      Serial.println(F(" cm"));
    }
    for (uint8_t i = 0; i < N_VAGAS; i++)                    // expira reservas
      if (reservaAte[i] && !reservada(i)) { reservaAte[i] = 0; mudou = true; }

    atualizarPainel();                                       // usa cache: so escreve se mudou
    verificarEntrada();
  }

  atualizarLeds();
  if (tFimMsgEntrada && (long)(millis() - tFimMsgEntrada) >= 0) {
    digitalWrite(PIN_ENT_LED, LOW);
    tFimMsgEntrada = 0;
    atualizarPainel();
    mudou = true;
  }
  if (mudou || millis() - tUltimoJson >= 1000) { enviarJson(); mudou = false; }
}
