#pragma once

#include <string>

#include "rx/ast.hpp"

namespace rx {

/** Pretty-prints an AST for debugging (`--dump-ast`). */
class AstDumper {
public:
    std::string dump(const ast::Node& node);

private:
    std::string out_;

    void visit(const ast::Node& node, int depth);
    void line(int depth, const std::string& text);
    static std::string typeText(const ast::TypeRefNode& t);
    static std::string pathText(const ast::TypePath& p);
    static std::string constText(const ast::ConstValueNode& c);
    static std::string argText(const ast::GenericArgNode& a);
    static std::string useTree(const ast::UseTree& u);
};

} // namespace rx
