#include <Arduino.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <WebSocketsClient.h>
#include <algorithm>
#include "link_ws.h"
#include "health.h"
#include "shared.h"
#include "settings.h"
#include "audio.h"
#include "api.h"
#include "web.h"

// ---------------------------------------------------------------------
//  WLAN (Station und/oder Einrichtungs-WLAN), mDNS, OTA, WebSocket-Client
// ---------------------------------------------------------------------
#if WIFI_ENABLE
static WebSocketsClient ws;
static volatile bool runNet = false;
static TaskHandle_t netHandle = nullptr;
static volatile uint32_t sentCalSeq = 0;      // zuletzt gemeldete Kalibrierung
static char authHeader[100] = "";
static volatile bool pendingFinish = false;   // Aufnahme beim Server noch nicht abgeschlossen

static void onWsEvent(WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED: {
      G.cloud = true;
      sentCalSeq = 0;                       // Kalibrierung nach jedem Verbinden erneut melden
      char js[420], name[100], tok[140];
      jstr(name, sizeof(name), S.name);
      jstr(tok, sizeof(tok), S.wsToken);
      snprintf(js, sizeof(js),
               "{\"type\":\"hello\",\"device\":\"%s\",\"name\":%s,\"token\":%s,\"fw\":\"%s\",\"rate\":%d,"
               "\"channels\":%d,\"bits\":16,\"mic_angles\":[45,135,225,315],\"mic_radius_mm\":%d,"
               "\"session\":%lu,\"rec\":%s,\"boot\":%lu}",
               deviceId(), name, tok, FW_VERSION, SAMPLE_RATE, NUM_CH, (int)lroundf(MIC_RADIUS_M * 1000),
               (unsigned long)G.sessionId, G.recording ? "true" : "false", (unsigned long)bootId());
      ws.sendTXT(js);
      dlog("# WebSocket verbunden\n");
      break;
    }
    case WStype_DISCONNECTED:
      if (G.cloud) dlog("# WebSocket getrennt\n");
      G.cloud = false;
      break;
    case WStype_TEXT: {
      // Nur das Feld "cmd" (oder "type") zählt – nicht irgendein "start" irgendwo in der Nachricht
      char c[16];
      if (!wsCommand((const char*)payload, length, c, sizeof(c))) break;
      noteActivity();
      if (!strcmp(c, "start")) requestRecording(true, "ws");
      else if (!strcmp(c, "stop")) requestRecording(false, "ws");
      else if (!strcmp(c, "sleep")) requestSleep("ws");
      else if (!strcmp(c, "identify")) { char js[80]; apiCommand("identify", js, sizeof(js)); }
      else if (!strcmp(c, "status")) { char js[256]; statusJson(js, sizeof(js)); ws.sendTXT(js); }
      break;
    }
    default: break;
  }
}

static bool startWs() {
  char host[64], path[64]; uint16_t port; bool ssl;
  if (!S.wsEnable || !S.wsUrl[0]) return false;
  if (!parseWsUrl(S.wsUrl, host, sizeof(host), &port, path, sizeof(path), &ssl)) {
    dlog("# WebSocket-Adresse ungültig: %s\n", S.wsUrl);
    return false;
  }
  if (ssl) ws.beginSSL(host, port, path); else ws.begin(host, port, path);
  if (S.wsToken[0]) {
    snprintf(authHeader, sizeof(authHeader), "Authorization: Bearer %s", S.wsToken);
    ws.setExtraHeaders(authHeader);
  }
  ws.onEvent(onWsEvent);
  ws.setReconnectInterval(3000);
  ws.enableHeartbeat(15000, 5000, 2);
  dlog("# WebSocket: %s\n", S.wsUrl);
  return true;
}

// Erster Aufruf von WiFi.mode() startet den Funk – überwacht vom Startwächter
static bool radioOn = false;                  // Funk läuft (wir haben ihn gestartet und nicht wieder ausgeschaltet)
static bool radioMode(wifi_mode_t m) {
  static bool first = true;
  if (!first) { bool r = WiFi.mode(m); if (r) radioOn = m != WIFI_OFF; return r; }
  first = false;
  healthEnter(M_WIFI);
  bool ok = WiFi.mode(m);
  healthLeave(M_WIFI, ok ? ModState::Ok : ModState::Failed, ok ? "" : "Funk startet nicht");
  if (!ok) dlog("# WLAN startet nicht – das Gerät läuft ohne WLAN weiter\n");
  else { radioOn = m != WIFI_OFF; setupCode(); }                           // fehlt noch einer: jetzt erzeugen – mit laufendem Funk ist der Zufall echt
  return ok;
}

// ---- Verbindungsdetails für status.wifi ----
// Scheitert ein Verbindungsversuch oder reißt die Verbindung ab, meldet der Treiber den Grund
// (ARDUINO_EVENT_WIFI_STA_DISCONNECTED). Der Handler läuft im Ereignis-Task des Arduino-Kerns: er merkt sich nur
// zwei Zahlen, ausgewertet wird im WLAN-Task.
static volatile uint16_t evReason = 0;
static volatile uint32_t evCount = 0;
static void onStaDisconnected(WiFiEvent_t, WiFiEventInfo_t info) {
  evReason = info.wifi_sta_disconnected.reason;
  evCount = evCount + 1;
}

static bool hadLink = false;
static char staSsid[33] = "", staPass[65] = "";   // damit wurde die Station gestartet                // verbunden gewesen, die Trennung ist noch nicht gemeldet

static void readAp(WifiAp& a) {             // Daten des verbundenen WLANs vom Treiber (außerhalb der Sperre)
  snprintf(a.ssid, sizeof(a.ssid), "%s", WiFi.SSID().c_str());
  snprintf(a.ip, sizeof(a.ip), "%s", WiFi.localIP().toString().c_str());
  snprintf(a.gw, sizeof(a.gw), "%s", WiFi.gatewayIP().toString().c_str());
  snprintf(a.bssid, sizeof(a.bssid), "%s", WiFi.BSSIDstr().c_str());
  a.rssi = (int8_t)WiFi.RSSI();
  a.channel = (uint8_t)WiFi.channel();
}

// Verbindung steht / ist weg: Zeiten und Zähler nachführen, dann G.wifiUp setzen
static void noteLink(bool up) {
  WifiAp a; if (up) readAp(a);
  uint32_t now = millis();
  portENTER_CRITICAL(&G.wifiMux);
  WifiLink& w = G.wifi;
  if (up) { w.ap = a; w.upMs = now; w.tries = 0; }
  else if (w.up) { w.wasDown = true; w.downMs = now; }
  w.up = up;
  portEXIT_CRITICAL(&G.wifiMux);
  if (up) hadLink = true;
  G.wifiUp = up;
}

// Gemeldete Trennungen auswerten. Die erste nach einer Verbindung ist der Abriss, jede weitere ein gescheiterter Versuch.
// ASSOC_LEAVE (8) ohne Verbindung kommt von uns selbst (WiFi.disconnect() während der Suche) und zählt nicht.
static void takeDisconnects(uint32_t* seen) {
  uint32_t ev = evCount;
  if (ev == *seen) return;
  uint32_t n = ev - *seen; *seen = ev;
  uint16_t r = evReason;
  if (r == 8 && !hadLink) return;
  if (hadLink) { hadLink = false; n--; }
  portENTER_CRITICAL(&G.wifiMux);
  uint16_t was = G.wifi.reason;
  G.wifi.reason = r;
  G.wifi.tries = (uint16_t)std::min<uint32_t>(G.wifi.tries + n, 9999);
  portEXIT_CRITICAL(&G.wifiMux);
  if (r != was) { char t[60]; dlog("# WLAN \"%s\": %s (Code %u)\n", S.wifiSsid, wifiReasonText(r, t, sizeof(t)), (unsigned)r); }
}

static volatile uint8_t reconf = 0;         // von wsLinkReconfigure(), abgearbeitet im WLAN-Task
static portMUX_TYPE reconfMux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t takeReconf() { portENTER_CRITICAL(&reconfMux); uint8_t r = reconf; reconf = 0; portEXIT_CRITICAL(&reconfMux); return r; }

static void netTask(void*) {
  WiFi.persistent(false);                     // Zugangsdaten liegen in unseren Einstellungen
  WiFi.setHostname(hostName());
  bool apOn = false, staOn = false, services = false, wsOn = false, webOn = false, wsPending = false;
  const uint32_t frames = BLOCK_FRAMES;
  uint8_t* pkt = (uint8_t*)bigAlloc(sizeof(PacketHeader) + frames * NUM_CH * 2);   // fehlt: WLAN geht, Audio-Versand nicht
  int16_t* pcm = pkt ? (int16_t*)(pkt + sizeof(PacketHeader)) : nullptr;
  uint64_t pos = 0; uint32_t seq = 0;
  uint32_t sentSession = 0;                   // Aufnahme, zu der pos gehört
  bool wasCloud = false, announcedRec = false;
  bool autoRcOff = false;                     // Treiber-Neuverbinden aus (solange das Einrichtungs-WLAN offen ist)
  uint32_t lastTry = 0, lastApPoll = 0;
  uint32_t finishedSession = 0;               // diese Aufnahme ist beim Server abgeschlossen
  uint32_t lastStatus = 0;
  static bool evRegistered = false;           // Handler nur einmal anmelden (der Task kann neu starten)
  uint32_t seenEv = evCount, lastApRead = 0;
  int8_t psSet = -1; bool txSet = false;          // angewandter Modem-Schlaf (-1 = noch nicht) und Sendeleistung

  while (runNet) {
    // ---- geänderte Einstellungen übernehmen ----
    uint8_t rc = takeReconf();
    bool logged = false;                      // Verbindungsaufbau schon angekündigt
    if ((rc & (NET_WIFI | NET_SERVER)) && wsOn) { ws.disconnect(); wsOn = false; G.cloud = false; }
    if (rc & NET_WIFI) {                      // Fehlversuche und Grund galten den alten Zugangsdaten
      portENTER_CRITICAL(&G.wifiMux); G.wifi.tries = 0; G.wifi.reason = 0; portEXIT_CRITICAL(&G.wifiMux);
    }
    // Andere Zugangsdaten (dann unten neu verbinden), „Mit WLAN verbinden“ aus oder kein WLAN mehr eingetragen: trennen.
    // Verglichen wird mit dem, womit die Station läuft – S ändert sich schon, bevor rc ankommt.
    bool newCreds = strcmp(staSsid, S.wifiSsid) || strcmp(staPass, S.wifiPass);
    if (staOn && (!wifiStationOn() || ((rc & NET_WIFI) && newCreds))) {
      WiFi.disconnect(false);                 // false: die Zugangsdaten bleiben
      staOn = false; noteLink(false);
      hadLink = false;                        // die Trennung (ASSOC_LEAVE) haben wir selbst ausgelöst
      if (wifiStationOn()) { dlog("# WLAN: neue Zugangsdaten – verbinde mit \"%s\"\n", S.wifiSsid); logged = true; }
      else dlog("# WLAN: %s – getrennt\n", wifiConfigured() ? "„Mit WLAN verbinden“ aus (Zugangsdaten bleiben)" : "kein WLAN eingetragen");
    }
    if (rc & (NET_WIFI | NET_SERVER)) wsPending = true;     // Server neu verbinden, sobald das WLAN steht
    if ((rc & NET_TZ) && services) configTzTime(S.tz, "pool.ntp.org", "time.google.com");
    // ---- Einrichtungs-WLAN auf/zu ----
    if (healthState(M_WIFI) == ModState::Failed) { vTaskDelay(pdMS_TO_TICKS(500)); continue; }
    if (G.setupMode && !apOn) {
      if (!radioMode(WIFI_AP_STA)) continue;  // STA bleibt verbunden; Scannen geht nur mit STA
      WiFi.softAP(deviceId(), setupCode());
      apOn = true;
      dlog("# Einrichtungs-WLAN \"%s\" offen, Code %s -> http://192.168.4.1\n", deviceId(), setupCode());
    } else if (!G.setupMode && apOn) {
      WiFi.softAPdisconnect(true);
      WiFi.mode(WIFI_STA);
      apOn = false;
      dlog("# Einrichtungs-WLAN geschlossen\n");
    }
    // ---- Station ----
    if (wifiStationOn() && !staOn) {
      if (!apOn && !radioMode(WIFI_STA)) continue;
      if (!evRegistered) { WiFi.onEvent(onStaDisconnected, ARDUINO_EVENT_WIFI_STA_DISCONNECTED); evRegistered = true; }
      snprintf(staSsid, sizeof(staSsid), "%s", S.wifiSsid); snprintf(staPass, sizeof(staPass), "%s", S.wifiPass);
      WiFi.begin(staSsid, staPass);
      staOn = true; lastTry = millis();
      if (!logged) dlog("# WLAN: verbinde mit \"%s\"\n", staSsid);
    }
    // ---- Funk leise halten ----
    // Kein Modem-Schlaf (WIFI_PS_NONE): sonst wacht der Funk zu jedem Beacon (~alle 100 ms) mit einem Stromstoß auf –
    // in den Mics als Knacken zu hören (Aufnahme vom 15.12.). Dazu weniger Sendeleistung. Mit Bluetooth verlangt die
    // Funk-Koexistenz den Modem-Schlaf: dann bleibt er an. Gilt für Station und Einrichtungs-WLAN, neu nach jedem Funkstart.
    if (radioOn) {
      int8_t wantSleep = G.bleState == 1;
      if (wantSleep != psSet) {
        WiFi.setSleep(wantSleep);
        psSet = wantSleep;
        dlog("# WLAN: Modem-Schlaf %s\n", wantSleep ? "an (Bluetooth läuft – Knacken im Takt des WLANs möglich)" : "aus (kein Knacken im Audio)");
      }
      if (!txSet) { WiFi.setTxPower(WIFI_TX_POWER); txSet = true; }
    } else { psSet = -1; txSet = false; }
    if (!apOn && !staOn && radioOn) {         // weder Station noch Einrichtungs-WLAN: Funk aus (spart Strom)
      WiFi.mode(WIFI_OFF); radioOn = false; psSet = -1; txSet = false;   // nach dem nächsten Start neu setzen
      dlog("# WLAN-Funk aus\n");
    }
    if (!webOn && (apOn || staOn)) { webBegin(); webOn = true; }

    takeDisconnects(&seenEv);
    bool up = staOn && WiFi.status() == WL_CONNECTED;
    if (up != G.wifiUp) {
      noteLink(up);
      lastApRead = millis();
      if (up) dlog("# WLAN: %s  ->  http://%s.local  (%s)\n", S.wifiSsid, hostName(), WiFi.localIP().toString().c_str());
    } else if (up && millis() - lastApRead > 1000) {   // Signal, Adresse, Zugangspunkt (Roaming) laufend nachführen
      lastApRead = millis();
      WifiAp a; readAp(a);
      portENTER_CRITICAL(&G.wifiMux); G.wifi.ap = a; portEXIT_CRITICAL(&G.wifiMux);
    }
    G.wifiSearching = staOn && !up;
    G.apUp = apOn;
    if (!apOn) G.apClients = 0;
    else if (millis() - lastApPoll > 500) {
      lastApPoll = millis();
      uint8_t was = G.apClients;
      G.apClients = (uint8_t)WiFi.softAPgetStationNum();
      // Handy kommt ins Einrichtungs-WLAN, während der ESP noch das gespeicherte WLAN sucht: Suche abbrechen,
      // sonst springt der Funk weiter über die Kanäle und die Seite lädt nicht ("Verbindung abgebrochen").
      if (G.apClients && !was && staOn && !up) { WiFi.disconnect(false); lastTry = millis(); }
    }
    // ---- gespeichertes WLAN suchen ----
    // Ist das Einrichtungs-WLAN offen, sucht der ESP nicht dauernd (der Funk springt dabei über alle Kanäle und das
    // Handy im Einrichtungs-WLAN verliert die Verbindung): alle 30 s ein Versuch, keiner, solange jemand drin ist.
    // Sonst verbindet der WLAN-Treiber selbst laufend neu.
    if (apOn != autoRcOff) {
      autoRcOff = apOn;
      WiFi.setAutoReconnect(!apOn);
      if (!apOn && staOn && !up) { WiFi.reconnect(); lastTry = millis(); }
    }
    if (apOn && staOn && !up && !G.apClients && millis() - lastTry > STA_RETRY_AP_S * 1000UL) {
      WiFi.reconnect(); lastTry = millis();
    }
    if (up && !services) {
      services = true;
      configTzTime(S.tz, "pool.ntp.org", "time.google.com");
      if (MDNS.begin(hostName())) MDNS.addService("http", "tcp", 80);
      ArduinoOTA.setHostname(hostName());
      ArduinoOTA.setPassword(adminPassword());
      ArduinoOTA.begin();
      wsOn = startWs(); wsPending = false;
    }
    if (up && services && wsPending) { wsPending = false; wsOn = startWs(); }
    if (services) ArduinoOTA.handle();
    if (wsOn) ws.loop();
    if (!up) G.cloud = false;

    // ---- Audio an den Server ----
    bool reconnected = G.cloud && !wasCloud;
    wasCloud = G.cloud;
    if (reconnected) announcedRec = false;
    if (G.cloud && G.recording && pkt) {
      // Neue Aufnahme: vom Anfang der Aufnahme senden. Gleiche Aufnahme nach einem WLAN-Aussetzer:
      // 3 s vor der Abrissstelle weitermachen (was im abreißenden TCP-Strom verloren ging, kommt nochmal;
      // der Empfänger verwirft Doppeltes). Der Puffer reicht AUDIO_LOG_SECONDS zurück.
      if (sentSession != G.sessionId) { sentSession = G.sessionId; pos = G.recStartFrame; seq = 0; announcedRec = false; }
      else if (reconnected) {
        uint64_t back = 3ULL * SAMPLE_RATE;
        pos = pos > G.recStartFrame + back ? pos - back : G.recStartFrame;
      }
      if (!announcedRec) {
        char js[160];
        snprintf(js, sizeof(js), "{\"type\":\"rec\",\"rec\":true,\"session\":%lu,\"boot\":%lu,\"start_frame\":%lu}",
                 (unsigned long)G.sessionId, (unsigned long)bootId(), (unsigned long)(uint32_t)G.recStartFrame);
        ws.sendTXT(js);
        announcedRec = true;
      }
      uint32_t n; int burst = 0;
      while (burst++ < 10 && (n = gLog.read(pos, pcm, frames, AR_WS)) > 0) {
        fillHeader(*(PacketHeader*)pkt, seq++, (uint32_t)(pos - n), (uint16_t)n, 0);
        if (!ws.sendBIN(pkt, sizeof(PacketHeader) + n * NUM_CH * 2)) break;
        if (n < frames) break;
      }
    }
    // Aufnahme beendet (auch wenn das WLAN genau dann weg war): Rest bis zum Ende senden, dann melden
    if (pkt && G.cloud && !G.recording && sentSession && finishedSession != sentSession && sentSession == G.sessionId) {
      if (!announcedRec) {                           // nach Wiederverbinden: Empfänger setzt die Datei fort
        uint64_t back = 3ULL * SAMPLE_RATE;
        if (reconnected) pos = pos > G.recStartFrame + back ? pos - back : G.recStartFrame;
        char js[160];
        snprintf(js, sizeof(js), "{\"type\":\"rec\",\"rec\":true,\"session\":%lu,\"boot\":%lu,\"start_frame\":%lu}",
                 (unsigned long)sentSession, (unsigned long)bootId(), (unsigned long)(uint32_t)G.recStartFrame);
        ws.sendTXT(js);
      }
      uint32_t n;
      while (pos < G.recStopFrame) {
        uint32_t want = (uint32_t)std::min<uint64_t>(frames, G.recStopFrame - pos);
        if ((n = gLog.read(pos, pcm, want, AR_WS)) == 0) break;
        fillHeader(*(PacketHeader*)pkt, seq++, (uint32_t)(pos - n), (uint16_t)n, 0);
        if (!ws.sendBIN(pkt, sizeof(PacketHeader) + n * NUM_CH * 2)) break;
      }
      char js[120];
      snprintf(js, sizeof(js), "{\"type\":\"rec\",\"rec\":false,\"session\":%lu,\"boot\":%lu}",
               (unsigned long)sentSession, (unsigned long)bootId());
      ws.sendTXT(js);
      finishedSession = sentSession;
      announcedRec = false;
    }
    pendingFinish = sentSession && finishedSession != sentSession;
    if (G.cloud && G.calSeq != sentCalSeq) {          // neue Kalibrierung an den Server melden
      sentCalSeq = G.calSeq;
      char js[400]; calibrationJson(js, sizeof(js)); ws.sendTXT(js);
    }
    if (G.cloud && millis() - lastStatus > 10000) {
      lastStatus = millis();
      char js[256]; statusJson(js, sizeof(js)); ws.sendTXT(js);
    }
    vTaskDelay(pdMS_TO_TICKS(5));
  }
  webStop();
  if (wsOn) ws.disconnect();
  noteLink(false);
  G.cloud = false; G.wifiSearching = false; G.apUp = false; G.apClients = 0;
  MDNS.end();
  WiFi.softAPdisconnect(true);
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  netHandle = nullptr;
  vTaskDelete(nullptr);
}

void wsLinkReconfigure(uint8_t what) {
  portENTER_CRITICAL(&reconfMux); reconf |= what; portEXIT_CRITICAL(&reconfMux);
  if ((what & NET_TZ) && !netHandle) { setenv("TZ", S.tz, 1); tzset(); }
}

void wsLinkBegin() {
  runNet = true;
  xTaskCreatePinnedToCore(netTask, "net", STACK_NET, nullptr, 3, &netHandle, 0);
}

bool wsLinkBusy() { return G.cloud && pendingFinish; }

void wsLinkStop() {
  runNet = false;
  for (int i = 0; i < 100 && netHandle; i++) delay(20);
}
#else
void wsLinkReconfigure(uint8_t) {}
void wsLinkBegin() {}
void wsLinkStop() {}
bool wsLinkBusy() { return false; }
#endif
