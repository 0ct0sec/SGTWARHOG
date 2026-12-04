#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace warhog::batch_files {
std::string csvName(uint64_t first, uint64_t last);
enum class CsvComparison { Equal, Different, ReadFailed };
CsvComparison compareExport(const std::string &path, const std::string &expected);
CsvComparison compareCsv(const std::string &leftPath, const std::string &rightPath, size_t bytes);
} // namespace warhog::batch_files
