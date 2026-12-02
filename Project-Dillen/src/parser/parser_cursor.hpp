#pragma once

#include <cstdint>
#include <string_view>
#include <cstddef>
#include <memory>
#include "diagnostic.hpp"
#include "syntax_document.hpp"
#include "syntax_parser.hpp"
#include "token.hpp"

namespace dillen::parser {

struct ClausewitzDate
{
    int year = 0;
    int month = 0;
    int day = 0;
};

class ParserCursor
{
public:
    ParserCursor(
        const SourceBuffer& source,
        DiagnosticBag& diagnostics,
        syntax::ParseMode mode = syntax::ParseMode::Document
    );
    ParserCursor(
        syntax::Document document,
        DiagnosticBag& diagnostics
    );
    ParserCursor(
    std::shared_ptr<const syntax::Document> document,
    DiagnosticBag& diagnostics,
    bool valid = true
    );

    const Token& Peek();
    Token Consume();
    bool ConsumeIf(TokenKind kind, Token* consumed = nullptr);
    bool Expect(
        TokenKind kind,
        Token* consumed = nullptr,
        std::string_view context = {}
    );
    bool ReadKey(Token& output);
    bool ReadScalar(Token& output);
    bool ReadRelation(RelationOperator& output);
    bool ReadInt64(std::int64_t& output, Token* token = nullptr);
    bool ReadDouble(double& output, Token* token = nullptr);
    bool ReadBool(bool& output, Token* token = nullptr);
    bool ReadDate(ClausewitzDate& output, Token* token = nullptr);
    bool SkipBlock();
    bool AtEnd();
    bool Valid() const noexcept;
    const syntax::Document& SyntaxDocument() const noexcept;
    DiagnosticBag& Diagnostics() noexcept;

private:
    void Unexpected(
        const Token& token,
        std::string_view expected,
        std::string_view context
    );

    syntax::Document document_;
    std::shared_ptr<const syntax::Document> sharedDocument_;
    std::size_t position_ = 0;
    bool valid_ = true;
    DiagnosticBag& diagnostics_;
};

}
