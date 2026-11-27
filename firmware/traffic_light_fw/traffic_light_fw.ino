// Do Not Disturb desk traffic light: Seeed XIAO ESP32-C3 + 5 LEDs of WS2812B strip (60 LEDs/m), DIN on D1.
//
// Two ways to drive it, both always on:
//
// 1. Phone or browser over Wi-Fi (no computer needed). First power-up: the green light breathes and the
//    board opens a hotspot called "TrafficLight-XXXX". Join it with your phone, the setup page pops up
//    (or open http://192.168.4.1), pick your home Wi-Fi and type the password. After that the control
//    page lives at http://trafficlight.local (or the IP address the setup page shows). A color set from
//    the page stays on until you change it, or for the number of minutes you pick.
//    To change networks: open "Wi-Fi settings" on the page, or hold the BOOT button for 3 seconds.
//
// 2. A computer over USB serial, single letters (for your own automation scripts):
//      R red   Y yellow   B blinking yellow   G green   O off
//      ? replies "traffic-light"   I prints the IP address   W forgets Wi-Fi and reopens the hotspot
//    Send the current letter about once a second as a heartbeat. If nothing arrives for 15 seconds,
//    a color set over USB turns itself off, so it never gets stuck when the laptop sleeps or the cable
//    comes out. While a computer is sending letters it wins: the page shows "controlled over USB".
//
// The strip runs up from the bottom: LEDs 0 / 2 / 4 sit behind green / yellow / red, 1 and 3 stay off.
// Build: arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32C3 (USB CDC is on by default on this board.
// Don't add CDCOnBoot=cdc: on the XIAO that value turns it off.)
// Library: Adafruit NeoPixel. Everything else ships with the ESP32 Arduino core.
#include <Adafruit_NeoPixel.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>

const int PIN = D1;   // not D0: D0 is GPIO2, a boot strapping pin, and a strip on it can stop the board from booting
const int BOOT_BTN = 9;  // the XIAO's BOOT button (GPIO9); after boot it is an ordinary input
const int N = 5;
const int GREEN = 0, YELLOW = 2, RED = 4;
const unsigned long TIMEOUT_MS = 15000;     // USB heartbeat timeout
const unsigned long JOIN_MS = 20000;        // how long to try a network typed on the setup page
const char *HOST = "trafficlight";          // -> http://trafficlight.local

Adafruit_NeoPixel strip(N, PIN, NEO_GRB + NEO_KHZ800);
WebServer server(80);
DNSServer dns;
Preferences prefs;

char mode = 'O';
bool fromUsb = false;          // the current color came over USB (so the heartbeat timeout applies)
unsigned long lastRx = 0;      // last USB letter
unsigned long webUntil = 0;    // web color expiry (millis); 0 = stays until changed
uint8_t bright = 60;           // 0-255, saved

bool portal = false;           // setup hotspot is up
unsigned long portalSince = 0;
String apName;
bool joining = false, joinFailed = false;
unsigned long joinStart = 0, rebootAt = 0;
String pendSsid, pendPass;
unsigned long btnDown = 0;
unsigned long lastRetry = 0;

// ---------- LEDs ----------
void show(int idx, uint32_t color) {
  strip.clear();
  if (idx >= 0) strip.setPixelColor(idx, color);
  strip.show();
}

void render() {
  unsigned long t = millis();
  bool blinkOn = (t / 500) % 2 == 0;
  switch (mode) {
    case 'R': show(RED, strip.Color(255, 0, 0)); break;
    case 'Y': show(YELLOW, strip.Color(255, 140, 0)); break;
    case 'B': show(blinkOn ? YELLOW : -1, strip.Color(255, 140, 0)); break;
    case 'G': show(GREEN, strip.Color(0, 255, 40)); break;
    default:
      if (portal) {  // setup mode: green breathes softly so you know to look for the hotspot
        int p = (t / 8) % 512; int v = p < 256 ? p : 511 - p;
        show(GREEN, strip.Color(0, v / 4, v / 40));
      } else show(-1, 0);
  }
}

bool validMode(char c) { return c == 'R' || c == 'Y' || c == 'B' || c == 'G' || c == 'O'; }

// ---------- helpers ----------
String jsonEsc(const String &s) {
  String o; o.reserve(s.length() + 4);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if ((uint8_t)c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
    else o += c;
  }
  return o;
}

bool online() { return WiFi.status() == WL_CONNECTED; }

void startPortal() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(apName.c_str());
  dns.start(53, "*", WiFi.softAPIP());
  portal = true; portalSince = millis();
  Serial.printf("Setup hotspot \"%s\" at http://%s\n", apName.c_str(), WiFi.softAPIP().toString().c_str());
}

void restartMdns() {
  MDNS.end();
  MDNS.begin(HOST);
  MDNS.addService("http", "tcp", 80);
}

void stopPortal() {
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  portal = false;
  restartMdns();
}

void forgetWifi() {
  prefs.remove("ssid"); prefs.remove("pass");
  Serial.println("Wi-Fi forgotten, restarting into setup");
  delay(300);
  ESP.restart();
}

// ---------- pages ----------
const char CONTROL_HTML[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Traffic Light</title>
<style>
body{margin:0;font-family:system-ui,-apple-system,sans-serif;background:#f4f1ea;color:#222;display:flex;flex-direction:column;align-items:center;padding:24px 16px}
h1{font-size:20px;margin:0 0 16px}
.box{background:#222;border-radius:28px;padding:18px;display:flex;flex-direction:column;gap:16px}
.lamp{width:96px;height:96px;border-radius:50%;border:0;cursor:pointer;opacity:.25;transition:.15s}
.lamp.on{opacity:1;box-shadow:0 0 28px currentColor}
#R{background:#e53935;color:#e53935}#Y{background:#ffa000;color:#ffa000}#G{background:#2e7d32;color:#43a047}
.row{display:flex;gap:8px;flex-wrap:wrap;justify-content:center;margin-top:18px}
button.s{border:1px solid #bbb;background:#fff;border-radius:999px;padding:9px 15px;font-size:15px}
button.s.on{background:#222;color:#fff;border-color:#222}
.note{font-size:13px;color:#666;margin-top:14px;text-align:center;min-height:18px}
label{font-size:14px;margin-top:18px}
a{color:#666;font-size:13px;margin-top:20px}
</style></head><body>
<h1>Do Not Disturb</h1>
<div class="box"><button class="lamp" id="R" aria-label="Red"></button><button class="lamp" id="Y" aria-label="Yellow"></button><button class="lamp" id="G" aria-label="Green"></button></div>
<div class="row"><button class="s" id="B">Blink yellow</button><button class="s" id="O">Off</button></div>
<div class="row" id="dur"><button class="s on" data-m="0">Until I change it</button><button class="s" data-m="30">30 min</button><button class="s" data-m="60">1 h</button><button class="s" data-m="120">2 h</button></div>
<label>Brightness <input type="range" id="br" min="10" max="255"></label>
<div class="note" id="note"></div>
<a href="/setup">Wi-Fi settings</a>
<script>
let mins=0;
document.querySelectorAll('#dur button').forEach(b=>b.onclick=()=>{mins=+b.dataset.m;document.querySelectorAll('#dur button').forEach(x=>x.classList.toggle('on',x===b))});
function draw(s){['R','Y','G','B','O'].forEach(k=>document.getElementById(k).classList.toggle('on',s.m===k||(k==='Y'&&s.m==='B')));
 let n='';if(s.src==='usb')n='Your computer is controlling the light over USB';else if(s.left>0)n='Turns off in '+Math.ceil(s.left/60)+' min';
 document.getElementById('note').textContent=n;const br=document.getElementById('br');if(document.activeElement!==br)br.value=s.b}
function set(q){fetch('/set?'+q,{method:'POST'}).then(r=>r.json()).then(draw)}
['R','Y','G','B','O'].forEach(k=>document.getElementById(k).onclick=()=>set('m='+k+'&min='+(k==='O'?0:mins)));
document.getElementById('br').onchange=e=>set('b='+e.target.value);
function poll(){fetch('/state').then(r=>r.json()).then(draw).catch(()=>{})}
poll();setInterval(poll,2000);
</script></body></html>)HTML";

const char SETUP_HTML[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Traffic Light Wi-Fi</title>
<style>
body{margin:0;font-family:system-ui,-apple-system,sans-serif;background:#f4f1ea;color:#222;padding:24px 16px;max-width:420px;margin:auto}
h1{font-size:20px}ul{list-style:none;padding:0;margin:0 0 12px}li{padding:10px 12px;background:#fff;border-radius:10px;margin-bottom:6px;cursor:pointer}
input{width:100%;box-sizing:border-box;padding:11px;font-size:16px;border:1px solid #bbb;border-radius:10px;margin-bottom:10px}
button{width:100%;padding:12px;font-size:16px;border:0;border-radius:10px;background:#222;color:#fff}
.small{font-size:13px;color:#666}#msg{margin-top:14px}button.ghost{background:#fff;color:#a00;border:1px solid #a00;margin-top:24px}
</style></head><body>
<h1>Connect your light to Wi-Fi</h1>
<p class="small" id="cur"></p>
<p class="small">2.4 GHz networks only. Tap your network, then type its password.</p>
<ul id="list"><li class="small">Looking for networks…</li></ul>
<input id="ssid" placeholder="Network name" autocapitalize="off" autocorrect="off">
<input id="pass" type="password" placeholder="Password">
<button id="go">Connect</button>
<div id="msg"></div>
<p class="small"><a href="/control">Skip: control the light from this hotspot</a></p>
<button class="ghost" id="forget" hidden>Forget this Wi-Fi</button>
<script>
const $=id=>document.getElementById(id);
fetch('/state').then(r=>r.json()).then(s=>{if(s.ssid){$('cur').textContent='Connected to '+s.ssid+' · '+s.ip;$('forget').hidden=false}});
fetch('/scan').then(r=>r.json()).then(l=>{$('list').innerHTML='';if(!l.length)$('list').innerHTML='<li class="small">No networks found. Type the name below.</li>';
 l.forEach(n=>{const li=document.createElement('li');li.textContent=n;li.onclick=()=>{$('ssid').value=n;$('pass').focus()};$('list').appendChild(li)})});
$('go').onclick=()=>{const b=new URLSearchParams({ssid:$('ssid').value,pass:$('pass').value});
 $('msg').textContent='Connecting…';fetch('/wifi',{method:'POST',body:b}).then(()=>setTimeout(check,1500))};
function check(){fetch('/status').then(r=>r.json()).then(s=>{
 if(s.ok){$('msg').innerHTML='Connected! Switch your phone back to your home Wi-Fi, then open <b>http://trafficlight.local</b> or <b>http://'+s.ip+'</b>. Bookmark it. The light restarts now.'}
 else if(s.failed){$('msg').textContent='Could not join. Check the password and that it is a 2.4 GHz network.'}
 else setTimeout(check,1500)}).catch(()=>setTimeout(check,1500))}
$('forget').onclick=()=>{if(confirm('Forget Wi-Fi and reopen the setup hotspot?'))fetch('/forget',{method:'POST'}).then(()=>{$('msg').textContent='Done. Join the TrafficLight hotspot to set it up again.'})};
</script></body></html>)HTML";

String stateJson() {
  long left = 0;
  if (!fromUsb && webUntil && mode != 'O') left = (long)(webUntil - millis()) / 1000;
  String s = "{\"m\":\""; s += mode;
  s += "\",\"src\":\""; s += (fromUsb && mode != 'O') ? "usb" : "web";
  s += "\",\"left\":"; s += left > 0 ? left : 0;
  s += ",\"b\":"; s += bright;
  s += ",\"ssid\":\""; s += online() ? jsonEsc(WiFi.SSID()) : "";
  s += "\",\"ip\":\""; s += online() ? WiFi.localIP().toString() : "";
  s += "\"}";
  return s;
}

void sendHtml(const char *html) {
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html", html);
}

void setupRoutes() {
  server.on("/", HTTP_GET, [] { sendHtml(portal && !online() ? SETUP_HTML : CONTROL_HTML); });
  server.on("/control", HTTP_GET, [] { sendHtml(CONTROL_HTML); });
  server.on("/setup", HTTP_GET, [] { sendHtml(SETUP_HTML); });
  server.on("/state", HTTP_GET, [] { server.send(200, "application/json", stateJson()); });
  server.on("/set", [] {
    if (server.hasArg("b")) {
      int b = constrain(server.arg("b").toInt(), 10, 255);
      bright = b; strip.setBrightness(bright); prefs.putUChar("bright", bright);
    }
    if (server.hasArg("m") && server.arg("m").length() == 1 && validMode(server.arg("m")[0])) {
      mode = server.arg("m")[0];
      fromUsb = false;
      long mins = server.hasArg("min") ? server.arg("min").toInt() : 0;
      webUntil = (mins > 0 && mins <= 24 * 60) ? millis() + (unsigned long)mins * 60000UL : 0;
    }
    server.send(200, "application/json", stateJson());
  });
  server.on("/scan", HTTP_GET, [] {
    int n = WiFi.scanNetworks();   // negative while the radio is busy joining: send an empty list
    if (n < 0) n = 0;
    String s = "[";
    int added = 0;
    for (int i = 0; i < n && added < 20; i++) {
      String id = WiFi.SSID(i);
      if (!id.length()) continue;
      bool dup = false;
      for (int j = 0; j < i; j++) if (WiFi.SSID(j) == id) { dup = true; break; }
      if (dup) continue;
      if (added++) s += ",";
      s += "\""; s += jsonEsc(id); s += "\"";
    }
    s += "]";
    WiFi.scanDelete();
    server.send(200, "application/json", s);
  });
  server.on("/wifi", HTTP_POST, [] {
    pendSsid = server.arg("ssid"); pendPass = server.arg("pass");
    if (!pendSsid.length()) { server.send(400, "text/plain", "missing network name"); return; }
    if (!portal) startPortal();   // keep a way back in if the new network fails
    WiFi.disconnect(false);
    WiFi.begin(pendSsid.c_str(), pendPass.c_str());
    joining = true; joinFailed = false; joinStart = millis();
    server.send(200, "text/plain", "ok");
  });
  server.on("/status", HTTP_GET, [] {
    String s = "{\"ok\":"; s += (!joining && rebootAt) ? "true" : "false";
    s += ",\"failed\":"; s += joinFailed ? "true" : "false";
    s += ",\"ip\":\""; s += online() ? WiFi.localIP().toString() : ""; s += "\"}";
    server.send(200, "application/json", s);
  });
  server.on("/forget", HTTP_POST, [] { server.send(200, "text/plain", "ok"); rebootAt = 0; delay(200); forgetWifi(); });
  server.onNotFound([] {   // captive portal: send every stray request to the setup page
    if (portal) { server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true); server.send(302, "text/plain", ""); }
    else server.send(404, "text/plain", "not found");
  });
}

// ---------- setup / loop ----------
void setup() {
  Serial.begin(115200);
  pinMode(BOOT_BTN, INPUT_PULLUP);
  prefs.begin("light", false);
  bright = prefs.getUChar("bright", 60);
  strip.begin();
  strip.setBrightness(bright);
  // Power-on self test: green, yellow, red for half a second each, so you know right away the LEDs line up
  int order[3] = {GREEN, YELLOW, RED};
  uint32_t colors[3] = {strip.Color(0, 255, 40), strip.Color(255, 140, 0), strip.Color(255, 0, 0)};
  for (int i = 0; i < 3; i++) { show(order[i], colors[i]); delay(500); }
  show(-1, 0);

  uint64_t mac = ESP.getEfuseMac();
  char id[5]; snprintf(id, sizeof id, "%04X", (unsigned)((mac >> 32) & 0xFFFF));
  apName = String("TrafficLight-") + id;

  WiFi.setHostname(HOST);
  WiFi.setAutoReconnect(true);
  String ssid = prefs.getString("ssid", "");
  if (ssid.length()) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), prefs.getString("pass", "").c_str());
    unsigned long t0 = millis();
    while (!online() && millis() - t0 < 15000) delay(100);
    // Router not up yet (say, after a power cut)? Open the hotspot too, but keep retrying the saved network;
    // the loop closes the hotspot as soon as it gets back on.
    if (!online()) startPortal();
  } else {
    startPortal();
  }
  if (online()) Serial.printf("Online: http://%s.local  http://%s\n", HOST, WiFi.localIP().toString().c_str());
  restartMdns();
  setupRoutes();
  server.begin();
}

void loop() {
  unsigned long now = millis();

  while (Serial.available()) {
    char c = Serial.read();
    if (validMode(c)) { mode = c; fromUsb = true; lastRx = now; webUntil = 0; }
    else if (c == '?') Serial.println("traffic-light");   // handshake, to find which serial port is the light
    else if (c == 'I') Serial.println(online() ? WiFi.localIP().toString() : String("offline, hotspot ") + apName);
    else if (c == 'W') forgetWifi();
  }
  if (fromUsb && mode != 'O' && now - lastRx > TIMEOUT_MS) mode = 'O';
  if (!fromUsb && webUntil && (long)(now - webUntil) >= 0) { mode = 'O'; webUntil = 0; }

  // Hold BOOT for 3 s: forget Wi-Fi and reopen the setup hotspot
  if (digitalRead(BOOT_BTN) == LOW) {
    if (!btnDown) btnDown = now;
    else if (now - btnDown > 3000) forgetWifi();
  } else btnDown = 0;

  if (joining) {
    if (online()) {
      prefs.putString("ssid", pendSsid); prefs.putString("pass", pendPass);
      joining = false; rebootAt = now + 8000;   // leave time for the page to show the new address
      Serial.printf("Joined %s: http://%s\n", pendSsid.c_str(), WiFi.localIP().toString().c_str());
    } else if (now - joinStart > JOIN_MS) {
      joining = false; joinFailed = true;
      WiFi.disconnect(false);
    }
  }
  if (rebootAt && (long)(now - rebootAt) >= 0) ESP.restart();

  if (portal) {
    dns.processNextRequest();
    bool haveSaved = prefs.isKey("ssid");
    if (haveSaved && online() && !joining && !rebootAt) stopPortal();   // saved network came back
    else if (haveSaved && !online() && !joining && now - lastRetry > 60000UL) {   // keep knocking once a minute
      lastRetry = now;
      WiFi.begin(prefs.getString("ssid", "").c_str(), prefs.getString("pass", "").c_str());
    }
    // Driven over USB and nobody set up Wi-Fi in 10 minutes: close the hotspot instead of broadcasting forever
    else if (!haveSaved && !joining && fromUsb && now - lastRx < TIMEOUT_MS && now - portalSince > 600000UL) stopPortal();
  }

  server.handleClient();
  render();
  delay(10);
}
