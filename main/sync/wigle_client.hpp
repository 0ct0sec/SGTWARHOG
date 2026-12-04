#pragma once

#include "sync/network.hpp"

namespace warhog::wigle {
// Called by the radio owner while connected with a trusted clock and a healthy journal.
SyncResult synchronizeBatches(const Config &config, Store &store, const NetworkObserver &observer);
} // namespace warhog::wigle
