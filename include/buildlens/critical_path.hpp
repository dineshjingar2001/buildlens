#pragma once

#include "buildlens/types.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace buildlens {

struct CriticalPathNode {
    std::string output;
    std::uint64_t duration_ms = 0;
    std::uint64_t cumulative_ms = 0;
};

struct CriticalPathReport {
    std::size_t graph_nodes = 0;
    std::size_t graph_edges = 0;
    std::uint64_t wall_time_ms = 0;
    std::uint64_t critical_path_ms = 0;
    double critical_path_pct = 0.0;
    std::vector<CriticalPathNode> chain;
};

/// Parses `build <outputs>: <rule> <inputs...>` edges from a build.ninja file
/// into an adjacency map: output -> dependency inputs (explicit, implicit, order-only).
[[nodiscard]] std::unordered_map<std::string, std::vector<std::string>>
parse_build_ninja_edges(std::string_view ninja_content);

/// Reads and parses build.ninja from disk.
[[nodiscard]] std::unordered_map<std::string, std::vector<std::string>>
parse_build_ninja_file(const std::filesystem::path& path);

/// Computes the longest weighted dependency chain (theoretical infinite-core
/// build time floor) from build.ninja edges and .ninja_log target durations.
[[nodiscard]] CriticalPathReport compute_critical_path(
    const std::unordered_map<std::string, std::vector<std::string>>& deps_by_output,
    const std::vector<BuildEntry>& ninja_entries);

[[nodiscard]] std::string render_critical_path_text(const CriticalPathReport& report);
[[nodiscard]] std::string render_critical_path_json(const CriticalPathReport& report);
[[nodiscard]] std::string render_critical_path_csv(const CriticalPathReport& report);
[[nodiscard]] std::string render_critical_path_html(const CriticalPathReport& report);

} // namespace buildlens
