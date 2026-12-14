#pragma once
// RTC-Speicher: eigener Abschnitt, den der Simulator zwischen zwei Starts in eine Datei rettet
#define RTC_NOINIT_ATTR __attribute__((section("rtcmem"), used))
#define RTC_DATA_ATTR __attribute__((section("rtcdata"), used))
#define IRAM_ATTR
