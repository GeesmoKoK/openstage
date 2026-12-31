#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include "format/concert_file.h"
#include "format/extra.h"
#include "format/internal.h"
#include "format/plist.h"
#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s   (%s)\n", __FILE__, __LINE__, #x, err.c_str()); std::exit(1); } } while (0)
using namespace osg;
namespace fs = std::filesystem;
using extra::enc;
static std::string err;
static const char* kRootNote() { return "note.txt"; }

static Bytes get(const fs::path& p) { std::ifstream f(p, std::ios::binary); return Bytes(std::istreambuf_iterator<char>(f), {}); }
static void put(const fs::path& p, const Bytes& b) { std::ofstream f(p, std::ios::binary | std::ios::trunc); f.write((const char*)b.data(), (std::streamsize)b.size()); }
static std::map<std::string, Bytes> tree(const fs::path& top) {
  std::map<std::string, Bytes> m; for (auto& f : fs::recursive_directory_iterator(top)) if (f.is_regular_file()) m[f.path().lexically_relative(top).generic_string()] = get(f.path());
  return m;
}
// Everything the user can see or change, without the raw bytes and without what is new on every read.
static extra::json all(const Node& n) {
  auto j = enc(n); if (n.hasLayout) { j["size"] = {n.layout.width, n.layout.height}; for (auto& c : n.layout.controls) { j["layout"].push_back(enc(c)); j["layout"].back()["uid"] = c.uid; } }
  for (auto& s : n.strips) { auto k = enc(*s); k.erase("inst"); j["strips"].push_back(k); }
  for (auto& c : n.children) j["children"].push_back(all(*c));
  return j;
}
static bool sameTree(const Node& a, const Node& b) {
  const auto x = all(a), y = all(b); if (extra::same(x, y)) return true;
  std::printf("%s\n", extra::diff(x, y).dump(1).substr(0, 1500).c_str()); return false;
}
static Strip* first(Node& n, const std::function<bool(Strip&)>& f) {
  for (auto& s : n.strips) if (f(*s)) return s.get();
  for (auto& c : n.children) if (auto* s = first(*c, f)) return s;
  return nullptr;
}
static void eachNode(Node& n, const std::function<void(Node&)>& f) { f(n); for (auto& c : n.children) eachNode(*c, f); }

static void plists() {
  using namespace plist;
  Value v{{"z", 1}, {"a", "h\xc3\xa9llo"}, {"r", 0.5}, {"no", false}, {"n", int64_t(-5)}, {"big", int64_t(1) << 40}, {"d", Value::data({1, 2, 3})}, {"u", Value::uid(300)}, {"l", Value::array({1, "x", Value::array()})}};
  Value back; CHECK(parse(write(v), back)); CHECK(back.keys == v.keys && back["a"].s == v["a"].s && back["n"].i == -5 && back["big"].i == int64_t(1) << 40 && back["u"].i == 300 && back["l"].items.size() == 3);
  Value again; CHECK(parse(write(back), again) && again == back);
  Value narrow; narrow.type = Value::Real; narrow.width = 4; narrow.d = 0.25; CHECK(parse(write(Value{{"f", narrow}}), back) && back["f"].width == 4);
  back.set("f", 1); CHECK(back["f"].type == Value::Real && back["f"].width == 4 && back["f"].d == 1);
  const std::string x = "<?xml version=\"1.0\"?><plist version=\"1.0\"><dict><key>b</key><true/><key>a</key><array><integer>-3</integer><real>1.5</real><string>&lt;ok</string><data>AQI=</data></array></dict></plist>";
  CHECK(parse((const uint8_t*)x.data(), x.size(), back) && back.keys[0] == "b" && back["a"].items[0].i == -3 && back["a"].items[2].s == "<ok" && back["a"].items[3].s.size() == 2);
  for (size_t n = 0; n < x.size() - 9; ++n) parse((const uint8_t*)x.data(), n, back);
  // an array that holds itself, and one that doubles at every level
  Bytes loop = write(Value::array({Value::array()})); for (auto& b : loop) if (b == 0xa0) { b = 0xa1; break; }
  Bytes bomb{'b', 'p', 'l', 'i', 's', 't', '0', '0'}; for (int k = 0; k < 40; ++k) bomb.insert(bomb.end(), {0xa2, uint8_t(k + 1), uint8_t(k + 1)});
  bomb.push_back(0xa0); const size_t table = bomb.size(); for (int k = 0; k <= 40; ++k) bomb.push_back(uint8_t(8 + 3 * k));
  Bytes end(32); end[6] = end[7] = 1; end[15] = 41; end[31] = (uint8_t)table; bomb.insert(bomb.end(), end.begin(), end.end());
  CHECK(!parse(bomb, back)); parse(loop, back);
  Bytes flat, zeros(3 << 20); CHECK(!inflate(deflate(zeros), flat, 1 << 20) && inflate(deflate(zeros), flat) && flat == zeros);
}

static void samples(const fs::path& tmp) {
  const char* env = std::getenv("OSG_SAMPLES"); const char* home = std::getenv("HOME");
  const fs::path dir = env ? fs::path(env) : fs::path(home ? home : ".") / "Documents/openstage-samples"; int count = 0;
  if (!fs::exists(dir)) { std::puts("samples: skipped, folder absent"); return; }
  for (auto& f : fs::directory_iterator(dir)) {
    if (f.path().extension() != ".concert") continue;
    ++count; auto d = readConcert(f.path().string(), &err); CHECK(d);
    int strips = 0, plugins = 0, maps = 0, resolved = 0;
    eachNode(*d->root, [&](Node& n) {
      for (auto& s : n.strips) { ++strips; plugins += !s->instrument.id.empty(); for (auto& p : s->audioFx) plugins += !p.id.empty(); for (auto& p : s->midiFx) plugins += !p.id.empty(); }
      for (auto& [_, v] : n.mappings) for (auto& m : v) { ++maps; resolved += m.kind == Mapping::DoAction || !m.strip.empty(); }
    });
    std::printf("%-26s %d patches, %d strips, %d plug-ins, %d mappings (%d resolved), %d controls\n", f.path().filename().string().c_str(), (int)patches(*d->root, true).size(), strips, plugins, maps, resolved, (int)d->root->layout.controls.size());
    if (std::getenv("OSG_VERBOSE")) for (auto& w : d->warnings) std::printf("    %s\n", w.c_str());
    // untouched: the same files, byte for byte, and nothing added
    const fs::path out = tmp / f.path().filename(); err.clear(); CHECK(writeConcert(*d, out.string(), &err)); CHECK(tree(f.path()) == tree(out));
    // one name changed: one file changes, and nothing else needs a place of its own
    { auto& r = *patches(*d->root, true)[0]; r.name += "!"; r.tempo = 101; CHECK(writeConcert(*d, out.string(), &err));
      auto x = tree(f.path()), y = tree(out); CHECK(x.size() == y.size()); std::string which; for (auto& [n, b] : x) if (y[n] != b) which += n + "\n";
      CHECK(std::count(which.begin(), which.end(), '\n') == 1); which.pop_back(); plist::Value u, v; CHECK(plist::parse(x[which], u) && plist::parse(y[which], v));
      auto& e = u.at("patch").at("engineNode"); CHECK(!(u == v)); e.set("name", r.name); e.set("tempo", 101.0); CHECK(u == v); }
    // edited
    const auto unknown = tree(f.path()); d = readConcert(out.string(), &err); CHECK(d);
    put(out / kRootNote(), {1, 2, 3}); auto* p = patches(*d->root, true)[0]; const std::string pdir = p->dir;
    p->name = "Renamed / patch"; p->hasTempo = true; p->tempo = 93.5; p->skip = true;
    Strip* s = first(*d->root, [](Strip& s) { return s.type == StripType::Instrument && !s.instrument.state.empty(); }); if (!s) s = first(*d->root, [](Strip&) { return true; });
    s->gain = 0.5f; s->pan = -0.25f; s->mute = true; s->keyLow = 40; s->velocityCurve = {{0, 0.25f}, {1, 1}}; s->instrument.bypass = true;
    Slot own; own.id = "sonora.comp"; own.name = "Compressor"; own.params = {{1, -18.f}, {4, 2.5f}}; s->audioFx.insert(s->audioFx.begin(), own);
    if (s->sends.empty()) s->sends.emplace_back();
    s->sends[0].bus = 3; s->sends[0].level = 0.25f;
    d->root->layout.controls[0].x += 12; d->root->layout.controls.pop_back();
    ScreenControl c; c.uid = c.name = "Added"; c.type = ControlType::Knob; c.x = 50; c.y = 60; c.w = 90; c.h = 100; c.hw.type = Assignment::Cc; c.hw.number = 21; c.hw.channel = 2; c.hw.device = "Box"; c.color = 4; d->root->layout.controls.push_back(c);
    Mapping m; m.strip = s->uid; m.min = 0.75f; m.max = 0.25f; Mapping q; q.kind = Mapping::Plugin; q.strip = s->uid; q.slot = 0; q.paramId = 4; Mapping act; act.kind = Mapping::DoAction; act.action = Action::Panic;
    p->mappings["Added"] = {m, q}; d->root->mappings["Added"] = {act}; d->metronome.barNote = 77; d->masterTuning = 5;
    CHECK(writeConcert(*d, out.string(), &err));
    auto e = readConcert(out.string(), &err); CHECK(e); CHECK(sameTree(*d->root, *e->root)); CHECK(e->metronome.barNote == 77 && e->masterTuning == 5);
    // again from the same document: the second save finds its unknown files too
    fs::path note; for (auto& x : fs::recursive_directory_iterator(out / "Concert.patch")) if (x.path().filename() == pdir) { note = x.path().lexically_relative(out) / "note.bin"; break; }
    CHECK(!note.empty()); put(out / note, {9}); s->gain = 0.6f; CHECK(writeConcert(*d, out.string(), &err)); CHECK(get(out / note) == Bytes{9}); CHECK(get(out / kRootNote()) == (Bytes{1, 2, 3}));
    for (auto& [n, b] : unknown) if (n.starts_with("Playback") || n == "base.plistZ") CHECK(get(out / n) == b);
    // without our own file the known fields must still be there
    fs::remove(out / "openstage.json"); e = readConcert(out.string(), &err); CHECK(e);
    auto* t = findStrip(*e->root, s->uid); CHECK(t && std::abs(t->gain - 0.6f) < 1e-4 && t->mute && t->pan == -0.25f && t->sends[0].bus == 3 && std::abs(t->sends[0].level - 0.25f) < 1e-4);
    if (!s->instrument.state.empty()) CHECK(t->instrument.bypass && t->instrument.name == s->instrument.name && (t->type != StripType::Instrument || (t->velocityCurve == s->velocityCurve && t->keyLow == 40)));
    auto* r = patches(*e->root, true)[0]; CHECK(r->name == p->name && r->tempo == 93.5 && r->skip && r->dir == pdir); auto& mm = r->mappings["Added"];
    CHECK(mm.size() == 2 && mm[0].strip == s->uid && std::abs(mm[0].min - 0.75f) < 1e-4 && std::abs(mm[0].max - 0.25f) < 1e-4 && mm[1].slot == 0 && mm[1].paramId == 4);
    auto& k = e->root->layout.controls; auto a = std::find_if(k.begin(), k.end(), [](auto& c) { return c.uid == "Added"; });
    CHECK(a != k.end() && std::abs(a->x - 50) < 0.01 && std::abs(a->y - 60) < 0.01 && std::abs(a->h - 100) < 0.01 && enc(a->hw) == enc(c.hw)); CHECK(k.size() == d->root->layout.controls.size());
    // patch and layout on their own
    auto* set = d->root->children[0].get(); const auto pp = (tmp / "x.patch").string(), lp = (tmp / "x.layout").string();
    CHECK(writePatch(*set, pp, &err)); auto n = readPatch(pp, &err); CHECK(n && sameTree(*set, *n));
    CHECK(writePatch(*n, pp, &err)); n = readPatch(pp, &err); CHECK(n && sameTree(*set, *n));
    Layout l; CHECK(writeLayout(d->root->layout, lp, &err) && readLayout(lp, l, &err)); Node x, y; x.hasLayout = y.hasLayout = true; x.layout = d->root->layout; y.layout = l; CHECK(sameTree(x, y));
    // damage: truncated files and flipped bytes give an error or warnings, never a crash
    int step = 0;
    for (auto& [name, b] : tree(out)) {
      if (name.ends_with(".aif") || name.ends_with(".jp2")) continue;
      if (++step > 8 && step % 17) continue;               // every kind of file, and some of the rest
      for (int i = 0; i < 10; ++i) {
        Bytes z = b; if (z.empty()) continue;
        if (i < 6) z.resize(z.size() * i / 6); else for (int j = 0; j < 4; ++j) z[(i * 7919u + j * 104729u) % z.size()] ^= uint8_t(1 + i * 37 + j);
        fs::remove(out / name); put(out / name, z); err.clear(); auto bad = readConcert(out.string(), &err); CHECK(bad || !err.empty());
      }
      fs::remove(out / name); put(out / name, b);
    }
  }
  std::printf("samples: %d concerts\n", count);
}
static void damagedLayouts(const Bytes& good) {            // cuts after decompression, where zlib no longer protects the reader
  Bytes plain; CHECK(plist::inflate(good, plain)); Layout l; format::Context cx;
  for (size_t n = 0; n < plain.size(); n += 1 + plain.size() / 400) format::decodeLayout(plist::deflate({plain.begin(), plain.begin() + (long)n}), l, cx);
  uint32_t r = 1; for (int k = 0; k < 1500; ++k) { Bytes z = plain; for (int j = 0; j < 3; ++j) { r = r * 1664525 + 1013904223; z[(r >> 8) % z.size()] = uint8_t(r); } if (format::decodeLayout(z, l, cx)) format::encodeLayout(l); }
}

static void ours(const fs::path& tmp) {
  auto d = newConcert(); const auto path = (tmp / "New.concert").string(); auto* p = patches(*d->root)[0]; const fs::path wav = tmp / "loop.wav"; put(wav, {'R', 'I', 'F', 'F'});
  p->text = "Verse \xc3\xa9"; p->color = 3; p->inputTransforms.push_back({"Box", 1, 7, -1}); p->attributes["Smart 1"] = {true, "Cutoff", 2, "", "", false};
  for (auto [t, name] : {std::pair{StripType::Audio, "Voice"}, {StripType::Aux, "Voice"}, {StripType::External, "Module/A"}, {StripType::Metronome, "Click"}}) {
    auto s = std::make_unique<Strip>(); s->uid = newUid(); s->type = t; s->name = name; s->midiOut = t == StripType::External ? "Port" : ""; s->program = t == StripType::External ? 12 : -1; s->input = t == StripType::Aux ? 1 : t == StripType::Audio ? 2 : 0; p->strips.push_back(std::move(s));
  }
  Slot play; play.id = "osg.playback"; play.file = wav.string(); play.state = {1, 2, 3}; p->strips[1]->audioFx = {Slot{}, play}; p->strips[0]->sends.push_back({2, 0.5f, false, SendMode::PreFader});
  p->strips[0]->transforms.push_back({1, 11, false, {{0, 1}, {1, 0}}}); p->strips[0]->keyOverride = RangeOverride::Add; p->strips[0]->layerBypass = true; p->strips[0]->filterSysEx = false;
  p->hasLayout = true; p->layout = d->root->layout; p->layout.controls.resize(3);
  CHECK(writeConcert(*d, path, &err)); auto e = readConcert(path, &err); CHECK(e && e->warnings.empty());
  auto& back = patches(*e->root)[0]->strips[1]->audioFx[1]; CHECK(back.file != wav.string() && get(back.file) == get(wav)); back.file = wav.string();
  CHECK(sameTree(*d->root, *e->root));
  Mapping m; m.strip = p->strips[0]->uid; p->mappings["Level"] = {m}; e = readConcert(path, &err); e->root->children[0]->name = "Second"; CHECK(writeConcert(*e, path, &err)); auto g = readConcert(path, &err); CHECK(g && sameTree(*e->root, *g->root));
  // a copied patch keeps its own strips and mappings
  p = patches(*g->root)[0]; p->mappings["Level"] = {m}; g->root->children[0]->children.push_back(cloneNode(*p, true)); CHECK(writeConcert(*g, path, &err)); e = readConcert(path, &err); CHECK(e && sameTree(*g->root, *e->root));
  auto two = patches(*e->root); CHECK(two.size() == 2 && two[1]->mappings["Level"][0].strip == two[1]->strips[0]->uid && two[0]->strips[0]->instId != two[1]->strips[0]->instId);
  damagedLayouts(get(fs::path(path) / "workspace.layout/setupZ.layout"));
  // names that would lead out of the bundle
  const auto evil = [&](const std::string& text) { put(fs::path(path) / "openstage.json", Bytes(text.begin(), text.end())); auto c = readConcert(path, &err); CHECK(c); return c; };
  const std::string id = two[0]->strips[1]->uid;
  for (const char* f : {"/etc/hostname", "../../loop.wav", "Media/../../loop.wav", "link/x"}) {
    std::error_code ec; fs::create_directory_symlink(tmp, fs::path(path) / "link", ec);
    auto c = evil("{\"strips\":{\"" + id + "\":{\"instrument\":{\"id\":\"osg.playback\",\"file\":\"" + f + "\"}}}}"); CHECK(findStrip(*c->root, id)->instrument.file.empty() && !c->warnings.empty());
  }
  std::string deep; for (int k = 0; k < 200000; ++k) deep += "{\"doc\":"; evil(deep); evil("[1"); evil("{\"strips\":{\"" + id + "\":{\"type\":99,\"gain\":\"x\",\"audioFx\":[1,{}],\"sends\":5}},\"layout\":{\"controls\":7,\"order\":{}},\"nodes\":[]}");
  plist::Value top; CHECK(plist::parse(get(fs::path(path) / "Concert.patch/data.plist"), top));
  for (const char* n : {"../../../x.patch", "/etc", "..", "a/b.patch"}) { top.at("nodes") = plist::Value::array({n}); put(fs::path(path) / "Concert.patch/data.plist", plist::write(top)); auto c = readConcert(path, &err); CHECK(c && c->root->children.empty() && !c->warnings.empty()); }
  // never replace what is not ours
  fs::create_directory(tmp / "photos"); put(tmp / "photos/a.jpg", {1}); CHECK(!writeConcert(*d, (tmp / "photos").string(), &err) && fs::exists(tmp / "photos/a.jpg")); CHECK(!writeConcert(*d, (tmp / "no/where.concert").string(), &err));
  CHECK(!readConcert((tmp / "photos").string(), &err) && !readPatch((tmp / "none").string(), &err));
  for (auto& f : fs::directory_iterator(tmp)) CHECK(f.path().filename().string()[0] != '.');   // no temporary folders left
  CHECK(suggestSubstitute("Studio Compressor") == "sonora.comp" && suggestSubstitute("Tape Delay") == "sonora.delay" && suggestSubstitute("Sampler") == "sonora.sampler" && suggestSubstitute("Tuner") == "sonora.tuner" && suggestSubstitute("Zzz").empty());
}

int main() {
  for (const char* l : {"ca_ES.UTF-8", "de_DE.UTF-8", ""}) if (std::setlocale(LC_ALL, l)) break;   // as Qt does; these write a decimal comma
  const fs::path tmp = fs::temp_directory_path() / ("osg-format-" + newUid()); fs::create_directories(tmp);
  qputenv("XDG_CACHE_HOME", QByteArray::fromStdString((tmp / "cache").string()));
  plists(); ours(tmp); samples(tmp); fs::remove_all(tmp); std::puts("format ok");
}
