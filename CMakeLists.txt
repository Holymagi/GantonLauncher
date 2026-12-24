# GantonLauncher (Ganton Project Hub)
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Build (MSYS2 / devkitPro):
#   export PKG_CONFIG_LIBDIR=/opt/devkitpro/portlibs/switch/lib/pkgconfig
#   cmake -G "Unix Makefiles" -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake \
#         -DCMAKE_BUILD_TYPE=Release -S . -B build
#   make -C build -j8

cmake_minimum_required(VERSION 3.13)

project(GantonLauncher
    VERSION 0.2.0
    DESCRIPTION "Ganton Project Hub - Nintendo Switch homebrew launcher"
    LANGUAGES C CXX)

if(NOT NINTENDO_SWITCH)
    message(FATAL_ERROR "GantonLauncher builds only for Nintendo Switch. "
                        "Use -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/devkitA64.cmake")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)   # -std=gnu++17

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(GL_DEPS REQUIRED IMPORTED_TARGET
    SDL2_ttf SDL2_image sdl2 libcurl mbedcrypto jansson)

set(GL_SOURCES
    src/main.cpp
    src/app.cpp
    src/config/games.cpp
    src/config/settings.cpp
    src/net/sha256.cpp
    src/net/updater.cpp
    src/platform/switch_sys.cpp
    src/platform/nro_meta.cpp
    src/util/fs.cpp
    src/ui/renderer.cpp
    src/ui/icons.cpp
    src/ui/dashboard.cpp
    src/ui/modals.cpp
    src/ui/i18n.cpp
)

add_executable(GantonLauncher ${GL_SOURCES})

target_include_directories(GantonLauncher PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(GantonLauncher PRIVATE
    GL_VERSION_STR="${PROJECT_VERSION}")
target_compile_options(GantonLauncher PRIVATE
    -Wall -Wextra -Wno-missing-field-initializers
    $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti -fno-exceptions>)

# Static portlibs: link order from pkg-config --static, wrapped in a group to
# resolve freetype <-> harfbuzz cross references.
target_link_libraries(GantonLauncher PRIVATE
    -Wl,--start-group
    ${GL_DEPS_STATIC_LDFLAGS}
    -Wl,--end-group)
target_compile_options(GantonLauncher PRIVATE ${GL_DEPS_STATIC_CFLAGS})

nx_generate_nacp(GantonLauncher.nacp
    NAME    "GantonLauncher"
    AUTHOR  "Holymagi / Project Ganton"
    VERSION "${PROJECT_VERSION}")

nx_create_nro(GantonLauncher
    NACP  GantonLauncher.nacp
    ICON  ${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.jpg
    ROMFS ${CMAKE_CURRENT_SOURCE_DIR}/romfs)
