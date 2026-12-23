#include "buildlens/analyzer.hpp"

#include <algorithm>
#include <unordered_map>
#include <utility>

namespace buildlens {
namespace {

std::uint64_t compute_active_wall_time_ms(const std::vector<BuildEntry>& entries) {
    if (entries.empty()) {
        return 0;
    }

    std::vector<std::pair<std::uint64_t, std::uint64_t>> intervals;
    intervals.reserve(entries.size());
    for (const auto& e : entries) {
        if (e.end_ms > e.start_ms) {
            intervals.emplace_back(e.start_ms, e.end_ms);
        }
    }
    if (intervals.empty()) {
        return 0;
    }

    std::sort(intervals.begin(), intervals.end());

    std::uint64_t total_wall_ms = 0;
    std::uint64_t cur_start = intervals[0].first;
    std::uint64_t cur_end = intervals[0].second;

    for (std::size_t i = 1; i < intervals.size(); ++i) {
        if (intervals[i].first <= cur_end) {
            if (intervals[i].second > cur_end) {
                cur_end = intervals[i].second;
            }
        } else {
            total_wall_ms += (cur_end - cur_start);
            cur_start = intervals[i].first;
            cur_end = intervals[i].second;
        }
    }
    total_wall_ms += (cur_end - cur_start);
    return total_wall_ms;
}

std::vector<AggregatedStat> finalize_stats(
    const std::unordered_map<std::string, AggregatedStat>& map,
    std::size_t top_n,
    std::uint64_t min_us) {
    std::vector<AggregatedStat> stats;
    stats.reserve(map.size());
    for (const auto& [key, stat] : map) {
        if (stat.total_us >= min_us) {
            stats.push_back(stat);
        }
    }
    std::sort(stats.begin(), stats.end(), [](const AggregatedStat& a, const AggregatedStat& b) {
        if (a.total_us != b.total_us) {
            return a.total_us > b.total_us;
        }
        return a.name < b.name;
    });
    if (stats.size() > top_n) {
        stats.resize(top_n);
    }
    return stats;
}

} // namespace

AnalysisReport analyze_build(
    const std::vector<BuildEntry>& ninja_entries,
    const std::vector<TraceEvent>& trace_events,
    std::size_t trace_file_count,
    std::size_t top_n,
    std::uint64_t min_ms) {
    AnalysisReport report;
    report.total_targets = ninja_entries.size();
    report.trace_files_parsed = trace_file_count;

    std::uint64_t cpu_ms = 0;
    std::vector<BuildEntry> filtered_targets;
    filtered_targets.reserve(ninja_entries.size());

    for (const auto& entry : ninja_entries) {
        const auto dur = entry.duration_ms();
        cpu_ms += dur;
        if (dur >= min_ms) {
            filtered_targets.push_back(entry);
        }
    }

    report.cumulative_cpu_ms = cpu_ms;
    report.wall_time_ms = compute_active_wall_time_ms(ninja_entries);
    if (report.wall_time_ms > 0) {
        report.parallelism_ratio =
            static_cast<double>(report.cumulative_cpu_ms) / static_cast<double>(report.wall_time_ms);
    }

    std::sort(filtered_targets.begin(), filtered_targets.end(),
              [](const BuildEntry& a, const BuildEntry& b) {
                  if (a.duration_ms() != b.duration_ms()) {
                      return a.duration_ms() > b.duration_ms();
                  }
                  return a.output < b.output;
              });

    if (filtered_targets.size() > top_n) {
        filtered_targets.resize(top_n);
    }
    report.slowest_targets = std::move(filtered_targets);

    std::unordered_map<std::string, AggregatedStat> header_map;
    std::unordered_map<std::string, AggregatedStat> template_map;
    std::unordered_map<std::string, AggregatedStat> phase_map;

    for (const auto& ev : trace_events) {
        if (ev.detail.empty()) {
            continue;
        }
        if (ev.name == "Source") {
            auto& st = header_map[ev.detail];
            st.name = ev.detail;
            st.total_us += ev.duration_us;
            if (ev.duration_us > st.max_us) {
                st.max_us = ev.duration_us;
            }
            st.count += 1;
        } else if (ev.name == "InstantiateClass" || ev.name == "InstantiateFunction") {
            auto& st = template_map[ev.detail];
            st.name = ev.detail;
            st.total_us += ev.duration_us;
            if (ev.duration_us > st.max_us) {
                st.max_us = ev.duration_us;
            }
            st.count += 1;
        } else if (ev.name == "CompilerPhase") {
            auto& st = phase_map[ev.detail];
            st.name = ev.detail;
            st.total_us += ev.duration_us;
            if (ev.duration_us > st.max_us) {
                st.max_us = ev.duration_us;
            }
            st.count += 1;
        }
    }

    const std::uint64_t min_us = min_ms * 1000ULL;
    report.slowest_headers = finalize_stats(header_map, top_n, min_us);
    report.slowest_templates = finalize_stats(template_map, top_n, min_us);
    report.slowest_phases = finalize_stats(phase_map, top_n, min_us);

    return report;
}

} // namespace buildlens
