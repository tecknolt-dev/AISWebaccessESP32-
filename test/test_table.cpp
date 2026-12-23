// Host test for the station table, eviction, expiry and RefLink. Exits non-zero on failure.
// Build: g++ -std=c++11 -Wall -Wextra -I../slr350ni_esp32 test_table.cpp -o test_table
#include <stdio.h>
#include "ais_stations.h"
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
int main() {
  // haversine: Adelaide -> Mt Gambier region point, independent figure 379.8 km (see earlier check)
  CHECK(fabs(ais::haversineKm(-34.90, 138.60, -37.83, 140.78) - 379.8) < 0.5);
  CHECK(fabs(ais::haversineKm(10, 20, 10, 20)) < 1e-9);

  static ais::StationTable t; t.setHome(-34.90, 138.60);
  ais::Msg m; ais::clearMsg(m); m.type = 1; m.cls = ais::CLS_A; m.hasPos = true; m.lat = -34.8; m.lon = 138.5;
  // fill table beyond capacity: oldest must be evicted, newest kept
  for (uint32_t i = 0; i < MAX_STATIONS + 20; i++) { m.mmsi = 200000000u + i; t.update(m, 1000 + i * 10); }
  CHECK(t.n == MAX_STATIONS);
  CHECK(t.find(200000000u) == nullptr);                       // first one evicted
  CHECK(t.find(200000000u + MAX_STATIONS + 19) != nullptr);   // last one present
  // update an existing station: count rises, name sticks
  ais::Msg nm; ais::clearMsg(nm); nm.mmsi = 200000000u + MAX_STATIONS + 19; nm.hasName = true; strcpy(nm.name, "HELLO");
  t.update(nm, 99999);
  ais::Station* s = t.find(nm.mmsi);
  CHECK(s && s->count == 2 && strcmp(s->name, "HELLO") == 0 && s->hasPos);
  // class stickiness: base station that also sends type 24 stays "base"
  { ais::Msg b4; ais::clearMsg(b4); b4.type = 4; b4.mmsi = 5030245; b4.cls = ais::CLS_BASE;
    ais::Msg b24; ais::clearMsg(b24); b24.type = 24; b24.mmsi = 5030245; b24.cls = ais::CLS_B; b24.hasName = true; strcpy(b24.name, "HARBOR");
    t.update(b4, 100000); t.update(b24, 100100); t.update(b24, 100200);
    ais::Station* bs = t.find(5030245); CHECK(bs && bs->cls == ais::CLS_BASE && strcmp(bs->name, "HARBOR") == 0);
    // ...and a Class B transponder first heard via type 24 is still B
    ais::Msg c24; ais::clearMsg(c24); c24.type = 24; c24.mmsi = 503000001; c24.cls = ais::CLS_B;
    t.update(c24, 100300); CHECK(t.find(503000001)->cls == ais::CLS_B); }
  // expiry
  t.expire(100300 + 3600u * 1000u + 1, 3600u * 1000u);
  CHECK(t.n == 0);

  // RefLink: beacon every 10 s for 10 minutes -> 100 %; then half rate -> ~50 % over the window
  ais::RefLink r; uint32_t now = 0;
  CHECK(r.percent(now, 10.0f) < 0);                           // not enough history yet
  for (int sec = 0; sec < 600; sec += 10) { now = sec * 1000u; r.hit(now); }
  float p = r.percent(600u * 1000u, 10.0f);
  CHECK(p > 98.0f && p <= 100.0f);
  for (int sec = 600; sec < 1200; sec += 20) { now = sec * 1000u; r.hit(now); }
  p = r.percent(1200u * 1000u, 10.0f);                        // 10 min full + 10 min half = 75 %
  CHECK(p > 73.0f && p < 77.0f);
  // a long silent gap must not leave stale bins behind
  p = r.percent(1200u * 1000u + 3 * 3600u * 1000u, 10.0f);
  CHECK(p >= 0 && p < 1.0f);

  printf(fails ? "table tests: %d FAILED\n" : "table tests: all passed\n", fails);
  return fails != 0;
}
