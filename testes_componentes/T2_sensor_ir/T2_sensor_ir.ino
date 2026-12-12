/*
 * ParkRT - Teste T2: sensor infravermelho de obstaculo da entrada
 *
 * Ligacao: modulo IR (ex.: FC-51)  VCC -> 5V, GND -> GND, OUT -> D2
 *          LEDs da entrada: verde D12, vermelho D13 (do teste T1)
 *
 * A maioria desses modulos coloca OUT em nivel BAIXO quando ha obstaculo.
 * Ajuste o potenciometro azul do modulo para a distancia desejada.
 *
 * O teste verifica duas coisas ao mesmo tempo:
 *   1) leitura por polling (digitalRead) com debounce de 50 ms;
 *   2) interrupcao no pino D2 (borda de descida), contando os eventos.
 *
 * Passa se: ao passar a mao/carrinho na frente, o Serial mostra
 * "OBSTACULO" e o LED vermelho acende; ao retirar, mostra "LIVRE" e o
 * verde acende; e o contador de interrupcoes aumenta a cada passagem.
 * Se o polling funcionar mas o contador de interrupcoes ficar em 0,
 * anote no checklist: a interrupcao precisa de outro pino ou modo.
 */

const uint8_t PIN_IR = 2;
const uint8_t PIN_LED_VERDE = 12;
const uint8_t PIN_LED_VERMELHO = 13;
const uint8_t NIVEL_OBSTACULO = LOW;      // troque para HIGH se o seu modulo for invertido
const unsigned long DEBOUNCE_MS = 50;

volatile unsigned long nInterrupcoes = 0;
volatile unsigned long tUltimaInterrupcao = 0;

int estadoEstavel;
int ultimaLeitura;
unsigned long tMudanca = 0;
unsigned long nPassagens = 0;
unsigned long nIntImpresso = 0;

void isrIR() {
  nInterrupcoes++;
  tUltimaInterrupcao = micros();
}

void mostrarEstado(int nivel) {
  bool obstaculo = (nivel == NIVEL_OBSTACULO);
  digitalWrite(PIN_LED_VERMELHO, obstaculo ? HIGH : LOW);
  digitalWrite(PIN_LED_VERDE, obstaculo ? LOW : HIGH);
  Serial.print(millis());
  Serial.print(F(" ms  ->  "));
  Serial.println(obstaculo ? F("OBSTACULO (veiculo na entrada)") : F("LIVRE"));
}

void setup() {
  Serial.begin(115200);
  delay(2000);
  pinMode(PIN_IR, INPUT);
  pinMode(PIN_LED_VERDE, OUTPUT);
  pinMode(PIN_LED_VERMELHO, OUTPUT);

  // Na Galileo, o primeiro argumento de attachInterrupt e o NUMERO DO PINO.
  attachInterrupt(PIN_IR, isrIR, FALLING);

  estadoEstavel = ultimaLeitura = digitalRead(PIN_IR);
  Serial.println(F("=== ParkRT T2: sensor IR da entrada ==="));
  mostrarEstado(estadoEstavel);
}

void loop() {
  int leitura = digitalRead(PIN_IR);
  if (leitura != ultimaLeitura) {
    ultimaLeitura = leitura;
    tMudanca = millis();
  }
  if (leitura != estadoEstavel && millis() - tMudanca >= DEBOUNCE_MS) {
    estadoEstavel = leitura;
    if (estadoEstavel == NIVEL_OBSTACULO) nPassagens++;
    mostrarEstado(estadoEstavel);
    Serial.print(F("   passagens (polling) = "));
    Serial.println(nPassagens);
  }

  noInterrupts();
  unsigned long n = nInterrupcoes;
  interrupts();
  if (n != nIntImpresso) {
    nIntImpresso = n;
    Serial.print(F("   interrupcoes em D2 = "));
    Serial.println(n);
  }
}
