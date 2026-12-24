# Changelog

All notable changes to **buildlens** are documented in this file.

## [0.4.0] - 2026-12-24

### Added
- `buildlens includes <compile_commands.json|dir>` subcommand for zero-dependency `compile_commands.json` include-graph fan-out analysis.
- Ranks headers by **rebuild blast radius** (% of translation units transitively affected) and **transitive include bloat**, with text bar-chart and JSON (`--format json`) output.
- Runnable sample fixture under `examples/include_demo/` and unit tests covering `command` strings, `arguments` arrays, and recursive `#include` resolution.

### Changed
- Split macOS CI into a dedicated `.github/workflows/macos-ci.yml` workflow so the primary `CI` badge stays reliable across Ubuntu and Windows.

## [0.3.0] - 2026-12-23

### Added
- MSVC `/Bt+` parser (`c1xx.dll`, `c2.dll`, `link.exe`) with per-file duration aggregation.
- GCC `-ftime-report` phase breakdown parser (parsing, template instantiation, optimization/codegen).
- `slowest_phases` section across terminal bar charts, JSON (`--format json`), and standalone HTML reports.
- Automatic `.log` and `.txt` compiler report detection in both single-file and directory scan modes.
- Daily scheduled CI workflow (`0 6 * * *` UTC) and manual `workflow_dispatch` trigger.

## [0.2.0] - 2026-12-23

### Added
- `buildlens diff <before> <after>` subcommand to compare two builds (`.ninja_log` files or build directories) and surface top target regressions and improvements.
- `--fail-on-regression <pct>` flag for CI build-time regression gating (exits with code `2` when wall-clock regression exceeds the threshold).
- `--threshold-ms <N>` flag to filter out noise in diff reports.
- JSON output support for `buildlens diff` (`--format json`).
- Unit tests for build diffing and sample comparison fixture (`examples/sample_after.ninja_log`).

## [0.1.0] - 2026-12-23

### Added
- Initial zero-dependency C++20 implementation of `buildlens`.
- Ninja `.ninja_log` (v5/v6) parser with incremental rebuild deduplication and active wall-clock interval merging.
- Clang `-ftime-trace` JSON parser for `#include` header and template instantiation aggregation.
- Terminal bar-chart reporter, JSON exporter (`--format json`), and standalone dark-mode HTML report generator (`--html <file>`).
- Cross-platform GitHub Actions CI and automated Release workflow for Linux, macOS, and Windows binaries.
