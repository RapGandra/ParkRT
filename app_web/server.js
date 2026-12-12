/**
 * ParkRT - Ponte Serial + Servidor Web em Node.js (alternativa multiplataforma)
 *
 * Uso (caso tenha Node.js instalado):
 *   npm install
 *   node server.js COM3
 *
 * Serve index.html na porta 8080 e expoe GET /api/status para celulares e
 * navegadores na mesma rede Wi-Fi local.
 */

const fs = require('fs');
const path = require('path');
const http = require('http');
const os = require('os');
const { SerialPort } = require('serialport');
const { ReadlineParser } = require('@serialport/parser-readline');

const SERIAL_PORT = process.argv[2] || 'COM3';
const BAUD_RATE = 115200;
const HTTP_PORT = 8080;

let connected = false;
let lastError = '';
let lastState = null;
const events = [];

const port = new SerialPort({ path: SERIAL_PORT, baudRate: BAUD_RATE, autoOpen: true });
const parser = port.pipe(new ReadlineParser({ delimiter: '\n' }));

port.on('open', () => {
  connected = true;
  lastError = '';
  console.log(`[Serial] Conectado em ${SERIAL_PORT} (${BAUD_RATE} baud)`);
});

port.on('error', (err) => {
  connected = false;
  lastError = err.message;
  console.error('[Serial] Erro:', err.message);
});

port.on('close', () => {
  connected = false;
  lastError = `Serial desconectada (${SERIAL_PORT})`;
});

parser.on('data', (raw) => {
  const line = raw.trim();
  if (line.startsWith('{') && line.endsWith('}')) {
    try {
      lastState = JSON.parse(line);
      console.log('[JSON]', line);
    } catch (_) {}
  } else if (line.includes('ENTRADA:')) {
    events.unshift(line);
    if (events.length > 20) events.pop();
    console.log('[EVENTO]', line);
  }
});

const server = http.createServer((req, res) => {
  if (req.url === '/' || req.url === '/index.html') {
    res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8', 'Cache-Control': 'no-store' });
    fs.createReadStream(path.join(__dirname, 'index.html')).pipe(res);
    return;
  }
  if (req.url.startsWith('/api/status')) {
    res.writeHead(200, {
      'Content-Type': 'application/json; charset=utf-8',
      'Cache-Control': 'no-store',
      'Access-Control-Allow-Origin': '*'
    });
    res.end(JSON.stringify({ connected, port: SERIAL_PORT, error: lastError, state: lastState, events }));
    return;
  }
  res.writeHead(404);
  res.end('Not found');
});

server.listen(HTTP_PORT, '0.0.0.0', () => {
  console.log(`PC      : http://localhost:${HTTP_PORT}`);
  const nets = os.networkInterfaces();
  for (const name of Object.keys(nets)) {
    for (const net of nets[name]) {
      if (net.family === 'IPv4' && !net.internal) {
        console.log(`CELULAR : http://${net.address}:${HTTP_PORT}`);
      }
    }
  }
});
