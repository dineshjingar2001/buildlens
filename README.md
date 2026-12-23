# buildlens

[![CI](https://github.com/dineshjingar2001/buildlens/actions/workflows/ci.yml/badge.svg)](https://github.com/dineshjingar2001/buildlens/actions/workflows/ci.yml)

A fast, zero-dependency C++20 CLI tool for analyzing C++ build bottlenecks from Ninja `.ninja_log` and Clang `-ftime-trace` files.

## Features

- **Zero external dependencies:** Pure C++20 standard library; ships as a single native binary.
- **Ninja build log analysis:** Parses `.ninja_log` (v5/v6) to measure wall-clock time, cumulative CPU time, effective parallelism, and the slowest translation units.
- **Clang `-ftime-trace` analysis:** Scans individual or directory-wide trace JSON files to pinpoint expensive `#include` headers and template instantiations.
- **Build-to-build regression diffing:** Compare two builds (`buildlens diff before after`) to catch slowdowns per target and enforce CI regression gates (`--fail-on-regression <pct>`).
- **Multiple output formats:** Clean terminal tables with ASCII bar charts, machine-readable JSON (`--format json`), and standalone HTML reports (`--html report.html`).

## Quick Start

### Build with CMake

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

### Build directly with `g++` (no CMake required)

```bash
g++ -std=c++20 -O2 -Iinclude src/ninja_log_parser.cpp src/time_trace_parser.cpp src/analyzer.cpp src/reporter.cpp src/main.cpp -o buildlens
```

### Usage

```bash
# Analyze a build directory (auto-detects .ninja_log and Clang time-trace .json files)
./buildlens ./build

# Analyze a specific .ninja_log file and show top 15 slowest targets
./buildlens ./build/.ninja_log --top 15

# Export JSON or a standalone HTML report
./buildlens ./examples --format json
./buildlens ./examples --html report.html

# Compare two builds and fail CI if wall-clock build time regresses by > 10%
./buildlens diff examples/sample.ninja_log examples/sample_after.ninja_log --fail-on-regression 10
```

## Contributing

Contributions, bug reports, and feature requests are welcome! See [CONTRIBUTING.md](CONTRIBUTING.md) for guidelines.

## License

MIT License — see [LICENSE](LICENSE).
