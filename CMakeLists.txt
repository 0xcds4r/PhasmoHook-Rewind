cmake_minimum_required(VERSION 3.20)
project(phasmohook_rewind C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS src/*.c)
list(APPEND SOURCES arch/winabi.S arch/camera_hook.S)

add_library(phasmovk_overlay SHARED ${SOURCES})
target_include_directories(phasmovk_overlay PRIVATE include src/game src/hooks src/render)
target_link_libraries(phasmovk_overlay PRIVATE dl pthread m)
target_compile_options(phasmovk_overlay PRIVATE -Wall -Wextra)
set_target_properties(phasmovk_overlay PROPERTIES PREFIX "" OUTPUT_NAME "libphasmovk_overlay")
