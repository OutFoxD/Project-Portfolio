#pragma once
#include <Arduino.h>
#define UPDATE_SIZE_UNKNOWN 0xFFFFFFFF
class UpdateClass { public: bool begin(size_t){return true;} size_t write(uint8_t*, size_t n){return n;} bool end(bool=false){return true;} bool hasError(){return false;} const char* errorString(){return "";} void printError(Print&){} void abort(){} };
extern UpdateClass Update;
