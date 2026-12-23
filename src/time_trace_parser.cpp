#include "buildlens/time_trace_parser.hpp"

#include <cctype>
#include <charconv>
#include <fstream>
#include <sstream>
#include <stdexcept>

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
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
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

bool parse_json_u64(std::string_view s, std::size_t& pos, std::uint64_t& out) noexcept {
    skip_ws(s, pos);
    if (pos >= s.size()) {
        return false;
    }
    const std::size_t start = pos;
    while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) {
        ++pos;
    }
    if (pos == start) {
        return false;
    }
    auto [ptr, ec] = std::from_chars(s.data() + start, s.data() + pos, out);
    // Skip optional fractional part if present
    if (pos < s.size() && s[pos] == '.') {
        ++pos;
        while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) {
            ++pos;
        }
    }
    return ec == std::errc{} && ptr == s.data() + start + (ptr - (s.data() + start));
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

void parse_args_object(std::string_view s, std::size_t& pos, std::string& detail_out) {
    skip_ws(s, pos);
    if (pos >= s.size() || s[pos] != '{') {
        skip_json_value(s, pos);
        return;
    }
    ++pos; // '{'
    while (pos < s.size()) {
        skip_ws(s, pos);
        if (pos < s.size() && s[pos] == '}') {
            ++pos;
            return;
        }
        std::string key;
        if (!parse_json_string(s, pos, key)) {
            break;
        }
        skip_ws(s, pos);
        if (pos < s.size() && s[pos] == ':') {
            ++pos;
        }
        if (key == "detail") {
            parse_json_string(s, pos, detail_out);
        } else {
            skip_json_value(s, pos);
        }
        skip_ws(s, pos);
        if (pos < s.size() && s[pos] == ',') {
            ++pos;
        }
    }
}

} // namespace

std::vector<TraceEvent> parse_time_trace_json(
    std::string_view json_content,
    std::string_view source_label) {
    std::vector<TraceEvent> events;

    const std::size_t key_pos = json_content.find("\"traceEvents\"");
    if (key_pos == std::string_view::npos) {
        return events;
    }

    std::size_t pos = json_content.find('[', key_pos);
    if (pos == std::string_view::npos) {
        return events;
    }
    ++pos; // '['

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
        std::string ph;
        std::string name;
        std::string detail;
        std::uint64_t dur = 0;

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
            if (key == "ph") {
                parse_json_string(json_content, pos, ph);
            } else if (key == "name") {
                parse_json_string(json_content, pos, name);
            } else if (key == "dur") {
                parse_json_u64(json_content, pos, dur);
            } else if (key == "args") {
                parse_args_object(json_content, pos, detail);
            } else {
                skip_json_value(json_content, pos);
            }

            skip_ws(json_content, pos);
            if (pos < json_content.size() && json_content[pos] == ',') {
                ++pos;
            }
        }

        if (ph == "X" && !name.empty() && dur > 0) {
            TraceEvent ev;
            ev.name = std::move(name);
            ev.detail = std::move(detail);
            ev.duration_us = dur;
            ev.source_file = std::string(source_label);
            events.push_back(std::move(ev));
        }
    }

    return events;
}

std::vector<TraceEvent> parse_time_trace_file(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file) {
        throw std::runtime_error("Failed to open time-trace file: " + path.string());
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return parse_time_trace_json(buffer.str(), path.filename().string());
}

} // namespace buildlens
