#pragma once
#include "graph.hpp"
#include "dentaku_config.hpp"
namespace dentaku::graph {
struct SurfaceView {
    double xmin = -5, xmax = 5, ymin = -5, ymax = 5, yaw = .65, pitch = .55, zoom = 1, shiftX = 0,
           shiftY = 0;
    int width = config::width, height = config::height - 74;
};
struct SurfaceTrace {
    double x, y, z, px, py;
};
class SurfacePlot {
  public:
    void add(GraphEvalProgram program);
    std::size_t size() const {
        return surfaces_.size();
    }
    void dimensions(int width, int height);
    void domain(double xmin, double xmax, double ymin, double ymax);
    void rotate(double yaw, double pitch);
    void shift(double xFraction, double yFraction);
    void zoom(double factor);
    void autoscale();
    void resetView();
    const SurfaceView &view() const {
        return view_;
    }
    const GraphFrame &render();
    std::optional<double> trace(std::size_t surface, double x, double y) const;
    std::optional<SurfaceTrace> pick(std::size_t surface, double px, double py) const;
    std::size_t samplePasses() const {
        return passes_;
    }
    std::size_t storageBytes() const;

  private:
    struct Surface {
        GraphEvalProgram program;
        DrawingBuffer<std::optional<double>> z;
    };
    struct Pixel {
        float x = 0, y = 0;
        bool valid = false;
    };
    std::vector<Surface> surfaces_;
    DrawingBuffer<Pixel> projected_;
    SurfaceView view_;
    GraphFrame frame_;
    bool sampleDirty_ = true, frameDirty_ = true;
    double zcenter_ = 0, zspan_ = 2;
    std::size_t passes_ = 0;
    Pixel project(float x, float y, float z, float cy, float sy, float cp, float sp) const;
    void sample();
};
}
