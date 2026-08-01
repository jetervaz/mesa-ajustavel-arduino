/*
 * Mesa de trabalho com altura ajustavel - Controlador Arduino
 * -----------------------------------------------------------
 * Placa : Arduino UNO + Ethernet Shield (W5100)
 * Funcao: aciona dois reles (SUBIR / DESCER) que substituem os
 *         botoes pulsantes originais da mesa, e expoe uma
 *         interface web na rede local para controle.
 *
 * Modos de operacao (na pagina web e no teclado):
 *   - PULSANTE ("segurar"): a mesa se move enquanto o botao
 *     estiver pressionado. O navegador manda um ping a cada
 *     250 ms; o Arduino desliga sozinho se ficar HOLD_TIMEOUT_MS
 *     sem receber ping (protege contra queda de rede / mouseup
 *     perdido). E' o "deadman switch".
 *   - TRAVA ("clico pra ligar / clico pra parar"): a mesa se move
 *     ate um novo clique de parar (ou ate o corte de seguranca).
 *
 * SEGURANCA:
 *   - Intertravamento: nunca energiza os dois reles juntos.
 *   - Dead-time ao inverter o sentido (DIR_DEAD_TIME_MS).
 *   - Corte absoluto por tempo (MAX_RUN_MS).
 *
 * Enderecos HTTP:
 *   GET /            -> pagina de controle (HTML)
 *   GET /hold/up     -> ping do modo pulsante, sentido subir
 *   GET /hold/down   -> ping do modo pulsante, sentido descer
 *   GET /latch/up    -> liga trava subindo
 *   GET /latch/down  -> liga trava descendo
 *   GET /stop        -> para tudo
 *   GET /status      -> estado atual em JSON
 */

#include <SPI.h>
#include <Ethernet.h>

// ======================= CONFIGURACAO =======================

// --- Pinos dos reles ---
// Evite os pinos usados pelo Ethernet Shield: 4 (SD), 10 (SS),
// 11, 12, 13 (SPI). Os pinos 2 e 3 estao livres.
const uint8_t RELAY_UP_PIN   = 2;   // rele que faz SUBIR
const uint8_t RELAY_DOWN_PIN = 3;   // rele que faz DESCER

// A maioria dos modulos rele chineses e' ACIONADO EM NIVEL BAIXO.
// Se o seu liga em nivel ALTO, troque para 0.
const uint8_t RELAY_ACTIVE_LOW = 1;

// --- Parametros de seguranca (em milissegundos) ---
const unsigned long HOLD_TIMEOUT_MS  = 700;    // deadman do modo pulsante
const unsigned long MAX_RUN_MS       = 30000;  // corte absoluto de acionamento
const unsigned long DIR_DEAD_TIME_MS = 300;    // pausa ao inverter o sentido

// --- Rede ---
byte mac[] = { 0xDE, 0xAD, 0xBE, 0xEF, 0xFE, 0xED };
// IP estatico usado como reserva caso o DHCP falhe. Ajuste para
// a sua rede (ou deixe; se o DHCP funcionar, ele nem e' usado).
IPAddress fallbackIp(192, 168, 1, 177);

EthernetServer server(80);

// ======================= ESTADO =============================

enum Dir  { IDLE, UP, DOWN };
enum Mode { M_IDLE, M_HOLD, M_LATCH };

Dir  curDir  = IDLE;
Mode curMode = M_IDLE;
unsigned long lastHoldPing = 0;
unsigned long moveStart    = 0;

// ==================== CONTROLE DOS RELES ====================

inline void relaySet(uint8_t pin, bool on) {
  if (RELAY_ACTIVE_LOW) digitalWrite(pin, on ? LOW : HIGH);
  else                  digitalWrite(pin, on ? HIGH : LOW);
}

void allOff() {
  relaySet(RELAY_UP_PIN,   false);
  relaySet(RELAY_DOWN_PIN, false);
}

void stopMove() {
  allOff();
  curDir  = IDLE;
  curMode = M_IDLE;
}

// Liga um sentido. Garante intertravamento e dead-time.
void startMove(Dir d, Mode m) {
  if (d != UP && d != DOWN) return;

  // Ja esta indo nesse sentido/modo? So renova o watchdog do hold.
  if (d == curDir && m == curMode) {
    if (m == M_HOLD) lastHoldPing = millis();
    return;
  }

  // Se estava indo no sentido oposto, desliga e espera o dead-time
  // antes de inverter (protege o motor e os contatos do rele).
  if (curDir != IDLE && curDir != d) {
    allOff();
    delay(DIR_DEAD_TIME_MS);
  }

  allOff();  // garantia extra de intertravamento
  relaySet(d == UP ? RELAY_UP_PIN : RELAY_DOWN_PIN, true);

  curDir       = d;
  curMode      = m;
  moveStart    = millis();
  lastHoldPing = millis();
}

// ===================== SERVIDOR WEB =========================

const char INDEX_HTML[] PROGMEM = R"rawhtml(<!doctype html>
<html lang="pt-br"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no">
<title>Mesa Ajustavel</title>
<style>
:root{color-scheme:dark}
*{box-sizing:border-box;-webkit-user-select:none;user-select:none;-webkit-tap-highlight-color:transparent}
body{margin:0;font-family:system-ui,Segoe UI,Roboto,sans-serif;background:#0f1115;color:#e7e9ee;
     display:flex;flex-direction:column;align-items:center;gap:18px;padding:22px 16px 40px}
h1{font-size:1.25rem;margin:.2rem 0 0;font-weight:600}
#state{font-size:.95rem;color:#9aa3b2;min-height:1.2em}
.badge{padding:2px 10px;border-radius:999px;font-weight:600}
.up{background:#123a1e;color:#5be584}.down{background:#3a1212;color:#ff8a8a}.idle{background:#1c2130;color:#9aa3b2}
.grid{display:grid;grid-template-columns:1fr;gap:14px;width:100%;max-width:420px}
button{border:0;border-radius:16px;color:#fff;font-size:1.15rem;font-weight:700;padding:26px;
       touch-action:none;cursor:pointer;transition:filter .1s,transform .05s}
button:active{transform:scale(.98)}
.hold{background:#1f6feb;box-shadow:0 6px 0 #14458f}
.hold.act{filter:brightness(1.25)}
.row{display:grid;grid-template-columns:1fr 1fr;gap:12px}
.latch{background:#30363d;font-size:1rem;padding:18px}
.latch.on{background:#8957e5;box-shadow:0 4px 0 #5a3aa0}
.stop{background:#da3633;font-size:1.3rem;padding:30px;box-shadow:0 6px 0 #8c1c1a}
small{color:#6b7280;text-align:center;line-height:1.5;max-width:420px}
kbd{background:#1c2130;border:1px solid #333a48;border-radius:6px;padding:1px 6px;font-size:.8em}
</style></head>
<body>
<h1>Mesa de trabalho</h1>
<div id="state">conectando...</div>
<div class="grid">
  <button id="up"   class="hold">&#9650;&nbsp; SUBIR (segurar)</button>
  <button id="down" class="hold">&#9660;&nbsp; DESCER (segurar)</button>
  <div class="row">
    <button id="lup"  class="latch">Subir (trava)</button>
    <button id="ldn"  class="latch">Descer (trava)</button>
  </div>
  <button id="stop" class="stop">&#9632; PARAR</button>
</div>
<small>Teclado: <kbd>&uarr;</kbd>/<kbd>W</kbd> sobe &middot; <kbd>&darr;</kbd>/<kbd>S</kbd> desce
(segurar) &middot; <kbd>Espaco</kbd>/<kbd>Esc</kbd> para. Botoes "segurar" e as setas movem so
enquanto pressionados; se soltar ou a rede cair, a mesa para sozinha.</small>
<script>
const $=id=>document.getElementById(id);
let state={dir:'idle',mode:'idle'}, holding=null, timer=null;
const api=p=>fetch(p,{cache:'no-store'}).catch(()=>{});

function startHold(dir){
  if(holding===dir)return;
  holding=dir; api('/hold/'+dir);
  clearInterval(timer); timer=setInterval(()=>api('/hold/'+dir),250);
  $(dir==='up'?'up':'down').classList.add('act');
}
function stopHold(){
  if(!holding)return;
  $(holding==='up'?'up':'down').classList.remove('act');
  holding=null; clearInterval(timer); timer=null; api('/stop');
}
function latch(dir){
  if(state.dir===dir && state.mode==='latch') api('/stop');
  else api('/latch/'+dir);
}
function stopAll(){stopHold(); api('/stop');}

function bindHold(el,dir){
  el.addEventListener('pointerdown',e=>{e.preventDefault();startHold(dir);});
  ['pointerup','pointerleave','pointercancel'].forEach(ev=>el.addEventListener(ev,stopHold));
  el.addEventListener('contextmenu',e=>e.preventDefault());
}
bindHold($('up'),'up'); bindHold($('down'),'down');
$('lup').onclick=()=>latch('up');
$('ldn').onclick=()=>latch('down');
$('stop').onclick=stopAll;

addEventListener('keydown',e=>{
  if(e.repeat||e.metaKey||e.ctrlKey)return;
  if(e.key==='ArrowUp'||e.key==='w'||e.key==='W'){e.preventDefault();startHold('up');}
  else if(e.key==='ArrowDown'||e.key==='s'||e.key==='S'){e.preventDefault();startHold('down');}
  else if(e.key===' '||e.key==='Escape'){e.preventDefault();stopAll();}
});
addEventListener('keyup',e=>{
  if(['ArrowUp','w','W','ArrowDown','s','S'].includes(e.key))stopHold();
});
addEventListener('blur',stopHold); // perdeu o foco da aba -> para

function render(){
  const s=$('state'), d=state.dir;
  const txt=d==='up'?'SUBINDO':d==='down'?'DESCENDO':'parada';
  s.innerHTML='Estado: <span class="badge '+(d==='idle'?'idle':d)+'">'+txt+'</span>'
             +(state.mode!=='idle'?' <small>('+(state.mode==='hold'?'segurar':'trava')+')</small>':'');
  $('lup').classList.toggle('on',d==='up'&&state.mode==='latch');
  $('ldn').classList.toggle('on',d==='down'&&state.mode==='latch');
}
async function poll(){
  try{const r=await fetch('/status',{cache:'no-store'}); state=await r.json(); render();}
  catch(e){ $('state').textContent='sem conexao com a mesa...'; }
}
setInterval(poll,500); poll();
</script></body></html>)rawhtml";

void sendHeader(EthernetClient &c, const __FlashStringHelper *ctype) {
  c.println(F("HTTP/1.1 200 OK"));
  c.print(F("Content-Type: "));
  c.println(ctype);
  c.println(F("Connection: close"));
  c.println(F("Cache-Control: no-store"));
  c.println();
}

void sendIndex(EthernetClient &c) {
  sendHeader(c, F("text/html; charset=utf-8"));
  // Envia o HTML da flash (PROGMEM) em blocos, sem gastar RAM.
  const char *p = INDEX_HTML;
  char buf[64];
  uint8_t n = 0;
  char ch;
  while ((ch = pgm_read_byte(p++)) != 0) {
    buf[n++] = ch;
    if (n == sizeof(buf)) { c.write((const uint8_t *)buf, n); n = 0; }
  }
  if (n) c.write((const uint8_t *)buf, n);
}

void sendStatus(EthernetClient &c) {
  sendHeader(c, F("application/json"));
  const char *d = curDir == UP ? "up" : curDir == DOWN ? "down" : "idle";
  const char *m = curMode == M_HOLD ? "hold" : curMode == M_LATCH ? "latch" : "idle";
  unsigned long runMs = (curDir == IDLE) ? 0 : (millis() - moveStart);
  c.print(F("{\"dir\":\""));   c.print(d);
  c.print(F("\",\"mode\":\"")); c.print(m);
  c.print(F("\",\"runMs\":")); c.print(runMs);
  c.print(F("}"));
}

void sendOk(EthernetClient &c) {
  sendHeader(c, F("text/plain"));
  c.print(F("ok"));
}

// Le a linha de requisicao e roteia. Retorna apos responder.
void handleClient(EthernetClient &c) {
  // Primeira linha: "GET /caminho HTTP/1.1"
  String reqLine = c.readStringUntil('\n');
  int s1 = reqLine.indexOf(' ');
  int s2 = reqLine.indexOf(' ', s1 + 1);
  String path = (s1 >= 0 && s2 > s1) ? reqLine.substring(s1 + 1, s2) : String('/');

  // Descarta o resto dos cabecalhos.
  while (c.connected() && c.available()) {
    String h = c.readStringUntil('\n');
    if (h == "\r" || h.length() == 0) break;
  }

  if      (path.startsWith("/hold/up"))    { startMove(UP,   M_HOLD);  sendOk(c); }
  else if (path.startsWith("/hold/down"))  { startMove(DOWN, M_HOLD);  sendOk(c); }
  else if (path.startsWith("/latch/up"))   { startMove(UP,   M_LATCH); sendOk(c); }
  else if (path.startsWith("/latch/down")) { startMove(DOWN, M_LATCH); sendOk(c); }
  else if (path.startsWith("/stop"))       { stopMove();               sendOk(c); }
  else if (path.startsWith("/status"))     { sendStatus(c); }
  else                                     { sendIndex(c); }
}

// ======================= ARDUINO ============================

void setup() {
  pinMode(RELAY_UP_PIN,   OUTPUT);
  pinMode(RELAY_DOWN_PIN, OUTPUT);
  allOff();  // garante os reles desligados no boot

  Serial.begin(9600);

  if (Ethernet.begin(mac) == 0) {
    Serial.println(F("DHCP falhou, usando IP estatico de reserva."));
    Ethernet.begin(mac, fallbackIp);
  }
  server.begin();

  Serial.print(F("Mesa pronta. Acesse: http://"));
  Serial.println(Ethernet.localIP());
}

void loop() {
  // 1) Atende requisicoes web.
  EthernetClient client = server.available();
  if (client) {
    handleClient(client);
    delay(1);          // deixa o buffer de saida esvaziar
    client.stop();
  }

  // 2) Rotinas de seguranca (rodam sempre).
  if (curDir != IDLE) {
    unsigned long now = millis();
    // Deadman do modo pulsante.
    if (curMode == M_HOLD && (now - lastHoldPing) > HOLD_TIMEOUT_MS) stopMove();
    // Corte absoluto por tempo.
    if ((now - moveStart) > MAX_RUN_MS) stopMove();
  }

  // 3) Manutencao do lease DHCP.
  Ethernet.maintain();
}
