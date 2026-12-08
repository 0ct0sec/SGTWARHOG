#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace warhog::batch_files {
std::string csvName(uint64_t first, uint64_t last);
// csvName() compared without building the string, for a pass over hundreds of names.
bool isCsvName(const char *name, uint64_t first, uint64_t last);
std::string markerName(uint64_t first, uint64_t last);
bool parseCsvName(const char *name, uint64_t &first, uint64_t &last);
bool parseMarkerName(const char *name, uint64_t &first, uint64_t &last);
std::string submissionCsvName(const char *filename);
bool fingerprint(const std::string &path, size_t &length, uint32_t &checksum);

enum class CsvComparison { Equal, Different, ReadFailed };
CsvComparison compareCsv(const std::string &leftPath, const std::string &rightPath, size_t bytes);
} // namespace warhog::batch_files
