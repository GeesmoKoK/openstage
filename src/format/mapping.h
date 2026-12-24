#pragma once
#include "internal.h"

namespace osg::format {

inline constexpr int kBypassParam = -1;                   // Mapping::paramId of a plug-in's bypass
// Context::numbers, by strip uid: its number; "#t" and "#n" the kind and index of the channel; "#i" present when slot 0 is the instrument.
std::vector<Mapping> decodeMappings(const Bytes& archive, Context&);
Bytes encodeMappings(const std::vector<Mapping>&, Context&);

}  // namespace osg::format
