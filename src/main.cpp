#include "buildlens/analyzer.hpp"
#include "buildlens/compiler_report_parser.hpp"
#include "buildlens/critical_path.hpp"
#include "buildlens/diff.hpp"
#include "buildlens/include_graph.hpp"
#include "buildlens/ninja_log_parser.hpp"
#include "buildlens/reporter.hpp"
#include "buildlens/time_trace_parser.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kVersion = "0.9.0";

void print_usage() {
    std::cout
        << "buildlens " << kVersion << " - C++ Build-Time & Header Bottleneck Analyzer\n\n"
        << "Usage:\n"
        << "  buildlens <path> [options]\n"
        << "  buildlens diff <before> <after> [options]\n"
        << "  buildlens includes <compile_commands.json|dir> [options]\n"
        << "  buildlens critical-path <build_dir> [options]\n\n"
        << "Analyze Options:\n"
        << "  <path>                      Path to a .ninja_log, Clang -ftime-trace .json,\n"
        << "                              or a build directory containing them.\n"
        << "  --top <N>                   Show top N bottlenecks (default: 10)\n"
        << "  --min-ms <N>                Ignore items faster than N milliseconds (default: 0)\n"
        << "  --fail-above-ms <N>         Exit with code 2 if wall-clock build time exceeds N ms\n"
        << "  --filter <substr>           Only include targets/headers matching <substr> (repeatable)\n"
        << "  --exclude <substr>          Exclude targets/headers matching <substr> (repeatable)\n"
        << "  --format <text|json|csv|github> Output format to stdout (default: text)\n"
        << "  --html <file>               Write a standalone HTML report to <file>\n"
        << "  --chrome-trace <file>       Export Chrome/Perfetto timeline JSON to <file>\n\n"
        << "Diff Options:\n"
        << "  --top <N>                   Show top N regressions/improvements (default: 10)\n"
        << "  --threshold-ms <N>          Ignore target deltas smaller than N ms (default: 0)\n"
        << "  --filter <substr>           Only compare targets matching <substr> (repeatable)\n"
        << "  --exclude <substr>          Exclude targets matching <substr> (repeatable)\n"
        << "  --fail-on-regression <pct>  Exit with code 2 if wall-clock regresses > pct%\n"
        << "  --format <text|json|csv|github> Output format to stdout (default: text)\n"
        << "  --html <file>               Write a standalone HTML diff report to <file>\n\n"
        << "Includes Options:\n"
        << "  --top <N>                   Show top N headers by blast radius/bloat (default: 10)\n"
        << "  --filter <substr>           Only show headers matching <substr> (repeatable)\n"
        << "  --exclude <substr>          Exclude headers matching <substr> (repeatable)\n"
        << "  --format <text|json|csv>    Output format to stdout (default: text)\n"
        << "  --html <file>               Write a standalone HTML include-graph report to <file>\n\n"
        << "Critical-Path Options:\n"
        << "  --ninja <file>              Path to build.ninja (default: <build_dir>/build.ninja)\n"
        << "  --log <file>                Path to .ninja_log (default: <build_dir>/.ninja_log)\n"
        << "  --format <text|json|csv>    Output format to stdout (default: text)\n"
        << "  --html <file>               Write a standalone HTML critical-path report to <file>\n\n"
        << "General:\n"
        << "  -v, --version               Print version and exit\n"
        << "  -h, --help                  Print this help message\n";
}

bool is_ninja_log_name(const std::filesystem::path& p) {
    const auto name = p.filename().string();
    return name == ".ninja_log" || p.extension() == ".ninja_log";
}

std::vector<buildlens::BuildEntry> load_ninja_entries(const std::filesystem::path& p) {
    if (std::filesystem::is_regular_file(p)) {
        return buildlens::parse_ninja_log_file(p);
    }
    std::vector<buildlens::BuildEntry> entries;
    if (std::filesystem::is_directory(p)) {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(p)) {
            if (entry.is_regular_file() && is_ninja_log_name(entry.path())) {
                auto parsed = buildlens::parse_ninja_log_file(entry.path());
                entries.insert(entries.end(),
                               std::make_move_iterator(parsed.begin()),
                               std::make_move_iterator(parsed.end()));
            }
        }
    }
    return entries;
}

int run_diff_command(int argc, char* argv[]) {
    std::vector<std::filesystem::path> positional;
    std::size_t top_n = 10;
    std::uint64_t threshold_ms = 0;
    std::optional<double> fail_on_regression_pct;
    buildlens::OutputFormat format = buildlens::OutputFormat::Text;
    std::filesystem::path html_output_path;
    buildlens::PathFilter filter;

    for (int i = 2; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "-h" || arg == "--help") {
            print_usage();
            return 0;
        }
        if (arg == "--top" && i + 1 < argc) {
            top_n = static_cast<std::size_t>(std::stoull(argv[++i]));
        } else if (arg == "--threshold-ms" && i + 1 < argc) {
            threshold_ms = std::stoull(argv[++i]);
        } else if (arg == "--filter" && i + 1 < argc) {
            filter.include_patterns.emplace_back(argv[++i]);
        } else if (arg == "--exclude" && i + 1 < argc) {
            filter.exclude_patterns.emplace_back(argv[++i]);
        } else if (arg == "--fail-on-regression" && i + 1 < argc) {
            fail_on_regression_pct = std::stod(argv[++i]);
        } else if (arg == "--format" && i + 1 < argc) {
            const std::string_view fmt(argv[++i]);
            if (fmt == "json") {
                format = buildlens::OutputFormat::Json;
            } else if (fmt == "text") {
                format = buildlens::OutputFormat::Text;
            } else if (fmt == "csv") {
                format = buildlens::OutputFormat::Csv;
            } else if (fmt == "github") {
                format = buildlens::OutputFormat::GitHub;
            } else {
                std::cerr << "Error: unknown format '" << fmt << "'. Use 'text', 'json', 'csv', or 'github'.\n";
                return 1;
            }
        } else if (arg == "--html" && i + 1 < argc) {
            html_output_path = argv[++i];
        } else if (!arg.empty() && arg[0] != '-') {
            positional.emplace_back(arg);
        } else {
            std::cerr << "Error: unrecognized argument '" << arg << "'\n";
            return 1;
        }
    }

    if (positional.size() != 2) {
        std::cerr << "Error: 'diff' requires exactly two paths: <before> <after>\n";
        return 1;
    }

    for (const auto& p : positional) {
        if (!std::filesystem::exists(p)) {
            std::cerr << "Error: path does not exist: " << p << "\n";
            return 1;
        }
    }

    try {
        auto before_entries = load_ninja_entries(positional[0]);
        auto after_entries = load_ninja_entries(positional[1]);
        if (!filter.empty()) {
            auto prune = [&](std::vector<buildlens::BuildEntry>& vec) {
                vec.erase(std::remove_if(vec.begin(), vec.end(),
                                         [&](const buildlens::BuildEntry& e) { return !filter.matches(e.output); }),
                          vec.end());
            };
            prune(before_entries);
            prune(after_entries);
        }
        const auto report = buildlens::diff_builds(before_entries, after_entries, top_n, threshold_ms);

        if (format == buildlens::OutputFormat::Json) {
            std::cout << buildlens::render_diff_json_report(report);
        } else if (format == buildlens::OutputFormat::Csv) {
            std::cout << buildlens::render_diff_csv_report(report);
        } else if (format == buildlens::OutputFormat::GitHub) {
            std::cout << buildlens::render_diff_github_annotations(report);
        } else {
            std::cout << buildlens::render_diff_text_report(report);
        }

        if (!html_output_path.empty()) {
            std::ofstream out(html_output_path);
            if (!out) {
                std::cerr << "Error: failed to write HTML report to " << html_output_path << "\n";
                return 1;
            }
            out << buildlens::render_diff_html_report(report);
            std::cerr << "Wrote HTML diff report to " << html_output_path << "\n";
        }

        if (fail_on_regression_pct.has_value() && report.wall_delta_pct > *fail_on_regression_pct) {
            std::cerr << "Regression gate failed: wall-clock build time increased by "
                      << report.wall_delta_pct << "% (threshold: "
                      << *fail_on_regression_pct << "%)\n";
            return 2;
        }
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 1;
    }

    return 0;
}

int run_includes_command(int argc, char* argv[]) {
    std::filesystem::path input_path;
    std::size_t top_n = 10;
    buildlens::OutputFormat format = buildlens::OutputFormat::Text;
    std::filesystem::path html_output_path;
    buildlens::PathFilter filter;

    for (int i = 2; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "-h" || arg == "--help") {
            print_usage();
            return 0;
        }
        if (arg == "--top" && i + 1 < argc) {
            top_n = static_cast<std::size_t>(std::stoull(argv[++i]));
        } else if (arg == "--filter" && i + 1 < argc) {
            filter.include_patterns.emplace_back(argv[++i]);
        } else if (arg == "--exclude" && i + 1 < argc) {
            filter.exclude_patterns.emplace_back(argv[++i]);
        } else if (arg == "--format" && i + 1 < argc) {
            const std::string_view fmt(argv[++i]);
            if (fmt == "json") {
                format = buildlens::OutputFormat::Json;
            } else if (fmt == "text") {
                format = buildlens::OutputFormat::Text;
            } else if (fmt == "csv") {
                format = buildlens::OutputFormat::Csv;
            } else {
                std::cerr << "Error: unknown format '" << fmt << "'. Use 'text', 'json', or 'csv'.\n";
                return 1;
            }
        } else if (arg == "--html" && i + 1 < argc) {
            html_output_path = argv[++i];
        } else if (!arg.empty() && arg[0] != '-') {
            input_path = arg;
        } else {
            std::cerr << "Error: unrecognized argument '" << arg << "'\n";
            return 1;
        }
    }

    if (input_path.empty() || !std::filesystem::exists(input_path)) {
        std::cerr << "Error: path does not exist: " << input_path << "\n";
        return 1;
    }

    std::filesystem::path cc_path = input_path;
    if (std::filesystem::is_directory(input_path)) {
        cc_path = input_path / "compile_commands.json";
        if (!std::filesystem::exists(cc_path)) {
            std::cerr << "Error: compile_commands.json not found in directory: " << input_path << "\n";
            return 1;
        }
    }

    try {
        const auto commands = buildlens::parse_compile_commands_file(cc_path);
        const std::size_t scan_top = filter.empty() ? top_n : static_cast<std::size_t>(-1);
        auto report = buildlens::analyze_include_graph(commands, scan_top);
        if (!filter.empty()) {
            auto prune_headers = [&](std::vector<buildlens::HeaderFanOutStat>& vec) {
                vec.erase(std::remove_if(vec.begin(), vec.end(),
                                         [&](const buildlens::HeaderFanOutStat& h) { return !filter.matches(h.header); }),
                          vec.end());
                if (vec.size() > top_n) {
                    vec.resize(top_n);
                }
            };
            prune_headers(report.highest_blast_radius);
            prune_headers(report.most_bloated_headers);
        }
        if (format == buildlens::OutputFormat::Json) {
            std::cout << buildlens::render_include_graph_json(report);
        } else if (format == buildlens::OutputFormat::Csv) {
            std::cout << buildlens::render_include_graph_csv(report);
        } else {
            std::cout << buildlens::render_include_graph_text(report);
        }

        if (!html_output_path.empty()) {
            std::ofstream out(html_output_path);
            if (!out) {
                std::cerr << "Error: failed to write HTML report to " << html_output_path << "\n";
                return 1;
            }
            out << buildlens::render_include_graph_html(report);
            std::cerr << "Wrote HTML include-graph report to " << html_output_path << "\n";
        }
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 1;
    }

    return 0;
}

int run_critical_path_command(int argc, char* argv[]) {
    std::filesystem::path dir_path;
    std::filesystem::path ninja_file;
    std::filesystem::path log_file;
    buildlens::OutputFormat format = buildlens::OutputFormat::Text;
    std::filesystem::path html_output_path;

    for (int i = 2; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "-h" || arg == "--help") {
            print_usage();
            return 0;
        }
        if (arg == "--ninja" && i + 1 < argc) {
            ninja_file = argv[++i];
        } else if (arg == "--log" && i + 1 < argc) {
            log_file = argv[++i];
        } else if (arg == "--format" && i + 1 < argc) {
            const std::string_view fmt(argv[++i]);
            if (fmt == "json") {
                format = buildlens::OutputFormat::Json;
            } else if (fmt == "text") {
                format = buildlens::OutputFormat::Text;
            } else if (fmt == "csv") {
                format = buildlens::OutputFormat::Csv;
            } else {
                std::cerr << "Error: unknown format '" << fmt << "'. Use 'text', 'json', or 'csv'.\n";
                return 1;
            }
        } else if (arg == "--html" && i + 1 < argc) {
            html_output_path = argv[++i];
        } else if (!arg.empty() && arg[0] != '-') {
            dir_path = arg;
        } else {
            std::cerr << "Error: unrecognized argument '" << arg << "'\n";
            return 1;
        }
    }

    if (ninja_file.empty() && !dir_path.empty()) {
        ninja_file = dir_path / "build.ninja";
    }
    if (log_file.empty() && !dir_path.empty()) {
        log_file = dir_path / ".ninja_log";
    }

    if (ninja_file.empty() || !std::filesystem::exists(ninja_file)) {
        std::cerr << "Error: build.ninja not found: " << ninja_file << "\n";
        return 1;
    }
    if (log_file.empty() || !std::filesystem::exists(log_file)) {
        std::cerr << "Error: .ninja_log not found: " << log_file << "\n";
        return 1;
    }

    try {
        const auto edges = buildlens::parse_build_ninja_file(ninja_file);
        const auto entries = buildlens::parse_ninja_log_file(log_file);
        const auto report = buildlens::compute_critical_path(edges, entries);
        if (format == buildlens::OutputFormat::Json) {
            std::cout << buildlens::render_critical_path_json(report);
        } else if (format == buildlens::OutputFormat::Csv) {
            std::cout << buildlens::render_critical_path_csv(report);
        } else {
            std::cout << buildlens::render_critical_path_text(report);
        }

        if (!html_output_path.empty()) {
            std::ofstream out(html_output_path);
            if (!out) {
                std::cerr << "Error: failed to write HTML report to " << html_output_path << "\n";
                return 1;
            }
            out << buildlens::render_critical_path_html(report);
            std::cerr << "Wrote HTML critical-path report to " << html_output_path << "\n";
        }
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 1;
    }

    return 0;
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) {
        print_usage();
        return 1;
    }

    if (std::string_view(argv[1]) == "diff") {
        return run_diff_command(argc, argv);
    }
    if (std::string_view(argv[1]) == "includes") {
        return run_includes_command(argc, argv);
    }
    if (std::string_view(argv[1]) == "critical-path") {
        return run_critical_path_command(argc, argv);
    }

    buildlens::CliOptions opts;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "-h" || arg == "--help") {
            print_usage();
            return 0;
        }
        if (arg == "-v" || arg == "--version") {
            std::cout << "buildlens " << kVersion << "\n";
            return 0;
        }
        if (arg == "--top" && i + 1 < argc) {
            opts.top_n = static_cast<std::size_t>(std::stoull(argv[++i]));
        } else if (arg == "--min-ms" && i + 1 < argc) {
            opts.min_ms = std::stoull(argv[++i]);
        } else if (arg == "--fail-above-ms" && i + 1 < argc) {
            opts.fail_above_ms = std::stoull(argv[++i]);
        } else if (arg == "--filter" && i + 1 < argc) {
            opts.filter.include_patterns.emplace_back(argv[++i]);
        } else if (arg == "--exclude" && i + 1 < argc) {
            opts.filter.exclude_patterns.emplace_back(argv[++i]);
        } else if (arg == "--format" && i + 1 < argc) {
            const std::string_view fmt(argv[++i]);
            if (fmt == "json") {
                opts.format = buildlens::OutputFormat::Json;
            } else if (fmt == "text") {
                opts.format = buildlens::OutputFormat::Text;
            } else if (fmt == "csv") {
                opts.format = buildlens::OutputFormat::Csv;
            } else if (fmt == "github") {
                opts.format = buildlens::OutputFormat::GitHub;
            } else {
                std::cerr << "Error: unknown format '" << fmt << "'. Use 'text', 'json', 'csv', or 'github'.\n";
                return 1;
            }
        } else if (arg == "--html" && i + 1 < argc) {
            opts.html_output_path = argv[++i];
        } else if (arg == "--chrome-trace" && i + 1 < argc) {
            opts.chrome_trace_output_path = argv[++i];
        } else if (!arg.empty() && arg[0] != '-') {
            opts.input_path = arg;
        } else {
            std::cerr << "Error: unrecognized argument '" << arg << "'\n";
            return 1;
        }
    }

    if (opts.input_path.empty() || !std::filesystem::exists(opts.input_path)) {
        std::cerr << "Error: input path does not exist: " << opts.input_path << "\n";
        return 1;
    }

    try {
        std::vector<buildlens::BuildEntry> ninja_entries;
        std::vector<buildlens::TraceEvent> trace_events;
        std::size_t trace_files = 0;

        if (std::filesystem::is_regular_file(opts.input_path)) {
            if (is_ninja_log_name(opts.input_path)) {
                ninja_entries = buildlens::parse_ninja_log_file(opts.input_path);
            } else if (opts.input_path.extension() == ".json") {
                trace_events = buildlens::parse_time_trace_file(opts.input_path);
                trace_files = 1;
            } else if (opts.input_path.extension() == ".log" || opts.input_path.extension() == ".txt") {
                auto parsed = buildlens::parse_compiler_report_file(opts.input_path);
                ninja_entries = std::move(parsed.target_entries);
                trace_events = std::move(parsed.phase_events);
                if (!trace_events.empty()) {
                    trace_files = 1;
                }
            } else {
                ninja_entries = buildlens::parse_ninja_log_file(opts.input_path);
            }
        } else if (std::filesystem::is_directory(opts.input_path)) {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(opts.input_path)) {
                if (!entry.is_regular_file()) {
                    continue;
                }
                const auto& p = entry.path();
                if (is_ninja_log_name(p)) {
                    auto parsed = buildlens::parse_ninja_log_file(p);
                    ninja_entries.insert(ninja_entries.end(),
                                         std::make_move_iterator(parsed.begin()),
                                         std::make_move_iterator(parsed.end()));
                } else if (p.extension() == ".json" && p.filename() != "compile_commands.json") {
                    auto parsed = buildlens::parse_time_trace_file(p);
                    if (!parsed.empty()) {
                        ++trace_files;
                        trace_events.insert(trace_events.end(),
                                            std::make_move_iterator(parsed.begin()),
                                            std::make_move_iterator(parsed.end()));
                    }
                } else if (p.extension() == ".log" || p.extension() == ".txt") {
                    auto parsed = buildlens::parse_compiler_report_file(p);
                    if (!parsed.phase_events.empty() || !parsed.target_entries.empty()) {
                        ++trace_files;
                        ninja_entries.insert(ninja_entries.end(),
                                             std::make_move_iterator(parsed.target_entries.begin()),
                                             std::make_move_iterator(parsed.target_entries.end()));
                        trace_events.insert(trace_events.end(),
                                            std::make_move_iterator(parsed.phase_events.begin()),
                                            std::make_move_iterator(parsed.phase_events.end()));
                    }
                }
            }
        }

        if (!opts.filter.empty()) {
            ninja_entries.erase(
                std::remove_if(ninja_entries.begin(), ninja_entries.end(),
                               [&](const buildlens::BuildEntry& e) { return !opts.filter.matches(e.output); }),
                ninja_entries.end());
            trace_events.erase(
                std::remove_if(trace_events.begin(), trace_events.end(),
                               [&](const buildlens::TraceEvent& ev) { return !opts.filter.matches(ev.detail); }),
                trace_events.end());
        }

        const auto report = buildlens::analyze_build(
            ninja_entries, trace_events, trace_files, opts.top_n, opts.min_ms);

        if (opts.format == buildlens::OutputFormat::Json) {
            std::cout << buildlens::render_json_report(report);
        } else if (opts.format == buildlens::OutputFormat::Csv) {
            std::cout << buildlens::render_csv_report(report);
        } else if (opts.format == buildlens::OutputFormat::GitHub) {
            std::cout << buildlens::render_github_annotations(report);
        } else {
            std::cout << buildlens::render_text_report(report);
        }

        if (!opts.html_output_path.empty()) {
            std::ofstream out(opts.html_output_path);
            if (!out) {
                std::cerr << "Error: failed to write HTML report to " << opts.html_output_path << "\n";
                return 1;
            }
            out << buildlens::render_html_report(report);
            std::cerr << "Wrote HTML report to " << opts.html_output_path << "\n";
        }

        if (!opts.chrome_trace_output_path.empty()) {
            std::ofstream out(opts.chrome_trace_output_path);
            if (!out) {
                std::cerr << "Error: failed to write Chrome trace to " << opts.chrome_trace_output_path << "\n";
                return 1;
            }
            out << buildlens::render_chrome_trace_json(ninja_entries);
            std::cerr << "Wrote Chrome/Perfetto trace to " << opts.chrome_trace_output_path << "\n";
        }

        if (opts.fail_above_ms.has_value() && report.wall_time_ms > *opts.fail_above_ms) {
            std::cerr << "Budget gate failed: wall-clock build time " << report.wall_time_ms
                      << "ms exceeded limit of " << *opts.fail_above_ms << "ms\n";
            return 2;
        }
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 1;
    }

    return 0;
}
