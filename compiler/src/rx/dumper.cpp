#include "rx/dumper.hpp"

#include <cstddef>

namespace rx {

namespace {
const char* unOpName(ast::UnOp op) {
    switch (op) {
        case ast::UnOp::NEG: return "NEG";
        case ast::UnOp::NOT: return "NOT";
        case ast::UnOp::DEREF: return "DEREF";
        case ast::UnOp::REF: return "REF";
        case ast::UnOp::REF_MUT: return "REF_MUT";
        case ast::UnOp::REF2: return "REF2";
        case ast::UnOp::REF2_MUT: return "REF2_MUT";
    }
    return "?";
}
const char* binOpName(ast::BinOp op) {
    switch (op) {
        case ast::BinOp::OROR: return "OROR";
        case ast::BinOp::ANDAND: return "ANDAND";
        case ast::BinOp::EQ: return "EQ";
        case ast::BinOp::NE: return "NE";
        case ast::BinOp::LT: return "LT";
        case ast::BinOp::LE: return "LE";
        case ast::BinOp::GT: return "GT";
        case ast::BinOp::GE: return "GE";
        case ast::BinOp::SHR: return "SHR";
        case ast::BinOp::SHREQ: return "SHREQ";
        case ast::BinOp::BITOR: return "BITOR";
        case ast::BinOp::BITXOR: return "BITXOR";
        case ast::BinOp::BITAND: return "BITAND";
        case ast::BinOp::SHL: return "SHL";
        case ast::BinOp::ADD: return "ADD";
        case ast::BinOp::SUB: return "SUB";
        case ast::BinOp::MUL: return "MUL";
        case ast::BinOp::DIV: return "DIV";
        case ast::BinOp::REM: return "REM";
    }
    return "?";
}
const char* assignOpName(ast::AssignOp op) {
    switch (op) {
        case ast::AssignOp::ASSIGN: return "ASSIGN";
        case ast::AssignOp::ADD: return "ADD";
        case ast::AssignOp::SUB: return "SUB";
        case ast::AssignOp::MUL: return "MUL";
        case ast::AssignOp::DIV: return "DIV";
        case ast::AssignOp::REM: return "REM";
        case ast::AssignOp::BITAND: return "BITAND";
        case ast::AssignOp::BITOR: return "BITOR";
        case ast::AssignOp::BITXOR: return "BITXOR";
        case ast::AssignOp::SHL: return "SHL";
        case ast::AssignOp::SHR: return "SHR";
    }
    return "?";
}
} // namespace

std::string AstDumper::dump(const ast::Node& node) {
    out_.clear();
    visit(node, 0);
    return out_;
}

void AstDumper::line(int depth, const std::string& text) {
    out_.append(std::string((size_t)depth * 2, ' '));
    out_.append(text);
    out_.push_back('\n');
}

std::string AstDumper::pathText(const ast::TypePath& p) {
    std::string s;
    for (size_t i = 0; i < p.segments.size(); i++) {
        if (i > 0) {
            s += "::";
        }
        s += p.segments[i].ident;
        if (!p.segments[i].args.empty()) {
            s += "<";
            for (size_t j = 0; j < p.segments[i].args.size(); j++) {
                if (j > 0) {
                    s += ", ";
                }
                s += argText(*p.segments[i].args[j]);
            }
            s += ">";
        }
    }
    return s;
}

std::string AstDumper::typeText(const ast::TypeRefNode& t) {
    switch (t.kind) {
        case ast::NodeKind::UnitType:
            return "unit";
        case ast::NodeKind::ParenType:
            return "paren-type " + typeText(*static_cast<const ast::ParenType&>(t).inner);
        case ast::NodeKind::PathType:
            return "type " + pathText(static_cast<const ast::PathType&>(t).path);
        case ast::NodeKind::RefType: {
            const auto& r = static_cast<const ast::RefType&>(t);
            return "ref-type " + std::string((size_t)r.depth, '&') + (r.mut_ ? "mut " : "") +
                   typeText(*r.inner);
        }
        case ast::NodeKind::ArrayType: {
            const auto& a = static_cast<const ast::ArrayType&>(t);
            return "array-type " + typeText(*a.elem) + " ; " + constText(*a.len);
        }
        default:
            return "<type>";
    }
}

std::string AstDumper::constText(const ast::ConstValueNode& c) {
    switch (c.kind) {
        case ast::NodeKind::IntConst:
            return static_cast<const ast::IntConst&>(c).literal;
        case ast::NodeKind::BoolConst:
            return static_cast<const ast::BoolConst&>(c).value ? "true" : "false";
        case ast::NodeKind::PathConst:
            return pathText(static_cast<const ast::PathConst&>(c).path);
        case ast::NodeKind::NegConst:
            return "-" + constText(*static_cast<const ast::NegConst&>(c).magnitude);
        case ast::NodeKind::ParenConst:
            return "(" + constText(*static_cast<const ast::ParenConst&>(c).inner) + ")";
        default:
            return "<const>";
    }
}

std::string AstDumper::argText(const ast::GenericArgNode& a) {
    switch (a.kind) {
        case ast::NodeKind::LifetimeArg:
            return "'" + static_cast<const ast::LifetimeArg&>(a).name;
        case ast::NodeKind::TypeArg:
            return typeText(*static_cast<const ast::TypeArg&>(a).type);
        default:
            return "<arg>";
    }
}

std::string AstDumper::useTree(const ast::UseTree& u) {
    std::string prefix;
    for (size_t i = 0; i < u.path.size(); i++) {
        if (i > 0) {
            prefix += "::";
        }
        prefix += u.path[i];
    }
    if (u.glob) {
        return prefix.empty() ? "*" : prefix + "::*";
    }
    if (!u.group.empty()) {
        std::string g = prefix + "::{";
        for (size_t i = 0; i < u.group.size(); i++) {
            if (i > 0) {
                g += ", ";
            }
            g += useTree(*u.group[i]);
        }
        return g + "}";
    }
    if (u.alias.has_value()) {
        return prefix + " as " + *u.alias;
    }
    return prefix;
}

void AstDumper::visit(const ast::Node& node, int depth) {
    switch (node.kind) {
        case ast::NodeKind::Crate: {
            const auto& c = static_cast<const ast::Crate&>(node);
            line(depth, "crate @" + std::to_string(c.span.startLine) + ":" +
                           std::to_string(c.span.startCol));
            for (const auto& i : c.items) {
                visit(*i, depth + 1);
            }
            break;
        }
        case ast::NodeKind::UseDecl: {
            const auto& u = static_cast<const ast::UseDecl&>(node);
            line(depth, "use " + useTree(*u.tree));
            break;
        }
        case ast::NodeKind::Function: {
            const auto& f = static_cast<const ast::Function&>(node);
            line(depth, "fn " + f.name);
            for (const auto& p : f.params) {
                visit(*p, depth + 1);
            }
            if (f.returnType != nullptr) {
                line(depth + 1, "-> " + typeText(*f.returnType));
            }
            visit(*f.body, depth + 1);
            break;
        }
        case ast::NodeKind::ValueParam: {
            const auto& p = static_cast<const ast::ValueParam&>(node);
            line(depth, "param " + p.binding.name + ": " + typeText(*p.type));
            break;
        }
        case ast::NodeKind::SelfParam: {
            const auto& p = static_cast<const ast::SelfParam&>(node);
            line(depth, std::string("self ") + (p.reference ? "&" : "") + (p.mut_ ? "mut " : ""));
            break;
        }
        case ast::NodeKind::StructDef: {
            const auto& s = static_cast<const ast::StructDef&>(node);
            std::string derives;
            for (size_t i = 0; i < s.derives.size(); i++) {
                if (i > 0) {
                    derives += ",";
                }
                derives += s.derives[i];
            }
            line(depth, "struct " + s.name +
                           (s.derives.empty() ? "" : " #[derive(" + derives + ")"));
            for (const auto& f : s.fields) {
                line(depth + 1, f->name + ": " + typeText(*f->type));
            }
            break;
        }
        case ast::NodeKind::ConstItem: {
            const auto& c = static_cast<const ast::ConstItem&>(node);
            line(depth, "const " + c.name + ": " + typeText(*c.type) + " = " + constText(*c.value));
            break;
        }
        case ast::NodeKind::ImplBlock: {
            const auto& i = static_cast<const ast::ImplBlock&>(node);
            line(depth, "impl " + typeText(*i.type));
            for (const auto& it : i.items) {
                visit(*it, depth + 1);
            }
            break;
        }
        case ast::NodeKind::ImplConst:
            visit(*static_cast<const ast::ImplConst&>(node).constant, depth);
            break;
        case ast::NodeKind::ImplFunction:
            visit(*static_cast<const ast::ImplFunction&>(node).function, depth);
            break;
        case ast::NodeKind::EmptyStmt:
            line(depth, ";");
            break;
        case ast::NodeKind::LetStmt: {
            const auto& s = static_cast<const ast::LetStmt&>(node);
            line(depth, "let " + s.binding.name +
                           (s.type != nullptr ? ": " + typeText(*s.type) : ""));
            visit(*s.init, depth + 1);
            break;
        }
        case ast::NodeKind::ExprStmt:
            visit(*static_cast<const ast::ExprStmt&>(node).expr, depth);
            break;
        case ast::NodeKind::IntLit:
            line(depth, "int " + static_cast<const ast::IntLit&>(node).literal);
            break;
        case ast::NodeKind::BoolLit:
            line(depth, std::string("bool ") +
                           (static_cast<const ast::BoolLit&>(node).value ? "true" : "false"));
            break;
        case ast::NodeKind::Path:
            line(depth, "path " + pathText(static_cast<const ast::Path&>(node).path));
            break;
        case ast::NodeKind::StructExpr: {
            const auto& e = static_cast<const ast::StructExpr&>(node);
            line(depth, "struct " + pathText(e.path) + " {");
            for (const auto& f : e.fields) {
                line(depth + 1, f->name + " =");
                visit(*f->value, depth + 2);
            }
            line(depth, "}");
            break;
        }
        case ast::NodeKind::ArrayLit: {
            const auto& a = static_cast<const ast::ArrayLit&>(node);
            line(depth, "array");
            for (const auto& e : a.elems) {
                visit(*e, depth + 1);
            }
            break;
        }
        case ast::NodeKind::ArrayRepeat: {
            const auto& a = static_cast<const ast::ArrayRepeat&>(node);
            line(depth, "array-repeat x " + constText(*a.count));
            visit(*a.elem, depth + 1);
            break;
        }
        case ast::NodeKind::Unit:
            line(depth, "()");
            break;
        case ast::NodeKind::Unary: {
            const auto& u = static_cast<const ast::Unary&>(node);
            line(depth, std::string("unary ") + unOpName(u.op));
            visit(*u.operand, depth + 1);
            break;
        }
        case ast::NodeKind::Binary: {
            const auto& b = static_cast<const ast::Binary&>(node);
            line(depth, std::string("binary ") + binOpName(b.op));
            visit(*b.lhs, depth + 1);
            visit(*b.rhs, depth + 1);
            break;
        }
        case ast::NodeKind::Assign: {
            const auto& a = static_cast<const ast::Assign&>(node);
            line(depth, std::string("assign ") + assignOpName(a.op));
            visit(*a.lhs, depth + 1);
            visit(*a.rhs, depth + 1);
            break;
        }
        case ast::NodeKind::Cast: {
            const auto& c = static_cast<const ast::Cast&>(node);
            line(depth, "cast -> " + typeText(*c.type));
            visit(*c.expr, depth + 1);
            break;
        }
        case ast::NodeKind::Call: {
            const auto& c = static_cast<const ast::Call&>(node);
            line(depth, "call");
            visit(*c.callee, depth + 1);
            for (const auto& a : c.args) {
                visit(*a, depth + 1);
            }
            break;
        }
        case ast::NodeKind::MethodCall: {
            const auto& m = static_cast<const ast::MethodCall&>(node);
            std::string turbofish;
            for (size_t i = 0; i < m.turbofish.size(); i++) {
                if (i > 0) {
                    turbofish += ", ";
                }
                turbofish += argText(*m.turbofish[i]);
            }
            line(depth, "method ." + m.name + (m.turbofish.empty() ? "" : "<" + turbofish + ">"));
            visit(*m.receiver, depth + 1);
            for (const auto& a : m.args) {
                visit(*a, depth + 1);
            }
            break;
        }
        case ast::NodeKind::FieldExpr: {
            const auto& f = static_cast<const ast::FieldExpr&>(node);
            line(depth, "field ." + f.name);
            visit(*f.receiver, depth + 1);
            break;
        }
        case ast::NodeKind::Index: {
            const auto& i = static_cast<const ast::Index&>(node);
            line(depth, "index");
            visit(*i.receiver, depth + 1);
            visit(*i.index, depth + 1);
            break;
        }
        case ast::NodeKind::If: {
            const auto& i = static_cast<const ast::If&>(node);
            line(depth, "if");
            visit(*i.cond, depth + 1);
            visit(*i.then_, depth + 1);
            if (i.else_ != nullptr) {
                visit(*i.else_, depth + 1);
            }
            break;
        }
        case ast::NodeKind::Loop:
            line(depth, "loop");
            visit(*static_cast<const ast::Loop&>(node).body, depth + 1);
            break;
        case ast::NodeKind::While: {
            const auto& w = static_cast<const ast::While&>(node);
            line(depth, "while");
            visit(*w.cond, depth + 1);
            visit(*w.body, depth + 1);
            break;
        }
        case ast::NodeKind::Break: {
            line(depth, "break");
            const auto& b = static_cast<const ast::Break&>(node);
            if (b.value != nullptr) {
                visit(*b.value, depth + 1);
            }
            break;
        }
        case ast::NodeKind::Continue:
            line(depth, "continue");
            break;
        case ast::NodeKind::Return: {
            line(depth, "return");
            const auto& r = static_cast<const ast::Return&>(node);
            if (r.value != nullptr) {
                visit(*r.value, depth + 1);
            }
            break;
        }
        case ast::NodeKind::Block: {
            const auto& b = static_cast<const ast::Block&>(node);
            line(depth, "block");
            for (const auto& s : b.stmts) {
                visit(*s, depth + 1);
            }
            if (b.tail != nullptr) {
                visit(*b.tail, depth + 1);
            }
            break;
        }
        default:
            line(depth, "<node>");
            break;
    }
}

} // namespace rx
