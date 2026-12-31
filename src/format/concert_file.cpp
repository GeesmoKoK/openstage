// Concert and patch bundles: folders of property lists. What the samples prove is read and written; the rest stays as it was.
#include "concert_file.h"
#include "sonora/dsp_api.h"
#include <cerrno>
#include <iterator>
#include <QFile>
#include <QString>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include "cst.h"
#include "extra.h"
#include "mapping.h"
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;
namespace osg {
using namespace format;
using plist::Archive;
using plist::Value;
using extra::enc;
using extra::json;

static constexpr const char *kRoot = "Concert.patch", *kData = "data.plist", *kLayoutDir = "workspace.layout", *kLayoutFile = "setupZ.layout", *kExtra = "openstage.json", *kMedia = "Media";
static constexpr size_t kMostFile = 256u << 20, kMostTotal = size_t(1) << 30;

static bool fail(std::string* error, const std::string& what) { if (error) *error = what; return false; }

// ---- files ----
static bool safeName(const std::string& n) {              // one path component
  if (n.empty() || n.size() > 255 || n == "." || n == ".." || n.find_first_of(std::string("/\\\0", 3)) != std::string::npos) return false;
  const fs::path p(n); return !p.has_root_path() && p.has_filename();
}
static bool plain(const fs::path& p, fs::file_type t) { std::error_code e; return fs::symlink_status(p, e).type() == t; }
static fs::path inside(const fs::path& dir, const std::string& relative) {   // empty when it could lead out of dir
  fs::path at = dir; size_t from = 0; int depth = 0;
  while (from <= relative.size()) {
    const size_t to = std::min(relative.find('/', from), relative.size()); const std::string n = relative.substr(from, to - from);
    if (!safeName(n) || ++depth > 8) return {};
    at /= n; if (plain(at, fs::file_type::symlink)) return {};
    from = to + 1;
  }
  return at;
}
static bool slurp(const fs::path& p, Bytes& out, size_t* total, std::string* error) {
  std::error_code e; const std::string name = p.filename().string();
  if (!plain(p, fs::file_type::regular)) return fail(error, name + " is missing or is not a plain file");
  const auto n = fs::file_size(p, e);
  if (e || n > kMostFile || (total && (*total += n) > kMostTotal)) return fail(error, name + " is too large");
  std::ifstream f(p, std::ios::binary); out.resize(n);
  if (!f.read((char*)out.data(), (std::streamsize)n) && n) return fail(error, "cannot read " + name);
  return true;
}
static bool spill(const fs::path& p, const void* d, size_t n, std::string* error) {
  QFile f(QString::fromStdString(p.string()));
  if (!f.open(QIODevice::WriteOnly) || f.write((const char*)d, (qint64)n) != (qint64)n || !f.flush()) return fail(error, "cannot write " + p.string() + ": " + f.errorString().toStdString());
#ifdef _WIN32
  const bool lost = _commit(f.handle()) != 0;
#else
  const bool lost = fsync(f.handle()) != 0 && (errno == EIO || errno == ENOSPC || errno == EDQUOT);   // others: this file system cannot
#endif
  if (lost) return fail(error, "cannot write " + p.string());   // the old version goes away right after the swap
  return true;
}
static bool spill(const fs::path& p, const Bytes& b, std::string* error) { return spill(p, b.data(), b.size(), error); }
static fs::path locate(const fs::path& dir, const std::string& name) {   // macOS stores decomposed letters, archives may not
  if (std::error_code e; fs::exists(fs::symlink_status(dir / name, e))) return dir / name;
  const auto key = QString::fromStdString(name).normalized(QString::NormalizationForm_C); std::error_code e;
  for (auto& f : fs::directory_iterator(dir, e)) if (QString::fromStdString(f.path().filename().string()).normalized(QString::NormalizationForm_C) == key) return f.path();
  return dir / name;
}
static std::string fold(const std::string& s) { return QString::fromStdString(s).normalized(QString::NormalizationForm_C).toCaseFolded().toStdString(); }
static std::string fileName(const std::string& name, const char* ext, std::set<std::string>& taken) {
  std::string s; for (char c : name) s += (uint8_t)c < 32 || std::string_view("/\\:*?\"<>|").find(c) != std::string_view::npos ? '-' : c;
  while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
  if (s.empty() || s[0] == '.') s.insert(0, "Untitled");
  if (s.size() > 180) { s.resize(180); while (!s.empty() && ((uint8_t)s.back() & 0xc0) == 0x80) s.pop_back(); if (!s.empty() && (uint8_t)s.back() >= 0xc0) s.pop_back(); }
  std::string out = s + ext; for (int n = 2; !taken.insert(fold(out)).second; ++n) out = s + " " + std::to_string(n) + ext;
  return out;
}

// ---- strips ----
static constexpr double kFader = 16777216;                // the integer volume holds 0..127 in its top byte
static float faderGain(double position) { return float(position * position / (kUnity * kUnity)); }   // position 0..1

static void decodeStrip(const Value& c, const Cst* cst, Strip& s, Context& cx) {
  auto yes = [&](const char* k, bool d = false) { return c[k].truth(d); };
  auto num = [&](const char* k, int d = 0) { return c[k].integer(d); };
  s.uid = c["UUID"].s; s.name = c["Channel_name"].s; s.file = c["Filename"].s; s.instId = num("Channel_instID");
  s.gain = faderGain(std::clamp(c["volume"].num(90 * kFader), 0., 127 * kFader) / kFader / 127); s.pan = (float)c["Channel_pan"].num();
  s.mute = yes("Channel_isMuted"); s.solo = yes("Channel_isSolo");
  const bool bus = yes("Channel_inputIsBus");
  s.type = c.find("Channel_MIDIOutputPort") ? StripType::External : StripType::Instrument;
  if (!cst) s.type = s.type == StripType::External ? s.type : bus ? StripType::Aux : num("Channel_inputIndex_1", -1) >= 0 ? StripType::Audio : StripType::Instrument;
  else { Known k; decodeCst(*cst, s, k, cx); if (k.uid != s.uid) cx.warn("Channel strip files that belong to another strip were read as they are"); }
  if (yes("Channel_isMetronome")) s.type = StripType::Metronome;
  s.input = std::max(-1, num("Channel_inputIndex_1", -1)) + (bus ? 1 : 0); s.inputStereo = yes("Channel_inputIsStereo", true);
  s.outputIsBus = yes("Channel_outputIsBus"); s.output = std::max(-1, num("Channel_outputIndex")) + (s.outputIsBus ? 1 : 0); s.outputStereo = yes("Channel_outputIsStereo", true);
  s.feedbackProtection = yes("Channel_isFeedbackProtectionEnabled", true);
  for (auto& v : c["Channel_sends"].items) {
    if (s.sends.size() >= 64) break;
    Send d;
    if (v.find("sendOutputIndex")) {
      d.bus = v["sendOutputIndex"].integer() + 1; d.level = faderGain(std::clamp(v["sendVolume"].num(), 0., 1.)); d.mute = v["sendIsMuted"].truth();
      if (v["sendMode"].integer(1) != 1) cx.warn("Send modes that are not understood were kept and read as post pan");
    }
    s.sends.push_back(d);
  }
  s.filterBend = yes("Channel_filterPitchBend"); s.filterMod = yes("Channel_filterModulation"); s.filterSustain = yes("Channel_filterSustainPedal");
  s.filterExpression = yes("Channel_filterExpression"); s.filterTouch = yes("Channel_filterAftertouch"); s.ignoreTuning = yes("Channel_filterHermodeTuning"); s.filterSysEx = yes("Channel_filterSysEx", true);
  Curve graph; Archive a;
  if (const Value& g = c["Channel_transformGraphControlPoints"]; g.type == Value::Data && a.load(g.bytes()))
    for (auto* p : a.list(a.top("root"))) if (graph.size() < 128) graph.emplace_back((float)a.get(*p, "x").num(), (float)a.get(*p, "y").num());
  if (graph == Curve{{0, 0}, {1, 1}}) graph.clear();
  if (const int in = num("Channel_controllerTransformIn", -9), out = num("Channel_controllerTransformOut", -9); in >= -2 && out >= -2 && (in != out || !graph.empty())) s.transforms.push_back({in, out, false, graph});
  for (auto& t : c["MIDITransform"]["transforms"].items)   // {in: n} alone changes nothing; in = -7 is in every strip and its meaning is unknown
    if (const int in = t["in"].integer(-9); in >= 0 && t["filter"].truth()) s.transforms.push_back({in, in, true, {}});
  if (const Value& v = c["color"]; v.type == Value::Data && a.load(v.bytes())) s.color = palette(a, a.top("root"));
  if (s.type == StripType::External) {
    s.midiOut = c["Channel_MIDIOutputPort"]["name"].s; s.midiOutChannel = num("Channel_MIDIOutputChannel", 1);
    if (yes("shouldSendProgramChange")) s.program = num("programChangeNumber");
    if (yes("shouldSendBankChange")) { s.bankMsb = num("bankChangeMSB"); s.bankLsb = num("bankChangeLSB"); }
  }
  extra::clampAll(s); s.rawPlist = plist::write(c); if (cst) s.rawCst = cst->save();
}

static Value blankChannel(const Strip& s) {
  Archive a; std::string rgb("0.35 0.35 0.35"); rgb += '\0'; Value d; d.type = Value::Data; d.s = rgb;
  auto color = a.add({{"NSRGB", d}, {"NSColorSpace", 1}}, "NSColor"); a.plist.at("$top").at("root") = color;
  Value empty; empty.type = Value::Dict;
  Value c{{"UUID", ""}, {"Filename", ""}, {"Channel_name", ""}, {"Custom_name", true}, {"Channel_instID", 0}, {"volume", int(90 * kFader)}, {"Channel_pan", 0.0}, {"Channel_isMuted", false}, {"Channel_isSolo", false},
          {"Channel_inputIndex_1", -1}, {"Channel_inputIsBus", false}, {"Channel_outputIndex", 0}, {"Channel_outputIsBus", false}, {"Channel_outputIsStereo", true}, {"Channel_sends", Value::array({empty})},
          {"Channel_expressionValue", 127}, {"Channel_seqColorIndex", 9}, {"Channel_chaStrCategory", ""}, {"Channel_userDidModifySmartControls", false}, {"Root", false}, {"color", Value::data(a.save())}};
  if (s.type == StripType::Instrument || s.type == StripType::External) {
    for (auto* k : {"PitchBend", "Modulation", "SustainPedal", "Expression", "Aftertouch", "HermodeTuning"}) c.set(std::string("Channel_filter") + k, false);
    c.set("MIDITransform", {{"hermode", false}, {"transforms", Value::array({{{"filter", true}, {"in", -7}}})}});
  }
  if (s.type == StripType::External) { c.set("Channel_MIDIOutputPort", {{"uniqueIDType", 0}, {"uniqueID", -1}}); c.set("Channel_MIDIOutputChannel", 1); c.set("shouldSendProgramChange", false); c.set("shouldSendBankChange", false); }
  if (s.type == StripType::Audio) c.set("Channel_isFeedbackProtectionEnabled", true);
  if (s.type == StripType::Metronome) c.set("Channel_isMetronome", true);
  return c;
}

// Changes only the fields whose meaning differs between the file and the model.
static void encodeStrip(const Strip& s, int number, const std::string& file, Value& c, Bytes& cstFile, const Context& base) {
  Context cx; cx.keyboards = base.keyboards; Cst cst; Strip was; const bool hasCst = cst.load(s.rawCst);
  if (s.rawPlist.empty() || !plist::parse(s.rawPlist, c) || c.type != Value::Dict) c = blankChannel(s);
  if (!hasCst && s.rawCst.empty()) cst = blankCst(s, number / 4 % 256);
  const bool usable = hasCst || s.rawCst.empty();
  decodeStrip(c, usable ? &cst : nullptr, was, cx);
  const json a = enc(was), b = enc(s); auto changed = [&](const char* k) { return a[k] != b[k]; };
  auto flag = [&](const char* field, const char* key, bool v) { if (changed(field)) c.set(key, v); };
  if (was.uid != s.uid) c.set("UUID", s.uid);
  if (was.instId != number) c.set("Channel_instID", number);
  if (was.name != s.name) { c.set("Channel_name", s.name); c.set("Custom_name", true); }
  if (was.file != file) c.set("Filename", file);
  if (changed("gain")) c.set("volume", std::min(std::sqrt((double)s.gain) * 90, 127.) * kFader);
  if (changed("pan")) c.set("Channel_pan", (double)s.pan);
  flag("mute", "Channel_isMuted", s.mute); flag("solo", "Channel_isSolo", s.solo);
  if (changed("input")) { const bool bus = c["Channel_inputIsBus"].truth() || s.type == StripType::Aux; c.set("Channel_inputIsBus", bus); c.set("Channel_inputIndex_1", s.input - bus); }
  flag("inputStereo", "Channel_inputIsStereo", s.inputStereo);
  if (changed("output") || changed("outputIsBus")) { c.set("Channel_outputIsBus", s.outputIsBus); c.set("Channel_outputIndex", s.output - s.outputIsBus); }
  flag("outputStereo", "Channel_outputIsStereo", s.outputStereo); flag("feedbackProtection", "Channel_isFeedbackProtectionEnabled", s.feedbackProtection);
  if (changed("sends")) {
    Value list = Value::array();
    for (size_t n = 0; n < s.sends.size(); ++n) {
      const Send& d = s.sends[n]; Value v; v.type = Value::Dict;
      if (n < was.sends.size() && enc(was.sends[n]) == enc(d)) v = c["Channel_sends"].items[n];
      else if (d.bus > 0) {
        if (n < was.sends.size() && was.sends[n].bus > 0) v = c["Channel_sends"].items[n]; else v = {{"auxTag", 0}, {"sendIsMuted", false}, {"sendMode", 1}, {"sendOutputIndex", 0}, {"sendVolume", 0.0}};
        v.set("sendOutputIndex", d.bus - 1); v.set("sendIsMuted", d.mute); v.set("sendVolume", std::min(std::sqrt((double)d.level) * kUnity, 1.));
      }
      list.items.push_back(std::move(v));
    }
    c.at("Channel_sends") = std::move(list);
  }
  flag("filterBend", "Channel_filterPitchBend", s.filterBend); flag("filterMod", "Channel_filterModulation", s.filterMod); flag("filterSustain", "Channel_filterSustainPedal", s.filterSustain);
  flag("filterExpression", "Channel_filterExpression", s.filterExpression); flag("filterTouch", "Channel_filterAftertouch", s.filterTouch); flag("ignoreTuning", "Channel_filterHermodeTuning", s.ignoreTuning); flag("filterSysEx", "Channel_filterSysEx", s.filterSysEx);
  if (s.type == StripType::External) {
    if (changed("midiOut")) { Value& p = c.at("Channel_MIDIOutputPort"); p = {{"uniqueIDType", 0}, {"uniqueID", 0}}; if (!s.midiOut.empty()) p.set("name", s.midiOut); }
    if (changed("midiOutChannel")) c.set("Channel_MIDIOutputChannel", s.midiOutChannel);
    if (changed("program")) { c.set("shouldSendProgramChange", s.program >= 0); if (s.program >= 0) c.set("programChangeNumber", s.program); }
    if (changed("bankMsb") || changed("bankLsb")) { c.set("shouldSendBankChange", s.bankMsb >= 0 || s.bankLsb >= 0); c.set("bankChangeMSB", std::max(0, s.bankMsb)); c.set("bankChangeLSB", std::max(0, s.bankLsb)); }
  }
  if (!usable) { cstFile = s.rawCst; return; }
  encodeCst(cst, s, was); cstFile = cst.save();
}

// ---- nodes ----
static std::string controlName(const std::string& key) { const auto at = key.find("IDENTITY:"); return at == std::string::npos ? std::string() : key.substr(at + 9); }
static std::string controlKey(const std::string& uid) { return "\1IDENTITY:" + uid; }

static void decodeNode(const Value& top, Node& n) {        // everything but strips, children and mappings
  const Value &p = top["patch"], &e = p["engineNode"];
  n.name = e["name"].s; n.skip = e["disabled"].truth(); n.expanded = p["expanded"].truth(true); n.transpose = e["globalTranspose"].integer();
  n.tempo = e["tempo"].num(120); n.hasTempo = e["hasTempo"].truth(); n.hasSignature = e["hasTimeSignature"].truth();
  n.sigNum = e["TimeSignatureNumerator"].integer(4); n.sigDen = 1 << std::clamp(e["TimeSignatureDenominator"].integer(2), 0, 6);
  const Value& t = e["tuning"]; const int mode = t["tuningMode"].integer(-1);
  n.hasTuning = mode >= 0; n.tuningMode = std::max(0, mode); n.rootKey = t["userRootKey"].integer();
  for (int k = 0; k < 12; ++k) n.tuning[k] = (float)t["user" + std::to_string(k)].num();
  n.hasProgram = e["hasProgramChange"].truth(); n.program = e["patchChangeNum"].integer(); n.hasBank = e["hasBankSelect"].truth(); n.bank = e["bankSelectNumber"].integer();
  n.defer = e["defersPatchChange"].truth(); n.instantSilence = e["instantlyKillsPatches"].truth();
  if (n.kind == Node::Concert) n.hasTempo = n.hasSignature = n.hasTuning = true;
  const Value& looks = e["uiPluginDataDict"];
  for (size_t k = 0; k < looks.keys.size(); ++k) {
    const std::string uid = controlName(looks.keys[k]); const Value& v = looks.items[k]; if (uid.empty()) continue;
    Attributes o; bool any = false; Archive a;
    for (size_t f = 0; f < v["storeDict"].keys.size(); ++f) {
      const std::string& key = v["storeDict"].keys[f]; const Value& x = v["storeDict"].items[f];
      if (key == "customLabel" && x.type == Value::String) { o.label = x.s; any = true; }
      else if (key == "text" && x.type == Value::Data && a.load(x.bytes())) { o.text = attributedText(a, a.top("root")).text; any = true; }
      else if (key == "objectColor" && x.type == Value::Data && a.load(x.bytes())) { o.color = palette(a, a.top("root")); any = true; }
    }
    for (auto& f : v["containsDictionary"].items) o.overrides |= f.truth();
    if (any) n.attributes[uid] = o;
  }
}
static void nameFrom(Node& n, const std::string& folder) { if (n.name.empty()) n.name = fs::path(folder).stem().string(); }   // files leave out a name that is the folder's
static void decodeAllMappings(const Value& top, Node& n, Context& cx) {
  const Value& store = top["patch"]["engineNode"]["parameterMappingMap"]["storeDict"];
  for (size_t k = 0; k < store.keys.size(); ++k)
    if (const std::string uid = controlName(store.keys[k]); !uid.empty() && store.items[k].type == Value::Data) n.mappings[uid] = decodeMappings(store.items[k].bytes(), cx);
}

static const char* kClicks[] = {"Bar", "Group", "Beat", "Div"};
static void decodeDoc(const Value& file, const Value& node, ConcertDoc& d) {
  const Value& e = node["patch"]["engineNode"]; auto& m = d.metronome;
  d.panLaw = file["Document_panLaw"].integer(); d.passUnmapped = file["Document_passThroughUnmappedControlEvents"].truth(true); d.sendUnusedPrograms = file["Document_sendThruProgramChanges"].truth(true);
  d.programChannel = e["programChangeChannel"].integer(); d.programDevice = e["programChangePort"]["name"].s; m.divisionValue = e["Metronome_Division"].integer(m.divisionValue);
  bool* on[] = {&m.bar, &m.group, &m.beat, &m.division}; int *note[] = {&m.barNote, &m.groupNote, &m.beatNote, &m.divNote}, *vel[] = {&m.barVel, &m.groupVel, &m.beatVel, &m.divVel};
  for (int k = 0; k < 4; ++k) {
    const std::string p = std::string("Metronome_") + kClicks[k];
    *on[k] = e[p + "Enabled"].truth(*on[k]); *note[k] = e[p + "Note"].integer(*note[k]); *vel[k] = e[p + "Velocity"].integer(*vel[k]);
  }
}

static Value blankNode(const Node& n) {
  Value none; none.type = Value::Dict; const bool patch = n.kind == Node::Patch;
  Value tuning{{"tuningMode", n.kind == Node::Concert ? 0 : -1}, {"userRootKey", 0}, {"presetRootKey", 0}, {"hermodeType", 18}, {"hermodeDepth", 100}, {"userStretchLower", 0.0}, {"userStretchUpper", 0.0}};
  for (int k = 0; k < 12; ++k) tuning.set("user" + std::to_string(k), 0.0);
  Value e{{"name", ""}, {"disabled", false}, {"hasTempo", n.kind == Node::Concert}, {"tempo", 120.0}, {"hasTimeSignature", n.kind == Node::Concert}, {"TimeSignatureNumerator", 4}, {"TimeSignatureDenominator", 2}, {"globalTranspose", 0},
          {"hasProgramChange", false}, {"patchChangeNum", 0}, {"hasBankSelect", false}, {"bankSelectNumber", 0}, {"bankOffset", 0}, {"defersPatchChange", false}, {"instantlyKillsPatches", false}, {"hasCustomLayout", false},
          {"hasFolderColor", false}, {"imageNameForSetFolder", "icon_patchlist_set"}, {"smartControlsTabIndex", 0}, {"tuning", tuning}, {"uiPluginDataDict", none},
          {"parameterMappingMap", {{"storeDict", none}, {"overrideDict", none}, {"containsDictionary", none}}}};
  Value top{{"channels", Value::array()}, {"VersionPatches", 40014},
            {"patch", {{"LocalBusses", Value::array()}, {"engineNode", e}, {"expanded", true}, {"iconID", n.kind == Node::Concert ? 4098 : patch ? 4102 : 4505}, {"patchMappings", none}, {"selected", false}, {"virtualMappings", none}}}};
  if (!patch) top.set("nodes", Value::array());
  return top;
}

struct Writer {
  Context cx; std::map<const Strip*, int> number; std::map<const Node*, std::string> dirs; std::string *error, title;
  std::vector<std::pair<const Node*, fs::path>> placed;

  void collect(const Node& n) {
    for (auto& s : n.strips) if (s->instId > 0 && cx.strips.emplace(s->instId, s->uid).second) number[s.get()] = s->instId;
    for (auto& c : n.children) collect(*c);
  }
  void complete(const Node& n) {                           // new and pasted strips get the next free number
    for (auto& s : n.strips) {
      int& id = number[s.get()];
      if (!id) { id = cx.strips.empty() ? 100 : cx.strips.rbegin()->first / 4 * 4 + 4; cx.strips[id] = s->uid; }
      cx.numbers[s->uid] = id;
      Cst c; const int kind = c.load(s->rawCst) ? c.kind() : 0;
      const int type = s->type == StripType::Audio ? 0 : s->type == StripType::Output ? 6 : s->type == StripType::Aux ? 8 : s->type == StripType::Instrument || s->type == StripType::External ? 2 : -1;
      if (type >= 0) { cx.numbers[s->uid + "#t"] = type; cx.numbers[s->uid + "#n"] = kind ? c.number() : id / 4 % 256; }
      if (kind ? kind == 0x43 : type != 0 && type != 6 && type != 8 && s->type != StripType::Master) cx.numbers[s->uid + "#i"] = 1;
    }
    for (auto& c : n.children) complete(*c);
  }

  bool node(const Node& n, const fs::path& at, const ConcertDoc* doc) {
    std::error_code ec; if (!fs::create_directories(at, ec) && ec) return fail(error, "cannot create " + at.string());
    placed.emplace_back(&n, at);
    Value top; if (n.rawPlist.empty() || !plist::parse(n.rawPlist, top) || top["patch"]["engineNode"].type != Value::Dict) top = blankNode(n);
    const Value before = top; Node was; was.kind = n.kind; decodeNode(top, was); nameFrom(was, n.kind == Node::Concert ? title : n.dir); extra::clampAll(was); decodeAllMappings(top, was, cx);
    std::set<std::string> taken{"data.plist", kExtra, kLayoutDir};
    auto keep = [&](const std::string& name, const std::string& title, const char* ext) {   // the name it had, when that is still free
      return safeName(name) && name.size() > std::string_view(ext).size() && name.ends_with(ext) && taken.insert(fold(name)).second ? name : fileName(title, ext, taken);
    };
    Value channels = Value::array();
    for (auto& s : n.strips) {
      Value c; Bytes cst; const std::string file = keep(s->file, s->name, ".cst");
      encodeStrip(*s, number[s.get()], file, c, cst, cx);
      if (!cst.empty() && !spill(at / file, cst, error)) return false;
      channels.items.push_back(std::move(c));
    }
    if (!(top["channels"] == channels) && !(channels.items.empty() && top["channels"].null())) top.at("channels") = std::move(channels);
    if (n.kind != Node::Patch || top.find("nodes")) {
      Value names = Value::array(); for (auto& c : n.children) names.items.emplace_back(dirs[c.get()] = keep(c->dir, c->name, ".patch"));
      if (!(top["nodes"] == names)) top.at("nodes") = std::move(names);
    }
    const json a = enc(was), b = enc(n); auto changed = [&](const char* k) { return a[k] != b[k]; };
    { Value& p = top.at("patch"); if (changed("expanded")) p.set("expanded", n.expanded); }
    Value& e = top.at("patch").at("engineNode"); auto set = [&](const char* field, const char* key, Value v) { if (changed(field)) e.set(key, std::move(v)); };
    set("name", "name", n.name); set("skip", "disabled", n.skip); set("transpose", "globalTranspose", n.transpose); set("tempo", "tempo", n.tempo);
    set("sigNum", "TimeSignatureNumerator", n.sigNum); if ((n.sigDen & (n.sigDen - 1)) == 0 && n.sigDen > 0) set("sigDen", "TimeSignatureDenominator", (int)std::lround(std::log2(n.sigDen)));
    set("hasProgram", "hasProgramChange", n.hasProgram); set("program", "patchChangeNum", n.program); set("hasBank", "hasBankSelect", n.hasBank); set("bank", "bankSelectNumber", n.bank);
    set("defer", "defersPatchChange", n.defer); set("instantSilence", "instantlyKillsPatches", n.instantSilence);
    if (n.kind != Node::Concert) {
      set("hasTempo", "hasTempo", n.hasTempo); set("hasSignature", "hasTimeSignature", n.hasSignature);
      if (changed("hasTuning")) e.at("tuning").set("tuningMode", n.hasTuning ? 0 : -1);
    }
    if (changed("rootKey")) e.at("tuning").set("userRootKey", n.rootKey);
    if (changed("tuning")) for (int k = 0; k < 12; ++k) if (n.tuning[k] != was.tuning[k]) e.at("tuning").set("user" + std::to_string(k), (double)n.tuning[k]);
    for (auto& [uid, look] : n.attributes) {
      const auto o = was.attributes.find(uid); if (look.label == (o == was.attributes.end() ? std::string() : o->second.label)) continue;
      Value& v = e.at("uiPluginDataDict").at(controlKey(uid)); Value none; none.type = Value::Dict;
      if (v.null()) v = {{"identity", controlKey(uid)}, {"storeDict", none}, {"containsDictionary", none}, {"overrideDict", none}, {"containsBasedOnMappingExistence", none}};
      v.at("storeDict").set("customLabel", look.label); v.at("containsDictionary").set("customLabel", true);
    }
    // mappings, control by control
    auto field = [&](const char* k) -> Value& { return e.at("parameterMappingMap").at(k); };
    for (auto& [uid, _] : was.mappings) if (!n.mappings.count(uid)) { field("storeDict").erase(controlKey(uid)); field("overrideDict").erase(controlKey(uid)); }
    for (auto& [uid, list] : n.mappings) {
      const auto o = was.mappings.find(uid); if (o != was.mappings.end() && enc(o->second) == enc(list)) continue;
      field("storeDict").at(controlKey(uid)) = Value::data(encodeMappings(list, cx));
      if (above.count(uid)) field("overrideDict").set(controlKey(uid), true);
    }
    if (doc) {
      ConcertDoc old; decodeDoc({}, top, old); const json x = enc(old), y = enc(*doc); auto& m = doc->metronome;
      auto put = [&](const char* f, const std::string& key, Value v) { if (x[f] != y[f]) e.set(key, std::move(v)); };
      if (doc->programChannel >= 0) put("programChannel", "programChangeChannel", doc->programChannel);
      if (old.programDevice != doc->programDevice) { Value& p = e.at("programChangePort"); p = {{"uniqueIDType", 0}, {"uniqueID", 0}}; if (!doc->programDevice.empty()) p.set("name", doc->programDevice); }
      put("clickBar", "Metronome_BarEnabled", m.bar); put("clickGroup", "Metronome_GroupEnabled", m.group); put("clickBeat", "Metronome_BeatEnabled", m.beat); put("clickDivision", "Metronome_DivEnabled", m.division);
      put("barNote", "Metronome_BarNote", m.barNote); put("groupNote", "Metronome_GroupNote", m.groupNote); put("beatNote", "Metronome_BeatNote", m.beatNote); put("divNote", "Metronome_DivNote", m.divNote);
      put("barVel", "Metronome_BarVelocity", m.barVel); put("groupVel", "Metronome_GroupVelocity", m.groupVel); put("beatVel", "Metronome_BeatVelocity", m.beatVel); put("divVel", "Metronome_DivVelocity", m.divVel);
      put("divisionValue", "Metronome_Division", m.divisionValue);
    }
    if (!spill(at / kData, !n.rawPlist.empty() && top == before ? n.rawPlist : plist::write(top), error)) return false;
    const auto outer = above; for (auto& [uid, _] : n.mappings) above.insert(uid);
    for (auto& c : n.children) if (!node(*c, at / dirs[c.get()], nullptr)) return false;
    above = outer; return true;
  }
  std::set<std::string> above;                             // controls mapped at a higher level
};

// ---- reading ----
struct Reader {
  Context cx; size_t total = 0; int nodes = 0; std::string* error; std::set<std::string> uids; std::vector<std::pair<Node*, Value>> later; std::map<std::string, Node*> byPath; bool own = false;

  std::unique_ptr<Node> node(const fs::path& at, const std::string& path, int depth) {
    auto n = std::make_unique<Node>(); Value top; std::string why;
    if (!plain(at, fs::file_type::directory)) { fail(error, path + " is missing or is not a plain folder"); return nullptr; }
    if (!slurp(at / kData, n->rawPlist, &total, &why) || !plist::parse(n->rawPlist, top, &why)) { fail(error, path + ": " + why); return nullptr; }
    if (top["patch"]["engineNode"].type != Value::Dict) { fail(error, path + ": this is not a patch"); return nullptr; }
    n->uid = newUid(); n->kind = depth == 0 && path == kRoot ? Node::Concert : top.find("nodes") ? Node::Set : Node::Patch;
    decodeNode(top, *n); extra::clampAll(*n);
    if (top["patch"]["engineNode"]["tuning"]["tuningMode"].integer(-1) > 0) cx.warn("Tunings other than equal were kept; their type is not understood");
    for (auto& c : top["channels"].items) {
      if (n->strips.size() >= 1024) { cx.warn("Channel strips beyond the 1024th of a patch were left out"); break; }
      auto s = std::make_unique<Strip>(); Bytes b; Cst cst; bool ok = false; const std::string file = c["Filename"].s;
      if (!safeName(file)) cx.warn("Channel strips with an unsafe file name were read without their plug-ins");
      else if (!slurp(locate(at, file), b, &total, &why)) cx.warn("Channel strip files that are missing or cannot be read: the strips have no plug-ins");
      else if (!(ok = cst.load(b))) cx.warn("Damaged channel strip files were kept, but the strips have no plug-ins");
      if (total > kMostTotal) { fail(error, "the concert is too large"); return nullptr; }
      decodeStrip(c, ok ? &cst : nullptr, *s, cx); if (!b.empty()) s->rawCst = std::move(b);
      if (!safeName(s->file)) s->file.clear();
      if (s->uid.empty() || !uids.insert(s->uid).second) uids.insert(s->uid = newUid());
      if (s->instId > 0) cx.strips.emplace(s->instId, s->uid);
      if (ok ? cst.kind() == 0x43 : s->type == StripType::Instrument || s->type == StripType::External) cx.numbers[s->uid + "#i"] = 1;
      n->strips.push_back(std::move(s));
    }
    byPath[path] = n.get();
    for (auto& c : top["nodes"].items) {
      if (!safeName(c.s)) { cx.warn("Patches with an unsafe folder name were left out"); continue; }
      if (depth >= 4 || ++nodes > 20000) { fail(error, "the concert has too many patches or levels"); return nullptr; }
      const fs::path sub = locate(at, c.s); if (std::error_code e; !fs::exists(fs::symlink_status(sub, e))) { cx.warn("Patches that are missing from the concert were left out"); continue; }
      auto k = node(sub, path + "/" + c.s, depth + 1); if (!k) return nullptr;
      k->dir = c.s; nameFrom(*k, c.s); n->children.push_back(std::move(k));
    }
    later.emplace_back(n.get(), std::move(top)); return n;
  }
  void finish() { for (auto& [n, top] : later) decodeAllMappings(top, *n, cx); }
  std::vector<std::string> warnings() const {
    std::vector<std::string> out; for (auto& [w, n] : cx.warned) out.push_back(n > 1 ? w + " (" + std::to_string(n) + ")" : w); return out;
  }
};

// ---- openstage.json ----
static json encLayout(const Layout& l) {
  json j{{"width", l.width}, {"height", l.height}, {"order", json::array()}, {"controls", json::object()}};
  for (auto& c : l.controls) { j["order"].push_back(c.uid); j["controls"][c.uid] = enc(c); }
  return j;
}
static void decLayout(const json& j, Layout& l) {
  if (!j.is_object()) return;
  extra::dec(j.value("width", json()), l.width, 100, 20000); extra::dec(j.value("height", json()), l.height, 100, 20000);
  if (auto i = j.find("controls"); i != j.end() && i->is_object()) {
    std::erase_if(l.controls, [&](auto& c) { return !i->contains(c.uid); });
    std::map<std::string, ScreenControl*> have; for (auto& c : l.controls) have[c.uid] = &c;
    for (auto& [uid, v] : i->items()) if (auto h = have.find(uid); h != have.end()) extra::dec(v, *h->second);
    for (auto& [uid, v] : i->items()) if (!have.count(uid) && v.is_object() && v.contains("type") && v.contains("name")) { ScreenControl c; c.uid = uid; extra::dec(v, c); l.controls.push_back(std::move(c)); }
  }
  if (auto i = j.find("order"); i != j.end() && i->is_array()) {
    std::map<std::string, int> at; for (auto& u : *i) if (u.is_string()) at.emplace(u.get<std::string>(), (int)at.size());
    auto rank = [&](auto& c) { auto k = at.find(c.uid); return k == at.end() ? (int)at.size() : k->second; };
    std::stable_sort(l.controls.begin(), l.controls.end(), [&](auto& a, auto& b) { return rank(a) < rank(b); });
  }
}
static json encNode(const Node& n) { json j = enc(n); if (n.kind != Node::Concert && n.hasLayout) j["layout"] = encLayout(n.layout); return j; }
static json encStrip(const Strip& s) { json j = enc(s); j.erase("inst"); j.erase("uid"); return j; }

static void eachFile(Layout& l, const std::function<void(std::string&)>& f) { for (auto& c : l.controls) if (!c.image.empty()) f(c.image); }
static void eachFile(Node& n, const std::function<void(std::string&)>& f) {
  auto slot = [&](Slot& s) { if (!s.file.empty()) f(s.file); };
  for (auto& s : n.strips) { if (!s->midiFile.empty()) f(s->midiFile); slot(s->instrument); for (auto& p : s->midiFx) slot(p); for (auto& p : s->audioFx) slot(p); }
  for (auto& [_, a] : n.attributes) if (!a.image.empty()) f(a.image);
  eachFile(n.layout, f); for (auto& c : n.children) eachFile(*c, f);
}
static json readExtra(const fs::path& bundle) {
  Bytes b; if (!slurp(bundle / kExtra, b, nullptr, nullptr)) return {};
  json j = json::parse(b.begin(), b.end(), [](int depth, json::parse_event_t, json&) { return depth <= 32; }, false);   // merging recurses
  return j.is_object() ? j : json();
}
static bool lostExtra(const fs::path& bundle) {   // there, or its files are, but it cannot be read
  std::error_code e; return readExtra(bundle).is_null() && (fs::exists(fs::symlink_status(bundle / kExtra, e)) || (plain(bundle / kMedia, fs::file_type::directory) && !fs::is_empty(bundle / kMedia, e)));
}
static void merge(json base, const json& patch, auto&& apply) { if (patch.is_object()) { base.merge_patch(patch); apply(base); } }

static void applyExtra(const fs::path& bundle, Reader& r, ConcertDoc* doc, Node& root) {
  const json j = readExtra(bundle); if (j.is_null()) return;
  std::set<std::string> known; eachFile(root, [&](std::string& f) { known.insert(f); });
  const json none, &nodes = j.contains("nodes") ? j["nodes"] : none, &strips = j.contains("strips") ? j["strips"] : none;
  auto part = [&](const json& all, const std::string& k) -> const json& { if (!all.is_object()) return none; auto i = all.find(k); return i == all.end() ? none : *i; };
  if (doc) { merge(enc(*doc), part(j, "doc"), [&](const json& m) { extra::dec(m, *doc); }); merge(encLayout(root.layout), part(j, "layout"), [&](const json& m) { decLayout(m, root.layout); }); }
  for (auto& [path, n] : r.byPath) {
    merge(encNode(*n), part(nodes, path), [&](const json& m) { extra::dec(m, *n); if (n->kind != Node::Concert && m.contains("layout")) { n->hasLayout = true; decLayout(m["layout"], n->layout); } });
    for (auto& s : n->strips) merge(encStrip(*s), part(strips, s->uid), [&](const json& m) { extra::dec(m, *s); });
  }
  eachFile(root, [&](std::string& f) {
    if (known.count(f) || (r.own && fs::path(f).is_absolute())) return;
    const fs::path p = inside(bundle, f); if (p.empty()) { r.cx.warn("Files outside the concert are not opened: " + f.substr(0, 200)); f.clear(); } else f = p.string();
  });
}

// Compares what the new files say with the model; the difference goes in openstage.json. Copies media into the bundle.
static bool writeExtra(const fs::path& tmp, const fs::path& source, Node& decoded, const std::map<std::string, Node*>& byPath, bool link, ConcertDoc* was, ConcertDoc* now, Node& model, std::string* error, Placed* placed = nullptr, bool keepPaths = false) {
  std::set<std::string> known; eachFile(decoded, [&](std::string& f) { known.insert(f); });
  std::map<std::string, std::string> moved; std::set<std::string> taken; bool ok = true;
  eachFile(model, [&](std::string& f) {
    if (!ok || known.count(f)) return;
    if (auto i = moved.find(f); i != moved.end()) { f = i->second; return; }
    if (keepPaths) return;
    std::error_code e; fs::path from(f);
    if (placed && !source.empty()) if (auto i = placed->find(f); i != placed->end()) {   // our own copy, when the original is gone or has not changed
      std::error_code x; const fs::path mine = inside(source, i->second);
      if (!mine.empty() && fs::is_regular_file(mine, x) && (!fs::is_regular_file(from, x) || (fs::file_size(from, x) == fs::file_size(mine, x) && fs::last_write_time(from, x) <= fs::last_write_time(mine, x)))) from = mine;
    }
    if (!fs::is_regular_file(from, e)) return;   // offline: the name is kept, reading reports it
    auto within = [&](const fs::path& real) { const auto r = real.lexically_relative(source); return !source.empty() && !r.empty() && *r.begin() != ".." && r != "." && *r.begin() != kRoot ? r.generic_string() : std::string(); };
    auto place = [&](const fs::path& real, const std::string& rel) {
      const fs::path to = tmp / rel; std::error_code e; fs::create_directories(to.parent_path(), e); if (fs::exists(to, e)) return;
      if (link && !real.lexically_relative(source).string().starts_with("..")) fs::create_hard_link(real, to, e);
      if (!fs::exists(to)) { e.clear(); fs::copy_file(real, to, e); } if (e) ok = fail(error, "cannot copy " + real.string() + " into the concert: " + e.message());
    };
    const fs::path real = fs::weakly_canonical(from, e); std::string rel = within(real); std::vector<fs::path> samples; fs::path base = real.parent_path(), origin;
    for (fs::path p = base; origin.empty() && p.has_relative_path(); p = p.parent_path()) if (plain(p / kData, fs::file_type::regular)) origin = p;   // the concert or patch it came with, whatever its name
    auto reach = [&](const fs::path& f) { if (origin.empty()) return true; const auto r = f.lexically_relative(origin); return !r.empty() && *r.begin() != ".."; };
    if (fold(real.extension().string()) == ".sfz") for (auto& n : sonora::dsp::sfzSamples(real.string())) {   // an instrument in many files goes as a whole
      const fs::path one = fs::weakly_canonical(n, e); const auto kind = fold(one.extension().string());
      if (e || !fs::is_regular_file(one, e) || (kind != ".wav" && kind != ".flac" && kind != ".aif" && kind != ".aiff" && kind != ".ogg") || !reach(one) || (!rel.empty() && within(one).empty())) continue;   // a concert of somebody else must not collect files of ours
      samples.push_back(one); while (!base.empty() && base != base.root_path() && *one.lexically_relative(base).begin() == "..") base = base.parent_path();
    }
    std::string dir;
    if (rel.empty() || inside(tmp, rel).empty()) {
      if (samples.empty()) rel = std::string(kMedia) + "/" + fileName(real.stem().string(), safeName("x" + real.extension().string()) ? real.extension().string().c_str() : "", taken);
      else { dir = std::string(kMedia) + "/" + fileName(real.stem().string(), "", taken) + "/"; rel = dir + real.lexically_relative(base).generic_string(); if (inside(tmp, rel).empty()) return void(ok = fail(error, "the folders of " + f + " are too deep or have names that cannot be used")); }
    }
    place(real, rel);
    for (auto& one : samples) if (const auto to = dir.empty() ? within(one) : dir + one.lexically_relative(base).generic_string(); ok && !to.empty() && !inside(tmp, to).empty()) place(one, to);
    moved[f] = rel; f = rel;
  });
  if (!ok) return false;
  if (placed) *placed = moved;
  json j{{"version", 1}}; auto keep = [&](const char* group, const std::string& key, json d) { if (d.is_object() && d.empty()) return; if (key.empty()) j[group] = std::move(d); else j[group][key] = std::move(d); };
  if (was) { keep("doc", "", extra::diff(enc(*was), enc(*now))); keep("layout", "", extra::diff(encLayout(decoded.layout), encLayout(model.layout))); }
  std::function<void(const Node&, const Node&, const std::string&)> walk = [&](const Node& a, const Node& b, const std::string& path) {
    keep("nodes", path, extra::diff(encNode(a), encNode(b)));
    for (size_t n = 0; n < std::min(a.strips.size(), b.strips.size()); ++n) keep("strips", a.strips[n]->uid, extra::diff(encStrip(*a.strips[n]), encStrip(*b.strips[n])));
    for (size_t n = 0; n < std::min(a.children.size(), b.children.size()); ++n) walk(*a.children[n], *b.children[n], path + "/" + a.children[n]->dir);
  };
  for (auto& [path, n] : byPath) if (n == &decoded) walk(decoded, model, path);
  if (j.size() == 1) return true;
  const std::string text = j.dump(1, ' ', false, json::error_handler_t::replace); return spill(tmp / kExtra, text.data(), text.size(), error);
}

// ---- saving ----
// Files we do not know; symbolic links are not followed. Hard links only when the old version goes away: two concerts must not share a file.
static void carry(const fs::path& from, const fs::path& to, const std::set<std::string>& skip, bool link, bool top = true) {
  std::error_code e;
  for (auto& f : fs::directory_iterator(from, e)) {
    const std::string n = f.path().filename().string(); if (top && skip.count(n)) continue;
    const fs::path t = to / n; std::error_code x;
    if (plain(f.path(), fs::file_type::directory)) { fs::create_directories(t, x); carry(f.path(), t, {}, link, false); }
    else if (plain(f.path(), fs::file_type::regular) && !fs::exists(t, x)) { if (link) fs::create_hard_link(f.path(), t, x); if (!link || x) { x.clear(); fs::copy_file(f.path(), t, x); } if (x) throw fs::filesystem_error("cannot copy", f.path(), x); }
  }
}
// Finds the folder each patch had: by its unchanged data, by place (a second save), by a shared strip, by name.
static void carryPatches(const fs::path& from, const fs::path& to, const Writer& w, bool link) {
  struct Old { fs::path dir; Bytes raw; std::set<std::string> uids, files; };
  std::vector<Old> olds; std::error_code e;
  auto add = [&](const fs::path& d) {
    Old o; o.dir = d; Value v; if (!slurp(d / kData, o.raw, nullptr, nullptr) || !plist::parse(o.raw, v)) return;
    o.files = {kData, kExtra}; if (d == from) o.files.insert(kMedia);
    for (auto& c : v["channels"].items) { o.uids.insert(c["UUID"].s); o.files.insert(c["Filename"].s); }
    for (auto& c : v["nodes"].items) o.files.insert(c.s);
    olds.push_back(std::move(o));
  };
  add(from);
  for (fs::recursive_directory_iterator i(from, e), end; !e && i != end; i.increment(e)) if (plain(i->path(), fs::file_type::directory)) add(i->path());
  for (auto& [n, dir] : w.placed) {
    auto find = [&](auto&& f) { auto i = std::find_if(olds.begin(), olds.end(), f); return i == olds.end() ? nullptr : &*i; };
    const Old* o = find([&](auto& x) { return x.raw == n->rawPlist; });
    if (!o) o = find([&](auto& x) { return x.dir.lexically_relative(from) == dir.lexically_relative(to); });
    if (!o) o = find([&](auto& x) { return std::any_of(n->strips.begin(), n->strips.end(), [&](auto& s) { return x.uids.count(s->uid); }); });
    if (!o && !n->dir.empty()) o = find([&](auto& x) { return x.dir.filename().string() == n->dir; });
    if (o) carry(o->dir, dir, o->files, link);
  }
}

// Builds the bundle in a sibling folder and puts it in place; the old one goes only when the new one stands.
static bool sameFile(const fs::path& a, const fs::path& b) {
  std::error_code e; if (fs::equivalent(a, b, e)) return true;
  if (!fs::is_regular_file(b, e) || fs::file_size(a, e) != fs::file_size(b, e) || e) return false;
  std::ifstream x(a, std::ios::binary), y(b, std::ios::binary); return x && y && std::equal(std::istreambuf_iterator<char>(x), {}, std::istreambuf_iterator<char>(y));
}
// For a bundle that cannot be renamed, as on Windows while one of its files is playing: file by file. False: tmp still has all that is not in place.
static bool mergeInto(const fs::path& tmp, const fs::path& target) {
  std::error_code e; std::set<fs::path> all; std::vector<fs::path> files, extra;
  for (fs::recursive_directory_iterator i(tmp, e), end; !e && i != end; i.increment(e)) { const auto rel = i->path().lexically_relative(tmp); all.insert(rel); if (!i->is_directory(e)) files.push_back(rel); else fs::create_directories(target / rel, e); }
  if (e) return false;
  for (auto& f : files) if (!sameFile(tmp / f, target / f)) { fs::rename(tmp / f, target / f, e); if (e) return false; }
  for (fs::recursive_directory_iterator i(target, e), end; !e && i != end; i.increment(e)) if (const auto rel = i->path().lexically_relative(target); !all.count(rel)) extra.push_back(i->path());
  for (auto& x : extra) { std::error_code no; fs::remove_all(x, no); }
  return true;
}
static bool replace(const std::string& path, const char* mark, std::string* error, const std::function<bool(const fs::path& tmp)>& build) {
  std::error_code e; fs::path target = fs::weakly_canonical(fs::path(path), e); if (e || path.empty()) return fail(error, "cannot write to " + path);
  if (!target.has_filename()) target = target.parent_path();
  const bool there = fs::exists(fs::symlink_status(target, e));
  if (there && (!fs::is_directory(target, e) || (!fs::is_empty(target, e) && !fs::exists(target / mark, e)))) return fail(error, target.string() + " exists and is something else; it was not replaced");
  const std::string id = newUid().substr(0, 8), name = target.filename().string(); const fs::path tmp = target.parent_path() / ("." + name + ".saving-" + id), old = target.parent_path() / ("." + name + ".old-" + id);
  if (!fs::create_directory(tmp, e)) return fail(error, "cannot write in " + target.parent_path().string());
  bool ok = false;
  try { ok = build(tmp); } catch (const std::exception& x) { fail(error, x.what()); }
  if (ok && there) { fs::rename(target, old, e); if (e) {
    if (mergeInto(tmp, target)) { fs::remove_all(tmp, e); return true; }
    return fail(error, "cannot replace " + target.string() + ": " + e.message() + ". The new version is in " + tmp.string());   // kept: the old one may be half replaced
  } }
  if (ok) {
    fs::rename(tmp, target, e);
    if (e) { ok = fail(error, "cannot put the new version in place: " + e.message()); if (there) { std::error_code x; fs::rename(old, target, x); if (x) fail(error, "the previous version is in " + old.string()); } }
  }
  fs::remove_all(ok ? old : tmp, e); return ok;
}
static fs::path existing(const std::string& p) { std::error_code e; const auto c = fs::canonical(fs::path(p), e); return e || p.empty() ? fs::path() : c; }

static std::unique_ptr<ConcertDoc> load(const fs::path& bundle, Reader& r, const std::string& title) {
  auto d = std::make_unique<ConcertDoc>(); Value file; std::string why; Bytes layout; Layout l;
  if (!slurp(bundle / kData, d->rawPlist, &r.total, &why) || !plist::parse(d->rawPlist, file, &why) || file.type != Value::Dict) { fail(r.error, "not a concert: " + (why.empty() ? std::string("the document is damaged") : why)); return nullptr; }
  if (plain(bundle / kLayoutDir, fs::file_type::symlink) || !slurp(bundle / kLayoutDir / kLayoutFile, layout, &r.total, &why)) r.cx.warn("The concert has no screen layout");
  else if (!decodeLayout(layout, l, r.cx)) { fail(r.error, "the screen layout is damaged"); return nullptr; }
  if (!(d->root = r.node(bundle / kRoot, kRoot, 0))) return nullptr;
  d->root->dir = kRoot; nameFrom(*d->root, title); d->root->hasLayout = true; d->root->layout = std::move(l); r.finish();
  Value top; plist::parse(d->root->rawPlist, top); decodeDoc(file, top, *d); extra::clampAll(*d); return d;
}

static Value base() {                                     // window state of the original program: only its defaults
  Archive a; auto path = a.add(Value{{"NSIndexPathLength", 0}}, "NSIndexPath"), node = a.add({{"className", a.add("WsConcert")}, {"identity", path}}, "WsExternalObjectReference");
  a.plist.at("$top") = {{"Version", 47057}, {"globalTuning", 0}, {"currentNode", node}}; return a.plist;
}

std::unique_ptr<ConcertDoc> readConcert(const std::string& path, std::string* error, bool own) {
  try {
    const fs::path bundle = existing(path); if (bundle.empty() || !fs::is_directory(bundle)) { fail(error, "there is no concert at " + path); return nullptr; }
    Reader r; r.error = error; r.own = own; auto d = load(bundle, r, bundle.filename().string()); if (!d) return nullptr;
    applyExtra(bundle, r, d.get(), *d->root); d->path = path;
    if ((d->damaged = lostExtra(bundle))) r.cx.warn("openstage.json is damaged or missing: built-in processors, their files and some mappings are not there. Saving keeps the remains in the concert as openstage-damaged.json and Media-damaged");
    d->warnings = r.warnings(); return d;
  } catch (const std::exception& e) { fail(error, e.what()); return nullptr; }
}

bool writeConcert(const ConcertDoc& doc, const std::string& path, std::string* error, Placed* placed, bool keepPaths) {
  if (!doc.root) return fail(error, "the concert is empty");
  const fs::path source = existing(doc.path); const bool link = source == existing(path);
  Placed files; if (placed) files = *placed;
  const bool ok = replace(path, kRoot, error, [&](const fs::path& tmp) {
    auto model = cloneDoc(doc); Writer w; w.error = error; w.title = source.filename().string(); { Layout l; if (!doc.root->layout.raw.empty()) decodeLayout(doc.root->layout.raw, l, w.cx); }
    w.collect(*model->root); w.complete(*model->root);
    if (!w.node(*model->root, tmp / kRoot, model.get())) return false;
    Value top; if (doc.rawPlist.empty() || !plist::parse(doc.rawPlist, top) || top.type != Value::Dict)
      top = {{"Version", 55057}, {"LogicPropertyAssetFlags", 5}, {"Document_faderStatForVolAndPan", false}, {"Document_panLaw", 0}, {"Document_passThroughUnmappedControlEvents", true}, {"Document_sendThruProgramChanges", true}};
    const Value before = top; ConcertDoc was; decodeDoc(top, {}, was);
    if (was.panLaw != doc.panLaw) top.set("Document_panLaw", doc.panLaw);
    if (was.passUnmapped != doc.passUnmapped) top.set("Document_passThroughUnmappedControlEvents", doc.passUnmapped);
    if (was.sendUnusedPrograms != doc.sendUnusedPrograms) top.set("Document_sendThruProgramChanges", doc.sendUnusedPrograms);
    fs::create_directory(tmp / kLayoutDir);
    if (!spill(tmp / kData, !doc.rawPlist.empty() && top == before ? doc.rawPlist : plist::write(top), error) || !spill(tmp / kLayoutDir / kLayoutFile, encodeLayout(doc.root->layout), error)) return false;
    if (!source.empty() && fs::is_directory(source)) { carry(source, tmp, {kData, kRoot, kExtra, kMedia}, link); if (plain(source / kRoot, fs::file_type::directory)) carryPatches(source / kRoot, tmp / kRoot, w, link); }
    if (!source.empty() && !keepPaths && lostExtra(source)) {   // it may be possible to repair them by hand
      if (plain(source / kExtra, fs::file_type::regular)) fs::copy_file(source / kExtra, tmp / "openstage-damaged.json", fs::copy_options::overwrite_existing);
      if (plain(source / kMedia, fs::file_type::directory)) { fs::create_directories(tmp / "Media-damaged"); carry(source / kMedia, tmp / "Media-damaged", {}, link); }
    }
    if (std::error_code e; !fs::exists(tmp / "base.plistZ", e) && !spill(tmp / "base.plistZ", plist::deflate(plist::write(base())), error)) return false;
    Reader r; r.error = error; auto back = load(tmp, r, w.title); if (!back) return false;   // also proves that the new files can be read
    return writeExtra(tmp, source, *back->root, r.byPath, link, back.get(), model.get(), *model->root, error, &files, keepPaths);
  });
  if (ok && placed && !keepPaths) *placed = std::move(files);
  return ok;
}

std::unique_ptr<Node> readPatch(const std::string& path, std::string* error) {
  try {
    const fs::path bundle = existing(path); if (bundle.empty()) { fail(error, "there is no patch at " + path); return nullptr; }
    Reader r; r.error = error; auto n = r.node(bundle, "patch", 0); if (!n) return nullptr;
    r.finish(); applyExtra(bundle, r, nullptr, *n); return n;
  } catch (const std::exception& e) { fail(error, e.what()); return nullptr; }
}

bool writePatch(const Node& node, const std::string& path, std::string* error) {
  if (node.kind == Node::Concert) return fail(error, "a whole concert is not a patch");
  const fs::path source = existing(path);
  return replace(path, kData, error, [&](const fs::path& tmp) {
    auto model = cloneNode(node, false); Writer w; w.error = error; w.collect(*model); w.complete(*model);
    if (!w.node(*model, tmp, nullptr)) return false;
    if (!source.empty()) carryPatches(source, tmp, w, true);
    Reader r; r.error = error; auto back = r.node(tmp, "patch", 0); if (!back) return false;
    r.finish(); return writeExtra(tmp, source, *back, r.byPath, !source.empty(), nullptr, nullptr, *model, error);
  });
}

bool readLayout(const std::string& path, Layout& out, std::string* error) {
  try {
    const fs::path at = existing(path); if (at.empty()) return fail(error, "there is no layout at " + path);
    const bool folder = fs::is_directory(at); Bytes b; Context cx; Layout l;
    if (!slurp(folder ? at / kLayoutFile : at, b, nullptr, error)) return false;
    if (!decodeLayout(b, l, cx)) return fail(error, "the layout is damaged");
    if (folder) {
      std::set<std::string> known; eachFile(l, [&](std::string& f) { known.insert(f); });
      const json j = readExtra(at); if (j.contains("layout")) merge(encLayout(l), j["layout"], [&](const json& m) { decLayout(m, l); });
      eachFile(l, [&](std::string& f) { if (!known.count(f)) f = inside(at, f).string(); });
    }
    out = std::move(l); return true;
  } catch (const std::exception& e) { return fail(error, e.what()); }
}

bool writeLayout(const Layout& layout, const std::string& path, std::string* error) {
  const fs::path source = existing(path);
  return replace(path, kLayoutFile, error, [&](const fs::path& tmp) {
    const Bytes b = encodeLayout(layout); Context cx; Node was, now; now.layout = layout; was.kind = now.kind = Node::Concert;
    if (!spill(tmp / kLayoutFile, b, error)) return false;
    if (!decodeLayout(b, was.layout, cx)) return fail(error, "the layout could not be written");
    ConcertDoc none; return writeExtra(tmp, source, was, {}, !source.empty(), &none, &none, now, error);
  });
}

// ---- substitutes ----
std::string suggestSubstitute(const std::string& name) {
  std::string n; for (char c : name) n += (char)std::tolower((uint8_t)c);
  static const std::pair<const char*, const char*> words[] = {   // the first that fits; longer and rarer words come before the general ones
    {"multiband", "mbcomp"}, {"de-ess", "deesser"}, {"deess", "deesser"}, {"compress", "comp"}, {"comp", "comp"}, {"limit", "limiter"}, {"gate", "gate"}, {"expander", "gate"},
    {"duck", "ducker"}, {"transient", "transient"}, {"envelop", "transient"}, {"channel eq", "eq8"}, {"equal", "eq8"}, {"linear phase", "eq8"}, {"eq", "eq8"}, 
    {"convol", "convreverb"}, {"impulse", "convreverb"}, {"verb", "reverb"}, {"room", "reverb"}, {"hall", "reverb"}, {"plate", "reverb"}, {"echo", "delay"}, {"delay", "delay"}, {"dly", "delay"},
    {"ensemble", "chorus"}, {"chorus", "chorus"}, {"flang", "flanger"}, {"phaser", "phaser"}, {"rotor", "rotary"}, {"rotary", "rotary"}, {"leslie", "rotary"}, {"trem", "tremolo"}, {"vibrato", "vibrato"},
    {"autopan", "autopan"}, {"filter", "filter"}, {"wah", "filter"}, {"bitcrush", "bitcrusher"}, {"crush", "bitcrusher"}, {"sampl", "sampler"}, {"amp", "tube"}, {"overdrive", "tube"}, {"drive", "tube"},
    {"distort", "saturator"}, {"fuzz", "saturator"}, {"satur", "saturator"}, {"exciter", "saturator"}, {"tape", "tape"}, {"pedalboard", "saturator"}, {"vocoder", "vocoder"}, {"pitch corr", "autotune"}, {"tuner", "tuner"}, {"tune", "autotune"},
    {"pitch", "pitch"}, {"harmon", "harmonizer"}, {"vocal transf", "pitch"}, {"stereo", "imager"}, {"spread", "imager"}, {"direction", "imager"}, {"gain", "utility"}, {"loudness", "lufs"}, {"meter", "lufs"},
    {"analy", "spectrum"}, {"correlation", "phasemeter"}, {"oscillat", "testtone"}, {"click", "metronome"}, {"drum", "drums"}, {"kit", "drums"}, {"organ", "organ"}, {"b3", "organ"}, {"piano", "piano"},
    {"fm", "fm"}, {"granul", "granular"}, {"synth", "synth"}, {"string", "synth"}, {"pad", "synth"}, {"bass", "synth"}};
  for (auto [word, id] : words) if (n.find(word) != std::string::npos) return std::string("sonora.") + id;
  return {};
}

}  // namespace osg
