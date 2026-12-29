#pragma once

#include "buildlens/types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace buildlens {

struct TargetDiff {
    std::string output;
    std::uint64_t before_ms = 0;
    std::uint64_t after_ms = 0;
    std::int64_t delta_ms = 0;
    double delta_pct = 0.0;
};

struct DiffReport {
    std::uint64_t before_wall_ms = 0;
    std::uint64_t after_wall_ms = 0;
    std::int64_t wall_delta_ms = 0;
    double wall_delta_pct = 0.0;

    std::uint64_t before_cpu_ms = 0;
    std::uint64_t after_cpu_ms = 0;
    std::int64_t cpu_delta_ms = 0;
    double cpu_delta_pct = 0.0;

    std::size_t common_targets = 0;
    std::size_t added_targets = 0;
    std::size_t removed_targets = 0;

    std::vector<TargetDiff> regressions;
    std::vector<TargetDiff> improvements;
};

/// Compares two sets of Ninja build entries and computes wall-clock, CPU,
/// and per-target regressions and improvements.
[[nodiscard]] DiffReport diff_builds(
    const std::vector<BuildEntry>& before_entries,
    const std::vector<BuildEntry>& after_entries,
    std::size_t top_n = 10,
    std::uint64_t threshold_ms = 0);

[[nodiscard]] std::string render_diff_text_report(const DiffReport& report);
[[nodiscard]] std::string render_diff_json_report(const DiffReport& report);
[[nodiscard]] std::string render_diff_csv_report(const DiffReport& report);
[[nodiscard]] std::string render_diff_html_report(const DiffReport& report);
[[nodiscard]] std::string render_diff_github_annotations(const DiffReport& report);

} // namespace buildlens
