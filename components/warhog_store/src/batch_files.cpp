#include "batch_files.hpp"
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
