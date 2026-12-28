#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace buildlens {

/// Decodes raw file bytes into UTF-8 text.
/// Automatically strips UTF-8 BOM (EF BB BF) and converts UTF-16LE (FF FE)
/// or UTF-16BE (FE FF) logs (such as PowerShell redirected MSVC /Bt+ or GCC logs).
[[nodiscard]] std::string decode_text_bytes(std::string_view raw_bytes);

/// Reads a file in binary mode and decodes it to UTF-8 text.
/// Throws std::runtime_error if the file cannot be opened.
[[nodiscard]] std::string read_text_file_utf8(const std::filesystem::path& path);

} // namespace buildlens
