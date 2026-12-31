#include "midi_file.h"
#include <QFile>
#include <algorithm>

namespace osg {
namespace {
struct In {   // never reads past the end: then it says so and gives zeros
  const uint8_t *p, *end; bool bad = false;
  size_t left() const { return size_t(end - p); }
  uint32_t be(int n) { uint32_t v = 0; while (n--) v = v << 8 | byte(); return v; }
  uint8_t byte() { if (p == end) { bad = true; return 0; } return *p++; }
  uint32_t var() { uint32_t v = 0; for (int i = 0; i < 4; ++i) { const uint8_t b = byte(); v = v << 7 | (b & 127); if (!(b & 128)) return v; } bad = true; return 0; }
};
struct Ev { uint64_t tick; uint32_t tempo; std::vector<uint8_t> data; };   // tempo > 0: microseconds of a beat, no message
}
bool parseMidiFile(const uint8_t* data, size_t size, std::vector<TimedMidi>& out) {
  out.clear(); In f{data, data + size};
  if (f.be(4) != 0x4D546864) return false;   // MThd
  const uint32_t head = f.be(4); if (head < 6 || head > f.left()) return false;
  const uint8_t* body = f.p + head; const int type = (int)f.be(2); f.be(2); const uint32_t div = f.be(2); f.p = body;
  if (type > 1 || !div) return false;
  std::vector<Ev> all; bool any = false;
  while (f.left() >= 8) {
    const uint32_t id = f.be(4), says = f.be(4), len = (uint32_t)std::min<size_t>(says, f.left()); In t{f.p, f.p + len}; f.p += len;
    if (id != 0x4D54726B) continue;          // MTrk
    any = true; uint64_t tick = 0; uint8_t run = 0; std::vector<uint8_t> ex;
    while (t.left() && !t.bad) {
      tick += t.var(); if (t.bad || !t.left()) break;
      uint8_t st = *t.p; if (st & 0x80) ++t.p; else st = run;
      if (st == 0xFF) {
        const uint8_t kind = t.byte(); const uint32_t n = t.var(); if (t.bad || n > t.left()) break;
        if (kind == 0x2F) break;
        if (kind == 0x51 && n == 3) if (const uint32_t us = uint32_t(t.p[0]) << 16 | uint32_t(t.p[1]) << 8 | t.p[2]) all.push_back({tick, us, {}});
        t.p += n;
      } else if (st == 0xF0 || st == 0xF7) { // F7 goes on with a message that did not end, or holds one of any kind
        const uint32_t n = t.var(); if (t.bad || n > t.left()) break;
        if (st == 0xF0) ex.assign(1, 0xF0);
        const bool more = !ex.empty(); ex.insert(ex.end(), t.p, t.p + n); t.p += n;
        if (!ex.empty() && (!more || ex.back() == 0xF7)) { if (ex[0] & 0x80) all.push_back({tick, 0, ex}); ex.clear(); }
      } else if (st >= 0x80 && st < 0xF0) {
        run = st; const int k = st & 0xF0; std::vector<uint8_t> m{st, uint8_t(t.byte() & 127)}; if (k != 0xC0 && k != 0xD0) m.push_back(t.byte() & 127);
        if (!t.bad) all.push_back({tick, 0, std::move(m)});
      } else break;                          // no status to go on with
    }
  }
  if (!any) return false;
  std::stable_sort(all.begin(), all.end(), [](auto& a, auto& b) { return a.tick < b.tick; });
  const bool smpte = div & 0x8000; double per = smpte ? 1000.0 / std::max(1, (256 - int(div >> 8)) * int(div & 255)) : 500.0 / div, ms = 0; uint64_t at = 0;
  for (auto& e : all) { ms += double(e.tick - at) * per; at = e.tick; if (e.tempo) { if (!smpte) per = e.tempo / 1000.0 / div; } else out.push_back({ms, std::move(e.data)}); }
  return true;
}
bool readMidiFile(const std::string& file, std::vector<TimedMidi>& out, std::string* error) {
  QFile f(QString::fromStdString(file)); out.clear();
  if (!f.open(QIODevice::ReadOnly)) { if (error) *error = f.errorString().toStdString(); return false; }
  const auto b = f.read(8 << 20);
  if (f.atEnd() && parseMidiFile((const uint8_t*)b.constData(), (size_t)b.size(), out)) return true;
  if (error) *error = "It is not a standard MIDI file of type 0 or 1"; return false;
}
}
