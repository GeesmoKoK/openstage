// One control's mappings: a keyed archive with a list of mapping objects.
#include "mapping.h"
#include <algorithm>
#include <cmath>
#include "extra.h"

namespace osg::format {
using namespace plist;
using extra::enc;

static constexpr double kFaderFull = 127.0 * 16777216;    // integer fader scale: 127 in the top byte
static const struct { int number; Action action; } kActions[] = {
  {0, Action::PrevPatch}, {1, Action::PatchName}, {2, Action::NextPatch}, {3, Action::PrevSet}, {4, Action::SetName}, {5, Action::NextSet}};

static bool isFader(const Mapping& m) { return m.param == StripParam::Volume || m.param == StripParam::SendLevel; }

static bool decode(const Archive& a, const Value& o, Mapping& m, Context& cx) {   // false = "no mapping", a place holder
  const std::string c = a.cls(o); auto num = [&](const char* k, double d) { return a.get(o, k).num(d); };
  if (c == "MANullParameterMapping") return false;
  const int p = a.get(o, "parameterIndex_1").integer(), slot = a.get(o, "slot").integer();
  if (auto i = cx.strips.find(a.get(o, "kGInstIDKey").integer(-1)); i != cx.strips.end()) m.strip = i->second;
  const bool midi = a.get(o, "isMIDIPlugIn").truth();
  auto slotOf = [&](int n) { return midi ? 100 + n : cx.numbers.count(m.strip + "#i") ? n - 1 : n; };
  if (c == "MABaseplateParameterMapping" && p == 7) m.param = StripParam::Volume;
  else if (c == "MABaseplateParameterMapping" && p == 11) m.param = StripParam::Expression;
  else if (c == "MABaseplateParameterMapping" && p >= 28 && p < 40 && !a.get(o, "isSendMuteMapping").truth()) { m.param = StripParam::SendLevel; m.index = p - 28; }
  else if (c == "WsLevelParameterMapping") m.param = StripParam::Volume;
  else if (c == "WsDirectToChannelMIDIParameterMapping") { m.param = StripParam::MidiCc; m.index = std::clamp(a.get(a.get(o, "controlEvent"), "controllerID").integer(p), 0, 127); }
  else if (c == "MAPlugInParameterMapping") { m.kind = Mapping::Plugin; m.slot = slotOf(slot); m.paramId = p; }
  else if (c == "MABypassParameterMapping") { m.kind = Mapping::Plugin; m.slot = slotOf(slot); m.paramId = kBypassParam; }
  else {
    m.kind = Mapping::DoAction; m.paramId = -1;
    if (c == "WsActionParameterMapping") {
      const int n = m.paramId = a.get(o, "actionIndex").integer(-1);
      for (auto& k : kActions) if (k.number == n) m.action = k.action;
      if (m.action == Action::None) cx.warn("Action number " + std::to_string(n) + " is not known; the mapping was kept but does nothing here");
    } else cx.warn("Mappings of the kind " + c.substr(0, 60) + (c == "MABaseplateParameterMapping" ? " " + std::to_string(p) : "") + " were kept but do nothing here");
  }
  if (m.kind == Mapping::Strip) {
    if (m.strip.empty()) cx.warn("Mappings to a channel strip that is not in the file were kept but do nothing");
    const double lo = num("rangeLow", -1), hi = num("rangeHigh", -1), full = isFader(m) ? kFaderFull : 127;
    if (c != "WsLevelParameterMapping" && lo >= 0 && lo <= full) m.min = float(lo / full);
    if (c != "WsLevelParameterMapping" && hi >= 0 && hi <= full) m.max = float(hi / full);
  } else if (m.kind == Mapping::Plugin && m.paramId != kBypassParam && (num("rangeLow", -1) != -1 || num("rangeHigh", -1) != -1))
    cx.warn("Mapping ranges in a plug-in's own units were kept but the full range is used here");
  if (a.get(o, "rangeIsFlipped").truth()) std::swap(m.min, m.max);
  for (auto* g : a.list(a.get(o, "scalingGraph"))) if (m.curve.size() < 128) m.curve.emplace_back((float)std::clamp(a.get(*g, "x").num(), 0., 1.), (float)a.get(*g, "y").num());
  std::stable_sort(m.curve.begin(), m.curve.end(), [](auto& x, auto& y) { return x.first < y.first; });
  if (m.curve == Curve{{0, 0}, {1, 1}}) m.curve.clear();
  m.hasSaved = a.get(o, "kHasSavedValueKey").truth(); m.saved = (float)num("kSavedValueDoubleKey", num("kSavedValueFloatKey", 0));
  m.useVelocity = a.get(o, "takeVelocity").truth();
  extra::clampAll(m); return true;
}

static Value listOf(Archive& a, std::vector<Value> v) { return a.add({{"NS.objects", Value::array(std::move(v))}}, "NSMutableArray", {"NSArray", "NSObject"}); }

std::vector<Mapping> decodeMappings(const Bytes& archive, Context& cx) {
  std::vector<Mapping> out; Archive a; if (!a.load(archive)) { cx.warn("Damaged mappings were kept but not read"); return out; }
  for (auto& ref : a.get(a.top("root"), "NS.objects").items) {
    if (out.size() >= 256) break;
    Mapping m; if (a.at(ref).type != Value::Dict || !decode(a, a.at(ref), m, cx)) continue;
    Archive one; auto r = one.import(a, ref); one.plist.at("$top").at("root") = listOf(one, {r}); m.raw = one.save();
    out.push_back(std::move(m));
  }
  return out;
}

static const char* className(const Mapping& m) {
  if (m.kind == Mapping::Plugin) return m.paramId == kBypassParam ? "MABypassParameterMapping" : "MAPlugInParameterMapping";
  if (m.kind == Mapping::Strip) switch (m.param) {
    case StripParam::Volume: case StripParam::Expression: case StripParam::SendLevel: return "MABaseplateParameterMapping";
    case StripParam::MidiCc: return "WsDirectToChannelMIDIParameterMapping"; default: return nullptr;   // numbers not seen in any file
  }
  if (m.kind == Mapping::DoAction) for (auto& k : kActions) if (k.action == m.action) return "WsActionParameterMapping";
  return nullptr;
}

static Value controlEvent(Archive& a, int id) {
  return a.add({{"timeStamp", 0}, {"mb3", 0}, {"controllerTag", Value::uid(0)}, {"maxValue", 127}, {"isBaseplate", false}, {"channelID", id < 0 ? 0 : 1}, {"type", 5}, {"minValue", 0},
                {"value", 0}, {"MIDIPort", Value::uid(0)}, {"controllerID", id}, {"bits", 7}, {"steps", 128}}, "WsMutableController", {"WsController", "NSObject"});
}
static Value common(Archive& a) {                         // the fields every mapping in the samples has
  return {{"rangeLow", -1}, {"rangeHigh", -1}, {"rangeIsFlipped", false}, {"takeVelocity", false}, {"momentaryType", false}, {"kHasSavedValueKey", false}, {"kSavedValueDoubleKey", 0.0},
          {"kSavedValueFloatKey", 0.0}, {"kDiscreteStepsKey", false}, {"kGInstIDKey", 0}, {"kRangeMappingModeKey", 0}, {"kFilterMappingKey", false}, {"kDisplayIndexKey", 0},
          {"kDisplayParameterValueAsPercentageKey", false}, {"kIsNewSavedValueKey", true}, {"kMappingCreatedFromSmartMapKey", false}, {"wasAutoset", false},
          {"inputControlEvent", controlEvent(a, -256)}};
}

Bytes encodeMappings(const std::vector<Mapping>& all, Context& cx) {
  Archive a; std::vector<Value> out;
  for (auto& m : all) {
    Mapping was; Archive old; Value ref; int n = -1;
    if (!m.raw.empty() && old.load(m.raw))
      if (auto& l = old.get(old.top("root"), "NS.objects").items; !l.empty() && decode(old, old.at(l[0]), was, cx)) ref = l[0];
    const char* cls = className(m);
    if (!ref.null()) {
      const std::string had = old.cls(old.at(ref));
      if (enc(was) == enc(m)) { out.push_back(a.import(old, ref)); continue; }
      if (had == "WsLevelParameterMapping" && m.kind == Mapping::Strip && m.param == StripParam::Volume) cls = "WsLevelParameterMapping";
      if (cls && had == cls) { out.push_back(a.import(old, ref)); n = (int)out.back().i; }
    }
    if (!cls) continue;                                    // only openstage.json can hold it
    if (n < 0) {
      was = {}; was.strip = "\1"; was.kind = m.kind;
      Value v = common(a); v.set("parameterIndex_1", 0); out.push_back(a.add(std::move(v), cls, {"MAParameterMapping", "MAMapping", "NSObject"}));
      n = (int)out.back().i;
    }
    auto number = [&](const std::string& k) { auto i = cx.numbers.find(k); return i == cx.numbers.end() ? -1 : i->second; };
    if (m.strip != was.strip) {
      a.put(n, "kGInstIDKey", number(m.strip));
      if (const int type = number(m.strip + "#t"); type >= 0) a.objects()[n].set("channelID", a.add({{"aliasIndex", 0}, {"type", type}, {"index", number(m.strip + "#n")}}, "MAChannelID"));
    }
    const int slot = m.slot >= 100 ? m.slot - 100 : cx.numbers.count(m.strip + "#i") ? m.slot + 1 : m.slot;
    if (m.kind == Mapping::Plugin) {
      a.put(n, "slot", slot); a.put(n, "isMIDIPlugIn", m.slot >= 100); a.put(n, "parameterIndex_1", m.paramId == kBypassParam ? 56 + slot : m.paramId);
    } else if (m.kind == Mapping::DoAction) { for (auto& k : kActions) if (k.action == m.action) a.put(n, "actionIndex", k.number); }
    else if (m.param == StripParam::MidiCc) {
      a.put(n, "parameterIndex_1", 1);
      if (const int e = a.index(a.objects()[n]["controlEvent"]); e >= 0) a.put(e, "controllerID", m.index); else a.objects()[n].set("controlEvent", controlEvent(a, m.index));
    } else if (!(cls == std::string("WsLevelParameterMapping"))) a.put(n, "parameterIndex_1", m.param == StripParam::Volume ? 7 : m.param == StripParam::Expression ? 11 : 28 + m.index);
    const bool flip = m.min > m.max;
    if (flip != (was.min > was.max)) a.put(n, "rangeIsFlipped", flip);
    if (m.kind == Mapping::Strip && (m.min != was.min || m.max != was.max)) {
      const double full = isFader(m) ? kFaderFull : 127; const float lo = std::min(m.min, m.max), hi = std::max(m.min, m.max);
      a.put(n, "rangeLow", lo == 0 ? -1.0 : lo * full); a.put(n, "rangeHigh", hi == 1 ? -1.0 : hi * full);
    }
    if (m.curve != was.curve) {
      std::vector<Value> v;
      for (auto [x, y] : m.curve) v.push_back(a.add({{"isStep", false}, {"x", (double)x}, {"y", (double)y}, {"cpx", 0.0}, {"isCurve", false}, {"cpy", 0.0}}, "MAGraphPoint"));
      a.objects()[n].set("scalingGraph", listOf(a, v));
    }
    if (m.useVelocity != was.useVelocity) a.put(n, "takeVelocity", m.useVelocity);
    if (m.hasSaved != was.hasSaved) a.put(n, "kHasSavedValueKey", m.hasSaved);
    if (m.saved != was.saved) { a.put(n, "kSavedValueDoubleKey", (double)m.saved); a.put(n, "kSavedValueFloatKey", (double)m.saved); }
  }
  if (out.empty()) out.push_back(a.add(common(a), "MANullParameterMapping", {"MAParameterMapping", "MAMapping", "NSObject"}));
  a.plist.at("$top").at("root") = listOf(a, out);
  return a.save();
}

}  // namespace osg::format
