// ais_stations.h -- in-RAM station table, range maths, reference-beacon link tracker.
// Pure C++11, no Arduino dependencies (host-tested).
#pragma once
#include <math.h>
#include "config.h"      // MAX_STATIONS
#include "ais_decode.h"

namespace ais {

inline double haversineKm(double lat1, double lon1, double lat2, double lon2) {
  const double R = 6371.0088, D2R = 3.14159265358979323846 / 180.0;
  double dlat = (lat2 - lat1) * D2R, dlon = (lon2 - lon1) * D2R;
  double a = sin(dlat / 2) * sin(dlat / 2) +
             cos(lat1 * D2R) * cos(lat2 * D2R) * sin(dlon / 2) * sin(dlon / 2);
  return 2 * R * asin(sqrt(a));
}

struct Station {
  uint32_t mmsi;
  char     cls;
  bool     hasPos;  float lat, lon;
  float    rangeKm;                 // valid when hasPos
  bool     hasSog;  float sog;
  bool     hasCog;  float cog;
  uint8_t  shipType;                // 0 = unknown
  uint8_t  navStatus; bool hasNav;
  char     name[21];
  char     dest[21];
  char     call[8];
  uint32_t lastMs;                  // millis() of last message
  uint32_t count;
};

// Counts beacon hits per minute for the last 60 minutes.
class RefLink {
 public:
  void hit(uint32_t nowMs) { roll(nowMs); bins_[cur_ % 60]++; }
  // Percentage of expected beacon messages heard over the last <=60 complete minutes.
  // Returns -1 until at least 5 complete minutes exist.
  float percent(uint32_t nowMs, float intervalS) {
    roll(nowMs);
    uint32_t complete = cur_ > 60 ? 60 : cur_;
    if (complete < 5) return -1;
    uint32_t sum = 0;
    for (uint32_t i = 1; i <= complete; i++) sum += bins_[(cur_ - i) % 60];
    float expected = complete * 60.0f / intervalS;
    float p = 100.0f * sum / expected;
    return p > 100.0f ? 100.0f : p;
  }
 private:
  uint16_t bins_[60] = {0};
  uint32_t cur_ = 0;                // minutes since boot
  void roll(uint32_t nowMs) {
    uint32_t m = nowMs / 60000UL;
    if (m - cur_ >= 60) { memset(bins_, 0, sizeof bins_); cur_ = m; return; }   // long gap (or millis wrap)
    while (cur_ < m) { cur_++; bins_[cur_ % 60] = 0; }
  }
};

class StationTable {
 public:
  Station st[MAX_STATIONS];
  int n = 0;
  double homeLat = 0, homeLon = 0;
  uint32_t msgs = 0;
  // farthest position ever seen since boot (survives eviction)
  float farKm = 0; uint32_t farMmsi = 0; char farName[21] = {0};

  void setHome(double lat, double lon) { homeLat = lat; homeLon = lon; }

  void update(const Msg& m, uint32_t nowMs) {
    msgs++;
    Station* s = find(m.mmsi);
    if (!s) s = allocate(m.mmsi, nowMs);
    s->lastMs = nowMs; s->count++;
    // Class is sticky: a type 24 (Class B static data) must not demote a station already known as
    // base station / AtoN / Class A (e.g. the Outer Harbor base station also sends type 24).
    if (m.cls != CLS_UNKNOWN && !(m.type == 24 && s->cls != CLS_UNKNOWN)) s->cls = m.cls;
    if (m.hasPos) {
      s->hasPos = true; s->lat = (float)m.lat; s->lon = (float)m.lon;
      s->rangeKm = (float)haversineKm(homeLat, homeLon, m.lat, m.lon);
      if (s->rangeKm > farKm) {
        farKm = s->rangeKm; farMmsi = s->mmsi;
        strncpy(farName, s->name, 20); farName[20] = 0;
      }
    }
    if (m.hasSog) { s->hasSog = true; s->sog = m.sog; }
    if (m.hasCog) { s->hasCog = true; s->cog = m.cog; }
    if (m.hasNav) { s->hasNav = true; s->navStatus = m.navStatus; }
    if (m.hasShip) s->shipType = m.shipType;
    if (m.hasName && m.name[0]) strncpy(s->name, m.name, 20);
    if (m.hasDest && m.dest[0]) strncpy(s->dest, m.dest, 20);
    if (m.hasCall && m.call[0]) strncpy(s->call, m.call, 7);
  }

  // Drop stations silent for longer than expireMs.
  void expire(uint32_t nowMs, uint32_t expireMs) {
    for (int i = 0; i < n;) {
      if ((uint32_t)(nowMs - st[i].lastMs) > expireMs) st[i] = st[--n];
      else i++;
    }
  }

  Station* find(uint32_t mmsi) {
    for (int i = 0; i < n; i++) if (st[i].mmsi == mmsi) return &st[i];
    return nullptr;
  }

 private:
  Station* allocate(uint32_t mmsi, uint32_t nowMs) {
    int idx;
    if (n < MAX_STATIONS) idx = n++;
    else {                                         // full: evict the stalest
      idx = 0;
      for (int i = 1; i < n; i++)
        if ((uint32_t)(nowMs - st[i].lastMs) > (uint32_t)(nowMs - st[idx].lastMs)) idx = i;
    }
    memset(&st[idx], 0, sizeof(Station));
    st[idx].mmsi = mmsi; st[idx].cls = CLS_UNKNOWN;
    return &st[idx];
  }
};

}  // namespace ais
