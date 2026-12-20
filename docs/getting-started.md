# Getting Started

Build a standalone QmlTui terminal application with CMake, bind a C++ `QObject` to QML with `QML_ELEMENT`, and verify rendered terminal frames headlessly in CTest with `Runner`.

> [!TIP]
> **Prefer a ready-to-run starter repo?** Create a project from **[`qmltui/template`](https://github.com/qmltui/template)** ([Use this template](https://github.com/qmltui/template/generate)) with `find_package` + `FetchContent`, `CMakePresets.json`, `QmlTui.Controls`, a C++ controller, `Runner` tests, editor configs, and CI.

For `find_package(QmlTui)` installation, optional tooling (`Runner`), CMake options, and runtime environment variables, see [Build Configuration and Installation](build-configuration.md). For tiling workspaces (`QmlTui.Dock`), raster images (`QmlTui.Image`), and other add-ons, see [Official Add-on Modules](addons.md).

## Prerequisites

- **CMake 3.21+**, **Ninja** (recommended), and a **C++17** compiler
- **Qt 6.8+** (tested through Qt 6.12) with **`Core`** and **`Qml`** — install Qt using the official [Get and Install Qt](https://doc.qt.io/qt-6/get-and-install-qt.html) documentation. Optional features require `QmlPrivate` (`Behavior`) or `Test` (repository unit tests).

Pass `-DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.x/<kit>` to CMake if CMake cannot find Qt 6.8+ automatically (for example, with a Qt Online Installer kit or to override an older system Qt). On Windows, run applications in **Windows Terminal** or another modern ConPTY terminal (standalone/legacy `conhost.exe` is not targeted).

## Key Concepts

QmlTui builds on **[Qt QML](https://doc.qt.io/qt-6/qtqml-index.html)** — refer to Qt's documentation for [QML syntax](https://doc.qt.io/qt-6/qmlreference.html), [property bindings](https://doc.qt.io/qt-6/qtqml-syntax-propertybinding.html), and [C++ integration](https://doc.qt.io/qt-6/qtqml-cppintegration-overview.html). Four essentials for QmlTui apps:

- **Retained scene graph**: Declare your UI once in `.qml`. [Property bindings](https://doc.qt.io/qt-6/qtqml-syntax-propertybinding.html) (`text: "Count: " + controller.count`) mark only affected items dirty and emit minimal ANSI cell diffs.
- **[`pragma ComponentBehavior: Bound`](https://doc.qt.io/qt-6/qtqml-documents-structure.html#componentbehavior)**: Recommended in modern Qt 6 QML (optional, not required) for strict lexical scoping, better `qmllint` diagnostics, and QmlTui's fast virtualized view delegate path.
- **[`qt_add_qml_module(...)`](https://doc.qt.io/qt-6/qt-add-qml-module.html)**: Compiles `.qml` files and C++ [`QML_ELEMENT`](https://doc.qt.io/qt-6/qtqml-cppintegration-definetypes.html) types into your binary and generates a `<target>_qmllint` target.
- **Headless Qt**: Runs on [`QCoreApplication`](https://doc.qt.io/qt-6/qcoreapplication.html) and [`QQmlApplicationEngine`](https://doc.qt.io/qt-6/qqmlapplicationengine.html) (`Qt6::Core` + `Qt6::Qml`) — never import `QtQuick`, and `Qt6::Gui` is never linked by core `QmlTui`.

Already familiar with Qt Quick? See [Migrating from Qt Quick](guides/migrating-from-qt-quick.md).

## Step 1: Create a Standalone Application

Create a new directory with the following three files (for a minimal `QmlTui::Core`-only example without `QmlTui.Controls`, see [`examples/helloworld/`](../examples/helloworld/)).

### 1. `CMakeLists.txt`

`FetchContent` downloads and builds QmlTui alongside your executable. `include(CTest)` enables `BUILD_TESTING` so `QmlTui::Runner` is available for Step 3 (`-DBUILD_TESTING=OFF` omits it for production builds):

```cmake
cmake_minimum_required(VERSION 3.21)
project(hello_qmltui LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Place executables and FetchContent shared libraries (QmlTui*.dll on Windows,
# plus qmltui-runner) in a single bin/ directory.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Qml)
qt_standard_project_setup(REQUIRES 6.8)
include(CTest)

include(FetchContent)
FetchContent_Declare(
    QmlTui
    GIT_REPOSITORY https://github.com/qmltui/qmltui.git
    GIT_TAG        main # Pin a release tag (e.g. v0.7.0) once published
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(QmlTui)

set(QT_QML_GENERATE_QMLLS_INI ON)

qt_add_executable(hello_qmltui main.cpp)
qt_add_qml_module(hello_qmltui
    URI HelloQmlTui
    QML_FILES Main.qml
    DEPENDENCIES
        TARGET QmlTui::Core
        TARGET QmlTui::Controls
)
target_link_libraries(hello_qmltui PRIVATE
    Qt6::Core
    Qt6::Qml
    QmlTui::Core
    QmlTui::Controls
)
```

[`QT_QML_GENERATE_QMLLS_INI`](https://doc.qt.io/qt-6/cmake-variable-qt-qml-generate-qmlls-ini.html) enables [`qmlls`](https://doc.qt.io/qt-6/qtqml-tooling-qmlls.html) autocomplete, `CMAKE_EXPORT_COMPILE_COMMANDS` writes `compile_commands.json` for `clangd`, and `DEPENDENCIES TARGET` orders QmlTui's `.qmltypes` generation before [`qmllint`](https://doc.qt.io/qt-6/qtqml-tooling-qmllint.html) in `FetchContent` builds (omit `DEPENDENCIES TARGET` when using `find_package(QmlTui)`; see [Build Configuration and Installation](build-configuration.md)).

### 2. `main.cpp`

```cpp
#include <QCoreApplication>
#include <QQmlApplicationEngine>

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    QQmlApplicationEngine engine;
    engine.loadFromModule("HelloQmlTui", "Main");
    if (engine.rootObjects().isEmpty()) {
        return -1;
    }
    return app.exec();
}
```

### 3. `Main.qml`

A root `Terminal` does not auto-bind `Q` or `Escape` to exit, so provide an explicit keyboard quit handler:

```qml
pragma ComponentBehavior: Bound
import QtQml
import QmlTui
import QmlTui.Controls

Terminal {
    id: root
    property int clicks: 0

    color: "#0d1117"

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Q || event.key === Qt.Key_Escape) {
            event.accepted = true;
            Qt.quit();
        }
    }

    Column {
        anchors.centerIn: parent
        spacing: 1

        Text {
            text: "Welcome to QmlTui"
            color: "cyan"
            bold: true
        }

        Button {
            text: "Press Enter, or Q to quit"
            focus: true
            onClicked: root.clicks++
        }

        Text {
            text: root.clicks === 0 ? "Status: ready" : "Status: clicked " + root.clicks + " time(s)"
            color: "magenta"
        }
    }
}
```

### 4. Build and Run

```sh
# When CMake finds Qt 6.8+ automatically (e.g. system Qt):
cmake -S . -B build -G Ninja

# Or point CMake at a specific Qt 6.8+ kit:
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.x/<kit>

cmake --build build --parallel
./build/bin/hello_qmltui
```

On multi-config generators without `-G Ninja` (such as Visual Studio), run `.\build\bin\Debug\hello_qmltui.exe`.

The terminal switches to the alternate screen and renders (a focused `Button` draws a double-line border):

```text
Welcome to QmlTui

╔═══════════════════════════╗
║ Press Enter, or Q to quit ║
╚═══════════════════════════╝

Status: ready
```

Press **Enter** or **Space** to activate the button, and **Q** or **Escape** to quit.

> [!TIP]
> **Windows DLLs & `.gitignore`**: `CMAKE_RUNTIME_OUTPUT_DIRECTORY` places `QmlTui*.dll` alongside `hello_qmltui.exe`, so only your Qt kit's `bin` directory needs to be on `PATH`. Ignore `build/`, `.qmlls.ini`, `.qmltui/`, and `*.log` in git (generated `jsconfig.json` in Step 3 is safe to commit).

## Step 2: Bind a C++ `QObject` and Add Reusable QML Components

Expose C++ state and methods to QML using [`QML_ELEMENT`](https://doc.qt.io/qt-6/qtqml-cppintegration-definetypes.html), [`Q_PROPERTY` / `Q_INVOKABLE`](https://doc.qt.io/qt-6/qtqml-cppintegration-exposecppattributes.html), and `SOURCES` in [`qt_add_qml_module()`](https://doc.qt.io/qt-6/qt-add-qml-module.html). Do not mark `QML_ELEMENT` classes `final` (Qt's QML type registration subclasses them internally).

### 1. `AppController.h`

Create `AppController.h` next to `main.cpp`:

```cpp
#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

class AppController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(QString status READ status NOTIFY countChanged)

public:
    using QObject::QObject;

    int count() const { return m_count; }
    QString status() const {
        return m_count == 0 ? QStringLiteral("Status: ready")
                            : QStringLiteral("Status: clicked %1 time(s)").arg(m_count);
    }

    Q_INVOKABLE void increment() {
        ++m_count;
        emit countChanged();
    }

    Q_INVOKABLE void reset() {
        if (m_count == 0) return;
        m_count = 0;
        emit countChanged();
    }

signals:
    void countChanged();

private:
    int m_count = 0;
};
```

### 2. Register `SOURCES` in `CMakeLists.txt`

Add `SOURCES AppController.h` to `qt_add_qml_module()`:

```cmake
qt_add_qml_module(hello_qmltui
    URI HelloQmlTui
    SOURCES AppController.h
    QML_FILES Main.qml
    DEPENDENCIES
        TARGET QmlTui::Core
        TARGET QmlTui::Controls
)
```

### 3. Bind `AppController` in `Main.qml`

Types registered in `URI HelloQmlTui` are automatically visible to `.qml` files in the same module without a self-import:

<!-- check-docs: ignore -->
```qml no-playground
pragma ComponentBehavior: Bound
import QtQml
import QmlTui
import QmlTui.Controls

Terminal {
    id: root
    color: "#0d1117"

    AppController {
        id: controller
    }

    Shortcut {
        sequence: "Ctrl+R"
        onActivated: controller.reset()
    }

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Q || event.key === Qt.Key_Escape) {
            event.accepted = true;
            Qt.quit();
        }
    }

    Column {
        anchors.centerIn: parent
        spacing: 1

        Text {
            text: "Welcome to QmlTui"
            color: "cyan"
            bold: true
        }

        Button {
            text: "Increment (+1)"
            focus: true
            onClicked: controller.increment()
        }

        Text {
            text: controller.status + "  (Ctrl+R to reset)"
            color: "magenta"
        }
    }
}
```

Rebuild with `cmake --build build --parallel` and run `./build/bin/hello_qmltui`. Pressing **Enter** or **Space** calls `AppController::increment()` and updates the bound `Text` automatically; **Ctrl+R** resets the counter.

### Adding Reusable QML Components

Create an uppercase `.qml` file (such as `StatusBar.qml`) next to `CMakeLists.txt` and add it to `QML_FILES` to define a [reusable QML type](https://doc.qt.io/qt-6/qtqml-documents-definetypes.html) (`StatusBar { ... }`). For subdirectory components or [`pragma Singleton`](https://doc.qt.io/qt-6/qml-singleton.html) themes, see [Multi-File QML Modules and Singletons](build-configuration.md#multi-file-qml-modules-and-singletons). For C++ [`QAbstractItemModel`](https://doc.qt.io/qt-6/qabstractitemmodel.html) / [`QSortFilterProxyModel`](https://doc.qt.io/qt-6/qsortfilterproxymodel.html) views, see [Models in QmlTui Views](guides/models.md).

## Step 3: Add a Headless `Runner` Test

Verify your application's rendered terminal frames in CTest without needing an interactive TTY.

### 1. `test_hello.js`

Create `test_hello.js` next to `CMakeLists.txt`:

```javascript
/** @param {Runner} app */
function main(app) {
    app.expectText("Welcome to QmlTui");
    app.expectText("Status: ready");

    app.press("Enter");
    app.expectText("Status: clicked 1 time(s)");

    app.press("r", ["Ctrl"]);
    app.expectText("Status: ready");
}
```

### 2. Register the Scenario in `CMakeLists.txt`

Append the `Runner` block to the end of `CMakeLists.txt`:

```cmake
if(BUILD_TESTING AND TARGET QmlTui::Runner)
    target_link_libraries(hello_qmltui PRIVATE QmlTui::Runner)
    qmltui_scenario_editor_support()
    qmltui_add_scenario(
        NAME hello_qmltui_smoke
        TARGET hello_qmltui
        SCRIPT test_hello.js
        COLUMNS 64
        ROWS 16
        CLOCK VIRTUAL
    )
endif()
```

### 3. Run CTest and Visual Probes

```sh
cmake --build build --parallel
ctest --test-dir build --output-on-failure

# Optional: sweep 60x18 / 80x24 / 120x36 viewports with 0-based rulers and idle-budget check:
./build/bin/qmltui-runner --clock virtual --sweep --idle-ms 300 --ruler -- ./build/bin/hello_qmltui
```

`Runner` runs `hello_qmltui` on an in-memory terminal backend without affecting normal interactive startup. See [Testing and Recording with Runner](guides/testing.md) and [Agentic Development Loop](guides/agentic-development.md) for snapshots, `.cast` recording, and visual audits.

## Explore the Component Gallery (Optional)

Preview all 72 built-in types online in the [Component Gallery](https://qmltui.github.io/playground.html?mode=gallery) and [Live Playground](https://qmltui.github.io/playground.html), or build `qmltui_gallery` locally (42 interactive demos):

```sh
git clone https://github.com/qmltui/qmltui.git
cd qmltui
cmake -S . -B build -G Ninja \
  -DQMLTUI_BUILD_EXAMPLES=ON \
  -DQMLTUI_BUILD_TESTS=OFF \
  -DQMLTUI_BUILD_BENCHMARKS=OFF
cmake --build build --target qmltui_gallery
./build/examples/gallery/qmltui_gallery
```

## Troubleshooting

| Symptom | Cause and Fix |
| :--- | :--- |
| `Could not find a package configuration file provided by "Qt6" (requested version 6.8)` | Pass `-DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.x/<kit>` when configuring CMake. |
| Type conflicts or `QQuickItem` errors when loading QML | Remove `import QtQuick`; use `import QmlTui` (which re-exports `QtQml`) and `import QmlTui.Controls`. |
| Items clip off-screen (`width: 400`, `height: 300`) | Coordinates are integer character cells (`80x24`), not pixels. |
| `Keys.onPressed` never fires on a custom `Item` or `Rectangle` | Plain `Item` and `Rectangle` default to `Qt.NoFocus`; set `focusPolicy: Qt.StrongFocus` and `focus: true`. |
| `console.log()` output appears only after quitting | `Terminal.AltScreen` buffers TTY `stderr` until exit to avoid corrupting frames. Set `QMLTUI_LOG_FILE=debug.log` (PowerShell: `$env:QMLTUI_LOG_FILE="debug.log"`) or redirect `2> debug.log`. |

## Next Steps

- **[Layouts & Cell Geometry](guides/layouts.md)**, **[Input & Focus](guides/input-and-focus.md)**, **[Styling & Colors](guides/styling-and-colors.md)**, and **[Models in QmlTui Views](guides/models.md)**: Core UI primitives, focus chains, terminal colors, and C++ model views.
- **[Editor and IDE Setup](guides/editor-setup.md)**: `qmlls`, `qmllint`, `qmlformat`, and `Runner` scenario autocomplete.
- **[Build Configuration and Installation](build-configuration.md)**: `find_package(QmlTui)`, multi-file modules, optional modules, and CMake/env options.
- **[Guides](guides/index.md)** & **[Examples and Recipes](examples.md)**: Task guides, copyable recipes, and showcase apps in [qmltui/apps](https://github.com/qmltui/apps).
- **[Qt QML Documentation](https://doc.qt.io/qt-6/qtqml-index.html)**: Official reference for QML syntax, bindings, signals, modules, and C++ integration.
