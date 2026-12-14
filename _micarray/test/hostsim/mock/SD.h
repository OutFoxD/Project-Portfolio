#pragma once
#include <Arduino.h>
#include <SPI.h>
#define FILE_WRITE "w"
#define FILE_READ "r"
enum sdcard_type_t { CARD_NONE, CARD_SD };
class File { public: size_t printf(const char*, ...){return 0;} size_t write(const uint8_t*, size_t){return 0;} bool seek(uint32_t){return true;} size_t position(){return 0;} void flush(){} void close(){} explicit operator bool() const {return true;}
 bool isDirectory(){return false;} const char* name(){return "";} size_t size(){return 0;} time_t getLastWrite(){return 0;} File openNextFile(){return File();} };
class SDFS { public: bool begin(uint8_t, SPIClass&, uint32_t){return true;} sdcard_type_t cardType(){return CARD_SD;} bool exists(const char*){return true;} bool mkdir(const char*){return true;} uint64_t totalBytes(){return 0;} uint64_t usedBytes(){return 0;}
 File open(const char*, const char* = "r"){return File();} File open(const String&, const char* = "r"){return File();} bool remove(const char*){return true;} bool remove(const String&){return true;} };
extern SDFS SD;
