#pragma once
#include "../engine/calculator_engine.hpp"
#include <optional>
namespace dentaku::workspace {
struct MemoryBudget {
    std::size_t usableBytes = 0, variables = 0;
    EngineLimits limits;
    static MemoryBudget fromFree(std::size_t internal, std::size_t external, bool p4);
};
struct Parameter {
    std::string name, value, step = "1", minimum, maximum;
};
// Values are constant scalar expressions. Unset parameters stay symbolic.
class CalculationWorkspace {
  public:
    explicit CalculationWorkspace(std::size_t variables = 512) : maximum_(variables) {}
    const std::vector<Parameter> &parameters() const {
        return parameters_;
    }
    void configure(std::size_t maximum);
    void discover(const AstNode &expression);
    std::size_t add(const std::string &name);
    void remove(const std::string &name);
    void set(const std::string &name, const std::string &value);
    void range(const std::string &name, const std::string &minimum, const std::string &maximum,
               const std::string &step);
    void adjust(std::size_t index, int direction);
    std::string snapshot() const;
    void restore(const std::string &snapshot);
    static std::unique_ptr<AstNode> parse(const std::string &text, const EngineLimits &limits);
    Result<CalculationResult> calculate(CalculatorEngine &engine,
                                        const AstNode &input) const noexcept;

  private:
    std::size_t maximum_;
    std::vector<Parameter> parameters_;
    static bool allowedName(const std::string &name);
    static std::unique_ptr<AstNode> constant(const std::string &text);
    std::unique_ptr<AstNode> substitute(const AstNode &input,
                                        AngleMode valueAngle = AngleMode::Radians) const;
};
}
