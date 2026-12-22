#include "parser.hpp"
#include "number/rational.hpp"

#include <stdexcept>
#include <string>
#include <utility>

Parser::Parser(const std::vector<Token> &tokens, std::size_t maxRecursion)
    : tokens_(tokens), maxRecursion_(maxRecursion) {}

std::unique_ptr<AstNode> Parser::parse() {
    auto expression = parseExpression();

    if (!isAtEnd()) {
        throw std::runtime_error("Unexpected token '" + current().text + "' at position " +
                                 std::to_string(current().position));
    }

    return expression;
}

const Token &Parser::current() const {
    return tokens_.at(position_);
}

const Token &Parser::previous() const {
    return tokens_.at(position_ - 1);
}

bool Parser::isAtEnd() const {
    return current().type == TokenType::End;
}

bool Parser::check(TokenType type) const {
    return current().type == type;
}

bool Parser::checkOperator(const std::string &operation) const {
    return current().type == TokenType::Operator && current().text == operation;
}

bool Parser::match(TokenType type) {
    if (!check(type)) {
        return false;
    }

    advance();
    return true;
}

bool Parser::matchOperator(const std::string &operation) {
    if (!checkOperator(operation)) {
        return false;
    }

    advance();
    return true;
}

const Token &Parser::advance() {
    if (!isAtEnd()) {
        ++position_;
    }

    return previous();
}

const Token &Parser::consume(TokenType type, const std::string &message) {
    if (check(type)) {
        return advance();
    }

    throw std::runtime_error(message + " at position " + std::to_string(current().position));
}

std::unique_ptr<AstNode> Parser::parseExpression() {
    return parseEquation();
}

std::unique_ptr<AstNode> Parser::parseEquation() {
    auto expression = parseAddition();

    if (matchOperator("=")) {
        auto right = parseAddition();

        expression = AstNode::makeBinary("=", std::move(expression), std::move(right));
    }

    return expression;
}

std::unique_ptr<AstNode> Parser::parseAddition() {
    auto expression = parseMultiplication();

    while (checkOperator("+") || checkOperator("-")) {
        const std::string operation = advance().text;
        auto right = parseMultiplication();

        expression = AstNode::makeBinary(operation, std::move(expression), std::move(right));
    }

    return expression;
}

std::unique_ptr<AstNode> Parser::parseMultiplication() {
    auto expression = parseUnary();

    while (checkOperator("*") || checkOperator("/") || checkOperator("C") || checkOperator("P")) {
        const std::string operation = advance().text;
        auto right = parseUnary();
        if (operation == "C" || operation == "P") {
            std::vector<std::unique_ptr<AstNode>> args;
            args.push_back(std::move(expression));
            args.push_back(std::move(right));
            expression = AstNode::makeFunction(operation == "C" ? "ncr" : "npr", std::move(args));
            continue;
        }
        expression = AstNode::makeBinary(operation, std::move(expression), std::move(right));
    }

    return expression;
}

std::unique_ptr<AstNode> Parser::parseUnary() {
    if (recursion_ >= maxRecursion_)
        throw std::length_error("Parser depth limit exceeded");
    ++recursion_;
    struct Guard {
        std::size_t &depth;
        ~Guard() {
            --depth;
        }
    } guard{recursion_};
    if (matchOperator("+")) {
        return AstNode::makeUnary("+", parseUnary());
    }

    if (matchOperator("-")) {
        return AstNode::makeUnary("-", parseUnary());
    }

    return parsePower();
}

std::unique_ptr<AstNode> Parser::parsePower() {
    auto expression = parsePrimary();

    if (matchOperator("^")) {
        auto exponent = parseUnary();

        expression = AstNode::makeBinary("^", std::move(expression), std::move(exponent));
    }

    return expression;
}

std::unique_ptr<AstNode> Parser::parsePrimary() {
    if (match(TokenType::Number)) {
        const Token &token = previous();
        if (token.text.find_first_of("eE") != std::string::npos) {
            return AstNode::makeDecimal(token.text);
        }
        if (token.text.size() > 18)
            return AstNode::makeDecimal(token.text);
        return AstNode::makeRational(Rational::fromDecimal(token.text));
    }

    if (match(TokenType::LeftBracket)) {
        std::vector<std::unique_ptr<AstNode>> entries;
        if (!match(TokenType::RightBracket)) {
            do {
                entries.push_back(parseExpression());
            } while (match(TokenType::Comma));
            consume(TokenType::RightBracket, "Expected ']' after array elements");
        }
        return AstNode::makeFunction("array", std::move(entries));
    }

    if (match(TokenType::Identifier)) {
        const std::string name = previous().text;

        if (match(TokenType::LeftParen)) {
            auto arguments = parseArguments();

            return AstNode::makeFunction(name, std::move(arguments));
        }

        return AstNode::makeVariable(name);
    }

    if (match(TokenType::LeftParen)) {
        auto expression = parseExpression();

        consume(TokenType::RightParen, "Expected ')'");

        return expression;
    }

    throw std::runtime_error("Expected number, variable, function, or '(' at position " +
                             std::to_string(current().position));
}

std::vector<std::unique_ptr<AstNode>> Parser::parseArguments() {
    std::vector<std::unique_ptr<AstNode>> arguments;

    if (match(TokenType::RightParen)) {
        return arguments;
    }

    while (true) {
        arguments.push_back(parseExpression());

        if (!match(TokenType::Comma)) {
            break;
        }
    }

    consume(TokenType::RightParen, "Expected ')' after function arguments");

    return arguments;
}
