#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <tuple>
namespace rx::sema {
enum class TypeKind {
  Unit, Bool, I32, U32, Isize, Usize,
  Struct, Array, Ref, Box, Vec, Never, Unknown
};
struct SemaType {
  TypeKind kind ;
  bool mut_ = false ;
  const SemaType* elem = nullptr ;
  std::string structName ;
  int64_t arrayLen = 0 ;
  bool isInteger() const {
  return kind == TypeKind::I32 || kind == TypeKind::U32 ||
               kind == TypeKind::Isize || kind == TypeKind::Usize;
  }
  bool isScalar() const { return isInteger() || kind == TypeKind::Bool; }
  bool isReference() const { return kind == TypeKind::Ref; }
  explicit SemaType(TypeKind k) : kind(k) {}
};
class TypeTable {
public:
  const SemaType* unit();
  const SemaType* boolType();
  const SemaType* i32();
  const SemaType* u32();
  const SemaType* isize();
  const SemaType* usize();
  const SemaType* never();
  const SemaType* structType(const std::string& name);
  const SemaType* arrayOf(const SemaType* elem, int64_t len);
  const SemaType* refTo(const SemaType* elem, bool mut);
  const SemaType* boxOf(const SemaType* elem);
  const SemaType* vecOf(const SemaType* elem);
  const SemaType* unknown();
private:
  const SemaType* intern(TypeKind kind, const SemaType* elem, int64_t len, bool mut,
                         const std::string& name);

  std::deque<SemaType> pool_;
  std::map<std::tuple<int, const SemaType*, int64_t, bool, std::string>, const SemaType*> cache_;
};
const SemaType* derefOneShared(const SemaType* t);  
std::string describe(const SemaType* t);           
} // namespace rx::sema

