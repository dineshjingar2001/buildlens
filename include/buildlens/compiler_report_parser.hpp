#pragma once

#include "buildlens/types.hpp"

#include <filesystem>
#include <istream>
#include <vector>

namespace buildlens {

struct CompilerReportResult {
    std::vector<BuildEntry> target_entries;
    std::vector<TraceEvent> phase_events;
};

/// Parses MSVC /Bt+ timing output lines (e.g. `time(c1xx.dll)=0.842s ... [file.cpp]`)
/// and GCC -ftime-report phase breakdown tables from a text stream.
[[nodiscard]] CompilerReportResult parse_compiler_report_stream(
    std::istream& input,
    std::string_view source_label = "");

/// Reads and parses an MSVC /Bt+ or GCC -ftime-report log file from disk.
[[nodiscard]] CompilerReportResult parse_compiler_report_file(const std::filesystem::path& path);

} // namespace buildlens
