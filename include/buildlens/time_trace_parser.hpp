#pragma once

#include "buildlens/types.hpp"

#include <filesystem>
#include <string_view>
#include <vector>

namespace buildlens {

/// Zero-dependency parser for Clang -ftime-trace JSON output.
/// Extracts duration events ("ph": "X") such as Source (#include),
/// InstantiateClass, InstantiateFunction, ParseClass, and OptModule.
[[nodiscard]] std::vector<TraceEvent> parse_time_trace_json(
    std::string_view json_content,
    std::string_view source_label = "");

/// Reads and parses a Clang -ftime-trace JSON file from disk.
[[nodiscard]] std::vector<TraceEvent> parse_time_trace_file(const std::filesystem::path& path);

} // namespace buildlens
