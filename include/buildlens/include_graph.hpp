#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace buildlens {

struct CompileCommand {
    std::filesystem::path directory;
    std::filesystem::path file;
    std::vector<std::filesystem::path> include_dirs;
};

struct HeaderFanOutStat {
    std::string header;
    std::size_t included_by_tus = 0;
    double blast_radius_pct = 0.0;
    std::size_t direct_includes = 0;
    std::size_t transitive_includes = 0;
};

struct IncludeGraphReport {
    std::size_t total_tus = 0;
    std::size_t unique_headers = 0;
    std::size_t total_include_edges = 0;

    std::vector<HeaderFanOutStat> highest_blast_radius;
    std::vector<HeaderFanOutStat> most_bloated_headers;
};

/// Parses a compile_commands.json payload into CompileCommand records,
/// extracting -I / -isystem / /I include directories.
[[nodiscard]] std::vector<CompileCommand> parse_compile_commands_json(
    std::string_view json_content,
    const std::filesystem::path& base_dir = {});

/// Reads and parses compile_commands.json from disk.
[[nodiscard]] std::vector<CompileCommand> parse_compile_commands_file(
    const std::filesystem::path& path);

/// Scans translation units and recursively resolves #include directives to compute
/// header fan-out, transitive include bloat, and rebuild blast-radius metrics.
[[nodiscard]] IncludeGraphReport analyze_include_graph(
    const std::vector<CompileCommand>& commands,
    std::size_t top_n = 10);

[[nodiscard]] std::string render_include_graph_text(const IncludeGraphReport& report);
[[nodiscard]] std::string render_include_graph_json(const IncludeGraphReport& report);
[[nodiscard]] std::string render_include_graph_csv(const IncludeGraphReport& report);
[[nodiscard]] std::string render_include_graph_html(const IncludeGraphReport& report);

} // namespace buildlens
