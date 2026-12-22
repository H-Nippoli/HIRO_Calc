#pragma once
#include <cstdint>

namespace dentaku::ui {
struct EditorPaintPlan {
    bool full, input, result;
};
class EditorScene {
  public:
    void invalidate() {
        valid_ = false;
    }
    EditorPaintPlan update(bool inputDirty, bool light, int fontSize, int inputX, int inputY,
                           uint64_t resultId, int resultX, int resultY) {
        bool full = !valid_ || light_ != light || fontSize_ != fontSize;
        EditorPaintPlan plan{full, full || inputDirty || inputX_ != inputX || inputY_ != inputY,
                             full || resultId_ != resultId || resultX_ != resultX ||
                                 resultY_ != resultY};
        valid_ = true;
        light_ = light;
        fontSize_ = fontSize;
        inputX_ = inputX;
        inputY_ = inputY;
        resultId_ = resultId;
        resultX_ = resultX;
        resultY_ = resultY;
        return plan;
    }

  private:
    bool valid_ = false, light_ = false;
    int fontSize_ = 0, inputX_ = 0, inputY_ = 0, resultX_ = 0, resultY_ = 0;
    uint64_t resultId_ = 0;
};
} // namespace dentaku::ui
