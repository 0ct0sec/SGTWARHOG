#include "target_discovery.hpp"

#include <algorithm>

namespace warhog::analyser {

bool TargetDiscovery::poll(uint64_t nowMs, const char* country) {
    active_ = true;
    c5_network_t ap;
    for (unsigned i = 0; i < signal::MaxTargets && c5_receiver_next_network(&ap); ++i) {
        ScanObservation observation;
        std::copy_n(ap.bssid, observation.bssid.size(), observation.bssid.begin());
        std::copy_n(ap.ssid, observation.ssid.size(), observation.ssid.begin());
        observation.channel = ap.channel;
        observation.rssi = ap.rssi;
        catalog.observe(observation, nowMs);
    }
    if (nowMs < nextMs_)
        return listening_;
    if (!count_) {
        count_ = c5_receiver_discovery_channels(country, channels_);
        index_ = 0;
    }
    if (count_) {
        const auto result = c5_receiver_listen(channels_[index_]);
        listening_ = result == c5_listening;
        if (result == c5_channel_rejected) {
            // A zero 5 GHz mask delegates the permitted channels to the driver.
            std::move(channels_ + index_ + 1, channels_ + count_, channels_ + index_);
            --count_;
        } else {
            ++index_;
        }
        if (index_ >= count_) index_ = 0;
        if (count_) {
            // A common beacon interval is 102.4 ms. Allow time to settle on the channel.
            nextMs_ = nowMs;
            if (listening_) nextMs_ += 160;
            if (result == c5_listen_failed) nextMs_ += 1000;
            // The driver normally rejects some candidate channels when its mask is zero.
            return result != c5_listen_failed;
        }
    }
    listening_ = false;
    nextMs_ = nowMs + 1000;
    return false;
}

void TargetDiscovery::stop() {
    if (!active_) return;
    c5_receiver_end_discovery();
    active_ = listening_ = false;
    count_ = index_ = 0;
    nextMs_ = 0;
}

} // namespace warhog::analyser
