#include "concert.h"
#include <map>
#include <algorithm>
#include <cstdio>
#include <functional>
#include <random>

namespace osg {

std::string newUid() {
  static std::mt19937_64 rng{std::random_device{}()};
  uint64_t a = rng(), b = rng();
  a = (a & ~0xf000ull) | 0x4000; b = (b & ~(3ull << 62)) | (2ull << 62);
  char s[40];
  std::snprintf(s, sizeof s, "%08X-%04X-%04X-%04X-%012llX", (unsigned)(a >> 32), (unsigned)(a >> 16 & 0xffff), (unsigned)(a & 0xffff),
                (unsigned)(b >> 48), (unsigned long long)(b & 0xffffffffffffull));
  return s;
}

std::unique_ptr<Strip> cloneStrip(const Strip& s, bool newId) {
  auto c = std::make_unique<Strip>(s);
  if (newId) { c->uid = newUid(); c->instId = 0; c->file.clear(); }
  return c;
}

static std::unique_ptr<Node> copyNode(const Node& n, bool ids, std::map<std::string, std::string>& renamed) {
  auto c = std::make_unique<Node>();
  c->kind = n.kind; c->uid = ids ? newUid() : n.uid; c->name = n.name; c->icon = n.icon; c->color = n.color; c->skip = n.skip;
  c->expanded = n.expanded; c->mappings = n.mappings; c->attributes = n.attributes; c->inputTransforms = n.inputTransforms;
  c->hasTempo = n.hasTempo; c->tempo = n.tempo; c->hasSignature = n.hasSignature; c->sigNum = n.sigNum; c->sigDen = n.sigDen;
  c->hasTuning = n.hasTuning; c->tuningMode = n.tuningMode; c->rootKey = n.rootKey; c->tuning = n.tuning; c->transpose = n.transpose;
  c->hasProgram = n.hasProgram; c->program = n.program; c->hasBank = n.hasBank; c->bank = n.bank; c->defer = n.defer;
  c->instantSilence = n.instantSilence; c->hasLayout = n.hasLayout; c->layout = n.layout; c->text = n.text; c->rawPlist = n.rawPlist;
  if (!ids) c->dir = n.dir;
  for (auto& s : n.strips) {
    c->strips.push_back(cloneStrip(*s, ids));
    if (ids) renamed[s->uid] = c->strips.back()->uid;
  }
  for (auto& k : n.children) c->children.push_back(copyNode(*k, ids, renamed));
  return c;
}

std::unique_ptr<Node> cloneNode(const Node& n, bool newIds) {
  std::map<std::string, std::string> renamed;
  auto c = copyNode(n, newIds, renamed);
  auto fix = [&](std::string& id) { if (auto i = renamed.find(id); i != renamed.end()) id = i->second; };
  std::function<void(Node&)> walk = [&](Node& k) {
    for (auto& [_, v] : k.mappings) for (auto& m : v) fix(m.strip);
    for (auto& s : k.strips) {
      fix(s->aliasOf); fix(s->instrument.sidechain);
      for (auto& f : s->audioFx) fix(f.sidechain);
    }
    for (auto& ch : k.children) walk(*ch);
  };
  if (newIds) walk(*c);
  return c;
}

std::unique_ptr<ConcertDoc> cloneDoc(const ConcertDoc& d) {
  auto c = std::make_unique<ConcertDoc>();
  c->path = d.path; c->programChannel = d.programChannel; c->programDevice = d.programDevice; c->panLaw = d.panLaw;
  c->passUnmapped = d.passUnmapped; c->sendUnusedPrograms = d.sendUnusedPrograms; c->masterTuning = d.masterTuning;
  c->metronome = d.metronome; c->warnings = d.warnings; c->damaged = d.damaged; c->rawPlist = d.rawPlist;
  c->root = cloneNode(*d.root, false);
  return c;
}

std::vector<Node*> pathTo(Node& root, const std::string& uid) {
  if (root.uid == uid) return {&root};
  for (auto& c : root.children)
    if (auto p = pathTo(*c, uid); !p.empty()) { p.insert(p.begin(), &root); return p; }
  return {};
}

std::vector<Node*> patches(Node& root, bool withSkipped) {
  std::vector<Node*> out;
  if (root.skip && !withSkipped) return out;
  if (root.kind == Node::Patch) out.push_back(&root);
  for (auto& c : root.children) { auto v = patches(*c, withSkipped); out.insert(out.end(), v.begin(), v.end()); }
  return out;
}

Strip* findStrip(Node& root, const std::string& uid) {
  for (auto& s : root.strips) if (s->uid == uid) return s.get();
  for (auto& c : root.children) if (auto* s = findStrip(*c, uid)) return s;
  return nullptr;
}

const std::vector<Mapping>* effectiveMappings(const std::vector<Node*>& path, const std::string& control, Node** level) {
  for (auto i = path.rbegin(); i != path.rend(); ++i)
    if (auto m = (*i)->mappings.find(control); m != (*i)->mappings.end()) { if (level) *level = *i; return &m->second; }
  if (level) *level = nullptr;
  return nullptr;
}

const Layout& effectiveLayout(const std::vector<Node*>& path) {
  for (auto i = path.rbegin(); i != path.rend(); ++i) if ((*i)->hasLayout) return (*i)->layout;
  static const Layout none; return none;
}

float evalCurve(const Curve& c, float x) {
  if (c.empty()) return x;
  if (x <= c.front().first) return c.front().second;
  for (size_t i = 1; i < c.size(); ++i)
    if (x <= c[i].first) {
      float w = c[i].first - c[i - 1].first;
      return w <= 0 ? c[i].second : c[i - 1].second + (c[i].second - c[i - 1].second) * (x - c[i - 1].first) / w;
    }
  return c.back().second;
}

// The starting concert: a song panel over the keyboard, with the main values on the right. Our own arrangement.
std::unique_ptr<ConcertDoc> newConcert() {
  auto d = std::make_unique<ConcertDoc>();
  d->root = std::make_unique<Node>();
  Node& r = *d->root;
  r.kind = Node::Concert; r.uid = newUid(); r.name = "Untitled Concert"; r.hasLayout = true; r.hasTempo = r.hasSignature = r.hasTuning = true;
  auto strip = [](Node& n, StripType t, const char* name) -> Strip& {
    n.strips.push_back(std::make_unique<Strip>());
    Strip& s = *n.strips.back(); s.uid = newUid(); s.type = t; s.name = name; return s;
  };
  strip(r, StripType::Output, "Output 1-2");
  std::string master = strip(r, StripType::Master, "Master").uid;
  auto ctl = [&](ControlType t, const char* name, float x, float y, float w, float h) -> ScreenControl& {
    ScreenControl c; c.uid = c.name = name; c.type = t; c.x = x; c.y = y; c.w = w; c.h = h;
    r.layout.controls.push_back(c); return r.layout.controls.back();
  };
  auto cc = [](ScreenControl& c, int n) { c.hw.type = Assignment::Cc; c.hw.number = n; };
  ctl(ControlType::Selector, "Patches", 40, 40, 460, 560).items = 12;
  ctl(ControlType::ParamText, "Now", 540, 40, 700, 130).lines = 1;
  for (int i = 0; i < 8; ++i) ctl(ControlType::Smart, ("Smart " + std::to_string(i + 1)).c_str(), 540 + (i % 4) * 178.f, 210 + (i / 4) * 200.f, 160, 180);
  ctl(ControlType::FaderV, "Level", 1310, 40, 110, 560);
  ctl(ControlType::MeterV, "Output", 1450, 40, 60, 560);
  auto& k = ctl(ControlType::Keyboard, "Keyboard", 240, 720, 1320, 240); k.keys = 61; k.lowKey = 36; k.hw.type = Assignment::Note;
  auto& pb = ctl(ControlType::PitchWheel, "Bend", 40, 720, 80, 240); pb.hw.type = Assignment::PitchBend;
  auto& mw = ctl(ControlType::ModWheel, "Modulation", 140, 720, 80, 240); cc(mw, 1); mw.name = "Mod";
  cc(ctl(ControlType::Sustain, "Sustain", 540, 620, 160, 80), 64);
  cc(ctl(ControlType::FootPedal, "Expression", 720, 620, 160, 80), 11);
  Mapping lv; lv.strip = master; r.mappings["Level"] = {lv}; r.mappings["Output"] = {lv};
  Mapping now; now.kind = Mapping::DoAction; now.action = Action::PatchName; r.mappings["Now"] = {now};
  auto set = std::make_unique<Node>(); set->kind = Node::Set; set->uid = newUid(); set->name = "First Set"; set->color = 1;
  auto p = std::make_unique<Node>(); p->kind = Node::Patch; p->uid = newUid(); p->name = "Piano";
  Strip& s = strip(*p, StripType::Instrument, "Piano"); s.color = 1; s.instrument.id = "sonora.piano"; s.instrument.name = "Piano";
  set->children.push_back(std::move(p)); r.children.push_back(std::move(set));
  return d;
}

void keepShared(Node& root, const std::vector<std::string>& going) {
  auto listed = [&](const std::string& id) { return std::find(going.begin(), going.end(), id) != going.end(); };
  std::map<std::string, const Strip*> lost; std::map<std::string, std::string> heir; std::vector<Strip*> stay;
  std::function<void(Node&, bool)> walk = [&](Node& n, bool out) { out |= listed(n.uid); for (auto& s : n.strips) if (out || listed(s->uid)) lost[s->uid] = s.get(); else stay.push_back(s.get()); for (auto& c : n.children) walk(*c, out); };
  walk(root, false);
  for (auto* s : stay) if (auto o = lost.find(s->aliasOf); !s->aliasOf.empty() && o != lost.end()) {
    auto [h, first] = heir.try_emplace(s->aliasOf, s->uid);
    if (first) { s->instrument = o->second->instrument; s->aliasOf.clear(); } else s->aliasOf = h->second;
  }
}

static std::vector<Strip*> stripsOf(Node& n) { std::vector<Strip*> v; std::function<void(Node&)> walk = [&](Node& k) { for (auto& s : k.strips) v.push_back(s.get()); for (auto& c : k.children) walk(*c); }; walk(n); return v; }
void lendInstruments(Node& copy, Node& from) {
  for (auto* s : stripsOf(copy)) if (!s->aliasOf.empty() && !findStrip(copy, s->aliasOf)) if (auto* o = findStrip(from, s->aliasOf)) s->instrument = o->instrument;
}
void settleShared(Node& copy, Node* into) {
  std::map<std::string, std::string> heir;
  for (auto* s : stripsOf(copy)) {
    if (s->aliasOf.empty()) continue;
    if (findStrip(copy, s->aliasOf) || (into && findStrip(*into, s->aliasOf))) { s->instrument = {}; continue; }
    auto [h, first] = heir.try_emplace(s->aliasOf, s->uid);
    if (first) s->aliasOf.clear(); else { s->aliasOf = h->second; s->instrument = {}; }
  }
}
std::vector<int> busesOf(const Strip& s) { std::vector<int> v; if (s.outputIsBus && s.output > 0) v.push_back(s.output); for (auto& x : s.sends) if (x.bus > 0) v.push_back(x.bus); return v; }
static void remap(Node& n, const std::string& from, const std::string& to) { for (auto& [_, v] : n.mappings) for (auto& m : v) if (m.strip == from) { m.strip = to; m.raw.clear(); } for (auto& c : n.children) remap(*c, from, to); }
static Strip* returnOf(const std::vector<Node*>& path, int bus) { for (auto* n : path) for (auto& s : n->strips) if (s->type == StripType::Aux && s->input == bus) return s.get(); return nullptr; }
void lendReturns(Node& copy, Node& from) {
  auto path = pathTo(from, copy.uid); if (path.empty()) path = {&from}; else path.pop_back();
  for (bool more = true; more;) {   // a return may go on to another bus
    more = false;
    for (auto* s : stripsOf(copy)) for (const int bus : busesOf(*s)) if (!returnOf({&copy}, bus)) if (auto* r = returnOf(path, bus)) { copy.strips.push_back(cloneStrip(*r, true)); copy.strips.back()->lent = more = true; remap(copy, r->uid, copy.strips.back()->uid); }   // its own identity: several copies may share a file
  }
}
void settleReturns(Node& copy, const std::vector<Node*>& into) {
  if (into.empty()) return;
  for (size_t i = 0; i < copy.strips.size();) {
    auto& s = copy.strips[i]; if (!s->lent) { ++i; continue; }
    if (auto* has = returnOf(into, s->input)) remap(copy, s->uid, has->uid);
    else { s->lent = false; into[0]->strips.push_back(std::move(s)); }
    copy.strips.erase(copy.strips.begin() + (long)i);
  }
  for (auto& c : copy.children) settleReturns(*c, into);
}
std::unique_ptr<Node> standalone(const Node& n, Node& from) { auto c = cloneNode(n, false); lendReturns(*c, from); lendInstruments(*c, from); settleShared(*c, nullptr); return c; }

}  // namespace osg
