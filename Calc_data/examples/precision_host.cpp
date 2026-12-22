#include "core/engine/calculator_engine.hpp"
#include <iostream>
int main(int argc, char **) {
    CalculatorEngine engine;
    engine.setCertifiedMode(argc == 1);
    std::string line;
    while (std::getline(std::cin, line)) {
        auto result = engine.execute(line);
        std::cout << line << "\t"
                  << (result ? result.value().resultExpression : "ERROR " + result.message())
                  << "\n";
    }
}
