#pragma once

#include "nvs.h"
#include "warhog/care.hpp"
#include <cstdint>

namespace warhog {
// One display-task owner. Only intervals when the character is on screen count.
class CareSession {
  public:
    CareSession() = default;
    ~CareSession();
    CareSession(const CareSession &) = delete;
    CareSession &operator=(const CareSession &) = delete;

    void open();
    void tick(uint32_t nowMs, bool visible);
    bool tend(CareAction action);
    const CareState &state() const { return state_; }
    bool ready() const { return ready_; }
    bool saveFailed() const { return saveFailed_; }

  private:
    bool save(const CareState &candidate);
    nvs_handle_t handle_ = 0;
    CareState state_;
    CareState::Bytes saved_{};
    uint32_t lastMs_ = 0, remainderMs_ = 0;
    bool ready_ = false, started_ = false, visible_ = false, saveFailed_ = false;
};
} // namespace warhog
