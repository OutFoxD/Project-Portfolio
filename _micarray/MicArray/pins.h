#pragma once
// Pinbelegung ESP32-S3-DevKitC-1 (siehe Schaltplan)

// I2S – Mikrofone
#define PIN_I2S0_SCK      4    // Master-Takt raus  -> SCK aller Mics + GPIO15
#define PIN_I2S0_WS       5    // Master-WS raus    -> WS aller Mics + GPIO16
#define PIN_I2S0_SD       6    // Daten Mic 1 (L/R=GND) + Mic 3 (L/R=3V3)  – gegenüberliegende Ecken
#define PIN_I2S1_SD       7    // Daten Mic 2 (L/R=GND) + Mic 4 (L/R=3V3)  – gegenüberliegende Ecken
#define PIN_I2S1_SCK_IN   15   // Drahtbrücke zu GPIO4
#define PIN_I2S1_WS_IN    16   // Drahtbrücke zu GPIO5

// Status-LEDs (WS2812, DIN der ersten LED)
#define PIN_LED_DATA      17
// Eingebaute RGB-LED des Boards (WS2812). DevKitC-1 v1.0 und die Nachbauten mit 2x USB-C: GPIO48,
// DevKitC-1 v1.1: GPIO38. Bei Boards mit Lötbrücke "RGB" muss diese geschlossen sein.
#define PIN_LED_ONBOARD   48

// BMI160 (I2C, Adresse 0x68)
#define PIN_I2C_SDA       8
#define PIN_I2C_SCL       9
#define PIN_IMU_INT       10   // INT1 -> Wecken aus dem Tiefschlaf (RTC-GPIO)

// microSD (SPI, 3,3-V-Modul ohne eigenen Regler) – Header J3
#define PIN_SD_MISO       42
#define PIN_SD_MOSI       41
#define PIN_SD_SCK        40
#define PIN_SD_CS         39

// Strom
#define PIN_VBAT_ADC      1    // Akku/2
#define PIN_VBUS_DET      2    // Ladebuchse (TP4056 IN+)/2 -> HIGH wenn das Ladegerät steckt (RTC-GPIO, weckt)

// Eingebaute Sensoren des ESP32-S3 (optional – fehlt etwas, läuft das Gerät ohne)
#define PIN_TOUCH         14   // Touch-Kanal 14: Kupferfolie innen unter dem Deckel, ein Draht hierher (weckt)
#define PIN_BOOT          0    // BOOT-Taste auf dem Board (Pull-up auf dem Board, gedrückt = LOW)
