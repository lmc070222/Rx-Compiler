#include "rx/frontend.hpp"

#include "RxLexer.h"
#include "RxParser.h"
#include "rx/builder.hpp"

namespace rx {

ParseResult parseSource(const std::string& source) {
    ParseResult result;
    ErrorListener listener;

    antlr4::ANTLRInputStream input(source);
    RxLexer lexer(&input);
    lexer.removeErrorListeners();
    lexer.addErrorListener(&listener);

    antlr4::CommonTokenStream tokens(&lexer);
    RxParser parser(&tokens);
    parser.removeErrorListeners();
    parser.addErrorListener(&listener);

    RxParser::CrateContext* tree = parser.crate();

    for (const auto& t : tokens.getTokens()) {
        switch (t->getType()) {
            case RxLexer::INVALID_LIFETIME:
            case RxLexer::INVALID_CHARACTER_LITERAL:
            case RxLexer::INVALID_NUMBER:
            case RxLexer::ERROR_CHAR:
            case RxLexer::UNTERMINATED_BLOCK_COMMENT:
                listener.errors.push_back(std::to_string(t->getLine()) + ":" +
                                         std::to_string(t->getCharPositionInLine() + 1) +
                                         ": invalid token `" + t->getText() + "`");
                break;
            default:
                break;
        }
    }

    result.ok = listener.errors.empty();
    result.errors = std::move(listener.errors);

    if (result.ok) {
        AstBuilder builder;
        std::any root = tree->accept(&builder);
        ast::Node* raw = std::any_cast<ast::Node*>(std::move(root));
        result.crate = std::unique_ptr<ast::Crate>(static_cast<ast::Crate*>(raw));
    }
    return result;
}

} // namespace rx
