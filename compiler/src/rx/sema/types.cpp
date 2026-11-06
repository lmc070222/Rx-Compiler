#include "types.hpp"

namespace rx::sema {
const SemaType *TypeTable::intern(TypeKind kind, const SemaType *elem,
                                  int64_t len, bool mut,
                                  const std::string &name) {
  auto key = std::make_tuple((int)kind, elem, len, mut, name);
  auto it = cache_.find(key);
  if (it != cache_.end()) {
    return it->second;
  }
  pool_.emplace_back(kind);
  SemaType *t = &pool_.back();
  t->mut_ = mut;
  t->elem = elem;
  t->arrayLen = len;
  t->structName = name;
  cache_.emplace(std::move(key), t);
  return t;
}
const SemaType *TypeTable::unit() {
  return intern(TypeKind::Unit, nullptr, 0, false, "");
}
const SemaType *TypeTable::unknown() {
  return intern(TypeKind::Unknown, nullptr, 0, false, "");
}
const SemaType *TypeTable::boolType() {
  return intern(TypeKind::Bool, nullptr, 0, false, "");
}
const SemaType *TypeTable::i32() {
  return intern(TypeKind::I32, nullptr, 0, false, "");
}
const SemaType *TypeTable::u32() {
  return intern(TypeKind::U32, nullptr, 0, false, "");
}
const SemaType *TypeTable::isize() {
  return intern(TypeKind::Isize, nullptr, 0, false, "");
}
const SemaType *TypeTable::usize() {
  return intern(TypeKind::Usize, nullptr, 0, false, "");
}
const SemaType *TypeTable::never() {
  return intern(TypeKind::Never, nullptr, 0, false, "");
}
const SemaType *TypeTable::structType(const std::string &name) {
  return intern(TypeKind::Struct, nullptr, 0, false, name);
}
const SemaType *TypeTable::arrayOf(const SemaType *elem, int64_t len) {
  return intern(TypeKind::Array, elem, len, false, "");
}
const SemaType *TypeTable::refTo(const SemaType *elem, bool mut) {
  return intern(TypeKind::Ref, elem, 0, mut, "");
}
const SemaType *TypeTable::boxOf(const SemaType *elem) {
  return intern(TypeKind::Box, elem, 0, false, "");
}
const SemaType *TypeTable::vecOf(const SemaType *elem) {
  return intern(TypeKind::Vec, elem, 0, false, "");
}
const SemaType *derefOneShared(const SemaType *t) {
  if (t == nullptr)
    return nullptr;
  if (t->kind != TypeKind::Ref)
    return t;
  if (t->mut_)
    return nullptr;
  return t->elem;
}
std::string describe(const SemaType *t) {
  if (t == nullptr)
    return "<error>";
  switch (t->kind) {
  case TypeKind::Unit:
    return "()";
  case TypeKind::Bool:
    return "bool";
  case TypeKind::I32:
    return "i32";
  case TypeKind::U32:
    return "u32";
  case TypeKind::Isize:
    return "isize";
  case TypeKind::Usize:
    return "usize";
  case TypeKind::Struct:
    return t->structName;
  case TypeKind::Array:
    return "[" + describe(t->elem) + "; " + std::to_string(t->arrayLen) + "]";
  case TypeKind::Ref:
    return (t->mut_ ? "&mut " : "&") + describe(t->elem);
  case TypeKind::Box:
    return "Box<" + describe(t->elem) + ">";
  case TypeKind::Vec:
    return "Vec<" + describe(t->elem) + ">";
  case TypeKind::Never:
    return "!";
  case TypeKind::Unknown:
    return "<?>";
  }
  return "?";
}
} 
