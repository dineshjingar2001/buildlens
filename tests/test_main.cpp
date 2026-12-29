#include "buildlens/analyzer.hpp"
#include "buildlens/compiler_report_parser.hpp"
#include "buildlens/critical_path.hpp"
#include "buildlens/diff.hpp"
#include "buildlens/include_graph.hpp"
#include "buildlens/ninja_log_parser.hpp"
#include "buildlens/reporter.hpp"
#include "buildlens/text_encoding.hpp"
#include "buildlens/time_trace_parser.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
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
    const auto html = buildlens::render_diff_html_report(diff);
    expect(html.find("buildlens Regression Diff") != std::string::npos, "Diff HTML missing heading");
    ++g_passed;
}

void test_compiler_report_parsers() {
    std::istringstream msvc_ss(
        "time(C:\\MSVC\\bin\\c1xx.dll)=0.842s < 100 - 942 > BB [src/engine.cpp]\n"
        "time(C:\\MSVC\\bin\\c2.dll)=1.410s < 942 - 2352 > BB [src/engine.cpp]\n");
    const auto msvc_res = buildlens::parse_compiler_report_stream(msvc_ss, "msvc.log");
    expect(msvc_res.phase_events.size() == 2, "Should parse 2 MSVC /Bt+ phase events");
    expect(msvc_res.target_entries.size() == 1, "Should aggregate 1 MSVC target file");
    expect(msvc_res.target_entries[0].output == "src/engine.cpp", "MSVC target file mismatch");
    expect(msvc_res.target_entries[0].duration_ms() == 2252, "MSVC combined target duration mismatch");

    std::istringstream gcc_ss(
        "Time variable                                   usr           sys          wall           GGC\n"
        " phase parsing                      :   1.42 ( 41%)   0.18 ( 35%)   1.60 ( 40%)   48210 kB ( 62%)\n"
        " template instantiation             :   0.85 ( 25%)   0.04 (  8%)   0.89 ( 22%)   21040 kB ( 27%)\n"
        " TOTAL                              :   3.45          0.51          3.96          77800 kB\n");
    const auto gcc_res = buildlens::parse_compiler_report_stream(gcc_ss, "gcc.log");
    expect(gcc_res.phase_events.size() == 2, "Should parse 2 GCC -ftime-report phases (skipping TOTAL)");
    expect(gcc_res.phase_events[0].detail == "GCC: phase parsing", "GCC phase 0 mismatch");
    expect(gcc_res.phase_events[0].duration_us == 1600000, "GCC wall time should be 1.60s");

    const auto report = buildlens::analyze_build(msvc_res.target_entries, gcc_res.phase_events, 1, 5, 0);
    expect(report.slowest_phases.size() == 2, "Analyzer should aggregate compiler phases");
    expect(report.slowest_phases[0].name == "GCC: phase parsing", "Slowest phase should be phase parsing");

    const auto text = buildlens::render_text_report(report);
    expect(text.find("Top Compiler Phases") != std::string::npos, "Text report missing compiler phases");
    const auto json = buildlens::render_json_report(report);
    expect(json.find("\"slowest_phases\"") != std::string::npos, "JSON report missing slowest_phases");
    ++g_passed;
}

void test_include_graph_analyzer() {
    namespace fs = std::filesystem;
    const fs::path tmp_dir = fs::temp_directory_path() / "buildlens_inc_test";
    fs::remove_all(tmp_dir);
    fs::create_directories(tmp_dir / "inc");
    fs::create_directories(tmp_dir / "src");

    {
        std::ofstream f(tmp_dir / "inc" / "common.hpp");
        f << "#pragma once\n#include <vector>\n#include <string>\n";
    }
    {
        std::ofstream f(tmp_dir / "inc" / "heavy.hpp");
        f << "#pragma once\n#include \"common.hpp\"\n#include <map>\n";
    }
    {
        std::ofstream f(tmp_dir / "src" / "a.cpp");
        f << "#include \"heavy.hpp\"\nint a() { return 1; }\n";
    }
    {
        std::ofstream f(tmp_dir / "src" / "b.cpp");
        f << "#include \"common.hpp\"\nint b() { return 2; }\n";
    }

    const std::string cc_json = R"([
      {"directory": ".", "command": "g++ -Iinc -c src/a.cpp", "file": "src/a.cpp"},
      {"directory": ".", "arguments": ["g++", "-I", "inc", "-c", "src/b.cpp"], "file": "src/b.cpp"}
    ])";

    const auto commands = buildlens::parse_compile_commands_json(cc_json, tmp_dir);
    expect(commands.size() == 2, "Should parse 2 compile_commands entries");
    expect(!commands[0].include_dirs.empty(), "Should extract -Iinc from command string");
    expect(!commands[1].include_dirs.empty(), "Should extract -I inc from arguments array");

    const auto report = buildlens::analyze_include_graph(commands, 10);
    expect(report.total_tus == 2, "Should report 2 TUs");
    expect(!report.highest_blast_radius.empty(), "Should have blast-radius headers");
    expect(report.highest_blast_radius[0].included_by_tus == 2, "common.hpp should be included by both TUs (100%)");
    expect(std::abs(report.highest_blast_radius[0].blast_radius_pct - 100.0) < 0.01, "Blast radius should be 100%");
    expect(!report.most_bloated_headers.empty(), "Should have bloated headers");
    expect(report.most_bloated_headers[0].header.find("heavy.hpp") != std::string::npos, "heavy.hpp should have most transitive includes");
    expect(report.most_bloated_headers[0].transitive_includes == 4, "heavy.hpp should transitively pull 4 headers");

    const auto text = buildlens::render_include_graph_text(report);
    expect(text.find("Include-Graph Fan-Out Report") != std::string::npos, "Text report header mismatch");
    const auto json = buildlens::render_include_graph_json(report);
    expect(json.find("\"highest_blast_radius\"") != std::string::npos, "JSON report missing highest_blast_radius");
    const auto html = buildlens::render_include_graph_html(report);
    expect(html.find("buildlens Include-Graph Fan-Out") != std::string::npos, "Include-graph HTML missing heading");

    fs::remove_all(tmp_dir);
    ++g_passed;
}

void test_serial_bottlenecks_and_chrome_trace() {
    std::vector<buildlens::BuildEntry> entries{
        {0, 1000, 1, "a.o", "h1"},       // alone [0, 500) -> 500ms
        {500, 2000, 2, "b.o", "h2"},     // overlaps a.o [500, 1000), alone [1000, 2000) -> 1000ms
        {2000, 3500, 3, "link", "h3"},   // alone [2000, 3500) -> 1500ms
    };

    const auto report = buildlens::analyze_build(entries, {}, 0, 5, 0);
    expect(report.total_serial_ms == 3000, "Total serial-only time should be 3000ms");
    expect(report.serial_bottlenecks.size() == 3, "Should identify 3 serial bottlenecks");
    expect(report.serial_bottlenecks[0].output == "link", "Top serial bottleneck should be link");
    expect(report.serial_bottlenecks[0].exclusive_ms == 1500, "link exclusive_ms should be 1500ms");

    const auto text = buildlens::render_text_report(report);
    expect(text.find("Top Serial Bottlenecks") != std::string::npos, "Text report missing serial bottlenecks");

    const auto trace_json = buildlens::render_chrome_trace_json(entries);
    expect(trace_json.find("\"traceEvents\"") != std::string::npos, "Chrome trace missing traceEvents");
    expect(trace_json.find("\"tid\":2") != std::string::npos, "Overlapping entry should pack into lane 2");
    expect(trace_json.find("\"name\":\"link\"") != std::string::npos, "Chrome trace missing link event");
    ++g_passed;
}

void test_github_annotations() {
    std::vector<buildlens::BuildEntry> before{{0, 1000, 1, "a.o", "h1"}};
    std::vector<buildlens::BuildEntry> after{{0, 2500, 1, "a.o", "h1"}};
    const auto report = buildlens::analyze_build(after, {{"Source", "heavy.hpp", 500000, "a.json"}}, 1, 5, 0);
    const auto gha = buildlens::render_github_annotations(report);
    expect(gha.find("::notice title=buildlens Summary::") != std::string::npos, "Missing GHA notice summary");
    expect(gha.find("::warning title=Slow Build Target::a.o") != std::string::npos, "Missing GHA slow target warning");
    expect(gha.find("::warning title=Expensive Header::heavy.hpp") != std::string::npos, "Missing GHA header warning");

    const auto diff = buildlens::diff_builds(before, after, 5, 0);
    const auto diff_gha = buildlens::render_diff_github_annotations(diff);
    expect(diff_gha.find("::notice title=buildlens Diff Summary::") != std::string::npos, "Missing GHA diff notice");
    expect(diff_gha.find("::warning title=Build Time Regression::a.o") != std::string::npos, "Missing GHA diff warning");
    ++g_passed;
}

void test_utf16_and_bom_decoding() {
    // UTF-8 BOM stripping
    const std::string utf8_bom = std::string("\xEF\xBB\xBF") + "hello";
    expect(buildlens::decode_text_bytes(utf8_bom) == "hello", "Should strip UTF-8 BOM");

    // UTF-16LE BOM (as produced by Windows PowerShell 2> redirection)
    const std::string ascii_line =
        " phase parsing                      :   1.42 ( 41%)   0.18 ( 35%)   1.60 ( 40%)   48210 kB ( 62%)\r\n";
    std::string utf16le;
    utf16le.push_back(static_cast<char>(0xFF));
    utf16le.push_back(static_cast<char>(0xFE));
    for (char c : ascii_line) {
        utf16le.push_back(c);
        utf16le.push_back('\0');
    }

    const auto decoded = buildlens::decode_text_bytes(utf16le);
    expect(decoded == ascii_line, "UTF-16LE decoding mismatch");

    std::istringstream ss(decoded);
    const auto parsed = buildlens::parse_compiler_report_stream(ss, "ps_gcc.log");
    expect(parsed.phase_events.size() == 1, "Should parse GCC phase from decoded UTF-16LE");
    expect(parsed.phase_events[0].duration_us == 1600000, "Decoded GCC wall time mismatch");
    ++g_passed;
}

void test_ninja_critical_path() {
    const std::string ninja =
        "build a.o: cxx a.cpp\n"
        "build b.o: cxx b.cpp | a.o\n"
        "build c.o: cxx c.cpp\n"
        "build app: link b.o c.o\n";
    const auto edges = buildlens::parse_build_ninja_edges(ninja);
    expect(edges.size() == 4, "Should parse 4 build.ninja nodes");

    std::vector<buildlens::BuildEntry> entries{
        {0, 1000, 1, "a.o", "h1"},
        {1000, 4000, 2, "b.o", "h2"},
        {0, 2000, 3, "c.o", "h3"},
        {4000, 5000, 4, "app", "h4"},
    };
    const auto cp = buildlens::compute_critical_path(edges, entries);
    expect(cp.critical_path_ms == 5000, "Critical path a.o(1s)->b.o(3s)->app(1s) should be 5000ms");
    expect(cp.chain.size() == 3, "Critical path chain should have 3 nodes");
    expect(cp.chain[0].output == "a.o" && cp.chain[1].output == "b.o" && cp.chain[2].output == "app",
           "Critical path node order mismatch");

    const auto text = buildlens::render_critical_path_text(cp);
    expect(text.find("Ninja Critical-Path Analysis") != std::string::npos, "Critical path text header mismatch");
    const auto json = buildlens::render_critical_path_json(cp);
    expect(json.find("\"critical_path_ms\": 5000") != std::string::npos, "Critical path JSON mismatch");
    const auto html = buildlens::render_critical_path_html(cp);
    expect(html.find("buildlens Ninja Critical-Path Analysis") != std::string::npos, "Critical path HTML missing heading");
    ++g_passed;
}

void test_path_filter() {
    buildlens::PathFilter f;
    f.include_patterns = {"src/", "include/"};
    f.exclude_patterns = {"third_party", "_deps"};

    expect(f.matches("src/renderer/vulkan.cpp.o"), "Should match src/");
    expect(f.matches("include/core.hpp"), "Should match include/");
    expect(!f.matches("third_party/nlohmann/json.hpp"), "Should exclude third_party");
    expect(!f.matches("src/third_party/foo.cpp.o"), "Exclude should override include");
    expect(!f.matches("tests/unit.cpp.o"), "Should not match unmatched path when include_patterns set");
    ++g_passed;
}

void test_csv_reports() {
    std::vector<buildlens::BuildEntry> before{{0, 1000, 1, "a.o", "h1"}};
    std::vector<buildlens::BuildEntry> after{{0, 2500, 1, "a.o", "h1"}};
    const auto report = buildlens::analyze_build(after, {{"Source", "a,b.hpp", 500000, "a.json"}}, 1, 5, 0);
    const auto csv = buildlens::render_csv_report(report);
    expect(csv.find("category,name,duration_ms,count\n") == 0, "CSV header mismatch");
    expect(csv.find("target,a.o,2500,1") != std::string::npos, "CSV missing target row");
    expect(csv.find("\"a,b.hpp\"") != std::string::npos, "CSV should quote commas per RFC 4180");

    const auto diff = buildlens::diff_builds(before, after, 5, 0);
    const auto diff_csv = buildlens::render_diff_csv_report(diff);
    expect(diff_csv.find("regression,a.o,1000,2500,1500,") != std::string::npos, "Diff CSV mismatch");

    buildlens::CriticalPathReport cp;
    cp.chain.push_back({"a.o", 2500, 2500});
    const auto cp_csv = buildlens::render_critical_path_csv(cp);
    expect(cp_csv.find("1,a.o,2500,2500") != std::string::npos, "Critical-path CSV mismatch");
    ++g_passed;
}

} // namespace

int main() {
    try {
        test_ninja_log_parser();
        test_time_trace_parser();
        test_analyzer_and_reporters();
        test_diff_builds();
        test_compiler_report_parsers();
        test_include_graph_analyzer();
        test_serial_bottlenecks_and_chrome_trace();
        test_github_annotations();
        test_utf16_and_bom_decoding();
        test_ninja_critical_path();
        test_path_filter();
        test_csv_reports();
        std::cout << "All " << g_passed << " test suites passed!\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "TEST FAILED: " << ex.what() << "\n";
        return 1;
    }
}
