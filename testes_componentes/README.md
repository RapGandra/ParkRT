# Roteiro de testes dos componentes — ParkRT (Intel Galileo Gen 2)

Cada componente tem um sketch próprio (`T0` a `T5`). O `T6` junta todos no
comportamento previsto na proposta. Faça na ordem: cada teste parte do
pressuposto de que o anterior passou.

> [!NOTE]
> Estes testes usam a **IDE Arduino com o pacote da Galileo**, em que o
> sketch roda sobre o Linux da placa. Isso basta para confirmar que o
> *hardware* e a ligação funcionam. O firmware com FreeRTOS (sem Linux) vem
> depois e reaproveita os mesmos pinos e a mesma lógica (inclusive o driver
> do LCD).

---

## 1. Preparação (uma vez só)

1. **IDE:** a Intel retirou o pacote da Galileo do índice oficial do Arduino,
   por isso ele não aparece na busca. Para instalar:
   1. *File > Preferences* → campo **Additional boards manager URLs** →
      cole o índice comunitário (projeto `maxgerhardt/arduino-Intel-i586-revive`
      no GitHub):
      `https://raw.githubusercontent.com/maxgerhardt/arduino-Intel-i586-revive/refs/heads/main/package_inteli586_index.json`
   2. *OK* → *Tools > Board > Boards Manager* → procure **"i586"** →
      instale **Intel i586 Boards**.
   3. Selecione *Tools > Board > Intel i586 Boards > Intel® Galileo Gen2*.
2. **Alimentação — sempre nesta ordem:** ligue primeiro a **fonte de 12 V**
   (7–15 V) e espere cerca de 10 s; só depois conecte o cabo USB na porta
   **USB CLIENT** (a micro-USB ao lado do conector Ethernet). Ligar só pelo
   USB pode danificar a placa.
3. **Porta:** no Windows, a placa aparece como "Galileo" ou
   "Gadget Serial" em *Gerenciador de Dispositivos > Portas (COM)*. Se aparecer
   como dispositivo desconhecido, instale o driver que vem no pacote da IDE
   (`...\Arduino15\packages\Intel\hardware\i586\<versão>\drivers`).
   Selecione essa porta COM em *Tools > Port*.
4. **Firmware da placa:** se o upload falhar logo no início, rode
   *Tools > Firmware Updater* (ou o *Intel Firmware Updater*).
5. **Jumper IOREF:** confira se está em **5V**. O HC-SR04 trabalha em 5 V.
6. **Monitor Serial:** 115200 baud, opção "Newline".

> [!WARNING]
> Monte e altere as ligações **com a placa desligada**. Cada LED precisa de
> um resistor de 220–330 Ω em série. Nunca ligue o pino ECHO com o IOREF em 3,3 V.

> [!NOTE]
> Sem cartão microSD, o sketch carregado é apagado quando a placa é
> desligada. Para os testes isso não importa: basta reenviar.

---

## 2. Mapa de pinos (o mesmo em todos os testes)

| Componente | Pino(s) na Galileo | Observação |
|---|---|---|
| Sensor IR da entrada (OUT) | D2 | VCC 5V, GND |
| HC-SR04 vaga 1 | TRIG D4, ECHO D3 | VCC 5V, GND |
| HC-SR04 vaga 2 | TRIG D10, ECHO D5 | VCC 5V, GND |
| LEDs vaga 1 | verde D7, vermelho D8 | resistor 330 Ω |
| LEDs vaga 2 | verde D9, vermelho D6 | resistor 330 Ω |
| Sinal de entrada | LED onboard **D13** (`L`) + LCD | sem LED externo extra (aceso = vaga disponível) |
| LCD 16x2 I2C | SDA, SCL | VCC 5V, GND; soldar `A2` → endereço `0x23` |
| Serial para o app / log | USB CLIENT (`Serial`) / FTDI (FreeRTOS) | 115200 baud |

Pinos livres: D0/D1 (`Serial1`), D11, A0–A5. Todos os periféricos digitais ficam
em `D2–D13` (sem usar pinos analógicos).

---

## 3. Testes

### T0 — Placa, upload e Serial (`T0_placa`)
- **Ligação:** nenhuma.
- **Faça:** envie o sketch e abra o Monitor Serial.
- **Passa se:** o LED da placa pisca e aparece uma linha por segundo com
  `dt` ≈ 1000 ms.
- **Se falhar:** confira a ordem de alimentação, a porta COM e a placa
  selecionada; tente o Firmware Updater.

### T1 — LEDs (`T1_leds`)
- **Ligação:** os 8 LEDs, conforme a tabela.
- **Passa se:** cada LED acende **sozinho** na ordem que o Serial informa e,
  no fim, todos acendem juntos. Envie `p` para pausar.
- **Se falhar:** LED invertido (perna longa = anodo vai no pino), resistor
  ou pino trocado. Se *nenhum* LED externo acender, confira o GND comum.

### T2 — Sensor infravermelho da entrada (`T2_sensor_ir`)
- **Ligação:** módulo IR + LEDs da entrada.
- **Faça:** passe a mão ou o carrinho na frente do sensor várias vezes.
  Ajuste o potenciômetro do módulo para detectar a ~5–10 cm.
- **Passa se:** aparece `OBSTACULO` com o LED vermelho e `LIVRE` com o
  verde, e o contador de passagens sobe 1 por passagem.
- **Anote:** se o contador de **interrupções** também sobe. Se ficar em 0,
  a leitura funciona, mas a interrupção não; isso será resolvido no firmware
  com FreeRTOS.
- **Se ficar invertido:** troque `NIVEL_OBSTACULO` para `HIGH`.

### T3 — Ultrassônicos (`T3_ultrassom`)
- **Ligação:** os 3 HC-SR04.
- **Faça:**
  1. Envie `1` e teste só a vaga 1. Coloque um objeto plano a **10, 20 e
     50 cm** (medidos com trena) e espere 2 blocos de estatísticas em cada
     distância. Repita com `2` e `3`.
  2. Envie `a` e deixe os três lendo juntos.
  3. Aponte um sensor para o "vazio" (> 4 m): deve aparecer `SEM_DESCIDA`.
  4. Com a placa desligada, solte o fio ECHO de um sensor e religue: deve
     aparecer `SEM_SUBIDA`.
- **Passa se:** a média fica a até ~1–2 cm da trena, o desvio fica abaixo
  de ~1 cm e não há `SEM_SUBIDA` com tudo ligado.
- **Anote:** `maxSubida` e `maxLeitura`. Eles confirmam (ou corrigem) o
  limite de 1 ms para o ECHO subir e os 30 ms por leitura usados na proposta.
- **Se a distância variar muito:** troque o ECHO daquele sensor para D2 ou
  D3. Esses pinos têm acesso rápido na Gen 2 e dão mais precisão.

### T4 — Scanner I2C (`T4_i2c_scanner`)
- **Faça duas vezes:**
  1. **Sem o LCD:** anote os endereços que aparecem. São chips internos da
     Galileo Gen 2.
  2. **Com o LCD:** o endereço **novo** é o do LCD.
- **Passa se:** aparece um endereço novo ao conectar o LCD.

> [!CAUTION]
> Na Galileo Gen 2, o barramento I2C é compartilhado com os expansores de
> E/S da placa. Muitos módulos LCD vêm em **0x27**, endereço que pode
> coincidir com um chip interno. Se o endereço do LCD já aparecer na
> varredura **sem** o LCD, **não use** o LCD nesse endereço. Mude os jumpers
> A0/A1/A2 do módulo PCF8574 ou use um módulo PCF8574A (0x38–0x3F).

### T5 — LCD (`T5_lcd`)
- **Antes:** edite `LCD_ADDR` no início do sketch com o endereço achado no T4.
- **Passa se:** a linha 1 mostra `ParkRT LCD OK` e a linha 2 um contador
  que muda a cada segundo.
- **Se acender e não mostrar texto:** gire o trimpot azul (contraste) atrás
  do módulo.
- **Anote:** o tempo de "escrita 2 linhas" no Serial. Ele é o valor C_LCD
  da equação do prazo do painel.

### T6 — Integrado (`T6_integrado`)
- **Antes:** ajuste `LCD_ADDR` e `LIMIAR_CM` (distância que caracteriza
  "ocupada" na maquete).
- **Faça:**
  1. Coloque e retire carrinhos nas vagas.
  2. Passe a mão no sensor da entrada com vagas livres e com todas
     ocupadas.
  3. Passe duas vezes seguidas (com 2 s de intervalo) com só uma vaga livre.
- **Passa se:**
  - o LED de cada vaga muda em menos de ~1 s após colocar ou retirar o
    carrinho;
  - o LCD mostra `Livres: n/3` correto;
  - a entrada mostra `Vaga X livre` (verde) ou `LOTADO` (vermelho);
  - na 2ª passagem do item 3, aparece `LOTADO`, porque a vaga sugerida
    ficou reservada;
  - o Serial imprime linhas JSON (`{"t":...,"v":[...],...}`) a cada
    segundo e a cada mudança;
  - a linha `# ENTRADA` mostra a reação do LED em microssegundos.

---

## 4. Checklist de resultados

Preencha durante os testes (copie para o relatório/artigo depois).

| Teste | Componente | Passou? | Valores medidos / observações |
|---|---|---|---|
| T0 | Placa + Serial | ☐ | dt = ___ ms |
| T1 | LEDs vaga 1 / 2 / 3 / entrada | ☐ | LEDs com defeito: ___ |
| T2 | Sensor IR | ☐ | distância de detecção ≈ ___ cm; interrupção funciona? ☐ sim ☐ não |
| T3 | HC-SR04 vaga 1 | ☐ | 10 cm → ___ / 20 cm → ___ / 50 cm → ___; desvio ___ |
| T3 | HC-SR04 vaga 2 | ☐ | 10 cm → ___ / 20 cm → ___ / 50 cm → ___; desvio ___ |
| T3 | HC-SR04 vaga 3 | ☐ | 10 cm → ___ / 20 cm → ___ / 50 cm → ___; desvio ___ |
| T3 | Sem eco | ☐ | SEM_DESCIDA ok? ☐  SEM_SUBIDA ok? ☐; maxSubida = ___ µs; maxLeitura = ___ µs |
| T4 | I2C | ☐ | internos: ___; LCD: 0x___ |
| T5 | LCD | ☐ | escrita 2 linhas = ___ µs (máx ___ µs) |
| T6 | Integrado | ☐ | reação LED entrada máx = ___ µs; limiar = ___ cm |

Quando algum teste falhar, anote a mensagem exata do Serial (ou tire uma
foto da montagem) e me envie para analisarmos.
