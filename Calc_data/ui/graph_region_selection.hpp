#pragma once
#include "graph/regions.hpp"
#include <algorithm>
#include <vector>
namespace dentaku::ui {
class GraphRegionSelection {
  public:
    static constexpr std::size_t limit = 8;
    enum class Result { Added, Removed, Full };
    std::vector<graph::Region> regions;
    void clear() {
        regions.clear();
    }
    bool removeAt(const graph::GraphPlot &plot, double x, double y) {
        for (auto it = regions.begin(); it != regions.end(); ++it)
            for (const auto &st : it->strips) {
                if (x < st.left || x > st.right)
                    continue;
                auto a = plot.program(st.lowerCurve).first.evaluate(x),
                     b = plot.program(st.upperCurve).first.evaluate(x);
                if (a && b && *a < y && y < *b) {
                    regions.erase(it);
                    return true;
                }
            }
        return false;
    }
    double total() const {
        double sum = 0;
        for (const auto &r : regions)
            sum += r.area;
        return sum;
    }
    Result toggle(graph::Region region) {
        auto same = [&](const graph::Region &r) {
            if (r.strips.size() != region.strips.size())
                return false;
            for (std::size_t i = 0; i < r.strips.size(); ++i) {
                const auto &a = r.strips[i], &b = region.strips[i];
                if (a.lowerCurve != b.lowerCurve || a.upperCurve != b.upperCurve ||
                    std::abs(a.left - b.left) > 1e-6 * (1 + std::abs(a.left)) ||
                    std::abs(a.right - b.right) > 1e-6 * (1 + std::abs(a.right)))
                    return false;
            }
            return true;
        };
        auto it = std::find_if(regions.begin(), regions.end(), same);
        if (it != regions.end()) {
            regions.erase(it);
            return Result::Removed;
        }
        if (regions.size() == limit)
            return Result::Full;
        regions.push_back(std::move(region));
        return Result::Added;
    }
};
}
