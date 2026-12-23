#include "buildlens/ninja_log_parser.hpp"

#include <charconv>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>

namespace buildlens {
namespace {

bool parse_u64(std::string_view sv, std::uint64_t& out) noexcept {
    if (sv.empty()) {
        return false;
    }
    const auto* begin = sv.data();
    const auto* end = sv.data() + sv.size();
    auto [ptr, ec] = std::from_chars(begin, end, out);
    return ec == std::errc{} && ptr == end;
}

} // namespace

std::vector<BuildEntry> parse_ninja_log_stream(std::istream& input) {
    std::unordered_map<std::string, BuildEntry> latest_by_output;
    std::vector<std::string> insertion_order;

    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line[0] == '#') {
            continue;
        }

        std::string_view sv(line);
        std::string_view fields[5];
        std::size_t field_idx = 0;
        std::size_t start = 0;

        while (field_idx < 5) {
            const std::size_t tab = sv.find('\t', start);
            if (tab == std::string_view::npos) {
                fields[field_idx++] = sv.substr(start);
                break;
            }
            fields[field_idx++] = sv.substr(start, tab - start);
            start = tab + 1;
        }

        if (field_idx < 4) {
            continue;
        }

        BuildEntry entry;
        if (!parse_u64(fields[0], entry.start_ms) ||
            !parse_u64(fields[1], entry.end_ms) ||
            !parse_u64(fields[2], entry.mtime)) {
            continue;
        }
        entry.output = std::string(fields[3]);
        if (field_idx >= 5) {
            entry.command_hash = std::string(fields[4]);
        }

        auto it = latest_by_output.find(entry.output);
        if (it == latest_by_output.end()) {
            insertion_order.push_back(entry.output);
            latest_by_output.emplace(entry.output, std::move(entry));
        } else {
            it->second = std::move(entry);
        }
    }

    std::vector<BuildEntry> result;
    result.reserve(insertion_order.size());
    for (const auto& key : insertion_order) {
        result.push_back(std::move(latest_by_output.at(key)));
    }
    return result;
}

std::vector<BuildEntry> parse_ninja_log_file(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file) {
        throw std::runtime_error("Failed to open Ninja log file: " + path.string());
    }
    return parse_ninja_log_stream(file);
}

} // namespace buildlens
