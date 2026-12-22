#pragma once

#include "units.hpp"
#include <cstddef>
#include <string>
#include <vector>

namespace dentaku::units {

enum class Category { Electrical, Engineering, Chemistry, Economics };

struct UnitDefinition {
    const char *symbol = nullptr;
    const char *label = nullptr;
    Category category = Category::Engineering;
    double scale = 1.0;
    Dimension dimension{};
    bool prefixable = false;
};

class Catalog {
  public:
    Catalog();
    std::size_t size() const noexcept;
    UnitDefinition entry(std::size_t index) const;
    void loadJson(const std::string &json);

  private:
    struct OwnedDefinition {
        std::string symbol, label;
        Category category;
        double scale;
        Dimension dimension;
    };
    std::vector<OwnedDefinition> custom_;
};

const char *categoryName(Category category) noexcept;

} // namespace dentaku::units
