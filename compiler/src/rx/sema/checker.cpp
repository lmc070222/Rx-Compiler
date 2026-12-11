#include "checker.hpp"
#include "rx/ast.hpp"
#include "rx/sema/model.hpp"
#include "symbols.hpp"
#include "types.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <utility>
namespace rx::sema {
namespace {
std::optional<int64_t> parseIntegerLiteral(std::string s) {
  for (const char *suffix : {"i32", "u32", "isize", "usize"}) {
    size_t n = std::strlen(suffix);
    if (s.size() > n && s.compare(s.size() - n, n, suffix) == 0) {
      s.erase(s.size() - n);
      break;
    }
  }
  s.erase(std::remove(s.begin(), s.end(), '_'), s.end());
  int base = 10;
  if (s.size() > 2 && s[0] == '0') {
    if (s[1] == 'x') {
      base = 16;
      s = s.substr(2);
    } else if (s[1] == 'o') {
      base = 8;
      s = s.substr(2);
    } else if (s[1] == 'b') {
      base = 2;
      s = s.substr(2);
    }
  }
  size_t pos = 0;
  try {
    int64_t value = std::stoll(s, &pos, base);
    if (pos != s.size())
      return std::nullopt;
    return value;
  } catch (...) {
    return std::nullopt;
  }
}
bool endsWith(const std::string &s,
              const std::string &suffix) { // 判断suffix是不是s后缀
  return s.size() >= suffix.size() &&
         s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}
std::string intSuffixOf(const std::string &literal) { // 剥离整数类型后缀
  for (const char *suffix : {"isize", "usize", "i32", "u32"}) {
    if (endsWith(literal, suffix))
      return suffix;
  }
  return "";
}
bool literalFits(int64_t value, TypeKind kind,
                 bool allowMinMagnitude) { // 判断整数类型是否合法
  switch (kind) {
  case TypeKind::I32:
  case TypeKind::Isize: {
    const int64_t max = (int64_t{1} << 31) - 1;
    const int64_t minMagnitude = int64_t{1} << 31;
    return value >= 0 &&
           (value <= max || (allowMinMagnitude && value == minMagnitude));
  }
  case TypeKind::U32:
  case TypeKind::Usize:
    return value >= 0 && value <= (int64_t{1} << 32) - 1;
  default:
    return false;
  }
}
bool isProtectedTypeName(const std::string &n) {
  static const std::set<std::string> names = {
      "i32", "u32",  "isize", "usize",     "bool", "Box",
      "Vec", "Copy", "Clone", "PartialEq", "Eq"};
  return names.count(n) != 0;
}

bool isProtectedValueName(const std::string &n) {
  return n == "get_i32" || n == "print_i32" || n == "println_i32";
}
} // namespace
bool sema::SemanticChecker::check(const ast::Crate &crate) {
  exprTypes_.clear();
  resolutions_.clear();
  model_ = SemanticModel{};
  diags_.clear();
  global_ = std::make_unique<Scope>(nullptr);
  associated_.clear();
  implTargets_.clear();
  consts_.clear();
  exprTypes_.clear();
  resolutions_.clear();
  currentConstOwner_.clear();
  currentHasSelf_ = false;
  selfType_ = nullptr;
  seedBuiltins();
  for (const auto &item : crate.items) {
    declareItem(*item);
  }
  for (const auto &item : crate.items) {
    collectItem(*item);
  }
  checkDerives(crate);
  checkLayouts(crate);
  evaluateAllConstants();
  checkEntry(crate);
  for (const auto &item : crate.items) {
    if (item->kind == ast::NodeKind::Function) {
      checkBody(static_cast<const ast::Function &>(*item), nullptr);
    } else if (item->kind == ast::NodeKind::ImplBlock) {
      const auto &impl = static_cast<const ast::ImplBlock &>(*item);
      const SemaType *target = implTargets_[&impl];
      for (const auto &it : impl.items) {
        if (it->kind == ast::NodeKind::ImplFunction) {
          checkBody(*static_cast<const ast::ImplFunction &>(*it).function,
                    target);
        }
      }
    }
  }
  if (std::getenv("RX_DUMP_SYMBOLS") != nullptr) {
    debugDump();
  }
  model_.exprTypes = exprTypes_;
  model_.boolTypePtr = types_.boolType();
  model_.usizeTypePtr = types_.usize();
  model_.unitTypePtr = types_.unit();
  model_.i32TypePtr = types_.i32();
  model_.resolutions = resolutions_;
  model_.structs.clear();
  for (const auto &[name, sym] : global_->types()) {
    if (sym.kind == SymbolKind::Struct) {
      model_.structs.emplace(name, sym);
    }
  }
  model_.consts.clear();
  for (const auto &[key, info] : consts_) {
    if (info.state != 2) {
      continue;
    }
    ConstValue value;
    value.type = info.type;
    value.intValue = info.intValue;
    value.boolValue = info.boolValue;
    value.isBool = info.isBool;
    model_.consts.emplace(key, value);
  }
  return diags_.empty();
}
bool SemanticChecker::isUnknown(const SemaType *t) {
  return t != nullptr && t->kind == TypeKind::Unknown;
}
const SemaType *SemanticChecker::stripRefs(const SemaType *t) {
  while (t != nullptr && t->kind == TypeKind::Ref) {
    t = t->elem;
  }
  return t;
}
const SemaType *SemanticChecker::stripDeref(const SemaType *t) {
  while (t != nullptr &&
         (t->kind == TypeKind::Ref || t->kind == TypeKind::Box)) {
    t = t->elem;
  }
  return t;
}
bool SemanticChecker::canCoerce(
    const SemaType *actual, // 检查是否不需要显示转换就可以从actual到exp
    const SemaType *expected) const {
  if (actual == nullptr || expected == nullptr)
    return false;
  if (actual == expected)
    return true;
  if (isUnknown(actual) || isUnknown(expected))
    return true;
  if (actual->kind == TypeKind::Never)
    return true;
  if (expected->kind != TypeKind::Ref)
    return false;
  if (actual->kind != TypeKind::Ref)
    return false;
  if (expected->mut_ && !actual->mut_)
    return false;
  const SemaType *a = actual->elem;
  const SemaType *e = expected->elem;
  while (a != e) {
    if (a == nullptr)
      return false;
    if (a->kind == TypeKind::Box) {
      a = a->elem;
      continue;
    }
    if (a->kind == TypeKind::Ref) {
      if (a->mut_ && !expected->mut_)
        return false;
      a = a->elem;
      continue;
    }
    return false;
  }
  return true;
}
const SemaType *SemanticChecker::lub(const SemaType *a,
                                     const SemaType *b) { // 合并分支元素
  if (a == nullptr)
    return b;
  if (b == nullptr)
    return a;
  if (isUnknown(a))
    return b;
  if (isUnknown(b))
    return a;
  if (a->kind == TypeKind::Never)
    return b;
  if (b->kind == TypeKind::Never)
    return a;
  if (a == b)
    return a;
  if (a->kind == TypeKind::Ref && b->kind == TypeKind::Ref &&
      a->elem == b->elem) {
    return types_.refTo(a->elem, a->mut_ && b->mut_);
  }
  return nullptr;
}
const SemaType *SemanticChecker::expectType(const SemaType *actual,
                                            const SemaType *expected,
                                            const ast::Node &at) {
  if (actual == nullptr)
    return expected;
  if (expected == nullptr)
    return actual;
  if (isUnknown(actual) || isUnknown(expected))
    return actual;
  if (canCoerce(actual, expected)) {
    if (actual != expected) {
      model_.coercedTypes[&at] = actual;
    }
    return expected;
  }
  error(at, "type mismatch: expected " + describe(expected) + ", found " +
                describe(actual));
  return nullptr;
}
void SemanticChecker::error(const ast::Node &node, std::string msg) {
  diags_.push_back({node.span.startLine, node.span.startCol, std::move(msg)});
}
void SemanticChecker::seedBuiltins() { // 将内置函数和类型加入global_中
  const SemaType *i32 = types_.i32();
  Symbol getI32{SymbolKind::BuiltinFn, i32};
  global_->addValue("get_i32", std::move(getI32));
  Symbol printI32{SymbolKind::BuiltinFn, types_.unit()};
  printI32.paramTypes = {i32};
  global_->addValue("print_i32", printI32);
  global_->addValue("println_i32", std::move(printI32));
  global_->addType("i32", {SymbolKind::BuiltinType, types_.i32()});
  global_->addType("u32", {SymbolKind::BuiltinType, types_.u32()});
  global_->addType("isize", {SymbolKind::BuiltinType, types_.isize()});
  global_->addType("usize", {SymbolKind::BuiltinType, types_.usize()});
  global_->addType("bool", {SymbolKind::BuiltinType, types_.boolType()});
}
void SemanticChecker::declareItem(const ast::ItemNode &item) {
  switch (item.kind) {
  case ast::NodeKind::Function: {
    const auto &f = static_cast<const ast::Function &>(item);
    if (!global_->addValue(f.name, Symbol{SymbolKind::Function})) {
      error(f, "duplicate top-level function `" + f.name + "`");
    }
    break;
  }
  case ast::NodeKind::StructDef: {
    const auto &s = static_cast<const ast::StructDef &>(item);
    if (isProtectedTypeName(s.name)) {
      error(s, "protected type name `" + s.name + "`");
    }
    const SemaType *st = types_.structType(s.name);
    if (!global_->addType(s.name, Symbol{SymbolKind::Struct, st})) {
      error(s, "duplicate struct `" + s.name + "`");
    }
    break;
  }

  case ast::NodeKind::ConstItem: {
    const auto &c = static_cast<const ast::ConstItem &>(item);
    if (!global_->addValue(c.name, Symbol{SymbolKind::Const})) {
      error(c, "duplicate constant `" + c.name + "`");
    }
    recordConst(c, "", c.name);
    break;
  }
  case ast::NodeKind::ImplBlock: {
    const auto &impl = static_cast<const ast::ImplBlock &>(item);
    if (impl.type->kind == ast::NodeKind::PathType) {
      const auto &path = static_cast<const ast::PathType &>(*impl.type).path;
      if (path.segments.size() == 1) {
        const std::string owner = path.segments[0].ident;
        for (const auto &it : impl.items) {
          if (it->kind == ast::NodeKind::ImplConst) {
            const auto &c = *static_cast<const ast::ImplConst &>(*it).constant;
            recordConst(c, owner, owner + "::" + c.name);
          }
        }
      }
    }
    break;
  }

  default:
    break;
  }
}
void SemanticChecker::collectItem(const ast::ItemNode &item) {
  switch (item.kind) {
  case ast::NodeKind::Function:
    collectFunction(static_cast<const ast::Function &>(item), nullptr);
    break;
  case ast::NodeKind::StructDef:
    collectStruct(static_cast<const ast::StructDef &>(item));
    break;
  case ast::NodeKind::ConstItem:
    collectConst(static_cast<const ast::ConstItem &>(item));
    break;
  case ast::NodeKind::ImplBlock:
    collectImpl(static_cast<const ast::ImplBlock &>(item));
    break;
  case ast::NodeKind::UseDecl:
    break;
  default:
    break;
  }
}
void SemanticChecker::collectFunction(const ast::Function &f,
                                      const SemaType *selfType) {
  Symbol sym{SymbolKind::Function};
  sym.isMethod = selfType != nullptr;
  std::set<std::string> paramNames;
  for (const auto &p : f.params) {
    if (p->kind == ast::NodeKind::SelfParam) {
      if (selfType == nullptr) {
        error(*p, "a top-level function cannot have a receiver");
      } else {
        const auto &sp = static_cast<const ast::SelfParam &>(*p);
        sym.hasSelf = true;
        sym.selfRef = sp.reference;
        sym.selfMut = sp.mut_;
      }
      continue;
    }
    const auto &vp = static_cast<const ast::ValueParam &>(*p);
    if (!paramNames.insert(vp.binding.name).second) {
      error(vp, "duplicate parameter `" + vp.binding.name + "`");
    }
    if (isProtectedValueName(vp.binding.name)) {
      error(vp, "protected value name `" + vp.binding.name + "`");
    }
    const SemaType *t = resolveType(*vp.type);
    if (t != nullptr) {
      sym.paramTypes.push_back(t);
    }
  }
  const SemaType *ret =
      f.returnType ? resolveType(*f.returnType) : types_.unit();
  sym.type = ret ? ret : types_.unit();
  sym.decl = &f;
  FunctionInfo info;
  info.owner = (selfType != nullptr && selfType->kind == TypeKind::Struct)
                   ? selfType->structName
                   : "";
  info.hasSelf = sym.hasSelf;
  info.selfRef = sym.selfRef;
  info.selfMut = sym.selfMut;
  info.returnType = sym.type;
  info.paramTypes = sym.paramTypes;
  if (sym.hasSelf && selfType != nullptr) {
    info.selfType =
        sym.selfRef ? types_.refTo(selfType, sym.selfMut) : selfType;
  }
  model_.functions[&f] = std::move(info);
  if (selfType != nullptr) {
    const std::string key = selfType->structName + "::" + f.name;
    if (associated_.find(key) != associated_.end()) {
      error(f, "duplicate associated value `" + key + "`");
    } else {
      associated_[key] = std::move(sym);
    }
    return;
  }
  Symbol *slot = global_->lookupValueMutable(f.name);
  if (slot != nullptr && slot->kind == SymbolKind::Function) {
    *slot = std::move(sym);
  }
}
void SemanticChecker::collectStruct(const ast::StructDef &s) { // 收集结构体
  Symbol *registered = global_->lookupTypeMutable(s.name);
  if (registered == nullptr) {
    return;
  }
  const SemaType *saved = selfType_;
  selfType_ = registered->type;
  std::set<std::string> fieldNames;
  for (const auto &field : s.fields) {
    if (!fieldNames.insert(field->name).second) {
      error(*field, "duplicate field `" + field->name + "`");
    }
    const SemaType *ft = resolveType(*field->type);
    if (ft != nullptr) {
      registered->fields.push_back({field->name, ft});
    }
  }
  registered->derives = s.derives;
  selfType_ = saved;
}
void SemanticChecker::collectConst(const ast::ConstItem &c) {
  Symbol *slot = global_->lookupValueMutable(c.name);
  if (slot != nullptr && slot->kind == SymbolKind::Const) {
    slot->type = resolveType(*c.type);
  }
}
void SemanticChecker::collectImpl(const ast::ImplBlock &impl) {
  const SemaType *target = resolveType(*impl.type);
  if (target == nullptr) {
    return;
  }
  if (target->kind != TypeKind::Struct) {
    error(impl, "impl target must be a user struct");
    return;
  }
  implTargets_[&impl] = target;
  const SemaType *savedSelf = selfType_;
  selfType_ = target;
  for (const auto &item : impl.items) {
    if (item->kind == ast::NodeKind::ImplFunction) {
      collectFunction(*static_cast<const ast::ImplFunction &>(*item).function,
                      target);
    } else if (item->kind == ast::NodeKind::ImplConst) {
      const auto &c = *static_cast<const ast::ImplConst &>(*item).constant;
      Symbol sym{SymbolKind::Const, resolveType(*c.type)};
      const std::string key = target->structName + "::" + c.name;
      if (associated_.find(key) != associated_.end()) {
        error(c, "duplicate associated value `" + key + "`");
      } else {
        associated_[key] = std::move(sym);
      }
    }
  }
  selfType_ = savedSelf;
}
const SemaType *SemanticChecker::resolveType(
    const ast::TypeRefNode &t) { // 将typerefnode转化为sematype
  switch (t.kind) {
  case ast::NodeKind::UnitType:
    return types_.unit();
  case ast::NodeKind::ParenType:
    return resolveType(*static_cast<const ast::ParenType &>(t).inner);
  case ast::NodeKind::PathType:
    return resolveTypePath(static_cast<const ast::PathType &>(t).path);
  case ast::NodeKind::RefType: {
    const auto &r = static_cast<const ast::RefType &>(t);
    const SemaType *inner = resolveType(*r.inner);
    return inner ? types_.refTo(inner, r.mut_) : nullptr;
  }
  case ast::NodeKind::ArrayType: {
    const auto &a = static_cast<const ast::ArrayType &>(t);
    const SemaType *elem = resolveType(*a.elem);
    if (elem == nullptr) {
      return nullptr;
    }
    auto len = evalConstAsUsize(*a.len, "array length");
    return types_.arrayOf(elem, len ? *len : 0);
  }
  default:
    error(t, "unsupported type");
    return nullptr;
  }
}
const SemaType *SemanticChecker::resolveTypePath(const ast::TypePath &path) {
  if (path.segments.size() != 1) {
    error(path, "unsupported multi-segment type path");
    return nullptr;
  }
  const ast::TypePathSegment &seg = path.segments[0];
  const std::string &name = seg.ident;
  if (name != "Box" && name != "Vec") {
    for (const auto &a : seg.args) {
      if (a->kind == ast::NodeKind::TypeArg) {
        error(path, "type arguments are not supported for `" + name + "`");
        return nullptr;
      }
    }
  }
  if (name == "Self") {
    if (selfType_ == nullptr) {
      error(path, "`Self` outside an impl block");
      return nullptr;
    }
    return selfType_;
  }
  if (name == "Box" || name == "Vec") {
    if (seg.args.size() != 1 || seg.args[0]->kind != ast::NodeKind::TypeArg) {
      error(path, "`" + name + "` requires exactly one type argument");
      return nullptr;
    }
    const auto &arg = static_cast<const ast::TypeArg &>(*seg.args[0]);
    const SemaType *elem = resolveType(*arg.type);
    if (elem == nullptr) {
      return nullptr;
    }
    return name == "Box" ? types_.boxOf(elem) : types_.vecOf(elem);
  }
  const Symbol *sym = global_->lookupType(name);
  if (sym == nullptr) {
    error(path, "unresolved type `" + name + "`");
    return nullptr;
  }
  return sym->type;
}
std::optional<int64_t>
SemanticChecker::evalConstInt(const ast::ConstValueNode &v) {
  switch (v.kind) {
  case ast::NodeKind::IntConst:
    return parseIntegerLiteral(static_cast<const ast::IntConst &>(v).literal);
  case ast::NodeKind::BoolConst:
    return static_cast<const ast::BoolConst &>(v).value ? 1 : 0;
  case ast::NodeKind::NegConst: {
    auto m = evalConstInt(*static_cast<const ast::NegConst &>(v).magnitude);
    return m ? std::optional<int64_t>(-*m) : std::nullopt;
  }
  case ast::NodeKind::ParenConst:
    return evalConstInt(*static_cast<const ast::ParenConst &>(v).inner);
  case ast::NodeKind::PathConst:
    return std::nullopt;
  default:
    return std::nullopt;
  }
}
void SemanticChecker::checkEntry(const ast::Crate &crate) {
  const ast::Function *mainFn = nullptr;
  for (const auto &item : crate.items) {
    if (item->kind != ast::NodeKind::Function)
      continue;
    const auto &f = static_cast<const ast::Function &>(*item);
    if (f.name == "main") {
      mainFn = &f;
      break;
    }
  }
  if (mainFn == nullptr) {
    error(crate, "an executable needs a top-level main");
    return;
  }
  if (mainFn->hasGenericParams) {
    error(*mainFn, "main cannot have generic parameters");
  }
  if (!mainFn->params.empty()) {
    error(*mainFn, "main cannot have parameters");
  }
  bool unitReturn = mainFn->returnType == nullptr ||
                    mainFn->returnType->kind == ast::NodeKind::UnitType;
  if (!unitReturn) {
    error(*mainFn, "main must return unit");
  }
}
void SemanticChecker::debugDump() const {
  std::cerr << "[sema] global values:\n";
  for (const auto &[name, sym] : global_->values()) {
    std::cerr << "  value " << name << " : " << describe(sym.type)
              << (sym.paramTypes.empty() ? "" : " (fn)") << "\n";
  }
  std::cerr << "[sema] global types:\n";
  for (const auto &[name, sym] : global_->types()) {
    std::cerr << "  type " << name;
    if (sym.kind == SymbolKind::Struct) {
      std::cerr << " {";
      for (const auto &f : sym.fields) {
        std::cerr << " " << f.name << ": " << describe(f.type) << ";";
      }
      std::cerr << " }";
    }
    std::cerr << "\n";
  }
  std::cerr << "[sema] associated:\n";
  for (const auto &[name, sym] : associated_) {
    std::cerr << "  " << name << " : " << describe(sym.type) << "\n";
  }
}
const SemaType *SemanticChecker::checkBlock(const ast::Block &b, Scope &parent,
                                            const SemaType *expected) {
  Scope scope(&parent);
  bool diverged = false;
  const SemaType *lastValue = nullptr;
  const bool hasTail = b.tail != nullptr;
  const size_t n = b.stmts.size();
  for (size_t i = 0; i < n; i++) {
    const ast::StmtNode &stmt = *b.stmts[i];
    const bool isLast = (i + 1 == n);
    bool isTailish = false;
    const ast::ExprStmt *tailStmt = nullptr;
    if (!hasTail && isLast && stmt.kind == ast::NodeKind::ExprStmt) {
      const auto &es = static_cast<const ast::ExprStmt &>(stmt);
      if (!es.hasSemicolon) {
        isTailish = true;
        tailStmt = &es;
      }
    }
    const SemaType *t = isTailish ? checkExpr(*tailStmt->expr, scope, expected)
                                  : checkStmt(stmt, scope);
    if (t != nullptr && t->kind == TypeKind::Never) {
      diverged = true;
    }
    if (isTailish) {
      lastValue = t;
    }
    if (!isTailish && stmt.kind == ast::NodeKind::ExprStmt) {
      const auto &es = static_cast<const ast::ExprStmt &>(stmt);
      if (!es.hasSemicolon && t != nullptr && !isUnknown(t) &&
          t->kind != TypeKind::Unit && t->kind != TypeKind::Never) {
        error(es,
              "a non-final block statement without a semicolon must be unit");
      }
    }
  }
  if (hasTail) {
    // 即使块内已经有发散语句，也要继续检查 tail，保证不可达代码里的
    // 名称/类型错误仍然被报告；但 tail 不可达，块的类型应保持 Never。
    const SemaType *tailType = checkExpr(*b.tail, scope, expected);
    return diverged ? types_.never() : tailType;
  }
  if (lastValue != nullptr) {
    // 前面的语句已经发散时，最后的“块尾表达式”不可达；
    // 这时不能把它的类型（例如 i32）当成块类型，否则会让外层
    // divergent block 被错误地当成 unit/具体类型。
    return diverged ? types_.never() : lastValue;
  }
  return diverged ? types_.never() : types_.unit();
}

const SemaType *SemanticChecker::blockTailType(const ast::Block &b) const {
  const ast::ExprNode *tail = b.tail.get();
  if (tail == nullptr && !b.stmts.empty()) {
    const ast::StmtNode &last = *b.stmts.back();
    if (last.kind == ast::NodeKind::ExprStmt) {
      const auto &es = static_cast<const ast::ExprStmt &>(last);
      if (!es.hasSemicolon) {
        tail = es.expr.get();
      }
    }
  }
  if (tail == nullptr) {
    return nullptr;
  }
  auto it = exprTypes_.find(tail);
  return it == exprTypes_.end() ? nullptr : it->second;
}

const SemaType *SemanticChecker::checkStmt(const ast::StmtNode &s,
                                           Scope &scope) {
  switch (s.kind) {
  case ast::NodeKind::EmptyStmt:
    return types_.unit();
  case ast::NodeKind::LetStmt: {
    const auto &let = static_cast<const ast::LetStmt &>(s);
    const SemaType *expected =
        let.type != nullptr ? resolveType(*let.type) : nullptr;
    const SemaType *initType = checkExpr(*let.init, scope, expected);
    if (expected != nullptr) {
      expectType(initType, expected, *let.init);
    }
    checkMutableRefUse(*let.init, initType, expected, let, scope);
    if (isProtectedValueName(let.binding.name)) {
      error(let, "protected value name `" + let.binding.name + "`");
    }
    model_.letTypes[&let] = expected != nullptr ? expected : initType;
    scope.defineValue(let.binding.name,
                      Symbol{SymbolKind::Local,
                             expected != nullptr ? expected : initType,
                             let.binding.mut_});
    return types_.unit();
  }
  case ast::NodeKind::ExprStmt:
    return checkExpr(*static_cast<const ast::ExprStmt &>(s).expr, scope,
                     nullptr);
  default:
    return types_.unit();
  }
}
void SemanticChecker::checkBody(const ast::Function &f,
                                const SemaType *selfType) {
  const SemaType *savedSelf = selfType_;
  bool savedHasSelf = currentHasSelf_;
  const SemaType *savedReturn = currentReturnType_;
  selfType_ = selfType;
  bool hasSelf = false;
  bool selfMut = false;
  const SemaType *selfValueType = selfType;
  for (const auto &p : f.params) {
    if (p->kind == ast::NodeKind::SelfParam) {
      const auto &sp = static_cast<const ast::SelfParam &>(*p);
      hasSelf = true;
      selfValueType = sp.reference ? types_.refTo(selfType, sp.mut_) : selfType;
      selfMut = sp.mut_ && !sp.reference; // `mut self`
      break;
    }
  }
  currentHasSelf_ = hasSelf;
  currentReturnType_ =
      f.returnType ? resolveType(*f.returnType) : types_.unit();
  if (currentReturnType_ == nullptr) {
    currentReturnType_ = types_.unit();
  }
  loopStack_.clear();

  Scope params(global_.get());
  if (hasSelf) {
    params.defineValue("self",
                       Symbol{SymbolKind::Param, selfValueType, selfMut});
  }
  for (const auto &p : f.params) {
    if (p->kind == ast::NodeKind::SelfParam) {
      continue;
    }
    const auto &vp = static_cast<const ast::ValueParam &>(*p);
    params.defineValue(
        vp.binding.name,
        Symbol{SymbolKind::Param, resolveType(*vp.type), vp.binding.mut_});
  }
  const SemaType *bodyType = checkExpr(*f.body, params, currentReturnType_);
  expectType(bodyType, currentReturnType_, *f.body);
  selfType_ = savedSelf;
  currentHasSelf_ = savedHasSelf;
  currentReturnType_ = savedReturn;
  loopStack_.clear();
}
const SemaType *SemanticChecker::checkExpr(const ast::ExprNode &e, Scope &scope,
                                           const SemaType *expected) {
  const SemaType *t = checkExprImpl(e, scope, expected);
  exprTypes_[&e] = t;
  return t;
}
const SemaType *SemanticChecker::checkExprImpl(const ast::ExprNode &e,
                                               Scope &scope,
                                               const SemaType *expected) {
  switch (e.kind) {
  case ast::NodeKind::IntLit:
    return checkIntLit(static_cast<const ast::IntLit &>(e), expected, false);
  case ast::NodeKind::BoolLit:
    if (expected != nullptr && !isUnknown(expected) &&
        expected->kind != TypeKind::Bool) {
      error(e, "expected " + describe(expected) + ", found bool");
    }
    return types_.boolType();
  case ast::NodeKind::Unit:
    if (expected != nullptr && !isUnknown(expected) &&
        expected->kind != TypeKind::Unit) {
      error(e, "expected " + describe(expected) + ", found ()");
    }
    return types_.unit();
  case ast::NodeKind::Path: {
    const auto &p = static_cast<const ast::Path &>(e).path;
    const Symbol *sym = findValue(scope, p, false);
    if (sym == nullptr) {
      return types_.unknown();
    }
    Resolution r;
    r.kind = (sym->kind == SymbolKind::Const) ? ResolutionKind::Const
                                              : ResolutionKind::Value;
    // 局部/参数 Symbol 位于临时 Scope 中，check() 返回后会销毁；
    // 只记录源名字，避免 Resolution 中留下悬空指针。
    if (sym->kind == SymbolKind::Local || sym->kind == SymbolKind::Param) {
      r.name = p.segments[0].ident;
    } else {
      r.symbol = sym;
    }
    if (sym->decl != nullptr) {
      r.function = sym->decl;
      r.kind = ResolutionKind::Function;
    }
    annotate(e, std::move(r));
    // 函数/内建函数只能作为调用目标，不能作为普通值。
    if (sym->kind == SymbolKind::Function ||
        sym->kind == SymbolKind::BuiltinFn) {
      return types_.unknown();
    }
    return sym->type != nullptr ? sym->type : types_.unknown();
  }
  case ast::NodeKind::StructExpr:
    return checkStructExpr(static_cast<const ast::StructExpr &>(e), scope);
  case ast::NodeKind::StructFieldInit: {
    const auto &f = static_cast<const ast::StructFieldInit &>(e);
    return checkExpr(*f.value, scope, nullptr);
  }
  case ast::NodeKind::ArrayLit:
    return checkArrayLit(static_cast<const ast::ArrayLit &>(e), scope,
                         expected);
  case ast::NodeKind::ArrayRepeat:
    return checkArrayRepeat(static_cast<const ast::ArrayRepeat &>(e), scope,
                            expected);
  case ast::NodeKind::Unary:
    return checkUnary(static_cast<const ast::Unary &>(e), scope, expected);
  case ast::NodeKind::Binary:
    return checkBinary(static_cast<const ast::Binary &>(e), scope, expected);
  case ast::NodeKind::Assign:
    return checkAssign(static_cast<const ast::Assign &>(e), scope);
  case ast::NodeKind::Cast:
    return checkCast(static_cast<const ast::Cast &>(e), scope);
  case ast::NodeKind::Call:
    return checkCall(static_cast<const ast::Call &>(e), scope);
  case ast::NodeKind::MethodCall:
    return checkMethodCall(static_cast<const ast::MethodCall &>(e), scope);
  case ast::NodeKind::FieldExpr:
    return checkField(static_cast<const ast::FieldExpr &>(e), scope);
  case ast::NodeKind::Index:
    return checkIndex(static_cast<const ast::Index &>(e), scope);
  case ast::NodeKind::If:
    return checkIf(static_cast<const ast::If &>(e), scope, expected);
  case ast::NodeKind::Loop:
    return checkLoop(static_cast<const ast::Loop &>(e), scope, expected);
  case ast::NodeKind::While:
    return checkWhile(static_cast<const ast::While &>(e), scope);
  case ast::NodeKind::Break: {
    const auto &b = static_cast<const ast::Break &>(e);
    if (loopStack_.empty()) {
      error(e, "break outside a loop");
      if (b.value != nullptr) {
        checkExpr(*b.value, scope, nullptr);
      }
      return types_.never();
    }
    LoopCtx &ctx = loopStack_.back();
    if (ctx.isWhile && b.value != nullptr) {
      error(e, "while cannot accept a break value");
    }
    const SemaType *t = b.value != nullptr
                            ? checkExpr(*b.value, scope, ctx.expected)
                            : types_.unit();
    if (b.value != nullptr && ctx.expected != nullptr) {
      expectType(t, ctx.expected, *b.value);
    }
    ctx.breakTypes.push_back(t);
    ctx.sawBreak = true;
    return types_.never();
  }
  case ast::NodeKind::Continue:
    if (loopStack_.empty()) {
      error(e, "continue outside a loop");
    }
    return types_.never();
  case ast::NodeKind::Return: {
    const auto &r = static_cast<const ast::Return &>(e);
    if (r.value != nullptr) {
      const SemaType *t = checkExpr(*r.value, scope, currentReturnType_);
      expectType(t, currentReturnType_, *r.value);
    } else if (currentReturnType_ != nullptr &&
               !isUnknown(currentReturnType_) &&
               currentReturnType_->kind != TypeKind::Unit &&
               currentReturnType_->kind != TypeKind::Never) {
      error(e, "return value required");
    }
    return types_.never();
  }
  case ast::NodeKind::Block:
    return checkBlock(static_cast<const ast::Block &>(e), scope, expected);
  default:
    return types_.unknown();
  }
}
const SemaType *SemanticChecker::checkIntLit(const ast::IntLit &e,
                                             const SemaType *expected,
                                             bool allowMinMagnitude) {
  const std::string suffix = intSuffixOf(e.literal);
  const SemaType *type = nullptr;
  if (!suffix.empty()) {
    type = suffixType(suffix);
    if (expected != nullptr && !isUnknown(expected) && expected != type) {
      error(e, "integer literal suffix does not match expected type " +
                   describe(expected));
    }
  } else if (expected != nullptr && expected->isInteger()) {
    type = expected;
  } else if (expected != nullptr && !isUnknown(expected)) {
    error(e, "integer literal cannot be used as " + describe(expected));
    type = types_.unknown();
  } else {
    type = types_.i32();
  }
  auto value = parseIntegerLiteral(e.literal);
  if (value.has_value() && type != nullptr && !isUnknown(type) &&
      !literalFits(*value, type->kind, allowMinMagnitude)) {
    error(e, "integer literal out of range for " + describe(type));
  }
  return type;
}
const SemaType *SemanticChecker::suffixType(const std::string &suffix) {
  if (suffix == "i32")
    return types_.i32();
  if (suffix == "u32")
    return types_.u32();
  if (suffix == "isize")
    return types_.isize();
  if (suffix == "usize")
    return types_.usize();
  return nullptr;
}
const SemaType *SemanticChecker::checkUnary(const ast::Unary &e, Scope &scope,
                                            const SemaType *expected) {
  switch (e.op) {
  case ast::UnOp::NEG: {
    if (e.operand->kind == ast::NodeKind::IntLit) {
      const auto &lit = static_cast<const ast::IntLit &>(*e.operand);
      const SemaType *t = checkIntLit(lit, expected, true);
      if (t != nullptr && !isUnknown(t) && t->kind != TypeKind::I32 &&
          t->kind != TypeKind::Isize) {
        error(e, "unary minus is signed-only");
        return types_.unknown();
      }
      expectType(t, expected, e);
      return t;
    }
    const SemaType *operand = checkExpr(*e.operand, scope, nullptr);
    if (operand != nullptr && operand->kind == TypeKind::Ref && operand->mut_) {
      error(e, "mutable references cannot be used in arithmetic");
      return types_.unknown();
    }
    const SemaType *t = derefOneShared(operand);
    if (t == nullptr) {
      return types_.unknown();
    }
    if (isUnknown(t)) {
      return t;
    }
    if (t->kind != TypeKind::I32 && t->kind != TypeKind::Isize) {
      error(e, "unary minus is signed-only");
      return types_.unknown();
    }
    return expectType(t, expected, e);
  }
  case ast::UnOp::NOT: {
    const SemaType *t = derefOneShared(checkExpr(*e.operand, scope, nullptr));
    if (t == nullptr) {
      return types_.unknown();
    }
    if (isUnknown(t)) {
      return t;
    }
    if (t->kind == TypeKind::Bool || t->isInteger()) {
      return expectType(t, expected, e);
    }
    error(e, "`!` requires bool or integer, found " + describe(t));
    return types_.unknown();
  }
  case ast::UnOp::DEREF: {
    const SemaType *t = checkExpr(*e.operand, scope, nullptr);
    if (t == nullptr) {
      return types_.unknown();
    }
    if (isUnknown(t)) {
      return t;
    }
    if (t->kind == TypeKind::Ref || t->kind == TypeKind::Box) {
      return expectType(t->elem, expected, e);
    }
    error(e, "cannot dereference " + describe(t));
    return types_.unknown();
  }
  default: {
    const SemaType *t = checkExpr(*e.operand, scope, nullptr);
    if (t == nullptr) {
      return types_.unknown();
    }
    if (isUnknown(t)) {
      return t;
    }
    const bool mut = e.op == ast::UnOp::REF_MUT || e.op == ast::UnOp::REF2_MUT;
    if (mut && isPlaceExpr(*e.operand) && !placeWritable(*e.operand, scope)) {
      error(e, "cannot mutably borrow an immutable place");
    }
    const SemaType *r = types_.refTo(t, mut);
    if (e.op == ast::UnOp::REF2 || e.op == ast::UnOp::REF2_MUT) {
      r = types_.refTo(r, mut);
    }
    return expectType(r, expected, e);
  }
  }
}
const SemaType *SemanticChecker::checkBinary(const ast::Binary &e, Scope &scope,
                                             const SemaType *expected) {
  const ast::BinOp op = e.op;
  const bool arithmetic = op == ast::BinOp::ADD || op == ast::BinOp::SUB ||
                          op == ast::BinOp::MUL || op == ast::BinOp::DIV ||
                          op == ast::BinOp::REM;
  const bool bitwise = op == ast::BinOp::BITAND || op == ast::BinOp::BITOR ||
                       op == ast::BinOp::BITXOR;
  const bool shift = op == ast::BinOp::SHL || op == ast::BinOp::SHR;

  auto operandExpected = [&](const ast::ExprNode &operand) -> const SemaType * {
    return operand.kind == ast::NodeKind::IntLit ? expected : nullptr;
  };
  const SemaType *l = checkExpr(
      *e.lhs, scope,
      (arithmetic || bitwise || shift) ? operandExpected(*e.lhs) : nullptr);
  const SemaType *r =
      checkExpr(*e.rhs, scope,
                (arithmetic || bitwise) ? operandExpected(*e.rhs) : nullptr);
  if (arithmetic || bitwise || shift) {
    auto isMutRef = [](const SemaType *t) {
      return t != nullptr && t->kind == TypeKind::Ref && t->mut_;
    };
    if (isMutRef(l) || isMutRef(r)) {
      error(e, "mutable references cannot be used in arithmetic");
    }
    l = derefOneShared(l);
    r = derefOneShared(r);
  }
  if (l == nullptr || r == nullptr) {
    return types_.unknown();
  }
  if (isUnknown(l) || isUnknown(r)) {
    return types_.unknown();
  }
  auto bothIntegers = [&]() {
    if (!l->isInteger() || !r->isInteger()) {
      error(e, "arithmetic operands must be integers");
      return false;
    }
    return true;
  };
  switch (op) {
  case ast::BinOp::ADD:
  case ast::BinOp::SUB:
  case ast::BinOp::MUL:
  case ast::BinOp::DIV:
  case ast::BinOp::REM:
    if (!bothIntegers())
      return types_.unknown();
    if (l != r) {
      error(e, "operand types must match");
      return types_.unknown();
    }
    return expectType(l, expected, e);
  case ast::BinOp::BITAND:
  case ast::BinOp::BITOR:
  case ast::BinOp::BITXOR:
    if (l != r) {
      error(e, "operand types must match");
      return types_.unknown();
    }
    if (!l->isInteger() && l->kind != TypeKind::Bool) {
      error(e, "bitwise operands must be integers or bool");
      return types_.unknown();
    }
    return expectType(l, expected, e);
  case ast::BinOp::ANDAND:
  case ast::BinOp::OROR:
    if (l->kind != TypeKind::Bool || r->kind != TypeKind::Bool) {
      error(e, "lazy operators require bool");
      return types_.unknown();
    }
    return expectType(types_.boolType(), expected, e);
  case ast::BinOp::EQ:
  case ast::BinOp::NE:
    if (l != r) {
      error(e, "equality operands must have the same type");
      return types_.unknown();
    }
    if (!isPartialEq(l)) {
      error(e, "type does not implement PartialEq: " + describe(l));
    }
    return types_.boolType();
  case ast::BinOp::LT:
  case ast::BinOp::LE:
  case ast::BinOp::GT:
  case ast::BinOp::GE:
    // 排序只允许右操作数向左操作数的类型强制（可变左操作数不能变成共享）
    if (!(l == r || canCoerce(r, l))) {
      error(e, "comparison operands must have the same type");
      return types_.unknown();
    }
    return types_.boolType();
  case ast::BinOp::SHL:
  case ast::BinOp::SHR:
    if (!l->isInteger()) {
      error(e, "shift-left operand must be an integer");
      return types_.unknown();
    }
    if (!r->isInteger()) {
      error(e, "shift count must be an integer");
      return types_.unknown();
    }
    return expectType(l, expected, e);
  }
  return types_.unknown();
}
const SemaType *SemanticChecker::checkAssign(const ast::Assign &e,
                                             Scope &scope) {
  const SemaType *lhs = checkExpr(*e.lhs, scope, nullptr);
  if (!isPlaceExpr(*e.lhs)) {
    error(e, "assignment destination is not a place");
  } else if (!isMutablePlace(*e.lhs, scope)) {
    error(e, "cannot assign to an immutable place");
  }

  if (e.op == ast::AssignOp::ASSIGN) {
    const SemaType *rhs = checkExpr(*e.rhs, scope, lhs);
    if (lhs != nullptr && rhs != nullptr) {
      expectType(rhs, lhs, *e.rhs);
    }
    return types_.unit();
  }
  const SemaType *rhs = derefOneShared(checkExpr(*e.rhs, scope, nullptr));
  if (lhs == nullptr || isUnknown(lhs)) {
    return types_.unit();
  }
  if (rhs != nullptr && isUnknown(rhs)) {
    return types_.unit();
  }
  const bool shiftOp = e.op == ast::AssignOp::SHL || e.op == ast::AssignOp::SHR;
  const bool bitOp = e.op == ast::AssignOp::BITAND ||
                     e.op == ast::AssignOp::BITOR ||
                     e.op == ast::AssignOp::BITXOR;
  if (shiftOp) {
    if (!lhs->isInteger()) {
      error(e, "compound shift destination must be an integer");
      return types_.unit();
    }
    if (rhs != nullptr && !rhs->isInteger()) {
      error(e, "shift count must be an integer");
    }
    return types_.unit();
  }
  if (bitOp && lhs->kind == TypeKind::Bool) {
    if (rhs != nullptr && rhs->kind != TypeKind::Bool) {
      error(e, "operand types must match");
    }
    return types_.unit();
  }
  if (!lhs->isInteger()) {
    error(e, "compound assignment requires an integer destination");
    return types_.unit();
  }
  if (rhs != nullptr && rhs != lhs) {
    error(e, "operand types must match");
  }
  return types_.unit();
}
const SemaType *SemanticChecker::checkCast(const ast::Cast &e, Scope &scope) {
  const SemaType *src = checkExpr(*e.expr, scope, nullptr);
  const SemaType *target = resolveType(*e.type);
  if (target == nullptr) {
    return types_.unknown();
  }
  if (src == nullptr || isUnknown(src)) {
    return target;
  }
  const bool srcOk = src->isInteger() || src->kind == TypeKind::Bool;
  const bool targetOk = target->isInteger() || target->kind == TypeKind::Bool;
  if (!srcOk || !targetOk) {
    error(e,
          "unsupported cast from " + describe(src) + " to " + describe(target));
    return target;
  }
  if (target->kind == TypeKind::Bool && src->kind != TypeKind::Bool) {
    error(e, "integer-to-bool cast is unsupported");
    return target;
  }
  return target;
}
const SemaType *SemanticChecker::checkCall(const ast::Call &e, Scope &scope) {
  // M3.1 3.4：记录成功的调用解析，供 IRGen 直接查询，避免重新按名字猜。
  auto markCall = [&](ResolutionKind kind, const Symbol *sym = nullptr,
                      std::string name = {}) {
    Resolution r;
    r.kind = kind;
    r.symbol = sym;
    if (sym != nullptr) {
      r.function = sym->decl;
    }
    r.name = std::move(name);
    annotate(e, std::move(r));
  };

  if (e.callee->kind == ast::NodeKind::Path) {
    const auto &path = static_cast<const ast::Path &>(*e.callee).path;
    if (path.segments.size() > 1) {
      const std::string &first = path.segments[0].ident;
      const std::string &second = path.segments[1].ident;
      const bool box = first == "Box";
      const bool vec = first == "Vec";
      if (box || vec) {
        if (path.segments[0].args.size() != 1 ||
            path.segments[0].args[0]->kind != ast::NodeKind::TypeArg) {
          error(path, "`" + first + "` requires exactly one type argument");
          for (const auto &a : e.args) {
            checkExpr(*a, scope, nullptr);
          }
          return types_.unknown();
        }
        const auto &arg =
            static_cast<const ast::TypeArg &>(*path.segments[0].args[0]);
        const SemaType *elem = resolveType(*arg.type);
        if (elem == nullptr) {
          elem = types_.unknown();
        }
        const SemaType *container =
            box ? types_.boxOf(elem) : types_.vecOf(elem);
        if (second == "new") {
          if (box) {
            if (e.args.size() != 1) {
              error(e, "Box::new takes exactly one argument");
              for (const auto &a : e.args) {
                checkExpr(*a, scope, nullptr);
              }
            } else {
              expectType(checkExpr(*e.args[0], scope, elem), elem, *e.args[0]);
            }
            markCall(ResolutionKind::BoxNew, nullptr, second);
            return container;
          }
          if (!e.args.empty()) {
            error(e, "Vec::new takes no arguments");
            for (const auto &a : e.args) {
              checkExpr(*a, scope, nullptr);
            }
          }
          markCall(ResolutionKind::VecNew, nullptr, second);
          return container;
        }
        const SemaType *selfShared = types_.refTo(container, false);
        const SemaType *selfMutRef = types_.refTo(container, true);
        if (second == "clone") {
          if (!isClone(elem)) {
            error(e, "clone requires element type to be Clone");
          }
          if (e.args.size() != 1) {
            error(e, "clone takes exactly one argument");
            for (const auto &a : e.args) {
              checkExpr(*a, scope, nullptr);
            }
          } else {
            expectType(checkExpr(*e.args[0], scope, selfShared), selfShared,
                       *e.args[0]);
          }
          markCall(box ? ResolutionKind::BoxClone : ResolutionKind::VecMethod,
                   nullptr, second);
          return container;
        }
        if (!box && second == "push") {
          if (e.args.size() != 2) {
            error(e, "push expects a receiver and one argument");
            for (const auto &a : e.args) {
              checkExpr(*a, scope, nullptr);
            }
          } else {
            expectType(checkExpr(*e.args[0], scope, selfMutRef), selfMutRef,
                       *e.args[0]);
            expectType(checkExpr(*e.args[1], scope, elem), elem, *e.args[1]);
          }
          markCall(ResolutionKind::VecMethod, nullptr, second);
          return types_.unit();
        }
        if (!box && second == "remove") {
          if (e.args.size() != 2) {
            error(e, "remove expects a receiver and an index");
            for (const auto &a : e.args) {
              checkExpr(*a, scope, nullptr);
            }
          } else {
            expectType(checkExpr(*e.args[0], scope, selfMutRef), selfMutRef,
                       *e.args[0]);
            expectType(checkExpr(*e.args[1], scope, types_.usize()),
                       types_.usize(), *e.args[1]);
          }
          markCall(ResolutionKind::VecMethod, nullptr, second);
          return elem;
        }
        if (!box && second == "len") {
          if (e.args.size() != 1) {
            error(e, "len takes exactly one receiver");
            for (const auto &a : e.args) {
              checkExpr(*a, scope, nullptr);
            }
          } else {
            expectType(checkExpr(*e.args[0], scope, selfShared), selfShared,
                       *e.args[0]);
          }
          markCall(ResolutionKind::VecMethod, nullptr, second);
          return types_.usize();
        }
        for (const auto &a : e.args) {
          checkExpr(*a, scope, nullptr);
        }
        return types_.unknown();
      }

      std::string typeName = first;
      const SemaType *structType = nullptr;
      if (first == "Self") {
        if (selfType_ == nullptr) {
          error(path, "`Self` outside an impl block");
          for (const auto &a : e.args) {
            checkExpr(*a, scope, nullptr);
          }
          return types_.unknown();
        }
        typeName = selfType_->structName;
        structType = selfType_;
      } else {
        const Symbol *ty = global_->lookupType(first);
        if (ty == nullptr || ty->kind != SymbolKind::Struct) {
          error(path, "unresolved struct `" + first + "`");
          for (const auto &a : e.args) {
            checkExpr(*a, scope, nullptr);
          }
          return types_.unknown();
        }
        structType = ty->type;
      }
      for (const auto &a : path.segments[0].args) {
        if (a->kind == ast::NodeKind::TypeArg) {
          error(path, "structs have no type parameters");
          for (const auto &arg : e.args) {
            checkExpr(*arg, scope, nullptr);
          }
          return types_.unknown();
        }
      }
      const std::string key = typeName + "::" + second;
      auto it = associated_.find(key);
      if (it != associated_.end()) {
        const Symbol &sym = it->second;
        if (sym.kind == SymbolKind::Const) {
          error(e, "associated constant `" + key + "` is not callable");
          for (const auto &a : e.args) {
            checkExpr(*a, scope, nullptr);
          }
          return types_.unknown();
        }
        std::vector<const SemaType *> expected;
        if (sym.hasSelf) {
          expected.push_back(sym.selfRef ? types_.refTo(structType, sym.selfMut)
                                         : structType);
        }
        for (const auto *t : sym.paramTypes) {
          expected.push_back(t);
        }
        if (expected.size() != e.args.size()) {
          error(e, "wrong number of arguments: expected " +
                       std::to_string(expected.size()) + ", found " +
                       std::to_string(e.args.size()));
          for (const auto &a : e.args) {
            checkExpr(*a, scope, nullptr);
          }
        } else {
          for (size_t i = 0; i < e.args.size(); i++) {
            const SemaType *t = checkExpr(*e.args[i], scope, expected[i]);
            expectType(t, expected[i], *e.args[i]);
            checkMutableRefUse(*e.args[i], t, expected[i], *e.args[i], scope);
          }
        }
        markCall(ResolutionKind::AssocFunction, &sym, second);
        return sym.type != nullptr ? sym.type : types_.unit();
      }
      if (second == "clone" && isClone(structType)) {
        const SemaType *selfShared = types_.refTo(structType, false);
        if (e.args.size() != 1) {
          error(e, "clone takes exactly one argument");
          for (const auto &a : e.args) {
            checkExpr(*a, scope, nullptr);
          }
        } else {
          expectType(checkExpr(*e.args[0], scope, selfShared), selfShared,
                     *e.args[0]);
        }
        markCall(ResolutionKind::DerivedClone, nullptr, "clone");
        return structType;
      }
      error(e, "no matching associated function `" + key + "`");
      for (const auto &a : e.args) {
        checkExpr(*a, scope, nullptr);
      }
      return types_.unknown();
    }

    for (const auto &a : path.segments[0].args) {
      if (a->kind == ast::NodeKind::TypeArg) {
        error(path, "functions have no type parameters");
        for (const auto &arg : e.args) {
          checkExpr(*arg, scope, nullptr);
        }
        return types_.unknown();
      }
    }
    const Symbol *sym = findValue(scope, path, true);
    if (sym == nullptr) {
      return types_.unknown();
    }
    if (sym->paramTypes.size() != e.args.size()) {
      error(e, "wrong number of arguments: expected " +
                   std::to_string(sym->paramTypes.size()) + ", found " +
                   std::to_string(e.args.size()));
      for (const auto &a : e.args) {
        checkExpr(*a, scope, nullptr);
      }
    } else {
      for (size_t i = 0; i < e.args.size(); i++) {
        const SemaType *t = checkExpr(*e.args[i], scope, sym->paramTypes[i]);
        expectType(t, sym->paramTypes[i], *e.args[i]);
        checkMutableRefUse(*e.args[i], t, sym->paramTypes[i], *e.args[i],
                           scope);
      }
    }
    if (sym->kind == SymbolKind::BuiltinFn) {
      markCall(ResolutionKind::BuiltinIo, sym, path.segments[0].ident);
    } else {
      markCall(ResolutionKind::Function, sym);
    }
    return sym->type != nullptr ? sym->type : types_.unit();
  }
  checkExpr(*e.callee, scope, nullptr);
  for (const auto &a : e.args) {
    checkExpr(*a, scope, nullptr);
  }
  return types_.unknown();
}

const SemaType *SemanticChecker::checkMethodCall(const ast::MethodCall &e,
                                                 Scope &scope) {
  const SemaType *recv = checkExpr(*e.receiver, scope, nullptr);
  for (const auto &g : e.turbofish) {
    if (g->kind == ast::NodeKind::TypeArg) {
      error(e, "methods have no type parameters");
    }
  }
  const std::string &name = e.name;

  auto checkArgs = [&](const std::vector<const SemaType *> &expected) {
    if (expected.size() != e.args.size()) {
      error(e, "wrong number of arguments: expected " +
                   std::to_string(expected.size()) + ", found " +
                   std::to_string(e.args.size()));
      for (const auto &a : e.args) {
        checkExpr(*a, scope, nullptr);
      }
      return;
    }
    for (size_t i = 0; i < e.args.size(); i++) {
      expectType(checkExpr(*e.args[i], scope, expected[i]), expected[i],
                 *e.args[i]);
    }
  };

  // M3.1 3.4：点调用成功后记录方法/内建解析，供 IRGen 分派。
  auto markMethod = [&](ResolutionKind kind, const Symbol *sym = nullptr,
                        std::string name = {}) {
    Resolution r;
    r.kind = kind;
    r.symbol = sym;
    if (sym != nullptr) {
      r.function = sym->decl;
    }
    r.name = std::move(name);
    annotate(e, std::move(r));
  };

  if (recv == nullptr || isUnknown(recv)) {
    for (const auto &a : e.args) {
      checkExpr(*a, scope, nullptr);
    }
    return types_.unknown();
  }

  auto vecMethods = [&](const SemaType *vecType) -> const SemaType * {
    const SemaType *elem = vecType->elem;
    if (name == "len") {
      checkArgs({});
      markMethod(ResolutionKind::VecMethod, nullptr, name);
      return types_.usize();
    }
    if (name == "is_empty") {
      checkArgs({});
      markMethod(ResolutionKind::VecMethod, nullptr, name);
      return types_.boolType();
    }
    if (name == "push") {
      if (!receiverMutable(*e.receiver, recv, scope)) {
        error(e, "push requires mutable access");
      }
      checkArgs({elem});
      markMethod(ResolutionKind::VecMethod, nullptr, name);
      return types_.unit();
    }
    if (name == "remove") {
      if (!receiverMutable(*e.receiver, recv, scope)) {
        error(e, "remove requires mutable access");
      }
      checkArgs({types_.usize()});
      markMethod(ResolutionKind::VecMethod, nullptr, name);
      return elem;
    }
    if (name == "clone") {
      if (!isClone(elem)) {
        error(e, "clone requires element type to be Clone");
      }
      checkArgs({});
      markMethod(ResolutionKind::VecMethod, nullptr, name);
      return vecType;
    }
    return nullptr;
  };

  // 引用先剥掉（保留 Box/Vec 供容器方法优先匹配）
  const SemaType *refBase = stripRefs(recv);
  if (refBase != nullptr && refBase->kind == TypeKind::Vec) {
    const SemaType *r = vecMethods(refBase);
    if (r != nullptr) {
      return r;
    }
  }
  if (refBase != nullptr && refBase->kind == TypeKind::Box && name == "clone") {
    if (!isClone(refBase->elem)) {
      error(e, "clone requires element type to be Clone");
    }
    checkArgs({});
    markMethod(ResolutionKind::BoxClone, nullptr, name);
    return refBase;
  }

  const SemaType *base = stripDeref(recv);
  if (base != nullptr && base->kind == TypeKind::Struct) {
    const std::string key = base->structName + "::" + name;
    auto it = associated_.find(key);
    if (it != associated_.end() && it->second.kind == SymbolKind::Function) {
      const Symbol &sym = it->second;
      if (!sym.hasSelf) {
        error(e, "associated function `" + key + "` is not a dot-call method");
        for (const auto &a : e.args) {
          checkExpr(*a, scope, nullptr);
        }
        return types_.unknown();
      }
      if (sym.selfMut && !receiverMutable(*e.receiver, recv, scope)) {
        error(e, "mutable receiver requires a mutable place");
      }
      checkArgs(sym.paramTypes);
      for (size_t i = 0; i < e.args.size() && i < sym.paramTypes.size(); i++) {
        auto it2 = exprTypes_.find(e.args[i].get());
        if (it2 != exprTypes_.end()) {
          checkMutableRefUse(*e.args[i], it2->second, sym.paramTypes[i],
                             *e.args[i], scope);
        }
      }
      markMethod(ResolutionKind::Method, &sym, name);
      return sym.type != nullptr ? sym.type : types_.unit();
    }
  }

  if (base != nullptr && base->kind == TypeKind::Vec) {
    const SemaType *r = vecMethods(base);
    if (r != nullptr) {
      return r;
    }
  }

  if (base != nullptr && base->kind == TypeKind::Array && name == "len") {
    checkArgs({});
    markMethod(ResolutionKind::ArrayLen, nullptr, name);
    return types_.usize();
  }

  if (name == "clone" && e.args.empty()) {
    if (base != nullptr && base->kind == TypeKind::Struct && isClone(base)) {
      markMethod(ResolutionKind::DerivedClone, nullptr, "clone");
      return base;
    }
    if (recv->kind == TypeKind::Ref && !recv->mut_) {
      markMethod(ResolutionKind::DerivedClone, nullptr, "ref");
      return recv; // 共享引用克隆自身（即使目标类型不可克隆）
    }
    if (recv->kind == TypeKind::Ref && recv->mut_) {
      error(e, "mutable references cannot be cloned");
      return types_.unknown();
    }
    if (isClone(recv)) {
      markMethod(ResolutionKind::DerivedClone, nullptr, "clone");
      return recv;
    }
    error(e, "clone is not available for " + describe(recv));
    return types_.unknown();
  }

  error(e, "no matching method `" + name + "`");
  for (const auto &a : e.args) {
    checkExpr(*a, scope, nullptr);
  }
  return types_.unknown();
}

const SemaType *SemanticChecker::checkStructExpr(const ast::StructExpr &e,
                                                 Scope &scope) {
  const Symbol *sym = findStructSymbol(e.path);
  if (sym == nullptr || sym->kind != SymbolKind::Struct) {
    for (const auto &f : e.fields) {
      checkExpr(*f->value, scope, nullptr);
    }
    return types_.unknown();
  }
  std::set<std::string> initNames;
  for (const auto &f : e.fields) {
    const SemaType *fieldType = nullptr;
    for (const auto &decl : sym->fields) {
      if (decl.name == f->name) {
        fieldType = decl.type;
        break;
      }
    }
    if (fieldType == nullptr) {
      error(*f, "unknown initializer field `" + f->name + "`");
    } else if (!initNames.insert(f->name).second) {
      error(*f, "duplicate initializer field `" + f->name + "`");
    }
    const SemaType *t = checkExpr(*f->value, scope, fieldType);
    if (fieldType != nullptr) {
      expectType(t, fieldType, *f->value);
    }
  }
  for (const auto &decl : sym->fields) {
    if (initNames.find(decl.name) == initNames.end()) {
      error(e, "missing struct initializer field `" + decl.name + "`");
    }
  }
  return sym->type;
}
const SemaType *SemanticChecker::checkArrayLit(
    const ast::ArrayLit &e, Scope &scope,
    const SemaType *expected) { // 检查数组字面量表达式 [e1, e2, ...]
  const SemaType *elemExpected = nullptr;
  if (expected != nullptr && !isUnknown(expected) &&
      expected->kind == TypeKind::Array) {
    elemExpected = expected->elem;
    if (expected->arrayLen != (int64_t)e.elems.size()) {
      error(e, "array length mismatch: expected " +
                   std::to_string(expected->arrayLen) + ", found " +
                   std::to_string(e.elems.size()));
    }
  }
  const SemaType *elem = elemExpected;
  for (const auto &x : e.elems) {
    const SemaType *t = checkExpr(*x, scope, elemExpected);
    if (elemExpected != nullptr) {
      expectType(t, elemExpected, *x);
      continue;
    }
    const SemaType *merged = lub(elem, t);
    elem = merged != nullptr ? merged : types_.unknown();
  }
  if (elem == nullptr) {
    return types_.unknown();
  }
  return types_.arrayOf(elem, (int64_t)e.elems.size());
}
const SemaType *SemanticChecker::checkArrayRepeat(const ast::ArrayRepeat &e,
                                                  Scope &scope,
                                                  const SemaType *expected) {
  const SemaType *elemExpected = nullptr;
  if (expected != nullptr && !isUnknown(expected) &&
      expected->kind == TypeKind::Array) {
    elemExpected = expected->elem;
  }
  const SemaType *elem = checkExpr(*e.elem, scope, elemExpected);
  if (elemExpected != nullptr) {
    expectType(elem, elemExpected, *e.elem);
  }
  if (elem == nullptr) {
    elem = types_.unknown();
  }
  auto len = evalConstAsUsize(*e.count, "repeat count");
  if (expected != nullptr && !isUnknown(expected) &&
      expected->kind == TypeKind::Array && len.has_value() &&
      expected->arrayLen != *len) {
    error(e, "array length mismatch: expected " +
                 std::to_string(expected->arrayLen) + ", found " +
                 std::to_string(*len));
  }
  if (len.has_value() && *len > 1 && !isCopy(elem)) {
    error(e, "repeating more than once requires Copy");
  }
  return types_.arrayOf(elem, len ? *len : 0);
}
const SemaType *SemanticChecker::checkField(const ast::FieldExpr &e,
                                            Scope &scope) {
  const SemaType *recv = checkExpr(*e.receiver, scope, nullptr);
  const SemaType *t = stripDeref(recv);
  if (t == nullptr || isUnknown(t) || t->kind != TypeKind::Struct) {
    return types_.unknown();
  }
  const Symbol *sym = global_->lookupType(t->structName);
  if (sym == nullptr) {
    return types_.unknown();
  }
  for (size_t i = 0; i < sym->fields.size(); i++) {
    const auto &field = sym->fields[i];
    if (field.name == e.name) {
      Resolution r;
      r.kind = ResolutionKind::Field;
      r.fieldIndex = static_cast<int>(i);
      annotate(e, std::move(r));
      return field.type;
    }
  }
  error(e, "unknown field `" + e.name + "`");
  return types_.unknown();
}
const SemaType *SemanticChecker::checkIndex(const ast::Index &e, Scope &scope) {
  const SemaType *recv = checkExpr(*e.receiver, scope, nullptr);
  const SemaType *idx = checkExpr(*e.index, scope, types_.usize());
  if (idx != nullptr && !isUnknown(idx) && idx->kind != TypeKind::Usize) {
    error(e, "index must be usize, found " + describe(idx));
  }
  const SemaType *t = stripDeref(recv);
  if (t == nullptr || isUnknown(t)) {
    return types_.unknown();
  }
  if (t->kind == TypeKind::Array || t->kind == TypeKind::Vec) {
    return t->elem;
  }
  error(e, "type is not indexable: " + describe(t));
  return types_.unknown();
}
const SemaType *SemanticChecker::checkCondition(const ast::ExprNode &e,
                                                Scope &scope,
                                                const SemaType *expected) {
  std::vector<LoopCtx> saved = std::move(loopStack_);
  loopStack_.clear();
  const SemaType *t = checkExpr(e, scope, expected);
  loopStack_ = std::move(saved);
  return t;
}
const SemaType *SemanticChecker::checkIf(const ast::If &e, Scope &scope,
                                         const SemaType *expected) {
  const SemaType *cond = checkCondition(*e.cond, scope, types_.boolType());
  if (cond != nullptr && !isUnknown(cond) && cond->kind != TypeKind::Bool) {
    error(e, "condition must be bool, found " + describe(cond));
  }
  const SemaType *thenType = checkBlock(*e.then_, scope, expected);
  if (e.else_ == nullptr) {
    if (thenType != nullptr && !isUnknown(thenType) &&
        thenType->kind != TypeKind::Unit && thenType->kind != TypeKind::Never) {
      error(e, "if without else requires a unit consequent");
    }
    return types_.unit();
  }
  const SemaType *elseType = checkExpr(*e.else_, scope, expected);
  if (expected != nullptr && !isUnknown(expected)) {
    return expected;
  }
  const SemaType *merged = lub(thenType, elseType);
  if (merged != nullptr) {
    return merged;
  }
  return types_.unknown();
}
const SemaType *SemanticChecker::checkLoop(const ast::Loop &e, Scope &scope,
                                           const SemaType *expected) {
  loopStack_.push_back(LoopCtx{false, expected, {}, false});
  const SemaType *bodyType = checkBlock(*e.body, scope, nullptr);
  LoopCtx ctx = std::move(loopStack_.back());
  loopStack_.pop_back();
  if (bodyType != nullptr && !isUnknown(bodyType) &&
      bodyType->kind != TypeKind::Unit && bodyType->kind != TypeKind::Never) {
    error(e, "loop body must be unit");
  }
  // 发散块可能被推断为 Never，但循环体的语法尾表达式仍必须满足 unit：
  // loop { return; 42 } 中的 42 虽然不可达，也不能把非 unit 尾值带进 body。
  if (bodyType != nullptr && bodyType->kind == TypeKind::Never) {
    const SemaType *tail = blockTailType(*e.body);
    if (tail != nullptr && !isUnknown(tail) && tail->kind != TypeKind::Unit &&
        tail->kind != TypeKind::Never) {
      error(*e.body, "loop body has an unreachable non-unit tail expression");
    }
  }
  if (expected != nullptr && !isUnknown(expected)) {
    return expected;
  }
  if (!ctx.sawBreak) {
    return types_.never();
  }
  const SemaType *merged = nullptr;
  for (const SemaType *t : ctx.breakTypes) {
    merged = lub(merged, t);
    if (merged == nullptr) {
      return types_.unknown();
    }
  }
  return merged != nullptr ? merged : types_.unknown();
}
const SemaType *SemanticChecker::checkWhile(const ast::While &e, Scope &scope) {
  const SemaType *cond = checkCondition(*e.cond, scope, types_.boolType());
  if (cond != nullptr && !isUnknown(cond) && cond->kind != TypeKind::Bool) {
    error(e, "condition must be bool, found " + describe(cond));
  }
  loopStack_.push_back(LoopCtx{true, types_.unit(), {}, false});
  const SemaType *bodyType = checkBlock(*e.body, scope, nullptr);
  loopStack_.pop_back();
  if (bodyType != nullptr && !isUnknown(bodyType) &&
      bodyType->kind != TypeKind::Unit && bodyType->kind != TypeKind::Never) {
    error(e, "while body must be unit");
  }
  // 与 loop 相同：不可达的非 unit 尾表达式也必须拒绝。
  if (bodyType != nullptr && bodyType->kind == TypeKind::Never) {
    const SemaType *tail = blockTailType(*e.body);
    if (tail != nullptr && !isUnknown(tail) && tail->kind != TypeKind::Unit &&
        tail->kind != TypeKind::Never) {
      error(*e.body, "while body has an unreachable non-unit tail expression");
    }
  }
  return types_.unit();
}
const Symbol *SemanticChecker::findValue(Scope &scope, const ast::TypePath &p,
                                         bool asCallee) {
  if (p.segments.empty()) {
    return nullptr;
  }
  const std::string &first = p.segments[0].ident;

  if (first == "self") {
    if (!currentHasSelf_) {
      error(p, "`self` outside a method");
      return nullptr;
    }
    return scope.lookupValue("self");
  }
  if (p.segments.size() > 1) {
    if (first == "Self") {
      if (selfType_ == nullptr) {
        error(p, "`Self` outside an impl block");
      }
      return nullptr;
    }
    if (first == "Vec" || first == "Box") {
      return nullptr;
    }
    if (global_->lookupType(first) == nullptr) {
      error(p, "unresolved value `" + first + "`");
    }
    return nullptr;
  }
  const Symbol *sym = scope.lookupValue(first);
  if (sym == nullptr) {
    error(p, "unresolved value `" + first + "`");
    return nullptr;
  }
  if (asCallee && sym->kind != SymbolKind::Function &&
      sym->kind != SymbolKind::BuiltinFn) {
    error(p, "value `" + first + "` is not callable");
    return nullptr;
  }
  return sym;
}
const Symbol *SemanticChecker::findStructSymbol(const ast::TypePath &p) {
  if (p.segments.empty()) {
    return nullptr;
  }
  const std::string &first = p.segments[0].ident;
  if (first == "Self") {
    if (selfType_ == nullptr) {
      error(p, "`Self` outside an impl block");
      return nullptr;
    }
    return global_->lookupType(selfType_->structName);
  }
  const Symbol *sym = global_->lookupType(first);
  if (sym == nullptr) {
    error(p, "unresolved struct `" + first + "`");
  }
  return sym;
}
void SemanticChecker::recordConst(const ast::ConstItem &c, // 登记常数
                                  const std::string &owner,
                                  const std::string &key) {
  if (consts_.find(key) != consts_.end()) {
    return;
  }
  ConstInfo info;
  info.item = &c;
  info.owner = owner;
  consts_[key] = std::move(info);
}
SemanticChecker::ConstEval
SemanticChecker::evalConstValue(const ast::ConstValueNode &v,
                                const SemaType *expected,
                                bool allowMinMagnitude) {
  switch (v.kind) {
  case ast::NodeKind::IntConst: {
    const auto &c = static_cast<const ast::IntConst &>(v);
    const std::string suffix = intSuffixOf(c.literal);
    const SemaType *type = nullptr;
    if (!suffix.empty()) {
      type = suffixType(suffix);
      if (expected != nullptr && !isUnknown(expected) && expected != type) {
        error(c, "constant type mismatch: expected " + describe(expected) +
                     ", found " + describe(type));
      }
    } else if (expected != nullptr && expected->isInteger()) {
      type = expected;
    } else if (expected != nullptr && !isUnknown(expected)) {
      error(c, "integer literal cannot be used as " + describe(expected));
      return {};
    } else {
      type = types_.i32();
    }
    auto value = parseIntegerLiteral(c.literal);
    if (!value.has_value()) {
      error(c, "invalid integer literal");
      return {};
    }
    if (type != nullptr && !isUnknown(type) &&
        !literalFits(*value, type->kind, allowMinMagnitude)) {
      error(c, "integer literal out of range for " + describe(type));
      return {};
    }
    return {true, type, *value, false, false};
  }
  case ast::NodeKind::BoolConst: {
    const auto &c = static_cast<const ast::BoolConst &>(v);
    if (expected != nullptr && !isUnknown(expected) &&
        expected->kind != TypeKind::Bool) {
      error(c, "constant type mismatch: expected " + describe(expected) +
                   ", found bool");
    }
    return {true, types_.boolType(), 0, c.value, true};
  }
  case ast::NodeKind::PathConst: {
    const auto &c = static_cast<const ast::PathConst &>(v);
    const auto &segs = c.path.segments;
    std::string key;
    if (segs.size() == 1) {
      key = segs[0].ident;
    } else if (segs.size() == 2) {
      const std::string &first = segs[0].ident;
      if (first == "Self") {
        if (currentConstOwner_.empty()) {
          error(c, "`Self` outside an impl block");
          return {};
        }
        key = currentConstOwner_ + "::" + segs[1].ident;
      } else {
        key = first + "::" + segs[1].ident;
      }
    } else {
      error(c, "unsupported constant path");
      return {};
    }
    if (consts_.find(key) == consts_.end()) {
      error(c, "constant path must resolve to a constant");
      return {};
    }
    ConstEval e = evalConstByKey(key);
    if (!e.ok) {
      return {};
    }
    if (expected != nullptr && !isUnknown(expected) && expected != e.type) {
      error(c, "constant type mismatch: expected " + describe(expected) +
                   ", found " + describe(e.type));
      return {};
    }
    return e;
  }
  case ast::NodeKind::NegConst: {
    const auto &n = static_cast<const ast::NegConst &>(v);
    const SemaType *magExpected =
        (expected != nullptr && expected->isInteger()) ? expected : nullptr;
    ConstEval m = evalConstValue(*n.magnitude, magExpected, true);
    if (!m.ok) {
      return {};
    }
    if (m.type == nullptr ||
        (m.type->kind != TypeKind::I32 && m.type->kind != TypeKind::Isize)) {
      error(n, "unsigned constant negation is invalid");
      return {};
    }
    return {true, m.type, -m.intValue, false, false};
  }
  case ast::NodeKind::ParenConst:
    return evalConstValue(*static_cast<const ast::ParenConst &>(v).inner,
                          expected, allowMinMagnitude);
  default:
    return {};
  }
}
SemanticChecker::ConstEval
SemanticChecker::evalConstByKey(const std::string &key) {
  auto it = consts_.find(key);
  if (it == consts_.end()) {
    return {};
  }
  ConstInfo &info = it->second;
  if (info.state == 2) {
    return {true, info.type, info.intValue, info.boolValue, info.isBool};
  }
  if (info.state == 3) {
    return {};
  }
  if (info.state == 1) {
    if (info.item != nullptr) {
      error(*info.item, "constant dependency cycle");
    }
    info.state = 3;
    return {};
  }
  info.state = 1;
  const SemaType *savedSelf = selfType_;
  const std::string savedOwner = currentConstOwner_;
  if (!info.owner.empty()) {
    selfType_ = types_.structType(info.owner);
  }
  currentConstOwner_ = info.owner;
  const SemaType *declared =
      (info.item != nullptr && info.item->type != nullptr)
          ? resolveType(*info.item->type)
          : nullptr;
  ConstEval v = (info.item != nullptr && info.item->value != nullptr)
                    ? evalConstValue(*info.item->value, declared)
                    : ConstEval{};
  currentConstOwner_ = savedOwner;
  selfType_ = savedSelf;
  if (!v.ok || declared == nullptr) {
    info.state = 3;
    return {};
  }
  if (v.type != declared) {
    if (info.item != nullptr) {
      error(*info.item, "constant initializer must match declared type");
    }
    info.state = 3;
    return {};
  }
  info.type = declared;
  info.intValue = v.intValue;
  info.boolValue = v.boolValue;
  info.isBool = v.isBool;
  info.state = 2;
  return {true, info.type, info.intValue, info.boolValue, info.isBool};
}
void SemanticChecker::evaluateAllConstants() {
  std::vector<std::string> keys;
  keys.reserve(consts_.size());
  for (const auto &kv : consts_) {
    keys.push_back(kv.first);
  }
  for (const auto &k : keys) {
    evalConstByKey(k);
  }
}
std::optional<int64_t>
SemanticChecker::evalConstAsUsize(const ast::ConstValueNode &v,
                                  const char *what) {
  ConstEval e = evalConstValue(v, types_.usize());
  if (!e.ok) {
    return std::nullopt;
  }
  if (e.type != types_.usize()) {
    error(v, std::string(what) + " must be usize");
    return std::nullopt;
  }
  return e.intValue;
}
bool SemanticChecker::isCopy(const SemaType *t) const {
  if (t == nullptr) {
    return true;
  }
  switch (t->kind) {
  case TypeKind::Unit:
  case TypeKind::Bool:
  case TypeKind::I32:
  case TypeKind::U32:
  case TypeKind::Isize:
  case TypeKind::Usize:
  case TypeKind::Never:
  case TypeKind::Unknown:
    return true;
  case TypeKind::Array:
    return isCopy(t->elem);
  case TypeKind::Ref:
    return !t->mut_;
  case TypeKind::Struct: {
    const Symbol *s = global_->lookupType(t->structName);
    if (s == nullptr) {
      return true;
    }
    for (const auto &d : s->derives) {
      if (d == "Copy") {
        return true;
      }
    }
    return false;
  }
  case TypeKind::Box:
  case TypeKind::Vec:
    return false;
  }
  return true;
}
bool SemanticChecker::isPlaceExpr(const ast::ExprNode &e) {
  switch (e.kind) {
  case ast::NodeKind::Path:
  case ast::NodeKind::FieldExpr:
  case ast::NodeKind::Index:
    return true;
  case ast::NodeKind::Unary:
    return static_cast<const ast::Unary &>(e).op == ast::UnOp::DEREF;
  default:
    return false;
  }
}
bool SemanticChecker::isMutablePlace(const ast::ExprNode &e, Scope &scope) {
  if (!isPlaceExpr(e)) {
    return false;
  }
  auto it = exprTypes_.find(&e);
  if (it != exprTypes_.end() && isUnknown(it->second)) {
    return true;
  }
  return placeWritable(e, scope);
}

// ---------------------------------------------------------------- S6
// 方法/derive

bool SemanticChecker::isClone(const SemaType *t) const {
  if (t == nullptr) {
    return true;
  }
  switch (t->kind) {
  case TypeKind::Unit:
  case TypeKind::Bool:
  case TypeKind::I32:
  case TypeKind::U32:
  case TypeKind::Isize:
  case TypeKind::Usize:
  case TypeKind::Never:
  case TypeKind::Unknown:
    return true;
  case TypeKind::Array:
    return isClone(t->elem);
  case TypeKind::Ref:
    return !t->mut_;
  case TypeKind::Box:
  case TypeKind::Vec:
    return isClone(t->elem);
  case TypeKind::Struct: {
    const Symbol *s = global_->lookupType(t->structName);
    if (s == nullptr) {
      return true;
    }
    for (const auto &d : s->derives) {
      if (d == "Clone") {
        return true;
      }
    }
    return false;
  }
  }
  return true;
}

bool SemanticChecker::isPartialEq(const SemaType *t) const {
  if (t == nullptr) {
    return true;
  }
  switch (t->kind) {
  case TypeKind::Unit:
  case TypeKind::Bool:
  case TypeKind::I32:
  case TypeKind::U32:
  case TypeKind::Isize:
  case TypeKind::Usize:
  case TypeKind::Never:
  case TypeKind::Unknown:
    return true;
  case TypeKind::Array:
    return isPartialEq(t->elem);
  case TypeKind::Ref:
    return isPartialEq(t->elem);
  case TypeKind::Box:
  case TypeKind::Vec:
    return isPartialEq(t->elem);
  case TypeKind::Struct: {
    const Symbol *s = global_->lookupType(t->structName);
    if (s == nullptr) {
      return true;
    }
    for (const auto &d : s->derives) {
      if (d == "PartialEq") {
        return true;
      }
    }
    return false;
  }
  }
  return true;
}

bool SemanticChecker::isEq(const SemaType *t) const {
  if (t == nullptr) {
    return true;
  }
  switch (t->kind) {
  case TypeKind::Unit:
  case TypeKind::Bool:
  case TypeKind::I32:
  case TypeKind::U32:
  case TypeKind::Isize:
  case TypeKind::Usize:
  case TypeKind::Never:
  case TypeKind::Unknown:
    return true;
  case TypeKind::Array:
    return isEq(t->elem);
  case TypeKind::Ref:
    return isEq(t->elem);
  case TypeKind::Box:
  case TypeKind::Vec:
    return isEq(t->elem);
  case TypeKind::Struct: {
    const Symbol *s = global_->lookupType(t->structName);
    if (s == nullptr) {
      return true;
    }
    for (const auto &d : s->derives) {
      if (d == "Eq") {
        return true;
      }
    }
    return false;
  }
  }
  return true;
}

bool SemanticChecker::receiverMutable(const ast::ExprNode &receiver,
                                      const SemaType *type, Scope &scope) {
  if (!isPlaceExpr(receiver)) {
    return true; // 临时值可写
  }
  if (type == nullptr || isUnknown(type)) {
    return true;
  }
  if (type->kind == TypeKind::Ref) {
    return type->mut_ && refUsable(receiver, scope);
  }
  if (type->kind == TypeKind::Box) {
    return containerWritable(receiver, scope);
  }
  return placeWritable(receiver, scope);
}

bool SemanticChecker::placeWritable(const ast::ExprNode &e, Scope &scope) {
  switch (e.kind) {
  case ast::NodeKind::Path: {
    const auto &p = static_cast<const ast::Path &>(e).path;
    if (p.segments.size() != 1) {
      return false;
    }
    const Symbol *sym = scope.lookupValue(p.segments[0].ident);
    return sym != nullptr && sym->mut_;
  }
  case ast::NodeKind::FieldExpr:
    return containerWritable(*static_cast<const ast::FieldExpr &>(e).receiver,
                             scope);
  case ast::NodeKind::Index:
    return containerWritable(*static_cast<const ast::Index &>(e).receiver,
                             scope);
  case ast::NodeKind::Unary: {
    const auto &u = static_cast<const ast::Unary &>(e);
    if (u.op != ast::UnOp::DEREF) {
      return false;
    }
    return derefWritable(*u.operand, scope);
  }
  default:
    return false;
  }
}

bool SemanticChecker::containerWritable(const ast::ExprNode &e, Scope &scope) {
  auto it = exprTypes_.find(&e);
  const SemaType *t = it != exprTypes_.end() ? it->second : nullptr;
  if (t != nullptr && isUnknown(t)) {
    return true;
  }
  if (t != nullptr && t->kind == TypeKind::Ref) {
    return t->mut_ && refUsable(e, scope);
  }
  if (t != nullptr && t->kind == TypeKind::Box) {
    if (!isPlaceExpr(e)) {
      return true;
    }
    return placeWritable(e, scope);
  }
  if (!isPlaceExpr(e)) {
    return true; // 临时容器可写
  }
  return placeWritable(e, scope);
}

bool SemanticChecker::derefWritable(const ast::ExprNode &e, Scope &scope) {
  auto it = exprTypes_.find(&e);
  const SemaType *t = it != exprTypes_.end() ? it->second : nullptr;
  if (t == nullptr || isUnknown(t)) {
    return true;
  }
  if (t->kind == TypeKind::Ref) {
    return t->mut_ && refUsable(e, scope);
  }
  if (t->kind == TypeKind::Box) {
    return containerWritable(e, scope);
  }
  return false;
}

bool SemanticChecker::refUsable(const ast::ExprNode &e, Scope &scope) {
  auto it = exprTypes_.find(&e);
  const SemaType *t = it != exprTypes_.end() ? it->second : nullptr;
  if (t == nullptr || isUnknown(t)) {
    return true;
  }
  if (t->kind == TypeKind::Ref && !t->mut_) {
    return false; // 共享引用外层阻止可变访问
  }
  switch (e.kind) {
  case ast::NodeKind::Path:
    return true;
  case ast::NodeKind::FieldExpr: {
    const auto &f = static_cast<const ast::FieldExpr &>(e);
    auto rit = exprTypes_.find(f.receiver.get());
    const SemaType *rt = rit != exprTypes_.end() ? rit->second : nullptr;
    if (rt == nullptr || isUnknown(rt)) {
      return true;
    }
    if (rt->kind == TypeKind::Ref) {
      return rt->mut_ && refUsable(*f.receiver, scope);
    }
    if (rt->kind == TypeKind::Box) {
      return refUsable(*f.receiver, scope);
    }
    if (!isPlaceExpr(*f.receiver)) {
      return true;
    }
    return refUsable(*f.receiver, scope);
  }
  case ast::NodeKind::Index: {
    const auto &ix = static_cast<const ast::Index &>(e);
    auto rit = exprTypes_.find(ix.receiver.get());
    const SemaType *rt = rit != exprTypes_.end() ? rit->second : nullptr;
    if (rt == nullptr || isUnknown(rt)) {
      return true;
    }
    if (rt->kind == TypeKind::Ref) {
      return rt->mut_ && refUsable(*ix.receiver, scope);
    }
    if (rt->kind == TypeKind::Box) {
      if (rt->elem != nullptr && rt->elem->kind == TypeKind::Vec) {
        // Box<Vec<_>> 的索引需要可写的 Box
        if (!isPlaceExpr(*ix.receiver)) {
          return true;
        }
        return placeWritable(*ix.receiver, scope);
      }
      return refUsable(*ix.receiver, scope);
    }
    if (rt->kind == TypeKind::Vec) {
      // Vec 索引：需要可变访问整个 Vec
      if (!isPlaceExpr(*ix.receiver)) {
        return true;
      }
      return placeWritable(*ix.receiver, scope);
    }
    if (!isPlaceExpr(*ix.receiver)) {
      return true;
    }
    return refUsable(*ix.receiver, scope); // 数组/结构体按值保留访问
  }
  case ast::NodeKind::Unary: {
    const auto &u = static_cast<const ast::Unary &>(e);
    if (u.op != ast::UnOp::DEREF) {
      return true;
    }
    auto oit = exprTypes_.find(u.operand.get());
    const SemaType *ot = oit != exprTypes_.end() ? oit->second : nullptr;
    if (ot == nullptr || isUnknown(ot)) {
      return true;
    }
    if (ot->kind == TypeKind::Box) {
      return refUsable(*u.operand, scope);
    }
    if (ot->kind == TypeKind::Ref) {
      return ot->mut_ && refUsable(*u.operand, scope);
    }
    return false;
  }
  default:
    return true;
  }
}

void SemanticChecker::checkMutableRefUse(const ast::ExprNode &e,
                                         const SemaType *type,
                                         const SemaType *expected,
                                         const ast::Node &at, Scope &scope) {
  if (type == nullptr || isUnknown(type)) {
    return;
  }
  if (type->kind != TypeKind::Ref || !type->mut_) {
    return;
  }
  // 只有上下文本身要求 &mut 时才需要可变访问（&mut -> & 的强制是读取）
  if (expected == nullptr || expected->kind != TypeKind::Ref ||
      !expected->mut_) {
    return;
  }
  if (!isPlaceExpr(e)) {
    return;
  }
  if (!refUsable(e, scope)) {
    error(at, "mutable reference requires mutable access to its container");
  }
}

void SemanticChecker::checkLayouts(const ast::Crate &crate) {
  std::function<bool(const SemaType *, std::set<std::string> &,
                     std::set<std::string> &)>
      visit = [&](const SemaType *t, std::set<std::string> &visiting,
                  std::set<std::string> &done) -> bool {
    if (t == nullptr) {
      return true;
    }
    if (t->kind == TypeKind::Array) {
      return visit(t->elem, visiting, done);
    }
    if (t->kind != TypeKind::Struct) {
      return true; // Ref/Box/Vec 打断布局环
    }
    const std::string &name = t->structName;
    if (visiting.find(name) != visiting.end()) {
      return false;
    }
    if (done.find(name) != done.end()) {
      return true;
    }
    const Symbol *sym = global_->lookupType(name);
    if (sym == nullptr) {
      return true;
    }
    visiting.insert(name);
    for (const auto &f : sym->fields) {
      if (!visit(f.type, visiting, done)) {
        visiting.erase(name);
        return false;
      }
    }
    visiting.erase(name);
    done.insert(name);
    return true;
  };

  for (const auto &item : crate.items) {
    if (item->kind != ast::NodeKind::StructDef) {
      continue;
    }
    const auto &s = static_cast<const ast::StructDef &>(*item);
    const Symbol *sym = global_->lookupType(s.name);
    if (sym == nullptr) {
      continue;
    }
    std::set<std::string> visiting;
    std::set<std::string> done;
    if (!visit(sym->type, visiting, done)) {
      error(s, "struct `" + s.name + "` has an infinite inline layout");
    }
  }
}

void SemanticChecker::checkDerives(const ast::Crate &crate) {
  for (const auto &item : crate.items) {
    if (item->kind != ast::NodeKind::StructDef) {
      continue;
    }
    const auto &s = static_cast<const ast::StructDef &>(*item);
    std::set<std::string> seen;
    for (const auto &d : s.derives) {
      if (!seen.insert(d).second) {
        error(s, "repeated derive `" + d + "`");
      }
    }
    const bool copy = seen.count("Copy") > 0;
    const bool clone = seen.count("Clone") > 0;
    const bool partialEq = seen.count("PartialEq") > 0;
    const bool eq = seen.count("Eq") > 0;
    if (copy && !clone) {
      error(s, "Copy requires Clone");
    }
    if (eq && !partialEq) {
      error(s, "Eq requires PartialEq");
    }
    const Symbol *sym = global_->lookupType(s.name);
    if (sym == nullptr) {
      continue;
    }
    for (const auto &f : sym->fields) {
      if (copy && !isCopy(f.type)) {
        error(s, "field `" + f.name + "` does not support Copy");
      }
      if (clone && !isClone(f.type)) {
        error(s, "field `" + f.name + "` does not support Clone");
      }
      if (partialEq && !isPartialEq(f.type)) {
        error(s, "field `" + f.name + "` does not support PartialEq");
      }
      if (eq && !isEq(f.type)) {
        error(s, "field `" + f.name + "` does not support Eq");
      }
    }
  }
}

} // namespace rx::sema