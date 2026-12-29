#include "buildlens/reporter.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace buildlens {
namespace {

std::string format_duration_ms(double ms) {
    std::ostringstream oss;
    if (ms >= 60000.0) {
        const auto total_sec = static_cast<std::uint64_t>(ms / 1000.0);
        const auto mins = total_sec / 60;
        const double rem_sec = (ms / 1000.0) - static_cast<double>(mins * 60);
        oss << mins << "m " << std::fixed << std::setprecision(1) << rem_sec << "s";
    } else if (ms >= 1000.0) {
        oss << std::fixed << std::setprecision(2) << (ms / 1000.0) << "s";
    } else {
        oss << std::fixed << std::setprecision(1) << ms << "ms";
    }
    return oss.str();
}

std::string make_bar(double value, double max_value, std::size_t width = 20) {
    if (max_value <= 0.0) {
        return std::string(width, ' ');
    }
    const double ratio = std::clamp(value / max_value, 0.0, 1.0);
    const auto filled = static_cast<std::size_t>(std::round(ratio * static_cast<double>(width)));
    return std::string(filled, '#') + std::string(width - filled, '.');
}

std::string truncate_left(const std::string& s, std::size_t max_len) {
    if (s.size() <= max_len) {
        return s;
    }
    if (max_len <= 3) {
        return s.substr(s.size() - max_len);
    }
    return "..." + s.substr(s.size() - (max_len - 3));
}

std::string escape_json(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::string escape_html(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::string escape_gha_data(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '%': out += "%25"; break;
            case '\r': out += "%0D"; break;
            case '\n': out += "%0A"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::string escape_csv(const std::string& s) {
    if (s.find_first_of(",\"\r\n") == std::string::npos) {
        return s;
    }
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') {
            out += "\"\"";
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
    return out;
}

} // namespace

std::string render_text_report(const AnalysisReport& report) {
    std::ostringstream oss;

    oss << "=== buildlens Build Bottleneck Report ===\n\n";
    oss << "Summary:\n";
    oss << "  Targets analyzed  : " << report.total_targets << "\n";
    oss << "  Wall-clock time   : " << format_duration_ms(static_cast<double>(report.wall_time_ms)) << "\n";
    oss << "  Cumulative CPU    : " << format_duration_ms(static_cast<double>(report.cumulative_cpu_ms)) << "\n";
    oss << "  Serial-only time  : " << format_duration_ms(static_cast<double>(report.total_serial_ms)) << "\n";
    oss << "  Avg parallelism   : " << std::fixed << std::setprecision(2) << report.parallelism_ratio << "x\n";
    oss << "  Time-trace files  : " << report.trace_files_parsed << "\n";

    if (!report.slowest_targets.empty()) {
        oss << "\nTop Slowest Build Targets:\n";
        const auto max_dur = static_cast<double>(report.slowest_targets.front().duration_ms());
        for (std::size_t i = 0; i < report.slowest_targets.size(); ++i) {
            const auto& t = report.slowest_targets[i];
            const auto dur = static_cast<double>(t.duration_ms());
            oss << "  " << std::setw(2) << (i + 1) << ". "
                << "[" << make_bar(dur, max_dur) << "] "
                << std::setw(9) << format_duration_ms(dur) << "  "
                << truncate_left(t.output, 52) << "\n";
        }
    }

    if (!report.serial_bottlenecks.empty()) {
        oss << "\nTop Serial Bottlenecks (Ran Alone / Core Starvation):\n";
        const auto max_ex = static_cast<double>(report.serial_bottlenecks.front().exclusive_ms);
        for (std::size_t i = 0; i < report.serial_bottlenecks.size(); ++i) {
            const auto& sb = report.serial_bottlenecks[i];
            const auto ex = static_cast<double>(sb.exclusive_ms);
            oss << "  " << std::setw(2) << (i + 1) << ". "
                << "[" << make_bar(ex, max_ex) << "] "
                << std::setw(9) << format_duration_ms(ex) << " alone  "
                << truncate_left(sb.output, 46) << "\n";
        }
    }

    if (!report.slowest_headers.empty()) {
        oss << "\nTop Most Expensive Headers (#include):\n";
        const double max_ms = static_cast<double>(report.slowest_headers.front().total_us) / 1000.0;
        for (std::size_t i = 0; i < report.slowest_headers.size(); ++i) {
            const auto& h = report.slowest_headers[i];
            const double total_ms = static_cast<double>(h.total_us) / 1000.0;
            oss << "  " << std::setw(2) << (i + 1) << ". "
                << "[" << make_bar(total_ms, max_ms) << "] "
                << std::setw(9) << format_duration_ms(total_ms)
                << " (" << h.count << "x)  "
                << truncate_left(h.name, 46) << "\n";
        }
    }

    if (!report.slowest_templates.empty()) {
        oss << "\nTop Most Expensive Template Instantiations:\n";
        const double max_ms = static_cast<double>(report.slowest_templates.front().total_us) / 1000.0;
        for (std::size_t i = 0; i < report.slowest_templates.size(); ++i) {
            const auto& tmpl = report.slowest_templates[i];
            const double total_ms = static_cast<double>(tmpl.total_us) / 1000.0;
            oss << "  " << std::setw(2) << (i + 1) << ". "
                << "[" << make_bar(total_ms, max_ms) << "] "
                << std::setw(9) << format_duration_ms(total_ms)
                << " (" << tmpl.count << "x)  "
                << truncate_left(tmpl.name, 46) << "\n";
        }
    }

    if (!report.slowest_phases.empty()) {
        oss << "\nTop Compiler Phases (GCC -ftime-report / MSVC /Bt+):\n";
        const double max_ms = static_cast<double>(report.slowest_phases.front().total_us) / 1000.0;
        for (std::size_t i = 0; i < report.slowest_phases.size(); ++i) {
            const auto& ph = report.slowest_phases[i];
            const double total_ms = static_cast<double>(ph.total_us) / 1000.0;
            oss << "  " << std::setw(2) << (i + 1) << ". "
                << "[" << make_bar(total_ms, max_ms) << "] "
                << std::setw(9) << format_duration_ms(total_ms)
                << " (" << ph.count << "x)  "
                << truncate_left(ph.name, 46) << "\n";
        }
    }

    return oss.str();
}

std::string render_json_report(const AnalysisReport& report) {
    std::ostringstream oss;
    oss << "{\n";
    oss << "  \"summary\": {\n";
    oss << "    \"total_targets\": " << report.total_targets << ",\n";
    oss << "    \"wall_time_ms\": " << report.wall_time_ms << ",\n";
    oss << "    \"cumulative_cpu_ms\": " << report.cumulative_cpu_ms << ",\n";
    oss << "    \"total_serial_ms\": " << report.total_serial_ms << ",\n";
    oss << "    \"parallelism_ratio\": " << std::fixed << std::setprecision(2) << report.parallelism_ratio << ",\n";
    oss << "    \"trace_files_parsed\": " << report.trace_files_parsed << "\n";
    oss << "  },\n";

    oss << "  \"slowest_targets\": [\n";
    for (std::size_t i = 0; i < report.slowest_targets.size(); ++i) {
        const auto& t = report.slowest_targets[i];
        oss << "    {\"output\": \"" << escape_json(t.output)
            << "\", \"duration_ms\": " << t.duration_ms() << "}"
            << (i + 1 < report.slowest_targets.size() ? "," : "") << "\n";
    }
    oss << "  ],\n";

    oss << "  \"serial_bottlenecks\": [\n";
    for (std::size_t i = 0; i < report.serial_bottlenecks.size(); ++i) {
        const auto& sb = report.serial_bottlenecks[i];
        oss << "    {\"output\": \"" << escape_json(sb.output)
            << "\", \"exclusive_ms\": " << sb.exclusive_ms
            << ", \"total_ms\": " << sb.total_ms << "}"
            << (i + 1 < report.serial_bottlenecks.size() ? "," : "") << "\n";
    }
    oss << "  ],\n";

    oss << "  \"slowest_headers\": [\n";
    for (std::size_t i = 0; i < report.slowest_headers.size(); ++i) {
        const auto& h = report.slowest_headers[i];
        oss << "    {\"header\": \"" << escape_json(h.name)
            << "\", \"total_ms\": " << std::fixed << std::setprecision(2)
            << (static_cast<double>(h.total_us) / 1000.0)
            << ", \"count\": " << h.count << "}"
            << (i + 1 < report.slowest_headers.size() ? "," : "") << "\n";
    }
    oss << "  ],\n";

    oss << "  \"slowest_templates\": [\n";
    for (std::size_t i = 0; i < report.slowest_templates.size(); ++i) {
        const auto& tmpl = report.slowest_templates[i];
        oss << "    {\"symbol\": \"" << escape_json(tmpl.name)
            << "\", \"total_ms\": " << std::fixed << std::setprecision(2)
            << (static_cast<double>(tmpl.total_us) / 1000.0)
            << ", \"count\": " << tmpl.count << "}"
            << (i + 1 < report.slowest_templates.size() ? "," : "") << "\n";
    }
    oss << "  ],\n";

    oss << "  \"slowest_phases\": [\n";
    for (std::size_t i = 0; i < report.slowest_phases.size(); ++i) {
        const auto& ph = report.slowest_phases[i];
        oss << "    {\"phase\": \"" << escape_json(ph.name)
            << "\", \"total_ms\": " << std::fixed << std::setprecision(2)
            << (static_cast<double>(ph.total_us) / 1000.0)
            << ", \"count\": " << ph.count << "}"
            << (i + 1 < report.slowest_phases.size() ? "," : "") << "\n";
    }
    oss << "  ]\n";
    oss << "}\n";
    return oss.str();
}

std::string render_csv_report(const AnalysisReport& report) {
    std::ostringstream oss;
    oss << "category,name,duration_ms,count\n";
    for (const auto& t : report.slowest_targets) {
        oss << "target," << escape_csv(t.output) << "," << t.duration_ms() << ",1\n";
    }
    for (const auto& sb : report.serial_bottlenecks) {
        oss << "serial_bottleneck," << escape_csv(sb.output) << "," << sb.exclusive_ms << ",1\n";
    }
    for (const auto& h : report.slowest_headers) {
        oss << "header," << escape_csv(h.name) << "," << std::fixed << std::setprecision(2)
            << (static_cast<double>(h.total_us) / 1000.0) << "," << h.count << "\n";
    }
    for (const auto& tmpl : report.slowest_templates) {
        oss << "template," << escape_csv(tmpl.name) << "," << std::fixed << std::setprecision(2)
            << (static_cast<double>(tmpl.total_us) / 1000.0) << "," << tmpl.count << "\n";
    }
    for (const auto& ph : report.slowest_phases) {
        oss << "phase," << escape_csv(ph.name) << "," << std::fixed << std::setprecision(2)
            << (static_cast<double>(ph.total_us) / 1000.0) << "," << ph.count << "\n";
    }
    return oss.str();
}

std::string render_html_report(const AnalysisReport& report) {
    std::ostringstream oss;
    oss << R"(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>buildlens Report</title>
<style>
  body { font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif; background: #0f172a; color: #e2e8f0; margin: 0; padding: 2rem; }
  .container { max-width: 960px; margin: 0 auto; }
  h1 { color: #38bdf8; margin-bottom: 0.5rem; }
  .cards { display: grid; grid-template-columns: repeat(auto-fit, minmax(180px, 1fr)); gap: 1rem; margin: 1.5rem 0; }
  .card { background: #1e293b; border-radius: 10px; padding: 1rem 1.25rem; border: 1px solid #334155; }
  .card .label { font-size: 0.85rem; color: #94a3b8; }
  .card .value { font-size: 1.5rem; font-weight: 700; margin-top: 0.25rem; color: #f8fafc; }
  section { background: #1e293b; border-radius: 10px; padding: 1.25rem; margin-top: 1.5rem; border: 1px solid #334155; }
  h2 { margin-top: 0; font-size: 1.15rem; color: #7dd3fc; }
  .row { display: grid; grid-template-columns: 1fr 180px 90px; gap: 0.75rem; align-items: center; padding: 0.45rem 0; border-bottom: 1px solid #334155; font-size: 0.9rem; }
  .row:last-child { border-bottom: none; }
  .name { font-family: ui-monospace, SFMono-Regular, Menlo, monospace; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .bar-bg { background: #0f172a; height: 10px; border-radius: 5px; overflow: hidden; }
  .bar-fill { background: linear-gradient(90deg, #38bdf8, #818cf8); height: 100%; border-radius: 5px; }
  .dur { text-align: right; font-family: ui-monospace, monospace; color: #cbd5e1; }
</style>
</head>
<body>
<div class="container">
  <h1>buildlens Report</h1>
  <div class="cards">
    <div class="card"><div class="label">Targets</div><div class="value">)"
        << report.total_targets << R"(</div></div>
    <div class="card"><div class="label">Wall-Clock Time</div><div class="value">)"
        << format_duration_ms(static_cast<double>(report.wall_time_ms)) << R"(</div></div>
    <div class="card"><div class="label">Cumulative CPU</div><div class="value">)"
        << format_duration_ms(static_cast<double>(report.cumulative_cpu_ms)) << R"(</div></div>
    <div class="card"><div class="label">Avg Parallelism</div><div class="value">)"
        << std::fixed << std::setprecision(2) << report.parallelism_ratio << R"(x</div></div>
  </div>
)";

    if (!report.slowest_targets.empty()) {
        oss << "  <section><h2>Top Slowest Targets</h2>\n";
        const double max_ms = static_cast<double>(report.slowest_targets.front().duration_ms());
        for (const auto& t : report.slowest_targets) {
            const double dur = static_cast<double>(t.duration_ms());
            const double pct = max_ms > 0.0 ? (dur / max_ms) * 100.0 : 0.0;
            oss << "    <div class=\"row\"><div class=\"name\" title=\"" << escape_html(t.output) << "\">"
                << escape_html(t.output) << "</div><div class=\"bar-bg\"><div class=\"bar-fill\" style=\"width:"
                << std::fixed << std::setprecision(1) << pct << "%\"></div></div><div class=\"dur\">"
                << format_duration_ms(dur) << "</div></div>\n";
        }
        oss << "  </section>\n";
    }

    if (!report.slowest_headers.empty()) {
        oss << "  <section><h2>Top Most Expensive Headers</h2>\n";
        const double max_ms = static_cast<double>(report.slowest_headers.front().total_us) / 1000.0;
        for (const auto& h : report.slowest_headers) {
            const double dur = static_cast<double>(h.total_us) / 1000.0;
            const double pct = max_ms > 0.0 ? (dur / max_ms) * 100.0 : 0.0;
            oss << "    <div class=\"row\"><div class=\"name\" title=\"" << escape_html(h.name) << "\">"
                << escape_html(h.name) << " (" << h.count << "x)</div><div class=\"bar-bg\"><div class=\"bar-fill\" style=\"width:"
                << std::fixed << std::setprecision(1) << pct << "%\"></div></div><div class=\"dur\">"
                << format_duration_ms(dur) << "</div></div>\n";
        }
        oss << "  </section>\n";
    }

    if (!report.slowest_templates.empty()) {
        oss << "  <section><h2>Top Template Instantiations</h2>\n";
        const double max_ms = static_cast<double>(report.slowest_templates.front().total_us) / 1000.0;
        for (const auto& tmpl : report.slowest_templates) {
            const double dur = static_cast<double>(tmpl.total_us) / 1000.0;
            const double pct = max_ms > 0.0 ? (dur / max_ms) * 100.0 : 0.0;
            oss << "    <div class=\"row\"><div class=\"name\" title=\"" << escape_html(tmpl.name) << "\">"
                << escape_html(tmpl.name) << " (" << tmpl.count << "x)</div><div class=\"bar-bg\"><div class=\"bar-fill\" style=\"width:"
                << std::fixed << std::setprecision(1) << pct << "%\"></div></div><div class=\"dur\">"
                << format_duration_ms(dur) << "</div></div>\n";
        }
        oss << "  </section>\n";
    }

    if (!report.slowest_phases.empty()) {
        oss << "  <section><h2>Top Compiler Phases (GCC / MSVC)</h2>\n";
        const double max_ms = static_cast<double>(report.slowest_phases.front().total_us) / 1000.0;
        for (const auto& ph : report.slowest_phases) {
            const double dur = static_cast<double>(ph.total_us) / 1000.0;
            const double pct = max_ms > 0.0 ? (dur / max_ms) * 100.0 : 0.0;
            oss << "    <div class=\"row\"><div class=\"name\" title=\"" << escape_html(ph.name) << "\">"
                << escape_html(ph.name) << " (" << ph.count << "x)</div><div class=\"bar-bg\"><div class=\"bar-fill\" style=\"width:"
                << std::fixed << std::setprecision(1) << pct << "%\"></div></div><div class=\"dur\">"
                << format_duration_ms(dur) << "</div></div>\n";
        }
        oss << "  </section>\n";
    }

    oss << "</div>\n</body>\n</html>\n";
    return oss.str();
}

std::string render_github_annotations(const AnalysisReport& report) {
    std::ostringstream oss;
    oss << "::notice title=buildlens Summary::Targets: " << report.total_targets
        << " | Wall-clock: " << format_duration_ms(static_cast<double>(report.wall_time_ms))
        << " | CPU: " << format_duration_ms(static_cast<double>(report.cumulative_cpu_ms))
        << " | Serial-only: " << format_duration_ms(static_cast<double>(report.total_serial_ms))
        << " | Parallelism: " << std::fixed << std::setprecision(2) << report.parallelism_ratio << "x\n";

    for (const auto& t : report.slowest_targets) {
        oss << "::warning title=Slow Build Target::"
            << escape_gha_data(t.output) << " took "
            << format_duration_ms(static_cast<double>(t.duration_ms())) << "\n";
    }

    for (const auto& sb : report.serial_bottlenecks) {
        oss << "::warning title=Serial Bottleneck::"
            << escape_gha_data(sb.output) << " ran alone for "
            << format_duration_ms(static_cast<double>(sb.exclusive_ms))
            << " (starving CPU cores)\n";
    }

    for (const auto& h : report.slowest_headers) {
        const double total_ms = static_cast<double>(h.total_us) / 1000.0;
        oss << "::warning title=Expensive Header::"
            << escape_gha_data(h.name) << " cost " << format_duration_ms(total_ms)
            << " across " << h.count << " includes\n";
    }

    return oss.str();
}

std::string render_chrome_trace_json(const std::vector<BuildEntry>& entries) {
    // Sort by start time and assign greedy worker lanes (tid = 1, 2, ...)
    std::vector<const BuildEntry*> sorted;
    sorted.reserve(entries.size());
    for (const auto& e : entries) {
        if (e.end_ms > e.start_ms) {
            sorted.push_back(&e);
        }
    }
    std::sort(sorted.begin(), sorted.end(), [](const BuildEntry* a, const BuildEntry* b) {
        if (a->start_ms != b->start_ms) {
            return a->start_ms < b->start_ms;
        }
        return a->end_ms < b->end_ms;
    });

    std::vector<std::uint64_t> lane_end_ms;
    std::ostringstream oss;
    oss << "{\"traceEvents\":[\n";

    for (std::size_t i = 0; i < sorted.size(); ++i) {
        const BuildEntry* e = sorted[i];
        std::size_t lane = lane_end_ms.size();
        for (std::size_t l = 0; l < lane_end_ms.size(); ++l) {
            if (lane_end_ms[l] <= e->start_ms) {
                lane = l;
                lane_end_ms[l] = e->end_ms;
                break;
            }
        }
        if (lane == lane_end_ms.size()) {
            lane_end_ms.push_back(e->end_ms);
        }

        const std::uint64_t ts_us = e->start_ms * 1000ULL;
        const std::uint64_t dur_us = e->duration_ms() * 1000ULL;
        oss << "  {\"name\":\"" << escape_json(e->output)
            << "\",\"cat\":\"build\",\"ph\":\"X\",\"pid\":1,\"tid\":" << (lane + 1)
            << ",\"ts\":" << ts_us << ",\"dur\":" << dur_us << "}"
            << (i + 1 < sorted.size() ? "," : "") << "\n";
    }

    oss << "]}\n";
    return oss.str();
}

} // namespace buildlens
