#include "rx/ir/irgen.hpp"

#include "llvm_type.hpp"
#include "rx/ast.hpp"
#include "rx/ir/layout.hpp"
#include "rx/ir/runtime.hpp"
#include "rx/sema/model.hpp"
#include "rx/sema/symbols.hpp"
#include "rx/sema/types.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace rx::ir {
namespace {

std::string normalizeIntLiteral(std::string s) {
  for (const char *suffix : {"i32", "u32", "isize", "usize"}) {
    const std::string suf(suffix);
    if (s.size() > suf.size() &&
        s.compare(s.size() - suf.size(), suf.size(), suf) == 0) {
      s.erase(s.size() - suf.size());
      break;
    }
  }
  std::string out;
  for (char c : s) {
    if (c != '_') {
      out += c;
    }
  }
  return out.empty() ? "0" : out;
}

} // namespace

IRGenerator::IRGenerator(const ast::Crate &crate,
                         const sema::SemanticModel &model)
    : crate_(crate), model_(model) {
  collectStructs();
  collectFunctions();
}
void IRGenerator::emitLine(const std::string &line) {
  body_ += "  " + line + "\n";
}
std::string IRGenerator::newLabel(const char *hint) {
  return std::string("bb.") + hint + "." + std::to_string(labelId_++);
}
std::string IRGenerator::newTemp() { return "%t." + std::to_string(tempId_++); }
std::string IRGenerator::newSlot(const sema::SemaType *t,
                                 const std::string &hint) {
  const std::string name = "%slot." + hint + "." + std::to_string(tempId_++);
  entryAllocas_ += "  " + name + " = alloca " + llvmMemType(t) + "\n";
  return name;
}
void IRGenerator::pushScope() { scopes_.emplace_back(); }
void IRGenerator::popScope() {
  if (!scopes_.empty()) {
    scopes_.pop_back();
  }
}
void IRGenerator::declareLocal(const std::string &name,
                               const std::string &slot) {
  if (!scopes_.empty()) {
    scopes_.back()[name] = slot;
  }
}
std::string IRGenerator::lookupLocal(const std::string &name) const {
  for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
    auto found = it->find(name);
    if (found != it->end()) {
      return found->second;
    }
  }
  return {};
}
std::string IRGenerator::functionName(const ast::Function &f,
                                      const sema::FunctionInfo &info) const {
  if (info.owner.empty() && f.name == "main") {
    return "@\"rx.main\"";
  }
  std::string base = "rx.";
  if (!info.owner.empty()) {
    base += "impl." + info.owner + ".";
  } else {
    base += "fn.";
  }
  return "@\"" + base + f.name + "\"";
}
IRGenerator::FnSig IRGenerator::makeSig(const ast::Function &f,
                                        const sema::FunctionInfo &info) const {
  FnSig sig;
  sig.name = functionName(f, info);
  sig.ret = info.returnType ? info.returnType : model_.typeOf(*f.body);
  sig.sret = isAggregateType(sig.ret);
  if (info.hasSelf && info.selfType != nullptr) {
    sig.params.push_back(info.selfType);
  }
  for (const auto *t : info.paramTypes) {
    sig.params.push_back(t);
  }
  return sig;
}
void IRGenerator::collectFunctions() {
  for (const auto &item : crate_.items) {
    if (item->kind == ast::NodeKind::Function) {
      const auto &f = static_cast<const ast::Function &>(*item);
      const auto &info = model_.functionInfo(f);
      if (info == nullptr) {
        continue;
      }
      sigs_.emplace(&f, makeSig(f, *info));
      order_.push_back(&f);
    } else if (item->kind == ast::NodeKind::ImplBlock) {
      const auto &impl = static_cast<const ast::ImplBlock &>(*item);
      for (const auto &member : impl.items) {
        if (member->kind != ast::NodeKind::ImplFunction) {
          continue;
        }
        const auto &f =
            *static_cast<const ast::ImplFunction &>(*member).function;
        const auto *info = model_.functionInfo(f);
        if (info == nullptr) {
          continue;
        }
        sigs_.emplace(&f, makeSig(f, *info));
        order_.push_back(&f);
      }
    }
  }
}
void IRGenerator::emitFunction(const ast::Function &f,
                               const sema::FunctionInfo &info) {
  curSig_ = sigs_.at(&f);
  curName_ = curSig_.name;
  curOwner_ = info.owner;
  entryAllocas_.clear();
  body_.clear();
  scopes_.clear();
  loops_.clear();
  tempId_ = 0;
  labelId_ = 0;
  terminated_ = false;
  sretPtr_.clear();
  pushScope();
  std::string params;
  if (curSig_.sret) {
    params += "ptr sret(" + llvmMemType(curSig_.ret) + ") %sret";
    sretPtr_ = "%sret";
  }
  for (size_t i = 0; i < curSig_.params.size(); i++) {
    if (!params.empty()) {
      params += ", ";
    }
    const auto *t = curSig_.params[i];
    params += (isAggregateType(t) ? "ptr" : llvmValueType(t)) +
              (" %arg." + std::to_string(i));
  }
  size_t argIndex = 0;
  size_t valueIndex = 0;
  std::vector<const ast::ValueParam *> valueParams;
  for (const auto &p : f.params) {
    if (p->kind == ast::NodeKind::ValueParam) {
      valueParams.push_back(static_cast<const ast::ValueParam *>(p.get()));
    }
  }
  if (info.hasSelf) {
    const auto *st = curSig_.params[argIndex];
    const std::string slot = newSlot(st, "self");
    const std::string arg = "%arg." + std::to_string(argIndex);
    if (isAggregateType(st)) {
      copyMemory(slot, arg, st);
    } else {
      emitLine("store " + llvmValueType(st) + " " + arg + ", ptr " + slot);
    }
    declareLocal("self", slot);
    argIndex++;
  }
  for (const auto *vp : valueParams) {
    const auto *t = curSig_.params[argIndex];
    const std::string slot = newSlot(t, vp->binding.name);
    const std::string arg = "%arg." + std::to_string(argIndex);
    if (isAggregateType(t)) {
      copyMemory(slot, arg, t);
    } else {
      emitLine("store " + llvmValueType(t) + " " + arg + ", ptr " + slot);
    }
    declareLocal(vp->binding.name, slot);
    argIndex++;
    valueIndex++;
  }
  Value result = genBlock(*f.body);
  if (!terminated_) {
    if (curSig_.sret) {
      copyMemory(sretPtr_, result.text, curSig_.ret);
      emitLine("ret void");
    } else if (curSig_.ret->kind == sema::TypeKind::Unit) {
      emitLine("ret void");
    } else {
      emitLine("ret " + llvmValueType(curSig_.ret) + " " + result.text);
    }
  }
  const std::string retType =
      curSig_.sret ? "void" : llvmValueType(curSig_.ret);
  module_ << "define " << retType << " " << curName_ << "(" << params
          << ") {\n";
  module_ << "entry:\n";
  module_ << entryAllocas_;
  module_ << body_;
  module_ << "}\n\n";
  popScope();
}
IRGenerator::Value IRGenerator::genBlock(const ast::Block &b) {
  pushScope();
  Value result = genBlockBody(b);
  popScope();
  return result;
}
std::string IRGenerator::generate() {
  module_.str("");
  module_.clear();
  collectHelperTypes();
  module_ << "; ModuleID = 'rx-module'\n";
  module_ << "source_filename = \"rx-module\"\n";
  module_ << "target triple = \"riscv32-unknown-elf\"\n\n";
  emitTypeDefs();
  // 类型定义必须先于 helper 函数，否则 helper 中的 %rx.struct.* 会被
  // 当成未定义类型，clang 报 invalid redefinition。
  module_ << typeDefs_;
  // 注意：不能为随后会 define 的 helper 再输出 declare，
  // LLVM 会把同一函数的 declare + define 视为重复定义。
  for (const auto &[key, t] : helperTypes_) {
    (void)key;
    emitCloneHelper(t);
  }
  for (const auto &[key, t] : helperTypes_) {
    (void)key;
    emitEqHelper(t);
  }
  module_ << runtimePrelude() << "\n";
  for (const auto *f : order_) {
    emitFunction(*f, *model_.functionInfo(*f));
  }
  module_ << "define i32 @main() {\n";
  module_ << "entry:\n";
  module_ << "  call void @\"rx.main\"()\n";
  module_ << "  ret i32 0\n";
  module_ << "}\n";
  return module_.str();
}
IRGenerator::Value IRGenerator::genBlockBody(const ast::Block &b) {
  Value result{model_.typeOf(b), "", false}; // unit 时 text 为空
  for (size_t i = 0; i < b.stmts.size(); i++) {
    if (terminated_) {
      break;
    }
    const auto &stmt = *b.stmts[i];
    if (i + 1 == b.stmts.size() && b.tail == nullptr &&
        stmt.kind == ast::NodeKind::ExprStmt) {
      const auto &es = static_cast<const ast::ExprStmt &>(stmt);
      if (!es.hasSemicolon) {
        result = genExpr(*es.expr);
        continue;
      }
    }
    genStmt(stmt);
  }
  if (b.tail != nullptr && !terminated_) {
    result = genExpr(*b.tail);
  }
  return result;
}
void IRGenerator::genStmt(const ast::StmtNode &s) {
  switch (s.kind) {
  case ast::NodeKind::EmptyStmt:
    return;
  case ast::NodeKind::LetStmt: {
    const auto &let = static_cast<const ast::LetStmt &>(s);
    const auto *expected = model_.letType(let);
    Value init = genExpr(*let.init);
    init = coerceReference(init, expected);
    const auto *t = expected != nullptr
                        ? expected
                        : (init.type ? init.type : model_.typeOf(*let.init));
    const std::string slot = newSlot(t, let.binding.name);
    declareLocal(let.binding.name, slot);
    storeTo({t, slot}, init);
    return;
  }
  case ast::NodeKind::ExprStmt:
    genExpr(*static_cast<const ast::ExprStmt &>(s).expr);
    return;
  default:
    return;
  }
}
// loadFrom 把一个可写位置（Place，含地址 addr）读成一个值（Value）
IRGenerator::Value IRGenerator::loadFrom(const Place &p) {
  if (isAggregateType(p.type)) {
    return {p.type, p.addr, true};
  }
  if (p.type->kind == sema::TypeKind::Bool) {
    const std::string v = newTemp();
    emitLine(v + " = load i8, ptr " + p.addr);
    const std::string b = newTemp();
    emitLine(b + " = trunc i8 " + v + " to i1");
    return {p.type, b, false};
  }
  const std::string v = newTemp();
  emitLine(v + " = load " + llvmValueType(p.type) + ", ptr " + p.addr);
  return {p.type, v, false};
}
void IRGenerator::storeTo(const Place &p, const Value &v) {
  if (isAggregateType(p.type)) {
    copyMemory(p.addr, v.text, p.type);
    return;
  }
  if (p.type->kind == sema::TypeKind::Bool) {
    const std::string z = newTemp();
    emitLine(z + " = zext i1 " + v.text + " to i8");
    emitLine("store i8 " + z + ", ptr " + p.addr);
    return;
  }
  emitLine("store " + llvmValueType(p.type) + " " + v.text + ", ptr " + p.addr);
}

IRGenerator::Value IRGenerator::derefShared(Value v) {
  // 共享引用可以多层嵌套：&&T 先取 *p 得到 &T，再取 **p 得到 T。
  while (v.type != nullptr && v.type->kind == sema::TypeKind::Ref) {
    Place p{v.type->elem, v.text};
    v = loadFrom(p);
  }
  return v;
}

IRGenerator::Value
IRGenerator::coerceReference(Value v, const sema::SemaType *expected) {
  if (expected == nullptr || expected->kind != sema::TypeKind::Ref) {
    return v;
  }
  const sema::SemaType *target = expected->elem;
  // 已经是目标引用（包括 &mut T -> &T 的顶层强制）时，地址可直接复用。
  if (v.type == expected ||
      (v.type != nullptr && v.type->kind == sema::TypeKind::Ref &&
       v.type->elem == target)) {
    return v;
  }
  // 反复解开 &Box<...> / &&...：Ref 先 load 出被引用对象；Box 的值本身
  // 就是指向内层的指针，但若内层仍是 Box，需要再 load 一次取出内部指针，
  // 不能把“Box 对象的地址”直接当成“Box 内部的地址”。
  while (v.type != nullptr) {
    if (v.type->kind == sema::TypeKind::Ref && v.type->elem == target) {
      return v;
    }
    if (v.type->kind == sema::TypeKind::Ref) {
      v = loadFrom({v.type->elem, v.text});
    } else if (v.type->kind == sema::TypeKind::Box) {
      const sema::SemaType *inner = v.type->elem;
      if (inner == target) {
        return {target, v.text, isAggregateType(target)};
      }
      v = loadFrom({inner, v.text});
    } else {
      break;
    }
  }
  return v;
}

void IRGenerator::copyMemory(const std::string &dst, const std::string &src,
                             const sema::SemaType *t) {
  if (!isAggregateType(t)) {
    const std::string v = newTemp();
    emitLine(v + " = load " + llvmMemType(t) + ", ptr " + src);
    emitLine("store " + llvmMemType(t) + " " + v + ", ptr " + dst);
    return;
  }
  const int64_t bytes = layoutOf(t, model_).size;
  emitLine("call void @llvm.memcpy.p0.p0.i32(ptr " + dst + ", ptr " + src +
           ", i32 " + std::to_string(bytes) + ", i1 false)");
}

IRGenerator::Value IRGenerator::genIntLit(const ast::IntLit &e) {
  std::string s = e.literal;
  for (const char *suffix : {"i32", "u32", "isize", "usize"}) {
    const std::string suf(suffix);
    if (s.size() > suf.size() &&
        s.compare(s.size() - suf.size(), suf.size(), suf) == 0) {
      s.erase(s.size() - suf.size());
      break;
    }
  }
  s.erase(std::remove(s.begin(), s.end(), '_'), s.end());
  int base = 10;
  std::string digits = s;
  if (s.size() > 2 && s[0] == '0') {
    if (s[1] == 'x' || s[1] == 'X') {
      base = 16;
      digits = s.substr(2);
    } else if (s[1] == 'o' || s[1] == 'O') {
      base = 8;
      digits = s.substr(2);
    } else if (s[1] == 'b' || s[1] == 'B') {
      base = 2;
      digits = s.substr(2);
    }
  }
  try {
    size_t pos = 0;
    const unsigned long long value = std::stoull(digits, &pos, base);
    if (pos == digits.size()) {
      return {model_.typeOf(e), std::to_string(value), false};
    }
  } catch (...) {
  }
  return {model_.typeOf(e), digits.empty() ? "0" : digits, false};
}
IRGenerator::Value IRGenerator::genBoolLit(const ast::BoolLit &e) {
  return {model_.typeOf(e), e.value ? "true" : "false", false};
}
IRGenerator::Value IRGenerator::genPath(const ast::Path &e) {
  if (e.path.segments.size() == 1) {
    const std::string &name = e.path.segments[0].ident;
    const std::string slot = lookupLocal(name);
    if (!slot.empty()) {
      return loadFrom({model_.typeOf(e), slot});
    }
  }
  // 关联常量路径，例如 Config::N / Config::NEG / Self::N。
  if (e.path.segments.size() == 2) {
    std::string owner = e.path.segments[0].ident;
    if (owner == "Self" && !curOwner_.empty()) {
      owner = curOwner_;
    }
    const std::string key = owner + "::" + e.path.segments[1].ident;
    if (const auto *c = model_.constValue(key)) {
      if (c->isBool) {
        return {c->type, c->boolValue ? "true" : "false", false};
      }
      return {c->type, std::to_string(c->intValue), false};
    }
  }

  const auto *r = model_.resolutionOf(e);
  if (r != nullptr && r->kind == sema::ResolutionKind::Const &&
      r->symbol != nullptr) {
    std::string key;
    if (r->symbol->decl != nullptr) {
      key = r->symbol->decl->name;
    } else if (e.path.segments.size() == 1) {
      key = e.path.segments[0].ident;
    }
    if (const auto *c = model_.constValue(key)) {
      if (c->isBool) {
        return {c->type, c->boolValue ? "true" : "false", false};
      }
      return {c->type, std::to_string(c->intValue), false};
    }
  }
  return {model_.typeOf(e), "", false};
}
IRGenerator::Value IRGenerator::genUnary(const ast::Unary &e) {
  if (e.op == ast::UnOp::REF || e.op == ast::UnOp::REF_MUT) {
    Place p = genPlaceOrTemp(*e.operand);
    // 若该引用表达式在 sema 中被解引用强制（&Box<T> -> &U），
    // 需要保留强制前的类型，才能在这里逐层解包。
    const sema::SemaType *rt = model_.coercedTypeOf(e);
    if (rt == nullptr) {
      rt = model_.typeOf(e);
    }
    return {rt, p.addr, false}; // 引用就是地址
  }
  if (e.op == ast::UnOp::REF2 || e.op == ast::UnOp::REF2_MUT) {
    Place inner = genPlaceOrTemp(*e.operand);
    const std::string slot = newSlot(model_.typeOf(e), "ref2");
    emitLine("store ptr " + inner.addr + ", ptr " + slot);
    const sema::SemaType *rt = model_.coercedTypeOf(e);
    if (rt == nullptr) {
      rt = model_.typeOf(e);
    }
    return {rt, slot, false};
  }
  Value v = genExpr(*e.operand);
  if (e.op == ast::UnOp::DEREF) {
    if (v.type->kind != sema::TypeKind::Ref and
        v.type->kind != sema::TypeKind::Box) {
      return {model_.typeOf(e), "", false};
    }
    Place p{v.type->elem, v.text};
    return loadFrom(p);
  }
  if (e.op == ast::UnOp::NEG || e.op == ast::UnOp::NOT) {
    v = derefShared(v);
  }
  if (e.op == ast::UnOp::NEG) {
    const std::string r = newTemp();
    emitLine(r + " = sub i32 0, " + v.text);
    return {model_.typeOf(e), r, false};
  }
  if (e.op == ast::UnOp::NOT) {
    if (v.type->kind == sema::TypeKind::Bool) {
      const std::string r = newTemp();
      emitLine(r + " = xor i1 " + v.text + ", true");
      return {model_.typeOf(e), r, false};
    }
    const std::string r = newTemp();
    emitLine(r + " = xor i32 " + v.text + ", -1");
    return {model_.typeOf(e), r, false};
  }
  return {model_.typeOf(e), "", false};
}
IRGenerator::Value IRGenerator::genBinary(const ast::Binary &e) {
  const auto *rt = model_.typeOf(e);
  if (e.op == ast::BinOp::ANDAND || e.op == ast::BinOp::OROR) {
    Value l = genExpr(*e.lhs);
    const std::string rhsLabel = newLabel("logic.rhs");
    const std::string shortLabel = newLabel("logic.short");
    const std::string mergeLabel = newLabel("logic.merge");
    const std::string slot = newSlot(rt, "logic");
    if (e.op == ast::BinOp::ANDAND) {
      emitLine("br i1 " + l.text + ", label %" + rhsLabel + ", label %" +
               shortLabel);
    } else {
      emitLine("br i1 " + l.text + ", label %" + shortLabel + ", label %" +
               rhsLabel);
    }
    body_ += shortLabel + ":\n";
    storeTo({rt, slot},
            {rt, e.op == ast::BinOp::ANDAND ? "false" : "true", false});
    emitLine("br label %" + mergeLabel);
    body_ += rhsLabel + ":\n";
    Value r = genExpr(*e.rhs);
    storeTo({rt, slot}, r);
    emitLine("br label %" + mergeLabel);
    body_ += mergeLabel + ":\n";
    return loadFrom({rt, slot});
  }
  Value l = genExpr(*e.lhs);
  Value r = genExpr(*e.rhs);

  const bool comparisonOp = e.op == ast::BinOp::EQ || e.op == ast::BinOp::NE ||
                            e.op == ast::BinOp::LT || e.op == ast::BinOp::LE ||
                            e.op == ast::BinOp::GT || e.op == ast::BinOp::GE;
  if (comparisonOp) {
    // 引用比较/排序比较目标值；&&T 递归剥离到 T。
    l = derefShared(l);
    r = derefShared(r);
  }

  const bool arith = e.op == ast::BinOp::ADD || e.op == ast::BinOp::SUB ||
                     e.op == ast::BinOp::MUL || e.op == ast::BinOp::DIV ||
                     e.op == ast::BinOp::REM;
  const bool bit = e.op == ast::BinOp::BITAND || e.op == ast::BinOp::BITOR ||
                   e.op == ast::BinOp::BITXOR;
  const bool shift = e.op == ast::BinOp::SHL || e.op == ast::BinOp::SHR;
  if (arith || bit || shift) {
    l = derefShared(l);
    r = derefShared(r);
  }
  if (e.op == ast::BinOp::EQ || e.op == ast::BinOp::NE ||
      e.op == ast::BinOp::LT || e.op == ast::BinOp::LE ||
      e.op == ast::BinOp::GT || e.op == ast::BinOp::GE) {
    std::string pred;
    switch (e.op) {
    case ast::BinOp::EQ:
      pred = "eq";
      break;
    case ast::BinOp::NE:
      pred = "ne";
      break;
    case ast::BinOp::LT:
      pred = "slt";
      break;
    case ast::BinOp::LE:
      pred = "sle";
      break;
    case ast::BinOp::GT:
      pred = "sgt";
      break;
    default:
      pred = "sge";
      break;
    }
    if (e.op != ast::BinOp::EQ && e.op != ast::BinOp::NE &&
        (l.type->kind == sema::TypeKind::U32 ||
         l.type->kind == sema::TypeKind::Usize)) {
      pred[0] = 'u';
    }
    if ((e.op == ast::BinOp::EQ || e.op == ast::BinOp::NE) &&
        (isAggregateType(l.type) || l.type->kind == sema::TypeKind::Ref ||
         l.type->kind == sema::TypeKind::Box)) {
      Value eq = genEqValue(l, r, l.type);
      if (e.op == ast::BinOp::NE) {
        const std::string out = newTemp();
        emitLine(out + " = xor i1 " + eq.text + ", true");
        return {model_.typeOf(e), out, false};
      }
      return eq;
    }

    const bool boolCompare =
        l.type != nullptr && l.type->kind == sema::TypeKind::Bool;
    if (boolCompare && e.op != ast::BinOp::EQ && e.op != ast::BinOp::NE) {
      pred[0] = 'u';
    }
    const std::string out = newTemp();
    emitLine(out + " = icmp " + pred + (boolCompare ? " i1 " : " i32 ") +
             l.text + ", " + r.text);
    return {rt, out, false};
  }
  if (shift) {
    const std::string masked = newTemp();
    emitLine(masked + " = and i32 " + r.text + ", 31");
    const std::string out = newTemp();
    const char *op = e.op == ast::BinOp::SHL ? "shl"
                     : (l.type->kind == sema::TypeKind::I32 ||
                        l.type->kind == sema::TypeKind::Isize)
                         ? "ashr"
                         : "lshr";
    emitLine(out + " = " + op + " i32 " + l.text + ", " + masked);
    return {rt, out, false};
  }
  const char *op = nullptr;
  switch (e.op) {
  case ast::BinOp::ADD:
    op = "add";
    break;
  case ast::BinOp::SUB:
    op = "sub";
    break;
  case ast::BinOp::MUL:
    op = "mul";
    break;
  case ast::BinOp::DIV:
    op = (l.type->kind == sema::TypeKind::U32 ||
          l.type->kind == sema::TypeKind::Usize)
             ? "udiv"
             : "sdiv";
    break;
  case ast::BinOp::REM:
    op = (l.type->kind == sema::TypeKind::U32 ||
          l.type->kind == sema::TypeKind::Usize)
             ? "urem"
             : "srem";
    break;
  case ast::BinOp::BITAND:
    op = "and";
    break;
  case ast::BinOp::BITOR:
    op = "or";
    break;
  case ast::BinOp::BITXOR:
    op = "xor";
    break;
  default:
    break;
  }
  if (op == nullptr) {
    return {rt, "0", false};
  }
  const std::string out = newTemp();
  // bool 的 &/|/^ 是 i1 运算；整数才是 i32。
  const std::string operandType =
      (bit && l.type != nullptr && l.type->kind == sema::TypeKind::Bool)
          ? "i1"
          : "i32";
  emitLine(out + " = " + op + " " + operandType + " " + l.text + ", " + r.text);
  return {rt, out, false};
}
IRGenerator::Value IRGenerator::genAssign(const ast::Assign &e) {
  Value rhs = genExpr(*e.rhs);
  Place lhs = genPlace(*e.lhs);
  if (e.op == ast::AssignOp::ASSIGN) {
    rhs = coerceReference(rhs, lhs.type);
    storeTo(lhs, rhs);
    return {model_.typeOf(e), "", false};
  }
  Value left = loadFrom(lhs);
  if (rhs.type->kind == sema::TypeKind::Ref) {
    rhs = loadFrom({rhs.type->elem, rhs.text});
  }
  std::string out;
  if (lhs.type->kind == sema::TypeKind::Bool) {
    const char *bop = nullptr;
    switch (e.op) {
    case ast::AssignOp::BITAND:
      bop = "and";
      break;
    case ast::AssignOp::BITOR:
      bop = "or";
      break;
    case ast::AssignOp::BITXOR:
      bop = "xor";
      break;
    default:
      break;
    }
    if (bop != nullptr) {
      out = newTemp();
      emitLine(out + " = " + bop + " i1 " + left.text + ", " + rhs.text);
    }
  } else {
    const bool unsignedType = lhs.type->kind == sema::TypeKind::U32 ||
                              lhs.type->kind == sema::TypeKind::Usize;
    const char *op = nullptr;
    switch (e.op) {
    case ast::AssignOp::ADD:
      op = "add";
      break;
    case ast::AssignOp::SUB:
      op = "sub";
      break;
    case ast::AssignOp::MUL:
      op = "mul";
      break;
    case ast::AssignOp::BITAND:
      op = "and";
      break;
    case ast::AssignOp::BITOR:
      op = "or";
      break;
    case ast::AssignOp::BITXOR:
      op = "xor";
      break;
    default:
      break;
    }
    if (op != nullptr) {
      out = newTemp();
      emitLine(out + " = " + op + " i32 " + left.text + ", " + rhs.text);
    } else if (e.op == ast::AssignOp::SHL || e.op == ast::AssignOp::SHR) {
      const std::string m = newTemp();
      emitLine(m + " = and i32 " + rhs.text + ", 31");
      out = newTemp();
      const char *sop =
          e.op == ast::AssignOp::SHL ? "shl" : (unsignedType ? "lshr" : "ashr");
      emitLine(out + " = " + sop + " i32 " + left.text + ", " + m);
    } else if (e.op == ast::AssignOp::DIV) {
      out = newTemp();
      emitLine(out + " = " + (unsignedType ? "udiv" : "sdiv") + " i32 " +
               left.text + ", " + rhs.text);
    } else if (e.op == ast::AssignOp::REM) {
      out = newTemp();
      emitLine(out + " = " + (unsignedType ? "urem" : "srem") + " i32 " +
               left.text + ", " + rhs.text);
    }
  }
  storeTo(lhs, {lhs.type, out, false});
  return {model_.typeOf(e), "", false};
}
IRGenerator::Value IRGenerator::genCast(const ast::Cast &e) {
  Value v = genExpr(*e.expr);
  const auto *to = model_.typeOf(e);
  if (to == nullptr or v.type == nullptr) {
    return {to, v.text, false};
  }
  if (to->isInteger() && v.type->isInteger()) {
    return {to, v.text, false};
  }
  if (v.type->kind == sema::TypeKind::Bool && to->isInteger()) {
    const std::string out = newTemp();
    emitLine(out + " = zext i1 " + v.text + " to i32");
    return {to, out, false};
  }
  if (v.type->isInteger() && to->kind == sema::TypeKind::Bool) {
    const std::string out = newTemp();
    emitLine(out + " = icmp ne i32 " + v.text + ", 0");
    return {to, out, false};
  }
  return {to, v.text, false};
}
IRGenerator::Value IRGenerator::genExpr(const ast::ExprNode &e) {
  switch (e.kind) {
  case ast::NodeKind::IntLit:
    return genIntLit(static_cast<const ast::IntLit &>(e));
  case ast::NodeKind::BoolLit:
    return genBoolLit(static_cast<const ast::BoolLit &>(e));
  case ast::NodeKind::Unit:
    return {model_.typeOf(e), "", false};
  case ast::NodeKind::Path:
    return genPath(static_cast<const ast::Path &>(e));
  case ast::NodeKind::Unary:
    return genUnary(static_cast<const ast::Unary &>(e));
  case ast::NodeKind::Binary:
    return genBinary(static_cast<const ast::Binary &>(e));
  case ast::NodeKind::Assign:
    return genAssign(static_cast<const ast::Assign &>(e));
  case ast::NodeKind::Cast:
    return genCast(static_cast<const ast::Cast &>(e));
  case ast::NodeKind::Call:
    return genCall(static_cast<const ast::Call &>(e));
  case ast::NodeKind::If:
    return genIf(static_cast<const ast::If &>(e));
  case ast::NodeKind::While:
    return genWhile(static_cast<const ast::While &>(e));
  case ast::NodeKind::Loop:
    return genLoop(static_cast<const ast::Loop &>(e));
  case ast::NodeKind::Break:
    return genBreak(static_cast<const ast::Break &>(e));
  case ast::NodeKind::Continue:
    return genContinue(static_cast<const ast::Continue &>(e));
  case ast::NodeKind::Return:
    return genReturn(static_cast<const ast::Return &>(e));
  case ast::NodeKind::Block:
    return genBlock(static_cast<const ast::Block &>(e));
  case ast::NodeKind::StructExpr:
    return genStructExpr(static_cast<const ast::StructExpr &>(e));
  case ast::NodeKind::ArrayLit:
    return genArrayLit(static_cast<const ast::ArrayLit &>(e));
  case ast::NodeKind::ArrayRepeat:
    return genArrayRepeat(static_cast<const ast::ArrayRepeat &>(e));
  case ast::NodeKind::FieldExpr: {
    Place p = genFieldPlace(static_cast<const ast::FieldExpr &>(e));
    return loadFrom(p);
  }
  case ast::NodeKind::Index: {
    Place p = genIndexPlace(static_cast<const ast::Index &>(e));
    return loadFrom(p);
  }
  case ast::NodeKind::MethodCall:
    return genMethodCall(static_cast<const ast::MethodCall &>(e));
  default:
    return {model_.typeOf(e), "", false};
  }
}
IRGenerator::Place IRGenerator::genPlace(const ast::ExprNode &e) {
  switch (e.kind) {
  case ast::NodeKind::Path: {
    const auto &p = static_cast<const ast::Path &>(e);
    if (p.path.segments.size() == 1) {
      const std::string slot = lookupLocal(p.path.segments[0].ident);
      if (!slot.empty()) {
        return {model_.typeOf(e), slot};
      }
    }
    break;
  }
  case ast::NodeKind::Unary: {
    const auto &u = static_cast<const ast::Unary &>(e);
    if (u.op == ast::UnOp::DEREF) {
      Value ptr = genExpr(*u.operand); // 解引用得到目标的地址
      return {model_.typeOf(e), ptr.text};
    }
    break;
  }
  case ast::NodeKind::FieldExpr:
    return genFieldPlace(static_cast<const ast::FieldExpr &>(e));
  case ast::NodeKind::Index:
    return genIndexPlace(static_cast<const ast::Index &>(e));
  default:
    break;
  }
  return {model_.typeOf(e), "%invalid.place"};
}
bool IRGenerator::isPlaceKind(ast::NodeKind k) const {
  return k == ast::NodeKind::Path || k == ast::NodeKind::Unary ||
         k == ast::NodeKind::FieldExpr || k == ast::NodeKind::Index;
}
IRGenerator::Place IRGenerator::genPlaceOrTemp(const ast::ExprNode &e) {
  if (isPlaceKind(e.kind)) {
    Place p = genPlace(e);
    if (p.addr != "%invalid.place") {
      return p;
    }
  }
  Value v = genExpr(e);
  const std::string slot = newSlot(v.type, "tmp");
  storeTo({v.type, slot}, v);
  return {v.type, slot};
}
IRGenerator::Value IRGenerator::genIf(const ast::If &e) {
  Value cond = genExpr(*e.cond);
  const auto *t = model_.typeOf(e);
  const bool needValue = t != nullptr && t->kind != sema::TypeKind::Unit;
  const std::string thenL = newLabel("if.then");
  const std::string elseL = newLabel("if.else");
  const std::string endL = newLabel("if.end");
  const std::string slot = needValue ? newSlot(t, "if") : "";
  emitLine("br i1 " + cond.text + ", label %" + thenL + ", label %" + elseL);
  body_ += thenL + ":\n";
  terminated_ = false;
  Value tv = genExpr(*e.then_);
  if (!terminated_) {
    if (needValue)
      storeTo({t, slot}, tv);
    emitLine("br label %" + endL);
  }
  body_ += elseL + ":\n";
  terminated_ = false;
  if (e.else_ != nullptr) {
    Value ev = genExpr(*e.else_);
    if (!terminated_) {
      if (needValue)
        storeTo({t, slot}, ev);
      emitLine("br label %" + endL);
    }
  } else {
    emitLine("br label %" + endL);
  }
  body_ += endL + ":\n";
  terminated_ = false;
  if (!needValue) {
    return {t, "", false};
  }
  return loadFrom({t, slot});
}
IRGenerator::Value IRGenerator::genWhile(const ast::While &e) {
  const std::string condL = newLabel("while.cond");
  const std::string bodyL = newLabel("while.body");
  const std::string endL = newLabel("while.end");
  emitLine("br label %" + condL);
  body_ += condL + ":\n";
  Value cond = genExpr(*e.cond);
  emitLine("br i1 " + cond.text + ", label %" + bodyL + ", label %" + endL);
  body_ += bodyL + ":\n";
  loops_.push_back({endL, condL, "", nullptr});
  terminated_ = false;
  genExpr(*e.body);
  if (!terminated_)
    emitLine("br label %" + condL);
  loops_.pop_back();
  body_ += endL + ":\n";
  terminated_ = false;
  return {model_.typeOf(e), "", false};
}
IRGenerator::Value IRGenerator::genLoop(const ast::Loop &e) {
  const auto *t = model_.typeOf(e);
  const bool needValue = t != nullptr && t->kind != sema::TypeKind::Unit;
  const std::string bodyL = newLabel("loop.body");
  const std::string endL = newLabel("loop.end");
  const std::string slot = needValue ? newSlot(t, "loop") : "";
  emitLine("br label %" + bodyL);
  body_ += bodyL + ":\n";
  loops_.push_back({endL, bodyL, slot, t});
  terminated_ = false;
  genExpr(*e.body);
  if (!terminated_)
    emitLine("br label %" + bodyL);
  loops_.pop_back();
  body_ += endL + ":\n";
  terminated_ = false;
  if (!needValue)
    return {t, "", false};
  return loadFrom({t, slot});
}
IRGenerator::Value IRGenerator::genBreak(const ast::Break &e) {
  if (loops_.empty()) {
    return {model_.typeOf(e), "", false};
  }
  const LoopCtx &ctx = loops_.back();
  if (e.value != nullptr) {
    Value v = genExpr(*e.value);
    if (!ctx.resultSlot.empty()) {
      storeTo({ctx.resultType, ctx.resultSlot}, v);
    }
  }
  emitLine("br label %" + ctx.breakLabel);
  terminated_ = true;
  return {model_.typeOf(e), "", false};
}
IRGenerator::Value IRGenerator::genContinue(const ast::Continue &e) {
  if (!loops_.empty()) {
    emitLine("br label %" + loops_.back().continueLabel);
    terminated_ = true;
  }
  return {model_.typeOf(e), "", false};
}
IRGenerator::Value IRGenerator::genReturn(const ast::Return &e) {
  if (e.value == nullptr) {
    emitLine("ret void");
    terminated_ = true;
    return {model_.typeOf(e), "", false};
  }
  Value v = genExpr(*e.value);
  v = coerceReference(v, curSig_.ret);
  if (curSig_.sret) {
    copyMemory(sretPtr_, v.text, curSig_.ret);
    emitLine("ret void");
  } else if (curSig_.ret->kind == sema::TypeKind::Unit) {
    emitLine("ret void");
  } else {
    emitLine("ret " + llvmValueType(curSig_.ret) + " " + v.text);
  }
  terminated_ = true;
  return {model_.typeOf(e), "", false};
}
IRGenerator::Value IRGenerator::genCall(const ast::Call &e) {
  const auto *r = model_.resolutionOf(e);
  if (r == nullptr) {
    return {model_.typeOf(e), "", false};
  }
  if (r->kind == sema::ResolutionKind::BoxNew) {
    return genBoxNew(e);
  }
  if (r->kind == sema::ResolutionKind::VecNew) {
    return genVecNew(e);
  }
  if (r->kind == sema::ResolutionKind::VecMethod && !e.args.empty()) {
    Value recv = genExpr(*e.args[0]);
    const auto *vecType = model_.typeOf(*e.args[0]);
    if (vecType->kind == sema::TypeKind::Ref) {
      recv = {vecType->elem, recv.text, true};
    }
    if (r->name == "len") {
      return genVecLen(recv);
    }
    if (r->name == "is_empty") {
      return genVecIsEmpty(recv);
    }
    if (r->name == "push" && e.args.size() == 2) {
      Value value = genExpr(*e.args[1]);
      genVecPush(recv, value);
      return {model_.unitType(), "", false};
    }
    if (r->name == "remove" && e.args.size() == 2) {
      Value index = genExpr(*e.args[1]);
      return genVecRemove(recv, index);
    }
    if (r->name == "clone") {
      return genVecClone(recv);
    }
  }
  if (r->kind == sema::ResolutionKind::BuiltinIo) {
    if (r->name == "get_i32") {
      const std::string out = newTemp();
      emitLine(out + " = call i32 @\"rx.get_i32\"()");
      return {model_.typeOf(e), out, false};
    }
    if (!e.args.empty()) {
      Value v = genExpr(*e.args[0]);
      const std::string fn =
          r->name == "print_i32" ? "@\"rx.print_i32\"" : "@\"rx.println_i32\"";
      emitLine("call void " + fn + "(i32 " + v.text + ")");
    }
    return {model_.typeOf(e), "", false};
  }
  if (r->kind == sema::ResolutionKind::BoxClone) {
    const auto *target = model_.typeOf(e); // Box<T>
    if (target == nullptr || target->kind != sema::TypeKind::Box ||
        e.args.empty()) {
      return {target, "", false};
    }
    Value recv = genExpr(*e.args[0]);
    const auto *at = model_.typeOf(*e.args[0]);
    if (at != nullptr && at->kind == sema::TypeKind::Ref) {
      recv = loadFrom({at->elem, recv.text});
      at = at->elem;
    }
    if (at != nullptr && at->kind == sema::TypeKind::Box) {
      return genCloneValue(recv, at);
    }
    return {target, "", false};
  }
  if (r->kind == sema::ResolutionKind::DerivedClone) {
    const auto *target = model_.typeOf(e);
    Value arg = genExpr(*e.args[0]);
    return genCloneValue({target, arg.text, true}, target);
  }
  if (r->function == nullptr) {
    return {model_.typeOf(e), "", false};
  }
  auto sigIt = sigs_.find(r->function);
  if (sigIt == sigs_.end()) {
    return {model_.typeOf(e), "", false};
  }
  const FnSig &sig = sigIt->second;
  std::vector<Value> args;
  for (const auto &a : e.args) {
    args.push_back(genExpr(*a));
  }
  for (size_t i = 0; i < args.size() && i < sig.params.size(); i++) {
    args[i] = coerceReference(args[i], sig.params[i]);
  }
  std::string retSlot;
  if (sig.sret) {
    retSlot = newSlot(sig.ret, "call.ret");
  }
  std::string callArgs;
  auto addArg = [&](const std::string &text) {
    if (!callArgs.empty())
      callArgs += ", ";
    callArgs += text;
  };
  if (sig.sret) {
    addArg("ptr " + retSlot);
  }
  for (size_t i = 0; i < args.size(); i++) {
    const auto *pt = sig.params[i];
    if (isAggregateType(pt)) {
      const std::string copy = newSlot(pt, "arg.copy");
      copyMemory(copy, args[i].text, pt);
      addArg("ptr " + copy);
    } else {
      addArg(llvmValueType(pt) + " " + args[i].text);
    }
  }
  if (sig.sret) {
    emitLine("call void " + sig.name + "(" + callArgs + ")");
    return {sig.ret, retSlot, true};
  }
  if (sig.ret->kind == sema::TypeKind::Unit) {
    emitLine("call void " + sig.name + "(" + callArgs + ")");
    return {sig.ret, "", false};
  }
  const std::string out = newTemp();
  emitLine(out + " = call " + llvmValueType(sig.ret) + " " + sig.name + "(" +
           callArgs + ")");
  return {sig.ret, out, false};
}
void IRGenerator::collectStructs() {
  for (const auto &item : crate_.items) {
    if (item->kind != ast::NodeKind::StructDef) {
      continue;
    }
    const auto &s = static_cast<const ast::StructDef &>(*item);
    structDecls_[&s] = llvmStructName(s.name);
  }
}
void IRGenerator::ensureStructType(const std::string &name,
                                   std::set<std::string> &done,
                                   std::set<std::string> &active) {
  if (done.count(name) != 0) {
    return;
  }
  if (active.count(name) != 0) {
    return;
  }
  const sema::Symbol *sym = model_.structSymbol(name);
  if (sym == nullptr) {
    return;
  }
  active.insert(name);
  std::function<void(const sema::SemaType *)> ensureInline =
      [&](const sema::SemaType *t) {
        if (t->kind == sema::TypeKind::Struct) {
          ensureStructType(t->structName, done, active);
        } else if (t->kind == sema::TypeKind::Array) {
          ensureInline(t->elem);
        }
      };
  for (const auto &field : sym->fields) {
    ensureInline(field.type);
  }
  active.erase(name);

  typeDefs_ += "%rx.struct." + name + " = type { ";
  for (size_t i = 0; i < sym->fields.size(); i++) {
    if (i != 0) {
      typeDefs_ += ", ";
    }
    typeDefs_ += llvmMemType(sym->fields[i].type);
  }
  typeDefs_ += " }\n";
  done.insert(name);
}
void IRGenerator::emitTypeDefs() {
  typeDefs_.clear();
  typeDefs_ += "%rx.Vec = type { ptr, i32, i32 }\n\n";
  std::set<std::string> done;
  std::set<std::string> active;
  for (const auto &[def, name] : structDecls_) {
    (void)name;
    ensureStructType(def->name, done, active);
  }
}
IRGenerator::Place IRGenerator::genFieldPlace(const ast::FieldExpr &e) {
  const auto *r = model_.resolutionOf(e);
  if (r == nullptr || r->kind != sema::ResolutionKind::Field) {
    return {model_.typeOf(e), "%invalid.place"};
  }
  const sema::SemaType *recvType = model_.typeOf(*e.receiver);
  const sema::SemaType *structType = recvType;
  std::string structAddr;
  if (recvType->kind == sema::TypeKind::Ref ||
      recvType->kind == sema::TypeKind::Box) {
    Value base = genExpr(*e.receiver);
    structType = recvType->elem;
    structAddr = base.text;
  } else {
    Place base = genPlaceOrTemp(*e.receiver);
    structAddr = base.addr;
  }
  const std::string addr = newTemp();
  emitLine(addr + " = getelementptr inbounds " + llvmMemType(structType) +
           ", ptr " + structAddr + ", i32 0, i32 " +
           std::to_string(r->fieldIndex));
  return {model_.typeOf(e), addr};
}
IRGenerator::Place IRGenerator::genIndexPlace(const ast::Index &e) {
  const sema::SemaType *recvType = model_.typeOf(*e.receiver);
  Value base = genExpr(*e.receiver);
  const sema::SemaType *arrayType = recvType;

  // 递归解开 Ref/Box：例如 Box<&mut Vec<T>>、Ref<Box<[T; N]>>。
  while (arrayType != nullptr && (arrayType->kind == sema::TypeKind::Ref ||
                                  arrayType->kind == sema::TypeKind::Box)) {
    const sema::SemaType *inner = arrayType->elem;
    if (inner->kind == sema::TypeKind::Vec ||
        inner->kind == sema::TypeKind::Array) {
      // base.text 已经指向容器本身（Box<Vec> / &Vec / &[T;N]）。
      arrayType = inner;
    } else {
      // Box<&mut Vec> / Ref<Box<Vec>>：先 load 出下一层指针。
      base = loadFrom({inner, base.text});
      arrayType = inner;
    }
  }

  if (arrayType != nullptr && arrayType->kind == sema::TypeKind::Vec) {
    Value index = genExpr(*e.index);
    return {arrayType->elem,
            vecElemAddr(base.text, arrayType->elem, index.text)};
  }
  if (arrayType == nullptr || arrayType->kind != sema::TypeKind::Array) {
    return {model_.typeOf(e), "%invalid.place"};
  }
  Value index = genExpr(*e.index);
  const std::string addr = newTemp();
  emitLine(addr + " = getelementptr inbounds " + llvmMemType(arrayType) +
           ", ptr " + base.text + ", i32 0, i32 " + index.text);
  return {arrayType->elem, addr};
}
IRGenerator::Value IRGenerator::genStructExpr(const ast::StructExpr &e) {
  const sema::SemaType *t = model_.typeOf(e);
  if (t == nullptr) {
    return {nullptr, "", false};
  }
  const sema::Symbol *sym = model_.structSymbol(t->structName);
  if (sym == nullptr) {
    return {t, "", false};
  }
  const std::string slot = newSlot(t, "struct");
  emitLine("store " + llvmMemType(t) + " zeroinitializer, ptr " + slot);
  for (const auto &init : e.fields) {
    int index = -1;
    for (int i = 0; i < static_cast<int>(sym->fields.size()); i++) {
      if (sym->fields[i].name == init->name) {
        index = i;
        break;
      }
    }
    if (index < 0) {
      continue;
    }
    Value value = genExpr(*init->value);
    value = coerceReference(value, sym->fields[index].type);
    const std::string fieldAddr = newTemp();
    emitLine(fieldAddr + " = getelementptr inbounds " + llvmMemType(t) +
             ", ptr " + slot + ", i32 0, i32 " + std::to_string(index));
    storeTo({sym->fields[index].type, fieldAddr}, value);
  }
  return {t, slot, true};
}
IRGenerator::Value IRGenerator::genArrayLit(const ast::ArrayLit &e) {
  const sema::SemaType *t = model_.typeOf(e);
  const std::string slot = newSlot(t, "array");
  emitLine("store " + llvmMemType(t) + " zeroinitializer, ptr " + slot);
  for (size_t i = 0; i < e.elems.size(); i++) {
    Value v = genExpr(*e.elems[i]);
    v = coerceReference(v, t->elem);
    const std::string addr = newTemp();
    emitLine(addr + " = getelementptr inbounds " + llvmMemType(t) + ", ptr " +
             slot + ", i32 0, i32 " + std::to_string(i));
    storeTo({t->elem, addr}, v);
  }
  return {t, slot, true};
}
IRGenerator::Value IRGenerator::genArrayRepeat(const ast::ArrayRepeat &e) {
  const sema::SemaType *t = model_.typeOf(e);
  const std::string slot = newSlot(t, "array.repeat");
  Value elem = genExpr(*e.elem);
  elem = coerceReference(elem, t->elem);
  const std::string iSlot = "%slot.repeat.i." + std::to_string(tempId_++);
  entryAllocas_ += "  " + iSlot + " = alloca i32\n";
  emitLine("store i32 0, ptr " + iSlot);
  const std::string condL = newLabel("repeat.cond");
  const std::string bodyL = newLabel("repeat.body");
  const std::string endL = newLabel("repeat.end");
  emitLine("br label %" + condL);
  body_ += condL + ":\n";
  const std::string i = newTemp();
  emitLine(i + " = load i32, ptr " + iSlot);
  const std::string cmp = newTemp();
  emitLine(cmp + " = icmp slt i32 " + i + ", " + std::to_string(t->arrayLen));
  emitLine("br i1 " + cmp + ", label %" + bodyL + ", label %" + endL);
  body_ += bodyL + ":\n";
  const std::string addr = newTemp();
  emitLine(addr + " = getelementptr inbounds " + llvmMemType(t) + ", ptr " +
           slot + ", i32 0, i32 " + i);
  storeTo({t->elem, addr}, elem);
  const std::string next = newTemp();
  emitLine(next + " = add i32 " + i + ", 1");
  emitLine("store i32 " + next + ", ptr " + iSlot);
  emitLine("br label %" + condL);
  body_ += endL + ":\n";
  return {t, slot, true};
}
IRGenerator::Value IRGenerator::genMethodCall(const ast::MethodCall &e) {
  const auto *r = model_.resolutionOf(e);
  if (r == nullptr) {
    return {model_.typeOf(e), "", false};
  }
  if (r->kind == sema::ResolutionKind::ArrayLen) {
    const auto *arr = model_.typeOf(*e.receiver);
    return {model_.typeOf(e), std::to_string(arr->arrayLen), false};
  }
  if (r->kind == sema::ResolutionKind::VecMethod) {
    Value recv = genExpr(*e.receiver);
    if (r->name == "len") {
      return genVecLen(recv);
    }
    if (r->name == "is_empty") {
      return genVecIsEmpty(recv);
    }
    if (r->name == "push") {
      Value value = genExpr(*e.args[0]);
      return genVecPush(recv, value);
    }
    if (r->name == "remove") {
      Value index = genExpr(*e.args[0]);
      return genVecRemove(recv, index);
    }
    if (r->name == "clone") {
      return genVecClone(recv);
    }
  }
  if (r->kind == sema::ResolutionKind::BoxClone) {
    Value recv = genExpr(*e.receiver);
    const sema::SemaType *bt = model_.typeOf(*e.receiver);
    if (bt->kind == sema::TypeKind::Ref) {
      recv = loadFrom({bt->elem, recv.text});
      bt = bt->elem;
    }
    if (bt->kind == sema::TypeKind::Box) {
      return genCloneValue(recv, bt);
    }
  }
  if (r->kind == sema::ResolutionKind::DerivedClone) {
    const auto *target = model_.typeOf(e);
    Value recv = genExpr(*e.receiver);
    // 共享引用自身的 clone：复制引用指针，不复制目标。
    if (target != nullptr && target->kind == sema::TypeKind::Ref) {
      return {target, recv.text, false};
    }
    return genCloneValue({target, recv.text, isAggregateType(target)}, target);
  }
  if (r->kind == sema::ResolutionKind::Method && r->function != nullptr) {
    const FnSig &sig = sigs_.at(r->function);
    Value recv = receiverAddress(*e.receiver);
    std::vector<Value> args;
    args.push_back(recv);
    for (const auto &a : e.args) {
      args.push_back(genExpr(*a));
    }
    return emitUserCall(sig, args);
  }
  return {model_.typeOf(e), "", false};
}
IRGenerator::Value IRGenerator::emitUserCall(const FnSig &sig,
                                             const std::vector<Value> &args) {
  std::string retSlot;
  if (sig.sret) {
    retSlot = newSlot(sig.ret, "call.ret");
  }
  std::vector<Value> callValues = args;
  for (size_t i = 0; i < callValues.size() && i < sig.params.size(); i++) {
    callValues[i] = coerceReference(callValues[i], sig.params[i]);
  }
  std::string callArgs;
  auto addArg = [&](const std::string &text) {
    if (!callArgs.empty())
      callArgs += ", ";
    callArgs += text;
  };
  if (sig.sret) {
    addArg("ptr " + retSlot);
  }
  for (size_t i = 0; i < callValues.size(); i++) {
    const auto *pt = sig.params[i];
    if (isAggregateType(pt)) {
      const std::string copy = newSlot(pt, "arg.copy");
      copyMemory(copy, callValues[i].text, pt);
      addArg("ptr " + copy);
    } else {
      addArg(llvmValueType(pt) + " " + callValues[i].text);
    }
  }
  if (sig.sret) {
    emitLine("call void " + sig.name + "(" + callArgs + ")");
    return {sig.ret, retSlot, true};
  }
  if (sig.ret->kind == sema::TypeKind::Unit) {
    emitLine("call void " + sig.name + "(" + callArgs + ")");
    return {sig.ret, "", false};
  }
  const std::string out = newTemp();
  emitLine(out + " = call " + llvmValueType(sig.ret) + " " + sig.name + "(" +
           callArgs + ")");
  return {sig.ret, out, false};
}
IRGenerator::Value IRGenerator::genCloneValue(const Value &src,
                                              const sema::SemaType *t) {
  if (t == nullptr) {
    return src;
  }
  using sema::TypeKind;
  // 标量/引用：按位复制。&mut T 的 clone 也是复制引用本身。
  if (t->kind != TypeKind::Struct && t->kind != TypeKind::Array &&
      t->kind != TypeKind::Vec && t->kind != TypeKind::Box) {
    return src;
  }
  // Box：malloc 新块，clone 目标，返回新指针。
  if (t->kind == TypeKind::Box) {
    const auto *elem = t->elem;
    Value elemValue = loadFrom({elem, src.text});
    Value cloned = genCloneValue(elemValue, elem);
    const int64_t size = layoutOf(elem, model_).size;
    const std::string mem = newTemp();
    emitLine(mem + " = call ptr @malloc(i32 " + std::to_string(size) + ")");
    storeTo({elem, mem}, cloned);
    return {t, mem, false};
  }
  // 结构体/数组/Vec：调用独立 helper，避免递归类型编译期无限展开。
  const std::string dst = newSlot(t, "clone");
  emitLine("call void " + cloneName(t) + "(ptr " + dst + ", ptr " + src.text +
           ")");
  return {t, dst, true};
}
IRGenerator::Value IRGenerator::genEqValue(const Value &a, const Value &b,
                                           const sema::SemaType *t) {
  if (t == nullptr) {
    return {model_.boolType(), "false", false};
  }
  using sema::TypeKind;
  // 标量
  if (t->kind == TypeKind::Bool) {
    const std::string out = newTemp();
    emitLine(out + " = icmp eq i1 " + a.text + ", " + b.text);
    return {model_.boolType(), out, false};
  }
  if (t->isInteger()) {
    const std::string out = newTemp();
    emitLine(out + " = icmp eq i32 " + a.text + ", " + b.text);
    return {model_.boolType(), out, false};
  }
  // 引用：比较目标值。
  if (t->kind == TypeKind::Ref) {
    Value av = loadFrom({t->elem, a.text});
    Value bv = loadFrom({t->elem, b.text});
    return genEqValue(av, bv, t->elem);
  }
  // Box：先解引用，再比较目标值。
  if (t->kind == TypeKind::Box) {
    Value av = loadFrom({t->elem, a.text});
    Value bv = loadFrom({t->elem, b.text});
    return genEqValue(av, bv, t->elem);
  }
  // 结构体/数组/Vec：调用独立 helper，递归类型只在运行期递归。
  if (t->kind == TypeKind::Struct || t->kind == TypeKind::Array ||
      t->kind == TypeKind::Vec) {
    const std::string out = newTemp();
    emitLine(out + " = call i1 " + eqName(t) + "(ptr " + a.text + ", ptr " +
             b.text + ")");
    return {model_.boolType(), out, false};
  }
  return {model_.boolType(), "false", false};
}
std::string IRGenerator::vecAddress(const Value &v) {
  const sema::SemaType *t = v.type;
  std::string addr = v.text;
  while (t != nullptr) {
    if (t->kind == sema::TypeKind::Vec) {
      return addr;
    }
    if (t->kind == sema::TypeKind::Ref) {
      const sema::SemaType *inner = t->elem;
      if (inner->kind == sema::TypeKind::Vec) {
        return addr;
      }
      Value next = loadFrom({inner, addr});
      addr = next.text;
      t = inner;
      continue;
    }
    if (t->kind == sema::TypeKind::Box) {
      const sema::SemaType *inner = t->elem;
      if (inner->kind == sema::TypeKind::Vec) {
        return addr;
      }
      Value next = loadFrom({inner, addr});
      addr = next.text;
      t = inner;
      continue;
    }
    break;
  }
  return addr;
}
const sema::SemaType *IRGenerator::vecTypeOf(const Value &v) {
  const sema::SemaType *t = v.type;
  while (t != nullptr &&
         (t->kind == sema::TypeKind::Ref || t->kind == sema::TypeKind::Box)) {
    t = t->elem;
  }
  return t;
}
std::string IRGenerator::vecField(const std::string &vecAddr, int field) {
  const std::string addr = newTemp();
  emitLine(addr + " = getelementptr inbounds %rx.Vec, ptr " + vecAddr +
           ", i32 0, i32 " + std::to_string(field));
  return addr;
}
IRGenerator::Value IRGenerator::vecLenValue(const std::string &vecAddr) {
  const std::string ptr = vecField(vecAddr, 1);
  const std::string v = newTemp();
  emitLine(v + " = load i32, ptr " + ptr);
  return {model_.usizeType(), v, false};
}
std::string IRGenerator::vecElemAddr(const std::string &vecAddr,
                                     const sema::SemaType *elem,
                                     const std::string &index) {
  const std::string dataPtr = vecField(vecAddr, 0);
  const std::string data = newTemp();
  emitLine(data + " = load ptr, ptr " + dataPtr);
  const std::string addr = newTemp();
  emitLine(addr + " = getelementptr inbounds " + llvmMemType(elem) + ", ptr " +
           data + ", i32 " + index);
  return addr;
}
IRGenerator::Value IRGenerator::genBoxNew(const ast::Call &e) {
  const auto *boxType = model_.typeOf(e); // Box<T>
  if (boxType == nullptr || boxType->kind != sema::TypeKind::Box) {
    return {boxType, "", false};
  }
  const auto *elem = boxType->elem;
  Value value = genExpr(*e.args[0]);
  const int64_t size = layoutOf(elem, model_).size;
  const std::string mem = newTemp();
  emitLine(mem + " = call ptr @malloc(i32 " + std::to_string(size) + ")");
  storeTo({elem, mem}, value);
  return {boxType, mem, false};
}
IRGenerator::Value IRGenerator::genVecNew(const ast::Call &e) {
  const auto *vecType = model_.typeOf(e);
  const std::string slot = newSlot(vecType, "vec");
  emitLine("store %rx.Vec zeroinitializer, ptr " + slot);
  return {vecType, slot, true};
}
IRGenerator::Value IRGenerator::genVecLen(const Value &recv) {
  const std::string vec = vecAddress(recv);
  return vecLenValue(vec);
}
IRGenerator::Value IRGenerator::genVecIsEmpty(const Value &recv) {
  Value len = genVecLen(recv);
  const std::string out = newTemp();
  emitLine(out + " = icmp eq i32 " + len.text + ", 0");
  return {model_.boolType(), out, false};
}
IRGenerator::Value IRGenerator::genVecPush(const Value &recv,
                                           const Value &value) {
  const std::string vec = vecAddress(recv);
  const auto *vecType = vecTypeOf(recv);
  const auto *elem = vecType->elem;
  const int64_t elemSize = layoutOf(elem, model_).size;
  const std::string lenPtr = vecField(vec, 1);
  const std::string capPtr = vecField(vec, 2);
  const std::string len = newTemp();
  emitLine(len + " = load i32, ptr " + lenPtr);
  const std::string cap = newTemp();
  emitLine(cap + " = load i32, ptr " + capPtr);
  const std::string needGrow = newTemp();
  emitLine(needGrow + " = icmp eq i32 " + len + ", " + cap);
  const std::string growL = newLabel("vec.grow");
  const std::string storeL = newLabel("vec.store");
  emitLine("br i1 " + needGrow + ", label %" + growL + ", label %" + storeL);
  body_ += growL + ":\n";
  const std::string isZero = newTemp();
  emitLine(isZero + " = icmp eq i32 " + cap + ", 0");
  const std::string doubled = newTemp();
  emitLine(doubled + " = mul i32 " + cap + ", 2");
  const std::string newCap = newTemp();
  emitLine(newCap + " = select i1 " + isZero + ", i32 4, i32 " + doubled);
  const std::string bytes = newTemp();
  emitLine(bytes + " = mul i32 " + newCap + ", " + std::to_string(elemSize));
  const std::string newData = newTemp();
  emitLine(newData + " = call ptr @malloc(i32 " + bytes + ")");
  const std::string oldBytes = newTemp();
  emitLine(oldBytes + " = mul i32 " + len + ", " + std::to_string(elemSize));
  const std::string dataPtr = vecField(vec, 0);
  const std::string oldData = newTemp();
  emitLine(oldData + " = load ptr, ptr " + dataPtr);
  emitLine("call void @llvm.memcpy.p0.p0.i32(ptr " + newData + ", ptr " +
           oldData + ", i32 " + oldBytes + ", i1 false)");
  emitLine("store ptr " + newData + ", ptr " + dataPtr);
  emitLine("store i32 " + newCap + ", ptr " + capPtr);
  emitLine("br label %" + storeL);
  body_ += storeL + ":\n";
  const std::string len2 = newTemp();
  emitLine(len2 + " = load i32, ptr " + lenPtr);
  const std::string data2Ptr = vecField(vec, 0);
  const std::string data2 = newTemp();
  emitLine(data2 + " = load ptr, ptr " + data2Ptr);

  const std::string dst = newTemp();
  emitLine(dst + " = getelementptr inbounds " + llvmMemType(elem) + ", ptr " +
           data2 + ", i32 " + len2);
  storeTo({elem, dst}, value);

  const std::string next = newTemp();
  emitLine(next + " = add i32 " + len2 + ", 1");
  emitLine("store i32 " + next + ", ptr " + lenPtr);
  return {model_.unitType(), "", false};
}
IRGenerator::Value IRGenerator::genVecRemove(const Value &recv,
                                             const Value &index) {
  const std::string vec = vecAddress(recv);
  const auto *vecType = vecTypeOf(recv);
  const auto *elem = vecType->elem;
  const int64_t elemSize = layoutOf(elem, model_).size;
  const std::string dataPtr = vecField(vec, 0);
  const std::string lenPtr = vecField(vec, 1);
  const std::string data = newTemp();
  emitLine(data + " = load ptr, ptr " + dataPtr);
  const std::string len = newTemp();
  emitLine(len + " = load i32, ptr " + lenPtr);
  const std::string src = newTemp();
  emitLine(src + " = getelementptr inbounds " + llvmMemType(elem) + ", ptr " +
           data + ", i32 " + index.text);
  const std::string result = newSlot(elem, "vec.remove");
  Value removed = loadFrom({elem, src});
  storeTo({elem, result}, removed);
  const std::string iPlus1 = newTemp();
  emitLine(iPlus1 + " = add i32 " + index.text + ", 1");
  const std::string dst = newTemp();
  emitLine(dst + " = getelementptr inbounds " + llvmMemType(elem) + ", ptr " +
           data + ", i32 " + iPlus1);
  const std::string remaining = newTemp();
  emitLine(remaining + " = sub i32 " + len + ", " + iPlus1);
  const std::string bytes = newTemp();
  emitLine(bytes + " = mul i32 " + remaining + ", " + std::to_string(elemSize));
  emitLine("call void @llvm.memmove.p0.p0.i32(ptr " + src + ", ptr " + dst +
           ", i32 " + bytes + ", i1 false)");
  const std::string newLen = newTemp();
  emitLine(newLen + " = sub i32 " + len + ", 1");
  emitLine("store i32 " + newLen + ", ptr " + lenPtr);
  return loadFrom({elem, result});
}
IRGenerator::Place IRGenerator::genVecIndexPlace(const ast::Index &e) {
  Value recv = genExpr(*e.receiver);
  const std::string vec = vecAddress(recv);
  const auto *vecType = vecTypeOf(recv);
  Value index = genExpr(*e.index);
  const std::string addr = vecElemAddr(vec, vecType->elem, index.text);
  return {vecType->elem, addr};
}
IRGenerator::Value IRGenerator::genVecClone(const Value &recv) {
  const std::string vec = vecAddress(recv);
  const auto *vecType = vecTypeOf(recv);
  const auto *elem = vecType->elem;
  const int64_t elemSize = layoutOf(elem, model_).size;
  const std::string lenPtr = vecField(vec, 1);
  const std::string len = newTemp();
  emitLine(len + " = load i32, ptr " + lenPtr);
  const std::string dataPtr = vecField(vec, 0);
  const std::string data = newTemp();
  emitLine(data + " = load ptr, ptr " + dataPtr);

  const std::string out = newSlot(vecType, "vec.clone");
  emitLine("store %rx.Vec zeroinitializer, ptr " + out);

  const std::string bytes = newTemp();
  emitLine(bytes + " = mul i32 " + len + ", " + std::to_string(elemSize));
  const std::string newData = newTemp();
  emitLine(newData + " = call ptr @malloc(i32 " + bytes + ")");
  const std::string iSlot = "%slot.clone.i." + std::to_string(tempId_++);
  entryAllocas_ += "  " + iSlot + " = alloca i32\n";
  emitLine("store i32 0, ptr " + iSlot);
  const std::string condL = newLabel("clone.cond");
  const std::string bodyL = newLabel("clone.body");
  const std::string endL = newLabel("clone.end");
  emitLine("br label %" + condL);

  body_ += condL + ":\n";
  const std::string i = newTemp();
  emitLine(i + " = load i32, ptr " + iSlot);
  const std::string cmp = newTemp();
  emitLine(cmp + " = icmp slt i32 " + i + ", " + len);
  emitLine("br i1 " + cmp + ", label %" + bodyL + ", label %" + endL);

  body_ += bodyL + ":\n";
  const std::string src = newTemp();
  emitLine(src + " = getelementptr inbounds " + llvmMemType(elem) + ", ptr " +
           data + ", i32 " + i);
  Value item = loadFrom({elem, src});
  Value cloned = genCloneValue(item, elem);
  const std::string dst = newTemp();
  emitLine(dst + " = getelementptr inbounds " + llvmMemType(elem) + ", ptr " +
           newData + ", i32 " + i);
  storeTo({elem, dst}, cloned);
  const std::string next = newTemp();
  emitLine(next + " = add i32 " + i + ", 1");
  emitLine("store i32 " + next + ", ptr " + iSlot);
  emitLine("br label %" + condL);
  body_ += endL + ":\n";
  emitLine("store ptr " + newData + ", ptr " + vecField(out, 0));
  emitLine("store i32 " + len + ", ptr " + vecField(out, 1));
  emitLine("store i32 " + len + ", ptr " + vecField(out, 2));
  return {vecType, out, true};
}

IRGenerator::Value IRGenerator::receiverAddress(const ast::ExprNode &receiver) {
  const sema::SemaType *t = model_.typeOf(receiver);
  Value v = genExpr(receiver);
  while (t != nullptr && t->kind == sema::TypeKind::Ref) {
    t = t->elem;
    if (t->kind == sema::TypeKind::Box) {
      v = loadFrom({t, v.text});
      t = t->elem;
    } else if (t->kind == sema::TypeKind::Ref) {
      v = loadFrom({t, v.text});
    }
  }
  if (t != nullptr && t->kind == sema::TypeKind::Box) {
    t = t->elem;
  }
  return {t, v.text, isAggregateType(t)};
}
std::string IRGenerator::typeKey(const sema::SemaType *t) const {
  if (t == nullptr) {
    return "unknown";
  }
  using sema::TypeKind;
  switch (t->kind) {
  case TypeKind::Unit:
    return "unit";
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
  case TypeKind::Never:
    return "never";
  case TypeKind::Ref:
    return "ref" + std::string(t->mut_ ? "mut." : ".") + typeKey(t->elem);
  case TypeKind::Box:
    return "box." + typeKey(t->elem);
  case TypeKind::Vec:
    return "vec." + typeKey(t->elem);
  case TypeKind::Array:
    return "arr" + std::to_string(t->arrayLen) + "." + typeKey(t->elem);
  case TypeKind::Struct:
    return "s." + t->structName;
  default:
    return "unknown";
  }
}
std::string IRGenerator::cloneName(const sema::SemaType *t) const {
  return "@\"rx.clone." + typeKey(t) + "\"";
}
std::string IRGenerator::eqName(const sema::SemaType *t) const {
  return "@\"rx.eq." + typeKey(t) + "\"";
}
void IRGenerator::collectHelperType(const sema::SemaType *t) {
  if (t == nullptr) {
    return;
  }
  using sema::TypeKind;
  if (t->kind == TypeKind::Box || t->kind == TypeKind::Ref) {
    collectHelperType(t->elem);
    return;
  }
  if (t->kind != TypeKind::Struct && t->kind != TypeKind::Array &&
      t->kind != TypeKind::Vec) {
    return;
  }
  const std::string key = typeKey(t);
  if (helperTypes_.count(key) != 0) {
    return;
  }
  helperTypes_[key] = t;
  if (t->kind == TypeKind::Struct) {
    const sema::Symbol *sym = model_.structSymbol(t->structName);
    if (sym != nullptr) {
      for (const auto &field : sym->fields) {
        collectHelperType(field.type);
      }
    }
  } else if (t->kind == TypeKind::Array || t->kind == TypeKind::Vec) {
    collectHelperType(t->elem);
  }
}
void IRGenerator::collectHelperTypes() {
  helperTypes_.clear();
  for (const auto &[expr, t] : model_.exprTypes) {
    collectHelperType(t);
  }
  for (const auto &[name, sym] : model_.structs) {
    collectHelperType(sym.type);
  }
}
void IRGenerator::emitCloneHelper(const sema::SemaType *t) {
  const std::string savedBody = body_;
  const std::string savedAllocas = entryAllocas_;
  const bool savedTerminated = terminated_;
  const std::string savedCurBlock = curBlock_;
  body_.clear();
  entryAllocas_.clear();
  terminated_ = false;
  const std::string dst = "%dst";
  const std::string src = "%src";
  const std::string name = cloneName(t);
  if (t->kind == sema::TypeKind::Struct) {
    const sema::Symbol *sym = model_.structSymbol(t->structName);
    for (int i = 0; i < static_cast<int>(sym->fields.size()); i++) {
      const auto *ft = sym->fields[i].type;
      const std::string srcAddr = newTemp();
      emitLine(srcAddr + " = getelementptr inbounds " + llvmMemType(t) +
               ", ptr " + src + ", i32 0, i32 " + std::to_string(i));
      const std::string dstAddr = newTemp();
      emitLine(dstAddr + " = getelementptr inbounds " + llvmMemType(t) +
               ", ptr " + dst + ", i32 0, i32 " + std::to_string(i));

      if (isAggregateType(ft)) {
        emitLine("call void " + cloneName(ft) + "(ptr " + dstAddr + ", ptr " +
                 srcAddr + ")");
      } else if (ft->kind == sema::TypeKind::Box) {
        Value box = loadFrom({ft, srcAddr});
        Value cloned = genCloneValue(box, ft);
        storeTo({ft, dstAddr}, cloned);
      } else {
        Value v = loadFrom({ft, srcAddr});
        storeTo({ft, dstAddr}, v);
      }
    }
  } else if (t->kind == sema::TypeKind::Array) {
    const auto *elem = t->elem;
    const std::string iSlot = "%slot.clone.i." + std::to_string(tempId_++);
    entryAllocas_ += "  " + iSlot + " = alloca i32\n";
    emitLine("store i32 0, ptr " + iSlot);
    const std::string condL = newLabel("clone.arr.cond");
    const std::string bodyL = newLabel("clone.arr.body");
    const std::string endL = newLabel("clone.arr.end");
    emitLine("br label %" + condL);
    body_ += condL + ":\n";
    const std::string i = newTemp();
    emitLine(i + " = load i32, ptr " + iSlot);
    const std::string cmp = newTemp();
    emitLine(cmp + " = icmp slt i32 " + i + ", " + std::to_string(t->arrayLen));
    emitLine("br i1 " + cmp + ", label %" + bodyL + ", label %" + endL);
    body_ += bodyL + ":\n";
    const std::string srcAddr = newTemp();
    emitLine(srcAddr + " = getelementptr inbounds " + llvmMemType(t) +
             ", ptr " + src + ", i32 0, i32 " + i);
    const std::string dstAddr = newTemp();
    emitLine(dstAddr + " = getelementptr inbounds " + llvmMemType(t) +
             ", ptr " + dst + ", i32 0, i32 " + i);
    if (isAggregateType(elem)) {
      emitLine("call void " + cloneName(elem) + "(ptr " + dstAddr + ", ptr " +
               srcAddr + ")");
    } else if (elem->kind == sema::TypeKind::Box) {
      Value item = loadFrom({elem, srcAddr});
      Value cloned = genCloneValue(item, elem);
      storeTo({elem, dstAddr}, cloned);
    } else {
      Value item = loadFrom({elem, srcAddr});
      storeTo({elem, dstAddr}, item);
    }
    const std::string next = newTemp();
    emitLine(next + " = add i32 " + i + ", 1");
    emitLine("store i32 " + next + ", ptr " + iSlot);
    emitLine("br label %" + condL);
    body_ += endL + ":\n";
  } else if (t->kind == sema::TypeKind::Vec) {
    const auto *elem = t->elem;
    const int64_t elemSize = layoutOf(elem, model_).size;
    const std::string srcDataPtr = vecField(src, 0);
    const std::string srcLenPtr = vecField(src, 1);
    const std::string data = newTemp();
    emitLine(data + " = load ptr, ptr " + srcDataPtr);
    const std::string len = newTemp();
    emitLine(len + " = load i32, ptr " + srcLenPtr);
    const std::string bytes = newTemp();
    emitLine(bytes + " = mul i32 " + len + ", " + std::to_string(elemSize));
    const std::string newData = newTemp();
    emitLine(newData + " = call ptr @malloc(i32 " + bytes + ")");
    const std::string iSlot = "%slot.clone.vec.i." + std::to_string(tempId_++);
    entryAllocas_ += "  " + iSlot + " = alloca i32\n";
    emitLine("store i32 0, ptr " + iSlot);
    const std::string condL = newLabel("clone.vec.cond");
    const std::string bodyL = newLabel("clone.vec.body");
    const std::string endL = newLabel("clone.vec.end");
    emitLine("br label %" + condL);
    body_ += condL + ":\n";
    const std::string i = newTemp();
    emitLine(i + " = load i32, ptr " + iSlot);
    const std::string cmp = newTemp();
    emitLine(cmp + " = icmp slt i32 " + i + ", " + len);
    emitLine("br i1 " + cmp + ", label %" + bodyL + ", label %" + endL);
    body_ += bodyL + ":\n";
    const std::string srcAddr = newTemp();
    emitLine(srcAddr + " = getelementptr inbounds " + llvmMemType(elem) +
             ", ptr " + data + ", i32 " + i);
    const std::string dstAddr = newTemp();
    emitLine(dstAddr + " = getelementptr inbounds " + llvmMemType(elem) +
             ", ptr " + newData + ", i32 " + i);
    if (isAggregateType(elem)) {
      emitLine("call void " + cloneName(elem) + "(ptr " + dstAddr + ", ptr " +
               srcAddr + ")");
    } else if (elem->kind == sema::TypeKind::Box) {
      Value item = loadFrom({elem, srcAddr});
      Value cloned = genCloneValue(item, elem);
      storeTo({elem, dstAddr}, cloned);
    } else {
      Value item = loadFrom({elem, srcAddr});
      storeTo({elem, dstAddr}, item);
    }
    const std::string next = newTemp();
    emitLine(next + " = add i32 " + i + ", 1");
    emitLine("store i32 " + next + ", ptr " + iSlot);
    emitLine("br label %" + condL);
    body_ += endL + ":\n";
    emitLine("store ptr " + newData + ", ptr " + vecField(dst, 0));
    emitLine("store i32 " + len + ", ptr " + vecField(dst, 1));
    emitLine("store i32 " + len + ", ptr " + vecField(dst, 2));
  }
  emitLine("ret void");
  module_ << "define void " << name << "(ptr %dst, ptr %src) {\n";
  module_ << "entry:\n";
  module_ << entryAllocas_;
  module_ << body_;
  module_ << "}\n\n";
  body_ = savedBody;
  entryAllocas_ = savedAllocas;
  terminated_ = savedTerminated;
  curBlock_ = savedCurBlock;
}
void IRGenerator::emitEqHelper(const sema::SemaType *t) {
    const std::string savedBody = body_;
    const std::string savedAllocas = entryAllocas_;
    const bool savedTerminated = terminated_;

    body_.clear();
    entryAllocas_.clear();
    terminated_ = false;

    const std::string a = "%a";
    const std::string b = "%b";
    const std::string name = eqName(t);
    std::string result = "true";

    if (t->kind == sema::TypeKind::Struct) {
        const sema::Symbol* sym = model_.structSymbol(t->structName);
        for (int i = 0; i < static_cast<int>(sym->fields.size()); i++) {
            const auto* ft = sym->fields[i].type;
            const std::string aAddr = newTemp();
            emitLine(aAddr + " = getelementptr inbounds " + llvmMemType(t) +
                     ", ptr " + a + ", i32 0, i32 " + std::to_string(i));
            const std::string bAddr = newTemp();
            emitLine(bAddr + " = getelementptr inbounds " + llvmMemType(t) +
                     ", ptr " + b + ", i32 0, i32 " + std::to_string(i));
            Value av = loadFrom({ft, aAddr});
            Value bv = loadFrom({ft, bAddr});
            Value cmp = genEqValue(av, bv, ft);
            const std::string next = newTemp();
            emitLine(next + " = and i1 " + result + ", " + cmp.text);
            result = next;
        }
    } else if (t->kind == sema::TypeKind::Array) {
        const auto* elem = t->elem;
        const std::string iSlot = "%slot.eq.i." + std::to_string(tempId_++);
        entryAllocas_ += "  " + iSlot + " = alloca i32\n";
        emitLine("store i32 0, ptr " + iSlot);
        const std::string okSlot = "%slot.eq.ok." + std::to_string(tempId_++);
        entryAllocas_ += "  " + okSlot + " = alloca i32\n";
        emitLine("store i32 1, ptr " + okSlot);
        const std::string condL = newLabel("eq.arr.cond");
        const std::string bodyL = newLabel("eq.arr.body");
        const std::string endL = newLabel("eq.arr.end");
        emitLine("br label %" + condL);
        body_ += condL + ":\n";
        const std::string i = newTemp();
        emitLine(i + " = load i32, ptr " + iSlot);
        const std::string inRange = newTemp();
        emitLine(inRange + " = icmp slt i32 " + i + ", " +
                 std::to_string(t->arrayLen));
        emitLine("br i1 " + inRange + ", label %" + bodyL +
                 ", label %" + endL);
        body_ += bodyL + ":\n";
        const std::string aAddr = newTemp();
        emitLine(aAddr + " = getelementptr inbounds " + llvmMemType(t) +
                 ", ptr " + a + ", i32 0, i32 " + i);
        const std::string bAddr = newTemp();
        emitLine(bAddr + " = getelementptr inbounds " + llvmMemType(t) +
                 ", ptr " + b + ", i32 0, i32 " + i);
        Value av = loadFrom({elem, aAddr});
        Value bv = loadFrom({elem, bAddr});
        Value cmp = genEqValue(av, bv, elem);
        const std::string old = newTemp();
        emitLine(old + " = load i32, ptr " + okSlot);
        const std::string z = newTemp();
        emitLine(z + " = zext i1 " + cmp.text + " to i32");
        const std::string next = newTemp();
        emitLine(next + " = and i32 " + old + ", " + z);
        emitLine("store i32 " + next + ", ptr " + okSlot);
        const std::string iNext = newTemp();
        emitLine(iNext + " = add i32 " + i + ", 1");
        emitLine("store i32 " + iNext + ", ptr " + iSlot);
        emitLine("br label %" + condL);
        body_ += endL + ":\n";
        const std::string ok = newTemp();
        emitLine(ok + " = load i32, ptr " + okSlot);
        const std::string out = newTemp();
        emitLine(out + " = icmp ne i32 " + ok + ", 0");
        emitLine("ret i1 " + out);
    } else if (t->kind == sema::TypeKind::Vec) {
        const std::string aLenPtr = vecField(a, 1);
        const std::string bLenPtr = vecField(b, 1);
        const std::string aLen = newTemp();
        emitLine(aLen + " = load i32, ptr " + aLenPtr);
        const std::string bLen = newTemp();
        emitLine(bLen + " = load i32, ptr " + bLenPtr);
        const std::string lenEq = newTemp();
        emitLine(lenEq + " = icmp eq i32 " + aLen + ", " + bLen);
        const std::string lenOkL = newLabel("eq.vec.lenok");
        const std::string lenBadL = newLabel("eq.vec.lenbad");
        emitLine("br i1 " + lenEq + ", label %" + lenOkL +
                 ", label %" + lenBadL);
        body_ += lenBadL + ":\n";
        emitLine("ret i1 false");
        body_ += lenOkL + ":\n";
        const auto* elem = t->elem;
        const std::string aDataPtr = vecField(a, 0);
        const std::string bDataPtr = vecField(b, 0);
        const std::string aData = newTemp();
        emitLine(aData + " = load ptr, ptr " + aDataPtr);
        const std::string bData = newTemp();
        emitLine(bData + " = load ptr, ptr " + bDataPtr);
        const std::string iSlot = "%slot.eq.vec.i." +
                                  std::to_string(tempId_++);
        entryAllocas_ += "  " + iSlot + " = alloca i32\n";
        emitLine("store i32 0, ptr " + iSlot);
        const std::string okSlot = "%slot.eq.vec.ok." +
                                   std::to_string(tempId_++);
        entryAllocas_ += "  " + okSlot + " = alloca i32\n";
        emitLine("store i32 1, ptr " + okSlot);
        const std::string condL = newLabel("eq.vec.cond");
        const std::string bodyL = newLabel("eq.vec.body");
        const std::string endL = newLabel("eq.vec.end");
        emitLine("br label %" + condL);
        body_ += condL + ":\n";
        const std::string i = newTemp();
        emitLine(i + " = load i32, ptr " + iSlot);
        const std::string inRange = newTemp();
        emitLine(inRange + " = icmp slt i32 " + i + ", " + aLen);
        emitLine("br i1 " + inRange + ", label %" + bodyL +
                 ", label %" + endL);
        body_ += bodyL + ":\n";
        const std::string aAddr = newTemp();
        emitLine(aAddr + " = getelementptr inbounds " + llvmMemType(elem) +
                 ", ptr " + aData + ", i32 " + i);
        const std::string bAddr = newTemp();
        emitLine(bAddr + " = getelementptr inbounds " + llvmMemType(elem) +
                 ", ptr " + bData + ", i32 " + i);
        Value av = loadFrom({elem, aAddr});
        Value bv = loadFrom({elem, bAddr});
        Value cmp = genEqValue(av, bv, elem);
        const std::string old = newTemp();
        emitLine(old + " = load i32, ptr " + okSlot);
        const std::string z = newTemp();
        emitLine(z + " = zext i1 " + cmp.text + " to i32");
        const std::string next = newTemp();
        emitLine(next + " = and i32 " + old + ", " + z);
        emitLine("store i32 " + next + ", ptr " + okSlot);
        const std::string iNext = newTemp();
        emitLine(iNext + " = add i32 " + i + ", 1");
        emitLine("store i32 " + iNext + ", ptr " + iSlot);
        emitLine("br label %" + condL);
        body_ += endL + ":\n";
        const std::string ok = newTemp();
        emitLine(ok + " = load i32, ptr " + okSlot);
        const std::string out = newTemp();
        emitLine(out + " = icmp ne i32 " + ok + ", 0");
        emitLine("ret i1 " + out);
    }
    if (t->kind == sema::TypeKind::Struct) {
        emitLine("ret i1 " + result);
    }

    module_ << "define i1 " << name << "(ptr %a, ptr %b) {\n";
    module_ << "entry:\n";
    module_ << entryAllocas_;
    module_ << body_;
    module_ << "}\n\n";

    body_ = savedBody;
    entryAllocas_ = savedAllocas;
    terminated_ = savedTerminated;
}

} // namespace rx::ir
