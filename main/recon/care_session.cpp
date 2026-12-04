#include "recon/care_session.hpp"
#include "nvs_flash.h"

namespace warhog {
namespace {
constexpr char Key[] = "companion";
constexpr uint32_t MinuteMs = 60000;
}

CareSession::~CareSession() {
    if (handle_) nvs_close(handle_);
}

void CareSession::open() {
    if (handle_) return;
    if (nvs_flash_init() != ESP_OK || nvs_open("warhog_care", NVS_READWRITE, &handle_) != ESP_OK)
        return;
    // A blob lookup can report NOT_FOUND for a key stored under another NVS type.
    nvs_type_t type;
    const auto result = nvs_find_key(handle_, Key, &type);
    if (result == ESP_ERR_NVS_NOT_FOUND) {
        storage_ = Storage::Ready; // First visit. Start the clock only after the first saved care action.
        return;
    }
    if (result != ESP_OK || type != NVS_TYPE_BLOB) return;
    size_t size = saved_.size();
    if (nvs_get_blob(handle_, Key, saved_.data(), &size) == ESP_OK &&
        CareState::decode(saved_.data(), size, state_)) {
        // Compare checkpoints in the current format so reading a V1 record alone never rewrites it.
        saved_ = state_.encode();
        storage_ = Storage::Ready;
        started_ = true;
    }
    // Keep an unreadable or newer record intact.
}

bool CareSession::save(const CareState &candidate) {
    const auto bytes = candidate.encode();
    const auto result = nvs_set_blob(handle_, Key, bytes.data(), bytes.size());
    if (result == ESP_ERR_NVS_REMOVE_FAILED) {
        // NVS wrote the replacement but could not erase the old value. Its boot
        // recovery resolves the record before another care action can use it.
        storage_ = Storage::RecoveryPending;
        return false;
    }
    if (result != ESP_OK || nvs_commit(handle_) != ESP_OK) return false;
    saved_ = bytes;
    return true;
}

void CareSession::tick(uint32_t nowMs, bool clockRunning) {
    const uint32_t elapsed = nowMs - lastMs_;
    lastMs_ = nowMs;
    if (ready() && started_ && clockRunning_) {
        const uint64_t activeMs = uint64_t(remainderMs_) + elapsed;
        const auto minutes = uint32_t(activeMs / MinuteMs);
        remainderMs_ = uint32_t(activeMs % MinuteMs);
        bool needChanged = false;
        if (minutes) {
            const auto before = state_;
            state_.advance(minutes);
            needChanged = before.chow != state_.chow || before.spirit != state_.spirit ||
                          before.energy != state_.energy;
        }
        // Checkpoint on a meter change or pause. Retry a failed checkpoint on the
        // next whole active minute, even after the last nonempty meter drops.
        if (needChanged || !clockRunning || (checkpointFailed_ && minutes))
            checkpointFailed_ = state_.encode() != saved_ && !save(state_);
    }
    clockRunning_ = clockRunning;
}

bool CareSession::tend(CareAction action) {
    if (!ready()) return false;
    auto next = state_;
    if (!next.apply(action) || !save(next)) return false;
    checkpointFailed_ = false; // The action saved the current clock as well.
    state_ = next;
    started_ = true;
    return true;
}
} // namespace warhog
