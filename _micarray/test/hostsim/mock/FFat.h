#pragma once
// FAT im internen Flash (Partition "ffat"). Im Simulator ein Ordner (SIM_FFAT), mit Kapazität und Fehlerfällen:
//   SIM_FAIL=ffat_kb:<kB>        Größe des Dateisystems (Voreinstellung 9216)
//            ffat_new            noch nie formatiert (erstes Einbinden scheitert, format() dauert ffat_format_ms)
//            ffat_fail           lässt sich weder einbinden noch formatieren
//            ffat_hang           Einbinden hängt
//            ffat_write_fail     Schreiben scheitert
//            ffat_slow:<ms>      jeder Schreibvorgang dauert so lange (Flash beschäftigt)
#include "FS.h"
#define FFAT_PARTITION_LABEL "ffat"
class F_Fat : public fs::FS {
 public:
  F_Fat();
  bool begin(bool formatOnFail = false, const char* basePath = "/ffat", uint8_t maxOpenFiles = 10,
             const char* partitionLabel = FFAT_PARTITION_LABEL);
  bool format(bool fullWipe = false, char* partitionLabel = (char*)FFAT_PARTITION_LABEL);
  size_t totalBytes();
  size_t usedBytes();
  size_t freeBytes() { return totalBytes() - usedBytes(); }
  void end();
};
extern F_Fat FFat;
