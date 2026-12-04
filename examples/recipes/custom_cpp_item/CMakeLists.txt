# Each executable owns the QML module (as table_view does) so Qt writes the
# build tree's QML import path into a qt.conf beside it and the binary runs
# from Qt Creator or a shell without an import-path environment variable.
qt_add_executable(qmltui_custom_cpp_item_demo main.cpp)
qt_add_qml_module(qmltui_custom_cpp_item_demo
    URI CustomItemDemo
    SOURCES progressbar.h progressbar.cpp
    QML_FILES Main.qml
    DEPENDENCIES TARGET QmlTui::Core
)
target_link_libraries(qmltui_custom_cpp_item_demo PRIVATE Qt6::Core Qt6::Qml QmlTui::Core)

if(COMMAND qmltui_wasm_app)
    qmltui_wasm_app(qmltui_custom_cpp_item_demo)
endif()

if(BUILD_TESTING AND TARGET QmlTui::Runner)
    target_link_libraries(qmltui_custom_cpp_item_demo PRIVATE QmlTui::Runner)
    qmltui_add_scenario(
        NAME custom_cpp_item_smoke
        TARGET qmltui_custom_cpp_item_demo
        SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/test_custom_item.js"
        COLUMNS 80
        ROWS 24
        CLOCK VIRTUAL
    )
endif()
