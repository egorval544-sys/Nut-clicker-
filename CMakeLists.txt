cmake_minimum_required(VERSION 3.16)

project(PugTooth VERSION 1.0.0 LANGUAGES C CXX)

if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)  # скачанные архивы получают время распаковки
endif()

set(CMAKE_CXX_STANDARD 17)
if(MSVC)
    # C++/WinRT живёт на корутинах, а в MSVC они стандартные только с /std:c++20
    set(CMAKE_CXX_STANDARD 20)
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(PUGTOOTH_FETCH_GLFW   "Скачать GLFW, если его нет в системе"         ON)
option(PUGTOOTH_ENABLE_BLUEZ "Linux: настоящий Bluetooth через BlueZ/sd-bus" ON)
option(PUGTOOTH_ENABLE_WINRT "Windows: настоящий Bluetooth через WinRT"     ON)
option(PUGTOOTH_REQUIRE_NATIVE "Ошибка вместо демо-режима, если настоящий Bluetooth не собрать (для CI)" OFF)

macro(pugtooth_no_native msg)
    if(PUGTOOTH_REQUIRE_NATIVE)
        message(FATAL_ERROR "${msg}\nСборка остановлена, потому что включён PUGTOOTH_REQUIRE_NATIVE.")
    else()
        message(WARNING "${msg}")
    endif()
endmacro()

if(MSVC)
    # Один самодостаточный .exe: CRT компонуется статически, vcruntime140.dll рядом не нужен
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set(USE_MSVC_RUNTIME_LIBRARY_DLL OFF CACHE BOOL "" FORCE)  # то же для скачанного GLFW
endif()

find_package(OpenGL REQUIRED)
find_package(Threads REQUIRED)

# ---------------------------------------------------------------------------
# GLFW: системный пакет или загрузка исходников
# ---------------------------------------------------------------------------
find_package(glfw3 3.3 QUIET)
if(NOT glfw3_FOUND)
    if(NOT PUGTOOTH_FETCH_GLFW)
        message(FATAL_ERROR "GLFW 3.3+ не найден. Установите его или включите PUGTOOTH_FETCH_GLFW.")
    endif()
    message(STATUS "GLFW не найден в системе — скачиваю GLFW 3.4")
    include(FetchContent)
    set(GLFW_BUILD_DOCS     OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL        OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glfw
        URL      https://github.com/glfw/glfw/releases/download/3.4/glfw-3.4.zip
        URL_HASH SHA256=b5ec004b2712fd08e8861dc271428f048775200a2df719ccf575143ba749a3e9)
    FetchContent_MakeAvailable(glfw)
endif()

# ---------------------------------------------------------------------------
# Dear ImGui (вшит в third_party) и загрузчик OpenGL (glad)
# ---------------------------------------------------------------------------
set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)
add_library(imgui STATIC
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/imgui_demo.cpp
    ${IMGUI_DIR}/backends/imgui_impl_glfw.cpp
    ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(imgui PUBLIC ${IMGUI_DIR} ${IMGUI_DIR}/backends)
target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS IMGUI_DEFINE_MATH_OPERATORS)
target_link_libraries(imgui PUBLIC glfw OpenGL::GL)

add_library(glad STATIC third_party/glad/src/gl.c)
target_include_directories(glad PUBLIC third_party/glad/include)

# ---------------------------------------------------------------------------
# Встраиваем шрифты в исполняемый файл (один .exe — и никаких папок рядом)
# ---------------------------------------------------------------------------
set(EMBED_OUT ${CMAKE_CURRENT_BINARY_DIR}/generated/embedded_assets.cpp)
set(EMBED_SRC "// Сгенерировано CMake из assets/ — не редактировать.\n#include <cstddef>\n\n")
string(REPEAT "[0-9a-f]" 64 _hex_line)
foreach(spec "font_semibold|assets/fonts/Nunito-SemiBold.ttf" "font_extrabold|assets/fonts/Nunito-ExtraBold.ttf")
    string(REPLACE "|" ";" spec_list "${spec}")
    list(GET spec_list 0 sym)
    list(GET spec_list 1 rel)
    set(abs ${CMAKE_CURRENT_SOURCE_DIR}/${rel})
    file(READ ${abs} hex HEX)
    string(LENGTH "${hex}" hex_len)
    math(EXPR size "${hex_len} / 2")
    string(REGEX REPLACE "(${_hex_line})" "\\1\n" hex "${hex}")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," arr "${hex}")
    string(APPEND EMBED_SRC "extern const unsigned char g_${sym}[] = {\n${arr}\n};\nextern const size_t g_${sym}_size = ${size};\n\n")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${abs})
endforeach()
file(WRITE ${EMBED_OUT}.tmp "${EMBED_SRC}")
configure_file(${EMBED_OUT}.tmp ${EMBED_OUT} COPYONLY)

# Версия — заголовком, а не -D с кавычками: его читает и компилятор ресурсов Windows
set(VERSION_OUT ${CMAKE_CURRENT_BINARY_DIR}/generated/pugtooth_version.h)
file(WRITE ${VERSION_OUT}.tmp "#pragma once\n#define PUGTOOTH_VERSION \"${PROJECT_VERSION}\"\n"
    "#define PUGTOOTH_VER_MAJOR ${PROJECT_VERSION_MAJOR}\n#define PUGTOOTH_VER_MINOR ${PROJECT_VERSION_MINOR}\n"
    "#define PUGTOOTH_VER_PATCH ${PROJECT_VERSION_PATCH}\n")
configure_file(${VERSION_OUT}.tmp ${VERSION_OUT} COPYONLY)

# ---------------------------------------------------------------------------
# Приложение
# ---------------------------------------------------------------------------
set(APP_SOURCES
    src/main.cpp
    src/app/App.cpp
    src/app/AppDevices.cpp
    src/app/AppPanels.cpp
    src/app/PugArt.cpp
    src/app/Settings.cpp
    src/app/Theme.cpp
    src/app/Widgets.cpp
    src/gfx/Glass.cpp
    src/gfx/PngWriter.cpp
    src/bt/BackendDemo.cpp
    src/bt/BackendFactory.cpp
    src/bt/DeviceInfo.cpp
    ${EMBED_OUT})

if(WIN32)
    # Иконка (ресурс GLFW_ICON GLFW сам ставит окну), сведения о версии и манифест
    list(APPEND APP_SOURCES res/pugtooth.rc)
    if(MSVC)
        list(APPEND APP_SOURCES res/pugtooth.manifest)
    endif()
endif()

add_executable(pugtooth WIN32 ${APP_SOURCES})
target_include_directories(pugtooth PRIVATE src ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(pugtooth PRIVATE imgui glad glfw OpenGL::GL Threads::Threads)

if(MSVC)
    target_compile_options(pugtooth PRIVATE /utf-8 /W3 /permissive- /Zc:__cplusplus /bigobj)
    target_compile_options(imgui PRIVATE /utf-8)
    target_link_options(pugtooth PRIVATE /ENTRY:mainCRTStartup)
    target_compile_definitions(pugtooth PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(pugtooth PRIVATE -Wall -Wextra -Wno-unused-parameter)
    if(WIN32)
        target_compile_definitions(pugtooth PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()
    if(MINGW)
        target_link_options(pugtooth PRIVATE -static)  # без libstdc++-6.dll и компании рядом
    endif()
endif()

# --- Linux: BlueZ через sd-bus ---------------------------------------------
if(UNIX AND NOT APPLE AND PUGTOOTH_ENABLE_BLUEZ)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(SYSTEMD IMPORTED_TARGET libsystemd>=221)
    endif()
    if(SYSTEMD_FOUND)
        message(STATUS "Bluetooth: BlueZ (sd-bus) — включён")
        target_sources(pugtooth PRIVATE src/bt/BackendBlueZ.cpp)
        target_link_libraries(pugtooth PRIVATE PkgConfig::SYSTEMD)
        target_compile_definitions(pugtooth PRIVATE PUGTOOTH_HAVE_BLUEZ=1)

        # Автотест бэкенда против поддельного BlueZ на частной шине D-Bus:
        #   cmake -B build -DPUGTOOTH_BUILD_TESTS=ON && cmake --build build && ctest --test-dir build
        option(PUGTOOTH_BUILD_TESTS "Собрать автотест BlueZ-бэкенда (нужны dbus-daemon, python3-dbus, python3-gi)" OFF)
        if(PUGTOOTH_BUILD_TESTS)
            enable_testing()
            add_executable(bluez_backend_test tests/bluez_backend_test.cpp src/bt/BackendBlueZ.cpp src/bt/DeviceInfo.cpp)
            target_include_directories(bluez_backend_test PRIVATE src)
            target_link_libraries(bluez_backend_test PRIVATE PkgConfig::SYSTEMD Threads::Threads)
            target_compile_options(bluez_backend_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
            find_program(PUGTOOTH_TEST_PYTHON NAMES python3 REQUIRED)
            add_test(NAME bluez_backend
                     COMMAND ${PUGTOOTH_TEST_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_bluez_test.py
                             $<TARGET_FILE:bluez_backend_test>)
            set_tests_properties(bluez_backend PROPERTIES TIMEOUT 240)
        endif()
    else()
        pugtooth_no_native("libsystemd не найден: будет только демо-режим. Установите libsystemd-dev.")
    endif()
endif()

# --- Windows: C++/WinRT из Windows SDK + Core Audio ---------------------------
if(WIN32 AND PUGTOOTH_ENABLE_WINRT)
    include(CheckIncludeFileCXX)
    include(CMakePushCheckState)
    cmake_push_check_state(RESET)
    # Пробная сборка идёт в Debug, а там C++/WinRT тянет natvis-хелперы — нужен windowsapp
    set(CMAKE_REQUIRED_LIBRARIES windowsapp)
    check_include_file_cxx("winrt/Windows.Devices.Enumeration.h" PUGTOOTH_HAVE_CPPWINRT)
    cmake_pop_check_state()
    if(PUGTOOTH_HAVE_CPPWINRT)
        message(STATUS "Bluetooth: Windows (C++/WinRT) — включён")
        target_sources(pugtooth PRIVATE src/bt/BackendWinRT.cpp)
        target_compile_definitions(pugtooth PRIVATE PUGTOOTH_HAVE_WINRT=1)
        target_link_libraries(pugtooth PRIVATE windowsapp ole32)
    else()
        pugtooth_no_native("C++/WinRT не найден (нужен Windows SDK 10.0.17763+ и MSVC): будет только демо-режим.")
    endif()
endif()

install(TARGETS pugtooth RUNTIME DESTINATION bin)
