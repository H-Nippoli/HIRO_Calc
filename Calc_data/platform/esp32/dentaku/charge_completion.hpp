#pragma once

namespace dentaku::platform {

// Prevents repeated stop commands at full charge and resumes only after a
// trusted, fresh sample confirms enough discharge to create charging headroom.
class ChargeCompletionGuard {
  public:
    enum class Action { None, Stop, Resume };

    Action update(bool fresh, bool trusted, unsigned soc, bool fcFlag, bool adapterPresent,
                  bool chargingAllowed, unsigned chargerPhase, bool policyWantsCharging) {
        if (!held_) {
            if (fresh && trusted && adapterPresent && chargingAllowed && chargerPhase == 3 &&
                soc == 100 && fcFlag) {
                held_ = true;
                return Action::Stop;
            }
            return Action::None;
        }

        if (!fresh || !trusted || soc > 95)
            return Action::None;
        held_ = false;
        return policyWantsCharging ? Action::Resume : Action::None;
    }

    bool held() const {
        return held_;
    }
    void reset() {
        held_ = false;
    }

  private:
    bool held_ = false;
};

} // namespace dentaku::platform
