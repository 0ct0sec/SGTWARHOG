#include "batch_files.hpp"
#include "warhog/journal.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace warhog::batch_files {
// The names this firmware writes. Only an exact spelling can reuse an earlier proof.
std::string csvName(uint64_t first, uint64_t last) {
    char name[64];
    snprintf(name, sizeof(name), "survey-%016llx-%016llx.csv", (unsigned long long)first,
             (unsigned long long)last);
    return name;
}

bool parseCsvName(const char *name, uint64_t &first, uint64_t &last) {
    unsigned long long a = 0, b = 0;
    int used = 0;
    if (sscanf(name, "survey-%16llx-%16llx.csv%n", &a, &b, &used) != 2 || used == 0 ||
        name[used] != '\0' || a == 0 || b < a)
        return false;
    first = a;
    last = b;
    return true;
}

std::string markerName(uint64_t first, uint64_t last) {
    char name[64];
    snprintf(name, sizeof(name), "empty-%016llx-%016llx.end", (unsigned long long)first,
             (unsigned long long)last);
    return name;
}

bool parseMarkerName(const char *name, uint64_t &first, uint64_t &last) {
    unsigned long long a = 0, b = 0;
    int used = 0;
    if (sscanf(name, "empty-%16llx-%16llx.end%n", &a, &b, &used) != 2 || !used ||
        name[used] != '\0')
        return false;
    first = a;
    last = b;
    return true;
}

std::string submissionCsvName(const char *filename) {
    const char *ext = strstr(filename, ".csv.");
    if (!ext || strncmp(filename, "survey-", 7) != 0)
        return {};
    const char *suffix = ext + 5;
    for (const char *known : {"receipt", "receipt.tmp", "receipt.bak", "sent"}) {
        if (strcmp(suffix, known) == 0)
            return std::string(filename, size_t(ext + 4 - filename));
    }
    return {};
}

bool fingerprint(const std::string &path, size_t &length, uint32_t &checksum) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    uint32_t crc = 0;
    uint8_t buf[1024];
    size_t n;
    length = 0;
    while ((n = fread(buf, 1, sizeof(buf), f))) {
        length += n;
        crc = crc32(buf, n, crc);
    }
    bool ok = !ferror(f);
    if (fclose(f) != 0)
        ok = false;
    checksum = crc;
    return ok;
}

CsvComparison compareExport(const std::string &path, const std::string &expected) {
    FILE *file = fopen(path.c_str(), "rb");
    if (!file)
        return CsvComparison::ReadFailed;
    size_t offset = 0, count;
    uint8_t chunk[512];
    bool equal = true;
    while ((count = fread(chunk, 1, sizeof(chunk), file)) != 0) {
        if (count > expected.size() - offset || memcmp(chunk, expected.data() + offset, count)) {
            equal = false;
            break;
        }
        offset += count;
    }
    const bool readOk = !ferror(file);
    if (fclose(file) != 0 || !readOk)
        return CsvComparison::ReadFailed;
    return equal && offset == expected.size() ? CsvComparison::Equal : CsvComparison::Different;
}
CsvComparison compareCsv(const std::string &leftPath, const std::string &rightPath, size_t bytes) {
    FILE *left = fopen(leftPath.c_str(), "rb");
    if (!left)
        return CsvComparison::ReadFailed;
    FILE *right = fopen(rightPath.c_str(), "rb");
    if (!right) {
        fclose(left);
        return CsvComparison::ReadFailed;
    }
    CsvComparison result = CsvComparison::Equal;
    uint8_t leftChunk[512], rightChunk[512];
    while (bytes) {
        const size_t count = std::min(bytes, sizeof(leftChunk));
        if (fread(leftChunk, 1, count, left) != count ||
            fread(rightChunk, 1, count, right) != count) {
            result = CsvComparison::ReadFailed;
            break;
        }
        if (memcmp(leftChunk, rightChunk, count) != 0)
            result = CsvComparison::Different;
        bytes -= count;
    }
    if (fgetc(left) != EOF || fgetc(right) != EOF || ferror(left) || ferror(right))
        result = CsvComparison::ReadFailed;
    if (fclose(left) != 0)
        result = CsvComparison::ReadFailed;
    if (fclose(right) != 0)
        result = CsvComparison::ReadFailed;
    return result;
}
} // namespace warhog::batch_files
