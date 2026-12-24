// Property lists (binary and XML), zlib and NSKeyedArchiver object tables. Input is untrusted: everything is bounded.
#pragma once
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace osg::plist {

using Bytes = std::vector<uint8_t>;

struct Value {
  enum Type : uint8_t { Null, Bool, Int, Real, Date, Data, String, Uid, Array, Dict } type = Null;
  uint8_t width = 0;                  // bytes used in the file by Int, Real and Uid; 0 = choose
  int64_t i = 0;                      // Bool, Int, Uid
  double d = 0;                       // Real, Date
  std::string s;                      // String (UTF-8), Data
  std::vector<std::string> keys;      // Dict, parallel to items
  std::vector<Value> items;           // Array, Dict

  Value() = default;
  Value(bool v) : type(Bool), i(v) {}
  Value(int v) : type(Int), i(v) {}
  Value(int64_t v) : type(Int), i(v) {}
  Value(double v) : type(Real), width(8), d(v) {}
  Value(const char* v) : type(String), s(v) {}
  Value(std::string v) : type(String), s(std::move(v)) {}
  Value(std::initializer_list<std::pair<const char*, Value>> l) : type(Dict) { for (auto& [k, v] : l) { keys.emplace_back(k); items.push_back(v); } }
  static Value array(std::vector<Value> v = {}) { Value a; a.type = Array; a.items = std::move(v); return a; }
  static Value data(const Bytes& b) { Value a; a.type = Data; a.s.assign(b.begin(), b.end()); return a; }
  static Value uid(int64_t n) { Value a; a.type = Uid; a.i = n; return a; }

  bool operator==(const Value&) const = default;
  bool null() const { return type == Null; }
  const Value* find(std::string_view key) const;
  Value* find(std::string_view key) { return const_cast<Value*>(std::as_const(*this).find(key)); }
  const Value& operator[](std::string_view key) const;   // a null value when absent
  Value& at(std::string_view key);                       // adds the key when absent; turns a non-dictionary into one
  void set(std::string_view key, Value v);               // a number keeps the type and width the file used
  void erase(std::string_view key);
  double num(double otherwise = 0) const;
  int integer(int otherwise = 0) const;                  // clamped to int
  bool truth(bool otherwise = false) const { return type == Bool || type == Int ? i != 0 : otherwise; }
  Bytes bytes() const { return type == Data ? Bytes(s.begin(), s.end()) : Bytes(); }
};

bool parse(const uint8_t*, size_t, Value&, std::string* error = nullptr);
inline bool parse(const Bytes& b, Value& v, std::string* error = nullptr) { return parse(b.data(), b.size(), v, error); }
Bytes write(const Value&);                               // binary
bool inflate(const Bytes&, Bytes& out, size_t most = 64u << 20);
Bytes deflate(const Bytes&);
std::string utf8(std::string_view bytes);                // keeps valid UTF-8, reads anything else as Latin-1

// The object table of a keyed archive. Objects are named by index, because adding one moves the others.
struct Archive {
  Value plist;
  Archive();                                             // empty, ready to add to
  bool load(const uint8_t*, size_t);
  bool load(const Bytes& b) { return load(b.data(), b.size()); }
  Bytes save() const { return write(plist); }
  std::vector<Value>& objects() { return plist.at("$objects").items; }
  const std::vector<Value>& objects() const { return plist["$objects"].items; }
  const Value& at(const Value& ref) const;               // follows a reference; "$null" gives a null value
  const Value& get(const Value& object, std::string_view key) const { return at(object[key]); }
  const Value& top(std::string_view key) const { return at(plist["$top"][key]); }
  std::string cls(const Value& object) const;
  std::string text(const Value& stringObject) const;     // NSString, NSMutableString, identity
  std::vector<const Value*> list(const Value& collection) const;
  std::vector<std::pair<std::string, const Value*>> entries(const Value& dictionary) const;
  int index(const Value& ref) const { return ref.type == Value::Uid && ref.i > 0 && ref.i < (int64_t)objects().size() ? (int)ref.i : -1; }
  // editing
  Value add(Value object);                               // returns the reference
  Value add(Value object, const char* className, std::initializer_list<const char*> parents = {"NSObject"});
  void put(int object, std::string_view key, Value v);   // number or boolean: inline or by reference, as it was
  void putRef(int object, std::string_view key, Value v) { auto r = add(std::move(v)); objects()[object].set(key, r); }
  Value import(const Archive& from, const Value& ref);   // copies an object and all it refers to
};

}  // namespace osg::plist
