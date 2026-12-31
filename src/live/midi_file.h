// Reads a standard MIDI file (types 0 and 1) into messages with their time, tempo changes applied.
#pragma once
#include <cstdint>
#include <vector>

namespace osg {
struct TimedMidi { double ms; std::vector<uint8_t> data; };
bool parseMidiFile(const uint8_t* data, size_t size, std::vector<TimedMidi>& out);
}
