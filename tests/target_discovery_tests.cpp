#undef NDEBUG
#include "vision/target_discovery.hpp"

#include <cassert>
#include <cstring>

namespace {
unsigned starts, stops, hops;
bool available, queued;
uint8_t channel;
}

unsigned c5_receiver_discovery_channels(const char* country, uint8_t* channels) {
    assert(!std::strcmp(country, "PL"));
    ++starts;
    channels[0] = 1;
    channels[1] = 13;
    channels[2] = 36;
    return available ? 3 : 0;
}
c5_listen_result_t c5_receiver_listen(uint8_t next) {
    ++hops;
    channel = next;
    return next == 13 ? c5_channel_rejected : c5_listening;
}
bool c5_receiver_next_network(c5_network_t* out) {
    if (!queued) return false;
    *out = {{2, 0, 0, 0, 0, 1}, "one", channel, -55};
    queued = false;
    return true;
}
void c5_receiver_end_discovery() {
    ++stops;
    queued = false;
}

int main() {
    static warhog::analyser::TargetDiscovery discovery;
    static warhog::signal::TargetList list;
    discovery.stop();
    assert(!stops);
    assert(!discovery.poll(0, "PL"));
    available = true;
    assert(!discovery.poll(999, "PL") && starts == 1 && !hops);
    assert(discovery.poll(1000, "PL") && channel == 1 && hops == 1);
    queued = true;
    assert(discovery.poll(1159, "PL") && hops == 1);
    discovery.catalog.targets(1159, list);
    assert(list.count == 1 && list.rows[0].channel == 1 && !list.agesMs[0]);
    assert(discovery.poll(1160, "PL") && channel == 13);
    assert(discovery.poll(1180, "PL") && channel == 36);
    assert(discovery.poll(1340, "PL") && channel == 1);
    assert(discovery.poll(1500, "PL") && channel == 36); // rejected channel left this pass
    queued = true;
    discovery.stop();
    discovery.stop();
    assert(stops == 1 && !queued);
    assert(discovery.poll(1510, "PL") && channel == 1 && starts == 3);
    discovery.catalog.targets(1510, list);
    assert(list.count == 1 && list.agesMs[0] == 351); // re-open keeps the original sighting
}
