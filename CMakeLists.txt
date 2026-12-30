cmake_minimum_required(VERSION 3.21)

project(vergil VERSION 1.0 LANGUAGES CXX)

if(WIN32)
    # Target Windows 10. NTDDI_VERSION must be set explicitly: the SDK derives only
    # NTDDI_WIN10 from _WIN32_WINNT, and the socket timestamping API
    # (SIO_TIMESTAMPING, SO_TIMESTAMP) is gated behind NTDDI_WIN10_FE.
    # NOMINMAX keeps windows.h from defining min and max as macros.
    add_compile_definitions(_WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A00000A NOMINMAX)
endif()

if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(VERGIL_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(VERGIL_NATIVE_ARCH "Optimize release builds for the host CPU (binaries are not portable)" OFF)
option(VERGIL_SANITIZE_THREAD "Build with ThreadSanitizer (development only, needs its own build dir)" OFF)

# compile_commands.json for clang-tidy, clangd and other tooling
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(MSVC)
    # C4324: structure padded due to alignment specifier. That padding is the point
    # of the alignas() cache-line separation in spsc_ring.h and packet_ring.h.
    add_compile_options(/W4 /permissive- /wd4324 $<$<BOOL:${VERGIL_WARNINGS_AS_ERRORS}>:/WX>)
else()
    add_compile_options(
        -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor -Wold-style-cast
        -Wcast-align -Woverloaded-virtual -Wnull-dereference -Wdouble-promotion
        -Wimplicit-fallthrough
        $<$<BOOL:${VERGIL_WARNINGS_AS_ERRORS}>:-Werror>)
endif()

if(MSVC)
    add_compile_options($<$<CONFIG:Release>:/Oi> $<$<CONFIG:Release>:/Gy>)
    add_link_options($<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
elseif(VERGIL_NATIVE_ARCH)
    add_compile_options($<$<CONFIG:Release>:-march=native>)
endif()

if(VERGIL_SANITIZE_THREAD)
    if(MSVC)
        message(FATAL_ERROR "VERGIL_SANITIZE_THREAD is not supported with MSVC")
    endif()
    add_compile_options(-fsanitize=thread -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=thread)
endif()

# clang-tidy target: checks all sources and writes a deduplicated report.
# Prefers the project's .venv (see README) over PATH.
# Override with -DVERGIL_CLANG_TIDY_EXE=/path/to/clang-tidy.
find_program(VERGIL_CLANG_TIDY_EXE NAMES clang-tidy
    HINTS ${PROJECT_SOURCE_DIR}/.venv/bin ${PROJECT_SOURCE_DIR}/.venv/Scripts)
find_package(Python3 COMPONENTS Interpreter)
# Only the Makefile and Ninja generators write compile_commands.json.
if(VERGIL_CLANG_TIDY_EXE AND Python3_Interpreter_FOUND AND CMAKE_GENERATOR MATCHES "Makefiles|Ninja")
    add_custom_target(clang-tidy
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/clang_tidy_report.py
            --clang-tidy ${VERGIL_CLANG_TIDY_EXE}
            -p ${PROJECT_BINARY_DIR}
            -o ${PROJECT_BINARY_DIR}/clang-tidy.log
        COMMENT "Running clang-tidy on all sources"
        VERBATIM USES_TERMINAL)
else()
    message(STATUS "clang-tidy target disabled: needs clang-tidy (see README), Python 3 and a Makefile or Ninja generator")
endif()

include(CheckIPOSupported)
check_ipo_supported(RESULT VERGIL_IPO_SUPPORTED OUTPUT VERGIL_IPO_OUTPUT LANGUAGES CXX)
if(VERGIL_IPO_SUPPORTED AND NOT VERGIL_SANITIZE_THREAD)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
elseif(VERGIL_IPO_SUPPORTED)
    message(STATUS "IPO/LTO disabled because VERGIL_SANITIZE_THREAD is on")
else()
    message(STATUS "IPO/LTO not supported: ${VERGIL_IPO_OUTPUT}")
endif()

find_package(asio REQUIRED)
find_package(miniaudio REQUIRED)
find_package(CLI11 REQUIRED)
find_package(Catch2 3 REQUIRED)

add_subdirectory(netint)
add_subdirectory(netint-demo)
add_subdirectory(dll)
add_subdirectory(sender)
add_subdirectory(receiver)
add_subdirectory(clocksync)
add_subdirectory(clocksync-demo)
add_subdirectory(streaming)
add_subdirectory(control)
add_subdirectory(ctl)
add_subdirectory(calibrate)

enable_testing()
add_subdirectory(tests)

# cmake --install puts the programs into bin, and on Linux the systemd services
# and their settings where systemd and the administrator look for them.
include(GNUInstallDirs)
install(TARGETS sender receiver vergil-ctl vergil-calibrate RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(VERGIL_CONFIG_DIR "/etc/vergil" CACHE PATH "Where the services read their settings")
    set(VERGIL_SYSTEMD_DIR "/etc/systemd/system" CACHE PATH "Where the systemd units are installed")
    foreach(service sender receiver)
        configure_file(packaging/systemd/vergil-${service}.service.in vergil-${service}.service @ONLY)
        install(FILES ${PROJECT_BINARY_DIR}/vergil-${service}.service DESTINATION ${VERGIL_SYSTEMD_DIR})
        # An update must not overwrite settings somebody has made.
        install(CODE "
            set(target \"\$ENV{DESTDIR}${VERGIL_CONFIG_DIR}/${service}.toml\")
            if(EXISTS \"\${target}\")
                message(STATUS \"Keeping: \${target}\")
            else()
                file(INSTALL \"${PROJECT_SOURCE_DIR}/packaging/config/${service}.toml\" DESTINATION \"${VERGIL_CONFIG_DIR}\")
            endif()")
    endforeach()
endif()
