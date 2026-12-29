# Case Study: `spdlog` Header-Only vs. `SPDLOG_COMPILED_LIB` (`-84.8%` / `6.6x` Faster)

[`gabime/spdlog`](https://github.com/gabime/spdlog) ships in **header-only mode** by default (`#include <spdlog/spdlog.h>`), while also offering a precompiled library mode via `-DSPDLOG_COMPILED_LIB`. Most C++ developers know compiled mode speeds up builds—but **where inside the compiler do those seconds actually go, and how many translation units does it take to break even?**

We benchmarked a 6-translation-unit C++20 microservice suite (`service_auth.cpp`, `service_billing.cpp`, `service_gateway.cpp`, `service_metrics.cpp`, `service_orders.cpp`, `service_worker.cpp`) logging structured messages to console and file sinks under `g++ -std=c++20 -O2 -ftime-report`, and analyzed both builds with **`buildlens v1.0.0`**.

![spdlog Header-Only vs Compiled-Lib Regression Diff Dashboard](case-study-spdlog.png)

## Key Takeaways (`buildlens v1.0.0`, `g++ -std=c++20 -O2`)

| Metric (6 App Translation Units) | Header-Only (Default) | `-DSPDLOG_COMPILED_LIB` | Delta |
| --- | --- | --- | --- |
| **Total 6-TU Compile Time** | **58.90s** (`~9.82s` / TU) | **8.96s** (`~1.49s` / TU) | **`-49.95s` (`-84.8%` / `6.58x` faster)** |
| **GCC `phase opt and generate` (Back-End)** | **37.23s** | **700.0ms** | **`-98.1%` (`53.2x` reduction)** |
| **GCC `callgraph functions expansion`** | **26.08s** | `< 650ms` | **`> 40x` reduction** |
| **GCC `template instantiation`** | **9.60s** | **3.31s** | **`-65.5%`** |
| **GCC `|overload resolution`** | **4.89s** | **1.68s** | **`-65.6%`** |
| **GCC `phase parsing` (Front-End)** | **12.01s** | **6.09s** | **`-49.3%`** |
| **One-Time `libspdlog` Build (7 `.cpp` files)** | `0s` | `23.95s` | **Breaks even at just 3 TUs!** |

### Why Is Header-Only `spdlog` 6.6x Slower Per TU? (Hint: It's Not Preprocessing)

A common misconception is that header-only libraries are slow primarily because the preprocessor and parser re-read thousands of lines of headers. `buildlens`'s GCC `-ftime-report` breakdown proves the real culprit under `-O2`:

- **Back-end code generation & optimization (`phase opt and generate`) drops by `98.1%` (`37.23s` -> `700.0ms`).** In header-only mode, every `.cpp` file includes `spdlog-inl.h`, sink `*-inl.h` files, and bundled `fmt` implementation bodies—forcing GCC's `-O2` optimizer and RTL/machine-code generator to repeatedly inline, optimize, and emit identical formatting and registry machinery in every translation unit.
- **Break-even point is just 3 translation units:** Compiling `spdlog`'s 7 library source files (`src/*.cpp`) takes **`23.95s` once**. At `~8.33s` saved per application `.cpp` file (`9.82s` -> `1.49s`), `-DSPDLOG_COMPILED_LIB` already wins on a **clean from-scratch build at 3 TUs** (`29.45s` vs. `28.42s`)—and cuts incremental rebuilds by **84.8%** across the lifetime of the project.

---

## 1. Build-to-Build Diff (`buildlens diff header_only/.ninja_log compiled_lib/.ninja_log`)

```text
=== buildlens Build Regression Diff ===

Summary:
  Wall-clock time : 58.90s -> 8.96s (-49.95s, -84.8%)
  Cumulative CPU  : 58.90s -> 8.96s (-49.95s, -84.8%)
  Targets         : 6 compared, 0 added, 0 removed

Top Improvements (Faster):
   1.    -9.07s (-85.9%)  10.56s -> 1.49s  src/service_metrics.cpp.o
   2.    -9.06s (-85.8%)  10.56s -> 1.50s  src/service_gateway.cpp.o
   3.    -8.91s (-85.7%)  10.40s -> 1.49s  src/service_orders.cpp.o
   4.    -7.84s (-83.9%)  9.34s -> 1.50s  src/service_worker.cpp.o
   5.    -7.63s (-83.7%)  9.12s -> 1.49s  src/service_billing.cpp.o
   6.    -7.43s (-83.3%)  8.92s -> 1.49s  src/service_auth.cpp.o
```

## 2. GCC `-ftime-report` Phase Comparison (`buildlens <dir>`)

### Header-Only Mode (`58.90s` across 6 TUs — Back-End Dominated)

```text
Top Compiler Phases (GCC -ftime-report / MSVC /Bt+):
   1. [####################]    37.23s (6x)  GCC: phase opt and generate
   2. [##############......]    26.08s (6x)  GCC: callgraph functions expansion
   3. [######..............]    12.01s (6x)  GCC: phase parsing
   4. [#####...............]     9.77s (6x)  GCC: callgraph ipa passes
   5. [#####...............]     9.60s (6x)  GCC: template instantiation
   6. [#####...............]     8.39s (6x)  GCC: phase lang. deferred
   7. [###.................]     4.89s (6x)  GCC: |overload resolution
   8. [##..................]     3.04s (6x)  GCC: parser (global)
   9. [#...................]     2.42s (6x)  GCC: garbage collection
  10. [#...................]     1.94s (6x)  GCC: parser inl. func. body
```

### Compiled Library Mode (`-DSPDLOG_COMPILED_LIB` — `8.96s` across 6 TUs)

```text
Top Compiler Phases (GCC -ftime-report / MSVC /Bt+):
   1. [####################]     6.09s (6x)  GCC: phase parsing
   2. [###########.........]     3.31s (6x)  GCC: template instantiation
   3. [######..............]     1.68s (6x)  GCC: |overload resolution
   4. [#####...............]     1.66s (6x)  GCC: phase lang. deferred
   5. [####................]     1.23s (6x)  GCC: |name lookup
   6. [###.................]   990.0ms (6x)  GCC: parser inl. meth. body
   7. [###.................]   870.0ms (6x)  GCC: parser struct body
   8. [##..................]   760.0ms (6x)  GCC: preprocessing
   9. [##..................]   700.0ms (6x)  GCC: phase opt and generate
  10. [##..................]   650.0ms (6x)  GCC: parser (global)
```

## 3. Include-Graph Blast Radius (`buildlens includes`)

Scanning the 6 TUs shows `spdlog/spdlog.h` and its sink headers carry **115–119 transitive headers** across **306 include edges**:

```text
Top Heaviest Headers (Most Transitive Includes):
   1. [####################]  119 transitive (3 direct)   spdlog/sinks/basic_file_sink-inl.h
   2. [####################]  119 transitive (7 direct)   spdlog/sinks/basic_file_sink.h
   3. [###################.]  116 transitive (3 direct)   spdlog/spdlog-inl.h
   4. [###################.]  116 transitive (10 direct)  spdlog/spdlog.h
   5. [###################.]  115 transitive (4 direct)   spdlog/sinks/stdout_color_sinks.h
```

**Actionable Recommendation for C++ Projects Using `spdlog`:**
1. Always link against compiled `spdlog::spdlog` (`-DSPDLOG_COMPILED_LIB`) once your project exceeds **3 `.cpp` files** (`-84.8%` per-TU compile time, `-98.1%` back-end codegen).
2. Keep `#include <spdlog/sinks/*.h>` confined to a single logger initialization `.cpp` file (`119` transitive includes), and include `<spdlog/fwd.h>` in headers wherever only `std::shared_ptr<spdlog::logger>` is needed.
