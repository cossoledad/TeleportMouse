cmake_minimum_required(VERSION 3.21)
project(TeleportMouse VERSION 0.2.0 LANGUAGES CXX RC)

if(NOT MSVC)
    message(FATAL_ERROR "TeleportMouse requires the MSVC toolchain.")
endif()

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

function(teleportmouse_compile_options target)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_options(${target} PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:/W4;/permissive-;/utf-8>")
endfunction()

add_library(teleportmouse_motion STATIC src/motion.cpp)
target_include_directories(teleportmouse_motion PUBLIC src)
teleportmouse_compile_options(teleportmouse_motion)

add_executable(TeleportMouse WIN32
    src/main.cpp
    src/settings.cpp
    src/TeleportMouse.rc)
target_compile_definitions(TeleportMouse PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
target_link_options(TeleportMouse PRIVATE /MANIFEST:NO)
target_link_libraries(TeleportMouse PRIVATE
    teleportmouse_motion User32 Shell32 Comctl32 Advapi32 Wtsapi32)
teleportmouse_compile_options(TeleportMouse)

include(CTest)
if(BUILD_TESTING)
    add_executable(teleportmouse_motion_tests tests/motion_tests.cpp)
    target_link_libraries(teleportmouse_motion_tests PRIVATE teleportmouse_motion)
    teleportmouse_compile_options(teleportmouse_motion_tests)
    add_test(NAME motion COMMAND teleportmouse_motion_tests)
endif()

install(TARGETS TeleportMouse RUNTIME DESTINATION .)
string(TOLOWER "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}" package_arch)
set(CPACK_GENERATOR ZIP)
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY OFF)
set(CPACK_PACKAGE_FILE_NAME "${PROJECT_NAME}-v${PROJECT_VERSION}-windows-${package_arch}")
include(CPack)
