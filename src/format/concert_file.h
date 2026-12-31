// Reads and writes concert, patch and layout bundles.
#pragma once
#include <map>
#include <memory>
#include <string>
#include "model/concert.h"
namespace osg {
using Placed = std::map<std::string, std::string>;   // a file as the open concert names it -> where the saved concert has its copy
std::unique_ptr<ConcertDoc> readConcert(const std::string& path, std::string* error, bool own = false);   // own: written by keepPaths, files anywhere are opened
// placed: what the last save of this concert left, used when a file has gone away and to not copy it again; then what this one leaves.
// keepPaths: files are named where they are, not copied (for the copy kept in case of a crash).
bool writeConcert(const ConcertDoc&, const std::string& path, std::string* error, Placed* placed = nullptr, bool keepPaths = false);   // unknown data kept; written aside, then renamed
std::unique_ptr<Node> readPatch(const std::string& path, std::string* error);        // .patch: a patch or a set
bool writePatch(const Node&, const std::string& path, std::string* error);
bool readLayout(const std::string& path, Layout&, std::string* error);
bool writeLayout(const Layout&, const std::string& path, std::string* error);
std::string suggestSubstitute(const std::string& name);   // our processor nearest to a plug-in that cannot run here, "" = none
}
