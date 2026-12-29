#include "buildlens/diff.hpp"
#include "buildlens/analyzer.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <unordered_map>

namespace buildlens {
namespace {

double compute_delta_pct(std::uint64_t before_val, std::int64_t delta) noexcept {
    if (before_val == 0) {
        return delta > 0 ? 100.0 : 0.0;
    }
    return (static_cast<double>(delta) / static_cast<double>(before_val)) * 100.0;
}

std::string format_signed_ms(std::int64_t ms) {
    std::ostringstream oss;
    const char sign = ms >= 0 ? '+' : '-';
    const double abs_ms = std::abs(static_cast<double>(ms));
    oss << sign;
    if (abs_ms >= 1000.0) {
        oss << std::fixed << std::setprecision(2) << (abs_ms / 1000.0) << "s";
    } else {
        oss << std::fixed << std::setprecision(0) << abs_ms << "ms";
    }
    return oss.str();
}

std::string format_ms(std::uint64_t ms) {
    std::ostringstream oss;
    if (ms >= 1000) {
        oss << std::fixed << std::setprecision(2) << (static_cast<double>(ms) / 1000.0) << "s";
    } else {
        oss << ms << "ms";
    }
    return oss.str();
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

DiffReport diff_builds(
    const std::vector<BuildEntry>& before_entries,
    const std::vector<BuildEntry>& after_entries,
    std::size_t top_n,
    std::uint64_t threshold_ms) {
    const auto before_summary = analyze_build(before_entries, {}, 0, 1, 0);
    const auto after_summary = analyze_build(after_entries, {}, 0, 1, 0);

    DiffReport report;
    report.before_wall_ms = before_summary.wall_time_ms;
    report.after_wall_ms = after_summary.wall_time_ms;
    report.wall_delta_ms = static_cast<std::int64_t>(report.after_wall_ms) -
                           static_cast<std::int64_t>(report.before_wall_ms);
    report.wall_delta_pct = compute_delta_pct(report.before_wall_ms, report.wall_delta_ms);

    report.before_cpu_ms = before_summary.cumulative_cpu_ms;
    report.after_cpu_ms = after_summary.cumulative_cpu_ms;
    report.cpu_delta_ms = static_cast<std::int64_t>(report.after_cpu_ms) -
                          static_cast<std::int64_t>(report.before_cpu_ms);
    report.cpu_delta_pct = compute_delta_pct(report.before_cpu_ms, report.cpu_delta_ms);

    std::unordered_map<std::string, std::uint64_t> before_map;
    before_map.reserve(before_entries.size());
    for (const auto& e : before_entries) {
        before_map[e.output] = e.duration_ms();
    }

    std::unordered_map<std::string, std::uint64_t> after_map;
    after_map.reserve(after_entries.size());
    for (const auto& e : after_entries) {
        after_map[e.output] = e.duration_ms();
    }

    for (const auto& [output, after_dur] : after_map) {
        auto it = before_map.find(output);
        if (it == before_map.end()) {
            ++report.added_targets;
            continue;
        }
        ++report.common_targets;
        const std::uint64_t before_dur = it->second;
        const std::int64_t delta = static_cast<std::int64_t>(after_dur) -
                                   static_cast<std::int64_t>(before_dur);
        const auto abs_delta = static_cast<std::uint64_t>(delta >= 0 ? delta : -delta);
        if (abs_delta < threshold_ms || delta == 0) {
            continue;
        }

        TargetDiff td;
        td.output = output;
        td.before_ms = before_dur;
        td.after_ms = after_dur;
        td.delta_ms = delta;
        td.delta_pct = compute_delta_pct(before_dur, delta);

        if (delta > 0) {
            report.regressions.push_back(std::move(td));
        } else {
            report.improvements.push_back(std::move(td));
        }
    }

    for (const auto& [output, _] : before_map) {
        if (after_map.find(output) == after_map.end()) {
            ++report.removed_targets;
        }
    }

    std::sort(report.regressions.begin(), report.regressions.end(),
              [](const TargetDiff& a, const TargetDiff& b) {
                  if (a.delta_ms != b.delta_ms) {
                      return a.delta_ms > b.delta_ms;
                  }
                  return a.output < b.output;
              });
    if (report.regressions.size() > top_n) {
        report.regressions.resize(top_n);
    }

    std::sort(report.improvements.begin(), report.improvements.end(),
              [](const TargetDiff& a, const TargetDiff& b) {
                  if (a.delta_ms != b.delta_ms) {
                      return a.delta_ms < b.delta_ms;
                  }
                  return a.output < b.output;
              });
    if (report.improvements.size() > top_n) {
        report.improvements.resize(top_n);
    }

    return report;
}

std::string render_diff_text_report(const DiffReport& report) {
    std::ostringstream oss;
    oss << "=== buildlens Build Regression Diff ===\n\n";
    oss << "Summary:\n";
    oss << "  Wall-clock time : " << format_ms(report.before_wall_ms)
        << " -> " << format_ms(report.after_wall_ms)
        << " (" << format_signed_ms(report.wall_delta_ms) << ", "
        << std::showpos << std::fixed << std::setprecision(1) << report.wall_delta_pct << std::noshowpos << "%)\n";
    oss << "  Cumulative CPU  : " << format_ms(report.before_cpu_ms)
        << " -> " << format_ms(report.after_cpu_ms)
        << " (" << format_signed_ms(report.cpu_delta_ms) << ", "
        << std::showpos << std::fixed << std::setprecision(1) << report.cpu_delta_pct << std::noshowpos << "%)\n";
    oss << "  Targets         : " << report.common_targets << " compared, "
        << report.added_targets << " added, " << report.removed_targets << " removed\n";

    if (!report.regressions.empty()) {
        oss << "\nTop Regressions (Slower):\n";
        for (std::size_t i = 0; i < report.regressions.size(); ++i) {
            const auto& r = report.regressions[i];
            oss << "  " << std::setw(2) << (i + 1) << ". "
                << std::setw(9) << format_signed_ms(r.delta_ms)
                << " (" << std::showpos << std::fixed << std::setprecision(1) << r.delta_pct << std::noshowpos << "%)  "
                << format_ms(r.before_ms) << " -> " << format_ms(r.after_ms)
                << "  " << r.output << "\n";
        }
    }

    if (!report.improvements.empty()) {
        oss << "\nTop Improvements (Faster):\n";
        for (std::size_t i = 0; i < report.improvements.size(); ++i) {
            const auto& imp = report.improvements[i];
            oss << "  " << std::setw(2) << (i + 1) << ". "
                << std::setw(9) << format_signed_ms(imp.delta_ms)
                << " (" << std::showpos << std::fixed << std::setprecision(1) << imp.delta_pct << std::noshowpos << "%)  "
                << format_ms(imp.before_ms) << " -> " << format_ms(imp.after_ms)
                << "  " << imp.output << "\n";
        }
    }

    return oss.str();
}

std::string render_diff_json_report(const DiffReport& report) {
    std::ostringstream oss;
    oss << "{\n";
    oss << "  \"summary\": {\n";
    oss << "    \"before_wall_ms\": " << report.before_wall_ms << ",\n";
    oss << "    \"after_wall_ms\": " << report.after_wall_ms << ",\n";
    oss << "    \"wall_delta_ms\": " << report.wall_delta_ms << ",\n";
    oss << "    \"wall_delta_pct\": " << std::fixed << std::setprecision(2) << report.wall_delta_pct << ",\n";
    oss << "    \"before_cpu_ms\": " << report.before_cpu_ms << ",\n";
    oss << "    \"after_cpu_ms\": " << report.after_cpu_ms << ",\n";
    oss << "    \"cpu_delta_ms\": " << report.cpu_delta_ms << ",\n";
    oss << "    \"cpu_delta_pct\": " << std::fixed << std::setprecision(2) << report.cpu_delta_pct << ",\n";
    oss << "    \"common_targets\": " << report.common_targets << ",\n";
    oss << "    \"added_targets\": " << report.added_targets << ",\n";
    oss << "    \"removed_targets\": " << report.removed_targets << "\n";
    oss << "  },\n";

    oss << "  \"regressions\": [\n";
    for (std::size_t i = 0; i < report.regressions.size(); ++i) {
        const auto& r = report.regressions[i];
        oss << "    {\"output\": \"" << escape_json(r.output)
            << "\", \"before_ms\": " << r.before_ms
            << ", \"after_ms\": " << r.after_ms
            << ", \"delta_ms\": " << r.delta_ms
            << ", \"delta_pct\": " << std::fixed << std::setprecision(2) << r.delta_pct << "}"
            << (i + 1 < report.regressions.size() ? "," : "") << "\n";
    }
    oss << "  ],\n";

    oss << "  \"improvements\": [\n";
    for (std::size_t i = 0; i < report.improvements.size(); ++i) {
        const auto& imp = report.improvements[i];
        oss << "    {\"output\": \"" << escape_json(imp.output)
            << "\", \"before_ms\": " << imp.before_ms
            << ", \"after_ms\": " << imp.after_ms
            << ", \"delta_ms\": " << imp.delta_ms
            << ", \"delta_pct\": " << std::fixed << std::setprecision(2) << imp.delta_pct << "}"
            << (i + 1 < report.improvements.size() ? "," : "") << "\n";
    }
    oss << "  ]\n";
    oss << "}\n";
    return oss.str();
}

std::string render_diff_csv_report(const DiffReport& report) {
    std::ostringstream oss;
    oss << "kind,output,before_ms,after_ms,delta_ms,delta_pct\n";
    for (const auto& r : report.regressions) {
        oss << "regression," << escape_csv(r.output) << "," << r.before_ms << "," << r.after_ms
            << "," << r.delta_ms << "," << std::fixed << std::setprecision(2) << r.delta_pct << "\n";
    }
    for (const auto& imp : report.improvements) {
        oss << "improvement," << escape_csv(imp.output) << "," << imp.before_ms << "," << imp.after_ms
            << "," << imp.delta_ms << "," << std::fixed << std::setprecision(2) << imp.delta_pct << "\n";
    }
    return oss.str();
}

std::string render_diff_html_report(const DiffReport& report) {
    std::ostringstream oss;
    const char* wall_cls = report.wall_delta_ms > 0 ? "neg" : "pos";
    const char* cpu_cls = report.cpu_delta_ms > 0 ? "neg" : "pos";

    oss << R"(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>buildlens Diff Report</title>
<style>
  body { font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif; background: #0f172a; color: #e2e8f0; margin: 0; padding: 2rem; }
  .container { max-width: 960px; margin: 0 auto; }
  h1 { color: #38bdf8; margin-bottom: 0.5rem; }
  .cards { display: grid; grid-template-columns: repeat(auto-fit, minmax(210px, 1fr)); gap: 1rem; margin: 1.5rem 0; }
  .card { background: #1e293b; border-radius: 10px; padding: 1rem 1.25rem; border: 1px solid #334155; }
  .card .label { font-size: 0.85rem; color: #94a3b8; }
  .card .value { font-size: 1.35rem; font-weight: 700; margin-top: 0.25rem; color: #f8fafc; }
  .neg { color: #f87171 !important; }
  .pos { color: #4ade80 !important; }
  section { background: #1e293b; border-radius: 10px; padding: 1.25rem; margin-top: 1.5rem; border: 1px solid #334155; }
  h2 { margin-top: 0; font-size: 1.15rem; color: #7dd3fc; }
  .row { display: grid; grid-template-columns: 1fr 160px 150px; gap: 0.75rem; align-items: center; padding: 0.45rem 0; border-bottom: 1px solid #334155; font-size: 0.9rem; }
  .row:last-child { border-bottom: none; }
  .name { font-family: ui-monospace, SFMono-Regular, Menlo, monospace; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .bar-bg { background: #0f172a; height: 10px; border-radius: 5px; overflow: hidden; }
  .bar-reg { background: linear-gradient(90deg, #f87171, #ef4444); height: 100%; border-radius: 5px; }
  .bar-imp { background: linear-gradient(90deg, #4ade80, #22c55e); height: 100%; border-radius: 5px; }
  .dur { text-align: right; font-family: ui-monospace, monospace; color: #cbd5e1; }
</style>
</head>
<body>
<div class="container">
  <h1>buildlens Regression Diff</h1>
  <div class="cards">
    <div class="card"><div class="label">Wall-Clock Delta</div><div class="value )" << wall_cls << R"(">)"
        << format_signed_ms(report.wall_delta_ms) << " (" << std::showpos << std::fixed << std::setprecision(1)
        << report.wall_delta_pct << std::noshowpos << R"(%)</div></div>
    <div class="card"><div class="label">Cumulative CPU Delta</div><div class="value )" << cpu_cls << R"(">)"
        << format_signed_ms(report.cpu_delta_ms) << " (" << std::showpos << std::fixed << std::setprecision(1)
        << report.cpu_delta_pct << std::noshowpos << R"(%)</div></div>
    <div class="card"><div class="label">Targets Compared</div><div class="value">)"
        << report.common_targets << " (+" << report.added_targets << " / -" << report.removed_targets << R"()</div></div>
  </div>
)";

    if (!report.regressions.empty()) {
        oss << "  <section><h2>Top Regressions (Slower)</h2>\n";
        const double max_delta = static_cast<double>(report.regressions.front().delta_ms);
        for (const auto& r : report.regressions) {
            const double pct = max_delta > 0.0 ? (static_cast<double>(r.delta_ms) / max_delta) * 100.0 : 0.0;
            oss << "    <div class=\"row\"><div class=\"name\" title=\"" << escape_html(r.output) << "\">"
                << escape_html(r.output) << "</div><div class=\"bar-bg\"><div class=\"bar-reg\" style=\"width:"
                << std::fixed << std::setprecision(1) << pct << "%\"></div></div><div class=\"dur neg\">"
                << format_signed_ms(r.delta_ms) << " (" << std::showpos << std::fixed << std::setprecision(1)
                << r.delta_pct << std::noshowpos << "%)</div></div>\n";
        }
        oss << "  </section>\n";
    }

    if (!report.improvements.empty()) {
        oss << "  <section><h2>Top Improvements (Faster)</h2>\n";
        const double max_delta = std::abs(static_cast<double>(report.improvements.front().delta_ms));
        for (const auto& imp : report.improvements) {
            const double pct = max_delta > 0.0 ? (std::abs(static_cast<double>(imp.delta_ms)) / max_delta) * 100.0 : 0.0;
            oss << "    <div class=\"row\"><div class=\"name\" title=\"" << escape_html(imp.output) << "\">"
                << escape_html(imp.output) << "</div><div class=\"bar-bg\"><div class=\"bar-imp\" style=\"width:"
                << std::fixed << std::setprecision(1) << pct << "%\"></div></div><div class=\"dur pos\">"
                << format_signed_ms(imp.delta_ms) << " (" << std::showpos << std::fixed << std::setprecision(1)
                << imp.delta_pct << std::noshowpos << "%)</div></div>\n";
        }
        oss << "  </section>\n";
    }

    oss << "</div>\n</body>\n</html>\n";
    return oss.str();
}

std::string render_diff_github_annotations(const DiffReport& report) {
    std::ostringstream oss;
    oss << "::notice title=buildlens Diff Summary::Wall-clock "
        << format_ms(report.before_wall_ms) << " -> " << format_ms(report.after_wall_ms)
        << " (" << format_signed_ms(report.wall_delta_ms) << ", "
        << std::showpos << std::fixed << std::setprecision(1) << report.wall_delta_pct << std::noshowpos << "%25)"
        << " | CPU " << format_signed_ms(report.cpu_delta_ms) << "\n";

    for (const auto& r : report.regressions) {
        oss << "::warning title=Build Time Regression::"
            << escape_gha_data(r.output) << " slowed by "
            << format_signed_ms(r.delta_ms) << " ("
            << std::showpos << std::fixed << std::setprecision(1) << r.delta_pct << std::noshowpos << "%25): "
            << format_ms(r.before_ms) << " -> " << format_ms(r.after_ms) << "\n";
    }

    return oss.str();
}

} // namespace buildlens
