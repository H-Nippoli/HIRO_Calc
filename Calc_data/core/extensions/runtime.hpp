#pragma once

#include "../ast.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace dentaku::extensions {

struct Limits {
    std::size_t maxProgramBytes = 32768;
    std::size_t maxSteps = 100000;
    std::size_t maxValues = 4096;
    std::size_t maxVariables = 128;
    std::size_t maxDepth = 24;
    std::size_t maxExpressionLength = 1024;
};

class Value {
  public:
    Value(double value);
    Value(std::vector<Value> values);
    bool isArray() const noexcept;
    double scalar() const;
    std::vector<Value> &array();
    const std::vector<Value> &array() const;
    std::string toString() const;
    std::unique_ptr<AstNode> toAst() const;

  private:
    double scalar_ = 0;
    std::vector<Value> array_;
    bool isArray_ = false;
};

struct Input {
    std::string name, label, defaultExpression;
};
struct CatalogEntry {
    std::string id, title, file;
};

class Program {
  public:
    std::string id, title, description;
    std::vector<Input> inputs;
    Program();
    Program(const Program &);
    Program &operator=(const Program &);
    Program(Program &&) noexcept;
    Program &operator=(Program &&) noexcept;
    ~Program();

  private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
    friend Program parseProgram(const std::string &, Limits);
    friend Value run(const Program &, const std::vector<Value> &, Limits, std::function<bool()>);
};

Program parseProgram(const std::string &json, Limits limits = {});
std::vector<CatalogEntry> parseIndex(const std::string &json, Limits limits = {});
Value parseValue(const std::string &expression, Limits limits = {});
Value run(const Program &program, const std::vector<Value> &inputs, Limits limits = {},
          std::function<bool()> cancelled = {});

} // namespace dentaku::extensions
