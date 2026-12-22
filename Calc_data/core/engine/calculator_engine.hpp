#pragma once

#include "engine_limits.hpp"
#include "symbolic_backend.hpp"
#include "../ast.hpp"
#include "../evaluator.hpp"
#include "../result/result.hpp"
#include "../memory/named_memory.hpp"

#include <cstddef>
#include <list>
#include <string>
#include <string_view>
#include "../symbolic/assumption.hpp"
#include <vector>

enum class PiMode { Symbolic, Numeric };

struct ResourceUsage {
    std::size_t inputLength = 0;
    std::size_t tokenCount = 0;
    std::size_t inputNodeCount = 0;
    std::size_t outputNodeCount = 0;
    std::size_t maximumTreeDepth = 0;
};

struct CalculationResult {
    std::string backend = "native";
    bool cacheHit = false;
    std::string parsedExpression;
    std::string resultExpression;
    std::unique_ptr<AstNode> parsedAst;
    std::unique_ptr<AstNode> resultAst;
    ResourceUsage resourceUsage;
    std::vector<std::string> conditions;
};

class CalculatorEngine {
  public:
    explicit CalculatorEngine(EngineLimits limits = {}, SymbolicBackend *backend = nullptr);

    Result<CalculationResult> execute(std::string_view input) const noexcept;

    Result<CalculationResult> executeAst(const AstNode &input) const noexcept;

    const EngineLimits &limits() const noexcept;
    void setLimits(EngineLimits limits) noexcept;

    void resetSession() noexcept;
    void setBackend(SymbolicBackend *backend) noexcept;
    void configureResultCache(std::size_t entries, std::size_t bytes) noexcept;
    void clearResultCache() const noexcept;
    void setCertifiedMode(bool enabled) noexcept;
    bool certifiedMode() const noexcept {
        return certifiedMode_;
    }
    void setCertifiedDigits(unsigned digits);
    unsigned certifiedDigits() const noexcept {
        return certifiedDigits_;
    }
    void setAngleMode(AngleMode mode) noexcept;
    void setPiMode(PiMode mode) noexcept;
    PiMode piMode() const noexcept {
        return piMode_;
    }
    const dentaku::memory::NamedMemory &namedMemory() const noexcept {
        return namedMemory_;
    }
    void setNamedMemory(dentaku::memory::NamedMemory memory) noexcept;
    AngleMode angleMode() const noexcept {
        return angleMode_;
    }

  private:
    EngineLimits limits_;
    SymbolicBackend *backend_ = nullptr;
    bool certifiedMode_ = false;
    unsigned certifiedDigits_ = 32;
    AngleMode angleMode_ = AngleMode::Radians;
    PiMode piMode_ = PiMode::Symbolic;
    dentaku::memory::NamedMemory namedMemory_;
    mutable AssumptionContext assumptions_;
    struct CachedResult {
        std::string key;
        CalculationResult value;
        std::size_t bytes;
    };
    std::size_t cacheEntries_ = 0, cacheBudget_ = 0;
    mutable std::size_t cachedBytes_ = 0;
    mutable std::list<CachedResult> resultCache_;
};
