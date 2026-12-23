# Contributing to buildlens

Thank you for your interest in contributing to **buildlens**!

## Development Setup

1. Clone the repository and build with CMake (C++20 compiler required):
   ```bash
   cmake -B build -DCMAKE_BUILD_TYPE=Debug
   cmake --build build
   ctest --test-dir build --output-on-failure
   ```
2. Keep the core library **zero-dependency** (C++20 STL only) so `buildlens` remains trivial to build and distribute anywhere.

## Pull Request Guidelines

- Add unit tests in `tests/test_main.cpp` for new parsers, metrics, or CLI flags.
- Ensure all compiler warnings (`-Wall -Wextra -Wpedantic` / `/W4`) are resolved.
- Keep commits focused and describe the motivation clearly in your PR.
