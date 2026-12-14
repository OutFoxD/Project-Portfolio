#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <functional>
enum HTTPMethod { HTTP_ANY, HTTP_GET, HTTP_POST };
enum HTTPUploadStatus { UPLOAD_FILE_START, UPLOAD_FILE_WRITE, UPLOAD_FILE_END, UPLOAD_FILE_ABORTED };
enum HTTPAuthMethod { BASIC_AUTH, DIGEST_AUTH, OTHER_AUTH };
#define CONTENT_LENGTH_UNKNOWN ((size_t)-1)
typedef const char* PGM_P;
struct HTTPUpload { HTTPUploadStatus status; String filename; String name; String type; size_t totalSize; size_t currentSize; uint8_t buf[1436]; };
class Uri { public: Uri(const char*){} };
class RequestHandler {};
class WebServer { public: typedef std::function<void(void)> THandlerFunction;
 WebServer(int=80){} void begin(){} void stop(){} void handleClient(){}
 RequestHandler& on(const Uri&, THandlerFunction){static RequestHandler r; return r;}
 RequestHandler& on(const Uri&, HTTPMethod, THandlerFunction){static RequestHandler r; return r;}
 RequestHandler& on(const Uri&, HTTPMethod, THandlerFunction, THandlerFunction){static RequestHandler r; return r;}
 void onNotFound(THandlerFunction){}
 bool authenticate(const char*, const char*){return true;}
 void requestAuthentication(HTTPAuthMethod = BASIC_AUTH, const char* = nullptr, const String& = String("")){}
 HTTPUpload& upload(){static HTTPUpload u; return u;}
 String arg(const String&) const {return String();} String arg(int) const {return String();} String argName(int) const {return String();} int args() const {return 0;} bool hasArg(const String&) const {return false;}
 void send(int, const char* = nullptr, const String& = String("")){} void send(int, const char*, const char*){}
 void send_P(int, PGM_P, PGM_P){} void send_P(int, PGM_P, PGM_P, size_t){}
 void sendHeader(const String&, const String&, bool = false){} void setContentLength(size_t){} void sendContent(const String&){} void sendContent(const char*){}
 template<typename T> size_t streamFile(T&, const String&, int = 200){return 0;}
 NetworkClient& client(){static NetworkClient c; return c;} };
