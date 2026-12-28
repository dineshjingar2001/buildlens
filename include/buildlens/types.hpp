#pragma once

#include <cstdint>
#include <filesystem>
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
    GitHub
};

struct CliOptions {
    std::filesystem::path input_path;
    std::size_t top_n = 10;
    std::uint64_t min_ms = 0;
    OutputFormat format = OutputFormat::Text;
    std::filesystem::path html_output_path;
    std::filesystem::path chrome_trace_output_path;
};

} // namespace buildlens
