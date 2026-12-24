// Channel strip file: a chain of length-delimited blocks. Only the fields proven by the samples are touched.
#pragma once
#include "internal.h"

namespace osg::format {

struct Cst {
  Bytes head, tail; std::vector<Bytes> blocks;
  bool load(const Bytes&);
  Bytes save() const;
  int kind() const { return head.size() > 40 ? head[40] : 0; }   // see decodeCst
  int number() const { return head.size() > 43 ? head[42] | head[43] << 8 : 0; }
};
struct Known { std::string uid; bool layer = false; };          // what decodeCst found besides the strip's fields

void decodeCst(const Cst&, Strip&, Known&, Context&);     // type, slots, layer
void encodeCst(Cst&, const Strip& now, const Strip& was); // writes what differs
Cst blankCst(const Strip&, int number);

}  // namespace osg::format
