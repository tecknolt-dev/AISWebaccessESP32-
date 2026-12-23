// ais_decode.h -- NMEA !AIVDM/!AIVDO parser and AIS message decoder.
// Pure C++11, no Arduino dependencies, so it is unit-tested on a PC (see ../test).
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace ais {

// Station class codes used in Msg.cls / Station.cls
enum : char { CLS_UNKNOWN = '?', CLS_A = 'A', CLS_B = 'B', CLS_BASE = 'S', CLS_ATON = 'N' };

struct Msg {
  uint8_t  type;
  uint32_t mmsi;
  char     channel;       // 'A', 'B' or 0
  char     cls;
  bool     hasPos;   double lat, lon;
  bool     hasSog;   float  sog;       // knots
  bool     hasCog;   float  cog;       // degrees
  bool     hasName;  char   name[21];
  bool     hasDest;  char   dest[21];
  bool     hasCall;  char   call[8];
  bool     hasShip;  uint8_t shipType;
  bool     hasNav;   uint8_t navStatus;
};

// ---- NMEA helpers -------------------------------------------------------
inline int hexv(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

// s = "!AIVDM,....*HH" (no CR/LF). True if the XOR checksum matches.
inline bool checksumOk(const char* s) {
  if (!s || (s[0] != '!' && s[0] != '$')) return false;
  uint8_t c = 0;
  const char* p = s + 1;
  while (*p && *p != '*') c ^= (uint8_t)*p++;
  if (*p != '*') return false;
  int h = hexv(p[1]);
  if (h < 0) return false;
  int l = hexv(p[2]);
  if (l < 0) return false;
  return c == (uint8_t)((h << 4) | l);
}

// ---- Bit buffer ----------------------------------------------------------
static const int MAX_PAYLOAD_CHARS = 128;                    // two fragments fit comfortably
static const int MAX_BITS = MAX_PAYLOAD_CHARS * 6;

struct Bits {
  uint8_t b[(MAX_BITS + 7) / 8];
  int nbits;
  void clear() { memset(b, 0, sizeof b); nbits = 0; }
  // Append one armoured payload character (6 bits). Returns false if invalid or full.
  bool push6(char ch) {
    int v = (uint8_t)ch - 48;
    if (v < 0 || v > 71 || (v >= 40 && v < 48)) return false;   // valid: '0'..'W', '`'..'w'
    if (v >= 48) v -= 8;
    if (nbits + 6 > MAX_BITS) return false;
    for (int i = 5; i >= 0; i--, nbits++)
      if ((v >> i) & 1) b[nbits >> 3] |= (uint8_t)(0x80 >> (nbits & 7));
    return true;
  }
  uint32_t u(int pos, int len) const {            // len <= 32
    uint32_t r = 0;
    for (int i = 0; i < len; i++) {
      int p = pos + i;
      r = (r << 1) | ((p < nbits) ? ((b[p >> 3] >> (7 - (p & 7))) & 1) : 0);
    }
    return r;
  }
  int32_t s(int pos, int len) const {
    uint32_t v = u(pos, len);
    if (len < 32 && (v & (1UL << (len - 1)))) v |= ~((1UL << len) - 1);
    return (int32_t)v;
  }
  // 6-bit ASCII text, trailing '@' / spaces trimmed. out must hold n+1 bytes.
  void str(int pos, int n, char* out) const {
    int last = 0;
    for (int i = 0; i < n; i++) {
      uint8_t v = (uint8_t)u(pos + 6 * i, 6);
      char c = (v < 32) ? (char)(v + 64) : (char)v;
      out[i] = c;
      if (c != '@' && c != ' ') last = i + 1;
    }
    out[last] = 0;
  }
};

// ---- Message decode ------------------------------------------------------
inline void clearMsg(Msg& m) { memset(&m, 0, sizeof m); m.cls = CLS_UNKNOWN; }

inline bool setPos(Msg& m, int32_t lon28, int32_t lat27) {
  if (lon28 == 108600000 || lat27 == 54600000) return false;       // "not available"
  if (lon28 > 108000000 || lon28 < -108000000 || lat27 > 54000000 || lat27 < -54000000) return false;
  m.hasPos = true;
  m.lon = lon28 / 600000.0;
  m.lat = lat27 / 600000.0;
  return true;
}

inline bool decodeBits(const Bits& bt, Msg& m) {
  clearMsg(m);
  if (bt.nbits < 38) return false;
  m.type = (uint8_t)bt.u(0, 6);
  m.mmsi = bt.u(8, 30);
  switch (m.type) {
    case 1: case 2: case 3:
      if (bt.nbits < 137) return false;
      m.cls = CLS_A;
      m.hasNav = true; m.navStatus = (uint8_t)bt.u(38, 4);
      { uint32_t sog = bt.u(50, 10); if (sog != 1023) { m.hasSog = true; m.sog = sog / 10.0f; } }
      setPos(m, bt.s(61, 28), bt.s(89, 27));
      { uint32_t cog = bt.u(116, 12); if (cog < 3600) { m.hasCog = true; m.cog = cog / 10.0f; } }
      return true;
    case 4: case 11:
      if (bt.nbits < 134) return false;
      m.cls = CLS_BASE;
      setPos(m, bt.s(79, 28), bt.s(107, 27));
      return true;
    case 5:
      if (bt.nbits < 424) return false;
      m.cls = CLS_A;
      bt.str(70, 7, m.call);  m.hasCall = true;
      bt.str(112, 20, m.name); m.hasName = true;
      m.hasShip = true; m.shipType = (uint8_t)bt.u(232, 8);
      bt.str(302, 20, m.dest); m.hasDest = true;
      return true;
    case 18:
      if (bt.nbits < 133) return false;
      m.cls = CLS_B;
      { uint32_t sog = bt.u(46, 10); if (sog != 1023) { m.hasSog = true; m.sog = sog / 10.0f; } }
      setPos(m, bt.s(57, 28), bt.s(85, 27));
      { uint32_t cog = bt.u(112, 12); if (cog < 3600) { m.hasCog = true; m.cog = cog / 10.0f; } }
      return true;
    case 19:
      if (bt.nbits < 271) return false;
      m.cls = CLS_B;
      { uint32_t sog = bt.u(46, 10); if (sog != 1023) { m.hasSog = true; m.sog = sog / 10.0f; } }
      setPos(m, bt.s(57, 28), bt.s(85, 27));
      { uint32_t cog = bt.u(112, 12); if (cog < 3600) { m.hasCog = true; m.cog = cog / 10.0f; } }
      bt.str(143, 20, m.name); m.hasName = true;
      m.hasShip = true; m.shipType = (uint8_t)bt.u(263, 8);
      return true;
    case 21:
      if (bt.nbits < 219) return false;
      m.cls = CLS_ATON;
      bt.str(43, 20, m.name); m.hasName = true;
      setPos(m, bt.s(164, 28), bt.s(192, 27));
      return true;
    case 24:
      if (bt.nbits < 160) return false;
      m.cls = CLS_B;
      if (bt.u(38, 2) == 0) {                 // part A: name
        bt.str(40, 20, m.name); m.hasName = true;
      } else {                                // part B: ship type, call sign
        if (bt.nbits < 132) return false;
        m.hasShip = true; m.shipType = (uint8_t)bt.u(40, 8);
        bt.str(90, 7, m.call); m.hasCall = true;
      }
      return true;
    default:
      return false;                           // valid but not tracked
  }
}

// ---- NMEA sentence -> Msg, with 2-fragment reassembly ----------------------
class Decoder {
 public:
  uint32_t nBad = 0, nFormat = 0, nFragDrop = 0, nUntracked = 0;

  // Feed one sentence (no CR/LF). Returns true when `out` holds a decoded message.
  // nowMs is only used to expire an orphaned first fragment.
  bool feed(const char* s, uint32_t nowMs, Msg& out) {
    if (!checksumOk(s)) { nBad++; return false; }
    // Split on commas without collapsing empty fields (the seq-id field is often empty).
    const char* f[8]; int len[8]; int nf = 0;
    const char* p = s;
    const char* end = strchr(s, '*');
    if (!end) { nFormat++; return false; }
    while (nf < 8) {
      f[nf] = p;
      const char* c = p;
      while (c < end && *c != ',') c++;
      len[nf++] = (int)(c - p);
      if (c >= end) break;
      p = c + 1;
    }
    // f[0]=!AIVDM f[1]=total f[2]=num f[3]=seq f[4]=chan f[5]=payload f[6]=fill
    if (nf < 7 || len[0] != 6 || memcmp(f[0] + 3, "VD", 2) != 0 ||
        (f[0][5] != 'M' && f[0][5] != 'O')) { nFormat++; return false; }
    int total = (len[1] == 1) ? f[1][0] - '0' : 0;
    int num   = (len[2] == 1) ? f[2][0] - '0' : 0;
    int fill  = (len[6] == 1) ? f[6][0] - '0' : 0;
    char chan = (len[4] == 1) ? f[4][0] : 0;
    char seq  = (len[3] == 1) ? f[3][0] : 0;
    if (total < 1 || total > 2 || num < 1 || num > total || fill < 0 || fill > 5 ||
        len[5] < 1 || len[5] > 82) { nFormat++; return false; }

    if (total == 1) {
      pendingValid_ = false;
      bits_.clear();
      return finish(f[5], len[5], fill, chan, out);
    }
    if (num == 1) {                           // first of two: park the payload
      if (len[5] > MAX_PAYLOAD_CHARS) { nFormat++; return false; }
      memcpy(pend_, f[5], len[5]); pendLen_ = len[5];
      pendSeq_ = seq; pendChan_ = chan; pendMs_ = nowMs; pendingValid_ = true;
      return false;
    }
    // second fragment
    if (!pendingValid_ || pendSeq_ != seq || pendChan_ != chan || (nowMs - pendMs_) > 8000 ||
        pendLen_ + len[5] > MAX_PAYLOAD_CHARS) {
      pendingValid_ = false; nFragDrop++; return false;
    }
    memcpy(pend_ + pendLen_, f[5], len[5]);
    int tot = pendLen_ + len[5];
    pendingValid_ = false;
    bits_.clear();
    return finish(pend_, tot, fill, chan, out);
  }

 private:
  Bits bits_;
  char pend_[MAX_PAYLOAD_CHARS];
  int pendLen_ = 0; char pendSeq_ = 0, pendChan_ = 0; uint32_t pendMs_ = 0; bool pendingValid_ = false;

  bool finish(const char* pay, int n, int fill, char chan, Msg& out) {
    bits_.clear();
    for (int i = 0; i < n; i++)
      if (!bits_.push6(pay[i])) { nFormat++; return false; }
    bits_.nbits -= fill;
    if (bits_.nbits < 0) { nFormat++; return false; }
    if (!decodeBits(bits_, out)) { nUntracked++; return false; }
    out.channel = chan;
    return true;
  }
};

}  // namespace ais
