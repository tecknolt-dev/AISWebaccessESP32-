// config.h -- SLR350Ni ESP32 AIS collector: edit this file, not the sketch.
#pragma once

// ---------------- Serial link to the DRFSDR-1 board ----------------
// Board TX -> ESP32 RX pin (via divider ONLY if the board's TX is above ~3.3 V).
// Common ground is mandatory. Board TX is the only wire needed; its RX is unused.
// NOTE: ESP32-WROVER modules use GPIO16/17 for PSRAM -- pick other pins there.
#define AIS_RX_PIN    16
#define AIS_TX_PIN    -1          // not connected
#define AIS_BAUD      38400       // confirmed on the bench: 8N1, idle high

// ---------------- Your location (for range calculations) ----------------
// EDIT ME: decimal degrees, south and west are negative.
#define HOME_LAT      (-34.90)
#define HOME_LON      (138.60)

// ---------------- Wi-Fi ----------------
// Station mode: leave WIFI_SSID empty ("") to run access-point only.
#define WIFI_SSID     ""
#define WIFI_PASS     ""
// Access point (same pattern as the UM982 units: browse to http://192.168.4.1).
// With AP_ALWAYS 1 the AP stays up even when the station connection works.
#define AP_ALWAYS     1
#define AP_SSID       "AIS-SLR350Ni"
#define AP_PASS       "slr350ni"  // 8+ characters, or "" for an open AP
#define HOSTNAME      "slr350ni"  // mDNS: http://slr350ni.local when on your LAN

// ---------------- Services ----------------
#define HTTP_PORT     80
#define NMEA_TCP_PORT 10110       // OpenCPN / gpsd / ais_range-style tools
#define MAX_TCP_CLIENTS 4

// Optional: forward every valid sentence by UDP (e.g. to AISHub or a PC). "" = off.
#define UDP_FORWARD_HOST ""
#define UDP_FORWARD_PORT 10110

// ---------------- Time ----------------
#define NTP_SERVER_1  "pool.ntp.org"
#define NTP_SERVER_2  "time.cloudflare.com"

// ---------------- Station table ----------------
#define MAX_STATIONS  150         // ~110 bytes each, held in RAM
#define STATION_EXPIRE_MIN 60     // forget stations not heard for this long
#define FAR_KM        40.0f       // stations beyond this count as "far" (ducting indicator)

// Reference beacon for link-reliability %. Port Adelaide base station.
#define REF_MMSI      5030245UL
#define REF_INTERVAL_S 10.0f      // it reports every 10 s (matches ais_range.py default)

// ---------------- Optional SD card logging ----------------
// Writes ais-YYYYMMDD.log in the same format as ais_hub.py, so ais_range.py reads it unchanged.
// Wiring (VSPI defaults): CS 5, SCK 18, MISO 19, MOSI 23. Needs Wi-Fi + NTP for valid time.
#define ENABLE_SD     0
#define SD_CS_PIN     5

// ---------------- Misc ----------------
#define LED_PIN       2           // on-board LED, blinks on every valid sentence. -1 = off
#define SERIAL_RXBUF  2048        // UART ring buffer, rides out SD/Wi-Fi stalls
