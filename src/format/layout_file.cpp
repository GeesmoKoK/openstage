// setupZ.layout: screen controls, their places and the hardware assigned to them.
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <array>
#include <cmath>
#include <set>
#include "extra.h"
#include "internal.h"

namespace osg::format {
using namespace plist;
using extra::enc;

static constexpr float kUnits = 140;                      // width of the workspace in file units

static const struct { const char* cls; ControlType type; float label; } kClasses[] = {
  {"WsPMSKerstinKnob", ControlType::Knob, 80}, {"WsPMSKerstinFader", ControlType::FaderV, 80}, {"WsPMSButton", ControlType::Button, 32},
  {"WsPMSLevelMeter", ControlType::MeterV, 72}, {"WsPMSTextParam", ControlType::ParamText, 32}, {"WsPLooperPlugin", ControlType::Waveform, 0},
  {"WsPSSPlugin", ControlType::Selector, 0}, {"MAControlTextObject", ControlType::Text, 0}, {"MAControlBackgroundObject", ControlType::Background, 0},
  {"WsPSmartControlPlaceholder", ControlType::Smart, 0}, {"WsPKBPlugin", ControlType::Keyboard, 0}, {"WsPMSModWheel", ControlType::ModWheel, 32},
  {"WsPMSModWheel", ControlType::PitchWheel, 32}, {"WsPMSSustainPedal", ControlType::Sustain, 32}, {"WsPMSExpressionPedal", ControlType::FootPedal, 32},
  {"WsPMSStompBox", ControlType::FootSwitch, 32}};

// Numbers in a text such as "{a, b}". Never printf or scanf: Qt sets the user's locale, which may write a decimal comma.
template <size_t N> static std::array<double, N> numbers(const std::string& s) {
  std::array<double, N> v{}; const char *p = s.data(), *e = p + s.size();
  for (double& f : v) {
    while (p < e && *p != '-' && *p != '.' && (*p < '0' || *p > '9')) ++p;
    // Not std::from_chars: Apple's library has it for whole numbers only.
    const char* start = p; while (p < e && ((*p >= '0' && *p <= '9') || *p == '-' || *p == '+' || *p == '.' || *p == 'e' || *p == 'E')) ++p;
    bool ok = false; f = QByteArray(start, p - start).toDouble(&ok);
    if (!ok || !std::isfinite(f)) f = 0;
  }
  return v;
}
static std::string pair(double a, double b) { return ("{" + QByteArray::number(a, 'g', 17) + ", " + QByteArray::number(b, 'g', 17) + "}").toStdString(); }

int palette(const Archive& a, const Value& c) {
  const Value& white = a.get(c, "NSWhite"); const Value* rgb = &a.get(c, "NSRGB"); if (rgb->null()) rgb = &a.get(c, "NSComponents");
  if (!white.null() || rgb->type != Value::Data) return 0;
  const auto v = numbers<3>(rgb->s);
  // The same order as swatch() in the UI, which has the final colours.
  static const double sw[][3] = {{210, 162, 76}, {121, 184, 154}, {109, 147, 184}, {216, 106, 74}, {185, 135, 176}, {169, 184, 90},
                                 {95, 179, 179}, {217, 140, 122}, {138, 130, 196}, {201, 191, 160}, {95, 122, 106}};
  auto hue = [](const double* c, double* o) {
    const double lo = std::min({c[0], c[1], c[2]}), hi = std::max({c[0], c[1], c[2]});
    if (!(hi - lo > 0.12 * hi)) return false;
    for (int k = 0; k < 3; ++k) o[k] = (c[k] - lo) / (hi - lo);
    return true;
  };
  double h[3], g[3], best = 1e9; int out = 0;
  if (!hue(v.data(), h)) return 0;
  for (int n = 0; n < 11; ++n) if (hue(sw[n], g)) {
    const double d = (h[0] - g[0]) * (h[0] - g[0]) + (h[1] - g[1]) * (h[1] - g[1]) + (h[2] - g[2]) * (h[2] - g[2]);
    if (d < best) { best = d; out = n + 1; }
  }
  return out;
}

Look attributedText(const Archive& a, const Value& v) {
  Look l; l.text = a.text(a.get(v, "NSString"));
  const Value* at = &a.get(v, "NSAttributes");             // one run: a dictionary; several: a list, the first decides
  if (a.cls(*at) != "NSDictionary" && a.cls(*at) != "NSMutableDictionary") { auto all = a.list(*at); if (all.empty()) return l; at = all[0]; }
  for (auto& [k, o] : a.entries(*at)) {
    if (k == "NSFont") l.fontSize = (int)std::clamp(a.get(*o, "NSSize").num(), 0., 1000.);
    if (k == "NSColor") l.color = palette(a, *o);
    if (k == "NSParagraphStyle") { const int n = a.get(*o, "NSAlignment").integer(); l.align = n == 1 ? 2 : n == 2 ? 1 : 0; }
  }
  return l;
}

// A picture the author put in the concert, as a file the UI can open. Pictures the file only names belong to the original program.
static std::string embedded(const std::string& d) {
  const bool jpg = d.starts_with("\xff\xd8\xff"), png = d.starts_with("\x89PNG");
  if ((!jpg && !png) || d.size() > (32u << 20)) return {};
  const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/openstage-images";
  const auto bytes = QByteArray::fromStdString(d);
  const QString f = dir + '/' + QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() + (jpg ? ".jpg" : ".png");
  if (QFileInfo(f).size() == bytes.size()) return f.toStdString();
  QDir().mkpath(dir); QSaveFile out(f);
  return out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size() && out.commit() ? f.toStdString() : std::string();
}

static std::string portName(const Archive& a, const Value& controller) {
  for (auto& [k, v] : a.entries(a.get(controller, "MIDIPort"))) if (k == "name") return a.text(*v);
  return {};
}
static Assignment hardware(const Archive& a, const Value& c, Context& cx) {
  Assignment h; const int id = a.get(c, "controllerID").integer(-256), type = a.get(c, "type").integer(), ch = a.get(c, "channelID").integer(-1);
  if (type == 64 || id == -255) h.type = Assignment::Note;
  else if (ch < 0 || id == -256) return h;                 // a place holder: nothing learned yet
  else if (id == -1 && a.get(c, "bits").integer() == 14) h.type = Assignment::PitchBend;
  else if (id >= 0 && id < 128) { h.type = Assignment::Cc; h.number = id; }
  else { cx.warn("Hardware assignments of an unknown kind were kept but do nothing here"); return h; }
  if (type == 6) h.mode = Assignment::RelativeTwos;
  h.channel = std::clamp(ch, 0, 16); h.device = portName(a, c);
  return h;
}

struct Shelf { double row = 0, tilt = 1; };
static std::map<std::string, Shelf> shelves(const Archive& a) {
  std::map<std::string, Shelf> out;
  for (auto* s : a.list(a.get(a.get(a.top("OnScreenObjects"), "ShelfManager"), "shelfSet")))
    out[a.text(a.get(*s, "uuidString"))] = {a.get(*s, "rowFloat").num(), std::max(0.05, std::cos(a.get(*s, "trueRotationAngle").num()))};
  return out;
}
static const Value& controllers(const Archive& a) { return a.get(a.top("HardwareSetup"), "controllerMapping"); }
static std::vector<const Value*> models(const Archive& a) {
  const Value& screen = a.top("OnScreenObjects");
  auto v = a.list(a.get(a.get(screen, "pluginGroups"), "backgroundObjectModelsSet")), w = a.list(a.get(screen, "PluginModels"));
  v.insert(v.end(), w.begin(), w.end()); return v;
}

static void read(const Archive& a, Layout& out, Context& cx) {
  auto [w, h] = numbers<2>(a.text(a.get(a.top("viewState"), "viewSize")));
  if (w < 100 || h < 100 || w > 20000 || h > 20000) { w = 1680; h = 1050; }
  out.width = (float)w; out.height = (float)h; const double px = w / kUnits; const double tall = h / px;
  std::map<std::string, const Value*> hw, looks, settings;
  for (auto& [k, v] : a.entries(controllers(a))) hw[k] = v;
  for (auto& [k, v] : a.entries(a.get(a.top("proxyEngineNode"), "uiPluginDataDict"))) looks[k] = v;
  for (auto& [k, v] : a.entries(a.get(a.top("HardwareSetup"), "globalSettings"))) settings[k] = v;
  std::map<std::string, const Value*> back; for (auto& [k, v] : a.entries(a.get(a.top("HardwareSetup"), "outputControllerAssignment"))) back[k] = v;
  for (auto* k : a.list(a.get(a.top("HardwareSetup"), "keyboardIdentities"))) cx.keyboards.push_back(a.text(*k));
  const auto rows = shelves(a); std::set<std::string> seen;
  for (auto* m : models(a)) {
    const std::string cls = a.text(a.get(*m, "controlClass")), uid = a.text(a.get(*m, "pluginIdentity"));
    const auto* t = std::find_if(std::begin(kClasses), std::end(kClasses), [&](auto& c) { return cls == c.cls; });
    if (t == std::end(kClasses)) { if (cls != "WsInvisibleScreenControlFactory") cx.warn("Screen controls of an unknown kind (" + cls.substr(0, 60) + ") were kept but are not shown"); continue; }
    if (uid.empty() || !seen.insert(uid).second) continue;
    ScreenControl c; c.uid = c.name = uid; c.type = t->type;
    if (auto i = hw.find(uid); i != hw.end()) {
      c.hw = hardware(a, *i->second, cx);
      if (c.type == ControlType::ModWheel && a.get(*i->second, "controllerID").integer() == -1) c.type = ControlType::PitchWheel;
    }
    if (c.type == ControlType::ModWheel && uid.find("Pitch") != std::string::npos) c.type = ControlType::PitchWheel;
    if (c.type == ControlType::Keyboard && c.hw.type == Assignment::None) c.hw.type = Assignment::Note;
    auto [x, y] = numbers<2>(a.text(a.get(*m, "RenderLocation"))); auto [cw, chh] = numbers<2>(a.text(a.get(*m, "UnitSize")));
    double top = tall - y - chh, high = chh;
    if (a.get(*m, "shelfRow").integer() != 0)              // on a tilted shelf, seen from the front
      if (auto r = rows.find(a.text(a.get(*m, "shelfUUID"))); r != rows.end()) { high = chh * r->second.tilt; top = tall - (r->second.row - y * r->second.tilt); }
    c.x = (float)(x * px); c.y = (float)(top * px); c.w = (float)(cw * px); c.h = (float)(high * px);
    if (a.get(*m, "showObjectName").truth()) c.label = a.text(a.get(*m, "objectName"));
    if (!a.get(*m, "showParameterName").null()) c.lines = a.get(*m, "showParameterName").truth() + a.get(*m, "showParameterValue").truth();
    if (!c.label.empty()) c.lines = std::max(c.lines, 1);
    if (c.type == ControlType::Keyboard) {
      c.keys = a.get(*m, "keyboardSize").integer(61); c.lowKey = a.get(*m, "startKey").integer(36); c.showLayers = a.get(*m, "enableLayerDisplay").truth(true);
      c.label = a.text(a.get(*m, "name"));
    }
    if (c.type == ControlType::Selector) c.items = a.get(*m, "itemsToDisplay").integer(8);
    if (c.type == ControlType::Waveform) c.hideRuler = a.get(*m, "hideRuler").truth();
    if (auto i = looks.find(uid); i != looks.end())
      for (auto& [k, v] : a.entries(a.get(*i->second, "storeDict"))) {
        if (k == "text") { const Look l = attributedText(a, *v); c.text = l.text; if (l.fontSize) c.fontSize = l.fontSize; if (l.align >= 0) c.align = l.align; if (l.color > 0) c.textColor = l.color; }
        else if (k == "customLabel" && !a.text(*v).empty()) c.label = a.text(*v);
        else if (k == "objectColor") c.color = palette(a, *v);
        else if (k == "image") c.image = embedded(v->type == Value::Data ? v->s : a.get(*v, "NS.data").s);
      }
    if (auto i = settings.find(uid); i != settings.end())
      for (auto& [k, v] : a.entries(*i->second)) if (k == "outputEnabled" && v->truth() && back.count(uid)) c.hw.feedbackPort = portName(a, *back[uid]);
    extra::clampAll(c); out.controls.push_back(std::move(c));
  }
}

static bool open(const Bytes& file, Archive& a) {
  Bytes plain; return (inflate(file, plain) ? a.load(plain) : a.load(file)) && a.top("HardwareSetup").type == Value::Dict && a.top("OnScreenObjects").type == Value::Dict;
}
bool decodeLayout(const Bytes& file, Layout& out, Context& cx) {
  Archive a; if (!open(file, a)) return false;
  out = {}; read(a, out, cx); out.raw = file; return true;
}

// ---- writing ----
static Value dict(Archive& a) { return a.add({{"NS.keys", Value::array()}, {"NS.objects", Value::array()}}, "NSMutableDictionary", {"NSDictionary", "NSObject"}); }
static void insert(Archive& a, int d, Value key, Value object) { auto& o = a.objects()[d]; o.at("NS.keys").items.push_back(std::move(key)); o.at("NS.objects").items.push_back(std::move(object)); }
static Value collection(Archive& a, const char* cls) { return a.add({{"NS.objects", Value::array()}}, cls, {"NSObject"}); }
static Value identity(Archive& a, const std::string& uid) { auto s = a.add(uid); return a.add({{"uuidString", s}, {"autogenerated", false}}, "WsPluginIdentity", {"WsIdentity", "NSObject"}); }

static Archive blank(const Layout& l) {
  Archive a; const char* bg = "5FB0CA7B-0000-4000-8000-000000000001";
  auto size = a.add(pair(l.width, l.height)), id = a.add(bg);
  auto hw = a.add({{"globalSettings", dict(a)}, {"controllerMapping", dict(a)}, {"keyboardIdentities", collection(a, "NSMutableArray")}, {"outputControllerAssignment", dict(a)}}, "WsHardwareSetup");
  auto view = a.add({{"viewSize", size}, {"smartControlsTheme", Value::uid(0)}, {"buildingBlockSize", 16.0}}, "WsViewState");
  auto back = a.add({{"rowFloat", 0.0}, {"uuidString", id}, {"trueRotationAngle", 0.0}}, "WsBackgroundShelf", {"WsShelf", "NSObject"});
  auto shelf = a.add({{"shelfSet", collection(a, "NSMutableSet")}, {"shelfObjects", dict(a)}, {"backingShelf", back}}, "WsShelfManager");
  auto groups = a.add({{"backgroundObjectModelsSet", collection(a, "NSMutableSet")}}, "WsPluginGroups");
  auto screen = a.add({{"PluginModels", collection(a, "NSMutableSet")}, {"pluginGroups", groups}, {"ShelfManager", shelf}, {"BackgroundImage", Value::uid(0)}}, "WsStandardWorkspace");
  auto node = a.add({{"name", Value::uid(0)}, {"customLayoutName", Value::uid(0)}, {"hasCustomLayout", false}, {"uiPluginDataDict", dict(a)}, {"parameterMappingMap", dict(a)},
                     {"hasTempo", false}, {"hasBankSelect", false}, {"bankSelectNumber", 0}, {"bankOffset", 0}, {"globalTranspose", 0}, {"defersPatchChange", false}}, "WsLayoutProxyEngine");
  auto build = a.add("4951.2");
  a.plist.at("$top") = {{"HardwareSetup", hw}, {"viewState", view}, {"proxyEngineNode", node}, {"OnScreenObjects", screen}, {"HardwareVersion", 12000}, {"BuildVersion", build}, {"identitySwitchTable", Value::uid(0)}};
  return a;
}

static void setHardware(Archive& a, int n, const Assignment& h, const Assignment& was) {
  const bool bend = h.type == Assignment::PitchBend, note = h.type == Assignment::Note;
  if (h.type != was.type || h.number != was.number) {
    if (h.type > Assignment::PitchBend) return;            // the file's code is unknown: openstage.json has it
    a.put(n, "controllerID", bend ? -1 : note ? -255 : h.type == Assignment::Cc ? h.number : -256);
    if (h.type != was.type) { a.put(n, "type", note ? 64 : 5); a.put(n, "bits", bend ? 14 : 7); a.put(n, "maxValue", bend ? 16383 : 127); a.put(n, "steps", bend ? 16384 : 128); }
  }
  if (h.channel != was.channel || h.type != was.type) a.put(n, "channelID", h.type == Assignment::None ? -1 : h.channel);
  if (h.device != was.device) {
    auto d = dict(a);
    if (!h.device.empty()) insert(a, (int)d.i, a.add("name"), a.add(h.device));
    insert(a, (int)d.i, a.add("uniqueIDType"), a.add(0)); insert(a, (int)d.i, a.add("uniqueID"), a.add(0));
    a.objects()[n].set("MIDIPort", d);
  }
}
static Value controller(Archive& a, const Assignment& h) {
  auto c = a.add({{"timeStamp", 0}, {"mb3", 0}, {"controllerTag", Value::uid(0)}, {"maxValue", 127}, {"isBaseplate", false}, {"channelID", -1}, {"type", 5}, {"minValue", 0},
                  {"value", 0}, {"MIDIPort", Value::uid(0)}, {"controllerID", -256}, {"bits", 7}, {"steps", 128}}, "WsMutableController", {"WsController", "NSObject"});
  Assignment none; none.device = "\1"; setHardware(a, (int)c.i, h, none); return c;
}

static void place(Archive& a, int n, const ScreenControl& c, const Layout& l, const std::map<std::string, Shelf>& rows) {
  const double px = l.width / kUnits, tall = l.height / px; double h = c.h / px, y = tall - c.y / px - h;
  const Value& m = a.objects()[n];
  if (a.get(m, "shelfRow").integer() != 0)
    if (auto r = rows.find(a.text(a.get(m, "shelfUUID"))); r != rows.end()) { h /= r->second.tilt; y = (r->second.row - (tall - c.y / px)) / r->second.tilt; }
  a.putRef(n, "RenderLocation", pair(c.x / px, y)); a.putRef(n, "UnitSize", pair(c.w / px, h));
}

static int objectIndex(const Archive& a, const Value& v) { return &v >= a.objects().data() && &v < a.objects().data() + a.objects().size() ? int(&v - a.objects().data()) : -1; }

Bytes encodeLayout(const Layout& l) {
  Archive a; Context cx; Layout was; const bool have = !l.raw.empty() && open(l.raw, a);
  if (have) read(a, was, cx); else { a = blank(l); was.width = l.width; was.height = l.height; }
  const Archive before = a;
  const auto rows = shelves(a); const bool resized = was.width != l.width || was.height != l.height;
  if (resized) a.putRef(objectIndex(a, a.top("viewState")), "viewSize", pair(l.width, l.height));
  std::map<std::string, const ScreenControl*> old, now;
  for (auto& c : was.controls) old[c.uid] = &c;
  for (auto& c : l.controls) now[c.uid] = &c;
  auto entry = [&](const Value& d, const std::string& uid) { for (auto& [k, v] : a.entries(d)) if (k == uid) return objectIndex(a, *v); return -1; };
  // gone
  auto drop = [&](const Value& set) {
    const int n = objectIndex(a, set); if (n < 0) return;
    const int list = a.index(a.objects()[n]["NS.objects"]); auto& refs = list < 0 ? a.objects()[n].at("NS.objects").items : a.objects()[list].items;
    std::erase_if(refs, [&](const Value& r) { const auto id = a.text(a.get(a.at(r), "pluginIdentity")); return old.count(id) && !now.count(id); });
  };
  drop(a.get(a.top("OnScreenObjects"), "PluginModels")); drop(a.get(a.get(a.top("OnScreenObjects"), "pluginGroups"), "backgroundObjectModelsSet"));
  // moved, renamed, assigned
  std::vector<std::pair<int, const ScreenControl*>> known;
  for (auto* m : models(a)) if (auto i = now.find(a.text(a.get(*m, "pluginIdentity"))); i != now.end()) known.emplace_back(objectIndex(a, *m), i->second);
  auto details = [&](int n, const ScreenControl& c, const ScreenControl& o) {
    const bool key = c.type == ControlType::Keyboard;
    if (c.label != o.label) { a.putRef(n, key ? "name" : "objectName", c.label); if (!key) a.put(n, "showObjectName", !c.label.empty()); }
    if (key && c.keys != o.keys) a.put(n, "keyboardSize", c.keys);
    if (key && c.lowKey != o.lowKey) a.put(n, "startKey", c.lowKey);
    if (key && c.showLayers != o.showLayers) a.put(n, "enableLayerDisplay", c.showLayers);
    if (c.type == ControlType::Selector && c.items != o.items) a.put(n, "itemsToDisplay", c.items);
    if (c.type == ControlType::Waveform && c.hideRuler != o.hideRuler) a.put(n, "hideRuler", c.hideRuler);
  };
  for (auto [n, c] : known) {
    const auto i = old.find(c->uid); if (n < 0 || i == old.end()) continue;
    const ScreenControl& o = *i->second; old.erase(i);
    if (resized || c->x != o.x || c->y != o.y || c->w != o.w || c->h != o.h) place(a, n, *c, l, rows);
    details(n, *c, o);
    if (enc(c->hw) != enc(o.hw)) {
      const int k = entry(controllers(a), c->uid), map = objectIndex(a, controllers(a));
      if (k >= 0) setHardware(a, k, c->hw, o.hw);
      else if (map >= 0) { auto key = a.objects()[n]["pluginIdentity"], v = controller(a, c->hw); insert(a, map, key, v); }
    }
    now.erase(c->uid);
  }
  // new
  for (auto& c : l.controls) {
    if (!now.count(c.uid) || c.uid.empty()) continue;
    const auto* t = std::find_if(std::begin(kClasses), std::end(kClasses), [&](auto& k) { return k.type == c.type; });
    if (t == std::end(kClasses)) continue;                 // no such control in the file: openstage.json has it whole
    auto id = identity(a, c.uid), cls = a.add(t->cls), name = a.add(c.name);
    Value m{{"controlClass", cls}, {"controlName", name}, {"pluginIdentity", id}, {"shelfRow", 0}, {"shelfUUID", a.get(a.get(a.top("OnScreenObjects"), "ShelfManager"), "backingShelf")["uuidString"]},
            {"RenderLocation", Value::uid(0)}, {"UnitSize", Value::uid(0)}};
    const char* kind = "WsPMixerModel";
    auto more = [&](std::initializer_list<std::pair<const char*, Value>> v) { for (auto& [k, x] : v) m.set(k, x); };
    if (c.type == ControlType::Background) { kind = "MAControlBackgroundModel"; more({{"objectColor", Value::uid(0)}, {"currentPageIndex", 0}, {"ConstrainedResize", false}, {"isOnPanel", true}}); }
    else if (c.type == ControlType::Text) { kind = "MAControlTextModel"; more({{"hideBackground", true}, {"shadowColorSRGB", Value::uid(0)}}); }
    else if (c.type == ControlType::Selector) { kind = "WsPSSModel"; more({{"displayPatchesAndSets", 0}, {"setJustification", 0}, {"songDisplayMode", 0}, {"itemsToDisplay", c.items}, {"patchJustification", 0}}); }
    else if (c.type == ControlType::Keyboard) { kind = "WsPKBModel"; more({{"enableLayerDisplay", c.showLayers}, {"startKey", c.lowKey}, {"keyboardSize", c.keys}, {"keyboardSensitivity", 64}, {"layerDisplayHeight", 3}, {"name", a.add(c.label)}}); }
    else if (c.type == ControlType::Waveform) { kind = "WsPLooperModel"; more({{"hideRuler", c.hideRuler}}); }
    else if (c.type == ControlType::Smart) kind = "WsPSmartControlPlaceholderModel";
    else more({{"labelLocationFloat", (double)t->label}, {"showChannelStripName", false}, {"showObjectName", !c.label.empty()}, {"textAlignment", 2}, {"combineParameterAndValue", false},
               {"showParameterValue", c.lines > 1}, {"objectName", a.add(c.label)}, {"showPluginName", false}, {"showParameterName", c.lines > 0}, {"invertDisplay", false}, {"showTextFrame", true}});
    auto ref = a.add(m, kind); place(a, (int)ref.i, c, l, rows);
    const Value& screen = a.top("OnScreenObjects");
    const int set = objectIndex(a, c.type == ControlType::Background ? a.get(a.get(screen, "pluginGroups"), "backgroundObjectModelsSet") : a.get(screen, "PluginModels"));
    if (set >= 0) a.objects()[set].at("NS.objects").items.push_back(ref);
    if (c.type == ControlType::Keyboard)
      if (const int k = objectIndex(a, a.get(a.top("HardwareSetup"), "keyboardIdentities")); k >= 0) a.objects()[k].at("NS.objects").items.push_back(id);
    if (c.hw.type != Assignment::None)
      if (const int map = objectIndex(a, controllers(a)); map >= 0) { auto v = controller(a, c.hw); insert(a, map, id, v); }
  }
  return have && a.plist == before.plist ? l.raw : deflate(a.save());
}

}  // namespace osg::format
