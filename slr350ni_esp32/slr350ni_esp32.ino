/*
  slr350ni_esp32 -- AIS collector + web display for the Comar SLR350Ni "DRFSDR-1" board.

  Replaces the Raspberry Pi 3. The board's Z8 MCU emits NMEA (!AIVDM) at 38400 8N1 on its own;
  this sketch reads it, then:
    * serves the raw sentences on TCP :10110 (OpenCPN, gpsd, AIS-catcher style clients)
    * decodes them into a station table and serves a live page + JSON (http://192.168.4.1 or
      http://slr350ni.local)
    * optionally logs to SD in the ais_hub.py format (so ais_range.py works unchanged)
    * optionally forwards each sentence by UDP

  Target: classic ESP32 dev board, Arduino-ESP32 core 2.0.x or 3.x. Libraries used are all
  part of the core (WiFi, WebServer, ESPmDNS, SD/SPI). See ../README_ESP32.md.
  Wiring: board TX -> AIS_RX_PIN (level-shift if it measures above 3.3 V), common GND.
*/
#include <WiFi.h>
#include <WiFiUdp.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <time.h>
#include <sys/time.h>
#include "config.h"
#if ENABLE_SD
#include <SPI.h>
#include <SD.h>
#endif
#include "ais_decode.h"
#include "ais_stations.h"
#include "web_page.h"

// ------------------------------------------------------------------ state
static ais::Decoder      decoder;
static ais::StationTable table;
static ais::RefLink      refLink;

static WebServer  http(HTTP_PORT);
static WiFiServer tcpServer(NMEA_TCP_PORT);
static WiFiClient tcpClients[MAX_TCP_CLIENTS];
static WiFiUDP    udp;

static const int  LINE_MAX_LEN = 96;
static char       lineBuf[LINE_MAX_LEN];
static int        lineLen = 0;
static bool       lineOverflow = false;

static const int  RECENT_N = 16;
static char       recent[RECENT_N][LINE_MAX_LEN];
static uint8_t    recentHead = 0;
static uint8_t    recentCount = 0;

static uint32_t   nSentences = 0, nBadChecksum = 0, nDecoded = 0, nTcpDrops = 0;
static uint32_t   lastSentenceMs = 0;
static bool       everHeard = false;
static uint32_t   ledOffMs = 0;
static uint32_t   lastHousekeepMs = 0;
static bool       apRunning = false, ntpStarted = false, mdnsStarted = false;
static bool       staConfigured = false;

// ------------------------------------------------------------------ time
static bool timeValid() { return time(nullptr) > 1700000000L; }

static void isoNow(char* out, size_t n) {
  struct timeval tv; gettimeofday(&tv, nullptr);
  struct tm tm; gmtime_r(&tv.tv_sec, &tm);
  snprintf(out, n, "%04d-%02d-%02dT%02d:%02d:%02d.%03ldZ", tm.tm_year + 1900, tm.tm_mon + 1,
           tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, (long)(tv.tv_usec / 1000));
}

// ------------------------------------------------------------------ SD logging
#if ENABLE_SD
static File     logFile;
static char     logDay[9] = "";
static bool     sdOk = false;
static uint32_t sdRetryMs = 0, sdFlushMs = 0;
static uint32_t sdLines = 0;
static const char* sdState = "starting";

static void sdLog(const char* iso, const char* line) {
  if (!sdOk) {
    if (sdRetryMs && millis() - sdRetryMs < 30000UL) return;
    sdRetryMs = millis() ? millis() : 1;
    sdOk = SD.begin(SD_CS_PIN);
    sdState = sdOk ? "ok" : "no card";
    if (!sdOk) return;
    logDay[0] = 0;
  }
  char day[9] = { iso[0], iso[1], iso[2], iso[3], iso[5], iso[6], iso[8], iso[9], 0 };
  if (strcmp(day, logDay) != 0) {                         // new UTC day (or first line)
    if (logFile) logFile.close();
    char path[24]; snprintf(path, sizeof path, "/ais-%s.log", day);
    logFile = SD.open(path, FILE_APPEND);
    if (!logFile) { sdOk = false; sdState = "open failed"; return; }
    strcpy(logDay, day);
  }
  size_t w = logFile.print(iso);
  w += logFile.print(' ');
  w += logFile.print(line);
  w += logFile.print('\n');
  if (w == 0) { logFile.close(); sdOk = false; sdState = "write failed"; return; }
  sdLines++;
  if (millis() - sdFlushMs > 5000UL) { logFile.flush(); sdFlushMs = millis(); }
}
#endif

// ------------------------------------------------------------------ sentence handling
static void fanOut(const char* line) {
  char buf[LINE_MAX_LEN + 3];
  int len = snprintf(buf, sizeof buf, "%s\r\n", line);
  for (int i = 0; i < MAX_TCP_CLIENTS; i++) {
    if (!tcpClients[i]) continue;
    if (!tcpClients[i].connected()) { tcpClients[i].stop(); continue; }
    size_t w = tcpClients[i].write((const uint8_t*)buf, len);
    if (w != (size_t)len) { tcpClients[i].stop(); nTcpDrops++; }   // stalled/slow client: drop it
  }
  if (UDP_FORWARD_HOST[0] && WiFi.status() == WL_CONNECTED) {
    udp.beginPacket(UDP_FORWARD_HOST, UDP_FORWARD_PORT);
    udp.write((const uint8_t*)buf, len);
    udp.endPacket();
  }
}

static void handleSentence(const char* line) {
  uint32_t now = millis();
  nSentences++; lastSentenceMs = now; everHeard = true;
  if (LED_PIN >= 0) { digitalWrite(LED_PIN, HIGH); ledOffMs = now + 30; }

  strncpy(recent[recentHead], line, LINE_MAX_LEN - 1);
  recent[recentHead][LINE_MAX_LEN - 1] = 0;
  recentHead = (recentHead + 1) % RECENT_N;
  if (recentCount < RECENT_N) recentCount++;

#if ENABLE_SD
  if (timeValid()) { char iso[32]; isoNow(iso, sizeof iso); sdLog(iso, line); }
#endif
  fanOut(line);

  ais::Msg m;
  if (decoder.feed(line, now, m)) {
    nDecoded++;
    table.update(m, now);
    if (m.mmsi == REF_MMSI && m.type == 4) refLink.hit(now);
  }
}

static void pollSerial() {
  while (Serial2.available()) {
    int c = Serial2.read();
    if (c < 0) break;
    if (c == '\n') {
      if (!lineOverflow && lineLen > 0) {
        lineBuf[lineLen] = 0;
        if ((lineBuf[0] == '!' || lineBuf[0] == '$') && ais::checksumOk(lineBuf)) handleSentence(lineBuf);
        else nBadChecksum++;
      }
      lineLen = 0; lineOverflow = false;
    } else if (c != '\r') {
      if (lineLen < LINE_MAX_LEN - 1) lineBuf[lineLen++] = (char)c;
      else lineOverflow = true;
    }
  }
}

// ------------------------------------------------------------------ web
static void jsonEsc(char* dst, size_t n, const char* src) {
  size_t o = 0;
  for (; *src && o + 7 < n; src++) {
    unsigned char c = (unsigned char)*src;
    if (c == '"' || c == '\\') { dst[o++] = '\\'; dst[o++] = (char)c; }
    else if (c < 0x20 || c > 0x7E) { dst[o++] = '?'; }
    else dst[o++] = (char)c;
  }
  dst[o] = 0;
}

static void sendStations() {
  uint32_t now = millis();
  int nFar = 0;
  for (int i = 0; i < table.n; i++)
    if (table.st[i].hasPos && table.st[i].rangeKm > FAR_KM) nFar++;
  int tcpN = 0;
  for (int i = 0; i < MAX_TCP_CLIENTS; i++) if (tcpClients[i] && tcpClients[i].connected()) tcpN++;

  char iso[32] = "";
  if (timeValid()) isoNow(iso, sizeof iso);
  char wifi[64];
  if (WiFi.status() == WL_CONNECTED) snprintf(wifi, sizeof wifi, "%s", WiFi.localIP().toString().c_str());
  else if (apRunning) snprintf(wifi, sizeof wifi, "AP %s", WiFi.softAPIP().toString().c_str());
  else snprintf(wifi, sizeof wifi, "connecting");
#if ENABLE_SD
  char sd[40]; snprintf(sd, sizeof sd, "%s (%lu lines)", timeValid() ? sdState : "waiting for time", (unsigned long)sdLines);
#else
  const char* sd = "off";
#endif
  float ref = refLink.percent(now, REF_INTERVAL_S);
  char refStr[12]; if (ref < 0) strcpy(refStr, "null"); else snprintf(refStr, sizeof refStr, "%.1f", ref);
  long serialAge = everHeard ? (long)((now - lastSentenceMs) / 1000UL) : -1;
  char farName[48]; jsonEsc(farName, sizeof farName, table.farName);

  http.setContentLength(CONTENT_LENGTH_UNKNOWN);
  http.send(200, "application/json", "");      // headers only; body follows as chunks
  char buf[768];
  snprintf(buf, sizeof buf,
    "{\"time\":\"%s\",\"home\":{\"lat\":%.5f,\"lon\":%.5f},\"stats\":{"
    "\"stations\":%d,\"sentences\":%lu,\"bad_cs\":%lu,\"decoded\":%lu,\"serial_age\":%ld,"
    "\"far_km\":%.1f,\"far_mmsi\":%lu,\"far_name\":\"%s\",\"far_thresh\":%.0f,\"n_far\":%d,"
    "\"ref_link\":%s,\"tcp_clients\":%d,\"tcp_port\":%d,\"tcp_drops\":%lu,\"sd\":\"%s\",\"wifi\":\"%s\","
    "\"uptime_s\":%lu,\"heap\":%lu},\"stations\":[",
    iso, table.homeLat, table.homeLon,
    table.n, (unsigned long)nSentences, (unsigned long)nBadChecksum, (unsigned long)nDecoded, serialAge,
    table.farKm, (unsigned long)table.farMmsi, farName, (double)FAR_KM, nFar,
    refStr, tcpN, NMEA_TCP_PORT, (unsigned long)nTcpDrops, sd, wifi,
    (unsigned long)(now / 1000UL), (unsigned long)ESP.getFreeHeap());
  http.sendContent(buf);

  for (int i = 0; i < table.n; i++) {
    const ais::Station& s = table.st[i];
    char nm[48], de[48], pos[64], sog[24];
    jsonEsc(nm, sizeof nm, s.name); jsonEsc(de, sizeof de, s.dest);
    if (s.hasPos) snprintf(pos, sizeof pos, "\"lat\":%.5f,\"lon\":%.5f,\"km\":%.2f", s.lat, s.lon, s.rangeKm);
    else snprintf(pos, sizeof pos, "\"lat\":null,\"lon\":null,\"km\":null");
    if (s.hasSog) snprintf(sog, sizeof sog, "%.1f", s.sog); else snprintf(sog, sizeof sog, "null");
    snprintf(buf, sizeof buf,
      "%s{\"mmsi\":%lu,\"cls\":\"%c\",\"name\":\"%s\",\"dest\":\"%s\",%s,\"sog\":%s,\"ship\":%u,\"age\":%lu,\"n\":%lu}",
      i ? "," : "", (unsigned long)s.mmsi, s.cls, nm, de, pos, sog, (unsigned)s.shipType,
      (unsigned long)((now - s.lastMs) / 1000UL), (unsigned long)s.count);
    http.sendContent(buf);
  }
  http.sendContent("]}");
  http.sendContent("");                       // terminates the chunked response
}

static void sendNmea() {
  String out; out.reserve(RECENT_N * 90);
  for (int i = 0; i < recentCount; i++) {
    int idx = (recentHead + RECENT_N - recentCount + i) % RECENT_N;
    out += recent[idx]; out += '\n';
  }
  if (!out.length()) out = "(no sentences received yet)\n";
  http.send(200, "text/plain", out);
}

// ------------------------------------------------------------------ network
static void startAp() {
  WiFi.softAP(AP_SSID, AP_PASS[0] ? AP_PASS : nullptr);
  apRunning = true;
}

static void startWifi() {
  staConfigured = WIFI_SSID[0] != 0;
  WiFi.persistent(false);
  WiFi.setHostname(HOSTNAME);
  if (staConfigured) {
    WiFi.mode(AP_ALWAYS ? WIFI_AP_STA : WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    if (AP_ALWAYS) startAp();
  } else {
    WiFi.mode(WIFI_AP);
    startAp();
  }
}

static void networkHousekeeping() {
  bool up = WiFi.status() == WL_CONNECTED;
  if (up && !ntpStarted) { configTime(0, 0, NTP_SERVER_1, NTP_SERVER_2); ntpStarted = true; }
  if (up && !mdnsStarted) {
    if (MDNS.begin(HOSTNAME)) { MDNS.addService("http", "tcp", HTTP_PORT); mdnsStarted = true; }
  }
  if (staConfigured && !up) {
    static uint32_t lastTry = 0;
    if (millis() - lastTry > 15000UL) { lastTry = millis(); WiFi.reconnect(); }
    if (!apRunning && millis() > 20000UL) { WiFi.mode(WIFI_AP_STA); startAp(); }  // fallback AP
  }
}

static void acceptTcp() {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  WiFiClient c = tcpServer.accept();
#else
  WiFiClient c = tcpServer.available();
#endif
  if (!c) return;
  for (int i = 0; i < MAX_TCP_CLIENTS; i++) {
    if (!tcpClients[i] || !tcpClients[i].connected()) {
      tcpClients[i] = c;
      tcpClients[i].setNoDelay(true);
      tcpClients[i].setTimeout(1);            // 1 s socket send/recv timeout: a dead client can't stall the loop long
      return;
    }
  }
  c.stop();                                   // table full
}

// ------------------------------------------------------------------ Arduino entry points
void setup() {
  Serial.begin(115200);                       // USB debug console only
  if (LED_PIN >= 0) { pinMode(LED_PIN, OUTPUT); digitalWrite(LED_PIN, LOW); }

  // AIS board link. TX is unused (the board streams on its own); with AIS_TX_PIN -1 the core may
  // still drive its default TX pin (GPIO17 on UART2) idle-high -- just leave that pin unconnected.
  Serial2.setRxBufferSize(SERIAL_RXBUF);      // must come before begin()
  Serial2.begin(AIS_BAUD, SERIAL_8N1, AIS_RX_PIN, AIS_TX_PIN);

  table.setHome(HOME_LAT, HOME_LON);
  startWifi();

  http.on("/", HTTP_GET, []() { http.send(200, "text/html", INDEX_HTML); });
  http.on("/api/stations", HTTP_GET, sendStations);
  http.on("/nmea", HTTP_GET, sendNmea);
  http.onNotFound([]() { http.send(404, "text/plain", "not found\n"); });
  http.begin();
  tcpServer.begin();
  tcpServer.setNoDelay(true);

  Serial.printf("SLR350Ni AIS collector: UART2 RX=GPIO%d @ %d baud, HTTP :%d, NMEA TCP :%d\n",
                AIS_RX_PIN, AIS_BAUD, HTTP_PORT, NMEA_TCP_PORT);
}

void loop() {
  pollSerial();
  http.handleClient();
  acceptTcp();

  uint32_t now = millis();
  if (LED_PIN >= 0 && ledOffMs && (int32_t)(now - ledOffMs) >= 0) { digitalWrite(LED_PIN, LOW); ledOffMs = 0; }
  if (now - lastHousekeepMs > 1000UL) {
    lastHousekeepMs = now;
    networkHousekeeping();
    table.expire(now, (uint32_t)STATION_EXPIRE_MIN * 60000UL);
  }
  if (!Serial2.available()) delay(1);
}
