#include "syntax_parser.hpp"

#include <cctype>
#include <utility>

namespace dillen::syntax {

namespace {

bool IsWhitespace(char character)
{
    return std::isspace(static_cast<unsigned char>(character)) != 0;
}

bool IsDelimiter(char character, char next)
{
    return IsWhitespace(character)
        || character == '{'
        || character == '}'
        || character == '='
        || character == '<'
        || character == '>'
        || character == '!'
        || character == '#'
        || character == ';'
        || (character == '/' && next == '/');
}

bool IsScalar(TokenKind kind)
{
    return kind == TokenKind::BareScalar
        || kind == TokenKind::QuotedString;
}

bool IsRelation(TokenKind kind)
{
    return kind == TokenKind::Equals
        || kind == TokenKind::Less
        || kind == TokenKind::LessEqual
        || kind == TokenKind::Greater
        || kind == TokenKind::GreaterEqual
        || kind == TokenKind::NotEqual;
}

RelationOperator ToRelation(TokenKind kind)
{
    switch (kind)
    {
    case TokenKind::Less: return RelationOperator::Less;
    case TokenKind::LessEqual: return RelationOperator::LessEqual;
    case TokenKind::Greater: return RelationOperator::Greater;
    case TokenKind::GreaterEqual: return RelationOperator::GreaterEqual;
    case TokenKind::NotEqual: return RelationOperator::NotEqual;
    default: return RelationOperator::Assign;
    }
}

class Lexer
{
public:
    Lexer(std::string_view source, SourceId sourceId)
        : source_(source), sourceId_(sourceId)
    {
        if (source_.size() >= 3
            && static_cast<unsigned char>(source_[0]) == 0xEF
            && static_cast<unsigned char>(source_[1]) == 0xBB
            && static_cast<unsigned char>(source_[2]) == 0xBF)
        {
            position_ = 3;
        }
    }

    std::vector<Token> ReadAll(std::vector<Diagnostic>& diagnostics)
    {
        std::vector<Token> tokens;
        while (true)
        {
            Token token = Next(diagnostics);
            const bool end = token.kind == TokenKind::End;
            tokens.push_back(token);
            if (end)
            {
                return tokens;
            }
        }
    }

    Token Next(std::vector<Diagnostic>& diagnostics)
    {
        SkipTrivia();
        if (AtEnd())
        {
            const SourceLocation location = Location();
            return {TokenKind::End, {}, {location, location}};
        }

        const std::size_t beginOffset = position_;
        const std::uint32_t beginLine = line_;
        const std::uint32_t beginColumn = column_;
        switch (Current())
        {
        case '{':
            Advance();
            return MakeToken(
                TokenKind::LeftBrace,
                beginOffset,
                beginLine,
                beginColumn,
                beginOffset,
                1
            );
        case '}':
            Advance();
            return MakeToken(
                TokenKind::RightBrace,
                beginOffset,
                beginLine,
                beginColumn,
                beginOffset,
                1
            );
        case '"':
            return ReadString(diagnostics);
        case '=':
        case '<':
        case '>':
        case '!':
            return ReadOperator(diagnostics);
        default:
            return ReadAtom(diagnostics);
        }
    }

private:
    void SkipTrivia()
    {
        while (!AtEnd())
        {
            if (IsWhitespace(Current()) || Current() == ';')
            {
                Advance();
                continue;
            }
            if (Current() == '#')
            {
                while (!AtEnd() && Current() != '\r' && Current() != '\n')
                {
                    Advance();
                }
                continue;
            }
            if (Current() == '/' && Peek() == '/')
            {
                Advance();
                Advance();
                while (!AtEnd() && Current() != '\r' && Current() != '\n')
                {
                    Advance();
                }
                continue;
            }
            return;
        }
    }

    Token ReadString(std::vector<Diagnostic>& diagnostics)
    {
        const std::size_t beginOffset = position_;
        const std::uint32_t beginLine = line_;
        const std::uint32_t beginColumn = column_;
        Advance();
        const std::size_t textOffset = position_;
        while (!AtEnd())
        {
            if (Current() == '"')
            {
                const std::size_t textLength = position_ - textOffset;
                Advance();
                return MakeToken(
                    TokenKind::QuotedString,
                    beginOffset,
                    beginLine,
                    beginColumn,
                    textOffset,
                    textLength
                );
            }
            if (Current() == '\\' && Peek() != '\0')
            {
                Advance();
                Advance();
                continue;
            }
            Advance();
        }

        Token token = MakeToken(
            TokenKind::Invalid,
            beginOffset,
            beginLine,
            beginColumn,
            textOffset,
            position_ - textOffset
        );
        diagnostics.push_back({
            "syntax.unterminated_string",
            "unterminated quoted string",
            token.span
        });
        return token;
    }

    Token ReadAtom(std::vector<Diagnostic>& diagnostics)
    {
        const std::size_t beginOffset = position_;
        const std::uint32_t beginLine = line_;
        const std::uint32_t beginColumn = column_;
        while (!AtEnd() && !IsDelimiter(Current(), Peek()))
        {
            Advance();
        }
        if (position_ != beginOffset)
        {
            return MakeToken(
                TokenKind::BareScalar,
                beginOffset,
                beginLine,
                beginColumn,
                beginOffset,
                position_ - beginOffset
            );
        }

        Advance();
        Token token = MakeToken(
            TokenKind::Invalid,
            beginOffset,
            beginLine,
            beginColumn,
            beginOffset,
            position_ - beginOffset
        );
        diagnostics.push_back({
            "syntax.invalid_character",
            "invalid character in structured text",
            token.span
        });
        return token;
    }

    Token ReadOperator(std::vector<Diagnostic>& diagnostics)
    {
        const std::size_t beginOffset = position_;
        const std::uint32_t beginLine = line_;
        const std::uint32_t beginColumn = column_;
        const char first = Current();
        Advance();

        TokenKind kind = TokenKind::Invalid;
        if (first == '=')
        {
            kind = TokenKind::Equals;
        }
        else if (first == '<')
        {
            if (Current() == '=')
            {
                Advance();
                kind = TokenKind::LessEqual;
            }
            else
            {
                kind = TokenKind::Less;
            }
        }
        else if (first == '>')
        {
            if (Current() == '=')
            {
                Advance();
                kind = TokenKind::GreaterEqual;
            }
            else
            {
                kind = TokenKind::Greater;
            }
        }
        else if (first == '!' && Current() == '=')
        {
            Advance();
            kind = TokenKind::NotEqual;
        }

        Token token = MakeToken(
            kind,
            beginOffset,
            beginLine,
            beginColumn,
            beginOffset,
            position_ - beginOffset
        );
        if (kind == TokenKind::Invalid)
        {
            diagnostics.push_back({
                "syntax.invalid_operator",
                "invalid relation operator",
                token.span
            });
        }
        return token;
    }

    Token MakeToken(
        TokenKind kind,
        std::size_t beginOffset,
        std::uint32_t beginLine,
        std::uint32_t beginColumn,
        std::size_t textOffset,
        std::size_t textLength
    ) const
    {
        return {
            kind,
            source_.substr(textOffset, textLength),
            {
                {sourceId_, beginOffset, beginLine, beginColumn},
                {sourceId_, position_, line_, column_}
            }
        };
    }

    SourceLocation Location() const
    {
        return {sourceId_, position_, line_, column_};
    }

    void Advance()
    {
        if (AtEnd())
        {
            return;
        }
        const char character = source_[position_++];
        if (character == '\r')
        {
            if (!AtEnd() && Current() == '\n')
            {
                ++position_;
            }
            ++line_;
            column_ = 1;
        }
        else if (character == '\n')
        {
            ++line_;
            column_ = 1;
        }
        else
        {
            ++column_;
        }
    }

    bool AtEnd() const noexcept
    {
        return position_ >= source_.size();
    }

    char Current() const noexcept
    {
        return AtEnd() ? '\0' : source_[position_];
    }

    char Peek(std::size_t distance = 1) const noexcept
    {
        return position_ + distance >= source_.size()
            ? '\0'
            : source_[position_ + distance];
    }

    std::string_view source_;
    SourceId sourceId_ = 0;
    std::size_t position_ = 0;
    std::uint32_t line_ = 1;
    std::uint32_t column_ = 1;
};

class Parser
{
public:
    Parser(
        const std::vector<Token>& tokens,
        std::vector<Diagnostic>& diagnostics
    )
        : tokens_(tokens), diagnostics_(diagnostics)
    {
    }

    
Node ParseRoot()
{
    Node root;
    root.kind = NodeKind::Block;
    root.span.begin = Peek().span.begin;

    struct Frame
    {
        Node* block;
        Entry pendingEntry;
        Token opening;
        bool expectsClose;
    };

    std::vector<Frame> frames;
    frames.push_back({&root, {}, Peek(), false});
    const auto enterBlock = [&](Entry entry, const Token& opening)
    {
        entry.value = std::make_unique<Node>();
        entry.value->kind = NodeKind::Block;
        entry.value->span.begin = opening.span.begin;

        Node* child = entry.value.get();

        frames.push_back({
            child, std::move(entry), opening, true
        });
    };

    while (!frames.empty())
    {
        Frame& frame = frames.back();
        const Token token = Peek();

        if (token.kind == TokenKind::End)
        {
            if (frame.expectsClose)
            {
                Report(
                    frame.opening,
                    "syntax.unterminated_block",
                    "block opened here is not closed before end of file"
                );
            }
            break;
        }

        if (token.kind == TokenKind::RightBrace)
        {
            if (!frame.expectsClose)
            {
                Report(
                    token,
                    "syntax.unexpected_closing_brace",
                    "unexpected closing brace"
                );
                Consume();
                break;
            }

            const Token closing = Consume();

            frame.block->span.end = closing.span.end;
            frame.pendingEntry.span.end = closing.span.end;

            Entry completed = std::move(frame.pendingEntry);
            frames.pop_back();
            frames.back().block->entries.push_back(
                std::move(completed)
            );
            continue;
        }

        Entry entry;
        if (token.kind == TokenKind::LeftBrace)
        {
            const Token opening = Consume();
            entry.span.begin = opening.span.begin;
            enterBlock(std::move(entry), opening);
            continue;
        }

        if (!IsScalar(token.kind))
        {
            Report(
                token,
                "syntax.expected_entry",
                "expected a scalar or block entry"
            );
            Consume();
            break;
        }

        const Token first = Consume();
        if (!IsRelation(Peek().kind))
        {
            entry.value = std::make_unique<Node>();
            entry.value->kind = NodeKind::Scalar;
            entry.value->scalar = first;
            entry.value->span = first.span;
            entry.span = first.span;

            frame.block->entries.push_back(std::move(entry));
            continue;
        }

        // key <operator> value
        entry.key = first;
        const Token relationToken = Consume();
        entry.relation = ToRelation(relationToken.kind);

        if (IsScalar(Peek().kind)
            && IsRelation(LookAhead(1).kind))
        {
            Report(
                relationToken,
                "syntax.expected_value",
                "assignment has no value before the next relation"
            );
            break;
        }

        if (IsScalar(Peek().kind))
        {
            const Token scalar = Consume();

            entry.value = std::make_unique<Node>();
            entry.value->kind = NodeKind::Scalar;
            entry.value->scalar = scalar;
            entry.value->span = scalar.span;
            entry.span.begin = first.span.begin;
            entry.span.end = scalar.span.end;

            frame.block->entries.push_back(std::move(entry));
            continue;
        }

        if (Peek().kind == TokenKind::LeftBrace)
        {
            const Token opening = Consume();
            entry.span.begin = first.span.begin;
            enterBlock(std::move(entry), opening);
            continue;
        }

        Report(
            Peek(),
            "syntax.expected_value",
            "expected a scalar or block value"
        );
        Consume();
        break;
    }

    root.span.end = Peek().span.end;
    return root;
}


private:
    bool ParseEntries(
        Node& block,
        bool expectsClose,
        const Token& openingToken
    )
    {
        while (true)
        {
            const Token& token = Peek();
            if (token.kind == TokenKind::End)
            {
                if (expectsClose)
                {
                    Report(
                        openingToken,
                        "syntax.unterminated_block",
                        "block opened here is not closed before end of file"
                    );
                    return false;
                }
                return true;
            }
            if (token.kind == TokenKind::RightBrace)
            {
                if (!expectsClose)
                {
                    Report(
                        token,
                        "syntax.unexpected_closing_brace",
                        "unexpected closing brace"
                    );
                    Consume();
                    return false;
                }
                block.span.end = Consume().span.end;
                return true;
            }

            Entry entry;
            if (!ParseEntry(entry))
            {
                return false;
            }
            block.entries.push_back(std::move(entry));
        }
    }

    bool ParseEntry(Entry& output)
    {
        if (Peek().kind == TokenKind::LeftBrace)
        {
            output.value = ParseValue();
            if (!output.value)
            {
                return false;
            }
            output.span = output.value->span;
            return true;
        }
        if (!IsScalar(Peek().kind))
        {
            Report(
                Peek(),
                "syntax.expected_entry",
                "expected a scalar or block entry"
            );
            Consume();
            return false;
        }

        Token first = Consume();
        if (!IsRelation(Peek().kind))
        {
            output.value = std::make_unique<Node>();
            output.value->kind = NodeKind::Scalar;
            output.value->scalar = first;
            output.value->span = first.span;
            output.span = first.span;
            return true;
        }

        output.key = first;
        const Token relationToken = Consume();
        output.relation = ToRelation(relationToken.kind);
        if (IsScalar(Peek().kind)
            && IsRelation(LookAhead(1).kind))
        {
            Report(
                relationToken,
                "syntax.expected_value",
                "assignment has no value before the next relation"
            );
            return false;
        }
        output.value = ParseValue();
        if (!output.value)
        {
            return false;
        }
        output.span.begin = first.span.begin;
        output.span.end = output.value->span.end;
        return true;
    }

    std::unique_ptr<Node> ParseValue()
    {
        if (IsScalar(Peek().kind))
        {
            auto node = std::make_unique<Node>();
            node->kind = NodeKind::Scalar;
            node->scalar = Consume();
            node->span = node->scalar.span;
            return node;
        }
        if (Peek().kind == TokenKind::LeftBrace)
        {
            const Token open = Consume();
            auto node = std::make_unique<Node>();
            node->kind = NodeKind::Block;
            node->span.begin = open.span.begin;
            if (!ParseEntries(*node, true, open))
            {
                return nullptr;
            }
            return node;
        }

        Report(
            Peek(),
            "syntax.expected_value",
            "expected a scalar or block value"
        );
        Consume();
        return nullptr;
    }

    const Token& Peek() const
    {
        return tokens_[position_ < tokens_.size()
            ? position_
            : tokens_.size() - 1];
    }

    const Token& LookAhead(std::size_t distance) const
    {
        const std::size_t index = position_ + distance;
        return tokens_[index < tokens_.size()
            ? index
            : tokens_.size() - 1];
    }

    Token Consume()
    {
        const Token token = Peek();
        if (position_ < tokens_.size())
        {
            ++position_;
        }
        return token;
    }

    void Report(
        const Token& token,
        std::string code,
        std::string message
    )
    {
        diagnostics_.push_back({
            std::move(code),
            std::move(message),
            token.span
        });
    }

    const std::vector<Token>& tokens_;
    std::vector<Diagnostic>& diagnostics_;
    std::size_t position_ = 0;
};

}

ParseResult ParseStructuredText(
    std::string_view source,
    SourceId sourceId,
    ParseMode mode
)
{
    ParseResult result;
    Lexer lexer(source, sourceId);
    result.document.tokens = lexer.ReadAll(result.diagnostics);
    if (!result.diagnostics.empty())
    {
        return result;
    }

    if (mode == ParseMode::TokensOnly)
    {
        return result;
    }

    Parser parser(result.document.tokens, result.diagnostics);
    result.document.root = parser.ParseRoot();
    return result;
}

std::vector<Diagnostic> VisitStructuredGroups(
    std::string_view source,
    SourceId sourceId,
    const std::function<void(const Node&)>& consume)
{
    Lexer lexer(source, sourceId);
    std::vector<Diagnostic> diagnostics;
    std::vector<Token> tokens;
    std::size_t depth = 0;
    for (;;)
    {
        const auto token = lexer.Next(diagnostics);
        if (!diagnostics.empty()) return diagnostics;
        if (token.kind == TokenKind::LeftBrace) ++depth;
        if (token.kind == TokenKind::RightBrace && depth) --depth;
        tokens.push_back(token);
        const bool finished = token.kind == TokenKind::End;
        if (!finished)
        {
            if (depth || token.kind != TokenKind::RightBrace || tokens.size() < 8192) continue;
            tokens.push_back({TokenKind::End, {}, {token.span.end, token.span.end}});
        }
        Parser parser(tokens, diagnostics);
        const auto group = parser.ParseRoot();
        if (!diagnostics.empty()) return diagnostics;
        if (!group.entries.empty()) consume(group);
        if (finished) return diagnostics;
        tokens.clear();
    }
}

bool RecoverBlockBoundaries(ParseResult& result)
{
    const auto& tokens = result.document.tokens;
    if (result.diagnostics.empty() || tokens.empty() || tokens.back().kind != TokenKind::End) return false;
    for (const auto& issue : result.diagnostics)
        if (issue.code != "syntax.unterminated_block" && issue.code != "syntax.unexpected_closing_brace") return false;
    ParseResult candidate;
    auto& balanced = candidate.document.tokens;
    balanced.reserve(tokens.size());
    std::size_t depth = 0;
    for (const auto& token : tokens)
    {
        if (token.kind == TokenKind::End) break;
        if (token.kind == TokenKind::LeftBrace) ++depth;
        if (token.kind == TokenKind::RightBrace)
        {
            if (depth == 0) continue;
            --depth;
        }
        balanced.push_back(token);
    }
    balanced.insert(balanced.end(), depth, Token{TokenKind::RightBrace, "}", tokens.back().span});
    balanced.push_back(tokens.back());
    Parser parser(balanced, candidate.diagnostics);
    candidate.document.root = parser.ParseRoot();
    if (!candidate.Succeeded()) return false;
    result = std::move(candidate);
    return true;
}

std::string DecodeQuotedString(std::string_view source)
{
    std::string output;
    output.reserve(source.size());
    for (std::size_t index = 0; index < source.size(); ++index)
    {
        if (source[index] == '\\'
            && index + 1 < source.size()
            && (source[index + 1] == '\\' || source[index + 1] == '"'))
        {
            output.push_back(source[index + 1]);
            ++index;
        }
        else
        {
            output.push_back(source[index]);
        }
    }
    return output;
}

}
