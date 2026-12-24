// Reads and writes concert, patch and layout bundles.
#pragma once
#include <memory>
#include <string>
#include "model/concert.h"
namespace osg {
std::unique_ptr<ConcertDoc> readConcert(const std::string& path, std::string* error);
bool writeConcert(const ConcertDoc&, const std::string& path, std::string* error);   // unknown data kept; written aside, then renamed
std::unique_ptr<Node> readPatch(const std::string& path, std::string* error);        // .patch: a patch or a set
bool writePatch(const Node&, const std::string& path, std::string* error);
bool readLayout(const std::string& path, Layout&, std::string* error);
bool writeLayout(const Layout&, const std::string& path, std::string* error);
std::string suggestSubstitute(const std::string& name);   // our processor nearest to a plug-in that cannot run here, "" = none
}
