#pragma once

#include <memory>
#include <string>
#include <vector>

#include "antlr4-runtime.h"

#include "rx/ast.hpp"

namespace rx {

/** Collects lexer and parser errors; any error means the program must be rejected. */
class ErrorListener : public antlr4::BaseErrorListener {
public:
    std::vector<std::string> errors;

    void syntaxError(antlr4::Recognizer* recognizer, antlr4::Token* offendingSymbol, size_t line,
                     size_t charPositionInLine, const std::string& msg,
                     std::exception_ptr e) override {
        errors.push_back(std::to_string(line) + ":" + std::to_string(charPositionInLine + 1) + ": " +
                         msg);
    }
};

struct ParseResult {
    bool ok = false;
    std::unique_ptr<ast::Crate> crate;
    std::vector<std::string> errors;
};

/**
 * Frontend driver: lexes, parses and builds the AST.
 *
 * Per the grammar contract, invalid tokens (invalid lifetimes, character
 * literals, numbers, stray characters and unterminated block comments) must
 * reject the program even when the parser could otherwise recover.
 */
ParseResult parseSource(const std::string& source);

} // namespace rx
