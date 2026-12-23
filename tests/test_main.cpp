#include "buildlens/analyzer.hpp"
#include "buildlens/diff.hpp"
#include "buildlens/ninja_log_parser.hpp"
#include "buildlens/reporter.hpp"
#include "buildlens/time_trace_parser.hpp"

#include <cmath>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

int g_passed = 0;

void expect(bool cond, const std::string& msg) {
    if (!cond) {
        throw std::runtime_error("Assertion failed: " + msg);
    }
}

void test_ninja_log_parser() {
    std::istringstream ss(
        "# ninja log v5\n"
        "0\t1200\t1700000001\tsrc/core.cpp.o\tabc123\n"
        "100\t3600\t1700000002\tsrc/engine.cpp.o\tdef456\n"
        "200\t1500\t1700000003\tsrc/core.cpp.o\tabc999\n");

    const auto entries = buildlens::parse_ninja_log_stream(ss);
    expect(entries.size() == 2, "Should deduplicate repeated targets");
    expect(entries[0].output == "src/core.cpp.o", "First output should be core.cpp.o");
    expect(entries[0].duration_ms() == 1300, "Latest entry for core.cpp.o should be 1300ms");
    expect(entries[1].output == "src/engine.cpp.o", "Second output should be engine.cpp.o");
    expect(entries[1].duration_ms() == 3500, "engine.cpp.o should be 3500ms");
    ++g_passed;
}

void test_time_trace_parser() {
    const std::string json = R"({
      "traceEvents": [
        {"pid":1,"tid":1,"ph":"X","ts":0,"dur":450000,"name":"Source","args":{"detail":"include/heavy_header.hpp"}},
        {"pid":1,"tid":1,"ph":"X","ts":500,"dur":120000,"name":"InstantiateClass","args":{"detail":"std::vector<Widget>"}},
        {"pid":1,"tid":1,"ph":"X","ts":900,"dur":250000,"name":"Source","args":{"detail":"include/heavy_header.hpp"}},
        {"pid":1,"tid":1,"ph":"M","ts":0,"name":"process_name","args":{"name":"clang"}}
      ]
    })";

    const auto events = buildlens::parse_time_trace_json(json, "engine.json");
    expect(events.size() == 3, "Should parse 3 duration ('X') events");
    expect(events[0].name == "Source", "Event 0 should be Source");
    expect(events[0].detail == "include/heavy_header.hpp", "Event 0 detail mismatch");
    expect(events[0].duration_us == 450000, "Event 0 duration mismatch");
    ++g_passed;
}

void test_analyzer_and_reporters() {
    std::vector<buildlens::BuildEntry> entries{
        {0, 2000, 1, "a.o", "h1"},
        {500, 4500, 2, "b.o", "h2"},
        {1000, 2500, 3, "c.o", "h3"},
    };
    std::vector<buildlens::TraceEvent> events{
        {"Source", "Eigen/Dense", 800000, "a.json"},
        {"Source", "Eigen/Dense", 400000, "b.json"},
        {"InstantiateFunction", "fmt::format<int>", 150000, "b.json"},
    };

    const auto report = buildlens::analyze_build(entries, events, 2, 5, 0);
    expect(report.total_targets == 3, "Total targets should be 3");
    expect(report.wall_time_ms == 4500, "Merged wall time should be 4500ms");
    expect(report.cumulative_cpu_ms == 7500, "Cumulative CPU should be 7500ms");
    expect(std::abs(report.parallelism_ratio - (7500.0 / 4500.0)) < 0.01, "Parallelism mismatch");
    expect(report.slowest_targets.front().output == "b.o", "Slowest target should be b.o");
    expect(report.slowest_headers.size() == 1, "Should aggregate 1 unique header");
    expect(report.slowest_headers[0].total_us == 1200000, "Header total_us should be 1.2s");
    expect(report.slowest_headers[0].count == 2, "Header count should be 2");
    expect(report.slowest_templates.size() == 1, "Should have 1 template stat");

    const auto text = buildlens::render_text_report(report);
    expect(text.find("b.o") != std::string::npos, "Text report should include b.o");
    expect(text.find("Eigen/Dense") != std::string::npos, "Text report should include Eigen/Dense");

    const auto json = buildlens::render_json_report(report);
    expect(json.find("\"wall_time_ms\": 4500") != std::string::npos, "JSON report mismatch");

    const auto html = buildlens::render_html_report(report);
    expect(html.find("<!DOCTYPE html>") != std::string::npos, "HTML report missing doctype");
    expect(html.find("Eigen/Dense") != std::string::npos, "HTML report missing header");
    ++g_passed;
}

void test_diff_builds() {
    std::vector<buildlens::BuildEntry> before{
        {0, 2000, 1, "a.o", "h1"},
        {0, 4000, 2, "b.o", "h2"},
        {0, 1000, 3, "removed.o", "h3"},
    };
    std::vector<buildlens::BuildEntry> after{
        {0, 3500, 1, "a.o", "h1"},
        {0, 3000, 2, "b.o", "h2"},
        {0, 1200, 4, "added.o", "h4"},
    };

    const auto diff = buildlens::diff_builds(before, after, 5, 0);
    expect(diff.common_targets == 2, "Should compare 2 common targets");
    expect(diff.added_targets == 1, "Should count 1 added target");
    expect(diff.removed_targets == 1, "Should count 1 removed target");
    expect(diff.regressions.size() == 1 && diff.regressions[0].output == "a.o", "a.o should regress");
    expect(diff.regressions[0].delta_ms == 1500, "a.o regression should be +1500ms");
    expect(diff.improvements.size() == 1 && diff.improvements[0].output == "b.o", "b.o should improve");
    expect(diff.improvements[0].delta_ms == -1000, "b.o improvement should be -1000ms");

    const auto text = buildlens::render_diff_text_report(diff);
    expect(text.find("Top Regressions") != std::string::npos, "Diff text missing regressions");
    expect(text.find("a.o") != std::string::npos, "Diff text missing a.o");

    const auto json = buildlens::render_diff_json_report(diff);
    expect(json.find("\"added_targets\": 1") != std::string::npos, "Diff JSON missing added_targets");
    ++g_passed;
}

} // namespace

int main() {
    try {
        test_ninja_log_parser();
        test_time_trace_parser();
        test_analyzer_and_reporters();
        test_diff_builds();
        std::cout << "All " << g_passed << " test suites passed!\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "TEST FAILED: " << ex.what() << "\n";
        return 1;
    }
}
