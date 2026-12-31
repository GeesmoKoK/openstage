// The concert as every module sees it. Plain data; owned and changed by the control (UI) thread only.
#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace osg {

using Bytes = std::vector<uint8_t>;
using Curve = std::vector<std::pair<float, float>>;  // points 0..1 -> 0..1, sorted by x; empty = straight line

enum class StripType { Audio, Instrument, External, Aux, Output, Master, Metronome };
enum class SendMode { PostPan, PostFader, PreFader };
enum class RangeOverride { Off, Replace, Add };
enum class OnPatch { Setting, Keep, Reset, MatchHardware };
enum class HwMove { Setting, Jump, Pickup, Relative };

struct Slot {                       // one plug-in
  std::string id;                   // "sonora.comp", "osg.playback", "vst3:<uid>", "" = empty, "foreign" = cannot run here
  std::string name;                 // shown in the slot
  std::string preset;
  bool bypass = false;
  std::map<int, float> params;      // values that differ from the default, in the processor's own units
  Bytes state;                      // plug-in state (VST3) or file path data
  std::string file;                 // sample, playback or impulse file
  std::string sidechain;            // strip uid, "" = none
};
struct Send { int bus = 0; float level = 0; bool mute = false; SendMode mode = SendMode::PostPan; };  // bus 1..64, level = gain

struct CcTransform { int in = 0, out = 0; bool filter = false; Curve curve; };  // -1 = pitch bend, -2 = aftertouch

struct Strip {
  std::string uid, name;            // uid = UUID
  int instId = 0;                   // number the file format's mappings use
  StripType type = StripType::Instrument;
  std::string aliasOf;              // uid of the strip that owns the instrument
  int color = 0;                    // index into the UI's palette
  std::string icon;                 // our icon name
  float gain = 1, pan = 0;          // linear gain; pan -1..1
  bool stereoPan = false; float width = 1;
  bool mute = false, solo = false;
  // audio input (Audio: hardware channel; Aux: bus) and output
  int input = 0; bool inputStereo = true;
  int output = 0; bool outputIsBus = false, outputStereo = true;  // first hardware channel (0-based), or bus 1..64
  bool feedbackProtection = true;
  Slot instrument;
  std::vector<Slot> midiFx, audioFx;
  std::vector<Send> sends;
  // MIDI input
  std::string device;               // "" = all; else keyboard control uid or port name
  int channel = 0;                  // 0 = all, 1..16
  bool filterBend = false, filterMod = false, filterSustain = false, filterExpression = false, filterTouch = false, ignoreTuning = false;
  int transpose = 0;
  std::vector<CcTransform> transforms;
  Curve velocityCurve, noteCurve;   // input velocity -> output; note -> velocity factor
  // layer
  int keyLow = 0, keyHigh = 127, floatLow = 0, floatHigh = 0;
  int velLow = 1, velHigh = 127, velLowOffset = 0, velHighOffset = 0;
  RangeOverride keyOverride = RangeOverride::Off;
  bool lent = false;                // a bus return of the concert that travels with a patch, see settleReturns
  bool layerBypass = false;         // takes no notes
  bool volumeCc = true, panCc = true, expressionCc = true;
  // external instrument
  std::string midiOut; int midiOutChannel = 1; int program = -1, bankMsb = -1, bankLsb = -1;
  std::string text;                 // notes
  bool filterSysEx = true; std::string midiFile;   // sent when the patch is chosen
  // files
  std::string file;                 // .cst name inside the patch
  Bytes rawCst, rawPlist;           // as read; written back with only the known fields changed
};

enum class Action {
  None, CurrentProgram, NextPatch, PrevPatch, Plus10, Minus10, NextSet, PrevSet, PatchName, SetName, ConcertName, Tuner, MasterTuning,
  MasterMute, TapTempo, Metronome, BeatClock, BeatCount, MidiDisplay, Panic, CpuLoad, Record, PlayStop, Play, Stop, Continue,
  ComparePatch, CurrentTime, SmartTab, LinkPeers, LinkQuantum, OctaveUp, OctaveDown, ShowPlugin, ImagePage, Tempo, NextPage, PrevPage, PatchNotes, Count
};
enum class StripParam { Volume, Pan, Mute, Solo, Expression, SendLevel, MidiCc, Program };   // Program: of an external instrument

struct Mapping {
  enum Kind { Strip, Plugin, DoAction, AllStrips } kind = Strip;
  std::string strip;                // uid
  StripParam param = StripParam::Volume;
  int index = 0;                    // send index, CC number
  int slot = 0;                     // -1 = instrument, 0.. = audio FX, 100.. = MIDI FX
  int paramId = 0;                  // plug-in parameter
  Action action = Action::None;
  float min = 0, max = 1;           // part of the parameter's range, normalized; min > max inverts
  Curve curve;
  float saved = 0; bool hasSaved = false;  // normalized
  OnPatch onPatch = OnPatch::Setting;
  bool useVelocity = false;
  int step = 0; float stepSize = 0; // a press moves the present value: 1 up, 2 down, 3 up and then from the start; 0 = smallest step
  Bytes raw;                        // archive as read
};

enum class ControlType {
  MidiActivity, Knob, DirectionalKnob, FaderV, FaderH, Button, DrumPad, MeterV, MeterH, Vu, ParamText, Drawbar, Progress, Waveform,
  Selector, Text, Background, Smart, Keyboard, ModWheel, PitchWheel, Sustain, FootPedal, FootSwitch, Count
};

struct Assignment {                 // hardware input of a screen control
  std::string device;               // "" = all
  int channel = 0;                  // 0 = all
  enum Type { None, Cc, Note, PitchBend, Aftertouch, Program } type = None;
  int number = 0;
  enum Mode { Absolute, RelativeTwos, RelativeSign, RelativeOffset, Single, Alternating, Momentary } mode = Absolute;
  bool thruAuto = true, thruAlways = false;   // does the message also reach the strips: by its kind, always, or (both false) never
  std::string feedbackPort;         // send value to
};

struct ScreenControl {
  std::string uid, name;            // uid = the identity mappings refer to
  ControlType type = ControlType::Knob;
  float x = 0, y = 0, w = 80, h = 80;  // in layout units (Layout::width x height)
  std::string group;                // group uid, "" = none
  Assignment hw;
  HwMove hwMove = HwMove::Setting;
  int color = 0, textColor = 0;
  std::string label;                // hardware label, shown when not empty
  int lines = 2;                    // of text: 0..3
  int keys = 61, lowKey = 36; bool showLayers = true; float velocitySensitivity = 0;  // keyboard; -1..1
  bool viewSets = true, dualColumn = false, markers = false; int items = 8;           // selector
  bool hideRuler = false;           // waveform
  bool showHardware = false;        // draws where the hardware stands, not the parameter
  std::string text; int fontSize = 24; int align = 0;                                 // text; 0 left, 1 centre, 2 right
  std::string image; int panel = 0; bool stretch = true;                              // background
  // what the control shows (per level, from the file's Attributes): see Node::attributes
};

struct Layout { float width = 1600, height = 1000; std::vector<ScreenControl> controls; Bytes raw; };

struct Attributes { bool overrides = false; std::string label; int color = -1; std::string text, image; bool hidden = false; };
struct InputTransform { std::string device; int channel = 0, cc = 0, to = -1; };  // to -1 = block

struct Node {
  enum Kind { Concert, Set, Patch } kind = Patch;
  std::string uid, name, icon;
  int color = 0;                    // 0 = own default (patches follow their set)
  bool skip = false, expanded = true;
  std::vector<std::unique_ptr<Node>> children;
  std::vector<std::unique_ptr<Strip>> strips;
  std::map<std::string, std::vector<Mapping>> mappings;   // control uid -> mappings; an entry overrides the level above
  std::map<std::string, Attributes> attributes;           // control uid -> look at this level
  std::vector<InputTransform> inputTransforms;
  bool hasTempo = false; double tempo = 120;
  bool hasSignature = false; int sigNum = 4, sigDen = 4;
  bool hasTuning = false; int tuningMode = 0; int rootKey = 0; std::array<float, 12> tuning{};  // cents; mode 0 equal, 1 scale in tuning[]
  int transpose = 0;
  bool hasProgram = false; int program = 0;               // 0..127
  bool hasBank = false; int bank = 0;
  bool defer = false, instantSilence = false;
  bool hasLayout = false; Layout layout;                  // concert always; set/patch when custom
  std::string text;                                       // notes / lyrics
  std::string dir;                                        // folder name inside the bundle
  Bytes rawPlist;
};

struct ConcertDoc {
  std::string path;
  std::unique_ptr<Node> root;       // kind Concert, layout filled
  int programChannel = 0;           // 0 = all, 1..16, -1 = off
  std::string programDevice;
  int panLaw = 0;
  bool passUnmapped = true, sendUnusedPrograms = true;
  double masterTuning = 0;          // cents
  struct { bool bar = true, group = false, beat = true, division = false; int barNote = 91, groupNote = 63, beatNote = 84, divNote = 46;
           int barVel = 127, groupVel = 119, beatVel = 112, divVel = 60, divisionValue = 4; bool poly = false; float gain = 0.5f; int output = 0; } metronome;
  bool damaged = false;               // openstage.json was there but could not be read; saving keeps the remains
  std::vector<std::string> warnings;  // what could not be brought over, for the user
  Bytes rawPlist;
};

std::string newUid();                                   // upper-case UUID
std::unique_ptr<ConcertDoc> newConcert();               // one set, one patch, master and output strips, an original default layout
std::unique_ptr<Strip> cloneStrip(const Strip&, bool newId);
std::unique_ptr<Node> cloneNode(const Node&, bool newIds);  // with new ids, mappings follow their strips
std::unique_ptr<ConcertDoc> cloneDoc(const ConcertDoc&);    // undo snapshots
std::vector<Node*> pathTo(Node& root, const std::string& uid);   // root..node, empty when absent
std::vector<Node*> patches(Node& root, bool withSkipped = false);  // in list order
Strip* findStrip(Node& root, const std::string& uid);
// Before the strips or nodes with these ids are removed: the first strip outside that shares an instrument of theirs takes it over.
void keepShared(Node& root, const std::vector<std::string>& going);
// A copy that may leave its concert: strips that share an instrument carry it along. Where it arrives they share again, or the first one keeps it.
void lendInstruments(Node& copy, Node& from);
void settleShared(Node& copy, Node* into);
// The same for the bus returns it plays through: `into` is the path to its new parent. Those the path has already are used, others go to its first node.
void lendReturns(Node& copy, Node& from);
void settleReturns(Node& copy, const std::vector<Node*>& into);
std::vector<int> busesOf(const Strip&);
std::unique_ptr<Node> standalone(const Node&, Node& from);   // a copy that needs nothing of the concert it came from
// Mappings of a control seen from a patch: the deepest level that has an entry wins. level = where it came from.
const std::vector<Mapping>* effectiveMappings(const std::vector<Node*>& path, const std::string& control, Node** level = nullptr);
const Layout& effectiveLayout(const std::vector<Node*>& path);
float evalCurve(const Curve&, float x);

}  // namespace osg
