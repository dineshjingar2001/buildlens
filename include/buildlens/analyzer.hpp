#pragma once

#include "buildlens/types.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace buildlens {

/// Aggregates Ninja build entries and Clang time-trace events into
/// a ranked AnalysisReport.
[[nodiscard]] AnalysisReport analyze_build(
    const std::vector<BuildEntry>& ninja_entries,
    const std::vector<TraceEvent>& trace_events,
    std::size_t trace_file_count,
    std::size_t top_n = 10,
    std::uint64_t min_ms = 0);

} // namespace buildlens
