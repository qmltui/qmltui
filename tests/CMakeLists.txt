# One directory per library, mirroring src/QmlTui: Core, Controls,
# and Runner each register their own tests. The installed
# consumer below is a separate CMake project built against an install tree.

# A Qt Test executable linking QmlTui::Core and QmlTui::Controls. Tests needing
# Qt6::Gui (for QStandardItemModel/QColor) link it explicitly.
function(add_qmltui_test test_name test_source)
    add_executable(${test_name} ${test_source})
    target_link_libraries(${test_name} PRIVATE Qt6::Core Qt6::Test QmlTui::Core QmlTui::Controls)
    target_compile_definitions(${test_name} PRIVATE QMLTUI_SOURCE_DIR="${qmltui_SOURCE_DIR}")
    add_test(NAME ${test_name} COMMAND ${test_name})
    set_tests_properties(${test_name} PROPERTIES
        ENVIRONMENT "QML2_IMPORT_PATH=${QT_QML_OUTPUT_DIRECTORY};QML_IMPORT_PATH=${QT_QML_OUTPUT_DIRECTORY}"
        LABELS Unit
    )
endfunction()

add_subdirectory(Core)

if(QMLTUI_BUILD_TESTS)
    add_subdirectory(Controls)
    add_subdirectory(Runner)

    # Installs this build into a private prefix, then configures, builds and runs
    # tests/installed_consumer as an independent project against it: find_package,
    # every installed header, and a custom item painting through the public API.
    if(QMLTUI_INSTALL)
        add_test(
            NAME test_installed_custom_item_consumer
            COMMAND "${CMAKE_COMMAND}"
                "-DQMLTUI_BUILD_DIR=${CMAKE_BINARY_DIR}"
                "-DCONSUMER_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/installed_consumer"
                "-DCONSUMER_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/installed_consumer_build"
                "-DINSTALL_PREFIX=${CMAKE_CURRENT_BINARY_DIR}/installed_consumer_prefix"
                "-DINSTALL_LIBDIR=${CMAKE_INSTALL_LIBDIR}"
                "-DQt6_DIR=${Qt6_DIR}"
                "-DCONSUMER_GENERATOR=${CMAKE_GENERATOR}"
                "-DCONSUMER_BUILD_TYPE=${CMAKE_BUILD_TYPE}"
                "-DCONSUMER_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
                "-DCONSUMER_CXX_FLAGS=${CMAKE_CXX_FLAGS}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/installed_consumer/RunConsumer.cmake"
        )
        set_tests_properties(test_installed_custom_item_consumer PROPERTIES
            LABELS Unit
            TIMEOUT 120
        )
    endif()

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(
            NAME test_check_skills
            COMMAND "${Python3_EXECUTABLE}"
                "${qmltui_SOURCE_DIR}/.agents/skills/qmltui-qml/check-skills.py"
                --build-dir "${CMAKE_BINARY_DIR}"
        )
        set_tests_properties(test_check_skills PROPERTIES LABELS Unit)

        add_test(
            NAME test_check_docs
            COMMAND "${Python3_EXECUTABLE}"
                "${qmltui_SOURCE_DIR}/scripts/check_docs.py"
                --build-dir "${CMAKE_BINARY_DIR}"
        )
        set_tests_properties(test_check_docs PROPERTIES LABELS Unit)
    endif()
endif()
