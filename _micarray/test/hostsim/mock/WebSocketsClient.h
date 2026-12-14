#pragma once
#include <stdint.h>
#include <stddef.h>
typedef enum { WStype_ERROR, WStype_DISCONNECTED, WStype_CONNECTED, WStype_TEXT, WStype_BIN } WStype_t;
class WebSocketsClient { public: void begin(const char*, uint16_t, const char* = "/"){} void beginSSL(const char*, uint16_t, const char* = "/"){} void onEvent(void(*)(WStype_t, uint8_t*, size_t)){} void setReconnectInterval(unsigned long){} void enableHeartbeat(uint32_t, uint32_t, uint8_t){} void loop(){} bool sendTXT(char*, size_t = 0, bool = false){return true;} bool sendBIN(uint8_t*, size_t, bool = false){return true;} void disconnect(){} void setExtraHeaders(const char* = nullptr){} };
