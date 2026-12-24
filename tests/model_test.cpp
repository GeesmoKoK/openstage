#include "model/concert.h"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
using namespace osg;
int main() {
  auto d = newConcert();
  auto ps = patches(*d->root); CHECK(ps.size() == 1);
  auto path = pathTo(*d->root, ps[0]->uid); CHECK(path.size() == 3);
  Node* lvl = nullptr; CHECK(effectiveMappings(path, "Level", &lvl) && lvl == d->root.get());
  ps[0]->mappings["Level"] = {}; CHECK(effectiveMappings(path, "Level", &lvl)->empty() && lvl == ps[0]);
  Mapping m; m.strip = ps[0]->strips[0]->uid; ps[0]->mappings["Smart 1"] = {m};
  auto c = cloneNode(*ps[0], true);
  CHECK(c->strips[0]->uid != m.strip && c->mappings["Smart 1"][0].strip == c->strips[0]->uid);
  auto e = cloneDoc(*d); CHECK(findStrip(*e->root, m.strip));
  ps[0]->skip = true; CHECK(patches(*d->root).empty() && patches(*d->root, true).size() == 1);
  CHECK(evalCurve({{0, 1}, {1, 0}}, 0.25f) == 0.75f && evalCurve({}, 0.3f) == 0.3f);
  std::puts("model ok");
}
