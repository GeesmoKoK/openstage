#include "cst.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include "extra.h"

namespace osg::format {
using namespace plist;

static uint32_t u32(const Bytes& b, size_t at) { return at + 4 <= b.size() ? b[at] | b[at + 1] << 8 | b[at + 2] << 16 | (uint32_t)b[at + 3] << 24 : 0; }
static int u16(const Bytes& b, size_t at) { return at + 2 <= b.size() ? b[at] | b[at + 1] << 8 : 0; }
static void w16(Bytes& b, size_t at, int v) { b[at] = (uint8_t)v; b[at + 1] = uint8_t(v >> 8); }
static void w32(Bytes& b, size_t at, uint32_t v) { w16(b, at, v & 0xffff); w16(b, at + 2, v >> 16); }
static std::string cstr(const Bytes& b, size_t at, size_t most) {
  size_t n = at; while (n < std::min(b.size(), at + most) && b[n]) ++n;
  return at < n ? utf8({(const char*)&b[at], n - at}) : std::string();
}

bool Cst::load(const Bytes& b) {
  *this = {};
  if (b.size() < 64 || std::memcmp(b.data(), "OCuA", 4)) return false;
  size_t at = (size_t)u32(b, 28) + 36; if (at > b.size() || at < 48) return false;
  head.assign(b.begin(), b.begin() + at);
  while (b.size() - at >= 44 && !std::memcmp(&b[at], "UCuA", 4)) {
    const size_t n = (size_t)u32(b, at + 28) + 36; if (n < 44 || n > b.size() - at) return false;
    blocks.emplace_back(b.begin() + at, b.begin() + at + n); at += n;
  }
  tail.assign(b.begin() + at, b.end());
  return tail.size() >= 4 && !std::memcmp(tail.data(), "OCuA", 4);
}
Bytes Cst::save() const {
  Bytes b = head; for (auto& x : blocks) b.insert(b.end(), x.begin(), x.end());
  b.insert(b.end(), tail.begin(), tail.end()); return b;
}

static constexpr size_t kPayload = 56;                    // of a keyed archive inside its block
static bool archiveIn(const Bytes& b, Archive& a) {
  const size_t n = u32(b, kPayload - 4);
  return u16(b, 40) == 7 && b.size() > kPayload && n <= b.size() - kPayload && a.load(&b[kPayload], n);
}
static void archiveOut(Bytes& b, const Archive& a) {
  const Bytes p = a.save(); const size_t old = u32(b, kPayload - 4);
  Bytes out(b.begin(), b.begin() + kPayload); out.insert(out.end(), p.begin(), p.end()); out.insert(out.end(), b.begin() + kPayload + old, b.end());
  w32(out, 28, (uint32_t)out.size() - 36); w32(out, kPayload - 4, (uint32_t)p.size()); b = std::move(out);
}
static const Value* entry(const Archive& a, const char* key) {
  for (auto& [k, v] : a.entries(a.top("dictionary"))) if (k == key) return v;
  return nullptr;
}
static std::string uidOf(const Archive& a) {
  const Value* u = entry(a, "UUID"); if (!u) return {};
  const Value& d = a.get(*u, "UUIDBytes"); const std::string& s = d.type == Value::Data ? d.s : a.get(d, "NS.data").s;
  if (s.size() != 16) return {};
  std::string out; char h[3];
  for (int k = 0; k < 16; ++k) { if (k == 4 || k == 6 || k == 8 || k == 10) out += '-'; std::snprintf(h, 3, "%02X", (uint8_t)s[k]); out += h; }
  return out;
}

static bool hasInstrument(StripType t) { return t == StripType::Instrument || t == StripType::External; }
static bool isPlugin(const Bytes& b) { return extra::ownBlock(b) && b.size() > 187 && (u16(b, 40) == 1 || u16(b, 40) == 2); }

void decodeCst(const Cst& c, Strip& s, Known& k, Context& cx) {
  switch (c.kind()) {
    case 0x40: s.type = StripType::Audio; break; case 0x42: s.type = StripType::Aux; break; case 0x46: s.type = StripType::Master; break;
    case 0x4c: s.type = StripType::Output; break; case 0x43: if (s.type != StripType::External) s.type = StripType::Instrument; break;
    default: cx.warn("Channel strips of an unknown kind were read as instruments");
  }
  for (auto& b : c.blocks) {
    if (isPlugin(b)) {
      Slot p; p.id = "foreign"; p.state = b; p.bypass = b[148] == 1; p.name = cstr(b, 156, 12); p.preset = cstr(b, 50, 60);
      if (p.name.empty()) p.name = cstr(b, 168, 4);
      if (auto dot = p.preset.rfind('.'); dot != std::string::npos) p.preset.resize(dot);
      if (p.preset == ".default" || p.preset == "#default") p.preset.clear();
      int n = u16(b, 42); if (n > 63) { cx.warn("Plug-ins beyond the 64th slot were kept but are not shown"); continue; }
      const bool midi = u16(b, 40) == 2;
      if (!midi && hasInstrument(s.type) && n-- == 0) { s.instrument = std::move(p); continue; }
      auto& v = midi ? s.midiFx : s.audioFx; if ((int)v.size() <= n) v.resize(n + 1);
      v[n] = std::move(p); continue;
    }
    Archive a; if (!archiveIn(b, a)) continue;
    if (auto u = uidOf(a); !u.empty()) k.uid = u;
    const Value* l = entry(a, "layer"); if (!l) continue;
    k.layer = true;
    auto num = [&](const char* key, int other) { return a.get(*l, key).integer(other); };
    s.keyLow = num("lowNote", 0); s.keyHigh = num("highNote", 127); s.floatLow = num("lowNoteSmart", 0); s.floatHigh = num("highNoteSmart", 0);
    s.velLow = num("lowVelocity", 1); s.velHigh = num("highVelocity", 127); s.transpose = num("transpose", 0);
    if (a.get(*l, "overrideParentsKeyZone").truth()) s.keyOverride = RangeOverride::Replace;
    s.layerBypass = a.get(*l, "bypass").truth();
    if (num("layerOverrideMode", 0)) cx.warn("A key range override mode that is not understood was kept and read as Replace");
    if (const int n = num("keyboardIndex", 0); n >= 0 && n < (int)cx.keyboards.size()) s.device = cx.keyboards[n];
    auto curve = [&](const char* key, float scale) {
      Curve v; for (auto* p : a.list(a.get(*l, key))) if (v.size() < 128) v.emplace_back(std::clamp((float)a.get(*p, "x").num(), 0.f, 1.f), (float)a.get(*p, "y").num() * scale);
      return v;
    };
    s.velocityCurve = curve("velocityResponseGraph", 1); if (s.velocityCurve == Curve{{0, 0}, {1, 1}}) s.velocityCurve.clear();
    s.noteCurve = curve("keyScalingGraph", 2); if (s.noteCurve == Curve{{0, 1}, {1, 1}}) s.noteCurve.clear();   // 0.5 in the file leaves the velocity as it is
  }
}

// Plug-ins of the file format in their order; our own processors live in openstage.json and leave a gap.
static void encodeSlots(Cst& c, const Strip& s) {
  std::vector<Bytes> out; int next = 0; std::vector<int> serials;
  for (auto& b : c.blocks) { next = std::max(next, u16(b, 18)); if (isPlugin(b)) serials.push_back(u16(b, 18)); }
  std::sort(serials.begin(), serials.end()); size_t used = 0;
  auto put = [&](const Slot& p, int kind, int n) {
    if (!extra::ownBlock(p.state) || p.state.size() <= 187 || u16(p.state, 40) != kind || u32(p.state, 28) + 36 != p.state.size()) return;
    Bytes b = p.state; w16(b, 42, n); if ((b[148] == 1) != p.bypass) b[148] = p.bypass;
    w16(b, 18, used < serials.size() ? serials[used++] : ++next); out.push_back(std::move(b));
  };
  int n = 0; if (c.kind() == 0x43) put(s.instrument, 1, n++);
  for (auto& p : s.audioFx) put(p, 1, n++);
  n = 0; for (auto& p : s.midiFx) put(p, 2, n++);
  std::erase_if(c.blocks, [](const Bytes& b) { return isPlugin(b) && u16(b, 42) <= 63; });
  auto at = std::find_if(c.blocks.begin(), c.blocks.end(), [](const Bytes& b) { return u16(b, 40) != 0; });
  c.blocks.insert(at, out.begin(), out.end());
}

static uint32_t faderInt(float gain) { return (uint32_t)std::min(std::sqrt(std::max(gain, 0.f)) * 90.0 * 16777216, 127.0 * 16777216); }

void encodeCst(Cst& c, const Strip& s, const Strip& was) {
  if (s.gain != was.gain) for (size_t at : {118, 152}) if (u32(c.head, at) == faderInt(was.gain) || u32(c.head, at) >> 24 == faderInt(was.gain) >> 24) if (at + 4 <= c.head.size()) w32(c.head, at, faderInt(s.gain));
  auto panByte = [](float p) { return (uint8_t)std::clamp((int)std::lround(64 + p * 64), 0, 127); };
  if (s.pan != was.pan && c.head.size() > 125 && std::abs(c.head[125] - panByte(was.pan)) <= 1) c.head[125] = panByte(s.pan);
  auto same = [](const std::vector<Slot>& a, const std::vector<Slot>& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](auto& x, auto& y) { return x.state == y.state && x.bypass == y.bypass; });
  };
  if (!same(s.audioFx, was.audioFx) || !same(s.midiFx, was.midiFx) || !same({s.instrument}, {was.instrument})) encodeSlots(c, s);
  for (auto& b : c.blocks) {
    Archive a; if (!archiveIn(b, a)) continue;
    const Value before = a.plist;
    if (const Value* u = entry(a, "UUID"); u && s.uid != was.uid) {
      std::string hex, raw; for (char x : s.uid) if (std::isxdigit((uint8_t)x)) hex += x;
      if (hex.size() == 32) {
        for (int k = 0; k < 32; k += 2) raw += (char)std::stoi(hex.substr(k, 2), nullptr, 16);
        a.objects()[u - a.objects().data()].at("UUIDBytes") = Value::data({raw.begin(), raw.end()});
      }
    }
    if (const Value* l = entry(a, "layer")) {
      const int n = int(l - a.objects().data());
      auto put = [&](const char* key, int now, int then) { if (now != then) a.put(n, key, now); };
      put("lowNote", s.keyLow, was.keyLow); put("highNote", s.keyHigh, was.keyHigh); put("lowNoteSmart", s.floatLow, was.floatLow); put("highNoteSmart", s.floatHigh, was.floatHigh);
      put("lowVelocity", s.velLow, was.velLow); put("highVelocity", s.velHigh, was.velHigh); put("transpose", s.transpose, was.transpose);
      if (s.keyOverride != was.keyOverride) a.put(n, "overrideParentsKeyZone", s.keyOverride != RangeOverride::Off);
      if (s.layerBypass != was.layerBypass) a.put(n, "bypass", s.layerBypass);
      auto graph = [&](const char* key, const Curve& now, const Curve& then, float scale, float flat) {
        if (now == then) return;
        Value v = Value::array();
        for (auto [x, y] : now.empty() ? Curve{{0, flat < 0 ? 0 : flat}, {1, flat < 0 ? 1 : flat}} : now)
          v.items.push_back(a.add({{"isStep", false}, {"x", (double)x}, {"y", (double)y * scale}, {"cpx", 0.0}, {"isCurve", false}, {"cpy", 0.0}}, "MAGraphPoint"));
        a.objects()[n].set(key, a.add({{"NS.objects", v}}, "NSMutableArray", {"NSArray", "NSObject"}));
      };
      graph("velocityResponseGraph", s.velocityCurve, was.velocityCurve, 1, -1); graph("keyScalingGraph", s.noteCurve, was.noteCurve, 0.5f, 1);
    }
    if (!(a.plist == before)) archiveOut(b, a);
  }
}

// The smallest strip file with the parts every sample has: header, channel block, identity, layer, end mark.
static Bytes block(const char* magic, int serial, int kind, int order, uint32_t word, size_t size) {
  Bytes b(size); std::memcpy(b.data(), magic, 4);
  b[4] = 2; b[6] = 14; b[10] = 36; w16(b, 18, serial); if (serial == 0xffff) w16(b, 20, 0xffff);
  b[22] = 2; b[26] = 1; w32(b, 28, (uint32_t)size - 36); w32(b, 36, word); w16(b, 40, kind); w16(b, 42, order); return b;
}
Cst blankCst(const Strip& s, int number) {
  Cst c; const int kind = s.type == StripType::Audio ? 0x40 : s.type == StripType::Aux ? 0x42 : s.type == StripType::Master ? 0x46 : s.type == StripType::Output ? 0x4c : 0x43;
  c.head = block("OCuA", 0xffff, kind, number, 176, 228); Bytes& h = c.head;
  w32(h, 44, 0x12351235); w32(h, 52, 176); h[58] = 1; h[60] = h[61] = 1; h[62] = 15; h[64] = 3; h[66] = 5; h[68] = 2; h[74] = 1; h[78] = 4;
  h[96] = ' '; for (size_t n = 0; n < std::min<size_t>(s.name.size(), 15); ++n) h[97 + n] = (uint8_t)s.name[n] < 128 ? s.name[n] : '_';
  w32(h, 118, faderInt(1)); h[122] = 1; h[125] = 64; w32(h, 152, faderInt(1)); for (size_t at : {208, 216, 220}) h[at] = 1;
  auto channel = block("UCuA", 8, 5, 0, 180, 212); w32(channel, 46, 0x1235); c.blocks.push_back(channel);
  auto archive = [&](int serial, int order, const char* key, auto&& make) {
    Archive a; auto v = make(a); auto k = a.add(key);
    auto root = a.add({{"NS.keys", Value::array({k})}, {"NS.objects", Value::array({v})}}, "NSMutableDictionary", {"NSDictionary", "NSObject"});
    a.plist.at("$top").at("dictionary") = root;
    auto b = block("UCuA", serial, 7, order, 48, kPayload); w32(b, 46, 0x1235); archiveOut(b, a); c.blocks.push_back(std::move(b));
  };
  archive(11, 2, "UUID", [&](Archive& a) { return a.add({{"UUIDBytes", Value::data(Bytes(16))}}, "_WsChannelUUID"); });
  if (hasInstrument(s.type)) archive(12, 3, "layer", [&](Archive& a) {
    auto graph = [&](double lo, double hi) {
      auto p = [&](double x, double y) { return a.add({{"isStep", false}, {"x", x}, {"y", y}, {"cpx", 0.0}, {"isCurve", false}, {"cpy", 0.0}}, "MAGraphPoint"); };
      auto one = p(0, lo), two = p(1, hi); return a.add({{"NS.objects", Value::array({one, two})}}, "NSMutableArray", {"NSArray", "NSObject"});
    };
    auto velocity = graph(0, 1), keys = graph(0.5, 0.5), name = a.add(s.name);
    return a.add({{"lowNote", 0}, {"highNote", 127}, {"lowNoteSmart", 0}, {"highNoteSmart", 0}, {"lowVelocity", 1}, {"highVelocity", 127}, {"transpose", 0}, {"bypass", false}, {"keyboardIndex", 0},
                  {"layerOverrideMode", 0}, {"overrideParentsKeyZone", false}, {"noTranspose", false}, {"multitimbralEnabled", false}, {"outputChannel", -1}, {"name", name},
                  {"velocityResponseGraph", velocity}, {"keyScalingGraph", keys}}, "WsKeyboardLayer", {"MAKeyboardLayer", "NSObject"});
  });
  c.tail = block("OCuA", 0xffff, 0xffff, 0, 16, 50); w32(c.tail, 44, 0x12350000); return c;
}

}  // namespace osg::format
