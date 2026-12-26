# QmlTui Gallery: one self-contained Main.qml, so the wasm playground can load it
# as a preset and the browser demo page can run it as an app.
set(gallery_qml_files Main.qml)
# The component demos: Item-rooted QML files instantiated by Main.qml via
# Qt.createComponent or run standalone via `qmltui_gallery --example <Name>`.
# Mounted as plain resources under /qt/qml/Gallery/examples (not QML_FILES) so
# their names (Button.qml, ...) never register as QML types that would shadow
# QmlTui.Controls.
file(GLOB gallery_example_files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/examples/*.qml")
# Behavior needs QMLTUI_ENABLE_PRIVATE_QT; without it the tile is left out and the
# catalog hides the entry (Main.qml filters on the files it was given).
if(NOT QMLTUI_ENABLE_PRIVATE_QT)
    list(FILTER gallery_example_files EXCLUDE REGEX "/Behavior\\.qml$")
endif()

qt_add_executable(qmltui_gallery main.cpp)
set(gallery_dependencies TARGET QmlTui::Core TARGET QmlTui::Controls)
set(gallery_link_libraries Qt6::Core Qt6::Qml QmlTui::Core QmlTui::Controls)
qt_add_qml_module(qmltui_gallery
    URI Gallery
    RESOURCE_PREFIX "/qt/qml"
    QML_FILES ${gallery_qml_files}
    DEPENDENCIES ${gallery_dependencies}
)
qt_add_resources(qmltui_gallery "qmltui_gallery_examples"
    PREFIX "/qt/qml/Gallery/examples"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/examples"
    FILES ${gallery_example_files}
)
target_link_libraries(qmltui_gallery PRIVATE ${gallery_link_libraries})
foreach(plugin_target IN ITEMS QmlTuiCoreplugin QmlTuiControlsplugin)
    if(TARGET ${plugin_target})
        add_dependencies(qmltui_gallery ${plugin_target})
    endif()
endforeach()

if(QMLTUI_INSTALL AND NOT EMSCRIPTEN)
    qmltui_set_install_rpath(qmltui_gallery "${CMAKE_INSTALL_BINDIR}")
    install(TARGETS qmltui_gallery
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        COMPONENT examples
    )
endif()

if(COMMAND qmltui_wasm_app)   # browser build, see docs/guides/webassembly.md
    qmltui_wasm_app(qmltui_gallery)
endif()

if(BUILD_TESTING AND TARGET QmlTui::Runner)
    target_link_libraries(qmltui_gallery PRIVATE QmlTui::Runner)
    file(GLOB gallery_scenario_files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/scenarios/*.js")
    qt_add_resources(qmltui_gallery "qmltui_gallery_scenarios"
        PREFIX "/qt/qml/Gallery/scenarios"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}/scenarios"
        FILES ${gallery_scenario_files}
    )

    # Gallery pages animate on QML Timers and QmlTui animations: the tour
    # runs on the virtual clock, so its per-page settling is instant.
    qmltui_add_scenario(
        NAME gallery_smoke
        TARGET qmltui_gallery
        SCRIPT test_gallery.js
        COLUMNS 100
        ROWS 30
        CLOCK VIRTUAL
    )

    qmltui_add_scenario(NAME gallery_idle_budget TARGET qmltui_gallery
        SCRIPT test_idle_budget.js
        COLUMNS 100 ROWS 30)
    qmltui_add_scenario(NAME gallery_tour TARGET qmltui_gallery
        SCRIPT test_gallery_tour.js
        COLUMNS 100 ROWS 30 CLOCK VIRTUAL SCENARIO_TIMEOUT_MS 300000
        RECORD gallery-tour.cast)

    # Standalone virtual-clock smoke tests (included in `ctest -LE Demo`) and
    # real-time .cast recordings (labeled Demo) for every built-in example.
    foreach(example_file IN LISTS gallery_example_files)
        get_filename_component(example_stem "${example_file}" NAME_WE)
        string(REGEX REPLACE "([a-z0-9])([A-Z])" "\\1_\\2" example_snake "${example_stem}")
        string(TOLOWER "${example_snake}" example_snake)
        set(scenario_script "${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${example_snake}.js")
        if(EXISTS "${scenario_script}")
            qmltui_add_scenario(
                NAME "gallery_${example_snake}"
                TARGET qmltui_gallery
                ARGUMENTS --example "${example_stem}"
                SCRIPT "${scenario_script}"
                COLUMNS 84
                ROWS 20
                CLOCK VIRTUAL
            )
            qmltui_add_scenario(
                NAME "gallery_${example_snake}_demo"
                TARGET qmltui_gallery
                ARGUMENTS --example "${example_stem}"
                SCRIPT "${scenario_script}"
                COLUMNS 84
                ROWS 20
                CLOCK REAL
                RECORD "components/${example_snake}.cast"
            )
        endif()
    endforeach()
endif()
