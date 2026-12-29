#include "buildlens/include_graph.hpp"
#include "buildlens/text_encoding.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace buildlens {
namespace {

void skip_ws(std::string_view s, std::size_t& pos) noexcept {
    while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) {
        ++pos;
    }
}

bool parse_json_string(std::string_view s, std::size_t& pos, std::string& out) {
    skip_ws(s, pos);
    if (pos >= s.size() || s[pos] != '"') {
        return false;
    }
    ++pos;
    out.clear();
    while (pos < s.size()) {
        const char c = s[pos++];
        if (c == '"') {
            return true;
        }
        if (c == '\\' && pos < s.size()) {
            const char esc = s[pos++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                default: out.push_back(esc); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

void skip_json_value(std::string_view s, std::size_t& pos) {
    skip_ws(s, pos);
    if (pos >= s.size()) {
        return;
    }
    const char c = s[pos];
    if (c == '"') {
        std::string dummy;
        parse_json_string(s, pos, dummy);
    } else if (c == '{' || c == '[') {
        const char open = c;
        const char close = (c == '{') ? '}' : ']';
        int depth = 0;
        bool in_string = false;
        while (pos < s.size()) {
            const char ch = s[pos++];
            if (in_string) {
                if (ch == '\\' && pos < s.size()) {
                    ++pos;
                } else if (ch == '"') {
                    in_string = false;
                }
            } else {
                if (ch == '"') {
                    in_string = true;
                } else if (ch == open) {
                    ++depth;
                } else if (ch == close) {
                    --depth;
                    if (depth == 0) {
                        return;
                    }
                }
            }
        }
    } else {
        while (pos < s.size() && s[pos] != ',' && s[pos] != '}' && s[pos] != ']' &&
               !std::isspace(static_cast<unsigned char>(s[pos]))) {
            ++pos;
        }
    }
}

std::vector<std::string> tokenize_command_line(std::string_view cmd) {
    std::vector<std::string> tokens;
    std::string cur;
    bool in_quotes = false;
    char quote_char = '\0';

    for (std::size_t i = 0; i < cmd.size(); ++i) {
        const char c = cmd[i];
        if (in_quotes) {
            if (c == quote_char) {
                in_quotes = false;
            } else if (c == '\\' && i + 1 < cmd.size() && cmd[i + 1] == quote_char) {
                cur.push_back(cmd[++i]);
            } else {
                cur.push_back(c);
            }
        } else {
            if (c == '"' || c == '\'') {
                in_quotes = true;
                quote_char = c;
            } else if (std::isspace(static_cast<unsigned char>(c))) {
                if (!cur.empty()) {
                    tokens.push_back(std::move(cur));
                    cur.clear();
                }
            } else {
                cur.push_back(c);
            }
        }
    }
    if (!cur.empty()) {
        tokens.push_back(std::move(cur));
    }
    return tokens;
}

std::filesystem::path resolve_path(
    const std::filesystem::path& candidate,
    const std::filesystem::path& base) {
    if (candidate.is_absolute() || base.empty()) {
        return candidate.lexically_normal();
    }
    return (base / candidate).lexically_normal();
}

void extract_include_dirs(
    const std::vector<std::string>& args,
    const std::filesystem::path& dir_base,
    std::vector<std::filesystem::path>& out) {
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if ((arg == "-I" || arg == "-isystem" || arg == "/I") && i + 1 < args.size()) {
            out.push_back(resolve_path(args[++i], dir_base));
        } else if (arg.size() > 2 && (arg.rfind("-I", 0) == 0 || arg.rfind("/I", 0) == 0)) {
            out.push_back(resolve_path(arg.substr(2), dir_base));
        } else if (arg.size() > 8 && arg.rfind("-isystem", 0) == 0) {
            out.push_back(resolve_path(arg.substr(8), dir_base));
        }
    }
}

struct ParsedIncludeDirective {
    std::string target;
    bool is_angled = false;
};

std::vector<ParsedIncludeDirective> scan_includes_in_file(const std::filesystem::path& path) {
    std::vector<ParsedIncludeDirective> includes;
    std::ifstream file(path);
    if (!file) {
        return includes;
    }
    std::string line;
    while (std::getline(file, line)) {
        std::size_t pos = 0;
        while (pos < line.size() && std::isspace(static_cast<unsigned char>(line[pos]))) {
            ++pos;
        }
        if (pos >= line.size() || line[pos] != '#') {
            continue;
        }
        ++pos;
        while (pos < line.size() && std::isspace(static_cast<unsigned char>(line[pos]))) {
            ++pos;
        }
        if (line.compare(pos, 7, "include") != 0) {
            continue;
        }
        pos += 7;
        while (pos < line.size() && std::isspace(static_cast<unsigned char>(line[pos]))) {
            ++pos;
        }
        if (pos >= line.size()) {
            continue;
        }
        if (line[pos] == '"' || line[pos] == '<') {
            const bool angled = (line[pos] == '<');
            const char close_ch = angled ? '>' : '"';
            const std::size_t end = line.find(close_ch, pos + 1);
            if (end != std::string::npos && end > pos + 1) {
                includes.push_back({line.substr(pos + 1, end - pos - 1), angled});
            }
        }
    }
    return includes;
}

std::string normalize_display_path(const std::filesystem::path& p, const std::filesystem::path& root) {
    std::error_code ec;
    if (!root.empty()) {
        auto rel = std::filesystem::relative(p, root, ec);
        if (!ec && !rel.empty() && rel.string().rfind("..", 0) != 0) {
            return rel.generic_string();
        }
    }
    return p.generic_string();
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

std::vector<CompileCommand> parse_compile_commands_json(
    std::string_view json_content,
    const std::filesystem::path& base_dir) {
    std::vector<CompileCommand> commands;
    std::size_t pos = json_content.find('[');
    if (pos == std::string_view::npos) {
        return commands;
    }
    ++pos;

    while (pos < json_content.size()) {
        skip_ws(json_content, pos);
        if (pos >= json_content.size() || json_content[pos] == ']') {
            break;
        }
        if (json_content[pos] == ',') {
            ++pos;
            continue;
        }
        if (json_content[pos] != '{') {
            skip_json_value(json_content, pos);
            continue;
        }

        ++pos; // '{'
        std::string directory_str;
        std::string file_str;
        std::string command_str;
        std::vector<std::string> arguments_vec;

        while (pos < json_content.size()) {
            skip_ws(json_content, pos);
            if (pos < json_content.size() && json_content[pos] == '}') {
                ++pos;
                break;
            }
            std::string key;
            if (!parse_json_string(json_content, pos, key)) {
                break;
            }
            skip_ws(json_content, pos);
            if (pos < json_content.size() && json_content[pos] == ':') {
                ++pos;
            }

            if (key == "directory") {
                parse_json_string(json_content, pos, directory_str);
            } else if (key == "file") {
                parse_json_string(json_content, pos, file_str);
            } else if (key == "command") {
                parse_json_string(json_content, pos, command_str);
            } else if (key == "arguments") {
                skip_ws(json_content, pos);
                if (pos < json_content.size() && json_content[pos] == '[') {
                    ++pos;
                    while (pos < json_content.size()) {
                        skip_ws(json_content, pos);
                        if (pos < json_content.size() && json_content[pos] == ']') {
                            ++pos;
                            break;
                        }
                        if (json_content[pos] == ',') {
                            ++pos;
                            continue;
                        }
                        std::string elem;
                        if (parse_json_string(json_content, pos, elem)) {
                            arguments_vec.push_back(std::move(elem));
                        } else {
                            skip_json_value(json_content, pos);
                        }
                    }
                } else {
                    skip_json_value(json_content, pos);
                }
            } else {
                skip_json_value(json_content, pos);
            }

            skip_ws(json_content, pos);
            if (pos < json_content.size() && json_content[pos] == ',') {
                ++pos;
            }
        }

        if (!file_str.empty()) {
            CompileCommand cc;
            const std::filesystem::path raw_dir = directory_str.empty() ? base_dir : std::filesystem::path(directory_str);
            cc.directory = resolve_path(raw_dir, base_dir);
            cc.file = resolve_path(file_str, cc.directory);

            if (!arguments_vec.empty()) {
                extract_include_dirs(arguments_vec, cc.directory, cc.include_dirs);
            } else if (!command_str.empty()) {
                extract_include_dirs(tokenize_command_line(command_str), cc.directory, cc.include_dirs);
            }
            commands.push_back(std::move(cc));
        }
    }

    return commands;
}

std::vector<CompileCommand> parse_compile_commands_file(const std::filesystem::path& path) {
    return parse_compile_commands_json(read_text_file_utf8(path), path.parent_path());
}

IncludeGraphReport analyze_include_graph(
    const std::vector<CompileCommand>& commands,
    std::size_t top_n) {
    IncludeGraphReport report;
    report.total_tus = commands.size();
    if (commands.empty()) {
        return report;
    }

    const std::filesystem::path display_root = commands.front().directory;

    std::unordered_map<std::string, std::vector<ParsedIncludeDirective>> file_scan_cache;
    auto get_includes = [&](const std::filesystem::path& p) -> const std::vector<ParsedIncludeDirective>& {
        const std::string key = p.lexically_normal().generic_string();
        auto it = file_scan_cache.find(key);
        if (it != file_scan_cache.end()) {
            return it->second;
        }
        auto [inserted, _] = file_scan_cache.emplace(key, scan_includes_in_file(p));
        return inserted->second;
    };

    auto resolve_include_target = [&](const ParsedIncludeDirective& inc,
                                      const std::filesystem::path& current_file,
                                      const std::vector<std::filesystem::path>& include_dirs,
                                      std::filesystem::path& resolved_disk_path) -> std::string {
        std::error_code ec;
        if (!inc.is_angled) {
            auto local = (current_file.parent_path() / inc.target).lexically_normal();
            if (std::filesystem::is_regular_file(local, ec)) {
                resolved_disk_path = local;
                return normalize_display_path(local, display_root);
            }
        }
        for (const auto& dir : include_dirs) {
            auto candidate = (dir / inc.target).lexically_normal();
            if (std::filesystem::is_regular_file(candidate, ec)) {
                resolved_disk_path = candidate;
                return normalize_display_path(candidate, display_root);
            }
        }
        resolved_disk_path.clear();
        return inc.is_angled ? ("<" + inc.target + ">") : inc.target;
    };

    // header_name -> set of direct child headers
    std::unordered_map<std::string, std::unordered_set<std::string>> header_edges;
    // header_name -> count of TUs that transitively include it
    std::unordered_map<std::string, std::size_t> header_tu_count;

    for (const auto& cc : commands) {
        std::unordered_set<std::string> seen_in_tu;

        auto dfs = [&](auto&& self, const std::filesystem::path& file_path, const std::string& parent_header) -> void {
            const auto& incs = get_includes(file_path);
            for (const auto& inc : incs) {
                std::filesystem::path disk_path;
                const std::string header_name = resolve_include_target(inc, file_path, cc.include_dirs, disk_path);

                if (!parent_header.empty()) {
                    header_edges[parent_header].insert(header_name);
                }
                header_edges.try_emplace(header_name);

                if (seen_in_tu.insert(header_name).second) {
                    if (!disk_path.empty()) {
                        self(self, disk_path, header_name);
                    }
                }
            }
        };

        dfs(dfs, cc.file, "");

        for (const auto& h : seen_in_tu) {
            header_tu_count[h] += 1;
        }
    }

    report.unique_headers = header_edges.size();
    for (const auto& [h, children] : header_edges) {
        report.total_include_edges += children.size();
    }

    // Compute transitive include count for each header
    std::vector<HeaderFanOutStat> all_stats;
    all_stats.reserve(header_edges.size());

    for (const auto& [header_name, direct_children] : header_edges) {
        std::unordered_set<std::string> visited;
        std::vector<std::string> stack(direct_children.begin(), direct_children.end());
        while (!stack.empty()) {
            std::string cur = std::move(stack.back());
            stack.pop_back();
            if (cur == header_name || !visited.insert(cur).second) {
                continue;
            }
            auto it = header_edges.find(cur);
            if (it != header_edges.end()) {
                for (const auto& next : it->second) {
                    if (visited.find(next) == visited.end()) {
                        stack.push_back(next);
                    }
                }
            }
        }

        HeaderFanOutStat stat;
        stat.header = header_name;
        auto tu_it = header_tu_count.find(header_name);
        stat.included_by_tus = (tu_it != header_tu_count.end()) ? tu_it->second : 0;
        stat.blast_radius_pct = report.total_tus > 0
                                    ? (static_cast<double>(stat.included_by_tus) / static_cast<double>(report.total_tus)) * 100.0
                                    : 0.0;
        stat.direct_includes = direct_children.size();
        stat.transitive_includes = visited.size();
        all_stats.push_back(std::move(stat));
    }

    report.highest_blast_radius = all_stats;
    std::sort(report.highest_blast_radius.begin(), report.highest_blast_radius.end(),
              [](const HeaderFanOutStat& a, const HeaderFanOutStat& b) {
                  if (a.included_by_tus != b.included_by_tus) {
                      return a.included_by_tus > b.included_by_tus;
                  }
                  if (a.transitive_includes != b.transitive_includes) {
                      return a.transitive_includes > b.transitive_includes;
                  }
                  return a.header < b.header;
              });
    if (report.highest_blast_radius.size() > top_n) {
        report.highest_blast_radius.resize(top_n);
    }

    report.most_bloated_headers = std::move(all_stats);
    std::sort(report.most_bloated_headers.begin(), report.most_bloated_headers.end(),
              [](const HeaderFanOutStat& a, const HeaderFanOutStat& b) {
                  if (a.transitive_includes != b.transitive_includes) {
                      return a.transitive_includes > b.transitive_includes;
                  }
                  if (a.included_by_tus != b.included_by_tus) {
                      return a.included_by_tus > b.included_by_tus;
                  }
                  return a.header < b.header;
              });
    report.most_bloated_headers.erase(
        std::remove_if(report.most_bloated_headers.begin(), report.most_bloated_headers.end(),
                       [](const HeaderFanOutStat& s) { return s.transitive_includes == 0; }),
        report.most_bloated_headers.end());
    if (report.most_bloated_headers.size() > top_n) {
        report.most_bloated_headers.resize(top_n);
    }

    return report;
}

std::string render_include_graph_text(const IncludeGraphReport& report) {
    std::ostringstream oss;
    oss << "=== buildlens Include-Graph Fan-Out Report ===\n\n";
    oss << "Summary:\n";
    oss << "  Translation units : " << report.total_tus << "\n";
    oss << "  Unique headers    : " << report.unique_headers << "\n";
    oss << "  Include edges     : " << report.total_include_edges << "\n";

    if (!report.highest_blast_radius.empty()) {
        oss << "\nTop Highest Blast-Radius Headers (Included By Most TUs):\n";
        const auto max_tus = static_cast<double>(report.highest_blast_radius.front().included_by_tus);
        for (std::size_t i = 0; i < report.highest_blast_radius.size(); ++i) {
            const auto& h = report.highest_blast_radius[i];
            oss << "  " << std::setw(2) << (i + 1) << ". "
                << "[" << make_bar(static_cast<double>(h.included_by_tus), max_tus) << "] "
                << std::setw(4) << h.included_by_tus << "/" << report.total_tus
                << " (" << std::fixed << std::setprecision(0) << std::setw(3) << h.blast_radius_pct << "%)  "
                << truncate_left(h.header, 44) << "\n";
        }
    }

    if (!report.most_bloated_headers.empty()) {
        oss << "\nTop Heaviest Headers (Most Transitive Includes):\n";
        const auto max_tr = static_cast<double>(report.most_bloated_headers.front().transitive_includes);
        for (std::size_t i = 0; i < report.most_bloated_headers.size(); ++i) {
            const auto& h = report.most_bloated_headers[i];
            oss << "  " << std::setw(2) << (i + 1) << ". "
                << "[" << make_bar(static_cast<double>(h.transitive_includes), max_tr) << "] "
                << std::setw(4) << h.transitive_includes << " transitive ("
                << h.direct_includes << " direct)  "
                << truncate_left(h.header, 38) << "\n";
        }
    }

    return oss.str();
}

std::string render_include_graph_json(const IncludeGraphReport& report) {
    std::ostringstream oss;
    oss << "{\n";
    oss << "  \"summary\": {\n";
    oss << "    \"total_tus\": " << report.total_tus << ",\n";
    oss << "    \"unique_headers\": " << report.unique_headers << ",\n";
    oss << "    \"total_include_edges\": " << report.total_include_edges << "\n";
    oss << "  },\n";

    oss << "  \"highest_blast_radius\": [\n";
    for (std::size_t i = 0; i < report.highest_blast_radius.size(); ++i) {
        const auto& h = report.highest_blast_radius[i];
        oss << "    {\"header\": \"" << escape_json(h.header)
            << "\", \"included_by_tus\": " << h.included_by_tus
            << ", \"blast_radius_pct\": " << std::fixed << std::setprecision(2) << h.blast_radius_pct
            << ", \"direct_includes\": " << h.direct_includes
            << ", \"transitive_includes\": " << h.transitive_includes << "}"
            << (i + 1 < report.highest_blast_radius.size() ? "," : "") << "\n";
    }
    oss << "  ],\n";

    oss << "  \"most_bloated_headers\": [\n";
    for (std::size_t i = 0; i < report.most_bloated_headers.size(); ++i) {
        const auto& h = report.most_bloated_headers[i];
        oss << "    {\"header\": \"" << escape_json(h.header)
            << "\", \"transitive_includes\": " << h.transitive_includes
            << ", \"direct_includes\": " << h.direct_includes
            << ", \"included_by_tus\": " << h.included_by_tus << "}"
            << (i + 1 < report.most_bloated_headers.size() ? "," : "") << "\n";
    }
    oss << "  ]\n";
    oss << "}\n";
    return oss.str();
}

std::string render_include_graph_csv(const IncludeGraphReport& report) {
    std::ostringstream oss;
    oss << "header,included_by_tus,blast_radius_pct,direct_includes,transitive_includes\n";
    for (const auto& h : report.highest_blast_radius) {
        oss << escape_csv(h.header) << "," << h.included_by_tus << ","
            << std::fixed << std::setprecision(2) << h.blast_radius_pct << ","
            << h.direct_includes << "," << h.transitive_includes << "\n";
    }
    return oss.str();
}

std::string render_include_graph_html(const IncludeGraphReport& report) {
    std::ostringstream oss;
    oss << R"(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>buildlens Include-Graph Report</title>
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
  .row { display: grid; grid-template-columns: 1fr 180px 140px; gap: 0.75rem; align-items: center; padding: 0.45rem 0; border-bottom: 1px solid #334155; font-size: 0.9rem; }
  .row:last-child { border-bottom: none; }
  .name { font-family: ui-monospace, SFMono-Regular, Menlo, monospace; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .bar-bg { background: #0f172a; height: 10px; border-radius: 5px; overflow: hidden; }
  .bar-fill { background: linear-gradient(90deg, #38bdf8, #818cf8); height: 100%; border-radius: 5px; }
  .dur { text-align: right; font-family: ui-monospace, monospace; color: #cbd5e1; }
</style>
</head>
<body>
<div class="container">
  <h1>buildlens Include-Graph Fan-Out</h1>
  <div class="cards">
    <div class="card"><div class="label">Translation Units</div><div class="value">)"
        << report.total_tus << R"(</div></div>
    <div class="card"><div class="label">Unique Headers</div><div class="value">)"
        << report.unique_headers << R"(</div></div>
    <div class="card"><div class="label">Include Edges</div><div class="value">)"
        << report.total_include_edges << R"(</div></div>
  </div>
)";

    if (!report.highest_blast_radius.empty()) {
        oss << "  <section><h2>Highest Blast-Radius Headers</h2>\n";
        const double max_tus = static_cast<double>(report.highest_blast_radius.front().included_by_tus);
        for (const auto& h : report.highest_blast_radius) {
            const double pct = max_tus > 0.0 ? (static_cast<double>(h.included_by_tus) / max_tus) * 100.0 : 0.0;
            oss << "    <div class=\"row\"><div class=\"name\" title=\"" << escape_html(h.header) << "\">"
                << escape_html(h.header) << "</div><div class=\"bar-bg\"><div class=\"bar-fill\" style=\"width:"
                << std::fixed << std::setprecision(1) << pct << "%\"></div></div><div class=\"dur\">"
                << h.included_by_tus << "/" << report.total_tus << " ("
                << std::fixed << std::setprecision(0) << h.blast_radius_pct << "%)</div></div>\n";
        }
        oss << "  </section>\n";
    }

    if (!report.most_bloated_headers.empty()) {
        oss << "  <section><h2>Heaviest Headers (Transitive Includes)</h2>\n";
        const double max_tr = static_cast<double>(report.most_bloated_headers.front().transitive_includes);
        for (const auto& h : report.most_bloated_headers) {
            const double pct = max_tr > 0.0 ? (static_cast<double>(h.transitive_includes) / max_tr) * 100.0 : 0.0;
            oss << "    <div class=\"row\"><div class=\"name\" title=\"" << escape_html(h.header) << "\">"
                << escape_html(h.header) << "</div><div class=\"bar-bg\"><div class=\"bar-fill\" style=\"width:"
                << std::fixed << std::setprecision(1) << pct << "%\"></div></div><div class=\"dur\">"
                << h.transitive_includes << " (" << h.direct_includes << " direct)</div></div>\n";
        }
        oss << "  </section>\n";
    }

    oss << "</div>\n</body>\n</html>\n";
    return oss.str();
}

} // namespace buildlens
