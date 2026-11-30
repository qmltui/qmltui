# Build Configuration and Installation

This reference covers QmlTui module targets, consuming an installed package with `find_package(QmlTui)`, `FetchContent` rules, CMake options, and runtime environment variables. To build your first standalone application, start with [Getting Started](getting-started.md).

## QML Modules and CMake Targets

`QmlTui::Core` and `QmlTui::Controls` require only `Qt6::Core` and `Qt6::Qml`. Use CMake cache options to enable optional modules and tooling:

| QML Import / Tool | CMake Target | CMake Option & Default | Dependencies | Guide & Reference |
| :--- | :--- | :--- | :--- | :--- |
| `import QmlTui` | `QmlTui::Core` | Always built (`QMLTUI_ENABLE_PRIVATE_QT=ON` auto-enables `Behavior` when `Qt6::QmlPrivate` is present) | `Qt6::Core`, `Qt6::Qml`, `utf8proc` | [Architecture](guides/architecture.md), [Animation & States](guides/animation-and-states.md) |
| `import QmlTui.Controls` | `QmlTui::Controls` | Always built | `QmlTui::Core` | [QML Types](qml-types/index.md) |
| `import QmlTui.Image` | `QmlTui::Image` | `-DQMLTUI_ENABLE_IMAGE=ON` (default `OFF`) | `QmlTui::Core`, `Qt6::Gui`, `Qt6::Network` | [Image](qml-types/image.md), [AnimatedSprite](qml-types/animatedsprite.md) |
| `Runner` & `qmltui-runner` | `QmlTui::Runner` | `-DQMLTUI_ENABLE_RUNNER=ON` (default `ON` top-level or when `BUILD_TESTING=ON`) | `QmlTui::Core` | [Testing with Runner](guides/testing.md), [Runner](cpp-classes/runner.md) |

For standalone `BSD-3-Clause` add-on modules (`QmlTui.TVision`, `QmlTui.Markdown`, `QmlTui.Charts`, and `QmlTui.PtyView`), see [Official Add-on Modules](addons.md).

### Qt Version Compatibility and Private Qt ABI

QmlTui requires **CMake 3.21+**, a **C++17** compiler, and **[Qt 6.8+](https://doc.qt.io/qt-6/get-and-install-qt.html)** (tested across **Qt 6.8 through 6.12**):

- **Public Qt builds (`-DQMLTUI_ENABLE_PRIVATE_QT=OFF`)**: Link strictly against public `Qt6::Core` and `Qt6::Qml` headers (omitting `Behavior` and direct-assignment `PropertyChanges`), preserving Qt 6 forward binary compatibility across minor versions (`6.8`–`6.12`).
- **Private Qt builds (`-DQMLTUI_ENABLE_PRIVATE_QT=ON`, default when `Qt6::QmlPrivate` is installed)**: Link `Qt6::QmlPrivate` to enable `Behavior` and binding-aware `PropertyChanges`. Because `*Private` modules are not binary-compatible across Qt minor releases, shared `QmlTuiCore` binaries built with private Qt must run against the same `Qt 6.x` minor series (rebuild on minor upgrades, or use `-DQMLTUI_ENABLE_PRIVATE_QT=OFF` for portable shared binaries).
- **Pre-1.0 versioning (`0.x`) and `SOVERSION`**: `QmlTuiConfigVersion.cmake` enforces `SameMinorVersion` compatibility (`0.6.x` preserves QML and C++ source compatibility). Shared libraries set `VERSION ${PROJECT_VERSION}` and `SOVERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}` (`0.6` for `0.6.x`), switching to `SOVERSION ${PROJECT_VERSION_MAJOR}` at `1.0.0`.

## Using an Installed Build (`find_package(QmlTui)`)

Build and install QmlTui from a source checkout (pass `-DCMAKE_PREFIX_PATH=/path/to/Qt/6.x/<kit>` when Qt 6.8+ is not on `PATH`, and add `-DQMLTUI_ENABLE_IMAGE=ON` or `-DQMLTUI_ENABLE_RUNNER=OFF` as needed):

```sh
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DQMLTUI_BUILD_EXAMPLES=OFF \
  -DQMLTUI_BUILD_TESTS=OFF \
  -DQMLTUI_BUILD_BENCHMARKS=OFF
cmake --build build
cmake --install build --prefix /your/prefix
```

Reuse `main.cpp` and `Main.qml` from [Getting Started](getting-started.md) and consume the package with `find_package(QmlTui 0.6 REQUIRED COMPONENTS Core Controls OPTIONAL_COMPONENTS Runner)`:

```cmake
cmake_minimum_required(VERSION 3.21)
project(hello_qmltui LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Qml)
qt_standard_project_setup(REQUIRES 6.8)
find_package(QmlTui 0.6 REQUIRED COMPONENTS Core Controls OPTIONAL_COMPONENTS Runner)

set(QT_QML_GENERATE_QMLLS_INI ON)

qt_add_executable(hello_qmltui main.cpp)
qt_add_qml_module(hello_qmltui
    URI HelloQmlTui
    QML_FILES Main.qml
)
target_link_libraries(hello_qmltui PRIVATE
    Qt6::Core
    Qt6::Qml
    QmlTui::Core
    QmlTui::Controls
)
```

Configure with the installation prefix (and Qt prefix if needed):

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH="/your/prefix;/path/to/Qt/6.x/gcc_64"
cmake --build build
```

When installed to a non-standard prefix, expose the QML module directory at runtime (use `QmlTui_QML_IMPORT_PATH` if your platform installs under `lib64` or a custom `QMLTUI_INSTALL_QMLDIR`):

```sh
QML_IMPORT_PATH=/your/prefix/lib/qml ./build/hello_qmltui
```

### In-Tree vs. Installed Builds

- **`DEPENDENCIES TARGET` ordering**: In `FetchContent` / `add_subdirectory` builds, pass `DEPENDENCIES TARGET QmlTui::Core TARGET QmlTui::Controls` (plus `TARGET QmlTui::Image` when used) to [`qt_add_qml_module()`](https://doc.qt.io/qt-6/qt-add-qml-module.html) so QmlTui's `.qmltypes` and `qmldir` build before `qmlcachegen` and [`qmllint`](https://doc.qt.io/qt-6/qtqml-tooling-qmllint.html). Omit `DEPENDENCIES TARGET` in `find_package(QmlTui)` builds (Qt rejects `IMPORTED` targets there; `find_package(QmlTui)` updates `QT_QML_IMPORT_PATH` automatically). To support both in one `CMakeLists.txt` (as in [`examples/helloworld/`](../examples/helloworld/)), guard on `IMPORTED`:

  ```cmake
  set(app_qml_dependencies)
  get_target_property(qmltui_imported QmlTui::Core IMPORTED)
  if(NOT qmltui_imported)
      list(APPEND app_qml_dependencies
          DEPENDENCIES
              TARGET QmlTui::Core
              TARGET QmlTui::Controls
      )
  endif()

  qt_add_qml_module(hello_qmltui
      URI HelloQmlTui
      QML_FILES Main.qml
      ${app_qml_dependencies}
  )
  ```

- **Exported targets and `COMPONENTS` isolation**: Source and installed builds expose `QmlTui::Core`, `QmlTui::Controls`, `QmlTui::Image`, `QmlTui::Runner`, and `QmlTui::qmltui-runner`. Installed packages split export sets per module, so `find_package(QmlTui 0.6 REQUIRED COMPONENTS Core Controls)` never pulls `Qt6::Gui` or `QmlTui::Image` even when `QmlTui.Image` is installed in the same prefix (omitting `COMPONENTS` loads all installed modules).
- **Windows DLL lookup**: In `FetchContent` shared builds, set `CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"` before `FetchContent_MakeAvailable(QmlTui)` so `QmlTui*.dll` land beside your `.exe`. For installed shared builds, add `<prefix>\bin` and your Qt `bin` directory to `PATH` (with `QML_IMPORT_PATH=<prefix>\lib\qml`), or deploy with [`qt_generate_deploy_qml_app_script()`](https://doc.qt.io/qt-6/qt-generate-deploy-qml-app-script.html) (see [Deployment and LGPL-3.0 Compliance](guides/deployment.md)).

### Static Builds (`BUILD_SHARED_LIBS=OFF`)

Pass `-DBUILD_SHARED_LIBS=OFF` to build static libraries and static QML modules. Static QML plugins link automatically via [`qt_add_qml_module(... STATIC)`](https://doc.qt.io/qt-6/qt-add-qml-module.html) without manually referencing `*plugin` targets or setting `QML_IMPORT_PATH` at runtime. When installing a static build with `QMLTUI_USE_SYSTEM_UTF8PROC=ON`, ensure consumers can resolve `utf8proc` via the same backend (`find_package(utf8proc CONFIG)` or `pkg-config`).

### Multi-File QML Modules and Singletons

Register extra `.qml` types and singletons on your [`qt_add_qml_module()`](https://doc.qt.io/qt-6/qt-add-qml-module.html) target (see Qt's [QML Modules](https://doc.qt.io/qt-6/qtqml-modules-topic.html) and [Defining QML Types](https://doc.qt.io/qt-6/qtqml-documents-definetypes.html) docs):

- **Root-directory components**: Uppercase `.qml` files beside `CMakeLists.txt` (`QML_FILES Main.qml StatusBar.qml`) become directly instantiable types (`StatusBar { ... }`).
- **Subdirectory components**: Under [`QTP0001`](https://doc.qt.io/qt-6/qt-cmake-policy-qtp0001.html) (enabled by [`qt_standard_project_setup(REQUIRES 6.8)`](https://doc.qt.io/qt-6/qt-standard-project-setup.html)), set [`QT_QML_SOURCE_TYPENAME`](https://doc.qt.io/qt-6/cmake-source-file-property-qt-qml-source-typename.html) on subdirectory files for unqualified lookup in `Main.qml`:

  ```cmake
  set_source_files_properties(ui/StatusBar.qml PROPERTIES
      QT_QML_SOURCE_TYPENAME StatusBar
  )
  ```

- **Application singletons**: QmlTui has no global framework theme singleton. Start `Theme.qml` with [`pragma Singleton`](https://doc.qt.io/qt-6/qml-singleton.html) and set [`QT_QML_SINGLETON_TYPE`](https://doc.qt.io/qt-6/cmake-source-file-property-qt-qml-singleton-type.html) before `qt_add_qml_module()`:

  ```cmake
  set_source_files_properties(Theme.qml PROPERTIES
      QT_QML_SINGLETON_TYPE TRUE
  )
  qt_add_qml_module(my_app
      URI MyApp
      QML_FILES Main.qml Theme.qml
      DEPENDENCIES TARGET QmlTui::Core TARGET QmlTui::Controls
  )
  ```

### Offline / Air-Gapped CI and Reproducible Builds

- **System vs. fetched libraries**: By default, CMake downloads a SHA-256-verified release tarball for `utf8proc` (`v2.11.3.tar.gz`) via `FetchContent`. On offline runners, install the system package (CMake `utf8proc` config or `pkg-config` `libutf8proc`) and pass `-DQMLTUI_USE_SYSTEM_UTF8PROC=ON`, or point CMake to a pre-staged source tree with `-DFETCHCONTENT_SOURCE_DIR_UTF8PROC=/path/to/utf8proc`.
- **Deterministic `Qt6::QmlPrivate`**: Because `QMLTUI_ENABLE_PRIVATE_QT=ON` falls back to `OFF` with a warning when private headers are absent, pass `-DQMLTUI_ENABLE_PRIVATE_QT=OFF` explicitly in CI if unused, or ensure Qt 6 QML private headers are installed in your Qt kit.

## Repository Test and Benchmark Builds

To build tests and examples from a QmlTui source checkout (see [Examples and Recipes](examples.md) for `qmltui_gallery` options):

```sh
cmake -S . -B build -DQMLTUI_BUILD_TESTS=ON -DQMLTUI_BUILD_EXAMPLES=ON
cmake --build build
ctest --test-dir build -LE Demo --output-on-failure
```

To build and run the Release benchmark suite (`benchmark_render`, `benchmark_view_compare`, `benchmark_table_view`, `benchmark_view_phases`, `benchmark_runtime`, `benchmark_startup_qmltui`, and optional `benchmark_startup_qtquick`; see [Performance and Benchmarks](guides/performance.md)):

```sh
./scripts/run_benchmarks.py --configure --build \
  --output build-bench/benchmarks.json
```

Or configure and build the Release benchmark targets directly with CMake:

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release \
  -DQMLTUI_BUILD_TESTS=OFF -DQMLTUI_BUILD_EXAMPLES=OFF -DQMLTUI_BUILD_BENCHMARKS=ON
cmake --build build-release
```

## CMake Options and Environment Variables

### Top-Level CMake Options

| Option | Default | Description |
| :--- | :--- | :--- |
| `QMLTUI_BUILD_EXAMPLES` | `ON` (top-level) | Build gallery and recipe executables (`OFF` when consumed via `FetchContent` or under Emscripten) |
| `QMLTUI_BUILD_TESTS` | `ON` (top-level) | Build unit tests (`Qt6::Test`) and enable `Runner` scenarios (`OFF` under `FetchContent` or Emscripten) |
| `QMLTUI_BUILD_BENCHMARKS` | `ON` (top-level) | Build performance benchmark executables (`OFF` under `FetchContent` or Emscripten) |
| `QMLTUI_ENABLE_PRIVATE_QT` | `ON` (auto) | Enable `Behavior` and binding-aware `PropertyChanges` via `Qt6::QmlPrivate` (warns if missing unless `OFF`) |
| `QMLTUI_ENABLE_IMAGE` | `OFF` | Build `QmlTui.Image` (`Qt6::Gui`, `Qt6::Network`) |
| `QMLTUI_ENABLE_RUNNER` | `ON` (top-level or `BUILD_TESTING=ON`) | Build and install `QmlTui::Runner` and `qmltui-runner` (pass `-DQMLTUI_ENABLE_RUNNER=OFF` on top-level release installs if unneeded) |
| `QMLTUI_ENABLE_COVERAGE` | `OFF` | Instrument targets for Clang source-based coverage |
| `QMLTUI_INSTALL` | `ON` (top-level only) | Generate `cmake --install` rules for QmlTui (`OFF` automatically when consumed via `FetchContent` / `add_subdirectory` so app installs do not include QmlTui development headers) |
| `QMLTUI_INSTALL_QMLDIR` | `${CMAKE_INSTALL_LIBDIR}/qml` | Install path for QmlTui QML modules |
| `QMLTUI_INSTALL_DOCDIR` | `${CMAKE_INSTALL_DATADIR}/doc/QmlTui` | Install path for QmlTui license and third-party notices (exposed to consumers as `QmlTui_DOC_DIR` and `QmlTui_LICENSE_FILES`) |
| `QMLTUI_USE_SYSTEM_UTF8PROC` | `OFF` | Link system `utf8proc` (`find_package(utf8proc CONFIG)` first, then `pkg-config` `libutf8proc`) instead of `FetchContent` |
| `QMLTUI_WASM_INITIAL_MEMORY` | `""` (Qt default: `50MB`) | Optional Emscripten `INITIAL_MEMORY` override for [browser demo builds](guides/webassembly.md) (`qmltui_wasm_app()`) |
| `QMLTUI_BUILD_WIDGETS_REFERENCE` | `ON` (when examples enabled & `Qt6::Widgets` found) | Build `qmltui_standard_item_delegate_widgets` side-by-side Qt Widgets comparison target |

### Runtime Environment Variables

| Variable | Values / Units | Description |
| :--- | :--- | :--- |
| `NO_COLOR` | non-empty | Disable ANSI color output (`ColorDepth::Mono`) |
| `QMLTUI_COLOR_DEPTH` | `mono`/`none`/`0`, `16`/`basic`/`ansi`, `256`/`indexed`, `truecolor`/`24bit`/`rgb` | Override detected terminal color depth |
| `QMLTUI_MAX_FPS` | integer `>= 0` (`0` = uncapped) | Maximum render frame rate (default `60`; uncapped `0` during `Runner` sessions) |
| `QMLTUI_LOG_FILE` | file path | Stream `qDebug` / `qWarning` / `console.log()` lines unbuffered to `<path>` alongside normal presentation (including during `Terminal.AltScreen`) |
| `QMLTUI_FRAME_STATS` | `1` / non-empty | Log per-frame render timing and byte statistics via `qmltui.frames` `qCDebug` (routed through `QtMessageRouting`; pair with `QMLTUI_LOG_FILE` or redirected `stderr` in `AltScreen`) |
| `QMLTUI_DEBUG_PAINT_DIRTY` | `1` / non-empty | Warn when an `Item` calls `markDirty()` inside `paint()` |
| `QMLTUI_OUTPUT_QUEUE_LIMIT` | bytes (`>= 0`, default `262144`) | Max queued async terminal output before backpressure defers rendering |
| `QMLTUI_SCROLLBACK_QUEUE_LIMIT` | bytes (`>= 0`, default `1048576`) | Max pending `Scrollback` ANSI/UTF-8 bytes queued in the session before submissions are rejected |
| `QMLTUI_SCROLLBACK_HISTORY_ROWS` | integer `>= 0` (default `5000`) | Max committed `Inline` scrollback rows retained in memory during `Runner` test sessions (interactive sessions do not retain history in memory) |
| `QMLTUI_ESCAPE_TIMEOUT_MS` | ms (default `50`) | Timeout before a lone `ESC` byte dispatches as `Qt::Key_Escape` |
| `QMLTUI_QUERY_TIMEOUT_MS` | ms (default `100`, `0` = disable queries) | Timeout for terminal capability and OSC color queries (`0` suppresses startup/resize escape queries) |
| `QMLTUI_SYNC_OUTPUT` | `0`, `1` | Force-disable (`0`) or force-enable (`1`) DEC mode 2026 synchronized output |
| `QMLTUI_KITTY_KEYBOARD` | `0`/`false`/`off` | Opt out of Kitty keyboard protocol negotiation (opt-out only; truthy values do not force negotiation on unsupported terminals) |
| `QMLTUI_KITTY_GRAPHICS` | `0`/`false`/`off` | Opt out of Kitty graphics protocol detection (opt-out only; truthy values do not force Kitty graphics on unsupported terminals) |
