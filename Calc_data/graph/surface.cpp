#include "surface.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
namespace dentaku::graph {
void SurfacePlot::add(GraphEvalProgram program) {
    if (size() >= config::surfaceFunctions)
        throw std::length_error("Too many 3D surfaces");
    surfaces_.push_back({std::move(program), {}});
    sampleDirty_ = frameDirty_ = true;
}
void SurfacePlot::dimensions(int w, int h) {
    if (w < 32 || h < 32 || w > 1024 || h > 1024)
        throw std::invalid_argument("Invalid 3D dimensions");
    if (w == view_.width && h == view_.height)
        return;
    view_.width = w;
    view_.height = h;
    frameDirty_ = true;
}
void SurfacePlot::domain(double a, double b, double c, double d) {
    if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(c) || !std::isfinite(d) ||
        !(a < b) || !(c < d) || !std::isfinite(b - a) || !std::isfinite(d - c))
        throw std::invalid_argument("Invalid 3D domain");
    if (a == view_.xmin && b == view_.xmax && c == view_.ymin && d == view_.ymax)
        return;
    view_.xmin = a;
    view_.xmax = b;
    view_.ymin = c;
    view_.ymax = d;
    sampleDirty_ = frameDirty_ = true;
}
void SurfacePlot::rotate(double yaw, double pitch) {
    if (!std::isfinite(yaw) || !std::isfinite(pitch))
        throw std::invalid_argument("Invalid 3D rotation");
    view_.yaw = std::remainder(view_.yaw + yaw, 6.283185307179586);
    view_.pitch = std::clamp(view_.pitch + pitch, -1.4, 1.4);
    frameDirty_ = true;
}
void SurfacePlot::zoom(double factor) {
    if (!std::isfinite(factor) || factor <= 0)
        throw std::invalid_argument("Invalid 3D zoom");
    view_.zoom = std::clamp(view_.zoom / factor, .1, 8.);
    frameDirty_ = true;
}
void SurfacePlot::shift(double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y))
        throw std::invalid_argument("Invalid 3D shift");
    view_.shiftX = std::clamp(view_.shiftX + x, -4., 4.);
    view_.shiftY = std::clamp(view_.shiftY + y, -4., 4.);
    frameDirty_ = true;
}
void SurfacePlot::autoscale() {
    view_.zoom = 1;
    frameDirty_ = true;
}
void SurfacePlot::resetView() {
    const int w = view_.width, h = view_.height;
    domain(-5, 5, -5, 5);
    view_ = SurfaceView{};
    view_.width = w;
    view_.height = h;
    frameDirty_ = true;
}
std::optional<double> SurfacePlot::trace(std::size_t surface, double x, double y) const {
    if (surface >= size() || x < view_.xmin || x > view_.xmax || y < view_.ymin || y > view_.ymax)
        return std::nullopt;
    return surfaces_[surface].program.evaluate(x, y);
}
std::optional<SurfaceTrace> SurfacePlot::pick(std::size_t surface, double px, double py) const {
    if (sampleDirty_ || surface >= size() || !std::isfinite(px) || !std::isfinite(py))
        return std::nullopt;
    constexpr unsigned n = config::surfaceGrid;
    const float cy = std::cos(float(view_.yaw)), sy = std::sin(float(view_.yaw)),
                cp = std::cos(float(view_.pitch)), sp = std::sin(float(view_.pitch));
    double distance = std::numeric_limits<double>::infinity();
    std::optional<SurfaceTrace> result;
    for (unsigned j = 0; j < n; ++j)
        for (unsigned i = 0; i < n; ++i) {
            auto z = surfaces_[surface].z[j * n + i];
            if (!z)
                continue;
            auto p = project(-1 + 2.f * i / (n - 1), -1 + 2.f * j / (n - 1),
                             (*z - zcenter_) / zspan_, cy, sy, cp, sp);
            const double d = (p.x - px) * (p.x - px) + (p.y - py) * (p.y - py);
            if (p.valid && p.x >= 0 && p.x < view_.width && p.y >= 0 && p.y < view_.height &&
                d < distance) {
                distance = d;
                result = SurfaceTrace{view_.xmin + (view_.xmax - view_.xmin) * i / (n - 1),
                                      view_.ymin + (view_.ymax - view_.ymin) * j / (n - 1), *z, p.x,
                                      p.y};
            }
        }
    return result;
}
void SurfacePlot::sample() {
    constexpr unsigned n = config::surfaceGrid;
    double lo = std::numeric_limits<double>::infinity(), hi = -lo;
    for (auto &surface : surfaces_) {
        surface.z.resize(n * n);
        for (unsigned j = 0; j < n; ++j)
            for (unsigned i = 0; i < n; ++i) {
                auto z =
                    surface.program.evaluate(view_.xmin + (view_.xmax - view_.xmin) * i / (n - 1),
                                             view_.ymin + (view_.ymax - view_.ymin) * j / (n - 1));
                surface.z[j * n + i] = z;
                if (z) {
                    lo = std::min(lo, *z);
                    hi = std::max(hi, *z);
                }
            }
        ++passes_;
    }
    if (std::isfinite(lo) && std::isfinite(hi)) {
        zcenter_ = lo / 2 + hi / 2;
        zspan_ = std::max(1e-12, hi / 2 - lo / 2);
    } else {
        zcenter_ = 0;
        zspan_ = 1;
    }
    sampleDirty_ = false;
}
SurfacePlot::Pixel SurfacePlot::project(float x, float y, float z, float cy, float sy, float cp,
                                        float sp) const {
    const float u = cy * x - sy * y, v = sp * (sy * x + cy * y) + cp * z;
    const float scale = std::min(view_.width, view_.height) * .29f * float(view_.zoom);
    return {view_.width * (.5f + float(view_.shiftX)) + scale * u,
            view_.height * (.5f + float(view_.shiftY)) - scale * v,
            std::isfinite(u) && std::isfinite(v)};
}
const GraphFrame &SurfacePlot::render() {
    if (!frameDirty_)
        return frame_;
    if (sampleDirty_)
        sample();
    constexpr unsigned n = config::surfaceGrid;
    const float cy = std::cos(float(view_.yaw)), sy = std::sin(float(view_.yaw)),
                cp = std::cos(float(view_.pitch)), sp = std::sin(float(view_.pitch));
    frame_.curves.clear();
    frame_.axes.clear();
    frame_.labels.clear();
    frame_.curves.reserve(size() * 2 * n * (n - 1));
    projected_.resize(n * n);
    const float xmax = view_.width - 1, ymax = view_.height - 1;
    auto line = [&](const Pixel &a, const Pixel &b, std::size_t index, auto &output) {
        if (!a.valid || !b.valid)
            return;
        if (a.x >= 0 && a.x <= xmax && a.y >= 0 && a.y <= ymax && b.x >= 0 && b.x <= xmax &&
            b.y >= 0 && b.y <= ymax) {
            output.push_back({a.x, a.y, b.x, b.y, index});
            return;
        }
        float lo = 0, hi = 1, dx = b.x - a.x, dy = b.y - a.y;
        auto clip = [&](float p, float d, float extent) {
            if (d == 0)
                return p >= 0 && p <= extent;
            float first = -p / d, last = (extent - p) / d;
            if (first > last)
                std::swap(first, last);
            lo = std::max(lo, first);
            hi = std::min(hi, last);
            return lo <= hi;
        };
        if (!clip(a.x, dx, xmax) || !clip(a.y, dy, ymax))
            return;
        output.push_back(
            {std::clamp(a.x + lo * dx, 0.f, xmax), std::clamp(a.y + lo * dy, 0.f, ymax),
             std::clamp(a.x + hi * dx, 0.f, xmax), std::clamp(a.y + hi * dy, 0.f, ymax), index});
    };
    const auto origin = project(0, 0, 0, cy, sy, cp, sp);
    const char *names[] = {"X", "Y", "Z"};
    for (unsigned i = 0; i < 3; ++i) {
        auto end = project(i == 0 ? 1.3 : 0, i == 1 ? 1.3 : 0, i == 2 ? 1.3 : 0, cy, sy, cp, sp);
        line(origin, end, 0, frame_.axes);
        frame_.labels.push_back({std::clamp(int(end.x), 0, view_.width - 8),
                                 std::clamp(int(end.y), 0, view_.height - 10), names[i], false});
    }
    for (std::size_t k = 0; k < size(); ++k) {
        const auto &surface = surfaces_[k];
        for (unsigned j = 0; j < n; ++j)
            for (unsigned i = 0; i < n; ++i) {
                const auto z = surface.z[j * n + i];
                projected_[j * n + i] = z ? project(-1 + 2.f * i / (n - 1), -1 + 2.f * j / (n - 1),
                                                    (*z - zcenter_) / zspan_, cy, sy, cp, sp)
                                          : Pixel{};
            }
        for (unsigned j = 0; j < n; ++j)
            for (unsigned i = 0; i < n; ++i) {
                const auto &point = projected_[j * n + i];
                if (i + 1 < n)
                    line(point, projected_[j * n + i + 1], k, frame_.curves);
                if (j + 1 < n)
                    line(point, projected_[(j + 1) * n + i], k, frame_.curves);
            }
    }
    if (frame_.curves.empty())
        frame_.labels.push_back({8, 8, "No finite surface points", false});
    frameDirty_ = false;
    return frame_;
}
std::size_t SurfacePlot::storageBytes() const {
    std::size_t bytes =
        frame_.curves.capacity() * sizeof(Segment) + projected_.capacity() * sizeof(Pixel);
    for (const auto &s : surfaces_)
        bytes += s.z.capacity() * sizeof(std::optional<double>);
    return bytes;
}
}
