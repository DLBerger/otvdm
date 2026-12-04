remove_definitions(-Dinline=__inline)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(_OTVDM_PAYLOAD_ZIP "${CMAKE_BINARY_DIR}/otvdm-v${OTVDM_VERSION_FULL}.zip")

add_executable(otvdm-setup WIN32
    main.cpp
    ini_merge.cpp
    ini_merge.h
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
    OTVDM_VERSION_WSTR=L\"${OTVDM_VERSION_FULL}\"
)

set_source_files_properties(installer.rc PROPERTIES
    COMPILE_DEFINITIONS "HAS_EMBEDDED_PAYLOAD;PAYLOAD_ZIP_PATH=\"${_OTVDM_PAYLOAD_ZIP}\""
)

target_link_libraries(otvdm-setup PRIVATE
    advapi32
    comctl32
    ole32
    shell32
    shlwapi
    user32
)

if (MSVC)
    target_link_options(otvdm-setup PRIVATE "/MANIFESTUAC:level='requireAdministrator' uiAccess='false'")
endif()

add_dependencies(otvdm-setup portable_layout)

add_custom_command(TARGET otvdm-setup POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:otvdm-setup>"
        "${CMAKE_BINARY_DIR}/otvdm-setup-v${OTVDM_VERSION_FULL}.exe"
    COMMENT "Copying otvdm-setup-v${OTVDM_VERSION_FULL}.exe to build root"
)

add_executable(otvdm-ini-merge-test
    ini_merge_test.cpp
    ini_merge.cpp
    ini_merge.h
)
set_target_properties(otvdm-ini-merge-test PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)
