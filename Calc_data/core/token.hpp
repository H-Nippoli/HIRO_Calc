#pragma once
#include <cstddef>
#include <string>
enum class TokenType {
    Number,
    Identifier,
    Operator,
    LeftParen,
    RightParen,
    Comma,
    LeftBracket,
    RightBracket,
    End
};
struct Token {
    TokenType type = TokenType::End;
    std::string text;
    std::size_t position = 0;
};
