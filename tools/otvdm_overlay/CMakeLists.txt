cmake_minimum_required(VERSION 3.16)
project(otvdm_overlay LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(otvdm_overlay SHARED
  otvdm_overlay.cpp
  otvdm_overlay.rc
  otvdm_overlay.def
)

set_target_properties(otvdm_overlay PROPERTIES
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)

target_link_libraries(otvdm_overlay PRIVATE
  kernel32
  user32
  shell32
  ole32
)
