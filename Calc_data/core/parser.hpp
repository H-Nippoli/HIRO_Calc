#pragma once

#include <cstddef>
#include <memory>
#include <vector>

#include "ast.hpp"
#include "token.hpp"

class Parser {
  public:
    explicit Parser(const std::vector<Token> &tokens, std::size_t maxRecursion = 128);

    std::unique_ptr<AstNode> parse();

  private:
    const std::vector<Token> &tokens_;
    std::size_t position_ = 0;
    std::size_t recursion_ = 0, maxRecursion_;

    const Token &current() const;
    const Token &previous() const;

    bool isAtEnd() const;

    bool check(TokenType type) const;
    bool checkOperator(const std::string &operation) const;

    bool match(TokenType type);
    bool matchOperator(const std::string &operation);

    const Token &advance();
    const Token &consume(TokenType type, const std::string &message);

    std::unique_ptr<AstNode> parseExpression();
    std::unique_ptr<AstNode> parseEquation();
    std::unique_ptr<AstNode> parseAddition();
    std::unique_ptr<AstNode> parseMultiplication();
    std::unique_ptr<AstNode> parseUnary();
    std::unique_ptr<AstNode> parsePower();
    std::unique_ptr<AstNode> parsePrimary();

    std::vector<std::unique_ptr<AstNode>> parseArguments();
};
