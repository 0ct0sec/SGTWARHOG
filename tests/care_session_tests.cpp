#include "recon/care_session.hpp"
#include "warhog/ui.hpp"

#include <cassert>
#include <cstring>
#include <vector>

using warhog::CareAction;
using warhog::CareSession;
using warhog::CareState;

namespace {
constexpr uint32_t Minute = 60000;
struct {
    std::vector<uint8_t> disk, pending, recovery;
    nvs_type_t type = NVS_TYPE_BLOB;
    unsigned sets = 0, commits = 0;
    bool failInit = false, failOpen = false, failRead = false, failSet = false, failCommit = false;
    bool failRemove = false;
} nvs;

void preload(const CareState& state) {
    const auto bytes = state.encode();
    nvs.disk.assign(bytes.begin(), bytes.end());
}

void unchangedWhenUnavailable() {
    for (unsigned fault = 0; fault < 9; ++fault) {
        nvs = {};
        preload(CareState{});
        switch (fault) {
            case 0: nvs.failInit = true; break;
            case 1: nvs.failOpen = true; break;
            case 2: nvs.failRead = true; break;
            case 3: ++nvs.disk[0]; break; // Unknown version.
            case 4: nvs.disk.pop_back(); break;
            case 5: nvs.disk.push_back(0); break;
            case 6: nvs.disk.back() = CareState::TinCapacity + 1; break;
            case 7: nvs.disk = {1, 2, 5, 6, 14, 0, 0}; break; // Invalid V1 energy.
            case 8: nvs.type = NVS_TYPE_U8; nvs.disk = {42}; break;
        }
        const auto original = nvs.disk;
        CareSession session;
        session.open();
        assert(!session.ready());
        session.tick(0, true);
        assert(!session.tend(CareAction::Feed));
        session.tick(60 * Minute, false);
        assert(nvs.sets == 0 && nvs.commits == 0 && nvs.disk == original);
    }
}

void legacySaveAndSnackRetry() {
    nvs = {};
    const std::vector<uint8_t> legacy{1, 2, 2, 3, 13, 0x18, 0x01};
    nvs.disk = legacy;
    {
        CareSession session;
        session.open();
        const auto& pig = session.state();
        assert(session.ready() && pig.chow == 2 && pig.spirit == 2 && pig.energy == 3);
        assert(pig.phase == 13 && pig.bond == 0x118 && pig.truffles == 0);
        session.tick(0, true);
        session.tick(400, false);
        assert(nvs.sets == 0 && nvs.commits == 0);
    }
    assert(nvs.disk == legacy);
    const std::vector<uint8_t> afterHunt{2, 2, 5, 2, 13, 0x19, 0x01, 1};
    {
        CareSession session;
        session.open();
        nvs.failCommit = true;
        assert(!session.tend(CareAction::Play) && nvs.disk == legacy);
        assert(session.state().truffles == 0 && session.state().energy == 3);
        nvs.failCommit = false;
        assert(session.tend(CareAction::Play) && nvs.disk == afterHunt);
    }
    const std::vector<uint8_t> afterSnack{2, 4, 5, 3, 13, 0x1a, 0x01, 0};
    {
        CareSession session;
        session.open();
        const auto beforeSnack = session.state().encode();
        nvs.failCommit = true;
        assert(!session.tend(CareAction::Snack) && nvs.disk == afterHunt);
        assert(session.state().encode() == beforeSnack);
        nvs.failCommit = false;
        assert(session.tend(CareAction::Snack) && nvs.disk == afterSnack);
        const auto commits = nvs.commits;
        assert(!session.tend(CareAction::Snack) && nvs.commits == commits);
    }
    CareSession restored;
    restored.open();
    const auto bytes = restored.state().encode();
    assert(restored.ready() && std::vector<uint8_t>(bytes.begin(), bytes.end()) == afterSnack);
}

void scritchSaveAndRetry() {
    nvs = {};
    CareState initial;
    initial.spirit = 1;
    initial.energy = 0;
    initial.truffles = 2;
    initial.bond = 24;
    preload(initial);
    const auto originalDisk = nvs.disk;
    CareState expected = initial;
    expected.spirit = 3;
    {
        CareSession session;
        session.open();
        nvs.failCommit = true;
        assert(!session.tend(CareAction::Scritch));
        assert(session.state().encode() == initial.encode() && nvs.disk == originalDisk);
        nvs.failCommit = false;
        assert(session.tend(CareAction::Scritch));
        assert(session.state().encode() == expected.encode());
    }
    CareSession restored;
    restored.open();
    assert(restored.ready() && restored.state().encode() == expected.encode());
    assert(!restored.tend(CareAction::Scritch));
    assert(nvs.sets == 2 && nvs.commits == 2);
}

void firstCareAndRetry() {
    nvs = {};
    {
        CareSession session;
        session.open();
        assert(session.ready());
        const auto fresh = CareState{}.encode();
        session.tick(0, true);
        session.tick(100 * Minute, true);
        assert(session.state().encode() == fresh && nvs.sets == 0);

        nvs.failSet = true;
        assert(!session.tend(CareAction::Feed));
        assert(!session.checkpointFailed() && nvs.commits == 0);
        nvs.failSet = false;
        nvs.failCommit = true;
        assert(!session.tend(CareAction::Feed));
        assert(!session.checkpointFailed() && nvs.disk.empty() && nvs.commits == 1);
        session.tick(200 * Minute, true);
        assert(session.state().encode() == fresh);
        nvs.failCommit = false;
        assert(session.tend(CareAction::Feed));
        assert(!session.checkpointFailed() && session.state().chow == 5 && session.state().bond == 1);
        assert(!session.tend(CareAction::Feed) && nvs.sets == 3 && nvs.commits == 2);
    }
    CareSession restored;
    restored.open();
    assert(restored.ready() && restored.state().chow == 5 && restored.state().bond == 1);
    restored.tick(60 * Minute, true); // Boot time before the window opens contributes nothing.
    assert(restored.state().phase == 0);
}

void foregroundTimeAndCheckpoints() {
    nvs = {};
    CareState::Bytes checkpoint;
    {
        CareSession session;
        session.open();
        session.tick(0, true);
        assert(session.tend(CareAction::Feed));
        // Three and a half visible minutes. Save the whole-minute phase on departure.
        session.tick(210000, false);
        assert(session.state().phase == 3 && nvs.commits == 2);
        const uint32_t returned = 210000 + 3 * 24 * 60 * Minute;
        session.tick(returned, true);
        assert(session.state().phase == 3 && nvs.commits == 2);
        // Returning to the companion keeps the half minute. No flash write per frame.
        for (uint32_t elapsed = 40; elapsed < 270000; elapsed += 40)
            session.tick(returned + elapsed, true);
        assert(session.state().phase == 7 && session.state().chow == 5 && nvs.commits == 2);
        session.tick(returned + 270000, true);
        assert(session.state().phase == 8 && session.state().chow == 4 && nvs.commits == 3);
        session.tick(returned + 330000, true);
        assert(session.state().phase == 9 && nvs.commits == 3);
        session.tick(returned + 330000, false);
        checkpoint = session.state().encode();
        assert(nvs.commits == 4);
        session.tick(returned + 400000, false);
        assert(nvs.commits == 4);
    }
    CareSession resumed;
    resumed.open();
    assert(resumed.ready() && resumed.state().encode() == checkpoint);
    resumed.tick(0, false);
    resumed.tick(100 * Minute, true);
    assert(resumed.state().encode() == checkpoint);
    resumed.tick(103 * Minute, true);
    assert(resumed.state().phase == 12 && resumed.state().spirit == 2);
}

void rolloverAndCheckpointRetry() {
    nvs = {};
    CareState prior;
    prior.phase = 7;
    prior.bond = 8;
    preload(prior);
    CareSession session;
    session.open();
    const uint32_t beforeWrap = UINT32_MAX - Minute / 2;
    session.tick(beforeWrap, true);
    nvs.failCommit = true;
    session.tick(beforeWrap + Minute, true);
    const auto& pig = session.state();
    assert(pig.phase == 8 && pig.chow == 1 && pig.bond == 8 && session.checkpointFailed());
    nvs.failCommit = false;
    session.tick(beforeWrap + Minute + 40, false);
    assert(!session.checkpointFailed() && nvs.commits == 2);
    const auto bytes = pig.encode();
    assert(nvs.disk == std::vector<uint8_t>(bytes.begin(), bytes.end()));
}

void retryAfterLastMeterDrops() {
    nvs = {};
    CareState prior;
    prior.phase = 7;
    prior.chow = 1;
    prior.spirit = prior.energy = 0;
    preload(prior);
    CareSession session;
    session.open();
    session.tick(0, true);
    nvs.failCommit = true;
    session.tick(Minute, true);
    assert(session.state().chow == 0 && session.checkpointFailed() && nvs.commits == 1);
    session.tick(2 * Minute, true);
    session.tick(3 * Minute - 1, true);
    assert(session.checkpointFailed() && nvs.commits == 2);
    nvs.failCommit = false;
    session.tick(3 * Minute, true);
    const auto bytes = session.state().encode();
    assert(!session.checkpointFailed() && nvs.commits == 3);
    assert(nvs.disk == std::vector<uint8_t>(bytes.begin(), bytes.end()));
    session.tick(4 * Minute, true);
    assert(nvs.commits == 3);
}

void recoverPartialBlobReplacement() {
    nvs = {};
    CareState initial;
    initial.truffles = 2;
    initial.bond = 24;
    preload(initial);
    auto expected = initial;
    assert(expected.apply(CareAction::Snack));
    {
        CareSession session;
        session.open();
        session.tick(0, true);
        nvs.failRemove = true;
        assert(!session.tend(CareAction::Snack) && !session.ready() && session.recoveryPending());
        nvs.failRemove = false;
        session.open();
        session.tick(20 * Minute, false);
        assert(!session.tend(CareAction::Snack) && nvs.sets == 1);
    }
    // On reboot NVS finishes replacing the old value before care reads it.
    nvs.disk = nvs.recovery;
    CareSession restored;
    restored.open();
    assert(restored.ready() && restored.state().encode() == expected.encode());
}

void untimedTruffleHunt(bool practice) {
    using namespace warhog::ui;
    nvs = {};
    CareState initial;
    initial.phase = 15;
    initial.spirit = practice ? CareState::Full : 2;
    initial.energy = 2;
    preload(initial);
    CareSession session;
    session.open();
    Ui view;
    Model model;
    model.careReady = session.ready();
    model.reducedMotion = !practice;
    std::vector<uint16_t> pixels(Width * Height);
    Canvas canvas(pixels.data());
    const auto tick = [&](uint32_t time) {
        session.tick(time, view.careClockRuns());
        model.care = session.state();
        model.careCheckpointFailed = session.checkpointFailed();
        view.render(canvas, model, time);
    };

    view.setPage(Page::Avatar);
    view.touch(148, 32, model); // Field Care.
    tick(0);
    tick(Minute - 2);
    assert(view.touch(148, 180, model) == Action::None); // Enter with 2 ms until energy drops.
    assert(view.showsSarge() && !view.careClockRuns());
    tick(Minute - 2);
    tick(30 * Minute);
    assert(view.touch(48, 220, model) == Action::None); // Cancel without spending anything.
    assert(view.careClockRuns() && session.state().encode() == initial.encode() && nvs.sets == 0);
    tick(30 * Minute);

    tick(30 * Minute + 1);
    assert(view.touch(148, 180, model) == Action::None); // Return with 1 ms left.
    tick(30 * Minute + 1);
    tick(60 * Minute);
    if (practice) {
        for (int x : {56, 160, 264}) {
            assert(view.touch(x, 180, model) == Action::None);
            if (view.careClockRuns()) break;
        }
        assert(view.careClockRuns() && view.sarge().gag() == sarge::Gag::HuntTruffle);
        tick(60 * Minute);
        assert(session.state().encode() == initial.encode() && nvs.sets == 0 && nvs.commits == 0);
        tick(60 * Minute + 1); // The last millisecond on the home page resumes normal decay.
        assert(session.state().phase == 16 && session.state().energy == 1);
        return;
    }

    int foundX = 0;
    for (int x : {56, 160, 264}) {
        if (view.touch(x, 180, model) == Action::Play) {
            foundX = x;
            break;
        }
    }
    assert(foundX && !view.careClockRuns());
    nvs.failCommit = true;
    assert(!session.tend(CareAction::Play));
    view.careActionFailed();
    tick(90 * Minute);
    assert(!session.checkpointFailed() && session.state().encode() == initial.encode());
    assert(view.touch(foundX, 180, model) == Action::Play);
    nvs.failCommit = false;
    assert(session.tend(CareAction::Play));
    view.careFinished(CareAction::Play, model.care, session.state());
    assert(view.careClockRuns() && session.state().spirit == 5 && session.state().energy == 1);
    assert(session.state().bond == 1 && session.state().truffles == 1 && !session.tend(CareAction::Play));
    tick(90 * Minute);
    tick(90 * Minute + 1);
    assert(session.state().phase == 16 && session.state().energy == 0 && session.state().bond == 1);
}
void cancelFailedTruffleFind() {
    using namespace warhog::ui;
    for (bool failCheckpoint : {false, true}) {
        nvs = {};
        CareState initial;
        initial.phase = 7;
        initial.spirit = 2;
        preload(initial);
        CareSession session;
        session.open();
        Ui view;
        Model model;
        model.careReady = session.ready();
        model.reducedMotion = true;
        std::vector<uint16_t> pixels(Width * Height);
        Canvas canvas(pixels.data());
        const auto refresh = [&](uint32_t time) {
            session.tick(time, view.careClockRuns());
            model.care = session.state();
            model.careCheckpointFailed = session.checkpointFailed();
            view.render(canvas, model, time);
        };
        view.setPage(Page::Avatar);
        view.touch(148, 32, model);
        refresh(0);
        nvs.failCommit = failCheckpoint;
        refresh(Minute); // The chow change triggers a clock checkpoint.
        assert(session.checkpointFailed() == failCheckpoint);
        const auto home = pixels;
        const auto priorState = session.state().encode();
        const auto priorDisk = nvs.disk;
        view.touch(148, 180, model);
        refresh(Minute);
        assert(!view.careClockRuns());
        bool found = false;
        for (int x : {56, 160, 264}) {
            if (view.touch(x, 180, model) != Action::Play) continue;
            nvs.failCommit = true;
            assert(!session.tend(CareAction::Play));
            view.careActionFailed();
            found = true;
            break;
        }
        assert(found);
        refresh(Minute);
        const auto commitAttempts = nvs.commits;
        view.touch(48, 220, model);
        refresh(Minute);
        assert(view.careClockRuns() && session.checkpointFailed() == failCheckpoint);
        assert(pixels == home && session.state().encode() == priorState && nvs.disk == priorDisk);
        assert(nvs.commits == commitAttempts);
        view.touch(48, 220, model);
        view.touch(148, 32, model);
        refresh(Minute);
        assert(pixels == home);
    }
}
} // namespace

esp_err_t nvs_flash_init() { return nvs.failInit ? ESP_FAIL : ESP_OK; }
esp_err_t nvs_open(const char* name, int access, nvs_handle_t* handle) {
    assert(std::strcmp(name, "warhog_care") == 0 && access == NVS_READWRITE);
    if (nvs.failOpen) return ESP_FAIL;
    *handle = 1;
    return ESP_OK;
}
void nvs_close(nvs_handle_t handle) {
    assert(handle == 1);
    nvs.pending.clear();
}
esp_err_t nvs_find_key(nvs_handle_t handle, const char* key, nvs_type_t* type) {
    assert(handle == 1 && std::strcmp(key, "companion") == 0);
    if (nvs.disk.empty()) return ESP_ERR_NVS_NOT_FOUND;
    if (type) *type = nvs.type;
    return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t handle, const char* key, void* out, size_t* size) {
    assert(handle == 1 && std::strcmp(key, "companion") == 0);
    if (nvs.failRead) return ESP_FAIL;
    if (nvs.disk.empty() || nvs.type != NVS_TYPE_BLOB) return ESP_ERR_NVS_NOT_FOUND;
    if (out && nvs.disk.size() > *size) return ESP_FAIL;
    *size = nvs.disk.size();
    if (out) std::memcpy(out, nvs.disk.data(), *size);
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t handle, const char* key, const void* src, size_t size) {
    assert(handle == 1 && std::strcmp(key, "companion") == 0);
    ++nvs.sets;
    if (nvs.failSet) return ESP_FAIL;
    const auto* bytes = static_cast<const uint8_t*>(src);
    if (nvs.failRemove) {
        nvs.recovery.assign(bytes, bytes + size);
        return ESP_ERR_NVS_REMOVE_FAILED;
    }
    nvs.pending.assign(bytes, bytes + size);
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t handle) {
    assert(handle == 1 && !nvs.pending.empty());
    ++nvs.commits;
    if (nvs.failCommit) return ESP_FAIL;
    nvs.disk = nvs.pending;
    nvs.pending.clear();
    return ESP_OK;
}

int main() {
    cancelFailedTruffleFind();
    unchangedWhenUnavailable();
    firstCareAndRetry();
    legacySaveAndSnackRetry();
    scritchSaveAndRetry();
    foregroundTimeAndCheckpoints();
    rolloverAndCheckpointRetry();
    retryAfterLastMeterDrops();
    recoverPartialBlobReplacement();
    untimedTruffleHunt(false);
    untimedTruffleHunt(true);
}
