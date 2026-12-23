# AIS Web Access ESP32

ESP32 firmware for a Comar SLR350Ni AIS receiver. It replaces the unit's original Raspberry Pi 3. The DRFSDR-1 board streams NMEA on its own (38400 8N1), so the
ESP32 only has to listen. It serves the raw sentences on TCP, decodes them into a live station
table with a web page, and can log to SD in the same format as `ais_hub.py`.

## Wiring

| DRFSDR-1 | ESP32 |
|---|---|
| TX (header pin 8 on the old Pi plug) | GPIO16 (`AIS_RX_PIN`) |
| GND | GND |
| 5 V | **separate** 5 V supply, 1 A or more. Do not power the board from the ESP32. |
| RX (pin 10) | not connected. The board streams without it (confirmed on the bench). |

- **Level check first.** ESP32 inputs are 3.3 V only. Scope the board's TX high level.
  If it is about 3.3 V, wire straight through (a divider would drop it to about 2.2 V, below the
  ESP32's input-high threshold). If it is above 3.3 V, use 1 kΩ in series and 2 kΩ to ground at the pin.
- GPIO17 (UART2's default TX) idles high. Leave it unconnected.
- ESP32-WROVER boards use GPIO16/17 for PSRAM. Change `AIS_RX_PIN` in `config.h` if you have one.

## Build

1. Arduino IDE with the Arduino-ESP32 core (2.0.x or 3.x). No extra libraries are needed.
2. Open `slr350ni_esp32/slr350ni_esp32.ino`. Keep all the `.h` files in that folder.
3. Edit `config.h`: at minimum `HOME_LAT`/`HOME_LON`, and `WIFI_SSID`/`WIFI_PASS` if you want it on your LAN.
4. Board: **ESP32 Dev Module**. Upload, then open the Serial Monitor at 115200 for the startup line.

## Using it

- **Web page:** `http://192.168.4.1` on the `AIS-SLR350Ni` access point (password `slr350ni`),
  or `http://slr350ni.local` / its DHCP address when it joins your Wi-Fi.
  Shows range plot, sortable station table, farthest station since boot, stations beyond `FAR_KM`,
  and the reference-beacon link % (Port Adelaide base station 5030245, last 60 min).
- **NMEA TCP:** port 10110. Up to 4 clients. OpenCPN, gpsd, or `nc slr350ni.local 10110`.
- **JSON:** `/api/stations`. **Last 16 raw sentences:** `/nmea`.
- **Reading the stats:** `serial_age` is seconds since the last good sentence. The LED on GPIO2 blinks on each one.
- **SD log (`ENABLE_SD 1`):** `ais-YYYYMMDD.log`, lines like `2026-12-10T11:51:34.134Z !AIVDM,...`.
  Run `ais_range.py` on the card's files unchanged. Needs Wi-Fi and NTP for valid time (lines are skipped until the clock is set).
  Wiring is VSPI defaults: CS 5, SCK 18, MISO 19, MOSI 23.
- **Link % definition:** type 4 messages from `REF_MMSI` in the last 60 complete minutes divided by
  what a `REF_INTERVAL_S` beacon would send. Same rule as `ais_range.py`. It shows n/a for the first 5 minutes.

## Limits to know about

- Station table is RAM only (150 stations, expired after 60 min). Long-term statistics belong on a PC or NAS:
  run `ais_hub.py` on the PC with `--port socket://<esp32-ip>:10110` (ideally a DHCP reservation), or use the SD log. The hub timestamps and logs on arrival and reconnects by itself if the ESP32 reboots.
  A sentence arriving in the first few ms after each reconnect can be dropped. Harmless for a live feed.
- Time comes from NTP only, so AP-only operation has no clock and no SD logging.
- Message types decoded: 1/2/3, 4/11, 5, 18, 19, 21, 24. Others are counted and ignored.
- No signal level per message. The hardware NMEA doesn't carry it.

## Tests (run on a PC, no ESP32 needed)

```
cd test
g++ -std=c++11 -Wall -Wextra -I../slr350ni_esp32 test_decode.cpp -o test_decode && ./test_decode sample_nmea.txt
g++ -std=c++11 -Wall -Wextra -I../slr350ni_esp32 test_table.cpp  -o test_table  && ./test_table
```

## What has and hasn't been verified

Verified on a PC: the NMEA parser and decoder (checked field-by-field against `pyais` on captured
sentences plus synthetic types 18/19/21/24/4/5 and bad input), the station table, eviction and expiry,
the beacon-link maths, the JSON the sketch generates, and the web page rendering from that JSON.

**On hardware:** running on an ESP32-32U DevKit with 0 bad checksums and a 100 % reference-beacon
link to the Port Adelaide base station.

73 de David VK5KK
