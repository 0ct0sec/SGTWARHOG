#include "settings_exchange.hpp"
#include "lock.hpp"
#include <utility>

namespace warhog::recon {
bool SettingsExchange::initialize(const Config &initial) {
    mutex_ = xSemaphoreCreateMutex();
    if (!mutex_)
        return false;
    savedConfig = initial;
    return true;
}

Config SettingsExchange::saved() const {
    Lock lock(mutex_);
    return savedConfig;
}

DisplaySettings SettingsExchange::readForDisplay() {
    Lock lock(mutex_);
    return {{savedConfig.daylight, savedConfig.reducedMotion, savedConfig.brightness,
             savedConfig.screenTimeoutSeconds},
            std::exchange(result, std::nullopt)};
}

bool SettingsExchange::stageDraft(const Config &draft) {
    Lock lock(mutex_);
    if (pendingConfig || result)
        return false;
    pendingConfig = draft;
    return true;
}

void SettingsExchange::cancelDraft() {
    Lock lock(mutex_);
    pendingConfig.reset();
}

std::optional<Config> SettingsExchange::draft() const {
    Lock lock(mutex_);
    return pendingConfig;
}

void SettingsExchange::finishSave(SaveResult completion) {
    Lock lock(mutex_);
    if (!pendingConfig)
        return;
    if (completion.saved)
        savedConfig = std::move(*pendingConfig);
    pendingConfig.reset();
    result = std::move(completion);
}
} // namespace warhog::recon
