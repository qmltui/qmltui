set(_qmltui_controls_qml_files
    AbstractButton.qml
    Button.qml
    ButtonGroup.qml
    CheckBox.qml
    ComboBox.qml
    Dialog.qml
    Panel.qml
    ProgressBar.qml
    RadioButton.qml
    Slider.qml
    SpinBox.qml
    BusyIndicator.qml
    StackView.qml
)

qt_add_qml_module(QmlTuiControls
    URI QmlTui.Controls
    ${QMLTUI_STATIC_QML_MODULE}
    OUTPUT_TARGETS qmltui_controls_output_targets
    SOURCES
        Sparkline.h
        Sparkline.cpp
        TabBar.h
        TabBar.cpp
        ToolTip.h
        ToolTip.cpp
    QML_FILES
        ${_qmltui_controls_qml_files}
    DEPENDENCIES TARGET QmlTuiCore
)

get_target_property(qmltui_controls_library_type QmlTuiControls TYPE)
if(qmltui_controls_library_type STREQUAL "STATIC_LIBRARY")
    target_compile_definitions(QmlTuiControls PUBLIC QMLTUI_CONTROLS_STATIC)
    target_link_libraries(QmlTuiControls INTERFACE QmlTuiControlsplugin)
else()
    target_compile_definitions(QmlTuiControls PRIVATE QMLTUI_CONTROLS_LIBRARY)
endif()
add_library(QmlTui::Controls ALIAS QmlTuiControls)
target_include_directories(QmlTuiControls
    PUBLIC
        $<BUILD_INTERFACE:${qmltui_SOURCE_DIR}/src>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}   # generated QML type registrations
)
target_link_libraries(QmlTuiControls PUBLIC QmlTui::Core)
set_target_properties(QmlTuiControls PROPERTIES EXPORT_NAME Controls)
set_target_properties(QmlTuiControlsplugin PROPERTIES EXPORT_NAME ControlsPlugin)
qmltui_set_library_version(QmlTuiControls)
qmltui_set_install_rpath(QmlTuiControls "${CMAKE_INSTALL_LIBDIR}")
qmltui_set_install_rpath(QmlTuiControlsplugin "${QMLTUI_INSTALL_QMLDIR}/QmlTui/Controls")

if(QMLTUI_INSTALL)
    install(TARGETS QmlTuiControls
        EXPORT QmlTuiControlsTargets
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    )
    install(TARGETS QmlTuiControlsplugin
        EXPORT QmlTuiControlsTargets
        LIBRARY DESTINATION "${QMLTUI_INSTALL_QMLDIR}/QmlTui/Controls"
        RUNTIME DESTINATION "${QMLTUI_INSTALL_QMLDIR}/QmlTui/Controls"
        ARCHIVE DESTINATION "${QMLTUI_INSTALL_QMLDIR}/QmlTui/Controls"
    )
    if(qmltui_controls_output_targets)   # static builds only, see Core
        install(TARGETS ${qmltui_controls_output_targets}
            EXPORT QmlTuiControlsTargets
            LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
            ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
            OBJECTS DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        )
    endif()

    set(_qmltui_controls_install_qml_files)
    foreach(_qml_file IN LISTS _qmltui_controls_qml_files)
        list(APPEND _qmltui_controls_install_qml_files "${CMAKE_CURRENT_SOURCE_DIR}/${_qml_file}")
    endforeach()
    install(FILES
        "${QT_QML_OUTPUT_DIRECTORY}/QmlTui/Controls/qmldir"
        "${QT_QML_OUTPUT_DIRECTORY}/QmlTui/Controls/QmlTuiControls.qmltypes"
        ${_qmltui_controls_install_qml_files}
        DESTINATION "${QMLTUI_INSTALL_QMLDIR}/QmlTui/Controls"
    )
    unset(_qmltui_controls_install_qml_files)
endif()
qmltui_install_headers(QmlTui/Controls FILES Sparkline.h TabBar.h ToolTip.h)
