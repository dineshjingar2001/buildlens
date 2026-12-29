#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace buildlens {

struct BuildEntry {
    std::uint64_t start_ms = 0;
    std::uint64_t end_ms = 0;
    std::uint64_t mtime = 0;
    std::string output;
    std::string command_hash;

    [[nodiscard]] std::uint64_t duration_ms() const noexcept {
        return end_ms >= start_ms ? (end_ms - start_ms) : 0;
    }
};

struct TraceEvent {
    std::string name;
    std::string detail;
    std::uint64_t duration_us = 0;
    std::string source_file;
};

struct AggregatedStat {
    std::string name;
    std::uint64_t total_us = 0;
    std::uint64_t max_us = 0;
    std::size_t count = 0;
};

struct SerialBottleneck {
    std::string output;
    std::uint64_t exclusive_ms = 0;
    std::uint64_t total_ms = 0;
};

struct AnalysisReport {
    std::size_t total_targets = 0;
    std::uint64_t wall_time_ms = 0;
    std::uint64_t cumulative_cpu_ms = 0;
    std::uint64_t total_serial_ms = 0;
    double parallelism_ratio = 0.0;

    std::vector<BuildEntry> slowest_targets;
    std::vector<SerialBottleneck> serial_bottlenecks;
    std::vector<AggregatedStat> slowest_headers;
    std::vector<AggregatedStat> slowest_templates;
    std::vector<AggregatedStat> slowest_phases;

    std::size_t trace_files_parsed = 0;
};

enum class OutputFormat {
    Text,
    Json,
    GitHub,
    Csv
};

struct PathFilter {
    std::vector<std::string> include_patterns;
    std::vector<std::string> exclude_patterns;

    [[nodiscard]] bool empty() const noexcept {
        return include_patterns.empty() && exclude_patterns.empty();
    }

    [[nodiscard]] bool matches(std::string_view value) const noexcept {
        if (!include_patterns.empty()) {
            bool any_match = false;
            for (const auto& pat : include_patterns) {
                if (value.find(pat) != std::string_view::npos) {
                    any_match = true;
                    break;
                }
            }
            if (!any_match) {
                return false;
            }
        }
        for (const auto& pat : exclude_patterns) {
            if (value.find(pat) != std::string_view::npos) {
                return false;
            }
        }
        return true;
    }
};

struct CliOptions {
    std::filesystem::path input_path;
    std::size_t top_n = 10;
    std::uint64_t min_ms = 0;
    std::optional<std::uint64_t> fail_above_ms;
    OutputFormat format = OutputFormat::Text;
    std::filesystem::path html_output_path;
    std::filesystem::path chrome_trace_output_path;
    PathFilter filter;
};

} // namespace buildlens
