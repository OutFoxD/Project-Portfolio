#pragma once
#include <Arduino.h>
#include <SPI.h>
#include "FS.h"
enum sdcard_type_t { CARD_NONE, CARD_SD };
class SDFS { public: bool begin(uint8_t, SPIClass&, uint32_t){return true;} sdcard_type_t cardType(){return CARD_SD;} bool exists(const char*){return true;} bool mkdir(const char*){return true;} uint64_t totalBytes(){return 0;} uint64_t usedBytes(){return 0;}
 File open(const char*, const char* = "r"){return File();} File open(const String&, const char* = "r"){return File();} bool remove(const char*){return true;} bool remove(const String&){return true;} };
extern SDFS SD;
