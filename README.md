# buildlens

[![CI](https://github.com/dineshjingar2001/buildlens/actions/workflows/ci.yml/badge.svg)](https://github.com/dineshjingar2001/buildlens/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/dineshjingar2001/buildlens)](https://github.com/dineshjingar2001/buildlens/releases)
[![GitHub Marketplace](https://img.shields.io/badge/Marketplace-buildlens-blue?logo=github)](https://github.com/marketplace/actions/buildlens-c-build-analyzer)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

A fast, zero-dependency C++20 CLI tool for analyzing C++ build bottlenecks and catching build-time regressions in CI from Ninja `.ninja_log` and Clang `-ftime-trace` files.

![buildlens HTML Report Preview](docs/html-report-preview.png)

> See the real-world C++ compile-time case studies:
> - **[`spdlog` Header-Only vs. `SPDLOG_COMPILED_LIB`](docs/case-study-spdlog.md)** (`6.6x` / `-84.8%` faster per-TU builds; `-98.1%` GCC back-end codegen)
> - **[`nlohmann/json` vs. `fmtlib/fmt`](docs/case-study-nlohmann-json.md)** (`6.5x` denser include graph & front-end parsing vs. back-end optimization)
> - **[`fmtlib/fmt` Include-Graph & Phase Profile](docs/case-study-fmt.md)** (include-graph blast radius & GCC `-ftime-report` breakdown)

## Features

- **Zero external dependencies:** Pure C++20 standard library; ships as a single native binary.
- **Ninja build log analysis:** Parses `.ninja_log` (v5/v6) to measure active wall-clock time, cumulative CPU time, effective parallelism, and the slowest translation units.
- **Clang `-ftime-trace` analysis:** Scans individual or directory-wide trace JSON files to pinpoint expensive `#include` headers and template instantiations.
- **GCC `-ftime-report` & MSVC `/Bt+` support:** Parses compiler phase breakdowns (parsing, template instantiation, codegen, `c1xx.dll` / `c2.dll`) directly from `.log` / `.txt` build outputs.
- **Build-to-build regression diffing:** Compare two builds (`buildlens diff before after`) to catch per-target slowdowns and enforce CI regression gates (`--fail-on-regression <pct>`).
- **Include-graph fan-out analysis:** Parses `compile_commands.json` (`buildlens includes <dir>`) to rank headers by rebuild blast radius (% of TUs affected) and transitive `#include` bloat.
- **Multiple output formats:** Clean terminal tables with ASCII bar charts, machine-readable JSON (`--format json`), RFC 4180 CSV (`--format csv`), native GitHub Actions annotations (`--format github`), standalone HTML reports (`--html report.html`), and **Perfetto / Chrome Tracing** timelines (`--chrome-trace timeline.json`).
- **Serial bottleneck & critical-path DAG analysis:** Sweep-line analysis identifies targets starving CPU cores, and `buildlens critical-path` parses `build.ninja` + `.ninja_log` to compute the exact infinite-core minimum build time chain.

## Example Output

### Bottleneck Analysis (`buildlens examples`)

```text
=== buildlens Build Bottleneck Report ===

Summary:
  Targets analyzed  : 8
  Wall-clock time   : 10.40s
  Cumulative CPU    : 25.46s
  Avg parallelism   : 2.45x
  Time-trace files  : 1

Top Slowest Build Targets:
   1. [####################]     5.74s  src/physics/rigid_body_solver.cpp.o
   2. [#################...]     4.89s  src/renderer/vulkan_pipeline.cpp.o
   3. [#################...]     4.76s  src/scripting/lua_bindings.cpp.o

Top Most Expensive Headers (#include):
   1. [####################]     1.90s (2x)  third_party/nlohmann/json.hpp
   2. [##########..........]   940.0ms (1x)  third_party/eigen/Eigen/Dense
   3. [####................]   410.0ms (1x)  third_party/fmt/include/fmt/format.h
```

### Regression Diff (`buildlens diff before after --fail-on-regression 10`)

```text
=== buildlens Build Regression Diff ===

Summary:
  Wall-clock time : 10.40s -> 12.10s (+1.70s, +16.3%)
  Cumulative CPU  : 25.46s -> 28.85s (+3.39s, +13.3%)
  Targets         : 8 compared, 0 added, 0 removed

Top Regressions (Slower):
   1.    +1.53s (+31.3%)  4.89s -> 6.42s  src/renderer/vulkan_pipeline.cpp.o
   2.    +1.02s (+60.7%)  1.68s -> 2.70s  bin/app_engine
```

## Installation

### Prebuilt Binaries
Download the latest Linux, macOS, or Windows archive from the [Releases](https://github.com/dineshjingar2001/buildlens/releases) page.

### Package Managers (Scoop, Homebrew, vcpkg)

```bash
# Windows (Scoop)
scoop install https://raw.githubusercontent.com/dineshjingar2001/buildlens/main/packaging/scoop/buildlens.json

# macOS / Linux (Homebrew)
brew install --formula https://raw.githubusercontent.com/dineshjingar2001/buildlens/main/packaging/homebrew/buildlens.rb

# vcpkg (overlay port)
vcpkg install buildlens --overlay-ports=./packaging/vcpkg
```

### Build & Install with CMake

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build
```

### Build directly with `g++` (no CMake required)

```bash
g++ -std=c++20 -O2 -Iinclude src/text_encoding.cpp src/ninja_log_parser.cpp src/time_trace_parser.cpp src/compiler_report_parser.cpp src/include_graph.cpp src/critical_path.cpp src/analyzer.cpp src/diff.cpp src/reporter.cpp src/main.cpp -o buildlens
```

## Usage

```bash
# Analyze a build directory (auto-detects .ninja_log and Clang time-trace .json files)
./buildlens ./build

# Analyze a specific .ninja_log file and exclude third-party targets/headers
./buildlens ./build --top 15 --exclude third_party --exclude _deps

# Export JSON, CSV, standalone HTML report, or Perfetto/Chrome trace timeline
./buildlens ./examples --format json
./buildlens ./examples --format csv
./buildlens ./examples --html report.html
./buildlens ./examples --chrome-trace timeline.json
./buildlens ./examples --fail-above-ms 15000

# Compare two builds and fail CI if wall-clock build time regresses by > 10%
./buildlens diff examples/sample.ninja_log examples/sample_after.ninja_log --fail-on-regression 10

# Analyze compile_commands.json for header blast radius & transitive include bloat
./buildlens includes examples/include_demo

# Compute the exact build.ninja dependency critical path (infinite-core build floor)
./buildlens critical-path --ninja examples/build.ninja --log examples/sample.ninja_log
```

## GitHub Action (PR Comments & CI Gate)

Drop `buildlens` directly into any C++ GitHub Actions workflow to post build bottleneck reports or regression diffs on pull requests and fail CI if build times regress:

```yaml
- name: Check C++ build-time regressions
  uses: dineshjingar2001/buildlens@v1.0.0
  with:
    mode: diff
    before-path: baseline/.ninja_log
    path: build/.ninja_log
    fail-on-regression: 10
    comment-on-pr: true
```

Supported `mode` values: `analyze` (default), `diff`, `includes`, and `critical-path`. Reports are also written automatically to the GitHub Actions Job Summary.

## Roadmap

- [x] Ninja `.ninja_log` v5/v6 parser & active parallelism metrics
- [x] Clang `-ftime-trace` header & template bottleneck aggregation
- [x] Terminal, JSON, and standalone HTML reports
- [x] Build-to-build regression diffing & CI gate (`buildlens diff`)
- [x] MSVC `/Bt+` and GCC `-ftime-report` support
- [x] `compile_commands.json` include-graph fan-out analysis
- [x] Homebrew / Scoop / vcpkg packaging & CMake install rules

## Contributing & Security

- Contributions, bug reports, and feature requests are welcome! See [CONTRIBUTING.md](CONTRIBUTING.md).
- To report a security issue, see [SECURITY.md](SECURITY.md).
- See [CHANGELOG.md](CHANGELOG.md) for release history.

## License

MIT License — see [LICENSE](LICENSE).
