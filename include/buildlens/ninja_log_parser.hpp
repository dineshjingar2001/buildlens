#pragma once

#include "buildlens/types.hpp"

#include <filesystem>
#include <istream>
#include <vector>

namespace buildlens {

/// Parses Ninja .ninja_log content (v5/v6).
/// When an output target appears multiple times across incremental builds,
/// only the latest entry for each output path is kept.
[[nodiscard]] std::vector<BuildEntry> parse_ninja_log_stream(std::istream& input);

/// Reads and parses a .ninja_log file from disk.
/// Throws std::runtime_error if the file cannot be opened.
[[nodiscard]] std::vector<BuildEntry> parse_ninja_log_file(const std::filesystem::path& path);

} // namespace buildlens
