#include "warhog/device/battery_log.hpp"
#include <atomic>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace warhog;
namespace fs = std::filesystem;
namespace {
bool failSync = false;
unsigned syncCalls = 0;
enum class StopDuring { None, Directory, Csv };
StopDuring stopDuring = StopDuring::None;
std::atomic_bool stopRecovery{false};
int interruptedFd = -1;
bool reachedEnd = false;
constexpr bool Host = true, NoHost = false;
std::string contents(const fs::path& path) {
    std::ifstream f(path);
    assert(f.good());
    return {std::istreambuf_iterator<char>(f), {}};
}
void append(const fs::path& path, const char* value) {
    std::ofstream f(path, std::ios::app);
    f << value;
    f.close();
    assert(f.good());
}
void fullRun(BatteryLog& log, uint32_t duration = 1200, uint64_t start = 5000000) {
    for (unsigned t = 0; t <= duration; t += 10) {
        const uint16_t mv = 4170 - 740 * t / duration;
        assert(log.sample(start + uint64_t(t) * 1000, mv, NoHost) && log.recording());
    }
}
void rebootAndConfirm(const fs::path& dir) {
    BatteryLog first(dir.c_str(), BatteryMode::Wardrive);
    assert(first.sample(0, 4200, Host) && first.ready() && !first.recording());
    fullRun(first);
    const fs::path csv = dir / "wardrive-00000001.csv";
    const auto rows = contents(csv);
    assert(rows.find("event,elapsed_s,terminal_mv\nsample,0,4170\n") == 0);
    assert(rows.find("sample,1200,3430\n") != std::string::npos && syncCalls >= 121);
    assert(first.recordingId() == 1 && first.sample(6200000, 3430, NoHost) && contents(csv) == rows);
    append(csv, "sample,1210,34");

    BatteryLog second(dir.c_str(), BatteryMode::Wardrive);
    // Recovery happens before USB suppression, including when power returns via a data host.
    assert(second.sample(1, 4000, Host) && second.ready() && !second.recording());
    assert(contents(csv) == rows && second.candidateId() == 1 && second.candidateSeconds() == 1200);
    assert(!second.profile().valid() && !second.confirm(0) && !second.confirm(3));
    assert(second.sample(10001, 3810, NoHost)); // A later partial session must preserve the candidate.
    assert(second.interrupt() && !second.recording() && contents(csv) == rows);
    BatteryLog third(dir.c_str(), BatteryMode::Wardrive);
    assert(third.sample(0, 4000, Host) && third.candidateId() == 1);
    failSync = true;
    assert(!third.confirm(1) && !third.ready() && !third.profile().valid());
    failSync = false;
    assert(third.confirm(1) && third.confirm(1) && third.ready());
    assert(third.candidateId() == 0 && third.profile().durationSeconds == 1200);

    BatteryLog fourth(dir.c_str(), BatteryMode::Wardrive);
    assert(fourth.sample(0, 4000, Host) && !fourth.candidateId() && fourth.profile().valid());
    BatteryLog spectrum(dir.c_str(), BatteryMode::Spectrum);
    assert(spectrum.sample(0, 4000, Host) && !spectrum.candidateId() && !spectrum.profile().valid());
}
void interruption(const fs::path& dir) {
    BatteryLog log(dir.c_str(), BatteryMode::Wardrive);
    fullRun(log, 1200, 0);
    assert(log.sample(1210000, 3500, Host) && !log.recording());
    assert(contents(dir / "wardrive-00000001.csv").find("interrupted,,\n") != std::string::npos);
    BatteryLog boot(dir.c_str(), BatteryMode::Wardrive);
    assert(boot.sample(0, 0, NoHost) && !boot.candidateId());
    fullRun(boot, 1200, 0);
    assert(boot.sample(1300000, 3500, NoHost)); // A gap splits the old run.
    assert(contents(dir / "wardrive-00000002.csv").find("interrupted,,\n") != std::string::npos);
    assert(contents(dir / "wardrive-00000003.csv").find("sample,0,3500\n") != std::string::npos);
    failSync = true;
    assert(!boot.sample(1310000, 3500, NoHost) && !boot.ready() && !boot.recording());
    failSync = false;
    assert(boot.sample(1320000, 3500, NoHost) && boot.recording());
    assert(contents(dir / "wardrive-00000003.csv").find("interrupted,,\n") != std::string::npos);
    assert(fs::is_regular_file(dir / "wardrive-00000004.csv"));
    BatteryLog after(dir.c_str(), BatteryMode::Wardrive);
    assert(after.sample(0, 0, Host) && !after.candidateId() && !after.profile().valid());
}
void modeExitRetries(const fs::path& dir, BatteryMode mode, const char* filename) {
    BatteryLog log(dir.c_str(), mode);
    fullRun(log); // Without a mode-exit marker, this discharge qualifies as a cutoff candidate.
    const unsigned before = syncCalls;
    failSync = true;
    assert(!log.interrupt() && !log.ready());
    failSync = false;
    assert(log.interrupt() && log.ready() && !log.recording());
    assert(syncCalls == before + 2);

    const auto csv = dir / filename;
    const auto rows = contents(csv);
    const std::string marker = "interrupted,,\n";
    assert(rows.rfind(marker) == rows.size() - marker.size());
    assert(log.interrupt() && syncCalls == before + 2 && contents(csv) == rows);

    BatteryLog reboot(dir.c_str(), mode);
    assert(reboot.sample(0, 4000, Host) && !reboot.candidateId());
}
void interruptRecovery(const fs::path& dir) {
    BatteryLog discharge(dir.c_str(), BatteryMode::Wardrive);
    fullRun(discharge);
    const auto csv = dir / "wardrive-00000001.csv";
    const auto rows = contents(csv);
    for (auto point : {StopDuring::Directory, StopDuring::Csv}) {
        BatteryLog recovering(dir.c_str(), BatteryMode::Wardrive);
        stopDuring = point;
        interruptedFd = -1;
        reachedEnd = false;
        stopRecovery = false;
        assert(!recovering.sample(0, 4000, Host, &stopRecovery));
        stopDuring = StopDuring::None;
        assert(stopRecovery && !reachedEnd && interruptedFd >= 0);
        assert(fcntl(interruptedFd, F_GETFD) == -1 && errno == EBADF);
        assert(!recovering.candidateId() && contents(csv) == rows);
        assert(!fs::exists(dir / "wardrive-candidate.a") && !fs::exists(dir / "wardrive-candidate.b"));
    }
    BatteryLog reboot(dir.c_str(), BatteryMode::Wardrive);
    assert(reboot.sample(0, 4000, Host) && reboot.candidateId() == 1 && reboot.candidateSeconds() == 1200);
}
void damagedRuns(const fs::path& root) {
    for (const char* damage : {"i", "interrupted,", "sample,garbage", "sample,1210,3450\nbad\n"}) {
        const auto dir = root / ("damaged-" + std::to_string(syncCalls));
        BatteryLog log(dir.c_str(), BatteryMode::Wardrive);
        fullRun(log);
        append(dir / "wardrive-00000001.csv", damage);
        BatteryLog boot(dir.c_str(), BatteryMode::Wardrive);
        assert(boot.sample(0, 0, Host) && !boot.candidateId());
    }
}
void damagedHeaderWithTornSample(const fs::path& dir) {
    fs::create_directory(dir);
    const auto damaged = dir / "wardrive-00000001.csv";
    const char* rows = "event,elapsed_s,unknown_col\nsample,0,4170\nsample,10,41";
    append(damaged, rows);
    BatteryLog reboot(dir.c_str(), BatteryMode::Wardrive);
    assert(reboot.sample(0, 0, Host) && !reboot.candidateId());
    assert(contents(damaged) == rows);
    assert(reboot.sample(10000, 3800, NoHost) && reboot.recordingId() == 2);
}
void missingOpeningSample(const fs::path& dir) {
    BatteryLog first(dir.c_str(), BatteryMode::Wardrive);
    fullRun(first);
    BatteryLog second(dir.c_str(), BatteryMode::Wardrive);
    assert(second.sample(0, 0, Host) && second.candidateId() == 1);

    auto rows = contents(dir / "wardrive-00000001.csv");
    const std::string firstSample = "sample,0,4170\n";
    rows.erase(rows.find(firstSample), firstSample.size());
    const auto damaged = dir / "wardrive-00000002.csv";
    append(damaged, rows.c_str());

    BatteryLog reboot(dir.c_str(), BatteryMode::Wardrive);
    assert(reboot.sample(0, 0, Host) && reboot.candidateId() == 1);
    assert(contents(damaged) == rows);
}
void slotsAndUniqueFiles(const fs::path& dir) {
    BatteryLog first(dir.c_str(), BatteryMode::Spectrum);
    assert(first.sample(0, 0, Host));
    append(dir / "spectrum-00000001.csv", "another session");
    fullRun(first); // Exclusive create protects a file that appeared after the directory scan.
    assert(contents(dir / "spectrum-00000001.csv") == "another session");
    BatteryLog second(dir.c_str(), BatteryMode::Spectrum);
    assert(second.sample(0, 0, Host) && second.candidateId() == 2 && second.confirm(2));
    fullRun(second, 1500);
    BatteryLog third(dir.c_str(), BatteryMode::Spectrum);
    assert(third.sample(0, 0, Host) && third.candidateId() == 3);
    assert(!third.confirm(2) && third.confirm(3) && third.profile().durationSeconds == 1500);
    // The alternate slot keeps the last confirmed profile through a torn replacement.
    fs::resize_file(dir / "spectrum-profile.b", 17);
    BatteryLog fourth(dir.c_str(), BatteryMode::Spectrum);
    assert(fourth.sample(0, 0, Host) && fourth.profile().durationSeconds == 1200 && fourth.candidateId() == 3);
    assert(fourth.confirm(3) && fourth.profile().durationSeconds == 1500);
}
void firstSampleAndDirectoryScan(const fs::path& dir) {
    fs::create_directories(dir / "wardrive-99999999.csv");
    BatteryLog log(dir.c_str(), BatteryMode::Wardrive);
    const unsigned before = syncCalls;
    assert(log.sample(0, 4170, NoHost) && log.recordingId() == 1);
    assert(syncCalls == before + 1); // Header and first reading share one durable write.
    fullRun(log, 1200, 0);
    const fs::path archived = dir / "WARDRIVE-00000001.CSV";
    fs::rename(dir / "wardrive-00000001.csv", archived);
    append(archived, "sample,1210,34");
    fs::permissions(archived, fs::perms::owner_read, fs::perm_options::replace);
    BatteryLog boot(dir.c_str(), BatteryMode::Wardrive);
    assert(boot.sample(50, 3900, Host) && boot.candidateId() == 1);

    fs::create_directory(dir / "wardrive-00000002.csv");
    failSync = true;
    assert(!boot.sample(100, 3900, NoHost) && !boot.recording());
    failSync = false;
    assert(boot.sample(10100, 3890, NoHost) && boot.recordingId() == 4);
    assert(fs::is_directory(dir / "wardrive-00000002.csv"));
    assert(contents(dir / "wardrive-00000003.csv").find("interrupted,,\n") != std::string::npos);
    assert(contents(dir / "wardrive-00000004.csv") == "event,elapsed_s,terminal_mv\nsample,0,3890\n");
}
} // namespace
extern "C" dirent* __real_readdir(DIR*);
extern "C" dirent* __wrap_readdir(DIR* dir) {
    auto* entry = __real_readdir(dir);
    if (stopDuring == StopDuring::Directory) {
        if (!entry) reachedEnd = true;
        else if (!stopRecovery) {
            interruptedFd = dirfd(dir);
            stopRecovery = true;
        }
    }
    return entry;
}
extern "C" char* __real_fgets(char*, int, FILE*);
extern "C" char* __wrap_fgets(char* line, int length, FILE* file) {
    auto* row = __real_fgets(line, length, file);
    if (stopDuring == StopDuring::Csv) {
        if (!row) reachedEnd = true;
        else if (!stopRecovery && std::strncmp(row, "sample,", 7) == 0) {
            interruptedFd = fileno(file);
            stopRecovery = true;
        }
    }
    return row;
}
extern "C" int __real_fsync(int);
extern "C" int __wrap_fsync(int fd) {
    ++syncCalls;
    if (failSync) { errno = EIO; return -1; }
    return __real_fsync(fd);
}
int main() {
    char temp[] = "/tmp/warhog-battery-log-XXXXXX";
    const fs::path root = mkdtemp(temp);
    rebootAndConfirm(root / "reboot");
    interruption(root / "interrupt");
    modeExitRetries(root / "mode-exit", BatteryMode::Wardrive, "wardrive-00000001.csv");
    modeExitRetries(root / "mode-exit", BatteryMode::Spectrum, "spectrum-00000001.csv");
    interruptRecovery(root / "stop-recovery");
    damagedRuns(root);
    damagedHeaderWithTornSample(root / "damaged-header");
    missingOpeningSample(root / "missing-opening-sample");
    slotsAndUniqueFiles(root / "slots");
    firstSampleAndDirectoryScan(root / "first-sample");
    fs::remove_all(root);
    std::puts("Battery sessions, cutoff recovery, interruption, confirmation and profile slots passed");
}
