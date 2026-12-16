#pragma once

#include "warhog/observation.hpp"

#include <cstddef>
#include <string>

namespace warhog {

enum class ExportOutcome : uint8_t { EmptyJournal, NoEligibleRows, UpToDate, Written, Failed };

// A CSV on a card keeps the header it was written with, and its upload receipt is
// bound to those bytes. Age 0 is the header written today; each higher age is the
// one before it. An unknown age gives today's. The header names the board, and a card
// can move between boards, so each board also knows the other's.
inline constexpr size_t kWigleHeaders = 3;
std::string wigleHeader(size_t age = 0);
// Empty string means ineligible; no later fix/time is backfilled into a record.
std::string wigleRow(const Record&);
std::string diagnosticCsvHeader();
std::string diagnosticCsvRow(const Record&);

} // namespace warhog
