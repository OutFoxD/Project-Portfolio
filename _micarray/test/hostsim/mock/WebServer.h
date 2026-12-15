#pragma once
#include "FS.h"
// Nachbau des Arduino-WebServers mit simulierten Anfragen. SIM_CMDS kann Zeilen der Form
//   "HTTP <GET|POST> <pfad>[?k=v&…] [hdr] [ap] [noauth] [upload]"
// enthalten: hdr = Kopf X-MicArray mitschicken, ap = über das Einrichtungs-WLAN (sonst Heimnetz), noauth = ohne
// gültiges Passwort, upload = Datei-Upload (POST /update). handleClient() führt sie im Web-Task aus wie der echte
// Server; die Antwort erscheint als Zeile "@http {"m":…,"path":…,"code":…,"body":…}".
#include <Arduino.h>
#include <WiFi.h>
#include <functional>
#include <string>
#include <vector>
#include <utility>
enum HTTPMethod { HTTP_ANY, HTTP_GET, HTTP_POST };
enum HTTPUploadStatus { UPLOAD_FILE_START, UPLOAD_FILE_WRITE, UPLOAD_FILE_END, UPLOAD_FILE_ABORTED };
enum HTTPAuthMethod { BASIC_AUTH, DIGEST_AUTH, OTHER_AUTH };
#define CONTENT_LENGTH_UNKNOWN ((size_t)-1)
typedef const char* PGM_P;
struct HTTPUpload { HTTPUploadStatus status; String filename; String name; String type; size_t totalSize; size_t currentSize; uint8_t buf[1436]; };
class Uri { public: std::string s; Uri(const char* p) : s(p ? p : "") {} };
class RequestHandler {};

struct SimHttpReq {
  std::string method, path; std::vector<std::pair<std::string, std::string>> args;
  bool hdr = false, ap = false, auth = true, upload = false;
};
bool sim_http_take(SimHttpReq& r);      // nächste fällige Anfrage (sim.cpp)
void sim_http_done();                   // Anfrage beantwortet
void sim_http_via_ap(bool on);          // für NetworkClient::localIP()

class WebServer {
 public:
  typedef std::function<void(void)> THandlerFunction;
 private:
  struct Route { std::string uri; HTTPMethod m; THandlerFunction fn, up; };
  std::vector<Route> routes_; THandlerFunction nf_;
  std::vector<std::string> collected_;
  SimHttpReq cur_; int code_ = 0; std::string body_; bool json_ = false;
  void reply(int code, const char* type, const char* body, size_t n) {
    if (code_) return;                                   // nur die erste Antwort zählt
    code_ = code; json_ = type && strstr(type, "json"); body_ = json_ && body ? std::string(body, n) : "";
  }
  static bool same(const std::string& a, const char* b) { return !strcasecmp(a.c_str(), b); }
 public:
  WebServer(int = 80) {} void begin() {} void stop() {}
  RequestHandler& on(const Uri& u, THandlerFunction f) { routes_.push_back({u.s, HTTP_ANY, f, nullptr}); static RequestHandler r; return r; }
  RequestHandler& on(const Uri& u, HTTPMethod m, THandlerFunction f) { routes_.push_back({u.s, m, f, nullptr}); static RequestHandler r; return r; }
  RequestHandler& on(const Uri& u, HTTPMethod m, THandlerFunction f, THandlerFunction up) { routes_.push_back({u.s, m, f, up}); static RequestHandler r; return r; }
  void onNotFound(THandlerFunction f) { nf_ = f; }
  void collectHeaders(const char* keys[], size_t n) { collected_.clear(); for (size_t i = 0; i < n; i++) collected_.push_back(keys[i]); }
  bool hasHeader(const char* name) {
    bool collected = false;                              // wie der echte Server: nur eingesammelte Köpfe sind sichtbar
    for (auto& k : collected_) if (same(k, name)) collected = true;
    return collected && cur_.hdr && !strcasecmp(name, "X-MicArray");
  }
  String header(const char* name) { return hasHeader(name) ? String("1") : String(); }
  bool authenticate(const char*, const char* pass) { return cur_.auth && pass && pass[0]; }
  void requestAuthentication(HTTPAuthMethod = BASIC_AUTH, const char* = nullptr, const String& = String("")) { reply(401, "text/plain", "", 0); }
  HTTPUpload& upload() { static HTTPUpload u; return u; }
  String arg(const String& k) const { for (auto& a : cur_.args) if (a.first == k.c_str()) return String(a.second.c_str()); return String(); }
  String arg(int i) const { return i >= 0 && i < (int)cur_.args.size() ? String(cur_.args[i].second.c_str()) : String(); }
  String argName(int i) const { return i >= 0 && i < (int)cur_.args.size() ? String(cur_.args[i].first.c_str()) : String(); }
  int args() const { return (int)cur_.args.size(); }
  bool hasArg(const String& k) const { for (auto& a : cur_.args) if (a.first == k.c_str()) return true; return false; }
  void send(int c, const char* t = nullptr, const String& b = String("")) { reply(c, t, b.c_str(), b.length()); }
  void send(int c, const char* t, const char* b) { reply(c, t, b, b ? strlen(b) : 0); }
  void send_P(int c, PGM_P t, PGM_P b) { reply(c, t, b, b ? strlen(b) : 0); }
  void send_P(int c, PGM_P t, PGM_P b, size_t n) { reply(c, t, b, n); }
  void sendHeader(const String&, const String&, bool = false) {} void setContentLength(size_t) {}
  void sendContent(const String&) {} void sendContent(const char*) {}
  // Datei senden: geprüft werden Größe und Prüfsumme (die Bytes selbst passen nicht in die Textzeile)
  size_t streamFile(fs::File& f, const String& type, int code = 200) {
    std::string b(f.size(), '\0');
    size_t n = b.empty() ? 0 : f.read((uint8_t*)&b[0], b.size());
    uint32_t crc = 0xFFFFFFFF;
    for (size_t i = 0; i < n; i++) { crc ^= (uint8_t)b[i]; for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320 & (0 - (crc & 1))); }
    char js[160]; snprintf(js, sizeof(js), "{\"stream_bytes\":%zu,\"crc32\":\"%08x\",\"type\":\"%s\"}", n, ~crc, type.c_str());
    reply(code, "application/json", js, strlen(js));
    return n;
  }
  NetworkClient& client() { static NetworkClient c; return c; }

  void handleClient() {
    SimHttpReq r;
    if (!sim_http_take(r)) return;
    cur_ = r; code_ = 0; body_.clear(); json_ = false;
    sim_http_via_ap(r.ap);
    HTTPMethod m = r.method == "POST" ? HTTP_POST : HTTP_GET;
    const Route* hit = nullptr;
    for (auto& x : routes_) if (x.uri == r.path && (x.m == HTTP_ANY || x.m == m)) { hit = &x; break; }
    if (hit && hit->up && r.upload) {                    // Datei-Upload: Anfang, Ende, dann die Antwort
      HTTPUpload& u = upload();
      u.filename = "MicArray.ino.bin"; u.currentSize = 0; u.totalSize = 0;
      u.status = UPLOAD_FILE_START; hit->up();
      u.status = UPLOAD_FILE_END; hit->up();
    }
    if (hit) hit->fn(); else if (nf_) nf_();
    std::string esc;
    for (unsigned char c : body_) {
      if (c == '"' || c == '\\') { esc += '\\'; esc += (char)c; }
      else if (c < 0x20) { char e[8]; snprintf(e, sizeof(e), "\\u%04x", c); esc += e; }
      else esc += (char)c;
    }
    char head[160];
    snprintf(head, sizeof(head), "@http {\"m\":\"%s\",\"path\":\"%s\",\"code\":%d,\"body\":\"", r.method.c_str(), r.path.c_str(), code_);
    std::string line = std::string(head) + esc + "\"}\n";
    sim_out(0, line.c_str(), line.size());
    sim_http_via_ap(false);
    sim_http_done();
  }
};
