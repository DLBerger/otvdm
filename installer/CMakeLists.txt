remove_definitions(-Dinline=__inline)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(_OTVDM_PAYLOAD_ZIP "${CMAKE_BINARY_DIR}/otvdm-v${OTVDM_VERSION_DISPLAY}.zip")

add_executable(otvdm-setup WIN32
    main.cpp
    constants.h
    ui_wizard.cpp
    ui_wizard.h
    installer_engine.cpp
    installer_engine.h
    lang.cpp
    lang.h
    ini_merge.cpp
    ini_merge.h
    ini_model.cpp
    ini_model.h
    json_lite.cpp
    json_lite.h
    playback_file.cpp
    playback_file.h
    iso_mount.cpp
    iso_mount.h
    process_watch.cpp
    process_watch.h
    ui_recorder.cpp
    ui_recorder.h
    ui_replayer.cpp
    ui_replayer.h
    registry.cpp
    registry.h
    resource.h
    installer.rc
    installer.manifest
)

set_target_properties(otvdm-setup PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)

target_compile_definitions(otvdm-setup PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    OTVDM_VERSION_WSTR=L\"${OTVDM_VERSION_DISPLAY}\"
)

set_source_files_properties(installer.rc PROPERTIES
    COMPILE_DEFINITIONS "HAS_EMBEDDED_PAYLOAD;PAYLOAD_ZIP_PATH=\"${_OTVDM_PAYLOAD_ZIP}\""
)

target_link_libraries(otvdm-setup PRIVATE
    advapi32
    comctl32
    comdlg32
    ole32
    oleaut32
    shell32
    shlwapi
    user32
    virtdisk
)

if (MSVC)
    target_link_options(otvdm-setup PRIVATE "/MANIFESTUAC:level='requireAdministrator' uiAccess='false'")
endif()

add_dependencies(otvdm-setup portable_layout)

add_custom_command(TARGET otvdm-setup POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:otvdm-setup>"
        "${CMAKE_BINARY_DIR}/otvdm-setup-v${OTVDM_VERSION_DISPLAY}.exe"
    COMMENT "Copying otvdm-setup-v${OTVDM_VERSION_DISPLAY}.exe to build root"
)

add_executable(otvdm-ini-merge-test
    ini_merge_test.cpp
    ini_merge.cpp
    ini_merge.h
)
set_target_properties(otvdm-ini-merge-test PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)

add_executable(otvdm-phase1-test
    phase1_test.cpp
    json_lite.cpp
    json_lite.h
    playback_file.cpp
    playback_file.h
    ini_model.cpp
    ini_model.h
    ini_merge.cpp
    ini_merge.h
)
set_target_properties(otvdm-phase1-test PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)

add_executable(otvdm-phase2-test
    phase2_test.cpp
    iso_mount.cpp
    iso_mount.h
    process_watch.cpp
    process_watch.h
)
set_target_properties(otvdm-phase2-test PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)
target_compile_definitions(otvdm-phase2-test PRIVATE UNICODE _UNICODE NOMINMAX)
target_link_libraries(otvdm-phase2-test PRIVATE virtdisk)

add_executable(otvdm-phase3-test
    phase3_test.cpp
    ui_recorder.cpp
    ui_recorder.h
    ui_replayer.cpp
    ui_replayer.h
    process_watch.cpp
    process_watch.h
    playback_file.cpp
    playback_file.h
    json_lite.cpp
    json_lite.h
)
set_target_properties(otvdm-phase3-test PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)
target_compile_definitions(otvdm-phase3-test PRIVATE UNICODE _UNICODE NOMINMAX)
target_link_libraries(otvdm-phase3-test PRIVATE user32 ole32 oleaut32)

add_executable(otvdm-phase5-test
    phase5_test.cpp
    constants.h
    installer_engine.cpp
    installer_engine.h
    ini_merge.cpp
    ini_merge.h
    ini_model.cpp
    ini_model.h
    json_lite.cpp
    json_lite.h
    playback_file.cpp
    playback_file.h
    iso_mount.cpp
    iso_mount.h
    process_watch.cpp
    process_watch.h
    ui_replayer.cpp
    ui_replayer.h
    registry.cpp
    registry.h
    lang.cpp
    lang.h
)
set_target_properties(otvdm-phase5-test PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)
target_compile_definitions(otvdm-phase5-test PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    OTVDM_VERSION_WSTR=L\"${OTVDM_VERSION_DISPLAY}\"
)
target_link_libraries(otvdm-phase5-test PRIVATE
    advapi32
    ole32
    oleaut32
    shell32
    shlwapi
    user32
    virtdisk
)

add_executable(otvdm-lang-layout-test
    lang_layout_test.cpp
    lang.cpp
    lang.h
    resource.h
    lang_layout_test.rc
)
set_target_properties(otvdm-lang-layout-test PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)
target_compile_definitions(otvdm-lang-layout-test PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    OTVDM_VERSION_WSTR=L\"${OTVDM_VERSION_DISPLAY}\"
)
target_link_libraries(otvdm-lang-layout-test PRIVATE
    comctl32
    gdi32
    user32
)
