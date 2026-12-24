#include "plist.h"
#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QXmlStreamReader>
#include <algorithm>
#include <bit>
#include <climits>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <zlib.h>

namespace osg::plist {

static const Value kNull;
static constexpr int kDepth = 64;
static constexpr size_t kNodes = 2'000'000, kText = 256u << 20;   // after expansion: shared objects can multiply

const Value* Value::find(std::string_view key) const {
  if (type == Dict) for (size_t n = 0; n < keys.size(); ++n) if (keys[n] == key) return &items[n];
  return nullptr;
}
const Value& Value::operator[](std::string_view key) const { auto* v = find(key); return v ? *v : kNull; }
Value& Value::at(std::string_view key) {
  if (type != Dict) { *this = {}; type = Dict; }
  if (auto* v = find(key)) return *v;
  keys.emplace_back(key); items.emplace_back(); return items.back();
}
void Value::set(std::string_view key, Value v) {
  Value& o = at(key);
  const bool number = v.type == Int || v.type == Real || v.type == Bool;
  if (number && o.type == Real) { o.d = v.type == Real ? v.d : (double)v.i; if (o.width == 4) o.d = (float)o.d; }
  else if (number && o.type == Int) o.i = v.type == Real ? std::llround(v.d) : v.i;
  else o = std::move(v);
}
void Value::erase(std::string_view key) {
  for (size_t n = 0; n < keys.size(); ++n) if (keys[n] == key) { keys.erase(keys.begin() + n); items.erase(items.begin() + n); return; }
}
double Value::num(double other) const {
  const double v = type == Real ? d : type == Int || type == Bool ? (double)i : other;
  return std::isfinite(v) ? v : other;
}
int Value::integer(int other) const { return (int)std::clamp(num(other), (double)INT_MIN, (double)INT_MAX); }

std::string utf8(std::string_view b) {
  auto a = QByteArray(b.data(), (qsizetype)b.size());
  return a.isValidUtf8() ? std::string(b) : QString::fromLatin1(a).toStdString();
}

// ---- reading ----
namespace {
uint64_t be(const uint8_t* p, size_t n) { uint64_t v = 0; while (n--) v = v << 8 | *p++; return v; }

struct Reader {
  const uint8_t* p; size_t size; size_t offSize = 0, refSize = 0; uint64_t count = 0, table = 0;
  size_t nodes = 0, text = 0;
  bool has(uint64_t at, uint64_t n) const { return at <= size && n <= size - at; }
  bool object(uint64_t id, Value& v, int depth) {
    if (id >= count || depth > kDepth || ++nodes > kNodes) return false;
    uint64_t at = be(p + table + id * offSize, offSize);
    if (at < 8 || !has(at, 1)) return false;
    const uint8_t mark = p[at++]; const int hi = mark >> 4; uint64_t n = mark & 15;
    if (hi == 0) { if (n == 8 || n == 9) { v = Value(n == 9); return true; } return n == 0; }
    if (hi == 1) {
      n = 1ull << n; if (n > 16 || !has(at, n)) return false;
      v.type = Value::Int; v.width = (uint8_t)n; v.i = (int64_t)be(p + at + (n == 16 ? 8 : 0), std::min<uint64_t>(n, 8)); return true;
    }
    if (hi == 2 || hi == 3) {
      n = 1ull << n; if ((n != 4 && n != 8) || (hi == 3 && n != 8) || !has(at, n)) return false;
      v.type = hi == 2 ? Value::Real : Value::Date; v.width = (uint8_t)n;
      v.d = n == 4 ? (double)std::bit_cast<float>((uint32_t)be(p + at, 4)) : std::bit_cast<double>(be(p + at, 8)); return true;
    }
    if (hi == 8) { ++n; if (n > 8 || !has(at, n)) return false; v.type = Value::Uid; v.width = (uint8_t)n; v.i = (int64_t)be(p + at, n); return v.i >= 0; }
    if (n == 15) {
      if (!has(at, 1) || p[at] >> 4 != 1) return false;
      const size_t w = size_t(1) << (p[at++] & 15); if (w > 8 || !has(at, w)) return false;
      n = be(p + at, w); at += w;
    }
    if (n > size) return false;
    if (hi == 4 || hi == 5 || hi == 6) {
      const uint64_t bytes = hi == 6 ? n * 2 : n;
      if (!has(at, bytes) || (text += bytes) > kText) return false;
      const char* c = (const char*)p + at;
      if (hi == 4) { v.type = Value::Data; v.s.assign(c, bytes); return true; }
      v.type = Value::String;
      if (hi == 5) v.s = utf8({c, bytes});
      else { std::u16string u(n, 0); for (size_t k = 0; k < n; ++k) u[k] = (char16_t)be(p + at + k * 2, 2); v.s = QString::fromStdU16String(u).toStdString(); }
      return true;
    }
    if (hi != 10 && hi != 13) return false;
    if (!has(at, n * refSize * (hi == 13 ? 2 : 1))) return false;
    v.type = hi == 10 ? Value::Array : Value::Dict;
    if (hi == 13) for (uint64_t k = 0; k < n; ++k, at += refSize) {
      Value key; if (!object(be(p + at, refSize), key, depth + 1) || key.type != Value::String) return false;
      v.keys.push_back(std::move(key.s));
    }
    for (uint64_t k = 0; k < n; ++k, at += refSize) { v.items.emplace_back(); if (!object(be(p + at, refSize), v.items.back(), depth + 1)) return false; }
    return true;
  }
  bool run(Value& v) {
    if (size < 40) return false;
    const uint8_t* t = p + size - 32;
    offSize = t[6]; refSize = t[7]; count = be(t + 8, 8); table = be(t + 24, 8);
    if (!offSize || offSize > 8 || !refSize || refSize > 8 || !count || count > size || !has(table, count * offSize)) return false;
    return object(be(t + 16, 8), v, 0);
  }
};

bool xmlValue(QXmlStreamReader& x, Value& v, int depth, size_t& nodes) {   // at a start element; leaves at its end
  if (depth > kDepth || ++nodes > kNodes) return false;
  const QString tag = x.name().toString();
  if (tag == u"dict" || tag == u"array") {
    v.type = tag == u"dict" ? Value::Dict : Value::Array;
    while (x.readNextStartElement()) {
      if (v.type == Value::Dict) {
        if (x.name() != u"key") return false;
        v.keys.push_back(x.readElementText().toStdString());
        if (!x.readNextStartElement()) return false;
      }
      v.items.emplace_back(); if (!xmlValue(x, v.items.back(), depth + 1, nodes)) return false;
    }
    if (v.keys.size() == 1 && v.keys[0] == "CF$UID" && v.items[0].type == Value::Int && v.items[0].i >= 0) v = Value::uid(v.items[0].i);
    return !x.hasError();
  }
  const QString t = x.readElementText(); bool ok = !x.hasError();
  if (tag == u"true" || tag == u"false") v = Value(tag == u"true");
  else if (tag == u"string") v = Value(t.toStdString());
  else if (tag == u"integer") { v = Value((int64_t)t.trimmed().toLongLong(&ok, 0)); if (!ok) v.i = (int64_t)t.trimmed().toULongLong(&ok, 0); }
  else if (tag == u"real") v = Value(t.trimmed().toDouble(&ok));
  else if (tag == u"data") { v.type = Value::Data; v.s = QByteArray::fromBase64(t.toLatin1()).toStdString(); }
  else if (tag == u"date") { v.type = Value::Date; v.width = 8; const auto d = QDateTime::fromString(t.trimmed(), Qt::ISODate); ok = d.isValid(); v.d = d.toSecsSinceEpoch() - 978307200.0; }
  else ok = false;
  return ok;
}
}  // namespace

bool parse(const uint8_t* p, size_t n, Value& v, std::string* error) {
  v = {};
  auto fail = [&](const char* m) { v = {}; if (error) *error = m; return false; };
  if (n >= 8 && !std::memcmp(p, "bplist0", 7)) return Reader{p, n}.run(v) || fail("the property list is damaged");
  QXmlStreamReader x(QByteArray((const char*)p, (qsizetype)n)); size_t nodes = 0;
  if (!x.readNextStartElement() || x.name() != u"plist" || !x.readNextStartElement()) return fail("not a property list");
  return xmlValue(x, v, 0, nodes) || fail("the property list is damaged");
}

// ---- writing ----
namespace {
struct Writer {
  Bytes out; std::vector<const Value*> objs; std::vector<std::vector<int>> refs; std::map<std::string, int> seen;
  static std::string id(const Value& v) {
    std::string k{(char)v.type, (char)v.width}; const uint64_t bits = v.type == Value::Real || v.type == Value::Date ? std::bit_cast<uint64_t>(v.d) : (uint64_t)v.i;
    k.append((const char*)&bits, 8); return k + v.s;
  }
  int add(const Value& v) {
    const bool box = v.type == Value::Array || v.type == Value::Dict;
    if (!box) if (auto [at, fresh] = seen.try_emplace(id(v), (int)objs.size()); !fresh) return at->second;
    const int n = (int)objs.size(); objs.push_back(&v); refs.emplace_back();
    if (box) {
      std::vector<int> r;
      for (auto& k : v.keys) { strings.push_back(std::make_unique<Value>(k)); r.push_back(add(*strings.back())); }
      for (auto& c : v.items) r.push_back(add(c));
      refs[n] = std::move(r);
    }
    return n;
  }
  std::vector<std::unique_ptr<Value>> strings;
  void num(uint64_t v, size_t w) { while (w--) out.push_back(uint8_t(w >= 8 ? 0 : v >> (8 * w))); }
  static size_t need(uint64_t v) { return v < 0x100 ? 1 : v < 0x10000 ? 2 : v < 0x100000000ull ? 4 : 8; }
  void integer(uint64_t v, size_t w) { out.push_back(uint8_t(0x10 | std::countr_zero(w))); num(v, w); }
  void head(int hi, size_t n) { out.push_back(uint8_t(hi << 4 | std::min<size_t>(n, 15))); if (n >= 15) integer(n, need(n)); }
  void raw(const std::string& s) { out.insert(out.end(), s.begin(), s.end()); }
  void one(int n, size_t rs) {
    const Value& v = *objs[n];
    switch (v.type) {
      case Value::Null: out.push_back(0); break;
      case Value::Bool: out.push_back(v.i ? 9 : 8); break;
      case Value::Int: integer((uint64_t)v.i, std::max<size_t>(v.i < 0 ? 8 : need((uint64_t)v.i), v.width)); break;
      case Value::Real: if (v.width == 4) { out.push_back(0x22); num(std::bit_cast<uint32_t>((float)v.d), 4); } else { out.push_back(0x23); num(std::bit_cast<uint64_t>(v.d), 8); } break;
      case Value::Date: out.push_back(0x33); num(std::bit_cast<uint64_t>(v.d), 8); break;
      case Value::Data: head(4, v.s.size()); raw(v.s); break;
      case Value::Uid: { const size_t w = need((uint64_t)v.i); out.push_back(uint8_t(0x80 | (w - 1))); num((uint64_t)v.i, w); break; }
      case Value::String:
        if (std::all_of(v.s.begin(), v.s.end(), [](char c) { return !(c & 0x80); })) { head(5, v.s.size()); raw(v.s); }
        else { const auto u = QString::fromStdString(v.s); head(6, u.size()); for (QChar c : u) num(c.unicode(), 2); }
        break;
      case Value::Array: case Value::Dict: head(v.type == Value::Array ? 10 : 13, v.items.size()); for (int r : refs[n]) num(r, rs); break;
    }
  }
};
}  // namespace

Bytes write(const Value& v) {
  Writer w; w.raw("bplist00"); w.add(v);
  const size_t n = w.objs.size(), rs = Writer::need(n);
  std::vector<uint64_t> at;
  for (size_t k = 0; k < n; ++k) { at.push_back(w.out.size()); w.one((int)k, rs); }
  const uint64_t table = w.out.size(); const size_t os = Writer::need(table);
  for (auto a : at) w.num(a, os);
  w.num(0, 6); w.num(os, 1); w.num(rs, 1); w.num(n, 8); w.num(0, 8); w.num(table, 8);
  return std::move(w.out);
}

// ---- zlib ----
bool inflate(const Bytes& in, Bytes& out, size_t most) {
  out.clear(); z_stream z{};
  if (inflateInit(&z) != Z_OK) return false;
  z.next_in = const_cast<Bytef*>(in.data()); z.avail_in = (uInt)std::min<size_t>(in.size(), UINT_MAX);
  int r = Z_OK; uint8_t buf[65536];
  while (r == Z_OK) {
    z.next_out = buf; z.avail_out = sizeof buf; r = ::inflate(&z, Z_NO_FLUSH);
    const size_t got = sizeof buf - z.avail_out;
    if ((r != Z_OK && r != Z_STREAM_END) || out.size() + got > most) { r = Z_DATA_ERROR; break; }
    out.insert(out.end(), buf, buf + got);
  }
  inflateEnd(&z); if (r != Z_STREAM_END) out.clear();
  return r == Z_STREAM_END;
}
Bytes deflate(const Bytes& in) {
  uLongf n = compressBound((uLong)in.size()); Bytes out(n);
  compress2(out.data(), &n, in.data(), (uLong)in.size(), Z_DEFAULT_COMPRESSION); out.resize(n); return out;
}

// ---- keyed archives ----
Archive::Archive() {
  plist = {{"$version", 100000}, {"$objects", Value::array({"$null"})}, {"$archiver", "NSKeyedArchiver"}, {"$top", {}}};
  plist.at("$top").type = Value::Dict;
}
bool Archive::load(const uint8_t* p, size_t n) {
  return parse(p, n, plist) && plist["$objects"].type == Value::Array && plist["$top"].type == Value::Dict && !objects().empty();
}
const Value& Archive::at(const Value& v) const {
  if (v.type != Value::Uid) return v;
  const int n = index(v); return n < 0 ? kNull : objects()[n];
}
std::string Archive::cls(const Value& o) const { return get(o, "$class")["$classname"].s; }
std::string Archive::text(const Value& v) const {
  if (v.type == Value::String) return v.s;
  if (auto* u = v.find("uuidString")) { const Value& t = at(*u); return t.type == Value::String ? t.s : get(t, "NS.string").s; }
  return get(v, "NS.string").s;
}
std::vector<const Value*> Archive::list(const Value& c) const {
  std::vector<const Value*> out;
  for (auto& r : get(c, "NS.objects").items) out.push_back(&at(r));
  return out;
}
std::vector<std::pair<std::string, const Value*>> Archive::entries(const Value& d) const {
  std::vector<std::pair<std::string, const Value*>> out;
  const auto &k = get(d, "NS.keys").items, &o = get(d, "NS.objects").items;
  for (size_t n = 0; n < k.size() && n < o.size(); ++n) out.emplace_back(text(at(k[n])), &at(o[n]));
  return out;
}
Value Archive::add(Value o) { objects().push_back(std::move(o)); return Value::uid((int64_t)objects().size() - 1); }
Value Archive::add(Value o, const char* name, std::initializer_list<const char*> parents) {
  int64_t c = -1; auto& all = objects();
  for (size_t n = 0; n < all.size() && c < 0; ++n) if (all[n]["$classname"].s == name) c = (int64_t)n;
  if (c < 0) {
    Value names = Value::array({name}); for (auto* p : parents) names.items.emplace_back(p);
    c = add(Value{{"$classname", name}, {"$classes", names}}).i;
  }
  o.at("$class") = Value::uid(c); return add(std::move(o));
}
void Archive::put(int n, std::string_view key, Value v) {
  if (auto* old = objects()[n].find(key); old && index(*old) >= 0) { Value holder{{"v", at(*old)}}; holder.set("v", std::move(v)); putRef(n, key, holder["v"]); }
  else objects()[n].set(key, std::move(v));
}
static void eachRef(Value& v, auto&& f) { if (v.type == Value::Uid) f(v); for (auto& c : v.items) eachRef(c, f); }
Value Archive::import(const Archive& from, const Value& ref) {
  std::map<int64_t, int64_t> moved; std::vector<int64_t> todo;
  auto take = [&](Value& r) {
    if (from.index(r) < 0) { r.i = 0; return; }
    auto [at, fresh] = moved.try_emplace(r.i, (int64_t)objects().size());
    if (fresh) { todo.push_back(r.i); objects().emplace_back(); }
    r.i = at->second;
  };
  Value out = ref; if (out.type != Value::Uid) return Value::uid(0);
  take(out);
  while (!todo.empty()) {
    const int64_t n = todo.back(); todo.pop_back();
    Value o = from.objects()[n]; eachRef(o, take); objects()[moved[n]] = std::move(o);
  }
  return out;
}

}  // namespace osg::plist
