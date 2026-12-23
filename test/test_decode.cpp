// Host test: decode a file of NMEA sentences with the same headers the ESP32 sketch uses.
// Build: g++ -std=c++11 -Wall -Wextra -I../slr350ni_esp32 test_decode.cpp -o test_decode
// Run:   ./test_decode sample_nmea.txt [homeLat homeLon]
#include <stdio.h>
#include <string.h>
#include "ais_stations.h"
int main(int argc, char** argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s file [lat lon]\n", argv[0]); return 2; }
  FILE* f = fopen(argv[1], "r"); if (!f) { perror("open"); return 2; }
  static ais::StationTable tab; ais::Decoder dec; ais::RefLink ref;
  tab.setHome(argc > 3 ? atof(argv[2]) : -34.90, argc > 3 ? atof(argv[3]) : 138.60);
  char line[200]; uint32_t t = 0;
  while (fgets(line, sizeof line, f)) {
    line[strcspn(line, "\r\n")] = 0; if (!line[0]) continue;
    ais::Msg m; t += 1000;
    if (dec.feed(line, t, m)) {
      printf("MSG type=%u mmsi=%u ch=%c cls=%c", m.type, m.mmsi, m.channel ? m.channel : '-', m.cls);
      if (m.hasPos) printf(" lat=%.5f lon=%.5f", m.lat, m.lon);
      if (m.hasSog) printf(" sog=%.1f", m.sog);
      if (m.hasCog) printf(" cog=%.1f", m.cog);
      if (m.hasName) printf(" name='%s'", m.name);
      if (m.hasDest) printf(" dest='%s'", m.dest);
      if (m.hasCall) printf(" call='%s'", m.call);
      if (m.hasShip) printf(" ship=%u", m.shipType);
      printf("\n");
      tab.update(m, t);
      if (m.mmsi == REF_MMSI && m.type == 4) ref.hit(t);
    }
  }
  printf("STATS bad=%u format=%u fragdrop=%u untracked=%u stations=%d far=%.1f km (mmsi %u)\n",
         dec.nBad, dec.nFormat, dec.nFragDrop, dec.nUntracked, tab.n, tab.farKm, tab.farMmsi);
  return 0;
}
