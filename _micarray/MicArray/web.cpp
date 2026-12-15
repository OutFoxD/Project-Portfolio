#include <Arduino.h>
#include "config.h"
#if WIFI_ENABLE && WEB_ENABLE
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Update.h>
#include <SD.h>
#include "web.h"
#include "web_ui.h"        // erzeugt von tools/build_ui.py aus web/ui.html (gzip)
#include "api.h"
#include "clips.h"
#include "shared.h"
#include "settings.h"
#include "storage.h"

static WebServer* server = nullptr;
static DNSServer dns;
static TaskHandle_t webHandle = nullptr;
static volatile bool runWeb = false;
static bool dnsOn = false;
static volatile uint32_t lastReq = 0;
static bool otaAuthOk = false;

uint32_t webLastRequestMs() { return lastReq; }

// Über das Einrichtungs-WLAN? Dann schützt schon dessen WPA2-Code, kein zweites Passwort.
static bool viaAp() {
  return G.setupMode && (WiFi.getMode() & WIFI_AP) && server->client().localIP() == WiFi.softAPIP();
}

static bool auth() {
  lastReq = millis();
  noteActivity();
  if (viaAp()) return true;
  if (server->authenticate("admin", adminPassword())) return true;
  server->requestAuthentication(BASIC_AUTH, "MicArray", "Passwort nötig (Benutzer: admin)");
  return false;
}

static void sendJson(int code, const char* js) {
  server->sendHeader("Cache-Control", "no-store");
  server->send_P(code, "application/json", js, strlen(js));   // direkt aus dem Puffer, ohne Kopie als String
}

// Ein Antwortpuffer für alle Seiten (sie laufen nacheinander im Web-Task), im PSRAM
static TextBuf<4096> page;
template <typename F> static void sendBig(F fill) {
  char* js = page.get();
  if (!js) { sendJson(503, "{\"ok\":false,\"error\":\"kein Speicher\"}"); return; }
  fill(js, page.size);
  sendJson(200, js);
}

// Schutz vor fremden Webseiten (CSRF): Der Browser schickt das gemerkte Admin-Passwort bei jeder Anfrage ans Gerät mit,
// auch wenn eine fremde Seite sie auslöst (z. B. ein verstecktes Formular, das ws_url auf einen anderen Server setzt oder
// eine Firmware hochlädt). Ändernde Anfragen müssen deshalb den Kopf "X-MicArray" tragen: ein Formular kann ihn nicht
// setzen, und fetch() einer fremden Seite müsste dafür erst per CORS-Vorabfrage fragen – die das Gerät nie erlaubt.
static const char* const CSRF_HEADER = "X-MicArray";
static bool sameSite() {
  if (server->hasHeader(CSRF_HEADER)) return true;
  sendJson(403, "{\"ok\":false,\"error\":\"Abgelehnt: Anfrage kam nicht von der Seite des Geräts (X-MicArray fehlt)\"}");
  return false;
}

static void sendGz(const uint8_t* data, size_t len, const char* type) {
  server->sendHeader("Content-Encoding", "gzip");
  server->sendHeader("Cache-Control", "no-cache");
  server->send_P(200, type, (const char*)data, len);
}

// Dateiname aus /rec prüfen: keine Pfade, nur .wav/.json
static bool safeName(const String& n) {
  if (!n.length() || n.length() > 60 || n.indexOf('/') >= 0 || n.indexOf("..") >= 0) return false;
  return n.endsWith(".wav") || n.endsWith(".json");
}

static void redirectToPortal() {
  server->sendHeader("Location", "http://192.168.4.1/", true);
  server->send(302, "text/plain", "");
}

static void routes() {
  server->on("/", HTTP_GET, [] { if (auth()) sendGz(UI_HTML_GZ, UI_HTML_GZ_LEN, "text/html; charset=utf-8"); });
  server->on("/qr.js", HTTP_GET, [] { sendGz(QR_JS_GZ, QR_JS_GZ_LEN, "application/javascript"); });

  server->on("/api/status", HTTP_GET, [] {
    if (!auth()) return;
    sendBig([](char* js, size_t n) { apiStatus(js, n); });
  });
  server->on("/api/info", HTTP_GET, [] {
    if (!auth()) return;
    sendBig([](char* js, size_t n) { apiInfo(js, n); });
  });
  server->on("/api/settings", HTTP_GET, [] {
    if (!auth()) return;
    sendBig([](char* js, size_t n) { settingsJson(js, n); });
  });
  server->on("/api/settings", HTTP_POST, [] {
    if (!auth() || !sameSite()) return;
    bool restart = false, ok = true; String bad;
    for (int i = 0; i < server->args() && ok; i++) {
      String k = server->argName(i);
      if (k == "plain") continue;
      if (!apiSetOne(k.c_str(), server->arg(i).c_str(), &restart)) { ok = false; bad = k; }
    }
    char js[200]; apiFinishSettings(ok, restart, bad.c_str(), js, sizeof(js));
    sendJson(ok ? 200 : 400, js);
  });
  server->on("/api/cmd", HTTP_POST, [] {
    if (!auth() || !sameSite()) return;
    char js[200]; apiCommand(server->arg("c").c_str(), js, sizeof(js)); sendJson(200, js);
  });
  server->on("/api/diag", HTTP_GET, [] {
    if (!auth()) return;
    sendBig([](char* js, size_t n) { apiDiag(js, n, server->hasArg("full")); });
  });
  server->on("/api/lvl", HTTP_GET, [] {
    if (!auth()) return;
    char js[400]; apiLevels(js, sizeof(js)); sendJson(200, js);
  });

  // ---- Kurzaufnahmen im Flash ----
  server->on("/api/clips", HTTP_GET, [] {
    if (!auth()) return;
    sendBig([](char* js, size_t n) { clipsListJson(js, n); });
  });
  server->on("/api/clip", HTTP_GET, [] {
    if (!auth()) return;
    String n = server->arg("f");
    File f;
    if (!clipsOpen(n.c_str(), &f)) { sendJson(404, "{\"ok\":false,\"error\":\"Nicht gefunden\"}"); return; }
    server->sendHeader("Content-Disposition", "attachment; filename=\"" + n + "\"");
    server->sendHeader("Cache-Control", "no-store");
    server->streamFile(f, "audio/wav");
    f.close();
  });
  server->on("/api/clipdel", HTTP_POST, [] {
    if (!auth() || !sameSite()) return;
    bool ok = clipsDelete(server->arg("f").c_str());
    sendJson(ok ? 200 : 400, ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"Löschen fehlgeschlagen\"}");
  });
  server->on("/api/scan", HTTP_GET, [] {
    if (!auth()) return;
    sendBig([](char* js, size_t n) { apiScan(js, n); });
  });

  // ---- Aufnahmen auf der SD-Karte ----
  server->on("/api/files", HTTP_GET, [] {
    if (!auth()) return;
    server->setContentLength(CONTENT_LENGTH_UNKNOWN);
    server->send(200, "application/json", "");
    char hdr[160];
    snprintf(hdr, sizeof(hdr), "{\"sd\":%s,\"free_mb\":%lu,\"total_mb\":%lu,\"open\":\"%s\",\"files\":[",
             G.sdOk ? "true" : "false", (unsigned long)storageFreeMb(), (unsigned long)storageTotalMb(),
             strrchr(storageOpenFile(), '/') ? strrchr(storageOpenFile(), '/') + 1 : "");
    server->sendContent(hdr);
    int n = 0;
    if (G.sdOk) {
      File dir = SD.open("/rec");
      if (dir) {
        for (File f = dir.openNextFile(); f && n < 400; f = dir.openNextFile()) {
          if (!f.isDirectory()) {
            char name[80]; jstr(name, sizeof(name), f.name());
            char e[200];
            snprintf(e, sizeof(e), "%s{\"name\":%s,\"size\":%lu,\"time\":%ld}", n ? "," : "", name,
                     (unsigned long)f.size(), (long)f.getLastWrite());
            server->sendContent(e);
            n++;
          }
          f.close();
        }
        dir.close();
      }
    }
    server->sendContent("]}");
    server->sendContent("");
  });
  server->on("/dl", HTTP_GET, [] {
    if (!auth()) return;
    String n = server->arg("f");
    if (!safeName(n)) { sendJson(400, "{\"ok\":false,\"error\":\"Ungültiger Name\"}"); return; }
    String path = "/rec/" + n;
    if (path == storageOpenFile()) { sendJson(409, "{\"ok\":false,\"error\":\"Wird gerade aufgenommen\"}"); return; }
    File f = SD.open(path, FILE_READ);
    if (!f) { sendJson(404, "{\"ok\":false,\"error\":\"Nicht gefunden\"}"); return; }
    server->sendHeader("Content-Disposition", "attachment; filename=\"" + n + "\"");
    server->streamFile(f, n.endsWith(".wav") ? "audio/wav" : "application/json");
    f.close();
  });
  server->on("/api/del", HTTP_POST, [] {
    if (!auth() || !sameSite()) return;
    String n = server->arg("f");
    if (!safeName(n)) { sendJson(400, "{\"ok\":false,\"error\":\"Ungültiger Name\"}"); return; }
    String path = "/rec/" + n;
    if (path == storageOpenFile()) { sendJson(409, "{\"ok\":false,\"error\":\"Wird gerade aufgenommen\"}"); return; }
    bool ok = SD.remove(path);
    if (ok && n.endsWith(".wav")) SD.remove("/rec/" + n.substring(0, n.length() - 4) + ".json");   // Begleitdatei
    sendJson(ok ? 200 : 500, ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"Löschen fehlgeschlagen\"}");
  });

  // ---- Firmware-Update (.bin aus Arduino: Sketch -> Kompilierte Binärdatei exportieren) ----
  server->on("/update", HTTP_POST,
    [] {
      if (!otaAuthOk) return;                         // Anmeldung oder Herkunft wurde schon abgelehnt
      bool ok = !Update.hasError();
      char js[160];
      snprintf(js, sizeof(js), ok ? "{\"ok\":true,\"msg\":\"Update fertig, Neustart\"}" : "{\"ok\":false,\"error\":\"%s\"}",
               ok ? "" : Update.errorString());
      sendJson(ok ? 200 : 500, js);
      if (ok) requestRestart("Firmware-Update");
    },
    [] {
      HTTPUpload& up = server->upload();
      if (up.status == UPLOAD_FILE_START) {
        otaAuthOk = auth() && sameSite();
        if (otaAuthOk) { dlog("# Firmware-Update: %s\n", up.filename.c_str()); Update.begin(UPDATE_SIZE_UNKNOWN); }
      } else if (!otaAuthOk) {
        return;
      } else if (up.status == UPLOAD_FILE_WRITE) {
        noteActivity();
        if (Update.write(up.buf, up.currentSize) != up.currentSize) Update.printError(Serial);
      } else if (up.status == UPLOAD_FILE_END) {
        Update.end(true);
      } else if (up.status == UPLOAD_FILE_ABORTED) {
        Update.abort();
      }
    });

  // ---- Captive Portal: Prüfadressen von Android/iOS/Windows aufs Einrichtungsformular lenken ----
  const char* probes[] = {"/generate_204", "/gen_204", "/hotspot-detect.html", "/library/test/success.html",
                          "/connecttest.txt", "/ncsi.txt", "/redirect", "/canonical.html", "/success.txt"};
  for (const char* p : probes) server->on(p, HTTP_GET, [] {
    if (G.setupMode) redirectToPortal(); else server->send(404, "text/plain", "");
  });
  server->onNotFound([] {
    if (G.setupMode && viaAp()) redirectToPortal();
    else server->send(404, "text/plain", "Nicht gefunden");
  });
}

static void webTask(void*) {
  while (runWeb) {
    bool wantDns = G.setupMode && (WiFi.getMode() & WIFI_AP);
    if (wantDns && !dnsOn) {
      dns.setErrorReplyCode(DNSReplyCode::NoError);
      dnsOn = dns.start(53, "*", WiFi.softAPIP());
    } else if (!wantDns && dnsOn) {
      dns.stop(); dnsOn = false;
    }
    if (dnsOn) dns.processNextRequest();
    server->handleClient();
    vTaskDelay(pdMS_TO_TICKS(2));
  }
  if (dnsOn) { dns.stop(); dnsOn = false; }
  server->stop();
  webHandle = nullptr;
  vTaskDelete(nullptr);
}

void webBegin() {
  if (webHandle) return;
  if (!server) {
    server = new WebServer(80);
    static const char* headers[] = {CSRF_HEADER};
    server->collectHeaders(headers, 1);              // sonst liest der Server den Kopf gar nicht erst ein
    routes();
  }
  server->begin();
  runWeb = true;
  lastReq = millis();
  xTaskCreatePinnedToCore(webTask, "web", STACK_WEB, nullptr, 2, &webHandle, 0);
}

void webStop() {
  runWeb = false;
  for (int i = 0; i < 50 && webHandle; i++) delay(20);
}
#else
#include "web.h"
void webBegin() {}
void webStop() {}
uint32_t webLastRequestMs() { return 0; }
#endif
