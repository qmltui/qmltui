# Deployment and LGPL-3.0 Compliance

This guide explains how to package and ship QmlTui applications across desktop platforms (Linux, Windows, macOS), embedded Linux (Yocto / OpenEmbedded), and Python (`PySide6`) while meeting QmlTui's and Qt 6's `LGPL-3.0-only` obligations.

> This guide summarizes practical engineering steps for open-source distribution and is not legal advice. Review your specific distribution model with legal counsel when shipping proprietary products.

## Deployment Models at a Glance

| Target / Model | Linking | Open-Source License Path | Best Fit |
| :--- | :--- | :--- | :--- |
| **Desktop / Server bundle** (Linux, Windows, macOS) | Shared (`BUILD_SHARED_LIBS=ON`) | `LGPL-3.0-only` (Qt 6 + QmlTui) | Proprietary or open-source CLI/TUI apps shipped as archives, installers, or AppImages |
| **Embedded Linux / Yocto** (`qmltui/meta-qmltui`) | Shared (`meta-qt6` + `meta-qmltui`) | `LGPL-3.0-only` (unlocked rootfs / Installation Information) | Headless appliances, industrial HMIs, telecom gear, SSH/serial service consoles |
| **Linux distro / container** | Shared against system Qt 6.8+ | `LGPL-3.0-only` | Controlled Linux servers, containers, `.deb` / `.rpm` packages |
| **Python (`PySide6`)** | Shared (`PySide6-Essentials` + public-Qt QmlTui plugins) | `LGPL-3.0-only` | Python CLI/TUI apps without custom C++ bindings |
| **Static binary** (`BUILD_SHARED_LIBS=OFF`) | Static | `LGPL-3.0-only` **only** if shipping relinkable object files (§4(d)(0)) | Open-source apps, or commercial Qt + alternative licensing |

---

## LGPL-3.0-only Compliance Checklist

QmlTui's library code (`src/`, `tests/`, `tools/`) is licensed under **`LGPL-3.0-only`**. Its core dependencies (`Qt6::Core`, `Qt6::Qml`, and `Qt6::Network` pulled by `Qt6::Qml`; plus `Qt6::Gui` if your app adds the [`QmlTui.Image`](../addons.md#qmltui-image) add-on) are separately licensed by The Qt Company under `LGPL-3.0-only` / `GPL-3.0-only` or commercial Qt terms.

- **Internal-only tools (never distributed outside your organization):** LGPL-3.0 distribution obligations do not trigger until binaries are conveyed to external recipients.
- **External distribution of proprietary apps under `LGPL-3.0-only`:**
  1. **Use shared libraries (`BUILD_SHARED_LIBS=ON`):** Link `QmlTuiCore`, `QmlTuiControls` (and optional `QmlTuiImage`) as shared libraries alongside shared Qt 6 libraries so end users can swap in compatible modified builds. Your application's own compiled QML and C++ remain in your executable under your own license.
  2. **Omit test tooling from production builds:** Configure release builds with `-DBUILD_TESTING=OFF` (and `-DQMLTUI_ENABLE_RUNNER=OFF` for standalone QmlTui installs) so the static `QmlTui::Runner` test library is never linked into shipped binaries.
  3. **Ship prominent notices and full license texts:**
     - State in your documentation, installer, or `--version` / `--licenses` output that the application uses **QmlTui** and **Qt 6** under `LGPL-3.0-only`, preserving copyright notices.
     - Include QmlTui's `LICENSE.md`, `THIRD-PARTY.md`, and `LICENSES/LGPL-3.0-only.txt` (and `utf8proc-LICENSE` when using bundled `utf8proc`). QmlTui's [`LICENSES/LGPL-3.0-only.txt`](../../LICENSES/LGPL-3.0-only.txt) already contains **both** the GNU LGPL v3 and the complete verbatim GNU GPL v3 text required by LGPLv3 §4(b).
     - Include Qt 6's LGPL-3.0 notice and third-party attributions (for example, the Unicode/ICU license notice when bundling Qt's `libicu*` libraries on Linux).
     - Include `BSD-3-Clause` (and upstream third-party) notices for any official QmlTui add-ons you link (`QmlTui.Dock`, `QmlTui.Markdown` + `md4qt`, `QmlTui.Charts`, `QmlTui.PtyView` + `libvterm`, `QmlTui.Image`, `QmlTui.TVision`).
  4. **Make Corresponding Source and build settings available:** Provide the exact source code (or a download URL / 3-year written offer) for the Qt 6 and QmlTui revisions you shipped—including any patches—along with the compiler ABI, Qt version, and `QMLTUI_ENABLE_PRIVATE_QT` (`ON` or `OFF`) setting needed to rebuild drop-in replacement libraries.
  5. **Do not block library replacement or debugging:**
     - Your EULA must not forbid reverse engineering for debugging modifications to QmlTui or Qt (LGPLv3 §4(d)).
     - On consumer hardware ("User Products"), locked-down firmware/bootloaders must not prevent users from installing modified LGPL libraries without providing Installation Information (LGPLv3 §6).
- **Static linking:** Distributing a closed-source static binary under LGPLv3 requires supplying relinkable object files (`.o`/`.a`) and build instructions for your application (§4(d)(0)) so recipients can relink against modified QmlTui and Qt. *(Optional WebAssembly browser demo builds also link open-source Qt statically under GPLv3; see [Browser Demos (WebAssembly)](webassembly.md) and [`LICENSE.md`](../../LICENSE.md).)*
- **Need different licensing terms?** QmlTui is open source under `LGPL-3.0-only`. If your project requires different licensing terms, please reach out via [GitHub](https://github.com/qmltui/qmltui) (or via the maintainer contact listed on GitHub).

---

## Packaging Desktop Apps with CMake

The recommended cross-platform setup uses CMake `install()` rules with Qt 6's [`qt_generate_deploy_qml_app_script()`](https://doc.qt.io/qt-6/qt-generate-deploy-qml-app-script.html) (see [Deploying Qt Applications](https://doc.qt.io/qt-6/deployment.html) and [Using `qt.conf`](https://doc.qt.io/qt-6/qt-conf.html)). This setup is preconfigured in **[`qmltui/template`](https://github.com/qmltui/template)**.

When consuming QmlTui via `FetchContent`, QmlTui automatically sets `QMLTUI_INSTALL=OFF` (because `PROJECT_IS_TOP_LEVEL` is false), preventing QmlTui's C++ headers and `lib/cmake/QmlTui` files from leaking into your app's deployment directory. Both `FetchContent` and `find_package(QmlTui)` expose `QmlTui_LICENSE_FILES` so your install step bundles QmlTui's notices automatically.

### `CMakeLists.txt` Deployment Block

```cmake
include(GNUInstallDirs)

# Bundle runtime libraries by default on native shared desktop builds.
# Automatically disabled for cross-compiles (such as Yocto), Emscripten, and static Qt.
set(_my_app_default_deploy ON)
if(EMSCRIPTEN OR CMAKE_CROSSCOMPILING OR NOT QT6_IS_SHARED_LIBS_BUILD)
    set(_my_app_default_deploy OFF)
endif()
option(MY_APP_DEPLOY_RUNTIME
    "Bundle Qt and QmlTui runtime dependencies during cmake --install"
    ${_my_app_default_deploy}
)
unset(_my_app_default_deploy)

if(NOT EMSCRIPTEN)
    if(NOT CMAKE_SKIP_INSTALL_RPATH AND NOT CMAKE_SKIP_RPATH)
        if(APPLE)
            set_target_properties(my_app PROPERTIES
                INSTALL_RPATH "@executable_path/../${CMAKE_INSTALL_LIBDIR}"
            )
        elseif(UNIX)
            set_target_properties(my_app PROPERTIES
                INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"
            )
        endif()
    endif()

    install(TARGETS my_app
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    )

    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/my_app"
    )
    if(QmlTui_LICENSE_FILES)
        install(FILES ${QmlTui_LICENSE_FILES}
            DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/QmlTui"
        )
    endif()

    if(MY_APP_DEPLOY_RUNTIME)
        set(_my_app_deploy_extra_args)
        if(Qt6_VERSION VERSION_GREATER_EQUAL "6.10.0")
            # NO_PLUGINS + EXCLUDE_PLUGIN_TYPES qmltooling (Qt 6.10+) avoids
            # qmltooling pulling Qt6::Gui/Qt6::Quick into headless terminal
            # bundles (QML modules like QmlTui are still deployed). If using
            # QmlTui::Image or HTTPS TLS, drop NO_PLUGINS and keep
            # EXCLUDE_PLUGIN_TYPES qmltooling.
            list(APPEND _my_app_deploy_extra_args
                NO_PLUGINS
                EXCLUDE_PLUGIN_TYPES qmltooling
            )
        elseif(WIN32)
            # Qt 6.8-6.9 lacks NO_PLUGINS / EXCLUDE_PLUGIN_TYPES on
            # qt_generate_deploy_qml_app_script(); skip qmltooling directly in
            # windeployqt so it does not pull Qt6Gui or demand a platform plugin.
            list(APPEND _my_app_deploy_extra_args
                DEPLOY_TOOL_OPTIONS
                    --skip-plugin-types qmltooling,networkinformation,tls
                    --no-plugins
                    --no-opengl-sw
                    --no-system-d3d-compiler
            )
        endif()
        if(UNIX AND NOT APPLE)
            list(APPEND _my_app_deploy_extra_args
                PRE_EXCLUDE_REGEXES
                    "^ld-linux"
                    "^libc[.]so"
                    "^libm[.]so"
                    "^libdl[.]so"
                    "^libpthread[.]so"
                    "^librt[.]so"
                    "^libresolv[.]so"
            )
        endif()

        qt_generate_deploy_qml_app_script(
            TARGET my_app
            OUTPUT_SCRIPT deploy_script
            NO_TRANSLATIONS
            NO_UNSUPPORTED_PLATFORM_ERROR
            DEPLOY_USER_QML_MODULES_ON_UNSUPPORTED_PLATFORM
            ${_my_app_deploy_extra_args}
        )
        unset(_my_app_deploy_extra_args)
        install(SCRIPT "${deploy_script}")
    endif()
endif()
```

Build and stage a relocatable deployment directory:

```sh
cmake -S . -B build-release -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=OFF \
  -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.x/gcc_64
cmake --build build-release --parallel
cmake --install build-release --prefix "$PWD/dist"
```

*(Always pass an absolute `--prefix` path such as `"$PWD/dist"` on POSIX or `"$PWD\dist"` in PowerShell; Qt 6.8's `qt_deploy_qt_conf()` rejects relative prefixes.)*

Why those flags matter:
- **`NO_PLUGINS` (Qt 6.10+, important for headless TUIs)**: Skips Qt's C++ plugin types while still deploying QmlTui and QtQml QML modules via `qt_deploy_qml_imports()`. Without `NO_PLUGINS` (or `EXCLUDE_PLUGIN_TYPES qmltooling`) on Qt 6.10+, Qt's QML debugger/profiler plugins (`libqmldbg_quickprofiler`, `libqmldbg_quick3dprofiler`) transitively drag `Qt6::Gui`, `Qt6::Quick`, and display-server plugins into a headless terminal bundle. Guarding it on `Qt6_VERSION >= 6.10.0` keeps compatibility with Qt 6.8–6.9. If your app links the `QmlTui::Image` add-on or HTTPS TLS on Qt 6.10+, replace `NO_PLUGINS` with `EXCLUDE_PLUGIN_TYPES qmltooling`.
- **`PRE_EXCLUDE_REGEXES` (Linux)**: When deploying against distro-installed Qt under `/usr`, Qt's deploy script cannot ignore `/usr/lib`; excluding `ld-linux` and core glibc libraries (`libc`, `libm`, `libdl`, `libpthread`, `librt`, `libresolv`) prevents non-portable host C runtime libraries from being bundled into `dist/lib/`.
- **`NO_TRANSLATIONS`**: Terminal apps rarely ship Qt's GUI widget translation catalogs; omitting them keeps bundles smaller.
- **`NO_UNSUPPORTED_PLATFORM_ERROR`**: Prevents configure failures on non-bundle macOS CLI executables, static Qt builds, and cross-compiled targets (like Yocto).
- **`DEPLOY_USER_QML_MODULES_ON_UNSUPPORTED_PLATFORM`**: Still copies QmlTui's `qmldir` and plugin libraries into the QML directory on platforms where Qt skips automated runtime library copying (such as non-bundle macOS CLIs).
- **`MY_APP_DEPLOY_RUNTIME=OFF`**: Pass this when packaging against system-installed Qt and QmlTui (for example in a Linux distro package or Yocto recipe, where `CMAKE_CROSSCOMPILING` disables it automatically).

---

## Platform-Specific Notes

### Linux

Running `cmake --install build-release --prefix "$PWD/dist"` against a standalone Qt 6.8+ kit produces a relocatable bundle:

```text
dist/
├── bin/
│   ├── my_app                        # RUNPATH = $ORIGIN/../lib
│   └── qt.conf                       # Generated automatically (Prefix=.., QmlImports=qml)
├── lib/
│   ├── libQmlTuiCore.so.0.7(.0)
│   ├── libQmlTuiControls.so.0.7(.0)
│   ├── libQt6Core.so.6
│   ├── libQt6Qml.so.6
│   ├── libQt6Network.so.6
│   └── libicu*.so.*                  # Present when bundling official Qt Linux binaries
├── qml/
│   ├── QtQml/...                     # Copied if your app imports QtQml sub-modules
│   └── QmlTui/
│       ├── qmldir
│       ├── libQmlTuiCoreplugin.so    # RUNPATH rewritten to ../../lib
│       └── Controls/
│           ├── qmldir
│           ├── libQmlTuiControlsplugin.so
│           └── *.qml
└── share/
    └── licenses/
        ├── my_app/LICENSE
        └── QmlTui/
            ├── LICENSE.md
            ├── THIRD-PARTY.md
            ├── LGPL-3.0-only.txt
            └── utf8proc-LICENSE      # Present when QMLTUI_USE_SYSTEM_UTF8PROC=OFF
```

- **System Qt (`/usr/lib`) vs. standalone Qt:** On Linux, standalone Qt kits (such as `/opt/Qt/6.8.x/gcc_64`) install QML modules under `dist/qml/` and ignore `/usr/lib` automatically via `QT_DEPLOY_IGNORED_LIB_DIRS`. Distro-installed Qt under `/usr` (for example Arch Linux) may place QML modules under `dist/lib/qt6/qml/` (matching `qt.conf`'s generated `QmlImports` entry) and relies on the `PRE_EXCLUDE_REGEXES` list above to avoid bundling `libc.so` or `ld-linux`.
- **`QMLTUI_ENABLE_PRIVATE_QT` ABI portability:** If you bundle your own Qt 6.x libraries inside `dist/lib/`, keeping `QMLTUI_ENABLE_PRIVATE_QT=ON` is safe because you control the exact Qt minor release. If you link against **system Qt** across Linux distributions, build with `-DQMLTUI_ENABLE_PRIVATE_QT=OFF` so your binary remains compatible across Qt 6 minor upgrades (see [Qt Version Compatibility and Private Qt ABI](../build-configuration.md#qt-version-compatibility-and-private-qt-abi)).

### Windows

On Windows with shared Qt 6.8+, [`qt_generate_deploy_qml_app_script()`](https://doc.qt.io/qt-6/qt-generate-deploy-qml-app-script.html) invokes [`windeployqt`](https://doc.qt.io/qt-6/windows-deployment.html) automatically during `cmake --install`:

- Copies `Qt6Core.dll`, `Qt6Qml.dll`, `Qt6Network.dll`, `QmlTuiCore.dll`, and `QmlTuiControls.dll` next to `dist/bin/my_app.exe`.
- Copies `qml/QmlTui/` (and any used `QtQml` plugins) into `dist/qml/` and generates `dist/bin/qt.conf`.
- If you prefer shipping the Visual C++ Redistributable installer separately rather than copying MSVC runtime DLLs into `bin/`, add `NO_COMPILER_RUNTIME` to `qt_generate_deploy_qml_app_script()`.

### macOS (Non-Bundle CLI Executables)

Qt's `qt_generate_deploy_qml_app_script()` only invokes `macdeployqt` for GUI `.app` bundles (`MACOSX_BUNDLE`). Because a terminal application is a plain CLI executable, Qt skips automatic framework copying on macOS while `DEPLOY_USER_QML_MODULES_ON_UNSUPPORTED_PLATFORM` still installs `dist/bin/my_app`, `dist/qml/QmlTui/`, and `dist/share/licenses/`.

To turn `dist/` into a self-contained macOS tarball (mirroring how QmlTui packages `qmltui-runner`):

```sh
QT_ROOT="/path/to/Qt/6.x/macos"
BUILD_DIR="build-release"
DIST="dist"

mkdir -p "$DIST/Frameworks" "$DIST/lib"

# 1. Copy QmlTui shared libraries from your build or QmlTui install prefix
cp -a "$BUILD_DIR"/_deps/qmltui-build/src/QmlTui/Core/libQmlTuiCore*.dylib "$DIST/lib/"
cp -a "$BUILD_DIR"/_deps/qmltui-build/src/QmlTui/Controls/libQmlTuiControls*.dylib "$DIST/lib/"

# 2. Copy required Qt frameworks (add QtGui if using QmlTui.Image)
for fw in QtCore QtQml QtNetwork; do
    ditto "$QT_ROOT/lib/${fw}.framework" "$DIST/Frameworks/${fw}.framework"
    rm -rf "$DIST/Frameworks/${fw}.framework/Headers" \
           "$DIST/Frameworks/${fw}.framework/Versions/A/Headers"
done

# 3. Write qt.conf next to bin/my_app so Qt finds bundled qml/QmlTui
cat > "$DIST/bin/qt.conf" <<'EOF'
[Paths]
Prefix = ..
Libraries = lib
QmlImports = qml
EOF

# 4. Strip build-tree RPATHs, set relative RPATHs, and re-sign every Mach-O binary
strip_rpaths() {
    otool -l "$1" | awk '/cmd LC_RPATH/{f=1} f && /path /{sub(/^.*path /,""); sub(/ \(offset [0-9]+\)$/,""); print; f=0}' | \
        while IFS= read -r rpath; do
            install_name_tool -delete_rpath "$rpath" "$1"
        done
}

strip_rpaths "$DIST/bin/my_app"
install_name_tool -add_rpath "@executable_path/../lib" "$DIST/bin/my_app"
install_name_tool -add_rpath "@executable_path/../Frameworks" "$DIST/bin/my_app"

for lib in "$DIST"/lib/libQmlTui*.dylib; do
    if [ -f "$lib" ] && [ ! -L "$lib" ]; then
        strip_rpaths "$lib"
        install_name_tool -add_rpath "@loader_path" "$lib"
        install_name_tool -add_rpath "@loader_path/../Frameworks" "$lib"
    fi
done

if [ -f "$DIST/qml/QmlTui/libQmlTuiCoreplugin.dylib" ]; then
    strip_rpaths "$DIST/qml/QmlTui/libQmlTuiCoreplugin.dylib"
    install_name_tool -add_rpath "@loader_path/../../lib" "$DIST/qml/QmlTui/libQmlTuiCoreplugin.dylib"
    install_name_tool -add_rpath "@loader_path/../../Frameworks" "$DIST/qml/QmlTui/libQmlTuiCoreplugin.dylib"
fi
if [ -f "$DIST/qml/QmlTui/Controls/libQmlTuiControlsplugin.dylib" ]; then
    strip_rpaths "$DIST/qml/QmlTui/Controls/libQmlTuiControlsplugin.dylib"
    install_name_tool -add_rpath "@loader_path/../../../lib" "$DIST/qml/QmlTui/Controls/libQmlTuiControlsplugin.dylib"
    install_name_tool -add_rpath "@loader_path/../../../Frameworks" "$DIST/qml/QmlTui/Controls/libQmlTuiControlsplugin.dylib"
fi

# Ad-hoc sign all frameworks, libraries, QML plugins, and the executable
# (replace '-' with your Developer ID identity when notarizing)
codesign --force --sign - --deep "$DIST/Frameworks/"*.framework
for bin in "$DIST"/lib/*.dylib \
           "$DIST"/qml/QmlTui/libQmlTuiCoreplugin.dylib \
           "$DIST"/qml/QmlTui/Controls/libQmlTuiControlsplugin.dylib \
           "$DIST/bin/my_app"; do
    if [ -f "$bin" ] && [ ! -L "$bin" ]; then
        codesign --force --sign - "$bin"
    fi
done
```

> **macOS Hardened Runtime & LGPL-3.0:** When notarizing with Hardened Runtime, Apple's library validation rejects unsigned or differently signed replacement `.dylib` files. Either include the `com.apple.security.cs.disable-library-validation` entitlement or document how users can re-sign the bundle ad-hoc after replacing `libQmlTui*.dylib` or Qt frameworks.

### Clean-Environment Verification

Smoke-test your staged `dist/` folder with Qt and build directories removed from the environment so hidden build-tree references are caught before release:

```sh
# Linux: confirm no missing libraries or host Qt paths remain
env -i PATH=/usr/bin:/bin ldd dist/bin/my_app
env -i PATH=/usr/bin:/bin timeout 2 dist/bin/my_app < /dev/null || true
```

```powershell
# Windows (PowerShell): run with Qt removed from PATH
$env:PATH = (($env:PATH -split ';') | Where-Object { $_ -and $_ -notlike '*\Qt\*' }) -join ';'
.\dist\bin\my_app.exe
```

---

## Embedded Linux and Yocto (`meta-qmltui`)

For embedded Linux devices built with the Yocto Project and `meta-qt6` (Qt 6.8+), use the official **[`qmltui/meta-qmltui`](https://github.com/qmltui/meta-qmltui)** layer (compatible with **Scarthgap 5.0 LTS** and **Wrynose 6.0 LTS**) — see the [Yocto Layer Overview](https://github.com/qmltui/meta-qmltui/blob/main/docs/index.md), [Local Display & Kiosks](https://github.com/qmltui/meta-qmltui/blob/main/docs/kiosks.md), and [Recipes & Packaging](https://github.com/qmltui/meta-qmltui/blob/main/docs/recipes.md):

- Installs `libQmlTuiCore.so`, `libQmlTuiControls.so`, and `${QT6_INSTALL_QMLDIR}/QmlTui` directly into the target rootfs (no `QML_IMPORT_PATH` or `qt.conf` needed on the device).
- Ships a standalone `utf8proc` recipe (`MIT & Unicode-DFS-2015`) and builds `qmltui` with `-DQMLTUI_USE_SYSTEM_UTF8PROC=ON` for offline BitBake builds and clean per-recipe SPDX tracking.
- Provides an opt-in headless Qt 6 fragment (`conf/distro/include/qmltui-headless-qt6.inc`) for GPU-less boards without mutating `qtbase` for images that also run a Qt Quick display.
- Integrates directly with Yocto's `INHERIT += "create-spdx"` and `COPY_LIC_MANIFEST = "1"` for automated LGPL-3.0 SBOM and license manifests.

A downstream BitBake recipe for an app based on `qmltui/template` only needs:

```bitbake
SUMMARY = "My QmlTui terminal application"
LICENSE = "CLOSED"

inherit qt6-cmake

DEPENDS = "qtbase qtdeclarative qtdeclarative-native qmltui"
RDEPENDS:${PN} += "qmltui"

EXTRA_OECMAKE += " \
    -DBUILD_TESTING=OFF \
    -DMY_APP_DEPLOY_RUNTIME=OFF \
    -DCMAKE_SKIP_RPATH=ON \
"
```

Because `template/CMakeLists.txt` automatically defaults `MY_APP_DEPLOY_RUNTIME=OFF` when `CMAKE_CROSSCOMPILING` is true, the same CMake project builds both desktop LGPL bundles and Yocto target packages without modification.

---

## Python (`PySide6`) Distribution

When hosting QmlTui from Python (see the [Python and PySide6 guide](python-pyside6.md)):

1. Depend on `PySide6-Essentials` (already distributed as shared `LGPL-3.0-only` wheels).
2. Build QmlTui's shared libraries and QML plugins with `-DQMLTUI_ENABLE_PRIVATE_QT=OFF` and `-DQMLTUI_BUILD_TESTS=OFF -DQMLTUI_ENABLE_RUNNER=OFF` so the plugins stay ABI-compatible across Qt 6 minor versions matching PySide6.
3. Ship the installed `lib/` and `lib/qml/QmlTui/` (including `lib/qml/QmlTui/Controls/`) directories alongside your Python package (setting `QML_IMPORT_PATH` or `engine.addImportPath(...)` at startup) and include QmlTui's `LICENSE.md`, `THIRD-PARTY.md`, and `LGPL-3.0-only.txt` notices.
