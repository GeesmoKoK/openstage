// Reads a standard MIDI file (types 0 and 1) into messages with their time, tempo changes applied.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace osg {
struct TimedMidi { double ms; std::vector<uint8_t> data; };
bool readMidiFile(const std::string& file, std::vector<TimedMidi>& out, std::string* error = nullptr);
bool parseMidiFile(const uint8_t* data, size_t size, std::vector<TimedMidi>& out);
}
