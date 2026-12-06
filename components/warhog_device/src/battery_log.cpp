#include "warhog/device/battery_log.hpp"
#include "warhog/journal.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

namespace warhog {
namespace {
constexpr char Header[] = "event,elapsed_s,terminal_mv\n";
constexpr char Interrupted[] = "interrupted,,\n";
constexpr uint64_t MaxGapMs = uint64_t(BatteryProfileBuilder::MaxGapSeconds) * 1000;
constexpr uint32_t MaxId = 99999999;
bool stopping(const std::atomic_bool* stopRecovery) {
    return stopRecovery && stopRecovery->load();
}
const char* modeName(BatteryMode mode) {
    return mode == BatteryMode::Wardrive ? "wardrive" : "spectrum";
}

// Write one record and commit the directory entry and data via FatFS f_sync.
// A short write, failed sync or failed close leaves the result uncertain.
bool writeAndSync(int fd, const void* data, size_t size) {
    if (fd < 0) return false;
    const bool synced = write(fd, data, size) == static_cast<ssize_t>(size) && fsync(fd) == 0;
    return close(fd) == 0 && synced;
}

// Little-endian u32 words: format version, mode and record kind, session id,
// full and empty voltage, measured duration, twelve crossing times and CRC32.
using ProfileRecord = std::array<uint8_t, (6 + 12 + 1) * 4>;
constexpr uint32_t Version = 0x314C4142; // BAL1
uint32_t recordKind(BatteryMode mode, bool accepted) {
    return (mode == BatteryMode::Wardrive ? 0U : 2U) + unsigned(accepted);
}
void put(ProfileRecord& data, size_t word, uint32_t value) {
    for (size_t i = 0; i < 4; ++i) data[word * 4 + i] = uint8_t(value >> (i * 8));
}
uint32_t get(const ProfileRecord& data, size_t word) {
    uint32_t value = 0;
    for (size_t i = 0; i < 4; ++i) value |= uint32_t(data[word * 4 + i]) << (i * 8);
    return value;
}
ProfileRecord encode(uint32_t kind, uint32_t id, const BatteryProfile& profile) {
    ProfileRecord data{};
    put(data, 0, Version);
    put(data, 1, kind);
    put(data, 2, id);
    put(data, 3, profile.fullMv);
    put(data, 4, profile.endMv);
    put(data, 5, profile.durationSeconds);
    static_assert(BatteryProfile::KnotCount == 12);
    for (size_t i = 0; i < 12; ++i) put(data, 6 + i, profile.crossingSeconds[i]);
    put(data, 18, crc32(data.data(), data.size() - 4));
    return data;
}
bool decode(const ProfileRecord& data, uint32_t kind, uint32_t& id, BatteryProfile& profile) {
    if (get(data, 0) != Version || get(data, 1) != kind || !get(data, 2) || get(data, 2) > MaxId ||
        get(data, 3) > UINT16_MAX || get(data, 4) > UINT16_MAX ||
        get(data, 18) != crc32(data.data(), data.size() - 4)) return false;
    id = get(data, 2);
    profile.fullMv = uint16_t(get(data, 3));
    profile.endMv = uint16_t(get(data, 4));
    profile.durationSeconds = get(data, 5);
    for (size_t i = 0; i < 12; ++i) profile.crossingSeconds[i] = get(data, 6 + i);
    return profile.valid();
}
uint32_t sessionId(const char* name, BatteryMode mode) {
    const char* prefix = modeName(mode);
    const size_t n = strlen(prefix);
    if (strlen(name) != n + 13 || strncasecmp(name, prefix, n) || name[n] != '-' ||
        strcasecmp(name + n + 9, ".csv")) return 0;
    uint32_t id;
    const auto result = std::from_chars(name + n + 1, name + n + 9, id);
    return result.ec == std::errc{} && result.ptr == name + n + 9 ? id : 0;
}
bool parseSample(const char* line, uint32_t& seconds, uint16_t& mv) {
    if (strncmp(line, "sample,", 7)) return false;
    const char* end = line + strlen(line);
    const auto time = std::from_chars(line + 7, end, seconds);
    if (time.ec != std::errc{} || time.ptr == end || *time.ptr != ',') return false;
    const auto voltage = std::from_chars(time.ptr + 1, end, mv);
    return voltage.ec == std::errc{} && voltage.ptr == end - 1 && *voltage.ptr == '\n';
}
bool partialSample(const char* line, size_t size) {
    constexpr char prefix[] = "sample,";
    constexpr size_t prefixLength = sizeof(prefix) - 1;
    if (!size || memcmp(line, prefix, std::min(size, prefixLength))) return false;
    if (size <= prefixLength) return true;
    size_t i = prefixLength;
    while (i < size && line[i] >= '0' && line[i] <= '9') ++i;
    if (i == prefixLength || i - prefixLength > 10) return false;
    if (i == size) return true;
    if (line[i++] != ',' || size - i > 4) return false;
    for (; i < size; ++i) if (line[i] < '0' || line[i] > '9') return false;
    return true;
}
// Leave the file positioned at the first sample. Only a recognized log can
// have its torn final sample repaired, even if its battery started half full.
bool prepareReplay(int fd, bool writable, bool& eligible) {
    char header[sizeof(Header) - 1];
    const ssize_t headerBytes = read(fd, header, sizeof(header));
    if (headerBytes < 0) return false;
    if (headerBytes != ssize_t(sizeof(header)) || memcmp(header, Header, sizeof(header))) {
        eligible = false;
        return true;
    }
    const off_t size = lseek(fd, 0, SEEK_END);
    if (size < 0) return false;
    char tail[64];
    const size_t count = size_t(std::min(size, off_t(sizeof(tail))));
    if (lseek(fd, -off_t(count), SEEK_END) < 0 || read(fd, tail, count) != ssize_t(count)) return false;
    constexpr size_t markerSize = sizeof(Interrupted) - 1;
    if (count >= markerSize && !memcmp(tail + count - markerSize, Interrupted, markerSize)) {
        // A normal mode exit or USB handoff can end a many-hour CSV. The
        // durable marker rules it out without replaying the discharge.
        eligible = false;
    } else if (count && tail[count - 1] != '\n') {
        size_t start = count;
        while (start && tail[start - 1] != '\n') --start;
        eligible = start && partialSample(tail + start, count - start);
        if (eligible && writable && (ftruncate(fd, size - off_t(count - start)) || fsync(fd))) return false;
    }
    return !eligible || lseek(fd, sizeof(header), SEEK_SET) == off_t(sizeof(header));
}
} // namespace

BatteryLog::BatteryLog(const char* directory, BatteryMode mode) : directory_(directory), mode_(mode) {}

std::string BatteryLog::csvPath(uint32_t id) const {
    char file[32];
    snprintf(file, sizeof(file), "/%s-%08u.csv", modeName(mode_), unsigned(id));
    return directory_ + file;
}
std::string BatteryLog::slotPath(bool accepted, unsigned slot) const {
    return directory_ + "/" + modeName(mode_) + (accepted ? "-profile." : "-candidate.") +
           (slot ? "b" : "a");
}
bool BatteryLog::loadSlots(bool accepted, Snapshot& best) {
    best = {};
    for (unsigned i = 0; i < 2; ++i) {
        FILE* file = fopen(slotPath(accepted, i).c_str(), "rb");
        if (!file) {
            if (errno == ENOENT) continue;
            return false;
        }
        ProfileRecord bytes;
        const bool exact = fread(bytes.data(), 1, bytes.size(), file) == bytes.size() && fgetc(file) == EOF;
        const bool readable = !ferror(file);
        if (fclose(file) || !readable) return false;
        Snapshot found;
        if (exact && decode(bytes, recordKind(mode_, accepted), found.id, found.profile) && found.id > best.id) {
            found.slot = i;
            best = found;
        }
    }
    return true;
}
bool BatteryLog::saveSlot(bool accepted, Snapshot& previous, uint32_t id, const BatteryProfile& profile) {
    const unsigned slot = previous.id ? 1U - previous.slot : 0;
    const auto data = encode(recordKind(mode_, accepted), id, profile);
    const int fd = open(slotPath(accepted, slot).c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (!writeAndSync(fd, data.data(), data.size())) return false;
    previous = {profile, id, slot};
    return true;
}
bool BatteryLog::recover(uint32_t id, const std::string& path, const std::atomic_bool* stopRecovery) {
    int fd = open(path.c_str(), O_RDWR);
    const bool writable = fd >= 0;
    if (!writable && (errno == EACCES || errno == EROFS)) fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) return false;
    bool eligible = true;
    if (!prepareReplay(fd, writable, eligible)) { close(fd); return false; }
    if (!eligible) return close(fd) == 0;
    FILE* file = fdopen(fd, "rb");
    if (!file) { close(fd); return false; }
    char line[64];
    BatteryProfileBuilder builder;
    bool firstSample = true;
    while (eligible && !stopping(stopRecovery)) {
        if (!fgets(line, sizeof(line), file)) break;
        // A read-only archive retains its torn row. The tail check above
        // already established that it is a prefix of a sample record.
        if (!writable && feof(file) && partialSample(line, strlen(line))) break;
        uint32_t seconds;
        uint16_t mv;
        // The logger writes the header and its zero-second sample together.
        eligible = parseSample(line, seconds, mv) && (!firstSample || seconds == 0) && builder.add(seconds, mv);
        firstSample = false;
    }
    const bool readable = !ferror(file);
    if (fclose(file) || !readable || stopping(stopRecovery)) return false;
    BatteryProfile result{};
    return !eligible || !builder.finish(result) || saveSlot(false, candidate_, id, result);
}
bool BatteryLog::initialize(const std::atomic_bool* stopRecovery) {
    if (stopping(stopRecovery)) return false;
    if (mkdir(directory_.c_str(), 0775) && errno != EEXIST) return false;
    Snapshot candidate, accepted;
    if (!loadSlots(false, candidate) || !loadSlots(true, accepted)) return false;
    DIR* dir = opendir(directory_.c_str());
    if (!dir) return false;
    uint32_t latestCsv = 0;
    std::string latestName;
    errno = 0;
    while (!stopping(stopRecovery)) {
        const auto* entry = readdir(dir);
        if (!entry) break;
        if (entry->d_type == DT_DIR) continue;
        const auto id = sessionId(entry->d_name, mode_);
        if (id > latestCsv) {
            latestCsv = id;
            latestName = entry->d_name;
        }
    }
    const bool listed = errno == 0;
    if (closedir(dir) || !listed || stopping(stopRecovery)) return false;
    candidate_ = candidate;
    accepted_ = accepted;
    const auto saved = std::max(candidate_.id, accepted_.id);
    if (latestCsv > saved && !recover(latestCsv, directory_ + "/" + latestName, stopRecovery)) return false;
    newestId_ = std::max(latestCsv, saved);
    initialized_ = true;
    return true;
}
bool BatteryLog::start(uint64_t nowMs, uint16_t mv) {
    while (newestId_ < MaxId) {
        const auto id = newestId_ + 1;
        const auto path = csvPath(id);
        const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd < 0 && errno != EEXIST) {
            // FatFs returns EACCES for a same-name directory or read-only
            // file. Advance only when that path actually exists.
            struct stat existing;
            if (errno != EACCES || stat(path.c_str(), &existing) != 0) return false;
        }
        newestId_ = id;
        if (fd < 0) continue;
        activeId_ = id;
        startMs_ = lastMs_ = nowMs;
        char firstRow[64];
        const int n = snprintf(firstRow, sizeof(firstRow), "%ssample,0,%u\n", Header, unsigned(mv));
        interrupted_ = !writeAndSync(fd, firstRow, size_t(n));
        return !interrupted_;
    }
    return false;
}
bool BatteryLog::interrupt() {
    if (!activeId_) return true;
    interrupted_ = true;
    const int fd = open(csvPath(activeId_).c_str(), O_WRONLY | O_APPEND);
    ready_ = writeAndSync(fd, Interrupted, sizeof(Interrupted) - 1);
    if (ready_) {
        interrupted_ = false;
        activeId_ = 0;
    }
    return ready_;
}
bool BatteryLog::sample(uint64_t nowMs, uint16_t freshMv, bool usbHost, const std::atomic_bool* stopRecovery) {
    if (!initialized_ && !initialize(stopRecovery)) return ready_ = false;
    if (activeId_ && (interrupted_ || usbHost || nowMs < lastMs_ || nowMs - lastMs_ > MaxGapMs)) {
        if (!interrupt()) return false;
    }
    if (usbHost || freshMv == 0) return ready_ = true;
    // Re-delivery of an already committed poll must not duplicate a timestamp.
    if (!activeId_) return ready_ = start(nowMs, freshMv);
    if ((nowMs - startMs_) / 1000 == (lastMs_ - startMs_) / 1000) return ready_ = true;
    char row[48];
    const auto seconds = (nowMs - startMs_) / 1000;
    const int n = snprintf(row, sizeof(row), "sample,%llu,%u\n",
                           static_cast<unsigned long long>(seconds), unsigned(freshMv));
    const int fd = open(csvPath(activeId_).c_str(), O_WRONLY | O_APPEND);
    ready_ = writeAndSync(fd, row, size_t(n));
    if (ready_) lastMs_ = nowMs;
    else interrupted_ = true;
    return ready_;
}
bool BatteryLog::confirm(uint32_t expectedId) {
    if (initialized_ && expectedId && expectedId == accepted_.id && !candidateId()) return true;
    if (!expectedId || expectedId != candidateId()) return false;
    ready_ = saveSlot(true, accepted_, expectedId, candidate_.profile);
    return ready_;
}
} // namespace warhog
