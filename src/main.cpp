#include "buildlens/analyzer.hpp"
#include "buildlens/ninja_log_parser.hpp"
#include "buildlens/reporter.hpp"
#include "buildlens/time_trace_parser.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kVersion = "0.1.0";

void print_usage() {
    std::cout
        << "buildlens " << kVersion << " - C++ Build-Time & Header Bottleneck Analyzer\n\n"
        << "Usage:\n"
        << "  buildlens <path> [options]\n\n"
        << "Arguments:\n"
        << "  <path>                Path to a .ninja_log file, Clang -ftime-trace .json file,\n"
        << "                        or a build directory containing them.\n\n"
        << "Options:\n"
        << "  --top <N>             Show top N bottlenecks (default: 10)\n"
        << "  --min-ms <N>          Ignore items faster than N milliseconds (default: 0)\n"
        << "  --format <text|json>  Output format to stdout (default: text)\n"
        << "  --html <file>         Write a standalone HTML report to <file>\n"
        << "  -v, --version         Print version and exit\n"
        << "  -h, --help            Print this help message\n";
}

bool is_ninja_log_name(const std::filesystem::path& p) {
    const auto name = p.filename().string();
    return name == ".ninja_log" || p.extension() == ".ninja_log";
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) {
        print_usage();
        return 1;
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
        } else if (arg == "--format" && i + 1 < argc) {
            const std::string_view fmt(argv[++i]);
            if (fmt == "json") {
                opts.format = buildlens::OutputFormat::Json;
            } else if (fmt == "text") {
                opts.format = buildlens::OutputFormat::Text;
            } else {
                std::cerr << "Error: unknown format '" << fmt << "'. Use 'text' or 'json'.\n";
                return 1;
            }
        } else if (arg == "--html" && i + 1 < argc) {
            opts.html_output_path = argv[++i];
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
            } else {
                // Default attempt: parse as Ninja log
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
                }
            }
        }

        const auto report = buildlens::analyze_build(
            ninja_entries, trace_events, trace_files, opts.top_n, opts.min_ms);

        if (opts.format == buildlens::OutputFormat::Json) {
            std::cout << buildlens::render_json_report(report);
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
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 1;
    }

    return 0;
}
