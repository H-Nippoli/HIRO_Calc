#include "latex_frontend.hpp"

#include <cctype>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace {
class LatexReader {
  public:
    explicit LatexReader(std::string_view text) : text_(text) {}

    std::string convert(char terminator = '\0') {
        std::string result;

        while (position_ < text_.size()) {
            const char current = text_[position_];

            if (terminator != '\0' && current == terminator) {
                ++position_;
                return result;
            }

            if (current == '{') {
                ++position_;
                result += "(" + convert('}') + ")";
                continue;
            }

            if (current == '\\') {
                result += convertCommand();
                continue;
            }

            if (current == '^' || current == '_') {
                result += current;
                ++position_;

                if (position_ < text_.size() && text_[position_] == '{') {
                    ++position_;
                    result += "(" + convert('}') + ")";
                }
                continue;
            }

            result += current;
            ++position_;
        }

        if (terminator != '\0') {
            throw std::runtime_error("Unclosed LaTeX group");
        }

        return result;
    }

  private:
    std::string readCommandName() {
        ++position_;
        std::string name;

        while (position_ < text_.size() &&
               std::isalpha(static_cast<unsigned char>(text_[position_]))) {
            name += text_[position_++];
        }

        if (name.empty() && position_ < text_.size()) {
            name += text_[position_++];
        }

        return name;
    }

    std::string readGroup() {
        skipSpaces();

        if (position_ >= text_.size() || text_[position_] != '{') {
            throw std::runtime_error("Expected LaTeX group");
        }

        ++position_;
        return convert('}');
    }

    void skipSpaces() {
        while (position_ < text_.size() &&
               std::isspace(static_cast<unsigned char>(text_[position_]))) {
            ++position_;
        }
    }

    std::string convertCommand() {
        const std::string name = readCommandName();

        if (name == "left" || name == "right") {
            return "";
        }

        if (name == "," || name == ";" || name == "!") {
            return " ";
        }

        if (name == "cdot" || name == "times") {
            return "*";
        }

        if (name == "pi") {
            return "pi";
        }

        if (name == "infty") {
            return "inf";
        }

        if (name == "frac") {
            const std::string numerator = readGroup();
            const std::string denominator = readGroup();
            return "((" + numerator + ")/(" + denominator + ") )";
        }

        if (name == "sqrt") {
            return "sqrt(" + readGroup() + ")";
        }

        if (name == "operatorname" || name == "mathrm") {
            return readGroup();
        }

        if (name == "sin" || name == "cos" || name == "tan" || name == "ln" || name == "log" ||
            name == "exp" || name == "abs" || name == "atan") {
            return name;
        }

        if (name == "int") {
            return "__INT__";
        }

        return name;
    }

    std::string_view text_;
    std::size_t position_ = 0;
};

std::string removeSpaces(std::string text) {
    std::string result;

    for (const char character : text) {
        if (!std::isspace(static_cast<unsigned char>(character))) {
            result += character;
        }
    }

    return result;
}

std::string renderLatex(const AstNode &node, int parentPrecedence) {
    auto precedence = [](const AstNode &value) {
        if (value.type != NodeType::BinaryOperation) {
            return 100;
        }

        if (value.text == "=")
            return 5;
        if (value.text == "+" || value.text == "-")
            return 10;
        if (value.text == "*" || value.text == "/")
            return 20;
        if (value.text == "^")
            return 30;
        return 0;
    };

    if (node.type == NodeType::Number) {
        if (node.numberValue.isExact() && !node.numberValue.rational().isInteger()) {
            return "\\frac{" + std::to_string(node.numberValue.rational().numerator()) + "}{" +
                   std::to_string(node.numberValue.rational().denominator()) + "}";
        }

        return node.numberValue.toString();
    }

    if (node.type == NodeType::Variable) {
        if (node.text == "pi")
            return "\\pi";
        if (node.text == "inf")
            return "\\infty";
        return node.text;
    }

    if (node.type == NodeType::UnaryOperation) {
        return node.text + renderLatex(*node.left, 100);
    }

    if (node.type == NodeType::FunctionCall) {
        if ((node.text == "sum" || node.text == "sigma") && node.arguments.size() == 4) {
            return "\\sum_{" + renderLatex(*node.arguments[1], 0) + "=" +
                   renderLatex(*node.arguments[2], 0) + "}^{" + renderLatex(*node.arguments[3], 0) +
                   "} " + renderLatex(*node.arguments[0], 0);
        }
        if ((node.text == "limit" || node.text == "lim") &&
            (node.arguments.size() == 3 || node.arguments.size() == 4)) {
            std::string point = renderLatex(*node.arguments[2], 0);
            if (node.arguments.size() == 4) {
                const auto direction = astToString(*node.arguments[3]);
                if (direction == "-1")
                    point += "^{-}";
                else if (direction == "1")
                    point += "^{+}";
            }
            return "\\lim_{" + renderLatex(*node.arguments[1], 0) + "\\to " + point + "} " +
                   renderLatex(*node.arguments[0], 0);
        }
        if (node.text == "set") {
            std::string result = "\\left\\{";
            for (std::size_t index = 0; index < node.arguments.size(); ++index) {
                if (index != 0)
                    result += ", ";
                result += renderLatex(*node.arguments[index], 0);
            }
            return result + "\\right\\}";
        }

        if (node.text == "sqrt" && node.arguments.size() == 1) {
            return "\\sqrt{" + renderLatex(*node.arguments.front(), 0) + "}";
        }

        const bool standardFunction = node.text == "sin" || node.text == "cos" ||
                                      node.text == "tan" || node.text == "ln" ||
                                      node.text == "log" || node.text == "exp";

        std::string result = standardFunction ? "\\" + node.text + "\\left("
                                              : "\\operatorname{" + node.text + "}\\left(";

        for (std::size_t index = 0; index < node.arguments.size(); ++index) {
            if (index != 0)
                result += ", ";
            result += renderLatex(*node.arguments[index], 0);
        }

        return result + "\\right)";
    }

    const int currentPrecedence = precedence(node);
    std::string result;

    if (node.text == "/") {
        result = "\\frac{" + renderLatex(*node.left, 0) + "}{" + renderLatex(*node.right, 0) + "}";
    } else if (node.text == "^") {
        result = "{" + renderLatex(*node.left, currentPrecedence) + "}^{" +
                 renderLatex(*node.right, 0) + "}";
    } else {
        const std::string operation = node.text == "*" ? " \\cdot " : " " + node.text + " ";

        result = renderLatex(*node.left, currentPrecedence) + operation +
                 renderLatex(*node.right, currentPrecedence + 1);
    }

    if (currentPrecedence < parentPrecedence) {
        return "\\left(" + result + "\\right)";
    }

    return result;
}
}

std::string latexToInternal(std::string_view input) {
    LatexReader reader(input);
    std::string converted = reader.convert();

    const std::string compact = removeSpaces(converted);

    if (compact.rfind("__INT__", 0) == 0) {
        const std::size_t differential = compact.rfind("d");
        if (differential == std::string::npos || differential + 1 >= compact.size()) {
            throw std::runtime_error("LaTeX integral requires a differential");
        }

        const std::string variable = compact.substr(differential + 1);
        std::string body = compact.substr(7, differential - 7);

        if (!body.empty() && body.front() == '_') {
            const std::size_t upperMarker = body.find("^");
            if (upperMarker == std::string::npos) {
                throw std::runtime_error("Definite integral requires upper bound");
            }

            const std::size_t expressionStart = body.find(')', upperMarker);
            if (expressionStart == std::string::npos) {
                throw std::runtime_error("Invalid definite integral bounds");
            }

            const std::string lower = body.substr(1, upperMarker - 1);
            const std::string upper = body.substr(upperMarker + 1, expressionStart - upperMarker);
            const std::string expression = body.substr(expressionStart + 1);

            return "integrate(" + expression + "," + variable + "," + lower + "," + upper + ")";
        }

        return "integrate(" + body + "," + variable + ")";
    }

    return converted;
}

std::string astToLatex(const AstNode &node) {
    return renderLatex(node, 0);
}
