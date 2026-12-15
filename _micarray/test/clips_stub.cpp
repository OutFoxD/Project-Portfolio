// Einheitentests (Diagnose, Einstellungen) binden api.cpp ohne Flash-Dateisystem: Kurzaufnahmen gibt es dort nicht.
#include "clips.h"
#include <string.h>
bool clipsBegin() { return false; }
ClipStart clipsStart(uint16_t) { return ClipStart::NotReady; }
void clipsStop() {}
bool clipsBusy() { return false; }
void clipsInfo(ClipsInfo* i) { memset(i, 0, sizeof(*i)); }
const char* clipStartText(ClipStart) { return "Flash-Speicher nicht bereit"; }
