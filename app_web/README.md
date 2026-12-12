# ParkRT — Aplicativo Web (Celular e Navegador)

Interface responsiva em HTML/CSS/JavaScript que exibe em tempo real o estado das
**2 vagas** (`LIVRE`, `RESERVADA`, `OCUPADA` ou `FALHA`), o placar de vagas
disponíveis e os eventos da entrada, lendo o JSON enviado pela **Intel Galileo Gen 2**
pela comunicação serial (115200 baud) — funciona tanto com o `T6_integrado.ino`
quanto com o firmware oficial em FreeRTOS (via FTDI).

## Como usar agora (sem instalar nada!)

### Opção A — Celular + PC na mesma rede Wi-Fi (recomendada)
1. **Feche o Monitor Serial da Arduino IDE** (o Windows só deixa um programa abrir a porta `COM3` por vez).
2. Dê um duplo clique em **`iniciar_servidor.bat`** (usa o PowerShell nativo do Windows, sem precisar instalar Node.js nem Python).
3. Se o Firewall do Windows perguntar, clique em **Permitir acesso** (rede privada).
4. A janela vai mostrar os endereços, por exemplo:
   - No PC: `http://localhost:8080`
   - No celular (Android ou iPhone, na mesma rede Wi-Fi): `http://192.168.0.11:8080`
5. Abra o endereço no navegador do celular e teste colocando/tirando os carrinhos das vagas!

### Opção B — Direto no Chrome / Edge do PC (Web Serial API)
1. Feche o Monitor Serial da Arduino IDE.
2. Abra o arquivo **`index.html`** no Chrome ou Edge.
3. Clique em **"Conectar Serial (PC)"** e selecione a porta `COM` da Galileo.

### Opção C — Usando Node.js (alternativa multiplataforma)
Se preferir rodar a ponte em Node.js:
```bash
npm install
node server.js COM3
```
