#include "buildlens/critical_path.hpp"
#include "buildlens/analyzer.hpp"
#include "buildlens/text_encoding.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <unordered_set>

namespace buildlens {
namespace {

std::vector<std::string> split_ninja_paths(std::string_view sv) {
    std::vector<std::string> out;
    std::string cur;
    for (std::size_t i = 0; i < sv.size(); ++i) {
        const char c = sv[i];
        if (c == '$' && i + 1 < sv.size()) {
            const char next = sv[i + 1];
            if (next == ' ' || next == ':' || next == '$') {
                cur.push_back(next);
                ++i;
                continue;
            }
        }
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!cur.empty()) {
                out.push_back(std::move(cur));
                cur.clear();
            }
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) {
        out.push_back(std::move(cur));
    }
    return out;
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

std::string make_bar(double value, double max_value, std::size_t width = 20) {
    if (max_value <= 0.0) {
        return std::string(width, ' ');
    }
    const double ratio = std::clamp(value / max_value, 0.0, 1.0);
    const auto filled = static_cast<std::size_t>(std::round(ratio * static_cast<double>(width)));
    return std::string(filled, '#') + std::string(width - filled, '.');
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

} // namespace

std::unordered_map<std::string, std::vector<std::string>>
parse_build_ninja_edges(std::string_view ninja_content) {
    std::unordered_map<std::string, std::vector<std::string>> deps_by_output;

    // Join Ninja line continuations ending with '$'
    std::vector<std::string> logical_lines;
    std::istringstream ss{std::string(ninja_content)};
    std::string raw;
    std::string current;
    bool continuing = false;
    while (std::getline(ss, raw)) {
        if (!raw.empty() && raw.back() == '\r') {
            raw.pop_back();
        }
        if (continuing) {
            std::size_t first_non_ws = 0;
            while (first_non_ws < raw.size() &&
                   std::isspace(static_cast<unsigned char>(raw[first_non_ws]))) {
                ++first_non_ws;
            }
            current.append(raw.substr(first_non_ws));
        } else {
            current = raw;
        }
        if (!current.empty() && current.back() == '$') {
            current.pop_back();
            continuing = true;
        } else {
            continuing = false;
            logical_lines.push_back(std::move(current));
            current.clear();
        }
    }
    if (!current.empty()) {
        logical_lines.push_back(std::move(current));
    }

    for (const auto& line : logical_lines) {
        if (line.rfind("build ", 0) != 0) {
            continue;
        }
        // Find unescaped ':' separating outputs from rule + inputs
        std::size_t colon = std::string::npos;
        for (std::size_t i = 6; i < line.size(); ++i) {
            if (line[i] == '$' && i + 1 < line.size()) {
                ++i;
                continue;
            }
            if (line[i] == ':') {
                colon = i;
                break;
            }
        }
        if (colon == std::string::npos) {
            continue;
        }

        const auto output_tokens = split_ninja_paths(std::string_view(line).substr(6, colon - 6));
        const auto rhs_tokens = split_ninja_paths(std::string_view(line).substr(colon + 1));
        if (output_tokens.empty() || rhs_tokens.empty()) {
            continue;
        }

        // rhs_tokens[0] is the rule name; remaining tokens (excluding '|' and '||') are dependencies
        std::vector<std::string> deps;
        for (std::size_t i = 1; i < rhs_tokens.size(); ++i) {
            if (rhs_tokens[i] == "|" || rhs_tokens[i] == "||") {
                continue;
            }
            deps.push_back(rhs_tokens[i]);
        }

        for (const auto& out_tok : output_tokens) {
            if (out_tok == "|") {
                continue;
            }
            auto& vec = deps_by_output[out_tok];
            vec.insert(vec.end(), deps.begin(), deps.end());
        }
    }

    return deps_by_output;
}

std::unordered_map<std::string, std::vector<std::string>>
parse_build_ninja_file(const std::filesystem::path& path) {
    return parse_build_ninja_edges(read_text_file_utf8(path));
}

CriticalPathReport compute_critical_path(
    const std::unordered_map<std::string, std::vector<std::string>>& deps_by_output,
    const std::vector<BuildEntry>& ninja_entries) {
    CriticalPathReport report;
    const auto summary = analyze_build(ninja_entries, {}, 0, 1, 0);
    report.wall_time_ms = summary.wall_time_ms;

    std::unordered_map<std::string, std::uint64_t> dur_by_output;
    dur_by_output.reserve(ninja_entries.size());
    for (const auto& e : ninja_entries) {
        dur_by_output[e.output] = e.duration_ms();
    }

    report.graph_nodes = deps_by_output.size();
    for (const auto& [_, deps] : deps_by_output) {
        report.graph_edges += deps.size();
    }

    // Memoized longest-path DP with cycle guard
    std::unordered_map<std::string, std::uint64_t> memo;
    std::unordered_map<std::string, std::string> best_pred;
    std::unordered_set<std::string> in_stack;

    auto solve = [&](auto&& self, const std::string& node) -> std::uint64_t {
        if (auto it = memo.find(node); it != memo.end()) {
            return it->second;
        }
        if (!in_stack.insert(node).second) {
            return 0; // cycle guard
        }

        const std::uint64_t own_ms = dur_by_output.count(node) ? dur_by_output[node] : 0;
        std::uint64_t best_dep_ms = 0;
        std::string best_dep;

        if (auto dit = deps_by_output.find(node); dit != deps_by_output.end()) {
            for (const auto& dep : dit->second) {
                const std::uint64_t cand = self(self, dep);
                if (cand > best_dep_ms) {
                    best_dep_ms = cand;
                    best_dep = dep;
                }
            }
        }

        in_stack.erase(node);
        const std::uint64_t total = own_ms + best_dep_ms;
        memo[node] = total;
        if (!best_dep.empty()) {
            best_pred[node] = std::move(best_dep);
        }
        return total;
    };

    std::string best_end;
    std::uint64_t best_total = 0;

    for (const auto& e : ninja_entries) {
        const std::uint64_t val = solve(solve, e.output);
        if (val > best_total) {
            best_total = val;
            best_end = e.output;
        }
    }
    for (const auto& [out_node, _] : deps_by_output) {
        const std::uint64_t val = solve(solve, out_node);
        if (val > best_total) {
            best_total = val;
            best_end = out_node;
        }
    }

    report.critical_path_ms = best_total;
    if (report.wall_time_ms > 0) {
        report.critical_path_pct =
            (static_cast<double>(report.critical_path_ms) / static_cast<double>(report.wall_time_ms)) * 100.0;
    }

    // Reconstruct path from leaf to final target (keeping nodes with nonzero duration)
    std::vector<std::string> rev_chain;
    std::unordered_set<std::string> seen;
    std::string cur = best_end;
    while (!cur.empty() && seen.insert(cur).second) {
        if (dur_by_output.count(cur) && dur_by_output[cur] > 0) {
            rev_chain.push_back(cur);
        }
        auto pit = best_pred.find(cur);
        if (pit == best_pred.end()) {
            break;
        }
        cur = pit->second;
    }
    std::reverse(rev_chain.begin(), rev_chain.end());

    std::uint64_t running = 0;
    for (const auto& node : rev_chain) {
        const std::uint64_t d = dur_by_output[node];
        running += d;
        report.chain.push_back({node, d, running});
    }

    return report;
}

std::string render_critical_path_text(const CriticalPathReport& report) {
    std::ostringstream oss;
    oss << "=== buildlens Ninja Critical-Path Analysis ===\n\n";
    oss << "Summary:\n";
    oss << "  DAG nodes / edges : " << report.graph_nodes << " / " << report.graph_edges << "\n";
    oss << "  Actual wall-clock : " << format_ms(report.wall_time_ms) << "\n";
    oss << "  Critical path     : " << format_ms(report.critical_path_ms)
        << " (" << std::fixed << std::setprecision(1) << report.critical_path_pct
        << "% of wall-clock — infinite-core floor)\n";

    if (!report.chain.empty()) {
        oss << "\nCritical Path Dependency Chain:\n";
        const auto max_ms = static_cast<double>(report.critical_path_ms);
        for (std::size_t i = 0; i < report.chain.size(); ++i) {
            const auto& n = report.chain[i];
            oss << "  " << std::setw(2) << (i + 1) << ". "
                << "[" << make_bar(static_cast<double>(n.duration_ms), max_ms) << "] "
                << std::setw(8) << format_ms(n.duration_ms)
                << " (cum " << std::setw(8) << format_ms(n.cumulative_ms) << ")  "
                << n.output << "\n";
        }
    }

    return oss.str();
}

std::string render_critical_path_json(const CriticalPathReport& report) {
    std::ostringstream oss;
    oss << "{\n";
    oss << "  \"summary\": {\n";
    oss << "    \"graph_nodes\": " << report.graph_nodes << ",\n";
    oss << "    \"graph_edges\": " << report.graph_edges << ",\n";
    oss << "    \"wall_time_ms\": " << report.wall_time_ms << ",\n";
    oss << "    \"critical_path_ms\": " << report.critical_path_ms << ",\n";
    oss << "    \"critical_path_pct\": " << std::fixed << std::setprecision(2) << report.critical_path_pct << "\n";
    oss << "  },\n";
    oss << "  \"chain\": [\n";
    for (std::size_t i = 0; i < report.chain.size(); ++i) {
        const auto& n = report.chain[i];
        oss << "    {\"output\": \"" << escape_json(n.output)
            << "\", \"duration_ms\": " << n.duration_ms
            << ", \"cumulative_ms\": " << n.cumulative_ms << "}"
            << (i + 1 < report.chain.size() ? "," : "") << "\n";
    }
    oss << "  ]\n";
    oss << "}\n";
    return oss.str();
}

} // namespace buildlens
