#include "buildlens/text_encoding.hpp"

#include <cstdint>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace buildlens {
namespace {

void append_utf8(std::string& out, std::uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

std::string decode_utf16(std::string_view bytes, bool little_endian) {
    std::string out;
    out.reserve(bytes.size() / 2);
    for (std::size_t i = 0; i + 1 < bytes.size(); i += 2) {
        const auto b0 = static_cast<unsigned char>(bytes[i]);
        const auto b1 = static_cast<unsigned char>(bytes[i + 1]);
        const std::uint16_t unit = little_endian
                                       ? static_cast<std::uint16_t>(b0 | (b1 << 8))
                                       : static_cast<std::uint16_t>((b0 << 8) | b1);
        if (unit >= 0xD800 && unit <= 0xDBFF && i + 3 < bytes.size()) {
            const auto nb0 = static_cast<unsigned char>(bytes[i + 2]);
            const auto nb1 = static_cast<unsigned char>(bytes[i + 3]);
            const std::uint16_t low = little_endian
                                          ? static_cast<std::uint16_t>(nb0 | (nb1 << 8))
                                          : static_cast<std::uint16_t>((nb0 << 8) | nb1);
            if (low >= 0xDC00 && low <= 0xDFFF) {
                const std::uint32_t cp =
                    0x10000U + ((static_cast<std::uint32_t>(unit - 0xD800) << 10) |
                                static_cast<std::uint32_t>(low - 0xDC00));
                append_utf8(out, cp);
                i += 2;
                continue;
            }
        }
        append_utf8(out, unit);
    }
    return out;
}

} // namespace

std::string decode_text_bytes(std::string_view raw_bytes) {
    if (raw_bytes.size() >= 3 &&
        static_cast<unsigned char>(raw_bytes[0]) == 0xEF &&
        static_cast<unsigned char>(raw_bytes[1]) == 0xBB &&
        static_cast<unsigned char>(raw_bytes[2]) == 0xBF) {
        return std::string(raw_bytes.substr(3));
    }
    if (raw_bytes.size() >= 2 &&
        static_cast<unsigned char>(raw_bytes[0]) == 0xFF &&
        static_cast<unsigned char>(raw_bytes[1]) == 0xFE) {
        return decode_utf16(raw_bytes.substr(2), true);
    }
    if (raw_bytes.size() >= 2 &&
        static_cast<unsigned char>(raw_bytes[0]) == 0xFE &&
        static_cast<unsigned char>(raw_bytes[1]) == 0xFF) {
        return decode_utf16(raw_bytes.substr(2), false);
    }
    return std::string(raw_bytes);
}

std::string read_text_file_utf8(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Failed to open file: " + path.string());
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return decode_text_bytes(buffer.str());
}

} // namespace buildlens
