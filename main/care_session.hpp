#pragma once

#include "nvs.h"
#include "warhog/care.hpp"
#include <cstdint>

namespace warhog {
// The display task runs the care clock while Sarge is visible and outside a hunt.
class CareSession {
  public:
    CareSession() = default;
    ~CareSession();
    CareSession(const CareSession &) = delete;
    CareSession &operator=(const CareSession &) = delete;

    void open();
    void tick(uint32_t nowMs, bool clockRunning);
    bool tend(CareAction action);
    const CareState &state() const { return state_; }
    bool ready() const { return storage_ == Storage::Ready; }
    bool recoveryPending() const { return storage_ == Storage::RecoveryPending; }
    bool checkpointFailed() const { return checkpointFailed_; }

  private:
    enum class Storage : uint8_t { Unavailable, Ready, RecoveryPending };
    bool save(const CareState &candidate);
    nvs_handle_t handle_ = 0;
    CareState state_;
    CareState::Bytes saved_{};
    uint32_t lastMs_ = 0, remainderMs_ = 0;
    Storage storage_ = Storage::Unavailable;
    bool started_ = false, clockRunning_ = false, checkpointFailed_ = false;
};
} // namespace warhog
