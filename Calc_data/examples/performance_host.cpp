#include "adapters/giac/giac_backend.hpp"
#include "core/engine/calculator_engine.hpp"
#include <chrono>
#include <iostream>

// Host validation uses the same S3 expression limits and auto backend, without a display.
int main() {
    GiacBackend backend;
    EngineLimits limits;
    limits.maxInputLength = 160;
    limits.maxTokens = 128;
    limits.maxNodes = 256;
    limits.maxTreeDepth = 24;
    limits.maxOutputLength = 2048;
    CalculatorEngine engine(limits, &backend);
    std::string expression;
    while (std::getline(std::cin, expression)) {
        auto started = std::chrono::steady_clock::now();
        auto result = engine.execute(expression);
        auto us =
            std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - started)
                .count();
        if (result)
            std::cout << "OK\t" << result.value().backend << '\t' << us << '\t'
                      << result.value().resultExpression << '\n';
        else
            std::cout << "ERROR\t" << result.message() << '\n';
    }
}
