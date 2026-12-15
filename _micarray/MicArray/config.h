#pragma once
// =====================================================================
//  MicArray – Grundeinstellungen
//  Fest eingebaut: alles zur Hardware (Mics, Pins, Audio).
//  Voreinstellungen (WLAN, Server, LEDs, Abschalten …) werden beim ersten Start
//  übernommen und lassen sich danach im Web-Interface ändern (gespeichert im Flash).
// =====================================================================

#define FW_VERSION         "2.6.1"
#define DEVICE_NAME        "MicArray"        // Gerätekennung = DEVICE_NAME + 4 Stellen der MAC

// ---------- Voreinstellungen (im Web-Interface änderbar) ----------
#define WIFI_SSID          ""                 // leer = beim ersten Start Einrichtungs-WLAN öffnen
#define WIFI_PASS          ""
#define WS_URL             "ws://192.168.1.50:8765/audio"   // Rechner/Server mit empfaenger.py ws
#define TZ_INFO            "CET-1CEST,M3.5.0,M10.5.0/3"     // Zeitzone Wien

// ---------- microSD (optional) ----------
#define SD_ENABLE          0          // 1 = microSD-Modul an GPIO39–42 verbaut (siehe README). Ohne Karte landen
                                      // Aufnahmen nur auf dem Server (WLAN) bzw. per USB/BLE beim Empfänger.

// ---------- Funk ----------
#define WIFI_ENABLE        1
#define BLE_ENABLE         1          // 0 = Bluetooth gar nicht einbauen (spart Flash/RAM)
#define WEB_ENABLE         1          // Web-Interface
#define SETUP_AP_TIMEOUT_MIN 15       // von Hand geöffnetes Einrichtungs-WLAN schließt sich nach 15 min ohne Zugriff
#define SETUP_FLIP_S       3          // Gerät so lange auf den Kopf legen -> Einrichtungs-WLAN
#define SETUP_BOOT_MIN     5          // nach dem Einschalten (nicht nach dem Aufwachen) so lange offen
// Sendeleistung des WLANs (Standard wären 19,5 dBm). Weniger = kleinere Stromstöße beim Senden, die sonst als Knacken
// in allen Mics landen; reicht im selben Raum/Stockwerk wie der Router. Werte: WIFI_POWER_2dBm … WIFI_POWER_19_5dBm.
#define WIFI_TX_POWER      WIFI_POWER_11dBm
#define WIFI_FALLBACK_S    60         // gespeichertes WLAN so lange nicht erreichbar -> Einrichtungs-WLAN öffnet sich
#define SETUP_AUTO_IDLE_S  120        // von selbst geöffnetes: schließt erst, wenn so lange niemand drin war
#define LOW_HEAP_KB        24         // weniger interner Arbeitsspeicher frei: Hinweis in der Diagnose
#define STA_RETRY_AP_S     30         // bei offenem Einrichtungs-WLAN: so oft nach dem gespeicherten WLAN suchen
                                      // (dauernd suchen würde das Handy im Einrichtungs-WLAN stören)

// ---------- Task-Stacks (Bytes, interner Arbeitsspeicher) ----------
// Die Diagnose zeigt je Task den kleinsten freien Rest seit dem Start ("stacks"). Bleibt nach einer langen Aufnahme mit
// WLAN, Web-Seite und Diagnose überall mehr als ~1,5 kB frei, kann der Wert hier kleiner werden (spart internen Speicher).
#define STACK_CAPTURE      6144
#define STACK_NET          8192
#define STACK_WEB          8192
#define STACK_USB          8192
#define STACK_LEDS         3072
#define STACK_CALIB        4096
#define STACK_BLE          6144
#define STACK_STORAGE      6144
#define STACK_CLIPS        6144       // schreibt in den Flash: Stack muss im internen Speicher liegen
#define STACK_LOOP         8192       // Arduino-Voreinstellung für loop() (nur für die Anzeige)

// ---------- Audio ----------
#define SAMPLE_RATE        16000      // 16000 reicht für Transkription; 48000 für feinere Richtung
#define NUM_CH             4
#define GAIN_SHIFT         13         // 32-bit -> 16-bit. 13 = +18 dB: 0 dBFS = 102 dB SPL (kein Clipping
                                      // bei Lachen/Husten nah am Gerät). Raum 35 dBA landet bei ~-67 dBFS.
                                      // Auf -12..-6 dBFS normalisiert wird erst auf dem Server.
#define HPF_HZ             100.0f     // Hochpass: Brummen, Lüftung, Tischklopfen raus (Sprache ab ~100 Hz)
#define MIC_TRIM_DB        {0.0f, 0.0f, 0.0f, 0.0f}   // fester Abgleich je Mic (zusätzlich zur Kalibrierung)
#define BLOCK_FRAMES       320        // 20 ms bei 16 kHz
#define I2S_DMA_BLOCKS     6          // DMA-Puffer je I2S-Bus, je 20 ms (2,5 kB, interner Speicher): 6 = 100 ms Reserve,
                                      // wenn der Audio-Task warten muss (z. B. während Flash geschrieben wird).
                                      // Bis 2.4.2: 8 (10 kB mehr). Verlorene Blöcke zählt die Diagnose ("overruns").
#define AUDIO_LOG_SECONDS  45         // Puffer im PSRAM: so lange darf das WLAN weg sein, ohne dass Audio fehlt
                                      // (4 Kanäle: 45 s = 5,8 MB von 8 MB PSRAM)

// ---------- Mikrofone ----------
// Lage wie im Gehäuse v4: Quadrat, Mic 1 bei 45°, gegen den Uhrzeigersinn (von oben gesehen).
// Verdrahtung übers Kreuz: I2S0 (GPIO6) = Mic 1 (L/R=GND) + Mic 3 (L/R=3V3)
//                          I2S1 (GPIO7) = Mic 2 (L/R=GND) + Mic 4 (L/R=3V3)
// So misst jeder I2S-Block eine Diagonale. Die Kanäle im Audio sind trotzdem Mic 1, 2, 3, 4.
#define MIC_ANGLES_DEG     {45.0f, 135.0f, 225.0f, 315.0f}
#define MIC_RADIUS_M       0.050f
// Lokalisierung (Richtung der Schallquelle, Draufsicht, Winkel wie MIC_ANGLES_DEG)
#define DOA_MIN_SNR_DB     8.0f       // erst so viel über dem Grundrauschen wird eine Richtung gemeldet
#define DOA_MIN_CONF       0.30f      // Übereinstimmung der 6 Mic-Paare (0..1), darunter keine Richtung
#define MIC_BUS            {0, 1, 0, 1}   // I2S-Block je Mic
#define MIC_SLOT           {0, 0, 1, 1}   // 0 = linker Kanal (L/R=GND), 1 = rechter (L/R=3V3)

// ---------- Klatsch-Kalibrierung ----------
#define CAL_TIMEOUT_S      20         // ohne Klatscher: danach gespeicherte Werte nehmen (0 = ewig warten)
#define CAL_CLAP_MIN_DBFS  -20.0f     // so laut muss der Klatscher mindestens sein
#define CAL_MAX_LAG        40         // größter erlaubter Versatz in Samples
#define CAL_MAX_TRIM_DB    6.0f       // größter erlaubter Pegelunterschied zwischen den Mics
#define CAL_FIT_TOL        0.35f      // die 4 Schätzungen des I2S-Versatzes dürfen so weit streuen (Samples)
#define CAL_INT_TOL        0.3f       // ... und ihr Mittel muss so nah an einer ganzen Zahl liegen
#define CAL_MAX_TILT       0.30f      // Hand höchstens ~17° neben der Senkrechten über der Mitte
#define CAL_WIN            1280       // Analysefenster in Samples (80 ms bei 16 kHz)
#define CAL_FADE_MS        1500       // rote LED: vom Pulsieren weich auf Dauerlicht

// ---------- Aufnahme / Abschalten (Voreinstellungen) ----------
#define CAL_ENABLE         1          // bei der ersten Aufnahme nach dem Aufwachen auf Klatscher warten
#define INACTIVITY_MIN     5          // so lange Stille + keine Bewegung -> aus (0 = nie)
#define VAD_MARGIN_DB      8.0f       // Sprache = so viel dB über dem Grundrauschen
#define VAD_MIN_DBFS       -58.0f     // darunter gilt alles als Stille
#define TAP_GUARD_MS       2000       // nach dem Aufwachen Doppeltipps kurz ignorieren
#define START_REC_ON_USB   0          // 1 = auch beim Einstecken von USB sofort aufnehmen

// ---------- BMI160 ----------
#define IMU_IN_LID         1          // BMI160 im Deckel (Bauteilseite zum Deckel): z zeigt im Betrieb nach unten
#define TAP_THRESHOLD      8          // x 62,5 mg (Messbereich ±2 g). Größer = fester tippen (Web-Interface)
#define MOTION_THRESHOLD   20         // x 3,9 mg für "Gerät wird bewegt"

// ---------- Touchfläche und BOOT-Taste (gleiche Bedienung) ----------
#define TOUCH_THRESHOLD    3          // % über dem Ruhewert = berührt (Web-Interface, 0 = aus)
#define BTN_TAP_MIN_MS     60         // kürzer: Störung
#define BTN_TAP_MAX_MS     1000       // kurz drücken = wie Doppeltipp (Aufnahme an/aus)
#define BTN_HOLD_MS        3000       // so lange halten = Einrichtungs-WLAN
#define BTN_STUCK_MS       20000      // länger: gilt als hängend und wird ignoriert, bis losgelassen
#define TOUCH_FALSE_WAKES  3          // so oft in Folge per Touch geweckt ohne Finger -> Touch weckt nicht mehr

// ---------- Kurzaufnahmen im internen Flash (siehe clips.h) ----------
#define CLIP_MAX_S            30      // Start/Stopp endet spätestens nach so vielen Sekunden
#define CLIP_BACK_S           15      // "letzte Sekunden sichern"
#define CLIP_MAX_COUNT        32      // mehr Dateien: die ältesten werden gelöscht (9 MB ≈ 9 Teile à 30 s + Kurzaufnahmen;
                                      //   die Liste muss in die 4-kB-Antwort passen: ~90 Byte je Datei)
#define CLIP_FLASH_RESERVE_KB 768     // so viel bleibt im Flash-Dateisystem immer frei
#define CLIP_PSRAM_RESERVE_KB 512     // ohne so viel freien PSRAM keine Kurzaufnahmen (sie brauchen 10 kB)

// ---------- Chip-Temperatur ----------
#define TEMP_WARN_C        75         // darüber: Hinweis in der Diagnose

// ---------- LEDs (3x WS2812 in Reihe) ----------
#define LED_COUNT          3
#define LED_IDX_ACTIVE     0          // links  – blau  – WLAN: an = verbunden, blitzt alle 2 s = sucht, blinkt = Einrichtungs-WLAN offen
#define LED_IDX_REC        1          // Mitte  – rot   – Aufnahme (pulsiert)
#define LED_IDX_CLOUD      2          // rechts – grün  – WebSocket verbunden
#define LED_BRIGHTNESS     60         // 0..255 (Web-Interface)
// Eingebaute RGB-LED fürs Prototyping: zeigt dieselben Zustände gemischt auf einer LED
//   Rot = Aufnahme (pulsiert bis zur Kalibrierung), Grün = Cloud, Blau = WLAN wie LED 1  (alle drei -> weiß)
#define ONBOARD_LED_ENABLE      1     // 0 = Code für die Board-LED gar nicht einbauen
#define ONBOARD_LED_BRIGHTNESS  25    // 0..255, die Board-LED ist sehr hell (Web-Interface)

// ---------- Akku ----------
#define BATT_DIVIDER       2.0f       // R4/R5 = 100k/100k
#define BATT_CUTOFF_MV     3450       // darunter: Aufnahme beenden und schlafen. Der Akku hängt über die Diode am
                                      // 5Vin-Pin am Regler des Boards: unter ~3,45 V sinken die 3,3 V spürbar
#define BATT_MIN_PLAUSIBLE_MV 2500   // Akkumessung außerhalb davon: unbrauchbar (Pin offen?) -> nie abschalten
#define BATT_MAX_PLAUSIBLE_MV 4500
#define VBUS_RECHECK_S     30         // im Schlaf mit USB-Strom: alle 30 s prüfen, ob abgesteckt
