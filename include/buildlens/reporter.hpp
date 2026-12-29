#pragma once

#include "buildlens/types.hpp"

#include <string>

namespace buildlens {

[[nodiscard]] std::string render_text_report(const AnalysisReport& report);
[[nodiscard]] std::string render_json_report(const AnalysisReport& report);
[[nodiscard]] std::string render_csv_report(const AnalysisReport& report);
[[nodiscard]] std::string render_html_report(const AnalysisReport& report);
[[nodiscard]] std::string render_github_annotations(const AnalysisReport& report);
[[nodiscard]] std::string render_chrome_trace_json(const std::vector<BuildEntry>& entries);

} // namespace buildlens
