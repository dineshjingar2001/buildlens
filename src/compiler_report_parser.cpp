#include "buildlens/compiler_report_parser.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>

namespace buildlens {
namespace {

std::string trim(std::string_view sv) {
    std::size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    std::size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

std::string basename_from_path(std::string_view path_str) {
    const std::size_t pos = path_str.find_last_of("/\\");
    if (pos == std::string_view::npos) {
        return std::string(path_str);
    }
    return std::string(path_str.substr(pos + 1));
}

bool try_parse_msvc_bt_line(
    std::string_view line,
    std::string_view source_label,
    std::unordered_map<std::string, std::uint64_t>& file_totals_ms,
    std::vector<TraceEvent>& phase_events) {
    // Example:
    // time(C:\Program Files\...\c1xx.dll)=0.842s < 12345 - 13187 > BB [C:\src\engine.cpp]
    const std::size_t time_pos = line.find("time(");
    if (time_pos == std::string_view::npos) {
        return false;
    }
    const std::size_t close_paren = line.find(")=", time_pos + 5);
    if (close_paren == std::string_view::npos) {
        return false;
    }
    const std::string_view tool_full = line.substr(time_pos + 5, close_paren - (time_pos + 5));
    const std::size_t sec_pos = line.find('s', close_paren + 2);
    if (sec_pos == std::string_view::npos) {
        return false;
    }

    double seconds = 0.0;
    try {
        seconds = std::stod(std::string(line.substr(close_paren + 2, sec_pos - (close_paren + 2))));
    } catch (...) {
        return false;
    }
    if (seconds <= 0.0) {
        return false;
    }

    const auto dur_us = static_cast<std::uint64_t>(std::llround(seconds * 1'000'000.0));
    const auto dur_ms = static_cast<std::uint64_t>(std::llround(seconds * 1'000.0));
    const std::string tool_name = basename_from_path(tool_full);

    std::string phase_label = "MSVC " + tool_name;
    if (tool_name == "c1xx.dll" || tool_name == "c1.dll") {
        phase_label = "MSVC Front-End (" + tool_name + ")";
    } else if (tool_name == "c2.dll") {
        phase_label = "MSVC Back-End (" + tool_name + ")";
    } else if (tool_name == "link.exe") {
        phase_label = "MSVC Linker (link.exe)";
    }

    TraceEvent ev;
    ev.name = "CompilerPhase";
    ev.detail = std::move(phase_label);
    ev.duration_us = dur_us;
    ev.source_file = std::string(source_label);
    phase_events.push_back(std::move(ev));

    const std::size_t open_bracket = line.find('[', sec_pos);
    const std::size_t close_bracket = line.find(']', open_bracket == std::string_view::npos ? sec_pos : open_bracket);
    if (open_bracket != std::string_view::npos && close_bracket != std::string_view::npos && close_bracket > open_bracket + 1) {
        const std::string file_path = trim(line.substr(open_bracket + 1, close_bracket - open_bracket - 1));
        if (!file_path.empty()) {
            file_totals_ms[file_path] += dur_ms;
        }
    }

    return true;
}

bool try_parse_gcc_time_report_line(
    std::string_view line,
    std::string_view source_label,
    std::vector<TraceEvent>& phase_events) {
    // Example:
    //  phase parsing                      :   1.42 ( 41%)   0.18 ( 35%)   1.60 ( 40%)   48210 kB ( 62%)
    const std::size_t colon = line.find(':');
    if (colon == std::string_view::npos || colon == 0) {
        return false;
    }

    const std::string phase_name = trim(line.substr(0, colon));
    if (phase_name.empty() || phase_name == "TOTAL" || phase_name == "Time variable") {
        return false;
    }
    // Avoid matching unrelated log lines (e.g. timestamps or URLs)
    if (phase_name.find("http") != std::string::npos || phase_name.find("time(") != std::string::npos) {
        return false;
    }

    const std::string_view rhs = line.substr(colon + 1);
    if (rhs.find('%') == std::string_view::npos) {
        return false;
    }

    // Extract floating-point seconds values before each "( XX%)" percentage token.
    // GCC format has 3 time columns: usr, sys, wall (followed by optional ggc memory in kB).
    std::vector<double> time_values;
    std::size_t pos = 0;
    while (pos < rhs.size() && time_values.size() < 3) {
        while (pos < rhs.size() && std::isspace(static_cast<unsigned char>(rhs[pos]))) {
            ++pos;
        }
        if (pos >= rhs.size()) {
            break;
        }
        if (rhs[pos] == '(') {
            const std::size_t close = rhs.find(')', pos);
            if (close == std::string_view::npos) {
                break;
            }
            pos = close + 1;
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(rhs[pos])) || rhs[pos] == '.') {
            const std::size_t num_start = pos;
            bool has_dot = false;
            while (pos < rhs.size() && (std::isdigit(static_cast<unsigned char>(rhs[pos])) || rhs[pos] == '.')) {
                if (rhs[pos] == '.') {
                    has_dot = true;
                }
                ++pos;
            }
            // GCC times always have a decimal point (e.g. 0.01, 1.60); memory values are integers followed by kB/M
            if (!has_dot) {
                break;
            }
            try {
                time_values.push_back(std::stod(std::string(rhs.substr(num_start, pos - num_start))));
            } catch (...) {
                break;
            }
        } else {
            break;
        }
    }

    if (time_values.empty()) {
        return false;
    }

    // Prefer wall-clock time (3rd column) when present, otherwise use the last parsed time value.
    const double wall_seconds = (time_values.size() >= 3) ? time_values[2] : time_values.back();
    if (wall_seconds <= 0.0) {
        return false;
    }

    TraceEvent ev;
    ev.name = "CompilerPhase";
    ev.detail = "GCC: " + phase_name;
    ev.duration_us = static_cast<std::uint64_t>(std::llround(wall_seconds * 1'000'000.0));
    ev.source_file = std::string(source_label);
    phase_events.push_back(std::move(ev));
    return true;
}

} // namespace

CompilerReportResult parse_compiler_report_stream(
    std::istream& input,
    std::string_view source_label) {
    CompilerReportResult result;
    std::unordered_map<std::string, std::uint64_t> msvc_file_totals_ms;

    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }
        if (try_parse_msvc_bt_line(line, source_label, msvc_file_totals_ms, result.phase_events)) {
            continue;
        }
        try_parse_gcc_time_report_line(line, source_label, result.phase_events);
    }

    std::uint64_t synthetic_offset_ms = 0;
    for (const auto& [file_path, dur_ms] : msvc_file_totals_ms) {
        BuildEntry entry;
        entry.start_ms = synthetic_offset_ms;
        entry.end_ms = synthetic_offset_ms + dur_ms;
        entry.output = file_path;
        synthetic_offset_ms += dur_ms;
        result.target_entries.push_back(std::move(entry));
    }

    return result;
}

CompilerReportResult parse_compiler_report_file(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file) {
        throw std::runtime_error("Failed to open compiler report file: " + path.string());
    }
    return parse_compiler_report_stream(file, path.filename().string());
}

} // namespace buildlens
