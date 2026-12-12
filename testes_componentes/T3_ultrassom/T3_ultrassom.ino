/*
 * ParkRT - Teste T3: sensores ultrassonicos HC-SR04 (um por vaga)
 *
 * IMPORTANTE: o jumper IOREF da Galileo Gen 2 deve estar em 5V, pois o
 * pino ECHO do HC-SR04 trabalha em 5 V.
 *
 * Ligacao (VCC -> 5V, GND -> GND):
 *   Vaga 1: TRIG D4,  ECHO D3
 *   Vaga 2: TRIG D10, ECHO D5
 *
 * A leitura usa a mesma logica prevista na proposta:
 *   - pulso de disparo de 10 us;
 *   - espera o ECHO subir (limite T_SUBIDA_US). Se nao subir: SEM_SUBIDA
 *     (falha do sensor/ligacao, leitura invalida);
 *   - mede a largura do pulso com limite T_ECO_US (30 ms ~ 5 m). Se nao
 *     descer a tempo: SEM_DESCIDA (nenhum obstaculo ao alcance).
 *
 * Comandos no Monitor Serial:
 *   '1', '2' -> le somente aquele sensor
 *   'a'      -> le os dois em sequencia (padrao)
 *   'r'      -> zera as estatisticas
 *
 * Saida: uma linha por ciclo de 300 ms e, a cada 20 ciclos, estatisticas
 * (media, desvio, min, max, falhas) de cada sensor. Tambem mostra o atraso
 * de subida do ECHO e a duracao de cada leitura, que alimentam os valores
 * T_eco e o limite de 1 ms usados na proposta.
 *
 * Passa se: com um objeto a 10, 20 e 50 cm (medidos com trena), a
 * distancia lida fica a no maximo ~1-2 cm do valor real, sem falhas.
 */

#include <math.h>

const uint8_t N_SENS = 2;
const uint8_t TRIG[N_SENS] = {4, 10};
const uint8_t ECHO[N_SENS] = {3, 5};

const unsigned long T_SUBIDA_US = 2000;   // limite para o ECHO subir
const unsigned long T_ECO_US    = 30000;  // limite para o ECHO descer (~5 m)
const unsigned long PERIODO_MS  = 300;    // ciclo de leitura
const float US_POR_CM = 58.0;

enum Resultado { OK = 0, SEM_SUBIDA = 1, SEM_DESCIDA = 2 };

struct Estat {
  unsigned long n, falhaSubida, semDescida;
  double soma, soma2, minimo, maximo;
  unsigned long maxSubidaUs, maxLeituraUs;
};
Estat est[N_SENS];

int sensorUnico = -1;  // -1 = todos
unsigned long tCiclo = 0;
unsigned long nCiclos = 0;

void zerar() {
  for (uint8_t i = 0; i < N_SENS; i++) {
    est[i] = Estat{0, 0, 0, 0, 0, 1e9, 0, 0, 0};
  }
  nCiclos = 0;
  Serial.println(F("[estatisticas zeradas]"));
}

Resultado lerSensor(uint8_t i, unsigned long &larguraUs, unsigned long &subidaUs) {
  // Garante que o ECHO de uma leitura anterior ja terminou (pode durar ~38 ms)
  unsigned long tw = micros();
  while (digitalRead(ECHO[i]) == HIGH && micros() - tw < 40000) {}

  digitalWrite(TRIG[i], LOW);
  delayMicroseconds(4);
  digitalWrite(TRIG[i], HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG[i], LOW);

  unsigned long t0 = micros();
  while (digitalRead(ECHO[i]) == LOW) {
    if (micros() - t0 > T_SUBIDA_US) { subidaUs = micros() - t0; larguraUs = 0; return SEM_SUBIDA; }
  }
  unsigned long t1 = micros();
  subidaUs = t1 - t0;
  while (digitalRead(ECHO[i]) == HIGH) {
    if (micros() - t1 > T_ECO_US) { larguraUs = micros() - t1; return SEM_DESCIDA; }
  }
  larguraUs = micros() - t1;
  return OK;
}

void imprimirEstat() {
  Serial.println(F("------ estatisticas ------"));
  for (uint8_t i = 0; i < N_SENS; i++) {
    if (sensorUnico >= 0 && sensorUnico != i) continue;
    Estat &e = est[i];
    Serial.print(F("V")); Serial.print(i + 1); Serial.print(F(": "));
    if (e.n > 0) {
      double media = e.soma / e.n;
      double var = e.soma2 / e.n - media * media;
      Serial.print(F("media=")); Serial.print(media, 1);
      Serial.print(F(" cm  desvio=")); Serial.print(sqrt(var > 0 ? var : 0), 2);
      Serial.print(F("  min=")); Serial.print(e.minimo, 1);
      Serial.print(F("  max=")); Serial.print(e.maximo, 1);
      Serial.print(F("  validas=")); Serial.print(e.n);
    } else {
      Serial.print(F("sem leituras validas"));
    }
    Serial.print(F("  semSubida=")); Serial.print(e.falhaSubida);
    Serial.print(F("  semDescida=")); Serial.print(e.semDescida);
    Serial.print(F("  maxSubida=")); Serial.print(e.maxSubidaUs);
    Serial.print(F(" us  maxLeitura=")); Serial.print(e.maxLeituraUs);
    Serial.println(F(" us"));
  }
  Serial.println(F("--------------------------"));
}

void setup() {
  Serial.begin(115200);
  delay(2000);
  for (uint8_t i = 0; i < N_SENS; i++) {
    pinMode(TRIG[i], OUTPUT);
    digitalWrite(TRIG[i], LOW);
    pinMode(ECHO[i], INPUT);
  }
  zerar();
  Serial.println(F("=== ParkRT T3: HC-SR04 ('1','2','a','r') ==="));
  tCiclo = millis();
}

void loop() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c >= '1' && c <= '2') { sensorUnico = c - '1'; zerar(); }
    else if (c == 'a') { sensorUnico = -1; zerar(); }
    else if (c == 'r') { zerar(); }
  }

  if (millis() - tCiclo < PERIODO_MS) return;
  tCiclo += PERIODO_MS;
  nCiclos++;

  unsigned long inicioCiclo = micros();
  for (uint8_t i = 0; i < N_SENS; i++) {
    if (sensorUnico >= 0 && sensorUnico != i) continue;

    unsigned long largura = 0, subida = 0;
    unsigned long tl = micros();
    Resultado r = lerSensor(i, largura, subida);
    unsigned long duracao = micros() - tl;

    Estat &e = est[i];
    if (subida > e.maxSubidaUs && r != SEM_SUBIDA) e.maxSubidaUs = subida;
    if (duracao > e.maxLeituraUs) e.maxLeituraUs = duracao;

    Serial.print(F("V")); Serial.print(i + 1); Serial.print(F(": "));
    if (r == OK) {
      float cm = largura / US_POR_CM;
      e.n++; e.soma += cm; e.soma2 += (double)cm * cm;
      if (cm < e.minimo) e.minimo = cm;
      if (cm > e.maximo) e.maximo = cm;
      Serial.print(cm, 1); Serial.print(F(" cm"));
    } else if (r == SEM_SUBIDA) {
      e.falhaSubida++;
      Serial.print(F("SEM_SUBIDA (falha/ligacao)"));
    } else {
      e.semDescida++;
      Serial.print(F("SEM_DESCIDA (nada ao alcance)"));
    }
    Serial.print(F(" [subida ")); Serial.print(subida);
    Serial.print(F(" us, leitura ")); Serial.print(duracao);
    Serial.print(F(" us]   "));
    delay(5);  // pequena pausa para evitar eco cruzado entre sensores
  }
  Serial.print(F("| ciclo ")); Serial.print((micros() - inicioCiclo) / 1000.0, 1);
  Serial.println(F(" ms"));

  if (nCiclos % 20 == 0) imprimirEstat();
}
