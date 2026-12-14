# ParkRT — Monitoramento de Vagas de Estacionamento em Tempo Real

Protótipo de orientação de vagas no modelo de *shopping* (sem cancela mecânica) desenvolvido na disciplina **BCC722 — Programação de Sistemas de Tempo Real** (DECOM / UFOP) sobre a placa **Intel Galileo Gen 2** (`Quark X1000` @ 400 MHz) executando **FreeRTOS V11.3.3 *bare-metal*** (carregado via GRUB em microSD), com comparação empírica justa frente a um laço sequencial (*superloop*) equivalente.

> **Vídeo demonstrativo (YouTube, ≤ 3 min):** https://www.youtube.com/watch?v=paqBRvxMJ24

---

## Autores
- Matheus Bueno Silva Rios (21.1.1078)
- Pedro Henrique Carvalho Martins (21.2.1240)
- Raphael Gandra dos Reis (21.1.1901)
- Rodrigo Max Tavares (20.2.1084)
- Sávio Augusto Gonçalves Barbosa (21.1.1044)

---

## Principais Resultados (Bancada — 146 chegadas reais)

| Métrica (medida via `RDTSC` @ 400 MHz) | **FreeRTOS V11.3.3** (65 amostras) | **Superloop** (81 amostras) | Ganho |
| :--- | :---: | :---: | :---: |
| **E1 — Reação LED entrada (`D_E = 50 ms`, máx.)** | **`16 µs`** (0 violações) | `30.235 µs` (`30,24 ms`) | **1.890× menor** |
| **E1 — Reação LED durante eco/timeout** | **`13 µs`** (preempção!) | `30.235 µs` (bloqueado) | **2.326× menor** |
| **E2 — Jitter máx. do ciclo de sensores (300 ms)** | **`13 µs`** (`0,004%`) | `73.802 µs` (`24,60%`) | **5.677× menor** |
| **E3 — Falha física de sensor (`ECHO` solto)** | `VAGA_FALHA` + autorrecuperação | Equivalente | Validado |
| **E5 — Binário ELF (`.text` + `.data` + `.bss`)** | `147.978 B` (`heap` estável: `42.752 B` livres) | `69.123 B` (`528 B` pilha) | `+78,9 KB` (`0,03%` RAM) |

---

## Arquitetura e Destaques Técnicos

- **Escalonamento preemptivo (FreeRTOS V11.3.3 `IA32_flat`):**
  - `TaskEntrada` (prio. 4, acordada por semáforo da ISR de 1 ms ao ler `D2`): reserva vaga livre sob *mutex* com herança de prioridade, aciona `D13` em $\le 16\,\mu\text{s}$ e sinaliza `TaskPainel`.
  - `TaskSensores` (prio. 3, periódica `300 ms` via `vTaskDelayUntil`): mede os 2× HC-SR04 fora do *mutex* (timeout 30 ms, pausa 15 ms, filtro $N=3$, histerese, detecção de falha após 5 leituras inválidas).
  - `TaskPainel` (prio. 2, acordada por fila): atualiza os 4 LEDs de vaga e o LCD 16×2 com *cache* de linha.
  - `TaskApp` / `TaskLog` (prio. 1): telemetria JSON a cada 1 s, comandos remotos e descarga dos relatórios CSV fora das janelas de medição.
- **I2C em *software* isolado (sem solda no LCD `0x27`):** resolve o conflito com o expansor interno `PCAL9535A (0x27)` da Galileo Gen 2 usando `D11` (SDA com resistor série 330 Ω) e `D12` (SCL).
- **Driver Ethernet UDP *bare-metal* (`firmware/parkrt/galileo_eth.c`):** controlador Synopsys GMAC do Quark X1000 (`PCI 00:14.6`), sem IRQ PCI, enviando JSON/eventos/CSV em broadcast UDP (`:5005`) e recebendo comandos (`:5006`) — dispensa cabo FTDI USB-Serial e funciona ligado direto no PC ou no roteador.
- **Aplicativo Web/Celular (`app_web/`):** interface responsiva em HTML/JavaScript servida por `ponte_serial.ps1` (nativo no Windows, zero dependências) ou `server.js` (Node.js).

---

## Pinagem Validada (Intel Galileo Gen 2, `IOREF = 5 V`)

| Pino | Sinal / Componente | GPIO Quark / Expansor |
| :---: | :--- | :--- |
| `D2` | Sensor IR entrada (`OUT`, `LOW` = obstáculo) | IOH GPIO bit 5 (nativo) |
| `D3` / `D4` | Vaga 1 HC-SR04 `ECHO` / `TRIG` | IOH bit 6 / Legacy SUS bit 4 |
| `D5` / `D10` | Vaga 2 HC-SR04 `ECHO` / `TRIG` | Legacy CORE bit 0 / IOH bit 2 |
| `D7` / `D8` | Vaga 1 LED verde / vermelho (330 Ω) | `EXP1 (0x26)` bits 6 e 8 |
| `D9` / `D6` | Vaga 2 LED verde / vermelho (330 Ω) | Legacy SUS bit 2 / CORE bit 1 |
| `D11` / `D12` | LCD 16×2 `PCF8574T` (`0x27`) `SDA` (330 Ω) / `SCL` | Legacy SUS bit 3 / IOH bit 7 |
| `D13` | LED integrado (`L`) — sinal imediato de entrada | Legacy SUS bit 5 (nativo) |
| `RJ45` | Ethernet 10/100 Mbps | PCI `00:14.6` (GMAC) |

---

## Estrutura do Repositório

```text
├── firmware/
│   ├── parkrt/                 # Código C compartilhado + main_freertos.c + main_superloop.c
│   │   ├── galileo_pins.c/.h   # Driver de GPIOs nativos e muxes da Galileo Gen 2 + RDTSC
│   │   ├── galileo_eth.c/.h    # Driver Ethernet UDP bare-metal (Quark X1000 GMAC)
│   │   ├── lcd_softi2c.c/.h    # Driver LCD 16x2 PCF8574T via soft-I2C sem solda
│   │   ├── parkrt_common.c/.h  # Filtros, histerese, reservas, JSON e instrumentação E1-E3
│   │   ├── main_freertos.c     # Versão oficial FreeRTOS V11.3.3 (5 tarefas + mutex + fila)
│   │   └── main_superloop.c    # Versão equivalente em laço sequencial (comparação justa)
│   ├── galileo_demo/           # BSP Intel Galileo Gen 2 (com correções em GPIO_I2C.c e printf-stdarg.c)
│   ├── FreeRTOS_Source/        # Kernel FreeRTOS V11.3.3 (IA32_flat + heap_4)
│   └── build.bat / build.ps1   # Compilação nativa Windows com i686-elf-gcc
├── app_web/
│   ├── index.html              # Aplicativo responsivo para celular e PC
│   ├── ponte_serial.ps1        # Ponte Ethernet UDP (:5005/:5006) + Serial + servidor HTTP (:8080)
│   ├── iniciar_servidor.bat    # Atalho de 1 clique no Windows
│   └── server.js               # Alternativa em Node.js
├── experimentos/               # Relatórios e CSVs brutos coletados na Galileo Gen 2 (E1, E2, E5)
├── testes_componentes/         # Sketches individuais T0..T8 de validação de hardware
├── artigo/                     # Artigo final em LaTeX (template SBC) + PDF compilado
└── proposta/                   # Proposta revisada da disciplina
```

---

## Como Compilar e Executar

1. **Compilar os firmwares (`ParkRT_FreeRTOS.elf` e `ParkRT_Superloop.elf`):**
   ```powershell
   .\firmware\build.bat all -Clean
   ```
2. **Gravar no cartão microSD da Galileo Gen 2:**
   - Copie `firmware\build\RTOSDemo.elf` (cópia de `ParkRT_FreeRTOS.elf`) para `D:\kernel\RTOSDemo.elf` no cartão microSD configurado com GRUB Multiboot.
   - Para executar o *superloop*, substitua `D:\kernel\RTOSDemo.elf` por `firmware\build\ParkRT_Superloop.elf`.
3. **Executar o protótipo + aplicativo web/celular:**
   - Conecte o cabo Ethernet entre a Galileo e o PC (ou roteador) e ligue a fonte 12 V.
   - Execute `app_web\iniciar_servidor.bat` e abra `http://localhost:8080` no PC ou `http://<IP-DO-PC>:8080` no celular.
   - Atalhos no terminal do servidor: `e` (iniciar/parar medição E1–E2 e salvar CSV em `experimentos/`), `r` (baixar relatório), `m` (alternar modo Maquete 15 cm / Real UFOP 100 cm), `l` (exibir resumo no LCD).
