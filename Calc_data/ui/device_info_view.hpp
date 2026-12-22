#pragma once

#include "calculator_shell.hpp"
#include "control_style.hpp"
#include "core/device_identity.hpp"
#include <string>

namespace dentaku::ui {

struct DeviceInfoView {
    dentaku::identity::Identity identity;
    std::string chipModel = "Unavailable", chipId = "Unavailable";
    const char *stateLabel() const {
        using dentaku::identity::State;
        switch (identity.state) {
        case State::Ready:
        case State::Created:
            return "Registered / read only";
        case State::Recovered:
            return "Using one verified copy";
        case State::Unassigned:
            return "Unassigned: register on upload";
        case State::Invalid:
            return "Identity invalid; no reassignment";
        default:
            return "Identity storage unavailable";
        }
    }
    template <class Canvas> void paint(Canvas &canvas, const CalculatorShell &shell) const {
        const auto &g = shell.geometry;
        const auto p = shell.colors();
        canvas.fillScreen(p.background);
        shell.chrome(canvas, false);
        const int step = g.height >= 300 ? 48 : 34;
        const char *labels[] = {"LOT NUMBER", "CALCULATOR ID", "MCU MODEL", "MCU ID"};
        const std::string values[] = {
            identity.valid() ? identity.record.lot : "Unavailable",
            identity.valid() ? dentaku::identity::displayNumber(identity.record) : "Unavailable",
            chipModel, chipId};
        for (unsigned i = 0; i < 4; ++i) {
            const int y = g.top + 6 + int(i) * step;
            canvas.label(12, y, labels[i], p.muted);
            canvas.text(12, y + 12, values[i], p.text, 14);
        }
        canvas.label(12, actionBarTop(g) - 14, stateLabel(),
                     identity.valid() ? p.positive : p.warning);
        paintBackControl(canvas, g, p);
    }
};

} // namespace dentaku::ui
