#pragma once

#include "warhog/observation.hpp"

#include <string>

namespace warhog {

enum class ExportOutcome : uint8_t { EmptyJournal, NoEligibleRows, UpToDate, Written, Failed };

std::string wigleHeader();
// Empty string means ineligible; no later fix/time is backfilled into a record.
std::string wigleRow(const Record&);
std::string diagnosticCsvHeader();
std::string diagnosticCsvRow(const Record&);

} // namespace warhog
