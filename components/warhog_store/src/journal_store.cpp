#include "warhog/journal_store.hpp"
#include "warhog/survey_engine.hpp"
#include <algorithm>
#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>

namespace warhog {
namespace {
bool flush(FILE *f) {
    return fflush(f) == 0 && fsync(fileno(f)) == 0;
}

bool regularOrMissing(const std::string &path, bool &exists) {
    struct stat info{};
    exists = stat(path.c_str(), &info) == 0;
    return exists ? S_ISREG(info.st_mode) : errno == ENOENT;
}
} // namespace

bool durableFile(const std::string &path, std::string_view data) {
    const auto bak = path + ".bak";
    bool existed, hadBackup;
    if (!regularOrMissing(path, existed) || !regularOrMissing(bak, hadBackup))
        return false;
    const auto tmp = path + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    if (!f)
        return false;
    bool ok = (data.empty() || fwrite(data.data(), 1, data.size(), f) == data.size()) && flush(f);
    if (fclose(f) != 0)
        ok = false;
    if (!ok)
        return false;
    // FAT rename cannot replace a destination. If an interrupted rotation left
    // only the backup, keep it in place until the new primary is committed.
    if (existed) {
        if (hadBackup && remove(bak.c_str()) != 0)
            return false;
        if (rename(path.c_str(), bak.c_str()) != 0)
            return false;
    }
    if (rename(tmp.c_str(), path.c_str()) != 0) {
        if (existed)
            rename(bak.c_str(), path.c_str());
        return false;
    }
    if (existed || hadBackup)
        remove(bak.c_str());
    return true;
}
Store::~Store() {
    if (journal_)
        fclose(journal_);
}
bool Store::fail(const char *message) {
    journalError_ = message;
    return false;
}
bool Store::operationFail(const char *message) {
    operationError_ = message;
    return false;
}
bool Store::open(SurveyEngine &engine, LoadProgress progress, void *context) {
    if (journal_)
        return false;
    journalError_.clear();
    operationError_.clear();
    if (mkdir(root_.c_str(), 0700) != 0 && errno != EEXIST)
        return fail("SD DIRECTORY FAILED");
    auto path = root_ + "/journal.bin";
    journal_ = fopen(path.c_str(), "r+b");
    if (!journal_ && errno == ENOENT)
        journal_ = fopen(path.c_str(), "w+b");
    if (!journal_)
        return fail("JOURNAL OPEN FAILED");
    struct stat info{};
    const uint64_t totalBytes =
        progress && fstat(fileno(journal_), &info) == 0 && info.st_size > 0 ? uint64_t(info.st_size)
                                                                             : 0;
    unsigned reported = 0;
    std::array<uint8_t, kJournalFrameSize> frame{};
    uint64_t validBytes = 0;
    while (true) {
        size_t n = fread(frame.data(), 1, frame.size(), journal_);
        if (n == 0) {
            if (ferror(journal_))
                return fail("JOURNAL READ FAILED");
            break;
        }
        if (n < frame.size()) {
            if (ferror(journal_))
                return fail("JOURNAL READ FAILED");
            if (ftruncate(fileno(journal_), validBytes) != 0 || !flush(journal_))
                return fail("TAIL RECOVERY FAILED");
            break;
        }
        JournalEvent ev;
        if (!decodeEvent(frame.data(), frame.size(), ev) || !engine.replay(ev))
            return fail("JOURNAL CORRUPT / PRESERVED");
        validBytes += frame.size();
        if (totalBytes) {
            const auto percent = unsigned(std::min<uint64_t>(100, validBytes * 100 / totalBytes));
            if (percent != reported)
                progress(reported = percent, context);
        }
    }
    if (fseek(journal_, 0, SEEK_END) != 0)
        return fail("JOURNAL SEEK FAILED");
    journalLoaded_ = true;
    return true;
}
bool Store::append(const JournalEvent &ev, void *ctx) {
    auto &s = *static_cast<Store *>(ctx);
    if (!s.ready())
        return false;
    const auto frame = encodeEvent(ev);
    if (fwrite(frame.data(), 1, frame.size(), s.journal_) != frame.size() || !flush(s.journal_))
        return s.fail("SD WRITE FAILED / REBOOT");
    return true;
}
} // namespace warhog
