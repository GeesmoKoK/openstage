// Shared by the concert and layout files.
#pragma once
#include <map>
#include <string>
#include <vector>
#include "model/concert.h"
#include "plist.h"

namespace osg::format {

inline constexpr float kUnity = 90.f / 127;               // fader position of 0 dB; gain = (position / kUnity)^2, 1 = +6 dB

struct Context {                                          // what one file needs to know about the others
  std::map<int, std::string> strips;                      // number used by mappings -> uid
  std::map<std::string, int> numbers;                     // and back
  std::vector<std::string> keyboards;                     // keyboard controls, in the order strips refer to them
  std::map<std::string, int> warned;
  void warn(const std::string& what) { ++warned[what]; }
};

int palette(const plist::Archive&, const plist::Value& color);       // nearest of the UI's swatches, 0 = neutral
struct Look { std::string text; int fontSize = 0, align = -1, color = -1; };
Look attributedText(const plist::Archive&, const plist::Value&);

bool decodeLayout(const Bytes& file, Layout&, Context&);  // file = setupZ.layout; also stored in Layout::raw
Bytes encodeLayout(const Layout&);                        // Layout::raw itself when nothing the file knows has changed

}  // namespace osg::format
