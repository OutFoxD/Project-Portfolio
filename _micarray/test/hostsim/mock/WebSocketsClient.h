#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string>
typedef enum { WStype_ERROR, WStype_DISCONNECTED, WStype_CONNECTED, WStype_TEXT, WStype_BIN } WStype_t;
// Simulator: Nachrichten "vom Server" kommen aus SIM_CMDS ("WSRX <text>", sim.cpp) und werden in loop() zugestellt,
// wie in der echten Bibliothek im Netz-Task. Gesendete Texte landen als "@wstx …" in der Ausgabe.
bool simWsTake(std::string& out);
void simWsSent(const char* t);
class WebSocketsClient {
  void (*cb_)(WStype_t, uint8_t*, size_t) = nullptr;
 public:
  void begin(const char*, uint16_t, const char* = "/"){} void beginSSL(const char*, uint16_t, const char* = "/"){}
  void onEvent(void(*f)(WStype_t, uint8_t*, size_t)){ cb_ = f; }
  void setReconnectInterval(unsigned long){} void enableHeartbeat(uint32_t, uint32_t, uint8_t){}
  void loop(){ std::string t; while (cb_ && simWsTake(t)) cb_(WStype_TEXT, (uint8_t*)t.data(), t.size()); }
  bool sendTXT(char* p, size_t = 0, bool = false){ simWsSent(p); return true; }
  bool sendBIN(uint8_t*, size_t, bool = false){return true;} void disconnect(){} void setExtraHeaders(const char* = nullptr){}
};
