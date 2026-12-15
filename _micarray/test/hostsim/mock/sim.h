#pragma once
// Schnittstelle zwischen den nachgebauten Bibliotheken und dem Simulator (sim.cpp)
#include <stdint.h>
#include <stddef.h>
uint32_t sim_millis();
uint64_t sim_micros();
void     sim_sleep_ms(uint32_t ms);              // virtuelle Zeit
bool     sim_fail(const char* what);             // Fehler eingeschaltet? (SIM_FAIL=a,b,c)
long     sim_param(const char* what, long dflt); // SIM_FAIL=name:wert
[[noreturn]] void sim_crash(int resetReason, const char* why);   // Absturz nachstellen
[[noreturn]] void sim_end(const char* how);      // Neustart / Tiefschlaf
void     sim_out(int port, const char* s, size_t n);   // 0 = COM (Serial0), 1 = USB (Serial)
int      sim_in(int port);                       // nächstes Zeichen eines Befehls oder -1
int      sim_digital(int pin);
uint32_t sim_adc_mv(int pin);
void     sim_pull(int pin, int mode);            // 0 aus, 1 hoch, 2 runter
void     sim_wdt_enable(bool on);
void     sim_wdt_feed();
bool     sim_usb_host();
// Aufgaben (FreeRTOS) als Threads
void*    sim_task_create(void (*fn)(void*), void* arg, const char* name);
[[noreturn]] void sim_task_exit();
void*    sim_task_self();
void*    sim_task_find(const char* name);     // laufende Aufgabe nach Namen (xTaskGetHandle)
void     sim_notify_give(void* task);
uint32_t sim_notify_take(bool clear, uint32_t ticks);
void*    sim_mutex_create();
bool     sim_mutex_take(void* m, uint32_t ticks);
void     sim_mutex_give(void* m);
void     sim_critical(bool enter);
