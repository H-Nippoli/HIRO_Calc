#include "tokenizer.hpp"
#include <cctype>
#include <stdexcept>
#include <algorithm>
#include "identifier_names.hpp"
#include "greek_letters.hpp"
std::vector<Token> tokenize(const std::string &expression, bool preserveIdentifiers,
                            const std::vector<std::string> &knownNames) {
    std::vector<Token> out;
    std::size_t i = 0;
    while (i < expression.size()) {
        char c = expression[i];
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i;
            continue;
        }
        if ((c == 'C' || c == 'P') && !out.empty()) {
            auto previous = out.back().type;
            auto next = i + 1;
            while (next < expression.size() &&
                   std::isspace(static_cast<unsigned char>(expression[next])))
                ++next;
            if ((previous == TokenType::Number || previous == TokenType::RightParen ||
                 previous == TokenType::RightBracket) &&
                next < expression.size() &&
                (std::isdigit(static_cast<unsigned char>(expression[next])) ||
                 expression[next] == '(')) {
                out.push_back({TokenType::Operator, std::string(1, c), i++});
                continue;
            }
        }
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '.') {
            std::size_t start = i;
            bool digit = false, dot = false;
            while (i < expression.size()) {
                char d = expression[i];
                if (std::isdigit(static_cast<unsigned char>(d))) {
                    digit = true;
                    ++i;
                } else if (d == '.' && !dot) {
                    dot = true;
                    ++i;
                } else
                    break;
            }
            if (!digit)
                throw std::runtime_error("Invalid number at position " + std::to_string(start));
            if (i < expression.size() && (expression[i] == 'e' || expression[i] == 'E')) {
                auto exponent = i + 1;
                if (exponent < expression.size() &&
                    (expression[exponent] == '+' || expression[exponent] == '-'))
                    ++exponent;
                if (exponent < expression.size() &&
                    std::isdigit(static_cast<unsigned char>(expression[exponent]))) {
                    i = exponent + 1;
                    while (i < expression.size() &&
                           std::isdigit(static_cast<unsigned char>(expression[i])))
                        ++i;
                } else {
                    auto end = i;
                    while (end < expression.size() &&
                           (std::isalnum(static_cast<unsigned char>(expression[end])) ||
                            expression[end] == '_'))
                        ++end;
                    const std::string_view name(expression.data() + i, end - i);
                    const bool named = dentaku::language::isFunctionName(name) ||
                                       dentaku::language::isMemoryName(name, knownNames) ||
                                       (preserveIdentifiers && name.size() > 1);
                    if (!named)
                        throw std::runtime_error("Invalid exponent at position " +
                                                 std::to_string(start));
                    // A complete name such as exp or Energy starts another
                    // factor. Its leading E/e does not belong to this number.
                }
            }
            out.push_back({TokenType::Number, expression.substr(start, i - start), start});
            continue;
        }
        const auto first = static_cast<unsigned char>(c) >= 0x80
                               ? dentaku::language::readUtf8(expression, i)
                               : dentaku::language::Utf8Character{static_cast<unsigned char>(c), 1};
        if (!first.bytes)
            throw std::runtime_error("Malformed UTF-8 at position " + std::to_string(i));
        if (static_cast<unsigned char>(c) >= 0x80 &&
            !dentaku::language::isGreekLetter(first.codepoint))
            throw std::runtime_error("Unsupported Unicode character at position " +
                                     std::to_string(i));
        const bool startsIdentifier =
            first.codepoint == '_' ||
            (first.codepoint < 128 && std::isalpha(static_cast<unsigned char>(first.codepoint))) ||
            dentaku::language::isGreekLetter(first.codepoint);
        if (startsIdentifier) {
            const auto start = i;
            while (i < expression.size()) {
                const auto ch = static_cast<unsigned char>(expression[i]) >= 0x80
                                    ? dentaku::language::readUtf8(expression, i)
                                    : dentaku::language::Utf8Character{
                                          static_cast<unsigned char>(expression[i]), 1};
                if (!ch.bytes)
                    throw std::runtime_error("Malformed UTF-8 at position " + std::to_string(i));
                const bool greek = dentaku::language::isGreekLetter(ch.codepoint);
                const bool asciiNameChar =
                    ch.codepoint < 128 &&
                    (std::isalnum(static_cast<unsigned char>(ch.codepoint)) || ch.codepoint == '_');
                if (!greek && !asciiNameChar)
                    break;
                if (ch.codepoint >= 128 && !greek)
                    throw std::runtime_error("Unsupported Unicode character at position " +
                                             std::to_string(i));
                i += ch.bytes;
            }
            const std::string identifier = expression.substr(start, i - start);
            const bool answerReference =
                identifier.size() > 1 && identifier[0] == 'A' &&
                identifier.find_first_not_of("0123456789", 1) == std::string::npos;
            const bool knownName = dentaku::language::isMemoryName(identifier, knownNames);
            if (knownName || answerReference || preserveIdentifiers || identifier.size() == 1 ||
                dentaku::language::isReservedIdentifier(identifier)) {
                out.push_back({TokenType::Identifier,
                               dentaku::language::canonicalGreekIdentifier(identifier), start});
            } else if (!preserveIdentifiers && !knownName && !answerReference &&
                       identifier.size() > 1 &&
                       !dentaku::language::isReservedIdentifier(identifier)) {
                for (std::size_t offset = 0; offset < identifier.size();) {
                    const auto ch = dentaku::language::readUtf8(identifier, offset);
                    const auto bytes = ch.bytes ? ch.bytes : 1;
                    const auto raw = identifier.substr(offset, bytes);
                    out.push_back({TokenType::Identifier,
                                   dentaku::language::canonicalGreekIdentifier(raw),
                                   start + offset});
                    offset += bytes;
                }
            }
            continue;
        }
        TokenType type;
        if (c == '[')
            type = TokenType::LeftBracket;
        else if (c == ']')
            type = TokenType::RightBracket;
        else if (c == '(')
            type = TokenType::LeftParen;
        else if (c == ')')
            type = TokenType::RightParen;
        else if (c == ',')
            type = TokenType::Comma;
        else if (c == '+' || c == '-' || c == '*' || c == '/' || c == '^' || c == '=')
            type = TokenType::Operator;
        else
            throw std::runtime_error("Unknown character at position " + std::to_string(i));
        out.push_back({type, std::string(1, c), i++});
    }
    out.push_back({TokenType::End, "", expression.size()});
    return out;
}
