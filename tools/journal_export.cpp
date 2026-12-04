// Host utility: validate the entire journal before publishing a CSV export.
#include "warhog/csv_export.hpp"
#include "warhog/survey_engine.hpp"

#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#elif defined(__linux__)
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace {
void usage() {
    std::fprintf(stderr, "Usage: journal_export --input journal.bin --output records.csv "
                         "[--format diagnostic|wigle]\n"
                         "Output must not exist. A truncated or corrupt input is rejected.\n");
}
int error(const char* message) {
    std::fprintf(stderr, "journal_export: %s\n", message);
    return 1;
}
bool entryExists(const std::string& path, std::error_code& ec) {
    const auto status = std::filesystem::symlink_status(path, ec);
    if (ec == std::errc::no_such_file_or_directory) ec.clear();
    return std::filesystem::exists(status);
}
bool publish(const std::string& temporary, const std::string& output, std::error_code& ec) {
    // A separate existence check followed by rename can replace another
    // writer's file. Publish the validated CSV with one no-replace operation.
#if defined(_WIN32)
    if (MoveFileExW(std::filesystem::path(temporary).c_str(),
                    std::filesystem::path(output).c_str(), MOVEFILE_WRITE_THROUGH)) return true;
    ec = std::error_code(GetLastError(), std::system_category());
    return false;
#elif defined(__linux__) && defined(SYS_renameat2)
    constexpr unsigned noReplace = 1; // RENAME_NOREPLACE
    if (syscall(SYS_renameat2, AT_FDCWD, temporary.c_str(), AT_FDCWD, output.c_str(),
                noReplace) == 0) return true;
    if (errno != ENOSYS && errno != EINVAL && errno != EOPNOTSUPP) {
        ec = std::error_code(errno, std::generic_category());
        return false;
    }
#endif
    // Older/non-Linux POSIX systems can publish safely using a hard link.
    // If unsupported, retain the validated temporary rather than overwrite.
    std::filesystem::create_hard_link(temporary, output, ec);
    if (ec) return false;
    std::error_code ignored;
    std::filesystem::remove(temporary, ignored);
    return true;
}
} // namespace

int main(int argc, char** argv) {
    std::string input, output, format = "diagnostic";
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") { usage(); return 0; }
        if (i + 1 == argc) { usage(); return 2; }
        if (arg == "--input") input = argv[++i];
        else if (arg == "--output") output = argv[++i];
        else if (arg == "--format") format = argv[++i];
        else { usage(); return 2; }
    }
    if (input.empty() || output.empty() || (format != "diagnostic" && format != "wigle")) {
        usage(); return 2;
    }
    std::error_code ec;
    const bool outputExists = entryExists(output, ec);
    if (ec) return error("cannot inspect output path");
    if (outputExists) return error("output exists; choose a new filename");
    const std::string temporary = output + ".tmp";
    const bool tempExists = entryExists(temporary, ec);
    if (ec || tempExists) return error("temporary output path is unavailable; choose a new filename");
    FILE* source = std::fopen(input.c_str(), "rb");
    if (!source) return error("cannot read input journal");
    FILE* destination = std::fopen(temporary.c_str(), "wbx");
    if (!destination) { std::fclose(source); return error("cannot create temporary output"); }
    bool ok = true;
    uint64_t rows = 0, observations = 0;
    std::string failure;
    auto write = [&](const std::string& text) {
        if (std::fwrite(text.data(), 1, text.size(), destination) != text.size()) {
            failure = "output write failed";
            return false;
        }
        return true;
    };
    ok = write(format == "wigle" ? warhog::wigleHeader() : warhog::diagnosticCsvHeader());
    // Maximum supported ledger capacity ensures replay remains independent of
    // the device's smaller configured bound; overflow decisions live in frames.
    warhog::SurveyEngine replay(1048576);
    std::array<uint8_t, warhog::kJournalFrameSize> frame{};
    while (ok) {
        const size_t size = std::fread(frame.data(), 1, frame.size(), source);
        if (!size) {
            if (std::ferror(source)) { failure = "input read failed"; ok = false; }
            break;
        }
        if (size != frame.size()) { failure = "incomplete journal tail; recover a copy before export"; ok = false; break; }
        warhog::JournalEvent event;
        if (!warhog::decodeEvent(frame.data(), frame.size(), event) || !replay.replay(event)) {
            failure = "journal frame, sequence or domain state is invalid";
            ok = false;
            break;
        }
        if (event.type != warhog::EventType::Observation) continue;
        ++observations;
        const auto row = format == "wigle" ? warhog::wigleRow(event.record) : warhog::diagnosticCsvRow(event.record);
        if (!row.empty()) { ok = write(row); ++rows; }
    }
    if (std::fclose(source) != 0) { ok = false; failure = "input close failed"; }
    if (std::fflush(destination) != 0) { ok = false; failure = "output flush failed"; }
    if (std::fclose(destination) != 0) { ok = false; failure = "output close failed"; }
    if (!ok) {
        std::remove(temporary.c_str());
        return error(failure.c_str());
    }
    if (entryExists(output, ec) || ec) {
        std::remove(temporary.c_str());
        return error("output path became unavailable during export");
    }
    if (!publish(temporary, output, ec))
        return error("cannot publish output without replacement; validated CSV retained at output.tmp");
    std::printf("Validated %llu journal events; exported %llu of %llu observations (%s).\n",
                static_cast<unsigned long long>(replay.sequence()), static_cast<unsigned long long>(rows),
                static_cast<unsigned long long>(observations), format.c_str());
    return 0;
}
