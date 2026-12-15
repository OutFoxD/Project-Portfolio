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
      String s((const char*)payload, length);
      noteActivity();
      if (s.indexOf("\"start\"") >= 0) requestRecording(true, "ws");
      else if (s.indexOf("\"stop\"") >= 0) requestRecording(false, "ws");
      else if (s.indexOf("\"sleep\"") >= 0) requestSleep("ws");
      else if (s.indexOf("\"identify\"") >= 0) { char js[80]; apiCommand("identify", js, sizeof(js)); }
      else if (s.indexOf("\"status\"") >= 0) { char js[256]; statusJson(js, sizeof(js)); ws.sendTXT(js); }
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
static bool radioMode(wifi_mode_t m) {
  static bool first = true;
  if (!first) return WiFi.mode(m);
  first = false;
  healthEnter(M_WIFI);
  bool ok = WiFi.mode(m);
  healthLeave(M_WIFI, ok ? ModState::Ok : ModState::Failed, ok ? "" : "Funk startet nicht");
  if (!ok) dlog("# WLAN startet nicht – das Gerät läuft ohne WLAN weiter\n");
  else setupCode();                           // fehlt noch einer: jetzt erzeugen – mit laufendem Funk ist der Zufall echt
  return ok;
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

  while (runNet) {
    // ---- geänderte Einstellungen übernehmen ----
    uint8_t rc = takeReconf();
    if ((rc & (NET_WIFI | NET_SERVER)) && wsOn) { ws.disconnect(); wsOn = false; G.cloud = false; }
    if ((rc & NET_WIFI) && staOn) {
      WiFi.disconnect(false);                 // mit den neuen Zugangsdaten neu verbinden (unten)
      staOn = false; G.wifiUp = false;
      dlog("# WLAN: neue Zugangsdaten – verbinde mit \"%s\"\n", S.wifiSsid);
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
    if (wifiConfigured() && !staOn) {
      if (!apOn && !radioMode(WIFI_STA)) continue;
      WiFi.setSleep(G.bleState == 1);         // ohne BLE: kein Modem-Schlaf, gleichmäßiger Durchsatz fürs Audio
                                              // (mit BLE verlangt die Funk-Koexistenz den Modem-Schlaf)
      WiFi.begin(S.wifiSsid, S.wifiPass);
      staOn = true; lastTry = millis();
    }
    if (!webOn && (apOn || staOn)) { webBegin(); webOn = true; }

    bool up = staOn && WiFi.status() == WL_CONNECTED;
    if (up != G.wifiUp) {
      G.wifiUp = up;
      if (up) dlog("# WLAN: %s  ->  http://%s.local  (%s)\n", S.wifiSsid, hostName(), WiFi.localIP().toString().c_str());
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
      while (burst++ < 10 && (n = gLog.read(pos, pcm, frames)) > 0) {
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
        if ((n = gLog.read(pos, pcm, want)) == 0) break;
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
  G.cloud = false; G.wifiUp = false; G.wifiSearching = false; G.apUp = false; G.apClients = 0;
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
