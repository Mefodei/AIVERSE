cmake_minimum_required(VERSION 3.22)
# Xcode refuses a deployment target below the minimum of its SDK, and then compiler detection
# fails with "No CMAKE_C_COMPILER could be found". Presets and the packager ask for an old
# target on purpose; keep it wherever the installed SDK still accepts it, raise it otherwise.
if(CMAKE_HOST_APPLE AND CMAKE_GENERATOR STREQUAL "Xcode" AND CMAKE_OSX_DEPLOYMENT_TARGET)
    set(_aiverse_sdk "${CMAKE_OSX_SYSROOT}")
    if(NOT _aiverse_sdk)
        set(_aiverse_sdk macosx)
        if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
            set(_aiverse_sdk iphoneos)
        endif()
    endif()
    if(NOT IS_DIRECTORY "${_aiverse_sdk}")
        execute_process(COMMAND xcrun --sdk "${_aiverse_sdk}" --show-sdk-path
            OUTPUT_VARIABLE _aiverse_sdk OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    endif()
    if(EXISTS "${_aiverse_sdk}/SDKSettings.json")
        file(READ "${_aiverse_sdk}/SDKSettings.json" _aiverse_sdk_settings)
        string(JSON _aiverse_sdk_platform ERROR_VARIABLE _aiverse_sdk_error
            GET "${_aiverse_sdk_settings}" DefaultProperties PLATFORM_NAME)
        if(NOT _aiverse_sdk_error)
            string(JSON _aiverse_sdk_minimum ERROR_VARIABLE _aiverse_sdk_error
                GET "${_aiverse_sdk_settings}" SupportedTargets "${_aiverse_sdk_platform}" MinimumDeploymentTarget)
        endif()
        if(NOT _aiverse_sdk_error AND CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS _aiverse_sdk_minimum)
            message(STATUS "Deployment target ${CMAKE_OSX_DEPLOYMENT_TARGET} is below the minimum of ${_aiverse_sdk}; using ${_aiverse_sdk_minimum}")
            set(CMAKE_OSX_DEPLOYMENT_TARGET "${_aiverse_sdk_minimum}" CACHE STRING "Minimum OS version the build runs on" FORCE)
        endif()
    endif()
endif()
project(AIVERSE VERSION 5.1.0 LANGUAGES C CXX)
include(platform/cmake/PortablePaths.cmake)
include(platform/cmake/WebToolchain.cmake)
include(platform/cmake/WebExceptions.cmake)
include(platform/cmake/WebShaderWarmup.cmake)
if(EMSCRIPTEN AND AIVERSE_BUILD_RENDERBENCH)
    # Museum model preparation, streaming and shadow baking use native background jobs.
    add_compile_options(-pthread)
    add_link_options(-pthread)
    if(NOT AIVERSE_WEB_EXCEPTIONS STREQUAL "wasm")
        add_compile_options(-fexceptions)
        add_link_options(-fexceptions)
    endif()
endif()
# Apple ld: the same static library listed twice in a link line is harmless (CMake repeats them for dependencies)
if(APPLE)
    include(CheckLinkerFlag)
    check_linker_flag(CXX "-Wl,-no_warn_duplicate_libraries" AIVERSE_LD_NO_DUP_WARN)
    if(AIVERSE_LD_NO_DUP_WARN)
        add_link_options("-Wl,-no_warn_duplicate_libraries")
    endif()
endif()

# Compiler cache: ccache (or sccache) when installed, for Ninja / Makefile trees. A clean rebuild of an
# unchanged tree (new build folder, switched branch and back) then mostly hits the cache.
option(AIVERSE_COMPILER_CACHE "Use ccache/sccache as the compiler launcher when found" ON)
if(AIVERSE_COMPILER_CACHE AND NOT CMAKE_CXX_COMPILER_LAUNCHER AND CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
    find_program(AIVERSE_CCACHE_PROGRAM NAMES ccache sccache PATHS /opt/homebrew/bin /usr/local/bin)
    if(AIVERSE_CCACHE_PROGRAM)
        set(CMAKE_C_COMPILER_LAUNCHER "${AIVERSE_CCACHE_PROGRAM}")
        set(CMAKE_CXX_COMPILER_LAUNCHER "${AIVERSE_CCACHE_PROGRAM}")
        if(APPLE)
            set(CMAKE_OBJC_COMPILER_LAUNCHER "${AIVERSE_CCACHE_PROGRAM}")
            set(CMAKE_OBJCXX_COMPILER_LAUNCHER "${AIVERSE_CCACHE_PROGRAM}")
        endif()
        message(STATUS "Compiler cache: ${AIVERSE_CCACHE_PROGRAM}")
    endif()
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Numeric mode of the simulation (owner rule 2026-12-12: fixed point is optional per project).
# deterministic: Real = Fixed (Q47.16), bit-identical everywhere; lockstep, rollback over inputs, cross-machine
#                replays and checksums. float: Real = FloatReal (double). One mode for the whole build (engine, game,
#                plugins). The default stays deterministic until the staged migration of the engine areas ends;
#                until then a float build compiles engine/core and the areas already migrated
#                (docs/numeric-mode.md lists them).
set(AIVERSE_NUMERIC_MODE "deterministic" CACHE STRING "Simulation numeric mode: deterministic (fixed point) or float")
set_property(CACHE AIVERSE_NUMERIC_MODE PROPERTY STRINGS deterministic float)
if(AIVERSE_NUMERIC_MODE STREQUAL "float")
    add_compile_definitions(AIVERSE_NUMERIC_FLOAT=1)
elseif(NOT AIVERSE_NUMERIC_MODE STREQUAL "deterministic")
    message(FATAL_ERROR "AIVERSE_NUMERIC_MODE must be deterministic or float: ${AIVERSE_NUMERIC_MODE}")
endif()
message(STATUS "Simulation numeric mode: ${AIVERSE_NUMERIC_MODE}")

# ---------------------------------------------------------------------------
# Platform detection
# ---------------------------------------------------------------------------
if(EMSCRIPTEN)
    set(AIVERSE_PLATFORM web)
elseif(ANDROID)
    set(AIVERSE_PLATFORM android)
elseif(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(AIVERSE_PLATFORM ios)
elseif(APPLE)
    set(AIVERSE_PLATFORM macos)
elseif(WIN32)
    set(AIVERSE_PLATFORM windows)
else()
    set(AIVERSE_PLATFORM linux)
endif()
message(STATUS "AIVERSE platform: ${AIVERSE_PLATFORM}")

# Web Release / MinSizeRel: optimize for download size and link-time code removal across all libraries.
# Measured on skirmish (2026-11-21): index.wasm 14.95 MB -> 8.34 MB (brotli 3.50 -> 2.41 MB). Applied before
# any target so engine, third-party and client objects share the LTO format. OFF restores -O3 without LTO.
if(EMSCRIPTEN)
    option(AIVERSE_WEB_OPTIMIZE_SIZE "Web Release: -Oz and LTO" ON)
    # SIMD rule (docs/simd.md, 2026-12-16): WebAssembly SIMD128 for the engine's vector kernels (AIVERSE_SIMD_WASM128)
    # and the compiler's own vectorization. Compile and link (LTO generates code at link time). Every browser since
    # 2023 runs it (Safari 16.4+); OFF builds the scalar fallback for older browsers.
    option(AIVERSE_WEB_SIMD "Web: WebAssembly SIMD128 (-msimd128)" ON)
    if(AIVERSE_WEB_SIMD)
        add_compile_options(-msimd128)
        add_link_options(-msimd128)
    endif()
    # WebXR sessions (roadmap xr-ar X9b): opt-in so web games without XR keep their startup size. aiversebuild turns it
    # on when game.json enables XR; the runtime then compiles engine/xr/WebXrHost.cpp and links
    # engine/platform/web/webxr.js as --pre-js. Set before any target so every translation unit sees the same API.
    option(AIVERSE_WEB_XR "Web: WebXR immersive-vr / immersive-ar session host" OFF)
    if(AIVERSE_WEB_XR)
        add_compile_definitions(AIVERSE_WEB_XR=1)
        add_link_options("SHELL:--pre-js ${CMAKE_CURRENT_SOURCE_DIR}/engine/platform/web/webxr.js")
    endif()
    option(AIVERSE_WEB_KEEP_SHADER_COMMENTS "Keep original audited Web shader source literals" OFF)
    if(AIVERSE_WEB_KEEP_SHADER_COMMENTS)
        add_compile_definitions(AIVERSE_WEB_KEEP_SHADER_COMMENTS=1)
    endif()
    # livepatch-web-code (4.2.0, docs/livepatch.md "Web: code:<id> through side modules"): the opt-in dynamic Debug
    # flavour. Every object is position independent and the game client is linked with -sMAIN_MODULE=1 so dlopen can
    # load a project module rebuilt as a WebAssembly side module (<build>/livepatch-modules/<id>.wasm). Set before
    # any target. Debug only: Release web exports keep -Oz/LTO and never load code.
    option(AIVERSE_NATIVE_HOT_RELOAD "Debug: also build project native modules as hot-loadable shared libraries" OFF)
    if(AIVERSE_NATIVE_HOT_RELOAD)
        if(CMAKE_BUILD_TYPE AND NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
            message(FATAL_ERROR "AIVERSE_NATIVE_HOT_RELOAD on the web is a Debug-only flavour (CMAKE_BUILD_TYPE=Debug)")
        endif()
        add_compile_options(-fPIC)
        add_compile_definitions(AIVERSE_NATIVE_HOT_WEB=1)
    endif()
    if(AIVERSE_WEB_OPTIMIZE_SIZE)
        add_compile_options("$<$<CONFIG:Release,MinSizeRel>:-Oz>" "$<$<CONFIG:Release,MinSizeRel>:-flto>")
        add_link_options("$<$<CONFIG:Release,MinSizeRel>:-Oz>" "$<$<CONFIG:Release,MinSizeRel>:-flto>")
    endif()
endif()

# MARKUP in a Release build (docs/markup.md "MARKUP in a Release build", Studio Build window, game.json
# "markup.release"): compiles MARKUP, LivePatch and (with the bridge identity) the Agent Bridge client into
# Release so testers can mark problems on the real build and send them to the agent. Off by default. It opens
# a development back door (live edits of the running game, a network client to the bridge), so it never goes
# together with the protected build: both at once stop the configure. The MARKUP code is guarded with
# "!defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)"; Debug builds are unchanged.
set(AIVERSE_MARKUP_RELEASE OFF CACHE BOOL "MARKUP, LivePatch and the Agent Bridge client in Release builds (development risk)")
if(AIVERSE_MARKUP_RELEASE)
    if(AIVERSE_PROTECTED_KEY OR AIVERSE_PROTECT_STRIP OR AIVERSE_PROTECT_SERVER_URL)
        message(FATAL_ERROR "AIVERSE_MARKUP_RELEASE cannot be combined with the protected build: MARKUP opens live edits and the Agent Bridge in the shipped binary")
    endif()
    add_compile_definitions(AIVERSE_MARKUP_RELEASE=1)
    message(WARNING "MARKUP in Release: this build carries MARKUP, LivePatch and the Agent Bridge client. Do not publish it.")
endif()

# Protected build, Stage 3 (docs/protected-build.md): make a shipped binary harder to read.
# Set by aiversebuild when protection is on; OFF leaves every build byte-for-byte as before and
# never touches Debug. Hidden default visibility shrinks the symbol surface a reverse-engineer
# reads; symbols that must stay exported keep attribute((visibility("default"))) — Android JNI
# entry points are JNIEXPORT, so they survive. The symbol table is then stripped at link (Windows
# Release already omits it; web drops the wasm name/debug sections with -g0). Applied before any
# target so engine, third-party and client objects are built the same way.
set(AIVERSE_PROTECT_STRIP OFF CACHE BOOL "Protected build: hidden symbol visibility + strip the symbol table")
# Shipped build size (docs/build-size.md). Set by aiversebuild for packaged Release clients unless
# game.json "packaging.optimizeSize" is false; OFF leaves the build as before and Debug is never touched.
# It reuses the protected-build strip above (hidden visibility + stripped symbol table: on Android the
# visibility alone removes the exported symbol table of every engine function from libmain.so) and adds:
#   - per-function / per-object sections and --gc-sections (ELF) or -dead_strip (Apple) so the linker drops
#     code and constant data no entry point reaches; identical code folding where the linker is lld;
#   - AIVERSE_STRIP_FOREIGN_SHADERS: shader text the platform's graphics backend can never compile is
#     replaced by an empty literal (Metal source outside Apple, engine/gfx/MetalShaderSource.h).
# Web already links with -Oz and LTO (AIVERSE_WEB_OPTIMIZE_SIZE above), so only the shader part applies there.
set(AIVERSE_RELEASE_SIZE OFF CACHE BOOL "Packaged Release: drop unreached sections, strip symbols and foreign shader text")
if(AIVERSE_PROTECT_STRIP OR AIVERSE_RELEASE_SIZE)
    add_compile_options("$<$<NOT:$<CONFIG:Debug>>:-fvisibility=hidden>"
                        "$<$<NOT:$<CONFIG:Debug>>:-fvisibility-inlines-hidden>")
    if(EMSCRIPTEN)
        add_link_options("$<$<NOT:$<CONFIG:Debug>>:-g0>")
    elseif(APPLE)
        add_link_options("$<$<NOT:$<CONFIG:Debug>>:LINKER:-x>")
    elseif(NOT MSVC)
        add_link_options("$<$<NOT:$<CONFIG:Debug>>:LINKER:-s>")
    endif()
    if(AIVERSE_PROTECT_STRIP)
        message(STATUS "AIVERSE protected build: symbol stripping on")
    endif()
endif()
if(AIVERSE_RELEASE_SIZE)
    add_compile_definitions("$<$<NOT:$<CONFIG:Debug>>:AIVERSE_STRIP_FOREIGN_SHADERS=1>")
    if(MSVC)
        # Release already implies them without /DEBUG; explicit so a /DEBUG (PDB) build keeps them.
        add_link_options("$<$<NOT:$<CONFIG:Debug>>:/OPT:REF>" "$<$<NOT:$<CONFIG:Debug>>:/OPT:ICF>")
    elseif(NOT EMSCRIPTEN)
        add_compile_options("$<$<NOT:$<CONFIG:Debug>>:-ffunction-sections>" "$<$<NOT:$<CONFIG:Debug>>:-fdata-sections>")
        if(APPLE)
            add_link_options("$<$<NOT:$<CONFIG:Debug>>:LINKER:-dead_strip>")
        else()
            add_link_options("$<$<NOT:$<CONFIG:Debug>>:LINKER:--gc-sections>")
            if(ANDROID)
                # The NDK links with lld: fold functions whose code is identical (address-significance safe).
                add_link_options("$<$<NOT:$<CONFIG:Debug>>:LINKER:--icf=safe>")
                add_compile_options("$<$<NOT:$<CONFIG:Debug>>:-faddrsig>")
            endif()
        endif()
    endif()
    message(STATUS "AIVERSE release size: unreached sections dropped, symbols stripped, foreign shader text removed")
endif()

# Protected build, Stage 6 (docs/protected-build.md, "Native code obfuscation"). A per-build seed from
# aiversebuild (hex, < 2^63):
#  - AIVERSE_OBFUSCATE + AIVERSE_OBF_SEED for the engine's protection code (aiverse_pack) and the project's
#    native modules (engine/game/native/Build.cmake): AIVERSE_OBF(...) literals and constants are hidden
#    (engine/core/Obfuscate.h);
#  - per-build code layout where the linker is lld (Android NDK; Linux when -fuse-ld=lld links): every function
#    in its own section, shuffled with the seed, so byte signatures and offsets differ from build to build.
set(AIVERSE_PROTECT_OBF_SEED "" CACHE STRING "Protected build: per-build obfuscation seed (hex), set by aiversebuild")
if(AIVERSE_PROTECT_OBF_SEED AND NOT EMSCRIPTEN AND NOT APPLE AND NOT MSVC)
    set(_aiverse_protect_lld OFF)
    if(ANDROID)
        set(_aiverse_protect_lld ON)
    else()
        include(CheckLinkerFlag)
        check_linker_flag(CXX "-fuse-ld=lld" AIVERSE_HAVE_LLD)
        if(AIVERSE_HAVE_LLD)
            add_link_options("$<$<NOT:$<CONFIG:Debug>>:-fuse-ld=lld>")
            set(_aiverse_protect_lld ON)
        endif()
    endif()
    if(_aiverse_protect_lld)
        math(EXPR _aiverse_shuffle_seed "${AIVERSE_PROTECT_OBF_SEED} & 2147483647")
        add_compile_options("$<$<NOT:$<CONFIG:Debug>>:-ffunction-sections>")
        add_link_options("$<$<NOT:$<CONFIG:Debug>>:LINKER:--shuffle-sections=.text.*=${_aiverse_shuffle_seed}>")
        message(STATUS "AIVERSE protected build: per-build code layout on")
    endif()
endif()

set(AIVERSE_DESKTOP OFF)
if(AIVERSE_PLATFORM MATCHES "^(macos|windows|linux)$")
    set(AIVERSE_DESKTOP ON)
endif()

option(AIVERSE_BUILD_MEDICAL_SDK "Build the separate Medical SDK package for distribution" OFF)
if(AIVERSE_BUILD_MEDICAL_SDK AND AIVERSE_PLATFORM STREQUAL "linux")
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()
option(AIVERSE_BUILD_RENDER_SDK "Build desktop renderer language bindings" OFF)
if(AIVERSE_BUILD_RENDER_SDK)
    if(NOT AIVERSE_DESKTOP)
        message(FATAL_ERROR "The headless renderer SDK requires a desktop target")
    endif()
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()
option(AIVERSE_BUILD_TESTS "Build unit tests" ${AIVERSE_DESKTOP})
# Languages must be enabled in the highest common directory of their targets.
# VIVID's real Metal GPU test is Objective-C++ (.mm); enabling OBJCXX only
# inside engine/character/vivid left CMAKE_OBJCXX_COMPILE_OBJECT undefined
# while generating the macOS build. Keep this opt-in for desktop tests only.
if(AIVERSE_PLATFORM STREQUAL "macos" AND AIVERSE_BUILD_TESTS)
    enable_language(OBJCXX)
endif()
option(AIVERSE_BUILD_HEADLESS "Build headless runner" ${AIVERSE_DESKTOP})
option(AIVERSE_BUILD_CLIENT "Build the game client" ON)
option(AIVERSE_BUILD_TOOLS "Build aiversebuild packager" ${AIVERSE_DESKTOP})
option(AIVERSE_BUILD_SERVER "Build the network game server and the network bot client" ${AIVERSE_DESKTOP})

# Register Objective-C++ in the ROOT directory before creating any targets.
# CMake does not propagate a language enabled only in a child directory back
# to parent-scoped targets; otherwise it can fail with CMAKE_OBJCXX_COMPILE_OBJECT.
# Desktop builds prefer HTML5 Studio when the web bundle and platform dependencies exist
# (studio_mac.command / studio_windows.cmd build the bundle first; -DAIVERSE_BUILD_STUDIO_HTML5=OFF skips it).
set(AIVERSE_STUDIO_WEB_DIST "${PROJECT_SOURCE_DIR}/apps/studio-web/dist" CACHE PATH "Built Studio web assets")
set(_aiverse_studio_default OFF)
if(AIVERSE_PLATFORM MATCHES "^(macos|windows)$" AND EXISTS "${AIVERSE_STUDIO_WEB_DIST}/index.html")
    set(_aiverse_studio_default ON)
elseif(AIVERSE_PLATFORM STREQUAL "linux" AND EXISTS "${AIVERSE_STUDIO_WEB_DIST}/index.html"
       AND (NOT DEFINED AIVERSE_VULKAN OR AIVERSE_VULKAN))
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(STUDIO_GTK_DEFAULT QUIET webkit2gtk-4.1>=2.40)
        find_package(SQLite3 QUIET)
        if(STUDIO_GTK_DEFAULT_FOUND AND SQLite3_FOUND)
            set(_aiverse_studio_default ON)
        endif()
    endif()
endif()
option(AIVERSE_BUILD_STUDIO_HTML5 "Build the HTML5 Studio desktop editor" ${_aiverse_studio_default})
# The ImGui map editor (apps/editor UI, target aiverse_editor) was removed in 5.0: HTML5 Studio is the editor.
# -DAIVERSE_BUILD_EDITOR=OFF stays accepted so existing scripts keep configuring.
if(AIVERSE_BUILD_EDITOR)
    message(FATAL_ERROR "AIVERSE_BUILD_EDITOR: the ImGui editor was removed in 5.0. Build HTML5 Studio with -DAIVERSE_BUILD_STUDIO_HTML5=ON (target aiverse_studio); see docs/migration-5.0.md.")
endif()
# Motion Director guided animation (sequencer, target points, root paths, motion providers). Ships in 4.1.0; OFF keeps
# the editor operations and the Studio panel out of the build, so 4.0.0 behaviour is unchanged.
option(AIVERSE_MOTION_DIRECTOR "Motion Director guided-animation editor surfaces (on by default since 4.1.0; OFF builds drop motion_* ops and the Studio panel)" ON)
# MIMIC mocap from ordinary video (mocap_* editor operations, Studio panel). Ships in 4.2.0: the default turns ON by
# itself once the integrator bumps project(AIVERSE VERSION) to 4.2.0, so 4.1.x builds stay unchanged. OFF keeps the
# editor surfaces out of the build; the engine/animation/capture headers and their tests are always built.
if(PROJECT_VERSION VERSION_GREATER_EQUAL 4.2.0)
    set(AIVERSE_VIDEO_MOCAP_DEFAULT ON)
else()
    set(AIVERSE_VIDEO_MOCAP_DEFAULT OFF)
endif()
option(AIVERSE_VIDEO_MOCAP "MIMIC video mocap editor surfaces (on by default from 4.2.0; OFF builds drop mocap_* ops and the Studio panel)" ${AIVERSE_VIDEO_MOCAP_DEFAULT})
if(APPLE AND AIVERSE_BUILD_STUDIO_HTML5)
    enable_language(OBJCXX)
endif()

# Explicit system Khronos libktx support for BasisLZ/ETC1S and UASTC.
# OFF by default: no hidden vendoring, network fetch or platform dependency.
option(AIVERSE_TEXTURE_WITH_LIBKTX "Use installed libktx Basis Universal KTX2 transcoder" OFF)
option(AIVERSE_TEXTURE_WITH_OPENEXR "Use installed OpenEXR 3 for ZIP/PIZ/tiled HDR textures" OFF)
if(AIVERSE_TEXTURE_WITH_OPENEXR)
    find_package(OpenEXR 3 CONFIG REQUIRED)
    if(NOT TARGET OpenEXR::OpenEXR)
        message(FATAL_ERROR "AIVERSE_TEXTURE_WITH_OPENEXR requires OpenEXR::OpenEXR target")
    endif()
endif()
if(AIVERSE_TEXTURE_WITH_LIBKTX)
    find_path(AIVERSE_LIBKTX_INCLUDE_DIR NAMES ktx.h REQUIRED)
    find_library(AIVERSE_LIBKTX_LIBRARY NAMES ktx REQUIRED)
    add_library(aiverse_texture_libktx INTERFACE)
    target_include_directories(aiverse_texture_libktx INTERFACE "${AIVERSE_LIBKTX_INCLUDE_DIR}")
    target_link_libraries(aiverse_texture_libktx INTERFACE "${AIVERSE_LIBKTX_LIBRARY}")
    target_compile_definitions(aiverse_texture_libktx INTERFACE AIVERSE_TEXTURE_WITH_LIBKTX=1)
endif()

# Sample games: the official template packages of the package catalog (AIVERSE-PACKAGES), installed into one
# folder by tools/pkg/fetch_templates.py and named by engine id (skirmish, mushrooms, ...). Tests, the default
# client content and CI read them from here; the engine repository itself carries no games.
if(DEFINED ENV{AIVERSE_TEMPLATES_DIR})
    set(_aiverse_templates_default "$ENV{AIVERSE_TEMPLATES_DIR}")
elseif(DEFINED ENV{AIVERSE_PACKAGES_HOME})
    set(_aiverse_templates_default "$ENV{AIVERSE_PACKAGES_HOME}/templates")
elseif(WIN32 AND DEFINED ENV{USERPROFILE})
    set(_aiverse_templates_default "$ENV{USERPROFILE}/.aiverse/packages/templates")
else()
    set(_aiverse_templates_default "$ENV{HOME}/.aiverse/packages/templates")
endif()
file(TO_CMAKE_PATH "${_aiverse_templates_default}" _aiverse_templates_default)
set(AIVERSE_TEMPLATES_DIR "${_aiverse_templates_default}" CACHE PATH "Installed template packages (sample games)")
file(TO_CMAKE_PATH "${AIVERSE_TEMPLATES_DIR}" AIVERSE_TEMPLATES_DIR)
option(AIVERSE_FETCH_TEMPLATES "Install the template packages at configure time when they are missing" ON)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
if(AIVERSE_BUILD_TESTS)
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/test-python.txt" CONTENT "$<$<BOOL:${Python3_Interpreter_FOUND}>:${Python3_EXECUTABLE}\n>")
endif()
if(AIVERSE_FETCH_TEMPLATES AND NOT EXISTS "${AIVERSE_TEMPLATES_DIR}/skirmish/game.json")
    if(Python3_Interpreter_FOUND)
        message(STATUS "Installing the template packages into ${AIVERSE_TEMPLATES_DIR}")
        execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/pkg/fetch_templates.py"
                                --out "${AIVERSE_TEMPLATES_DIR}" RESULT_VARIABLE _aiverse_fetch OUTPUT_QUIET)
        if(NOT _aiverse_fetch EQUAL 0)
            message(WARNING "Could not install the template packages (offline?): tests that play the sample games will fail. "
                            "Run python3 tools/pkg/fetch_templates.py later.")
        endif()
    endif()
endif()
if(NOT AIVERSE_PORTABLE_PATHS)   # packages resolve it at run time (engine/platform/TemplatesDir.h)
    add_compile_definitions(AIVERSE_TEMPLATES_DIR="${AIVERSE_TEMPLATES_DIR}")
endif()
add_custom_target(aiverse_fetch_templates
    COMMAND "$<IF:$<BOOL:${Python3_EXECUTABLE}>,${Python3_EXECUTABLE},python3>" "${CMAKE_CURRENT_SOURCE_DIR}/tools/pkg/fetch_templates.py" --out "${AIVERSE_TEMPLATES_DIR}"
    COMMENT "Installing / updating the template packages" VERBATIM)

# Game being built (aiversebuild overrides these).
set(AIVERSE_CONTENT_DIR "${AIVERSE_TEMPLATES_DIR}/skirmish" CACHE PATH "Game content folder (contains game.json)")
# build folders configured when the sample games lived in the engine (games/, then templates/) keep working
if(NOT EXISTS "${AIVERSE_CONTENT_DIR}/game.json" AND AIVERSE_CONTENT_DIR MATCHES "/(games|templates)/([^/]+)/?$")
    if(EXISTS "${AIVERSE_TEMPLATES_DIR}/${CMAKE_MATCH_2}/game.json")
        set(AIVERSE_CONTENT_DIR "${AIVERSE_TEMPLATES_DIR}/${CMAKE_MATCH_2}" CACHE PATH "Game content folder (contains game.json)" FORCE)
    endif()
endif()
set(AIVERSE_ENGINE_ASSETS "${CMAKE_CURRENT_SOURCE_DIR}/engine/assets")
set(AIVERSE_GAME_NAME "AIVERSE Game" CACHE STRING "Display name")
set(AIVERSE_GAME_ID "com.aiverse.game" CACHE STRING "Bundle / application id")
set(AIVERSE_GAME_VERSION "0.1.0" CACHE STRING "Version string")
set(AIVERSE_GAME_BUILD "1" CACHE STRING "Build number")
set(AIVERSE_GAME_EXECUTABLE "AiverseGame" CACHE STRING "Executable / bundle file name")
set(AIVERSE_APPLE_TEAM_ID "" CACHE STRING "Apple development team id (iOS signing)")
set(AIVERSE_GEN_DIR "" CACHE PATH "Generated packaging assets from aiversebuild (icons)")
# Native plugins selected by aiversebuild (plugins/*/plugin.json): sources, frameworks, Info.plist keys.
# Exported projects (Android/iOS) carry plugins.cmake next to this file.
set(AIVERSE_PLUGINS_FILE "${CMAKE_CURRENT_SOURCE_DIR}/plugins.cmake" CACHE FILEPATH "Generated by aiversebuild")
set(AIVERSE_PLUGIN_SOURCES "")
set(AIVERSE_PLUGIN_FRAMEWORKS "")
set(AIVERSE_PLUGIN_PLIST_XML "")
set(AIVERSE_PLUGIN_INCLUDE_DIRS "")
set(AIVERSE_PLUGIN_LIBRARIES "")
set(AIVERSE_PLUGIN_RUNTIME_FILES "")
if(EXISTS "${AIVERSE_PLUGINS_FILE}")
    include("${AIVERSE_PLUGINS_FILE}")
    message(STATUS "AIVERSE plugins: ${AIVERSE_PLUGIN_NAMES}")
endif()

if(MSVC)
    # /bigobj: big translation units (tests.cpp, editor WorldInspect.cpp) exceed the default COFF section limit
    add_compile_options(/W4 /permissive- /fp:precise /utf-8 /bigobj /wd4100 /wd4505)
    # Shader literals are forwarded through variadic macros. Use the conforming
    # C++ preprocessor; the legacy MSVC path does not preserve all token boundaries.
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/Zc:preprocessor>)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
    add_compile_options(-Wall -Wextra -fno-fast-math)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wpedantic>)
    if(WIN32)
        add_compile_options(-Wno-cast-function-type) # GetProcAddress casts are intended
    endif()
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        # GCC only (Linux gcc, MinGW). The compact one-line style used across the engine trips
        # -Wmisleading-indentation, and -Wdangling-reference flags every `const Json& x = f(j[...], "path")`
        # although Json::operator[] returns a reference into the document. Both are disabled.
        add_compile_options(-Wno-misleading-indentation $<$<COMPILE_LANGUAGE:CXX>:-Wno-dangling-reference>)
        # GCC 12+ -O3 reports these from inside libstdc++ (vector::assign, std::sort, memcpy); they stay visible
        # as warnings but do not fail -DCMAKE_COMPILE_WARNING_AS_ERROR=ON builds.
        add_compile_options(-Wno-error=array-bounds -Wno-error=stringop-overflow -Wno-error=nonnull)
        if(CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 12)
            add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wno-error=dangling-pointer>)
        endif()
    endif()
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        # Clang only (Linux clang, Emscripten, NDK, Apple). Embedded shader sources exceed the C++ minimum string
        # length (65536) that -Wpedantic checks; Clang accepts them (MSVC's own limit: tools/msvc/check_string_limits.py).
        add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wno-overlength-strings>)
    endif()
    if(EMSCRIPTEN)
        # EM_ASM blocks name their arguments $0, $1...; -Wpedantic flags each as a '$' in an identifier.
        add_compile_options(-Wno-dollar-in-identifier-extension)
    endif()
endif()

# Rewrites -g* in the Debug / RelWithDebInfo flags of every enabled language; call again after a later
# enable_language().
macro(aiverse_apply_debug_info)
    if(DEFINED _aiverse_g)
        foreach(_lang C CXX OBJC OBJCXX)
            foreach(_cfg DEBUG RELWITHDEBINFO)
                if(DEFINED CMAKE_${_lang}_FLAGS_${_cfg})
                    string(REGEX REPLACE "(^| )-g[^ ]*" "" _aiverse_flags "${CMAKE_${_lang}_FLAGS_${_cfg}}")
                    string(STRIP "${_aiverse_flags} ${_aiverse_g}" CMAKE_${_lang}_FLAGS_${_cfg})
                endif()
            endforeach()
        endforeach()
    endif()
endmacro()
# Build memory (docs/agents/contracts/build-testing.md "Build memory"): debug-info level of Debug and
# RelWithDebInfo objects on GCC / Clang. Debug info is a large part of a unit's peak compiler memory.
# Empty keeps the compiler default (-g, on Apple Clang standalone/full types). "lines" keeps file:line
# backtraces (-gline-tables-only / -g1) without variable or type info; run-tests.sh uses it.
# Code generation does not depend on it.
set(AIVERSE_DEBUG_INFO "" CACHE STRING "Debug info for Debug/RelWithDebInfo: empty (compiler default -g), full, limited, lines, none")
set_property(CACHE AIVERSE_DEBUG_INFO PROPERTY STRINGS "" full limited lines none)
if(AIVERSE_DEBUG_INFO AND NOT MSVC)
    if(AIVERSE_DEBUG_INFO STREQUAL "full")
        set(_aiverse_g "-g")
    elseif(AIVERSE_DEBUG_INFO STREQUAL "limited")
        set(_aiverse_g "-g")
        if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            set(_aiverse_g "-g -fno-standalone-debug")
        endif()
    elseif(AIVERSE_DEBUG_INFO STREQUAL "lines")
        set(_aiverse_g "-g1")
        if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            set(_aiverse_g "-gline-tables-only")
        endif()
    elseif(AIVERSE_DEBUG_INFO STREQUAL "none")
        set(_aiverse_g "")
    else()
        message(FATAL_ERROR "AIVERSE_DEBUG_INFO must be empty, full, limited, lines or none: ${AIVERSE_DEBUG_INFO}")
    endif()
    aiverse_apply_debug_info()
    message(STATUS "Debug info: ${AIVERSE_DEBUG_INFO} (${_aiverse_g})")
endif()

# ---------------------------------------------------------------------------
# Core: deterministic simulation (no platform code, no float in gameplay)
# ---------------------------------------------------------------------------
add_library(aiverse_engine STATIC
    engine/core/Fixed.cpp
    engine/core/FixedMath.cpp
    engine/spatial/CubeSphere.cpp
    engine/data/Json.cpp
    engine/data/JsonCompose.cpp
    engine/sim/Simulation.cpp
    engine/sim/Replay.cpp
    engine/sim/ReplayKeyframes.cpp
    engine/sim/ScenarioTimeline.cpp
    engine/sim/ProjectileData.cpp)
target_include_directories(aiverse_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# A direct engine build must enforce the same policy with CTest disabled.
# Run on every build so newly added source files are checked without reconfiguration.
add_custom_target(aiverse_ecs_check
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/ecs/check_ecs.py" "${CMAKE_CURRENT_SOURCE_DIR}"
    COMMENT "Checking ECS declarations and component ownership"
    VERBATIM)
add_dependencies(aiverse_engine aiverse_ecs_check)
# Replay build id (engine/sim/Replay.h): float replays only play on the build that recorded them.
set_source_files_properties(engine/sim/Replay.cpp PROPERTIES COMPILE_DEFINITIONS "AIVERSE_ENGINE_VERSION=\"${PROJECT_VERSION}\"")
# PHYSIS nature simulation installs itself from a map "physis" block in
# Simulation::setup for every game module (engine/physis/PhysisAutoInstall.cpp).
# OFF drops it from the link; maps with a "physis" block then run without it.
option(AIVERSE_SIM_PHYSIS "Install PHYSIS automatically from map data" ON)
# PHYSIS worker lanes (engine/physis/PhysisParallel.h) use std::thread.
if(NOT EMSCRIPTEN)
    find_package(Threads REQUIRED)
    target_link_libraries(aiverse_engine PUBLIC Threads::Threads)
endif()
if(AIVERSE_SIM_PHYSIS)
    target_sources(aiverse_engine PRIVATE engine/physis/PhysisAutoInstall.cpp)
    target_compile_definitions(aiverse_engine PRIVATE AIVERSE_SIM_PHYSIS=1)
endif()
# Tests that rely on assert() must keep it in Release (CMake adds NDEBUG): undefine NDEBUG for the
# target on every compiler (GCC/Clang/AppleClang/clang-cl: -UNDEBUG, MSVC: /UNDEBUG).
function(aiverse_keep_test_asserts target)
    target_compile_options(${target} PRIVATE
        $<$<CXX_COMPILER_ID:AppleClang,Clang,GNU>:-UNDEBUG>
        $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG>)
endfunction()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    enable_testing()
    if(Python3_Interpreter_FOUND)
        add_test(NAME engine_layers COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/layers_subsystems_test.py)
    endif()
    add_executable(aiverse_physical_units_test tests/physical_units_test.cpp)
    target_include_directories(aiverse_physical_units_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME physical_units COMMAND aiverse_physical_units_test)

    add_executable(aiverse_coordinate_frames_test tests/coordinate_frames_test.cpp engine/core/Fixed.cpp)
    target_include_directories(aiverse_coordinate_frames_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME coordinate_frames COMMAND aiverse_coordinate_frames_test)

    # Numeric mode: the same source in the build's mode and, in a deterministic build, also in the float mode.
    add_executable(aiverse_numeric_mode_test tests/numeric_mode_test.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp)
    target_include_directories(aiverse_numeric_mode_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME numeric_mode COMMAND aiverse_numeric_mode_test)
    if(AIVERSE_NUMERIC_MODE STREQUAL "deterministic")
        add_executable(aiverse_numeric_mode_float_test tests/numeric_mode_test.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp)
        target_include_directories(aiverse_numeric_mode_float_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_definitions(aiverse_numeric_mode_float_test PRIVATE AIVERSE_NUMERIC_FLOAT=1)
        add_test(NAME numeric_mode_float COMMAND aiverse_numeric_mode_float_test)
    endif()

    add_executable(aiverse_time_series_test tests/time_series_test.cpp)
    target_include_directories(aiverse_time_series_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME time_series COMMAND aiverse_time_series_test)
endif()

# ECS 2.0 opt-in correctness suites imported from feature/ecs-architecture-benchmarks.
# This does NOT enable production parallel scheduling or change default gameplay.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    enable_testing()
    find_package(Threads REQUIRED)
    foreach(test_name IN ITEMS
            ecs_experiments_test
            ecs_wave_executor_test
            ecs_guarded_world_test
            ecs_snapshot_delta_test
            ecs_scene_hierarchy_test
            ecs_scene_hierarchy_simulation_test
            ecs_scene_runtime_test
            ecs_multiworld_test
            ecs_scene_load_coordinator_test
            ecs_scene_resource_pipeline_test
            ecs_scene_streaming_cells_test
            ecs_shared_static_components_test
            ecs_prefab_static_catalog_test
            ecs_static_scene_integration_test
            ecs_static_scene_multidomain_test
            ecs_static_scene_editor_contract_test
            ecs_cow_snapshot_test
            ecs_cow_exception_test
            ecs_cow_parallel_test
            ecs_guarded_parallel_test
            ecs_guarded_failure_test
            ecs_wave_replay_test
            ecs_simulation_bridge_test
            ecs_system_access_test
            ecs_world_access_test
            ecs_player_entities_test)
        add_executable(aiverse_${test_name} tests/${test_name}.cpp)
        target_link_libraries(aiverse_${test_name} PRIVATE aiverse_engine Threads::Threads)
        add_test(NAME ${test_name} COMMAND aiverse_${test_name})
    endforeach()
    add_executable(aiverse_ecs_shared_static_bench tests/ecs_shared_static_bench.cpp)
    target_link_libraries(aiverse_ecs_shared_static_bench PRIVATE aiverse_engine Threads::Threads)
    add_executable(aiverse_ecs_shared_static_rss_bench
        tests/ecs_shared_static_rss_bench.cpp)
    target_link_libraries(aiverse_ecs_shared_static_rss_bench PRIVATE
        aiverse_engine Threads::Threads)
endif()

option(AIVERSE_ENABLE_PHYSICS "Build optional Box3D physics module" OFF)
if(AIVERSE_ENABLE_PHYSICS)
    add_subdirectory(engine/physics)
elseif(AIVERSE_BUILD_MEDICAL_SDK OR (AIVERSE_BUILD_ANATOMY_FPS_DEMO AND AIVERSE_DESKTOP))
    add_subdirectory(engine/physics EXCLUDE_FROM_ALL)
endif()
add_subdirectory(engine/meta)
# Small, portable Caverns CPU tests, independent of optional Box3D/RHI.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_subdirectory(tests/caverns)
endif()

# The one gameplay host: grid systems (units, orders, economy, combat, garrisons, AI) and, on world-space maps, actor systems
add_library(aiverse_game STATIC
    engine/game/HostSystems.cpp   # whole-match systems chosen by data: actor (engine/actor), registered game systems
    engine/game/GameData.cpp
    engine/game/MapGrid.cpp
    engine/game/MapHpa.cpp
    engine/game/MapGridSphere.cpp
    engine/game/MapHpaSphere.cpp
    engine/game/FlowField.cpp
    engine/game/Surface.cpp
    engine/game/GameCore.cpp
    engine/game/TransmuteMap.cpp
    engine/game/GameCoreAccess.cpp
    engine/game/LiveEdits.cpp
    engine/game/Planets.cpp
    engine/game/Economy.cpp
    engine/game/Units.cpp
    engine/game/ProjectilePrograms.cpp
    engine/game/Combat.cpp
    engine/game/World.cpp
    engine/game/Vision.cpp
    engine/game/FogMemory.cpp
    engine/game/Triggers.cpp
    engine/game/Dungeon.cpp
    engine/game/Settlers.cpp
    engine/game/Lanes.cpp
    engine/game/Avoidance.cpp
    engine/game/EffectsData.cpp
    engine/game/Effects.cpp
    engine/game/SkillObjects.cpp
    engine/game/Skills.cpp
    engine/game/ComputerPlayerHost.cpp
    engine/game/OriginalsData.cpp
    engine/game/Originals.cpp
    engine/game/FidelityData.cpp
    engine/game/Fidelity.cpp
    engine/game/ModesData.cpp
    engine/game/Modes.cpp
    engine/game/PlaytestIntent.cpp     # agent playtest (docs/playtest.md): intent source, match driver, observer, report
    engine/game/PlaytestHost.cpp
    engine/playtest/Playtest.cpp
    engine/playtest/PlaytestReport.cpp)
# World-space actor host is optional in packaged clients; shared world
# geometry, streaming and collision remain available independently.
option(AIVERSE_GAME_WITH_ACTOR_SYSTEMS "Include world-space actor simulation systems" ON)
target_link_libraries(aiverse_game PUBLIC aiverse_world)
if(AIVERSE_GAME_WITH_ACTOR_SYSTEMS)
    target_link_libraries(aiverse_game PUBLIC aiverse_actor)
else()
    if(AIVERSE_BUILD_TESTS OR AIVERSE_BUILD_HEADLESS OR AIVERSE_BUILD_SERVER OR AIVERSE_BUILD_STUDIO_HTML5)
        message(FATAL_ERROR "AIVERSE_GAME_WITH_ACTOR_SYSTEMS=OFF is for packaged clients only")
    endif()
    target_compile_definitions(aiverse_game PUBLIC AIVERSE_GAME_NO_ACTOR_SYSTEMS=1)
endif()
# The voxel sandbox game (games/voxel-sandbox/native) registers its match systems with the game host itself.
option(AIVERSE_GAME_WITH_VOXEL_SYSTEMS "Include voxel match simulation systems" ON)
if(NOT AIVERSE_GAME_WITH_VOXEL_SYSTEMS)
    if(AIVERSE_BUILD_TESTS OR AIVERSE_BUILD_HEADLESS OR AIVERSE_BUILD_SERVER OR AIVERSE_BUILD_STUDIO_HTML5)
        message(FATAL_ERROR "AIVERSE_GAME_WITH_VOXEL_SYSTEMS=OFF is for packaged clients only")
    endif()
    target_compile_definitions(aiverse_game PUBLIC AIVERSE_GAME_NO_VOXEL_SYSTEMS=1)
endif()
target_link_libraries(aiverse_game PUBLIC aiverse_engine)
# Shared recurring work policy for data-driven population decisions.
# The one vehicle system of every host (docs/driving.md, AGENTS.md "no genre split"): components, the per-tick step,
# the race adapter. The grid-map host (engine/game/Driving.cpp) and the metre-map host (engine/actor/ActorVehicles.cpp)
# only implement its world queries.
add_library(aiverse_vehicles STATIC engine/vehicles/Vehicles.cpp engine/vehicles/VehicleRules.cpp
    engine/vehicles/VehiclePersistence.cpp engine/vehicles/VehicleStep.cpp engine/vehicles/VehicleRace.cpp)
add_library(AIVERSE::vehicles ALIAS aiverse_vehicles)
target_include_directories(aiverse_vehicles PUBLIC "${PROJECT_SOURCE_DIR}")   # engine never includes libraries/ (docs/architecture-layers.md)
target_link_libraries(aiverse_vehicles PUBLIC aiverse_engine)
target_link_libraries(aiverse_game PUBLIC aiverse_vehicles)
add_subdirectory(libraries)
# Projectile motion and impact use the shared ECS mechanics in engine/mechanics (moved down from libraries, L3);
# engine targets never link library packages.
# Prove public shared mechanics can execute in unrelated native genre hosts.
# The target uses AIVERSE::libraries, never aiverse_game or aiverse_actor.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_ecs_cross_host_mechanics_test
        tests/ecs_cross_host_mechanics_test.cpp)
    target_link_libraries(aiverse_ecs_cross_host_mechanics_test PRIVATE
        aiverse_engine AIVERSE::libraries)
    add_test(NAME ecs_cross_host_mechanics_test
        COMMAND aiverse_ecs_cross_host_mechanics_test)

    add_executable(aiverse_ecs_transmute_test tests/ecs_transmute_test.cpp)
    target_include_directories(aiverse_ecs_transmute_test PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME ecs_transmute_test COMMAND aiverse_ecs_transmute_test)
    add_executable(aiverse_transmute_demo_test demos/transmute/main.cpp)
    target_link_libraries(aiverse_transmute_demo_test PRIVATE aiverse_engine aiverse_world AIVERSE::InputFlow AIVERSE::lib_transmute)
    add_test(NAME transmute_demo COMMAND aiverse_transmute_demo_test)
    add_executable(aiverse_transmute_document_test tests/libraries/transmute_document_test.cpp
        engine/data/Json.cpp engine/core/Fixed.cpp)
    target_include_directories(aiverse_transmute_document_test PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME transmute_document COMMAND aiverse_transmute_document_test)

    add_executable(aiverse_ecs_transmute_host_test tests/ecs_transmute_host_test.cpp)
    target_link_libraries(aiverse_ecs_transmute_host_test PRIVATE aiverse_engine)
    add_test(NAME ecs_transmute_host_test COMMAND aiverse_ecs_transmute_host_test)
endif()
# Agent playtest observer, report and frames (engine/playtest, docs/playtest.md).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_playtest_test tests/playtest_test.cpp)
    target_link_libraries(aiverse_playtest_test PRIVATE aiverse_game)
    add_test(NAME playtest_test COMMAND aiverse_playtest_test)
    if(AIVERSE_BUILD_HEADLESS)
        add_test(NAME playtest_headless COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/playtest_headless.py
            $<TARGET_FILE:aiverse_headless> ${CMAKE_CURRENT_SOURCE_DIR})
        set_tests_properties(playtest_headless PROPERTIES TIMEOUT 600 ENVIRONMENT "AIVERSE_TEMPLATES_DIR=${AIVERSE_TEMPLATES_DIR}")
    endif()
endif()
# Shared AI planning acceptance (native independent ECS hosts).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_ecs_ai_planning_test tests/ecs_ai_planning_test.cpp)
    target_link_libraries(aiverse_ecs_ai_planning_test PRIVATE aiverse_engine AIVERSE::lib_behavior)
    add_test(NAME ecs_ai_planning_test COMMAND aiverse_ecs_ai_planning_test)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_ecs_ai_context_test tests/ecs_ai_context_test.cpp)
    target_link_libraries(aiverse_ecs_ai_context_test PRIVATE aiverse_engine AIVERSE::lib_behavior)
    add_test(NAME ecs_ai_context_test COMMAND aiverse_ecs_ai_context_test)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_ecs_ai_adaptive_test tests/ecs_ai_adaptive_test.cpp)
    target_link_libraries(aiverse_ecs_ai_adaptive_test PRIVATE aiverse_engine AIVERSE::lib_behavior AIVERSE::lib_diplomacy)
    add_test(NAME ecs_ai_adaptive_test COMMAND aiverse_ecs_ai_adaptive_test)
    add_executable(aiverse_ecs_ai_treaty_delivery_test tests/ecs_ai_treaty_delivery_test.cpp)
    target_link_libraries(aiverse_ecs_ai_treaty_delivery_test PRIVATE aiverse_engine AIVERSE::lib_behavior AIVERSE::lib_diplomacy)
    add_test(NAME ecs_ai_treaty_delivery_test COMMAND aiverse_ecs_ai_treaty_delivery_test)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_ecs_ai_runtime_test tests/ecs_ai_runtime_test.cpp)
    target_link_libraries(aiverse_ecs_ai_runtime_test PRIVATE aiverse_engine AIVERSE::lib_behavior)
    add_test(NAME ecs_ai_runtime_test COMMAND aiverse_ecs_ai_runtime_test
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/libraries/behavior/planning.json)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_behavior_data_tests tests/libraries/behavior_data_tests.cpp)
    target_link_libraries(aiverse_behavior_data_tests PRIVATE aiverse_engine AIVERSE::lib_behavior)
    add_test(NAME library_behavior_data COMMAND aiverse_behavior_data_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/libraries/behavior)
endif()
if(AIVERSE_BUILD_TOOLS AND NOT EMSCRIPTEN)
    add_executable(aiverse_ai_tool tools/ai/behavior_main.cpp)
    target_link_libraries(aiverse_ai_tool PRIVATE aiverse_engine AIVERSE::lib_behavior)
    if(AIVERSE_BUILD_TESTS)
        add_test(NAME library_behavior_cli COMMAND ${CMAKE_COMMAND}
            -DTOOL=$<TARGET_FILE:aiverse_ai_tool>
            -DEXAMPLES=${CMAKE_CURRENT_SOURCE_DIR}/examples/libraries/behavior
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/libraries/behavior_cli.cmake)
    endif()
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_ecs_ai_shared_channels_test tests/ecs_ai_shared_channels_test.cpp)
    target_link_libraries(aiverse_ecs_ai_shared_channels_test PRIVATE aiverse_engine AIVERSE::lib_behavior)
    add_test(NAME ecs_ai_shared_channels_test COMMAND aiverse_ecs_ai_shared_channels_test
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/libraries/behavior/shared-planning.json)
endif()
include(engine/game/native/Build.cmake)
# LivePatch Stage 35: loader of hot-reloadable native module libraries (desktop: tests and opt-in Debug hosts;
# web: the opt-in dynamic Debug flavour, livepatch-web-code).
if((NOT EMSCRIPTEN AND NOT ANDROID AND NOT IOS AND (AIVERSE_BUILD_TESTS OR AIVERSE_NATIVE_HOT_RELOAD)) OR
   (EMSCRIPTEN AND AIVERSE_NATIVE_HOT_RELOAD))
    add_library(aiverse_native_hot STATIC engine/game/NativeHotReload.cpp)
    target_include_directories(aiverse_native_hot PUBLIC "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_native_hot PUBLIC cxx_std_20)
    target_link_libraries(aiverse_native_hot PUBLIC aiverse_game aiverse_pack ${CMAKE_DL_LIBS})
endif()
# agent-mech: mechanics of the top-100 strategy games plan (stances, transports, ...)
file(GLOB AIVERSE_MECH_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/engine/game/Mech*.cpp)
list(REMOVE_ITEM AIVERSE_MECH_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/engine/game/MechAI.cpp")
target_sources(aiverse_game PRIVATE ${AIVERSE_MECH_SOURCES} engine/game/Save.cpp engine/game/Campaign.cpp   # + save states, campaigns
    engine/game/Strategic.cpp)   # strategic map: provinces, armies, battles on GameCore
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_strategic_ai_diplomacy_test tests/strategic_ai_diplomacy_test.cpp)
    target_link_libraries(aiverse_strategic_ai_diplomacy_test PRIVATE aiverse_game)
    add_test(NAME strategic_ai_diplomacy COMMAND aiverse_strategic_ai_diplomacy_test)
    add_executable(aiverse_collider_shape_tests tests/game/collider_shape.cpp)
    target_include_directories(aiverse_collider_shape_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_collider_shape_tests PRIVATE aiverse_game)
    add_test(NAME collider_shape COMMAND aiverse_collider_shape_tests)
    add_executable(aiverse_ecs_derived_test tests/game/ecs_derived.cpp)
    target_include_directories(aiverse_ecs_derived_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_ecs_derived_test PRIVATE aiverse_game)
    add_test(NAME ecs_derived COMMAND aiverse_ecs_derived_test)
    set_tests_properties(ecs_derived PROPERTIES ENVIRONMENT "AIVERSE_VISION=check")

    add_executable(aiverse_map_waves_test tests/game/map_waves.cpp)
    target_include_directories(aiverse_map_waves_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_map_waves_test PRIVATE aiverse_game)
    add_test(NAME map_waves COMMAND aiverse_map_waves_test)

    add_executable(aiverse_map_regions_test tests/game/map_regions.cpp)
    target_include_directories(aiverse_map_regions_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_map_regions_test PRIVATE aiverse_game)
    add_test(NAME map_regions COMMAND aiverse_map_regions_test)

    add_executable(aiverse_script_data_test tests/game/script_data.cpp)
    target_link_libraries(aiverse_script_data_test PRIVATE aiverse_game)
    add_test(NAME script_data COMMAND aiverse_script_data_test)
    add_executable(aiverse_native_system_test tests/game/native_system.cpp examples/genres/rts/idle/native/GameRules.cpp
        examples/native/income/Income.cpp)
    target_link_libraries(aiverse_native_system_test PRIVATE aiverse_game)
    add_test(NAME native_system COMMAND aiverse_native_system_test)
    add_executable(aiverse_prompt_ecs_test tests/game/prompt_ecs.cpp)
    target_link_libraries(aiverse_prompt_ecs_test PRIVATE aiverse_game)
    add_test(NAME prompt_ecs COMMAND aiverse_prompt_ecs_test)
    if(Python3_EXECUTABLE)
        add_test(NAME script_query_access COMMAND "${Python3_EXECUTABLE}" tests/game/script_queries.py)
        set_tests_properties(script_query_access PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
    endif()
endif()
# Optional simulation systems of packaged clients (packaging.engineModules, tools/aiversebuild).
# A system that runs only when its rules block is present can be left out: OFF compiles the adapter
# `stub` (engine/game/disabled/) instead of its sources; the adapter keeps the system inactive and
# makes rules that need it fail with a readable error. Packaged clients only - the editor, tests,
# headless runner, servers and HTML5 Studio always build every system.
# `TARGET <library>` puts the sources into a presentation library instead of aiverse_game.
function(aiverse_game_module var description stub)
    cmake_parse_arguments(PARSE_ARGV 3 _module "" "TARGET" "")
    if(NOT _module_TARGET)
        set(_module_TARGET aiverse_game)
    endif()
    option(${var} "${description}" ON)
    if(${var})
        target_sources(${_module_TARGET} PRIVATE ${_module_UNPARSED_ARGUMENTS})
    else()
        if(AIVERSE_BUILD_TESTS OR AIVERSE_BUILD_HEADLESS OR AIVERSE_BUILD_SERVER OR AIVERSE_BUILD_STUDIO_HTML5)
            message(FATAL_ERROR "${var}=OFF is for packaged clients only; turn off the editor, tests, headless runner, server and HTML5 Studio")
        endif()
        target_sources(${_module_TARGET} PRIVATE ${stub})
    endif()
endfunction()

# Only the built-in decision policy is optional. The shared controller
# host, registered controllers, AI presets and save archive remain linked.
aiverse_game_module(AIVERSE_GAME_WITH_COMPUTER_PLAYER "Include built-in computer-player decision policy"
    engine/game/disabled/ComputerPlayer.cpp
    engine/game/ComputerPlayer.cpp engine/game/ComputerPlayerOriginals.cpp
    engine/game/ComputerPlayerFidelity.cpp engine/game/ComputerPlayerTerrain.cpp
    engine/game/ComputerPlayerTactics.cpp engine/game/MechAI.cpp)
if(NOT AIVERSE_GAME_WITH_COMPUTER_PLAYER)
    target_compile_definitions(aiverse_game PUBLIC AIVERSE_GAME_NO_BUILTIN_COMPUTER_PLAYER=1)
endif()

# Every game: hypnotised sends, per point counters and the controller registry. Controllers of concrete games
# register from the game's native modules (games/<game>/native).
target_sources(aiverse_game PRIVATE engine/game/Hypnosis.cpp engine/game/AIControllers.cpp)

# Localization: string tables, plurals, language choice (presentation only, no sim dependency).
# Project tools read JSON directly. Only the game adapter needs typed rules.
# aiverse_text: right-to-left shaping/reorder and font coverage/metrics (no dependencies; the UI
# font engine and the tools share it). Translation.cpp: the agent translation round trip.
add_library(aiverse_text STATIC engine/i18n/TextDirection.cpp engine/i18n/FontSet.cpp)
target_include_directories(aiverse_text PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE third_party/stb)
add_library(aiverse_i18n_tables STATIC
    engine/i18n/SourceStrings.cpp
    engine/i18n/Localization.cpp
    engine/i18n/GameLanguage.cpp
    engine/i18n/SystemLanguage.cpp
    engine/i18n/Translation.cpp
    engine/i18n/ProjectLocalization.cpp)
target_link_libraries(aiverse_i18n_tables PUBLIC aiverse_engine aiverse_text)
add_library(aiverse_i18n STATIC engine/game/Localize.cpp)
target_link_libraries(aiverse_i18n PUBLIC aiverse_game aiverse_i18n_tables)
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_i18n_text_tests tests/i18n/i18n_text_tests.cpp)
    target_link_libraries(aiverse_i18n_text_tests PRIVATE aiverse_i18n_tables)
    add_test(NAME i18n_text COMMAND aiverse_i18n_text_tests ${CMAKE_CURRENT_SOURCE_DIR}/engine/assets/fonts/ui.ttf)
endif()
if(APPLE)
    target_link_libraries(aiverse_i18n_tables PUBLIC "-framework CoreFoundation")
endif()

# ---------------------------------------------------------------------------
# Resource packs (.rpak). The runtime links only the zstd decoder; host tools that write packs
# link aiverse_pack_writer, which carries the full zstd library (in host builds the decoder target
# forwards to it, see below).
# ---------------------------------------------------------------------------
set(AIVERSE_WEB_PRE_JS "" CACHE FILEPATH "Web protected build with an online key: activation pre-js (set by aiversebuild)")
set(AIVERSE_CONTENT_PACK "" CACHE FILEPATH "Prebuilt content.rpak to ship instead of loose content (set by aiversebuild)")
# Host builds (tools or tests on) also compile the full zstd for pack writers; there aiverse_zstd_dec
# forwards to it, so a binary that mixes runtime and tool libraries carries one zstd copy instead of two
# (GNU ld rejects the duplicate symbols). Packaged builds (aiversebuild: tools/tests OFF) keep the
# small decoder-only library unless AIVERSE_ZSTD_ENCODER asks for the encoder (a game that writes
# compressed caches at run time, such as compact STRATA mesh-page archives).
option(AIVERSE_ZSTD_ENCODER "Link the full zstd (encoder too) into packaged builds" OFF)
if(AIVERSE_BUILD_TOOLS OR AIVERSE_BUILD_TESTS OR AIVERSE_ZSTD_ENCODER)
    find_package(Threads REQUIRED)
    add_library(aiverse_zstd STATIC third_party/zstd/zstd.c)
    target_link_libraries(aiverse_zstd PUBLIC Threads::Threads)
    if(NOT MSVC)
        target_compile_options(aiverse_zstd PRIVATE -w)
    endif()
    add_library(aiverse_zstd_dec INTERFACE)
    target_link_libraries(aiverse_zstd_dec INTERFACE aiverse_zstd)
else()
    add_library(aiverse_zstd_dec STATIC third_party/zstd/zstddeclib.c)
    if(NOT MSVC)
        target_compile_options(aiverse_zstd_dec PRIVATE -w)
    endif()
endif()
# HTTP fetcher for chunk downloads, per platform (see engine/pack/Chunks.h).
if(AIVERSE_PLATFORM STREQUAL "windows")
    set(AIVERSE_PACK_HTTP engine/pack/http/HttpWin.cpp)
elseif(AIVERSE_PLATFORM STREQUAL "macos" OR AIVERSE_PLATFORM STREQUAL "ios")
    set(AIVERSE_PACK_HTTP engine/pack/http/HttpApple.mm)
elseif(AIVERSE_PLATFORM STREQUAL "android")
    set(AIVERSE_PACK_HTTP engine/pack/http/HttpAndroid.cpp)
elseif(AIVERSE_PLATFORM STREQUAL "web")
    set(AIVERSE_PACK_HTTP engine/pack/http/HttpWeb.cpp)
elseif(UNIX)
    set(AIVERSE_PACK_HTTP engine/pack/http/HttpCurl.cpp)
else()
    set(AIVERSE_PACK_HTTP engine/pack/http/HttpNone.cpp)
endif()
# Shared crypto primitives (Monocypher, compiled once): XChaCha20-Poly1305 AEAD and BLAKE2b, used
# by the battle transport (aiverse_net) and by protected-build pack encryption (aiverse_pack).
# One library so the single monocypher.c translation unit is never linked twice into one binary.
add_library(aiverse_crypto STATIC third_party/monocypher/monocypher.c)
set_source_files_properties(third_party/monocypher/monocypher.c PROPERTIES COMPILE_OPTIONS "$<IF:$<BOOL:${MSVC}>,/w,-w>")
target_include_directories(aiverse_crypto PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_library(aiverse_pack STATIC engine/pack/Volume.cpp engine/pack/Pack.cpp engine/pack/PackCrypto.cpp engine/pack/ProtectedKey.cpp engine/pack/Sha256.cpp engine/pack/Chunks.cpp ${AIVERSE_PACK_HTTP})
if(WIN32)
    target_link_libraries(aiverse_pack PRIVATE bcrypt)   # PackCrypto: BCryptGenRandom
endif()
# Protected build (docs/protected-build.md): aiversebuild passes the build's scrambled resource key
# as a comma-separated byte list; the runtime reconstructs it in ProtectedKey.cpp. Empty = ordinary
# build (no encryption, protectedBuildKey() returns null).
set(AIVERSE_PROTECTED_KEY "" CACHE STRING "Wrapped per-build resource key (byte list), set by aiversebuild --protect")
# Stage 5: the key is wrapped with the build's own layout (random share + byte order), the binary pins its
# content pack (TOC digest) and can refuse to unlock under a debugger. All set by aiversebuild.
set(AIVERSE_PROTECT_SHARE "" CACHE STRING "Protected build: 32-byte key layout share (byte list)")
set(AIVERSE_PROTECT_PERM "" CACHE STRING "Protected build: 32-byte key layout byte order (byte list)")
set(AIVERSE_PROTECT_CONTENT "" CACHE STRING "Protected build: BLAKE2b-256 TOC digest of the build's content pack (byte list)")
set(AIVERSE_PROTECT_ANTIDEBUG "" CACHE STRING "Protected build: refuse to unlock content under a debugger (1/0)")
if(AIVERSE_PROTECT_OBF_SEED)
    target_compile_definitions(aiverse_pack PRIVATE AIVERSE_OBFUSCATE=1 "AIVERSE_OBF_SEED=${AIVERSE_PROTECT_OBF_SEED}ull")
endif()
if(AIVERSE_PROTECTED_KEY)
    if(NOT AIVERSE_PROTECT_SHARE OR NOT AIVERSE_PROTECT_PERM)
        message(FATAL_ERROR "AIVERSE_PROTECTED_KEY needs AIVERSE_PROTECT_SHARE and AIVERSE_PROTECT_PERM (set by aiversebuild)")
    endif()
    target_compile_definitions(aiverse_pack PRIVATE
        "AIVERSE_PROTECTED_KEY=${AIVERSE_PROTECTED_KEY}"
        "AIVERSE_PROTECT_SHARE=${AIVERSE_PROTECT_SHARE}"
        "AIVERSE_PROTECT_PERM=${AIVERSE_PROTECT_PERM}")
    if(AIVERSE_PROTECT_CONTENT)
        target_compile_definitions(aiverse_pack PRIVATE "AIVERSE_PROTECT_CONTENT=${AIVERSE_PROTECT_CONTENT}")
    endif()
    if(NOT AIVERSE_PROTECT_ANTIDEBUG STREQUAL "")
        target_compile_definitions(aiverse_pack PRIVATE "AIVERSE_PROTECT_ANTIDEBUG=${AIVERSE_PROTECT_ANTIDEBUG}")
    endif()
endif()
# Online ("server") key source, Stage 4: AIVERSE_PROTECTED_KEY then holds the scrambled build secret, and
# the runtime fetches the build's grant from the key server before mounting the pack (ProtectedKey.cpp).
# All byte lists; empty = not a server-key build.
set(AIVERSE_PROTECT_SERVER_URL "" CACHE STRING "Protected build: key server URL (byte list), set by aiversebuild")
set(AIVERSE_PROTECT_BUILD_ID "" CACHE STRING "Protected build: 16-byte build id (byte list)")
set(AIVERSE_PROTECT_KCV "" CACHE STRING "Protected build: 8-byte key check value (byte list)")
set(AIVERSE_PROTECT_CACHE "" CACHE STRING "Protected build: keep the server grant on the device (1/0)")
if(AIVERSE_PROTECT_SERVER_URL)
    if(NOT AIVERSE_PROTECTED_KEY OR NOT AIVERSE_PROTECT_BUILD_ID OR NOT AIVERSE_PROTECT_KCV)
        message(FATAL_ERROR "AIVERSE_PROTECT_SERVER_URL needs AIVERSE_PROTECTED_KEY, AIVERSE_PROTECT_BUILD_ID and AIVERSE_PROTECT_KCV")
    endif()
    target_compile_definitions(aiverse_pack PRIVATE
        "AIVERSE_PROTECT_SERVER_URL=${AIVERSE_PROTECT_SERVER_URL}"
        "AIVERSE_PROTECT_BUILD_ID=${AIVERSE_PROTECT_BUILD_ID}"
        "AIVERSE_PROTECT_KCV=${AIVERSE_PROTECT_KCV}")
    if(NOT AIVERSE_PROTECT_CACHE STREQUAL "")
        target_compile_definitions(aiverse_pack PRIVATE "AIVERSE_PROTECT_CACHE=${AIVERSE_PROTECT_CACHE}")
    endif()
endif()
find_package(Threads)
if(Threads_FOUND)
    target_link_libraries(aiverse_pack PUBLIC Threads::Threads)
endif()
if(WIN32)
    # PackCrypto::randomKey uses BCryptGenRandom (MSVC and MinGW).
    target_link_libraries(aiverse_pack PUBLIC bcrypt)
endif()
if(AIVERSE_PLATFORM STREQUAL "windows")
    target_link_libraries(aiverse_pack PUBLIC winhttp)
elseif(AIVERSE_PLATFORM STREQUAL "macos" OR AIVERSE_PLATFORM STREQUAL "ios")
    set_source_files_properties(engine/pack/http/HttpApple.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(aiverse_pack PUBLIC "-framework Foundation")
elseif(AIVERSE_PLATFORM STREQUAL "web")
    target_link_options(aiverse_pack PUBLIC -sFETCH=1)
elseif(UNIX AND NOT ANDROID)
    target_link_libraries(aiverse_pack PUBLIC ${CMAKE_DL_LIBS})
endif()
target_link_libraries(aiverse_pack PRIVATE aiverse_zstd_dec aiverse_crypto)
target_include_directories(aiverse_pack PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# Player mods (docs/mods.md): mod.json format, Ed25519 trust like Studio plugins, load order, conflicts and the
# content overlay. Runtime library of the client; Workspace uses it for the mods_* MCP operations.
add_library(aiverse_mods STATIC engine/mods/Mods.cpp engine/mods/Ed25519.cpp)
target_link_libraries(aiverse_mods PUBLIC aiverse_engine aiverse_pack PRIVATE aiverse_crypto)
target_include_directories(aiverse_mods PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(aiverse_mods PUBLIC cxx_std_20)
add_library(AIVERSE::mods ALIAS aiverse_mods)
if(AIVERSE_BUILD_TOOLS OR AIVERSE_BUILD_TESTS)
    add_library(aiverse_pack_writer STATIC engine/pack/VolumeWriter.cpp engine/pack/PackWriter.cpp engine/pack/Unpacker.cpp)
    target_link_libraries(aiverse_pack_writer PUBLIC aiverse_pack aiverse_engine aiverse_zstd)
endif()

# ---------------------------------------------------------------------------
# Networking: transports (UDP, WebSocket), rollback lockstep session, lobby client.
# The server part needs no game data and no graphics.
# ---------------------------------------------------------------------------
add_library(aiverse_net STATIC
    engine/net/Loopback.cpp
    engine/net/Socket.cpp
    engine/net/LanDiscovery.cpp
    engine/net/PlainHttp.cpp
    engine/net/Reliable.cpp
    engine/net/Udp.cpp
    engine/net/WebSocket.cpp
    engine/net/Protocol.cpp
    engine/net/Rollback.cpp
    engine/net/lockstep/Desync.cpp
    engine/net/lockstep/MatchRecord.cpp
    engine/net/lockstep/TimeTravel.cpp   # time-travel debugger (docs/time-travel.md)
    engine/net/NetClient.cpp
    # secure battle transport + hosted battles (agent-net-mobile, docs/battle-net.md)
    engine/net/Crypto.cpp
    engine/net/MatchTicket.cpp
    engine/net/BattleProtocol.cpp
    engine/net/SimNet.cpp
    engine/net/SecureUdp.cpp
    engine/net/BattleJoin.cpp)
target_link_libraries(aiverse_net PUBLIC aiverse_engine PRIVATE aiverse_crypto)
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_mp_execution_tests tests/mp_execution.cpp)
    target_link_libraries(aiverse_mp_execution_tests PRIVATE aiverse_engine)
    add_test(NAME mp_execution COMMAND aiverse_mp_execution_tests)
    add_executable(aiverse_ecs_cow_rollback_session_test tests/ecs_cow_rollback_session_test.cpp)
    target_link_libraries(aiverse_ecs_cow_rollback_session_test PRIVATE aiverse_net Threads::Threads)
    add_test(NAME ecs_cow_rollback_session_test COMMAND aiverse_ecs_cow_rollback_session_test)
endif()

if(WIN32)
    target_link_libraries(aiverse_net PUBLIC ws2_32 bcrypt)
elseif(EMSCRIPTEN)
    target_link_options(aiverse_net PUBLIC -lwebsocket.js)
endif()

# Lockstep multiplayer module (engine/net/lockstep/Lockstep.h, docs/lockstep.md): session, client, replays and
# desync diagnosis live in aiverse_net; the room server in aiverse_net_server when it is built.
add_library(aiverse_lockstep INTERFACE)
target_link_libraries(aiverse_lockstep INTERFACE aiverse_net)
add_library(AIVERSE::lockstep ALIAS aiverse_lockstep)

# Replica: generic server-authoritative replication (agent-replica, docs/replica.md). No game, physics or genre deps.
add_library(aiverse_net_replica STATIC
    engine/net/replica/ReplicaSchema.cpp
    engine/net/replica/ReplicaServer.cpp
    engine/net/replica/ReplicaClient.cpp)
target_link_libraries(aiverse_net_replica PUBLIC aiverse_net)
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    enable_testing()
    file(GLOB AIVERSE_REPLICA_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/replica/*.cpp)
    add_executable(aiverse_replica_tests ${AIVERSE_REPLICA_TEST_SOURCES})
    target_link_libraries(aiverse_replica_tests PRIVATE aiverse_net_replica)
    add_test(NAME aiverse_replica_tests COMMAND aiverse_replica_tests)
endif()

# COLLAB: collaborative editing core (docs/collab.md) — document operations, host order, replica, per-author
# undo, presence. Transport-agnostic, no Studio, game or library deps.
add_library(aiverse_collab STATIC
    engine/collab/Document.cpp
    engine/collab/Session.cpp
    engine/collab/Link.cpp
    engine/collab/Relay.cpp)
target_link_libraries(aiverse_collab PUBLIC aiverse_net)
add_library(AIVERSE::collab ALIAS aiverse_collab)
# tools/ is not part of a game's exported sources (aiversebuild exportSources): the relay is an engine-tree tool.
if(NOT EMSCRIPTEN AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/collab/relay_main.cpp")
    # Room relay for sessions over the internet, run by the game developer on their own machine (docs/collab.md C8).
    add_executable(aiverse_collab_relay tools/collab/relay_main.cpp)
    target_link_libraries(aiverse_collab_relay PRIVATE aiverse_collab)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_collab_tests tests/collab/collab_tests.cpp)
    target_link_libraries(aiverse_collab_tests PRIVATE aiverse_collab)
    add_test(NAME collab_tests COMMAND aiverse_collab_tests)
    add_executable(aiverse_collab_link_tests tests/collab/collab_link_tests.cpp)
    target_link_libraries(aiverse_collab_link_tests PRIVATE aiverse_collab)
    add_test(NAME collab_link_tests COMMAND aiverse_collab_link_tests)
    add_executable(aiverse_collab_relay_tests tests/collab/collab_relay_tests.cpp)
    target_link_libraries(aiverse_collab_relay_tests PRIVATE aiverse_collab)
    add_test(NAME collab_relay_tests COMMAND aiverse_collab_relay_tests)
    # Native side of the browser participant interop test (apps/studio-web tests/collabWebInterop.test.mjs).
    add_executable(aiverse_collab_web_host tests/collab/collab_web_host.cpp)
    target_link_libraries(aiverse_collab_web_host PRIVATE aiverse_collab)
    find_program(AIVERSE_NODE_FOR_TESTS node)
    if(AIVERSE_NODE_FOR_TESTS)
        add_test(NAME collab_web_interop
            COMMAND ${AIVERSE_NODE_FOR_TESTS} --experimental-strip-types --test tests/collabWebInterop.test.mjs
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/apps/studio-web)
        set_tests_properties(collab_web_interop PROPERTIES ENVIRONMENT "AIVERSE_COLLAB_WEB_HOST=$<TARGET_FILE:aiverse_collab_web_host>" TIMEOUT 120)
    endif()
endif()

# gRPC client + protobuf codegen (agent-grpc, docs/grpc.md). Libraries are opt-in (EXCLUDE_FROM_ALL);
# tests / probe build on desktop.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/engine/grpc/CMakeLists.txt")
    add_subdirectory(engine/grpc)
endif()

add_library(aiverse_net_server STATIC
    engine/net/server/Server.cpp
    engine/net/server/ServerVoice.cpp
    engine/net/server/ServerMatch.cpp
    engine/net/server/Matchmaker.cpp
    engine/net/server/ServerHosted.cpp
    engine/net/server/BattleControl.cpp
    engine/net/server/ServerReserved.cpp
    engine/net/server/ServerExtension.cpp)
target_link_libraries(aiverse_net_server PUBLIC aiverse_net aiverse_voice_relay)
target_link_libraries(aiverse_lockstep INTERFACE aiverse_net_server)   # lockstep module: the room server too

# Online backend client (engine/net/online/Online.h, docs/online-backend.md): accounts, cloud saves, leaderboards and
# matchmaking against tools/online/server.py. Host code: the platform HTTP stack, match tickets, meta codecs.
add_library(aiverse_online STATIC engine/net/online/Online.cpp)
target_link_libraries(aiverse_online PUBLIC aiverse_net aiverse_pack aiverse_meta_client PRIVATE aiverse_meta_codec)
add_library(AIVERSE::online ALIAS aiverse_online)
# The `online` table for a game's UI Lua (engine/net/online/OnlineLua.h); game clients link it.
add_library(aiverse_online_lua STATIC engine/net/online/OnlineLua.cpp)
target_link_libraries(aiverse_online_lua PUBLIC aiverse_online aiverse_lua)
# Game data on the network side: match loading like the game (tile maps) and the server's verdict
# (re-simulating a match nobody settled). Server, bot client and net tests share it.
# Not part of the game client: exported source trees (aiversebuild iOS / Android / web) don't ship apps/server.
# Hosted battles (agent-net-mobile, docs/battle-net.md): headless load harness with the HeroDuel stand-in
# module; used by aiverse_battle, aiverse_battle_tests and the editor's battle_net_simulate op.
if(NOT EMSCRIPTEN AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/apps/battle/BattleLoad.cpp")
    add_library(aiverse_battle_load STATIC apps/battle/BattleLoad.cpp)
    target_link_libraries(aiverse_battle_load PUBLIC aiverse_net_server)
    target_include_directories(aiverse_battle_load PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    # RTS-module battles (top-down projects: topdown_arena, extraction, Drone Fall) on the same harness (agent-df-hero-net)
    add_library(aiverse_battle_units STATIC apps/battle/UnitBattle.cpp)
    target_link_libraries(aiverse_battle_units PUBLIC aiverse_battle_load aiverse_game)
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/apps/server/GameData.cpp")
    add_library(aiverse_net_game STATIC apps/server/GameData.cpp)
    target_link_libraries(aiverse_net_game PUBLIC aiverse_net_server aiverse_game)
endif()

# SYNAPSE: on-device neural inference (ONNX reader, planner, CPU reference kernels; GPU twins in GpuNeural.h).
add_library(aiverse_neural STATIC engine/neural/OnnxReader.cpp engine/neural/NeuralSession.cpp engine/neural/NeuralDataset.cpp engine/neural/NeuralImage.cpp)
target_include_directories(aiverse_neural PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(aiverse_neural PUBLIC cxx_std_20)
target_link_libraries(aiverse_neural PUBLIC Threads::Threads)   # SessionOptions::workers (engine/core/WorkerPool.h)
add_library(AIVERSE::neural ALIAS aiverse_neural)
if(EMSCRIPTEN AND NOT AIVERSE_WEB_EXCEPTIONS STREQUAL "wasm")
    # The ONNX reader and the planner report bad or unsupported models through exceptions caught at the API boundary
    # (loadOnnx / planModel). Web builds turn exceptions off by default, which would abort the page on such a model, so
    # SYNAPSE compiles with JS exceptions and asks the final link for them. Other engine code stays without them.
    target_compile_options(aiverse_neural PRIVATE -fexceptions)
    target_link_options(aiverse_neural INTERFACE -fexceptions)
endif()
# SYNAPSE N4: NeuralPolicy ECS component + batched system, SYNDS1 dataset recorder.
add_library(aiverse_neural_policy STATIC engine/neural/NeuralPolicy.cpp)
target_link_libraries(aiverse_neural_policy PUBLIC aiverse_neural aiverse_engine)
add_library(AIVERSE::neural_policy ALIAS aiverse_neural_policy)
# SYNAPSE N5: neural locomotion provider for Motion Director.
add_library(aiverse_neural_motion STATIC engine/animation/director/NeuralLocomotionProvider.cpp)
target_link_libraries(aiverse_neural_motion PUBLIC aiverse_neural aiverse_motionweave_core)
add_library(AIVERSE::neural_motion ALIAS aiverse_neural_motion)
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_neural_tests tests/neural/neural_tests.cpp)
    target_link_libraries(aiverse_neural_tests PRIVATE aiverse_neural)
    add_test(NAME neural_tests COMMAND aiverse_neural_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/neural/fixtures)   # SYNAPSE CPU reference vs onnxruntime outputs
    add_executable(aiverse_neural_policy_test tests/neural/neural_policy_test.cpp)
    target_link_libraries(aiverse_neural_policy_test PRIVATE aiverse_neural_policy)
    add_test(NAME neural_policy_test COMMAND aiverse_neural_policy_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/neural/fixtures)   # trained policy in a headless match
    add_executable(aiverse_neural_motion_test tests/neural/neural_motion_test.cpp)
    target_link_libraries(aiverse_neural_motion_test PRIVATE aiverse_neural_motion aiverse_zstd_dec)
    add_test(NAME neural_motion_test COMMAND aiverse_neural_motion_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/neural/fixtures)   # neural locomotion at an unseen speed
    add_executable(aiverse_neural_image_test tests/neural/neural_image_test.cpp)
    target_link_libraries(aiverse_neural_image_test PRIVATE aiverse_neural)
    add_test(NAME neural_image_test COMMAND aiverse_neural_image_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/neural/fixtures)   # x2 upscaler vs bilinear on a held-out frame
    if(EMSCRIPTEN)   # same tests in WebAssembly under node: fixtures read straight from the host file system
        foreach(_neural_test aiverse_neural_tests aiverse_neural_policy_test aiverse_neural_motion_test aiverse_neural_image_test)
            target_link_options(${_neural_test} PRIVATE -sNODERAWFS=1 -sALLOW_MEMORY_GROWTH=1)
        endforeach()
    endif()
endif()

# ---------------------------------------------------------------------------
# Audio (presentation only): software mixer, sound banks from data, procedural synth, music
# streaming; the output device comes from miniaudio (CoreAudio, AAudio/OpenSL ES, Web Audio,
# WASAPI, ALSA/PulseAudio). Without a device it runs silently.
# ---------------------------------------------------------------------------
if(APPLE)
    enable_language(OBJC)   # miniaudio's AVAudioSession / CoreAudio code is Objective-C
    aiverse_apply_debug_info()
    set(AIVERSE_MINIAUDIO_IMPL engine/audio/MiniaudioImpl.m)
else()
    set(AIVERSE_MINIAUDIO_IMPL engine/audio/MiniaudioImpl.c)
endif()
add_library(aiverse_audio STATIC
    engine/audio/AudioEngine.cpp
    engine/audio/AudioCapture.cpp
    engine/audio/AudioMixer.cpp
    engine/audio/AudioReverb.cpp
    engine/audio/AudioDecode.cpp
    engine/audio/Synth.cpp
    engine/audio/gen/NoteRender.cpp
    engine/audio/gen/SoundDescribe.cpp
    engine/audio/gen/DescribeWords.cpp
    engine/audio/gen/MusicCompose.cpp
    engine/audio/gen/ProceduralSound.cpp
    engine/audio/SpeechPlayer.cpp
    ${AIVERSE_MINIAUDIO_IMPL})
target_link_libraries(aiverse_audio PUBLIC aiverse_engine)
set_source_files_properties(${AIVERSE_MINIAUDIO_IMPL} PROPERTIES COMPILE_OPTIONS "$<IF:$<BOOL:${MSVC}>,/w,-w>")
if(APPLE)
    target_link_libraries(aiverse_audio PUBLIC "-framework CoreFoundation" "-framework AudioToolbox")
    if(AIVERSE_PLATFORM STREQUAL "ios")
        target_link_libraries(aiverse_audio PUBLIC "-framework AVFoundation")
    else()
        target_link_libraries(aiverse_audio PUBLIC "-framework CoreAudio")
    endif()
elseif(AIVERSE_PLATFORM STREQUAL "linux" OR AIVERSE_PLATFORM STREQUAL "android")
    target_link_libraries(aiverse_audio PUBLIC ${CMAKE_DL_LIBS})
    if(AIVERSE_PLATFORM STREQUAL "linux")
        find_package(Threads REQUIRED)
        target_link_libraries(aiverse_audio PUBLIC Threads::Threads m)
    endif()
endif()

# ---------------------------------------------------------------------------
# VOICE: voice chat for multiplayer (docs/voice-chat.md). Opus 1.5.2 (BSD-3) built from third_party/opus as plain
# C with float SILK/CELT and no SIMD/RTCD/DNN, the same sources natively and under Emscripten. Opt-in: games link
# AIVERSE::voice only when game.json has "voice".
# ---------------------------------------------------------------------------
add_library(aiverse_opus STATIC
        third_party/opus/celt/bands.c
        third_party/opus/celt/celt.c
        third_party/opus/celt/celt_encoder.c
        third_party/opus/celt/celt_decoder.c
        third_party/opus/celt/cwrs.c
        third_party/opus/celt/entcode.c
        third_party/opus/celt/entdec.c
        third_party/opus/celt/entenc.c
        third_party/opus/celt/kiss_fft.c
        third_party/opus/celt/laplace.c
        third_party/opus/celt/mathops.c
        third_party/opus/celt/mdct.c
        third_party/opus/celt/modes.c
        third_party/opus/celt/pitch.c
        third_party/opus/celt/celt_lpc.c
        third_party/opus/celt/quant_bands.c
        third_party/opus/celt/rate.c
        third_party/opus/celt/vq.c
        third_party/opus/silk/CNG.c
        third_party/opus/silk/code_signs.c
        third_party/opus/silk/init_decoder.c
        third_party/opus/silk/decode_core.c
        third_party/opus/silk/decode_frame.c
        third_party/opus/silk/decode_parameters.c
        third_party/opus/silk/decode_indices.c
        third_party/opus/silk/decode_pulses.c
        third_party/opus/silk/decoder_set_fs.c
        third_party/opus/silk/dec_API.c
        third_party/opus/silk/enc_API.c
        third_party/opus/silk/encode_indices.c
        third_party/opus/silk/encode_pulses.c
        third_party/opus/silk/gain_quant.c
        third_party/opus/silk/interpolate.c
        third_party/opus/silk/LP_variable_cutoff.c
        third_party/opus/silk/NLSF_decode.c
        third_party/opus/silk/NSQ.c
        third_party/opus/silk/NSQ_del_dec.c
        third_party/opus/silk/PLC.c
        third_party/opus/silk/shell_coder.c
        third_party/opus/silk/tables_gain.c
        third_party/opus/silk/tables_LTP.c
        third_party/opus/silk/tables_NLSF_CB_NB_MB.c
        third_party/opus/silk/tables_NLSF_CB_WB.c
        third_party/opus/silk/tables_other.c
        third_party/opus/silk/tables_pitch_lag.c
        third_party/opus/silk/tables_pulses_per_block.c
        third_party/opus/silk/VAD.c
        third_party/opus/silk/control_audio_bandwidth.c
        third_party/opus/silk/quant_LTP_gains.c
        third_party/opus/silk/VQ_WMat_EC.c
        third_party/opus/silk/HP_variable_cutoff.c
        third_party/opus/silk/NLSF_encode.c
        third_party/opus/silk/NLSF_VQ.c
        third_party/opus/silk/NLSF_unpack.c
        third_party/opus/silk/NLSF_del_dec_quant.c
        third_party/opus/silk/process_NLSFs.c
        third_party/opus/silk/stereo_LR_to_MS.c
        third_party/opus/silk/stereo_MS_to_LR.c
        third_party/opus/silk/check_control_input.c
        third_party/opus/silk/control_SNR.c
        third_party/opus/silk/init_encoder.c
        third_party/opus/silk/control_codec.c
        third_party/opus/silk/A2NLSF.c
        third_party/opus/silk/ana_filt_bank_1.c
        third_party/opus/silk/biquad_alt.c
        third_party/opus/silk/bwexpander_32.c
        third_party/opus/silk/bwexpander.c
        third_party/opus/silk/debug.c
        third_party/opus/silk/decode_pitch.c
        third_party/opus/silk/inner_prod_aligned.c
        third_party/opus/silk/lin2log.c
        third_party/opus/silk/log2lin.c
        third_party/opus/silk/LPC_analysis_filter.c
        third_party/opus/silk/LPC_inv_pred_gain.c
        third_party/opus/silk/table_LSF_cos.c
        third_party/opus/silk/NLSF2A.c
        third_party/opus/silk/NLSF_stabilize.c
        third_party/opus/silk/NLSF_VQ_weights_laroia.c
        third_party/opus/silk/pitch_est_tables.c
        third_party/opus/silk/resampler.c
        third_party/opus/silk/resampler_down2_3.c
        third_party/opus/silk/resampler_down2.c
        third_party/opus/silk/resampler_private_AR2.c
        third_party/opus/silk/resampler_private_down_FIR.c
        third_party/opus/silk/resampler_private_IIR_FIR.c
        third_party/opus/silk/resampler_private_up2_HQ.c
        third_party/opus/silk/resampler_rom.c
        third_party/opus/silk/sigm_Q15.c
        third_party/opus/silk/sort.c
        third_party/opus/silk/sum_sqr_shift.c
        third_party/opus/silk/stereo_decode_pred.c
        third_party/opus/silk/stereo_encode_pred.c
        third_party/opus/silk/stereo_find_predictor.c
        third_party/opus/silk/stereo_quant_pred.c
        third_party/opus/silk/LPC_fit.c
        third_party/opus/silk/float/apply_sine_window_FLP.c
        third_party/opus/silk/float/corrMatrix_FLP.c
        third_party/opus/silk/float/encode_frame_FLP.c
        third_party/opus/silk/float/find_LPC_FLP.c
        third_party/opus/silk/float/find_LTP_FLP.c
        third_party/opus/silk/float/find_pitch_lags_FLP.c
        third_party/opus/silk/float/find_pred_coefs_FLP.c
        third_party/opus/silk/float/LPC_analysis_filter_FLP.c
        third_party/opus/silk/float/LTP_analysis_filter_FLP.c
        third_party/opus/silk/float/LTP_scale_ctrl_FLP.c
        third_party/opus/silk/float/noise_shape_analysis_FLP.c
        third_party/opus/silk/float/process_gains_FLP.c
        third_party/opus/silk/float/regularize_correlations_FLP.c
        third_party/opus/silk/float/residual_energy_FLP.c
        third_party/opus/silk/float/warped_autocorrelation_FLP.c
        third_party/opus/silk/float/wrappers_FLP.c
        third_party/opus/silk/float/autocorrelation_FLP.c
        third_party/opus/silk/float/burg_modified_FLP.c
        third_party/opus/silk/float/bwexpander_FLP.c
        third_party/opus/silk/float/energy_FLP.c
        third_party/opus/silk/float/inner_product_FLP.c
        third_party/opus/silk/float/k2a_FLP.c
        third_party/opus/silk/float/LPC_inv_pred_gain_FLP.c
        third_party/opus/silk/float/pitch_analysis_core_FLP.c
        third_party/opus/silk/float/scale_copy_vector_FLP.c
        third_party/opus/silk/float/scale_vector_FLP.c
        third_party/opus/silk/float/schur_FLP.c
        third_party/opus/silk/float/sort_FLP.c
        third_party/opus/src/opus.c
        third_party/opus/src/opus_decoder.c
        third_party/opus/src/opus_encoder.c
        third_party/opus/src/extensions.c
        third_party/opus/src/opus_multistream.c
        third_party/opus/src/opus_multistream_encoder.c
        third_party/opus/src/opus_multistream_decoder.c
        third_party/opus/src/repacketizer.c
        third_party/opus/src/opus_projection_encoder.c
        third_party/opus/src/opus_projection_decoder.c
        third_party/opus/src/mapping_matrix.c
        third_party/opus/src/analysis.c
        third_party/opus/src/mlp.c
        third_party/opus/src/mlp_data.c)
target_include_directories(aiverse_opus PUBLIC third_party/opus/include
    PRIVATE third_party/opus/celt third_party/opus/silk third_party/opus/silk/float third_party/opus/src)
target_compile_definitions(aiverse_opus PRIVATE OPUS_BUILD=1 USE_ALLOCA=1 $<$<NOT:$<BOOL:${MSVC}>>:HAVE_LRINT=1 HAVE_LRINTF=1>)
target_compile_options(aiverse_opus PRIVATE $<IF:$<BOOL:${MSVC}>,/w,-w>)
if(NOT MSVC AND NOT APPLE)
    target_link_libraries(aiverse_opus PUBLIC m)
endif()
# Header routing only (no codec): the match server links this part.
add_library(aiverse_voice_relay STATIC engine/voice/VoiceFormat.cpp engine/voice/VoiceRelay.cpp)
target_include_directories(aiverse_voice_relay PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/engine)
add_library(aiverse_voice STATIC
    engine/voice/VoiceDsp.cpp
    engine/voice/VoiceCodec.cpp
    engine/voice/JitterBuffer.cpp
    engine/voice/VoiceTransmitter.cpp)
target_include_directories(aiverse_voice PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/engine)
target_link_libraries(aiverse_voice PUBLIC aiverse_voice_relay PRIVATE aiverse_opus)
add_library(AIVERSE::voice ALIAS aiverse_voice)
# Client session: microphone, playback through the engine mixer, InputFlow actions (VoiceChat.h, VoiceChatInput.h).
add_library(aiverse_voice_chat STATIC engine/voice/VoiceChat.cpp engine/voice/VoiceChatLua.cpp)
# VoiceChatLua.cpp also needs engine/platform/Microphone (aiverse_runtime); it is pulled only by openVoiceLua users.
target_link_libraries(aiverse_voice_chat PUBLIC aiverse_voice aiverse_audio PRIVATE aiverse_lua)
add_library(AIVERSE::voice_chat ALIAS aiverse_voice_chat)
# Standalone relay (party / lobby voice outside a match) and its client: secure UDP + match tickets as voice tokens.
if(NOT EMSCRIPTEN)
    add_library(aiverse_voice_relay_server STATIC engine/voice/VoiceRelayServer.cpp)
    target_link_libraries(aiverse_voice_relay_server PUBLIC aiverse_voice_relay aiverse_net)
    add_library(AIVERSE::voice_relay_server ALIAS aiverse_voice_relay_server)
    # apps/voicerelay is not part of a game's exported sources (aiversebuild exportSources).
    if(NOT ANDROID AND NOT IOS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/apps/voicerelay/main.cpp")
        add_executable(aiverse_voice_relay_app apps/voicerelay/main.cpp)
        set_target_properties(aiverse_voice_relay_app PROPERTIES OUTPUT_NAME aiverse_voicerelay)
        target_link_libraries(aiverse_voice_relay_app PRIVATE aiverse_voice_relay_server)
    endif()
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    enable_testing()
    add_executable(aiverse_voice_tests tests/voice/voice_core_test.cpp)
    target_link_libraries(aiverse_voice_tests PRIVATE aiverse_voice)
    add_test(NAME voice_core COMMAND aiverse_voice_tests)
    add_executable(aiverse_voice_net_tests tests/voice/voice_net_test.cpp)
    target_link_libraries(aiverse_voice_net_tests PRIVATE aiverse_net_server aiverse_voice_relay)
    add_test(NAME voice_net COMMAND aiverse_voice_net_tests)
    add_executable(aiverse_voice_chat_tests tests/voice/voice_chat_test.cpp engine/platform/microphone/MicrophoneNone.cpp)
    target_link_libraries(aiverse_voice_chat_tests PRIVATE aiverse_voice_chat aiverse_net_server aiverse_voice_relay_server aiverse_lua)
    add_test(NAME voice_chat COMMAND aiverse_voice_chat_tests)
endif()

# VOCE speech synthesis (presentation only): text -> phonemes -> prosody -> closed-form harmonic + noise renderer.
add_library(aiverse_speech STATIC engine/audio/speech/SpeechText.cpp engine/audio/speech/SpeechRender.cpp engine/audio/speech/SpeechIpa.cpp)
target_include_directories(aiverse_speech PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(aiverse_speech PUBLIC cxx_std_20)
target_link_libraries(aiverse_audio PUBLIC aiverse_speech)
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_speech_tests tests/speech/speech_test.cpp)
    target_link_libraries(aiverse_speech_tests PRIVATE aiverse_speech)
    add_test(NAME speech COMMAND aiverse_speech_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    # Sound generation (release 4.1.0): words -> effects / music, providers, audio.json "generate".
    add_executable(aiverse_sound_gen_core_tests tests/audio/sound_gen_core.cpp)
    target_link_libraries(aiverse_sound_gen_core_tests PRIVATE aiverse_audio)
    add_test(NAME audio_sound_gen_core COMMAND aiverse_sound_gen_core_tests)
endif()

if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_speech_audio_tests tests/speech/speech_audio_test.cpp)
    target_link_libraries(aiverse_speech_audio_tests PRIVATE aiverse_audio)
    add_test(NAME speech_audio COMMAND aiverse_speech_audio_tests)
    add_executable(aiverse_speech_lua_tests tests/speech/speech_lua_test.cpp engine/audio/AudioScriptSound.cpp engine/view/game/ScriptSound.cpp)
    target_link_libraries(aiverse_speech_lua_tests PRIVATE aiverse_audio aiverse_lua)
    add_test(NAME speech_lua COMMAND aiverse_speech_lua_tests)
    add_executable(aiverse_screen_reader_input_tests tests/speech/screen_reader_input_test.cpp)
    target_include_directories(aiverse_screen_reader_input_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include ${CMAKE_CURRENT_SOURCE_DIR}/libraries/..)
    add_test(NAME screen_reader_input COMMAND aiverse_screen_reader_input_tests)
    if(AIVERSE_PLATFORM STREQUAL "linux")
        add_executable(aiverse_system_speech_tests tests/speech/system_speech_linux_test.cpp engine/platform/speech/SystemSpeechLinux.cpp)
        target_include_directories(aiverse_system_speech_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        add_test(NAME system_speech COMMAND aiverse_system_speech_tests)
    endif()
endif()

# VOCE neural voices (S6b): Piper / VITS models on the device through SYNAPSE, rendered off the game thread for
# SpeechPlayer ("neural" voices). A separate library so aiverse_audio does not link SYNAPSE.
option(AIVERSE_NEURAL_VOICES "Game client renders \"neural\" speech voices on the device (SYNAPSE)" ON)
add_library(aiverse_speech_neural STATIC engine/audio/speech/NeuralVoice.cpp engine/audio/NeuralSpeechBackend.cpp)
target_link_libraries(aiverse_speech_neural PUBLIC aiverse_audio aiverse_neural)
if(EMSCRIPTEN AND NOT AIVERSE_WEB_EXCEPTIONS STREQUAL "wasm")
    target_compile_options(aiverse_speech_neural PRIVATE -fexceptions)   # Json::parse of the voice config
endif()
if(NOT EMSCRIPTEN AND NOT ANDROID AND NOT IOS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/speech/say.cpp")
    # Editor-time provider for tools/speech/bake_lines.py: one line through the on-device neural path into a WAV.
    add_executable(aiverse_speech_say tools/speech/say.cpp)
    target_link_libraries(aiverse_speech_say PRIVATE aiverse_speech_neural)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_speech_neural_tests tests/speech/speech_neural_test.cpp)
    target_link_libraries(aiverse_speech_neural_tests PRIVATE aiverse_speech_neural)
    add_test(NAME speech_neural COMMAND aiverse_speech_neural_tests)
endif()

add_library(aiverse_game_audio STATIC engine/view/game/GameAudio.cpp engine/audio/AudioScriptSound.cpp)
target_link_libraries(aiverse_game_audio PUBLIC aiverse_game aiverse_audio)
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_ecs_vehicle_systems_test tests/ecs_vehicle_systems_test.cpp)
    target_link_libraries(aiverse_ecs_vehicle_systems_test PRIVATE aiverse_vehicles)
    add_test(NAME ecs_vehicle_systems COMMAND aiverse_ecs_vehicle_systems_test)
    add_executable(aiverse_ecs_audio_collect_test tests/ecs_audio_collect_test.cpp)
    target_link_libraries(aiverse_ecs_audio_collect_test PRIVATE aiverse_game_audio)
    add_test(NAME ecs_audio_collect COMMAND aiverse_ecs_audio_collect_test)
endif()

# REEL video (docs/video.md): MP4/MOV container, codec registry with the built-in Motion-JPEG/PCM backend, CPU
# frame reader. No engine dependencies; platform codec backends join in later stages.
add_library(aiverse_video STATIC engine/video/Mp4.cpp engine/video/VideoCodec.cpp engine/video/VideoFrameReader.cpp
    engine/video/VideoPlayer.cpp engine/video/CodecConfig.cpp engine/video/CameraCapture.cpp engine/video/ClipRecorder.cpp)
target_include_directories(aiverse_video PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(aiverse_video PUBLIC cxx_std_20)
if(NOT EMSCRIPTEN)   # web: the player decodes on the caller's thread (Options::threaded = false), no -pthread
    find_package(Threads REQUIRED)
    target_link_libraries(aiverse_video PUBLIC Threads::Threads)
endif()
# Platform codec backends (stage V3): VideoToolbox/AudioToolbox on macOS/iOS, AMediaCodec on Android, Media
# Foundation on Windows (off by default until its device check), WebCodecs on the web (site/web JS side).
option(AIVERSE_VIDEO_PLATFORM_CODECS "REEL: use the system H.264/HEVC/AAC codecs where the platform has them" ON)
option(AIVERSE_VIDEO_MEDIA_FOUNDATION "REEL: Media Foundation backend on Windows (not verified on a device yet)" OFF)
if(AIVERSE_VIDEO_PLATFORM_CODECS)
    if(APPLE)
        target_sources(aiverse_video PRIVATE engine/video/apple/VideoCodecApple.cpp engine/video/apple/VideoEncoderApple.cpp engine/video/apple/CameraApple.mm)
        set_source_files_properties(engine/video/apple/CameraApple.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
        target_compile_definitions(aiverse_video PUBLIC AIVERSE_VIDEO_APPLE=1)
        target_link_libraries(aiverse_video PUBLIC "-framework CoreFoundation" "-framework CoreMedia" "-framework CoreVideo"
            "-framework VideoToolbox" "-framework AudioToolbox" "-framework AVFoundation" "-framework Foundation")
    elseif(ANDROID)
        target_sources(aiverse_video PRIVATE engine/video/android/VideoCodecAndroid.cpp engine/video/android/VideoEncoderAndroid.cpp engine/video/android/CameraAndroid.cpp)
        target_compile_definitions(aiverse_video PUBLIC AIVERSE_VIDEO_ANDROID=1)
        target_link_libraries(aiverse_video PUBLIC mediandk camera2ndk ${CMAKE_DL_LIBS})
    elseif(EMSCRIPTEN)
        target_sources(aiverse_video PRIVATE engine/video/web/VideoCodecWeb.cpp engine/video/web/VideoEncoderWeb.cpp)
        target_compile_definitions(aiverse_video PUBLIC AIVERSE_VIDEO_WEB=1)
    elseif(WIN32 AND AIVERSE_VIDEO_MEDIA_FOUNDATION)
        target_sources(aiverse_video PRIVATE engine/video/windows/VideoCodecWindows.cpp engine/video/windows/VideoEncoderWindows.cpp)
        target_compile_definitions(aiverse_video PUBLIC AIVERSE_VIDEO_WINDOWS=1)
        target_link_libraries(aiverse_video PUBLIC mfplat mfuuid ole32)
    endif()
endif()
# Cameras without a platform SDK: V4L2 on Linux desktops, getUserMedia on the web (CameraCapture.h).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID)
    target_sources(aiverse_video PRIVATE engine/video/linux/CameraV4l2.cpp)
    target_compile_definitions(aiverse_video PRIVATE AIVERSE_CAMERA_V4L2=1)
elseif(EMSCRIPTEN)
    target_sources(aiverse_video PRIVATE engine/video/web/CameraWeb.cpp)
endif()
# REEL presentation system over ECS: player + texture + sound voice per entity (stage V2).
add_library(aiverse_video_runtime STATIC engine/video/VideoSystem.cpp)
target_link_libraries(aiverse_video_runtime PUBLIC aiverse_video aiverse_audio)

# Particles: CPU simulation + RHI rendering (presentation only), and the RTS event bridge.
add_library(aiverse_fx STATIC engine/fx/FxEffect.cpp engine/fx/ParticleSystem.cpp engine/fx/FxEmit.cpp engine/fx/FxRender.cpp engine/fx/FxMeshes.cpp)
# Metal compute subset + portable CPU fallback (opt-in SpectraFX v1).
target_sources(aiverse_fx PRIVATE engine/fx/SpectraGpuParticles.cpp)
target_sources(aiverse_fx PRIVATE engine/fx/SpectraGraphRuntime.cpp)
# Shared presentation world unifies compatible effects across graph instances.
target_sources(aiverse_fx PRIVATE engine/fx/SpectraBatchWorld.cpp)
# Optional generic tick-cue/attachment scheduler over shared CPU BatchWorld.
target_sources(aiverse_fx PRIVATE engine/fx/SpectraCueScheduler.cpp)
# Genre-neutral pooled GPU emitter resource groups with shared CPU fallback.
target_sources(aiverse_fx PRIVATE engine/fx/SpectraGpuPoolWorld.cpp)
target_sources(aiverse_fx PRIVATE engine/fx/SpectraGpuCueBridge.cpp)
target_link_libraries(aiverse_fx PUBLIC aiverse_engine aiverse_shader_graph)
# SpectraFX is the official public name; retain aiverse_fx for existing clients.
add_library(AIVERSE::spectrafx ALIAS aiverse_fx)
add_library(aiverse_game_fx STATIC engine/view/game/GameFx.cpp)
target_link_libraries(aiverse_game_fx PUBLIC aiverse_game aiverse_fx)

# ---------------------------------------------------------------------------
# Runtime: platform layer + RHI backend + renderer + Dear ImGui
# ---------------------------------------------------------------------------
add_library(aiverse_imgui STATIC
    third_party/imgui/imgui.cpp third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp third_party/imgui/imgui_widgets.cpp
    third_party/imgui/imgui_demo.cpp)
target_include_directories(aiverse_imgui PUBLIC third_party/imgui)
if(NOT MSVC)
    target_compile_options(aiverse_imgui PRIVATE -w)
endif()

# Models (models agent): glTF / OBJ / procedural models, PBR materials, skeletal and procedural
# animation. CPU side only (no platform code), so tests and tools can load models too.
add_library(aiverse_models STATIC
    engine/render/Geometry.cpp
    engine/render/GeometrySceneData.cpp
    engine/render/MeshBuilder.cpp
    engine/render/Model.cpp
    engine/render/ModelMerge.cpp   # static batching of parts that share a material
    engine/render/GlobalGeometryPool.cpp
    engine/render/ModelGltf.cpp
    engine/render/Animation.cpp
    engine/render/TextureCodec.cpp
    engine/render/ImageDds.cpp
    engine/render/TextureGen.cpp)
# STRATA hashes the imported normal bits. Fused dot products on ARM used
# to invalidate an otherwise identical glTF archive cooked on x86 or Wasm.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC)
    set_property(SOURCE engine/render/ModelGltf.cpp APPEND PROPERTY COMPILE_OPTIONS "-ffp-contract=off")
endif()
option(AIVERSE_BLP "Runtime BLP1/BLP2 image decoding" ON)
if(AIVERSE_BLP)
    target_sources(aiverse_models PRIVATE engine/render/ImageBlp.cpp)
else()
    target_compile_definitions(aiverse_models PRIVATE AIVERSE_NO_BLP=1)
endif()
option(AIVERSE_OBJ "Runtime OBJ model import" ON)
if(AIVERSE_OBJ)
    target_sources(aiverse_models PRIVATE engine/render/ModelObj.cpp)
else()
    target_compile_definitions(aiverse_models PRIVATE AIVERSE_NO_OBJ=1)
endif()
option(AIVERSE_LEGACY_MODELS "Runtime BSP, VOX/VXL, PLY/STL, 3DS, DAE, MDX/MDL, 3DO and W3D import" ON)
if(AIVERSE_LEGACY_MODELS)
    target_sources(aiverse_models PRIVATE
        engine/render/ModelVox.cpp engine/render/ModelPly.cpp engine/render/ModelBsp.cpp
        engine/render/Model3ds.cpp engine/render/ModelDae.cpp
        engine/render/ModelMdx.cpp engine/render/ModelMdl.cpp
        engine/render/Model3do.cpp engine/render/ModelW3d.cpp)
else()
    target_compile_definitions(aiverse_models PRIVATE AIVERSE_NO_LEGACY_MODELS=1)
endif()
# baked lighting, CPU side (agent-lightbake): lightmap UVs of models (+ .lmuv sidecars), bake folder reader
target_sources(aiverse_models PRIVATE engine/render/LightmapUv.cpp engine/bake/LightmapData.cpp)
# ufbx (MIT / public domain): FBX parser, compiled as its own C library without warnings.
# AIVERSE_FBX=OFF keeps it out of size-sensitive builds (FBX files then fail with a readable error).
option(AIVERSE_FBX "FBX import in the runtime (ufbx, ~0.5 MB of code)" ON)
if(AIVERSE_FBX)
    add_library(aiverse_ufbx STATIC third_party/ufbx/ufbx.c)
    if(NOT MSVC)
        target_compile_options(aiverse_ufbx PRIVATE -w)
    endif()
    target_sources(aiverse_models PRIVATE engine/render/ModelFbx.cpp)
    target_link_libraries(aiverse_models PUBLIC aiverse_ufbx)
else()
    target_compile_definitions(aiverse_models PRIVATE AIVERSE_NO_FBX=1)
endif()
# TextureCodec reads KTX2 with the same decoder target used by resource packs.
target_link_libraries(aiverse_models PUBLIC aiverse_engine aiverse_pack PRIVATE aiverse_zstd_dec)   # aiverse_pack: protected-build wipe after upload

# Gaussian splat scenes (docs/splats.md): scan importers including glTF and the
# SplatCloud data model. Presentation only; no dependency on aiverse_models or ECS.
add_library(aiverse_splat STATIC engine/render/splat/SplatImport.cpp engine/render/splat/SplatSpz.cpp
    engine/render/splat/SplatAspl.cpp engine/render/splat/SplatGltf.cpp)
add_library(AIVERSE::splat ALIAS aiverse_splat)
target_include_directories(aiverse_splat PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(aiverse_splat PUBLIC cxx_std_20)
target_link_libraries(aiverse_splat PRIVATE aiverse_zstd_dec aiverse_engine)  # Json for glTF
if(TARGET aiverse_zstd)   # host builds: full zstd, so the .aspl writer compresses
    target_compile_definitions(aiverse_splat PRIVATE AIVERSE_SPLAT_ZSTD_WRITE=1)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_splat_import_tests tests/render/splat_import.cpp)
    target_link_libraries(aiverse_splat_import_tests PRIVATE aiverse_splat)
    add_test(NAME splat_import COMMAND aiverse_splat_import_tests)
    set_tests_properties(splat_import PROPERTIES LABELS "SPLAT;Renderer3D;CPU")
    add_executable(aiverse_splat_project_tests tests/render/splat_project.cpp)
    target_link_libraries(aiverse_splat_project_tests PRIVATE aiverse_splat)
    add_test(NAME splat_project COMMAND aiverse_splat_project_tests)
    set_tests_properties(splat_project PROPERTIES LABELS "SPLAT;Renderer3D;CPU")
    add_executable(aiverse_splat_proxy_scene_tests tests/render/splat_proxy_scene.cpp)
    target_link_libraries(aiverse_splat_proxy_scene_tests PRIVATE aiverse_splat aiverse_engine)
    if(AIVERSE_ENABLE_PHYSICS AND TARGET AIVERSE::physics)
        target_link_libraries(aiverse_splat_proxy_scene_tests PRIVATE AIVERSE::physics)
        target_compile_definitions(aiverse_splat_proxy_scene_tests PRIVATE SPLAT_TEST_PHYSICS=1)
    endif()
    add_test(NAME splat_proxy_scene COMMAND aiverse_splat_proxy_scene_tests)
    set_tests_properties(splat_proxy_scene PROPERTIES LABELS "SPLAT;NAV;CPU")

    add_executable(aiverse_splat_scene_tests tests/render/splat_scene.cpp)
    target_link_libraries(aiverse_splat_scene_tests PRIVATE aiverse_splat aiverse_engine)
    add_test(NAME splat_scene COMMAND aiverse_splat_scene_tests)
    set_tests_properties(splat_scene PROPERTIES LABELS "SPLAT;Renderer3D;CPU")
endif()
if(AIVERSE_BUILD_TOOLS AND NOT EMSCRIPTEN)
    add_executable(splatconv tools/splat/splatconv.cpp)   # scans -> .aspl (docs/splats.md)
    target_link_libraries(splatconv PRIVATE aiverse_splat)
endif()

# MACRO virtual microgeometry: isolated portable presentation reference.
# No runtime render path until the RHI integration and parity gates land.
add_library(aiverse_macro STATIC engine/render/Macro.cpp engine/render/MacroNormal.cpp engine/render/MacroSurface.cpp engine/render/MacroVirtualPoints.cpp engine/render/MacroScreen.cpp engine/render/MacroAppearance.cpp)
add_library(AIVERSE::macro ALIAS aiverse_macro)
target_include_directories(aiverse_macro PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(aiverse_macro PUBLIC cxx_std_20)
# The glTF CPU importer may bake a normal-derived relief chart before upload.
# The portable MACRO library has no dependency on aiverse_models.
target_link_libraries(aiverse_models PRIVATE aiverse_macro)
# Meshless GPU evaluator shared by the opt-in renderer tile path and fixtures.
add_library(aiverse_macro_gpu STATIC engine/render/MacroGpuScreen.cpp)
add_library(AIVERSE::macro_gpu ALIAS aiverse_macro_gpu)
target_link_libraries(aiverse_macro_gpu PUBLIC aiverse_macro)
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_macro_tests tests/render/macro.cpp)
    target_link_libraries(aiverse_macro_tests PRIVATE aiverse_macro)
    add_test(NAME macro_reference COMMAND aiverse_macro_tests)
    set_tests_properties(macro_reference PROPERTIES LABELS "MACRO;Renderer3D;CPU")
    add_executable(aiverse_gltf_shadow_diffusion_tests tests/render/gltf_shadow_diffusion.cpp)
    target_link_libraries(aiverse_gltf_shadow_diffusion_tests PRIVATE aiverse_models)
    add_test(NAME gltf_shadow_diffusion COMMAND aiverse_gltf_shadow_diffusion_tests)
    set_tests_properties(gltf_shadow_diffusion PROPERTIES LABELS "Renderer3D;CPU")
    add_executable(aiverse_macro_material_tests tests/render/macro_material.cpp)
    target_link_libraries(aiverse_macro_material_tests PRIVATE aiverse_macro aiverse_models aiverse_zstd_dec)
    add_test(NAME macro_material COMMAND aiverse_macro_material_tests)
    set_tests_properties(macro_material PROPERTIES LABELS "MACRO;Renderer3D;CPU")
    add_executable(aiverse_macro_review_ground_tests tests/render/macro_review_ground.cpp)
    target_link_libraries(aiverse_macro_review_ground_tests PRIVATE aiverse_macro)
    add_test(NAME macro_review_ground COMMAND aiverse_macro_review_ground_tests)
    add_executable(aiverse_macro_frustum_estimate_tests tests/render/macro_frustum_estimate.cpp)
    target_link_libraries(aiverse_macro_frustum_estimate_tests PRIVATE aiverse_macro)
    add_test(NAME macro_frustum_estimate COMMAND aiverse_macro_frustum_estimate_tests)
    set_tests_properties(macro_frustum_estimate PROPERTIES LABELS "MACRO;Renderer3D;CPU")
    add_executable(aiverse_macro_scene_tests tests/render/macro_scene.cpp)
    target_link_libraries(aiverse_macro_scene_tests PRIVATE aiverse_macro)
    add_test(NAME macro_scene COMMAND aiverse_macro_scene_tests)
    set_tests_properties(macro_scene PROPERTIES LABELS "MACRO;Renderer3D;CPU")
    add_executable(aiverse_macro_virtual_points_tests tests/render/macro_virtual_points.cpp)
    target_link_libraries(aiverse_macro_virtual_points_tests PRIVATE aiverse_macro)
    add_test(NAME macro_virtual_points COMMAND aiverse_macro_virtual_points_tests)
    set_tests_properties(macro_virtual_points PROPERTIES LABELS "MACRO;Renderer3D;CPU")
    add_executable(aiverse_macro_screen_tests tests/render/macro_screen.cpp)
    target_link_libraries(aiverse_macro_screen_tests PRIVATE aiverse_macro)
    add_test(NAME macro_screen COMMAND aiverse_macro_screen_tests)
    set_tests_properties(macro_screen PROPERTIES LABELS "MACRO;Renderer3D;CPU")
    add_executable(aiverse_macro_appearance_tests tests/render/macro_appearance.cpp)
    target_link_libraries(aiverse_macro_appearance_tests PRIVATE aiverse_macro)
    add_test(NAME macro_appearance COMMAND aiverse_macro_appearance_tests)
    set_tests_properties(macro_appearance PROPERTIES LABELS "MACRO;Renderer3D;CPU")
    add_executable(aiverse_macro_appearance_shaders_tests tests/render/macro_appearance_shaders.cpp)
    target_link_libraries(aiverse_macro_appearance_shaders_tests PRIVATE aiverse_macro aiverse_models aiverse_zstd_dec)
    add_test(NAME macro_appearance_shaders COMMAND aiverse_macro_appearance_shaders_tests)
    set_tests_properties(macro_appearance_shaders PROPERTIES LABELS "MACRO;Renderer3D;CPU;SHADERS")
    add_executable(aiverse_macro_analytic_tests tests/render/macro_analytic.cpp)
    target_link_libraries(aiverse_macro_analytic_tests PRIVATE aiverse_macro aiverse_models aiverse_zstd_dec)
    add_test(NAME macro_analytic COMMAND aiverse_macro_analytic_tests)
    set_tests_properties(macro_analytic PROPERTIES LABELS "MACRO;Renderer3D;CPU;SHADERS")
    add_executable(aiverse_macro_gpu_screen_tests tests/render/macro_gpu_screen.cpp)
    target_link_libraries(aiverse_macro_gpu_screen_tests PRIVATE aiverse_macro_gpu)
    add_test(NAME macro_gpu_screen COMMAND aiverse_macro_gpu_screen_tests)
    set_tests_properties(macro_gpu_screen PROPERTIES LABELS "MACRO;Renderer3D;CPU;RHI")
endif()

# Programmable presentation animation graphs reuse the existing model sampler and IK.
target_sources(aiverse_models PRIVATE engine/render/SurfaceLocomotion.cpp engine/render/AnimationContacts.cpp engine/render/FullBodyIK.cpp engine/render/AnimationGraph.cpp engine/render/AnimationRig.cpp engine/render/AnimationMotion.cpp)
# Unity animation import (agent-unity-anim): clip sidecars and the Mecanim-style controller node.
target_sources(aiverse_models PRIVATE engine/render/ModelClips.cpp engine/render/AnimationController.cpp)
if((AIVERSE_BUILD_TOOLS OR AIVERSE_BUILD_TESTS) AND NOT EMSCRIPTEN AND NOT ANDROID AND NOT IOS)
    add_executable(aiverse_clipinfo tools/unity_anim/clipinfo.cpp)
    target_link_libraries(aiverse_clipinfo PRIVATE aiverse_models aiverse_zstd_dec)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_deferred_loading_tests tests/deferred_loading.cpp)
    target_link_libraries(aiverse_deferred_loading_tests PRIVATE aiverse_runtime aiverse_game_view aiverse_content_reader)
    add_test(NAME aiverse_deferred_loading_tests COMMAND aiverse_deferred_loading_tests)
    add_executable(aiverse_unity_anim_tests tests/unity_anim/controller.cpp)
    target_link_libraries(aiverse_unity_anim_tests PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME unity_anim_controller COMMAND aiverse_unity_anim_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_adaptive_shadow_resolution_tests tests/render/adaptive_shadow_resolution.cpp)
    target_include_directories(aiverse_adaptive_shadow_resolution_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME adaptive_shadow_resolution COMMAND aiverse_adaptive_shadow_resolution_tests)
    if(AIVERSE_LEGACY_MODELS)
        add_executable(aiverse_quake3_bsp_tests tests/render/quake3_bsp.cpp)
        target_link_libraries(aiverse_quake3_bsp_tests PRIVATE aiverse_models aiverse_zstd_dec)
        add_test(NAME quake3_bsp COMMAND aiverse_quake3_bsp_tests)
    endif()
    add_executable(aiverse_model_batching_policy_tests tests/render/model_batching_policy.cpp)
    target_link_libraries(aiverse_model_batching_policy_tests PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME model_batching_policy COMMAND aiverse_model_batching_policy_tests)
    add_executable(aiverse_static_impostor_lod_tests tests/render/static_impostor_lod.cpp)
    target_link_libraries(aiverse_static_impostor_lod_tests PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME static_impostor_lod COMMAND aiverse_static_impostor_lod_tests)
    add_executable(aiverse_strata_auto_select_tests tests/render/strata_auto_select.cpp)
    target_link_libraries(aiverse_strata_auto_select_tests PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME strata_auto_select COMMAND aiverse_strata_auto_select_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_tests tests/animation/graphs.cpp apps/editor/core/AnimationDocument.cpp)
    target_link_libraries(aiverse_animation_tests PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME animation_graphs COMMAND aiverse_animation_tests)
endif()

# Genre-independent ECS animation presentation host for native C++ projects.
# MotionWeave core (engine/animation): the engine-side target, no libraries/ include path. Engine targets
# (aiverse_view) link this one; the public package targets below add the library-level animation headers.
add_library(aiverse_motionweave_core INTERFACE)
target_compile_features(aiverse_motionweave_core INTERFACE cxx_std_20)
target_include_directories(aiverse_motionweave_core INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
if(NOT EMSCRIPTEN)
    find_package(Threads REQUIRED)
    target_link_libraries(aiverse_motionweave_core INTERFACE aiverse_models Threads::Threads)
else()
    target_link_libraries(aiverse_motionweave_core INTERFACE aiverse_models)
endif()
add_library(aiverse_animation_ecs INTERFACE)
add_library(AIVERSE::animation_ecs ALIAS aiverse_animation_ecs)
# MotionWeave is the canonical public API name; the existing animation_ecs
# target stays available to native projects and tests without a breaking change.
add_library(aiverse_motionweave INTERFACE)
add_library(AIVERSE::MotionWeave ALIAS aiverse_motionweave)
add_library(AIVERSE::motionweave ALIAS aiverse_motionweave)
target_link_libraries(aiverse_motionweave INTERFACE AIVERSE::animation_ecs)
target_include_directories(aiverse_animation_ecs INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/libraries/include")
target_link_libraries(aiverse_animation_ecs INTERFACE aiverse_motionweave_core)

# VIVID digital humans (presentation-only facial/runtime and portable GPU morph compute).
add_subdirectory(engine/character/vivid)
if(AIVERSE_BUILD_TESTS)
    add_test(NAME vivid_human_appearance COMMAND aiverse_vivid_human_appearance_tests)
    set_tests_properties(vivid_human_appearance PROPERTIES WORKING_DIRECTORY "$<TARGET_FILE_DIR:aiverse_vivid_human_appearance_tests>")
    add_executable(aiverse_animation_ecs_tests tests/animation/ecs_presentation.cpp)
    target_link_libraries(aiverse_animation_ecs_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_ecs_presentation COMMAND aiverse_animation_ecs_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_playback_tests tests/animation/notifies_root_motion.cpp)
    target_link_libraries(aiverse_animation_playback_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_playback COMMAND aiverse_animation_playback_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_generic_retarget_tests tests/animation/generic_retarget.cpp)
    target_link_libraries(aiverse_generic_retarget_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_generic_retarget COMMAND aiverse_generic_retarget_tests)
    # Motion Director (guided animation, release 4.1.0): the core document/path library is header-only and always
    # tested; editor and Studio surfaces follow AIVERSE_MOTION_DIRECTOR (default ON since 4.1.0).
    add_executable(aiverse_motion_director_core_tests tests/animation/motion_director_core.cpp)
    target_link_libraries(aiverse_motion_director_core_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_motion_director_core COMMAND aiverse_motion_director_core_tests)
    add_executable(aiverse_motion_director_stub_tests tests/animation/motion_director_stub.cpp)
    target_link_libraries(aiverse_motion_director_stub_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_motion_director_stub COMMAND aiverse_motion_director_stub_tests)
    add_executable(aiverse_motion_director_external_tests tests/animation/motion_director_external.cpp)
    target_link_libraries(aiverse_motion_director_external_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_motion_director_external COMMAND aiverse_motion_director_external_tests)   # G7 external provider adapter + audit
    # MIMIC video mocap (release 4.2.0): engine/animation/capture is header-only and always tested; editor, MCP and
    # Studio surfaces will stay behind AIVERSE_VIDEO_MOCAP.
    add_executable(aiverse_video_mocap_core_tests tests/animation/video_mocap_core.cpp)
    target_link_libraries(aiverse_video_mocap_core_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_video_mocap_core COMMAND aiverse_video_mocap_core_tests)
    add_executable(aiverse_video_mocap_solve_tests tests/animation/video_mocap_solve.cpp)
    target_link_libraries(aiverse_video_mocap_solve_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_video_mocap_solve COMMAND aiverse_video_mocap_solve_tests)
    add_executable(aiverse_video_mocap_feet_tests tests/animation/video_mocap_feet.cpp)
    target_link_libraries(aiverse_video_mocap_feet_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_video_mocap_feet COMMAND aiverse_video_mocap_feet_tests)
    add_executable(aiverse_video_mocap_lift_tests tests/animation/video_mocap_lift.cpp)
    target_link_libraries(aiverse_video_mocap_lift_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_video_mocap_lift COMMAND aiverse_video_mocap_lift_tests)
    add_executable(aiverse_video_mocap_face_tests tests/animation/video_mocap_face.cpp)
    target_link_libraries(aiverse_video_mocap_face_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_video_mocap_face COMMAND aiverse_video_mocap_face_tests)
    add_executable(aiverse_video_mocap_fingers_tests tests/animation/video_mocap_fingers.cpp)
    target_link_libraries(aiverse_video_mocap_fingers_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_video_mocap_fingers COMMAND aiverse_video_mocap_fingers_tests)
    add_executable(aiverse_video_mocap_estimate_tests tests/animation/video_mocap_estimate.cpp)
    target_link_libraries(aiverse_video_mocap_estimate_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec aiverse_neural aiverse_video)
    add_test(NAME animation_video_mocap_estimate COMMAND aiverse_video_mocap_estimate_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_montage_tests tests/animation/montage.cpp)
    target_link_libraries(aiverse_animation_montage_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_montage COMMAND aiverse_animation_montage_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_warp_tests tests/animation/motion_warp.cpp)
    target_link_libraries(aiverse_animation_warp_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_motion_warp COMMAND aiverse_animation_warp_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_inertial_tests tests/animation/inertialization.cpp)
    target_link_libraries(aiverse_animation_inertial_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_inertialization COMMAND aiverse_animation_inertial_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_physical_pose_tests tests/animation/physical_pose.cpp)
    target_link_libraries(aiverse_animation_physical_pose_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_physical_pose COMMAND aiverse_animation_physical_pose_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_budget_tests tests/animation/budget.cpp)
    target_link_libraries(aiverse_animation_budget_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_budget_policy COMMAND aiverse_animation_budget_tests)
endif()
# Fixed-tick authored root motion for authoritative ECS motor integration.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_root_motor_tests tests/animation/root_motor.cpp)
    target_link_libraries(aiverse_animation_root_motor_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_root_motor COMMAND aiverse_animation_root_motor_tests)
endif()
# Stage 180: semantic facial Control Rig + existing native IK/ECS.
# Deferred until the coordinated Mac CMake/CTest/RHI acceptance campaign.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_facial_control_rig_tests
        tests/animation/facial_control_rig.cpp)
    target_link_libraries(aiverse_animation_facial_control_rig_tests
        PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME animation_facial_control_rig
        COMMAND aiverse_animation_facial_control_rig_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_humanoid_retarget_tests tests/animation/humanoid_retarget.cpp)
    target_link_libraries(aiverse_humanoid_retarget_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_humanoid_retarget COMMAND aiverse_humanoid_retarget_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_ragdoll_tests tests/animation/ragdoll.cpp)
    target_link_libraries(aiverse_animation_ragdoll_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    if(AIVERSE_ENABLE_PHYSICS AND TARGET AIVERSE::physics)
        target_link_libraries(aiverse_animation_ragdoll_tests PRIVATE AIVERSE::physics)
        target_compile_definitions(aiverse_animation_ragdoll_tests PRIVATE AIVERSE_TEST_RAGDOLL_PHYSICS)
    endif()
    add_test(NAME animation_ragdoll_asset COMMAND aiverse_animation_ragdoll_tests)
endif()
if((AIVERSE_BUILD_TOOLS OR AIVERSE_BUILD_TESTS) AND NOT EMSCRIPTEN AND NOT ANDROID AND NOT IOS)
    add_executable(aiverse_root_motion_bake tools/animation/root_motion_bake.cpp)
    target_link_libraries(aiverse_root_motion_bake PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_executable(aiverse_sdf_bake tools/spectrafx/sdf_bake.cpp)
    target_link_libraries(aiverse_sdf_bake PRIVATE aiverse_models aiverse_zstd_dec)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_root_motion_bake_tests tests/animation/root_motion_bake.cpp)
    target_link_libraries(aiverse_root_motion_bake_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_root_motion_bake COMMAND aiverse_root_motion_bake_tests)
endif()
# Optional Box3D ragdoll readback adapter, no link dependency in the base animation API.
if(TARGET aiverse_physics)
    add_library(aiverse_animation_physics INTERFACE)
    add_library(AIVERSE::animation_physics ALIAS aiverse_animation_physics)
    target_link_libraries(aiverse_animation_physics INTERFACE AIVERSE::animation_ecs AIVERSE::physics)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_recovery_tests tests/animation/recovery.cpp)
    target_link_libraries(aiverse_animation_recovery_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_recovery COMMAND aiverse_animation_recovery_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_profile_tests tests/animation/humanoid_profile.cpp)
    target_link_libraries(aiverse_animation_profile_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_humanoid_profile COMMAND aiverse_animation_profile_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_jobs_tests tests/animation/jobs.cpp)
    target_link_libraries(aiverse_animation_jobs_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_jobs COMMAND aiverse_animation_jobs_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_graph_notify_tests tests/animation/graph_notifies.cpp)
    target_link_libraries(aiverse_animation_graph_notify_tests PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME animation_graph_notifies COMMAND aiverse_animation_graph_notify_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_hot_reload_tests tests/animation/hot_reload.cpp)
    target_link_libraries(aiverse_animation_hot_reload_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_hot_reload COMMAND aiverse_animation_hot_reload_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_model_dependencies_tests tests/animation/model_dependencies.cpp)
    target_link_libraries(aiverse_model_dependencies_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_model_dependencies COMMAND aiverse_model_dependencies_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_visual_asset_watcher_tests
        tests/animation/editor_visual_asset_service.cpp)
    target_link_libraries(aiverse_visual_asset_watcher_tests
        PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_editor_visual_asset_watcher
        COMMAND aiverse_visual_asset_watcher_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_resource_retirement_tests tests/render/resource_retirement.cpp)
    target_include_directories(aiverse_resource_retirement_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME resource_retirement_queue COMMAND aiverse_resource_retirement_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_async_resource_retirement_tests
        tests/render/async_resource_retirement.cpp)
    target_include_directories(aiverse_async_resource_retirement_tests
        PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME async_resource_retirement_queue
        COMMAND aiverse_async_resource_retirement_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_model_resource_owner_tests
        tests/render/model_resource_provider_contract.cpp)
    target_link_libraries(aiverse_model_resource_owner_tests
        PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME model_resource_owner_contract COMMAND aiverse_model_resource_owner_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_model_asset_provider_api_tests
        tests/render/model_asset_provider_api.cpp)
    target_link_libraries(aiverse_model_asset_provider_api_tests
        PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME model_asset_provider_api COMMAND aiverse_model_asset_provider_api_tests)
endif()
# Stage 176: actual SceneLoadCoordinator and MotionWeave native type
# integration, prepared now and run in the final coordinated Mac suite.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_animation_scene_game_host_api_tests
        tests/animation/scene_game_host_api.cpp)
    target_link_libraries(aiverse_animation_scene_game_host_api_tests
        PRIVATE aiverse_models aiverse_zstd_dec aiverse_engine AIVERSE::View
                Threads::Threads)
    add_test(NAME animation_scene_game_host_api
        COMMAND aiverse_animation_scene_game_host_api_tests)

    # Stage 179: fixture validates real showcase SceneAsset/preloaded GLB
    # paths. The graphical --scene-preview is compiled with ModelView itself.
    add_executable(aiverse_animation_scene_preview_assets_tests
        tests/animation/scene_preview_assets.cpp)
    target_compile_definitions(aiverse_animation_scene_preview_assets_tests
        PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    target_link_libraries(aiverse_animation_scene_preview_assets_tests
        PRIVATE aiverse_engine)
    add_test(NAME animation_scene_preview_assets
        COMMAND aiverse_animation_scene_preview_assets_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_retirement_pressure_tests
        tests/render/retirement_pressure.cpp)
    target_include_directories(aiverse_retirement_pressure_tests
        PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME render_retirement_pressure COMMAND aiverse_retirement_pressure_tests)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_async_model_cpu_queue_tests
        tests/render/async_model_cpu_queue.cpp)
    target_link_libraries(aiverse_async_model_cpu_queue_tests
        PRIVATE aiverse_models aiverse_zstd_dec Threads::Threads)
    add_test(NAME render_async_model_cpu_queue COMMAND aiverse_async_model_cpu_queue_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_model_estimate_tests tests/render/model_estimate.cpp)
    target_link_libraries(aiverse_model_estimate_tests PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME render_model_estimate COMMAND aiverse_model_estimate_tests)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_model_priority_tests tests/render/model_priority.cpp)
    target_link_libraries(aiverse_model_priority_tests PRIVATE aiverse_models aiverse_zstd_dec Threads::Threads)
    add_test(NAME render_model_priority COMMAND aiverse_model_priority_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_model_owner_estimates_tests
        tests/render/model_owner_estimates.cpp)
    target_link_libraries(aiverse_model_owner_estimates_tests
        PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME render_model_owner_estimates
        COMMAND aiverse_model_owner_estimates_tests)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_model_parallel_jobs_tests
        tests/render/model_parallel_jobs.cpp)
    target_link_libraries(aiverse_model_parallel_jobs_tests
        PRIVATE aiverse_models aiverse_zstd_dec Threads::Threads)
    add_test(NAME render_model_parallel_jobs
        COMMAND aiverse_model_parallel_jobs_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_geometry_page_owners_tests
        tests/render/geometry_page_owners.cpp)
    target_link_libraries(aiverse_geometry_page_owners_tests
        PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME render_geometry_page_owners
        COMMAND aiverse_geometry_page_owners_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_render_resource_owner_lifetime_tests
        tests/render/resource_owner_lifetime.cpp)
    target_link_libraries(aiverse_render_resource_owner_lifetime_tests
        PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME render_resource_owner_lifetime
        COMMAND aiverse_render_resource_owner_lifetime_tests)
    add_executable(aiverse_retirement_failed_token_tests
        tests/render/retirement_failed_token.cpp)
    target_include_directories(aiverse_retirement_failed_token_tests
        PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME render_retirement_failed_token
        COMMAND aiverse_retirement_failed_token_tests)
endif()

if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_render_resource_owner_group_tests
        tests/render/resource_owner_group.cpp)
    target_link_libraries(aiverse_render_resource_owner_group_tests
        PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME render_resource_owner_group
        COMMAND aiverse_render_resource_owner_group_tests)
    add_executable(aiverse_ground_cover_tests tests/view/ground_cover.cpp)
    target_include_directories(aiverse_ground_cover_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_ground_cover_tests PRIVATE aiverse_game_view AIVERSE::View)
    add_test(NAME view_ground_cover COMMAND aiverse_ground_cover_tests)
    add_executable(aiverse_portrait_appearance_api_tests
        tests/view/portrait_appearance_api.cpp)
    target_link_libraries(aiverse_portrait_appearance_api_tests
        PRIVATE aiverse_game_view AIVERSE::View)
    add_test(NAME view_portrait_appearance_api
        COMMAND aiverse_portrait_appearance_api_tests)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_persistent_model_pool_tests
        tests/render/persistent_model_pool.cpp)
    target_link_libraries(aiverse_persistent_model_pool_tests
        PRIVATE aiverse_models aiverse_zstd_dec Threads::Threads)
    add_test(NAME render_persistent_model_pool
        COMMAND aiverse_persistent_model_pool_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_retirement_status_replay_tests
        tests/render/retirement_status_replay.cpp)
    target_include_directories(aiverse_retirement_status_replay_tests
        PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME render_retirement_status_replay
        COMMAND aiverse_retirement_status_replay_tests)
    add_executable(aiverse_view_appearance_packet_tests
        tests/view/appearance_packet.cpp)
    target_link_libraries(aiverse_view_appearance_packet_tests
        PRIVATE AIVERSE::View aiverse_zstd_dec)
    add_test(NAME view_appearance_packet
        COMMAND aiverse_view_appearance_packet_tests)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_scoped_resource_owner_tests
        tests/render/resource_owner_scope.cpp)
    target_link_libraries(aiverse_scoped_resource_owner_tests
        PRIVATE aiverse_models aiverse_zstd_dec Threads::Threads)
    add_test(NAME render_scoped_resource_owner
        COMMAND aiverse_scoped_resource_owner_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_retirement_diagnostic_ring_tests
        tests/render/retirement_diagnostic_ring.cpp)
    target_include_directories(aiverse_retirement_diagnostic_ring_tests
        PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME render_retirement_diagnostic_ring
        COMMAND aiverse_retirement_diagnostic_ring_tests)
    add_executable(aiverse_appearance_authoring_tests
        tests/view/appearance_authoring.cpp)
    target_link_libraries(aiverse_appearance_authoring_tests
        PRIVATE aiverse_models AIVERSE::View aiverse_shader_graph aiverse_zstd_dec)
    add_test(NAME view_appearance_authoring
        COMMAND aiverse_appearance_authoring_tests)
    add_executable(aiverse_appearance_registry_tests
        tests/view/appearance_registry.cpp)
    target_link_libraries(aiverse_appearance_registry_tests
        PRIVATE aiverse_models AIVERSE::View aiverse_shader_graph aiverse_zstd_dec)
    add_test(NAME view_appearance_registry
        COMMAND aiverse_appearance_registry_tests)
    add_executable(aiverse_appearance_choice_tests
        tests/view/appearance_choice.cpp)
    target_link_libraries(aiverse_appearance_choice_tests
        PRIVATE aiverse_models AIVERSE::View aiverse_shader_graph aiverse_zstd_dec)
    add_test(NAME view_appearance_choice
        COMMAND aiverse_appearance_choice_tests)
    add_executable(aiverse_appearance_prepared_tests
        tests/view/appearance_prepared.cpp)
    target_link_libraries(aiverse_appearance_prepared_tests
        PRIVATE aiverse_models AIVERSE::View aiverse_shader_graph aiverse_zstd_dec)
    add_test(NAME view_appearance_prepared
        COMMAND aiverse_appearance_prepared_tests)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_model_image_transaction_tests
        tests/render/model_image_transaction.cpp)
    target_link_libraries(aiverse_model_image_transaction_tests
        PRIVATE aiverse_models aiverse_zstd_dec Threads::Threads)
    add_test(NAME render_model_image_transaction
        COMMAND aiverse_model_image_transaction_tests)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_gpu_program_retirement_tests
        tests/render/gpu_program_retirement.cpp)
    target_include_directories(aiverse_gpu_program_retirement_tests
        PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(aiverse_gpu_program_retirement_tests PRIVATE Threads::Threads)
    add_test(NAME render_gpu_program_retirement
        COMMAND aiverse_gpu_program_retirement_tests)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_device_epoch_tests tests/render/device_epoch.cpp)
    target_link_libraries(aiverse_device_epoch_tests
        PRIVATE aiverse_models aiverse_zstd_dec Threads::Threads)
    add_test(NAME render_device_epoch COMMAND aiverse_device_epoch_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_crowd_tests tests/animation/crowd.cpp)
    target_link_libraries(aiverse_animation_crowd_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_crowd_policy COMMAND aiverse_animation_crowd_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_cues_tests tests/animation/cues.cpp)
    target_link_libraries(aiverse_animation_cues_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_cues COMMAND aiverse_animation_cues_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_animation_asset_loader_tests tests/animation/asset_loader.cpp)
    target_link_libraries(aiverse_animation_asset_loader_tests PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec)
    add_test(NAME animation_montage_asset_loader COMMAND aiverse_animation_asset_loader_tests)
endif()

# Public MotionWeave API compatibility/standalone consumer check.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_motionweave_api_tests tests/animation/motionweave_api.cpp)
    target_link_libraries(aiverse_motionweave_api_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_api COMMAND aiverse_motionweave_api_tests)
endif()

# MotionWeave core: sampling, blend/sync, morph-free path, IK, rig, motion matching, foot slide.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_motionweave_walk_generator_tests tests/animation/walk_generator.cpp)
    target_link_libraries(aiverse_motionweave_walk_generator_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_walk_generator COMMAND aiverse_motionweave_walk_generator_tests)
    add_executable(aiverse_motionweave_bvh_walk_cycle_tests tests/animation/bvh_walk_cycle.cpp)
    target_link_libraries(aiverse_motionweave_bvh_walk_cycle_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_bvh_walk_cycle COMMAND aiverse_motionweave_bvh_walk_cycle_tests)
    add_executable(aiverse_motionweave_core_tests tests/animation/motionweave_core.cpp)
    target_link_libraries(aiverse_motionweave_core_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_core COMMAND aiverse_motionweave_core_tests)
    # Procedural mannequin body, root-motion route and ground-adaptive foot IK (museum hall 6).
    add_executable(aiverse_motionweave_locomotion_presentation_tests tests/animation/locomotion_presentation.cpp)
    target_link_libraries(aiverse_motionweave_locomotion_presentation_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_locomotion_presentation COMMAND aiverse_motionweave_locomotion_presentation_tests)
    # Museum range weapon assets (third-party GLBs outside the repository): importer probe.
    add_executable(aiverse_museum_range_assets tests/render/museum_range_assets.cpp)
    target_link_libraries(aiverse_museum_range_assets PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME museum_range_assets COMMAND aiverse_museum_range_assets)
    set_tests_properties(museum_range_assets PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(aiverse_impact_marks_test tests/render/impact_marks_test.cpp)
    target_link_libraries(aiverse_impact_marks_test PRIVATE aiverse_models)
    add_test(NAME impact_marks COMMAND aiverse_impact_marks_test)
    if(TARGET aiverse_fx AND TARGET aiverse_audio)
        add_executable(aiverse_museum_range_content_test tests/render/museum_range_content_test.cpp)
        target_link_libraries(aiverse_museum_range_content_test PRIVATE aiverse_fx aiverse_audio)
        add_test(NAME museum_range_content COMMAND aiverse_museum_range_content_test "${CMAKE_CURRENT_SOURCE_DIR}/demos/museum")
    endif()
endif()

# MotionWeave persistent host workers (no worker startup in simulation).
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_motionweave_worker_tests tests/animation/motionweave_workers.cpp)
    target_link_libraries(aiverse_motionweave_worker_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_workers COMMAND aiverse_motionweave_worker_tests)
endif()
# Hybrid MotionWeave scheduler regression; validates callback lane separation.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_motionweave_hybrid_tests tests/animation/motionweave_hybrid.cpp)
    target_link_libraries(aiverse_motionweave_hybrid_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_hybrid COMMAND aiverse_motionweave_hybrid_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_motionweave_cost_tests tests/animation/motionweave_cost.cpp)
    target_link_libraries(aiverse_motionweave_cost_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_cost_balancing COMMAND aiverse_motionweave_cost_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_motionweave_backend_tests tests/animation/motionweave_backend.cpp)
    target_link_libraries(aiverse_motionweave_backend_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_backend_selection COMMAND aiverse_motionweave_backend_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_motionweave_cache_tests tests/animation/motionweave_cache.cpp)
    target_link_libraries(aiverse_motionweave_cache_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_graph_cost_cache COMMAND aiverse_motionweave_cache_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_motionweave_worker_reuse_tests tests/animation/motionweave_worker_reuse.cpp)
    target_link_libraries(aiverse_motionweave_worker_reuse_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_worker_reuse COMMAND aiverse_motionweave_worker_reuse_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_motionweave_parallel_rig_tests tests/animation/motionweave_parallel_rig.cpp)
    target_link_libraries(aiverse_motionweave_parallel_rig_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_parallel_rig COMMAND aiverse_motionweave_parallel_rig_tests)
endif()
# Host-only, opt-in MotionWeave CPU performance suite (no benchmark in CTest).
if(AIVERSE_BUILD_TOOLS AND AIVERSE_DESKTOP)
    add_executable(aiverse_motionweave_bench tools/animation/motionweave_bench.cpp)
    target_link_libraries(aiverse_motionweave_bench PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    # 53-bone procedural humanoid: per-character cost of clip/blend/IK/motion matching.
    add_executable(aiverse_motionweave_humanoid_bench tools/animation/motionweave_humanoid_bench.cpp)
    target_link_libraries(aiverse_motionweave_humanoid_bench PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    # Locomotion review: foot sliding / pops / broken poses + CSV for contact sheets.
    add_executable(aiverse_motionweave_locomotion_review tools/animation/motionweave_locomotion_review.cpp)
    target_link_libraries(aiverse_motionweave_locomotion_review PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_motionweave_phase_tests tests/animation/motionweave_phase.cpp)
    target_link_libraries(aiverse_motionweave_phase_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_phase_seed COMMAND aiverse_motionweave_phase_tests)
endif()

if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_motionweave_phase_transfer_tests tests/animation/backend_phase_transfer.cpp)
    target_link_libraries(aiverse_motionweave_phase_transfer_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_backend_phase_transfer COMMAND aiverse_motionweave_phase_transfer_tests)
endif()

# Genre-independent native MotionWeave snapshot-to-presentation bridge.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_motionweave_source_bridge_tests tests/animation/motionweave_source_bridge.cpp)
    target_link_libraries(aiverse_motionweave_source_bridge_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_source_bridge COMMAND aiverse_motionweave_source_bridge_tests)
endif()

if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_motionweave_action_edges_tests tests/animation/action_edges.cpp)
    target_link_libraries(aiverse_motionweave_action_edges_tests PRIVATE AIVERSE::MotionWeave aiverse_zstd_dec)
    add_test(NAME motionweave_action_edges COMMAND aiverse_motionweave_action_edges_tests)
endif()

# Enforce that MotionWeave core cannot import FPS/RTS/other game genres.
if(AIVERSE_BUILD_TESTS)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME motionweave_genre_boundary
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tools/animation/check_motionweave_dependencies.py
                ${PROJECT_SOURCE_DIR})
    endif()
endif()

# The canonical AIVERSE View is a generic presentation layer, not RTS.
add_library(aiverse_view INTERFACE)
add_library(AIVERSE::view ALIAS aiverse_view)
add_library(AIVERSE::View ALIAS aiverse_view)
target_compile_features(aiverse_view INTERFACE cxx_std_20)
target_include_directories(aiverse_view INTERFACE "${PROJECT_SOURCE_DIR}")
target_link_libraries(aiverse_view INTERFACE aiverse_motionweave_core aiverse_shader_graph)

if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_view_core_tests tests/view/view.cpp)
    target_link_libraries(aiverse_view_core_tests PRIVATE AIVERSE::view aiverse_zstd_dec)
    add_test(NAME view_genre_independent COMMAND aiverse_view_core_tests)
    add_executable(aiverse_view_camera_lod_tests tests/view/camera_lod.cpp)
    aiverse_keep_test_asserts(aiverse_view_camera_lod_tests)
    target_link_libraries(aiverse_view_camera_lod_tests PRIVATE AIVERSE::view aiverse_zstd_dec)
    add_test(NAME view_camera_lod COMMAND aiverse_view_camera_lod_tests)
endif()

# Enforce that engine-level View never includes genre-specific game modules.
if(AIVERSE_BUILD_TESTS)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME view_genre_boundary
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tools/view/check_view_dependencies.py
                ${PROJECT_SOURCE_DIR})
    endif()
endif()

# View pass queue is independent of game modules and the graphics device.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_view_layer_tests tests/view/layers.cpp)
    target_link_libraries(aiverse_view_layer_tests PRIVATE AIVERSE::View aiverse_zstd_dec)
    add_test(NAME view_layer_order COMMAND aiverse_view_layer_tests)
endif()

# A single mixed scene draw stream for any host genre.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_view_packet_tests tests/view/packets.cpp)
    target_link_libraries(aiverse_view_packet_tests PRIVATE AIVERSE::View aiverse_zstd_dec)
    add_test(NAME view_scene_packets COMMAND aiverse_view_packet_tests)
endif()

# Universal View surface queries (no terrain/game module dependencies).
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_view_surface_tests tests/view/surface.cpp)
    target_link_libraries(aiverse_view_surface_tests PRIVATE AIVERSE::View aiverse_zstd_dec)
    add_test(NAME view_surface_composition COMMAND aiverse_view_surface_tests)
endif()

# Generic external View layer-provider API.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_view_provider_tests tests/view/layer_providers.cpp)
    target_link_libraries(aiverse_view_provider_tests PRIVATE AIVERSE::View aiverse_zstd_dec)
    add_test(NAME view_layer_providers COMMAND aiverse_view_provider_tests)
endif()

# Compile-time generic/legacy visibility type parity.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_view_visibility_alias_tests tests/view/visibility_alias.cpp)
    target_link_libraries(aiverse_view_visibility_alias_tests PRIVATE AIVERSE::View aiverse_zstd_dec)
    add_test(NAME view_visibility_alias COMMAND aiverse_view_visibility_alias_tests)
endif()

if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_view_frustum_tests tests/view/frustum.cpp)
    target_link_libraries(aiverse_view_frustum_tests PRIVATE AIVERSE::View aiverse_zstd_dec)
    add_test(NAME view_frustum_culling COMMAND aiverse_view_frustum_tests)
endif()

if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_view_horizon_tests tests/view/horizon.cpp)
    target_link_libraries(aiverse_view_horizon_tests PRIVATE AIVERSE::View aiverse_zstd_dec)
    add_test(NAME view_spherical_horizon COMMAND aiverse_view_horizon_tests)
endif()

if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_view_grid_geometry_tests tests/view/grid_geometry.cpp)
    target_link_libraries(aiverse_view_grid_geometry_tests PRIVATE AIVERSE::View aiverse_zstd_dec)
    add_test(NAME view_grid_geometry COMMAND aiverse_view_grid_geometry_tests)
endif()

if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_view_triangle_facing_tests tests/view/triangle_facing.cpp)
    target_link_libraries(aiverse_view_triangle_facing_tests PRIVATE AIVERSE::View aiverse_zstd_dec)
    add_test(NAME view_triangle_facing COMMAND aiverse_view_triangle_facing_tests)
endif()

if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_view_geometry_bounds_tests tests/view/geometry_bounds.cpp)
    target_link_libraries(aiverse_view_geometry_bounds_tests PRIVATE AIVERSE::View aiverse_zstd_dec)
    add_test(NAME view_geometry_bounds COMMAND aiverse_view_geometry_bounds_tests)
endif()

# RTS presentation adapter uses Rules but never constructs the legacy GameView.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_unit_selection_presentation_tests tests/view/unit_selection_presentation.cpp)
    target_link_libraries(aiverse_unit_selection_presentation_tests PRIVATE AIVERSE::View aiverse_zstd_dec)
    add_test(NAME view_unit_selection_presentation COMMAND aiverse_unit_selection_presentation_tests)
endif()

# RTS preview authoring is independent of the legacy GameView renderer.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_unit_preview_presentation_tests tests/view/unit_preview_presentation.cpp)
    target_link_libraries(aiverse_unit_preview_presentation_tests PRIVATE AIVERSE::View aiverse_zstd_dec)
    add_test(NAME view_unit_preview_presentation COMMAND aiverse_unit_preview_presentation_tests)
endif()

# Runtime and the recording-device tests compile the same renderer passes.
set(AIVERSE_RENDERER3D_PASSES
    engine/render/Renderer3D.cpp
    engine/render/Renderer3DSelection.cpp
    engine/render/Renderer3DSkyDome.cpp
    engine/render/Renderer3DDevice.cpp
    engine/render/Renderer3DSubmission.cpp
    engine/render/Renderer3DShadows.cpp
    engine/render/Renderer3DReactive.cpp
    engine/render/Renderer3DMotion.cpp
    engine/render/Renderer3DRipples.cpp
    engine/render/Renderer3DOpaqueReplay.cpp
    engine/render/Renderer3DSurfaces.cpp
    engine/render/Renderer3DMainOpaque.cpp
    engine/render/Renderer3DTransparent.cpp
    engine/render/Renderer3DOverlays.cpp
)

set(AIVERSE_RENDERER3D_MODEL_PASSES
    engine/render/Renderer3DModels.cpp
    engine/render/Renderer3DModelQueue.cpp
    engine/render/Renderer3DModelShadows.cpp
    engine/render/Renderer3DModelBatches.cpp
    engine/render/Renderer3DModelReplay.cpp
    engine/render/Renderer3DModelGpu.cpp
    engine/render/Renderer3DModelPass.cpp
)

set(AIVERSE_RUNTIME_SRC
    engine/platform/PlatformCommon.cpp
    ${AIVERSE_RENDERER3D_PASSES}
    ${AIVERSE_RENDERER3D_MODEL_PASSES}
    engine/render/RtMaterials.cpp
    engine/render/GeometryScene.cpp
    engine/render/Lights.cpp
    engine/render/QualityGovernor.cpp
    engine/render/Renderer3DReflect.cpp
    engine/render/Renderer3DMirror.cpp
    engine/render/Renderer3DProbes.cpp
    engine/render/Renderer3DTrace.cpp
    engine/render/Renderer3DRayTracing.cpp
    engine/render/RtScene.cpp
    engine/render/RtReflections.cpp
    engine/render/RtDeform.cpp
    engine/render/RtDenoise.cpp
    engine/render/ImGuiLayer.cpp)
# PRISMA post-processing: runtime / independent GPU-free policy and catalog
list(APPEND AIVERSE_RUNTIME_SRC engine/render/Prisma.cpp engine/render/PhysicalSky.cpp engine/render/LocalFog.cpp engine/render/PrismaScreenLighting.cpp)
# baked lighting on the GPU (agent-lightbake): lightmaps / probes in the model shaders
list(APPEND AIVERSE_RUNTIME_SRC engine/render/BakedLighting.cpp engine/render/Renderer3DBaked.cpp)
add_library(aiverse_shader_graph STATIC engine/render/graph/ShaderGraph.cpp)
target_link_libraries(aiverse_shader_graph PUBLIC aiverse_engine)

# Canonical post-processing implementation: PRISMA.
# Keep existing aiverse_postfx_data target alive for older native targets.
add_library(aiverse_postfx_data STATIC engine/render/PrismaData.cpp engine/render/PrismaVolumeData.cpp engine/render/PrismaCompositor.cpp)
add_library(aiverse_prisma_data ALIAS aiverse_postfx_data)
add_library(AIVERSE::prisma_data ALIAS aiverse_postfx_data)
target_link_libraries(aiverse_postfx_data PUBLIC aiverse_engine aiverse_shader_graph)
if(AIVERSE_BUILD_TOOLS AND NOT EMSCRIPTEN)
    # Offline renderbench scene.json check and reference (apps/renderbench/RecipeCheck.h, #486).
    add_executable(aiverse_scene_check tools/renderbench/scene_check.cpp)
    target_include_directories(aiverse_scene_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_scene_check PRIVATE aiverse_postfx_data)
    if(AIVERSE_BUILD_TESTS)
        find_package(Python3 COMPONENTS Interpreter)
        if(Python3_FOUND)
            add_test(NAME web_preview_server COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/web/serve_test.py)
            add_test(NAME web_stage_static COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/web/stage_static_test.py ${CMAKE_CURRENT_SOURCE_DIR})
            add_test(NAME renderbench_scene_check COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/renderbench/scene_check_test.py $<TARGET_FILE:aiverse_scene_check> ${CMAKE_CURRENT_SOURCE_DIR})
            # Pose performance regression tool (tools/perf/pose_regress.py) against a fake renderbench.
            add_test(NAME perf_pose_regress COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/perf/pose_regress_test.py)
            set_tests_properties(perf_pose_regress PROPERTIES SKIP_RETURN_CODE 77)
            add_test(NAME webgpu_pack_extend COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/web/webgpu_pack_extend_test.py)
            # WGSL pack recorder picks a Python that runs (tools/webgpu/record_pack.sh); stubs only, skips without bash
            add_test(NAME webgpu_record_pack_python COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/web/webgpu_record_pack_python_test.py)
            set_tests_properties(webgpu_record_pack_python PROPERTIES SKIP_RETURN_CODE 77)
            # Release pack shipping (tools/webgpu/ship_pack.sh): record from a WebGPU copy, ship, verify; stubs only
            add_test(NAME webgpu_ship_pack COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/web/webgpu_ship_pack_test.py)
            set_tests_properties(webgpu_ship_pack PROPERTIES SKIP_RETURN_CODE 77)
            # Android bench picks a Python 3 that runs (tools/perf/android-bench.sh); stubs only, no device, skips without bash
            add_test(NAME perf_android_bench_python COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/perf/android_bench_python_test.py)
            set_tests_properties(perf_android_bench_python PROPERTIES SKIP_RETURN_CODE 77)
            add_test(NAME perf_a05s_fps30 COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/perf/a05s_fps30_test.py)
        endif()
        find_program(AIVERSE_NODE_FOR_TESTS node)
        if(AIVERSE_NODE_FOR_TESTS)   # web smoke test failure hints (tools/web/smoke.mjs, #484); no browser needed
            add_test(NAME web_smoke_hints COMMAND ${AIVERSE_NODE_FOR_TESTS} ${CMAKE_CURRENT_SOURCE_DIR}/tests/web/smoke_hints_test.mjs)
            # Chromium flags of the WebGPU browser tools per OS (tools/webgpu/chrome_flags.mjs)
            add_test(NAME webgpu_chrome_flags COMMAND ${AIVERSE_NODE_FOR_TESTS} ${CMAKE_CURRENT_SOURCE_DIR}/tests/web/webgpu_chrome_flags_test.mjs)
            add_test(NAME webgpu_twin_results COMMAND ${AIVERSE_NODE_FOR_TESTS} ${CMAKE_CURRENT_SOURCE_DIR}/tests/web/webgpu_twin_results_test.mjs)
        endif()
    endif()
endif()

if(AIVERSE_PLATFORM STREQUAL "macos")
    list(APPEND AIVERSE_RUNTIME_SRC engine/platform/macos/PlatformMac.mm engine/gfx/metal/GfxMetal.mm engine/platform/apple/PluginsApple.mm)
elseif(AIVERSE_PLATFORM STREQUAL "ios")
    list(APPEND AIVERSE_RUNTIME_SRC engine/platform/ios/PlatformIOS.mm engine/gfx/metal/GfxMetal.mm engine/platform/apple/PluginsApple.mm)
elseif(AIVERSE_PLATFORM STREQUAL "android")
    list(APPEND AIVERSE_RUNTIME_SRC engine/platform/android/PlatformAndroid.cpp engine/gfx/gl/GfxGL.cpp)
elseif(AIVERSE_PLATFORM STREQUAL "web")
    list(APPEND AIVERSE_RUNTIME_SRC engine/platform/web/PlatformWeb.cpp engine/gfx/gl/GfxGL.cpp)
    if(AIVERSE_WEB_XR)
        list(APPEND AIVERSE_RUNTIME_SRC engine/xr/WebXrHost.cpp)
    endif()
elseif(AIVERSE_PLATFORM STREQUAL "windows")
    list(APPEND AIVERSE_RUNTIME_SRC engine/platform/windows/PlatformWin32.cpp engine/gfx/gl/GfxGL.cpp)
else()
    list(APPEND AIVERSE_RUNTIME_SRC engine/platform/linux/PlatformLinux.cpp engine/gfx/gl/GfxGL.cpp)
endif()

# Phone AR (roadmap xr-ar X8, docs/agents/xr.md): the device's own AR backend behind engine/xr/ArNativeBackend.h.
# Opt-in so games without AR keep their size and permissions. ARCore needs ARCORE_SDK_DIR with include/arcore_c_api.h
# and jni/<abi>/libarcore_sdk_c.so (the native part of the com.google.ar:core AAR); ARKit links ARKit.framework.
# Without them (and on every other platform) ArNativeNone.cpp answers "no native AR" and the game runs without AR.
set(_aiverse_ar_native OFF)
if(AIVERSE_PLATFORM STREQUAL "android")
    option(AIVERSE_ARCORE "Android: ARCore phone AR backend (needs ARCORE_SDK_DIR)" OFF)
    if(AIVERSE_ARCORE)
        # ARCORE_INCLUDE_DIR: arcore_c_api.h (arcore-android-sdk libraries/include). ARCORE_LIB_DIR: <abi>/libarcore_sdk_c.so
        # (the jni/ folder of the com.google.ar:core AAR; aiversebuild --ar extracts it in Gradle). ARCORE_SDK_DIR
        # fills both for a hand-made layout (include/ or libraries/include/, jni/).
        set(ARCORE_SDK_DIR "$ENV{ARCORE_SDK_DIR}" CACHE PATH "ARCore C SDK folder (fallback for the two below)")
        set(_arcore_inc "${ARCORE_SDK_DIR}/include")
        if(NOT EXISTS "${_arcore_inc}/arcore_c_api.h")
            set(_arcore_inc "${ARCORE_SDK_DIR}/libraries/include")
        endif()
        set(ARCORE_INCLUDE_DIR "${_arcore_inc}" CACHE PATH "Folder with arcore_c_api.h")
        set(ARCORE_LIB_DIR "${ARCORE_SDK_DIR}/jni" CACHE PATH "Folder with <abi>/libarcore_sdk_c.so")
        if(NOT EXISTS "${ARCORE_INCLUDE_DIR}/arcore_c_api.h" OR NOT EXISTS "${ARCORE_LIB_DIR}/${ANDROID_ABI}/libarcore_sdk_c.so")
            message(FATAL_ERROR "AIVERSE_ARCORE=ON needs ARCORE_INCLUDE_DIR/arcore_c_api.h and ARCORE_LIB_DIR/${ANDROID_ABI}/libarcore_sdk_c.so")
        endif()
        list(APPEND AIVERSE_RUNTIME_SRC engine/xr/ArCoreBackend.cpp)
        set(_aiverse_ar_native arcore)
    endif()
elseif(AIVERSE_PLATFORM STREQUAL "ios")
    option(AIVERSE_ARKIT "iOS: ARKit phone AR backend" OFF)
    if(AIVERSE_ARKIT)
        list(APPEND AIVERSE_RUNTIME_SRC engine/xr/ArKitBackend.mm)
        set(_aiverse_ar_native arkit)
        # Info.plist (platform/ios/Info.plist.in): ARKit needs the camera; games may override the text with a plugin key.
        set(AIVERSE_IOS_AR_PLIST "<key>NSCameraUsageDescription</key><string>Augmented reality uses the camera to place the game in your room.</string>")
    endif()
endif()
if(NOT DEFINED AIVERSE_IOS_AR_PLIST)
    set(AIVERSE_IOS_AR_PLIST "")
endif()
if(NOT _aiverse_ar_native)
    list(APPEND AIVERSE_RUNTIME_SRC engine/xr/ArNativeNone.cpp)
endif()
# Device check (X8b): the game client starts engine/xr/ArProbe.h and logs AR tracking/planes/anchors to the console.
option(AIVERSE_AR_PROBE "Game client: log the native AR backend's tracking, planes and anchors (device check)" OFF)

# Vulkan RHI backend next to GL (Windows, Linux, Android): opt-in at run time (AIVERSE_GFX=vulkan, --gfx vulkan,
# game.json "graphics"), GL stays the default and the fallback. The loader is opened at run time; shaders are
# the engine's GLSL compiled to SPIR-V with the vendored glslang (third_party/glslang). docs/vulkan.md
set(_aiverse_vulkan_default OFF)
if(AIVERSE_PLATFORM MATCHES "^(windows|linux|android)$")
    set(_aiverse_vulkan_default ON)
endif()
option(AIVERSE_VULKAN "Build the Vulkan RHI backend (Windows, Linux, Android)" ${_aiverse_vulkan_default})
if(AIVERSE_VULKAN)
    # SPIR-V optimizer (vendored SPIRV-Tools + SPIRV-Headers, third_party/spirv-tools): glslang runs the
    # performance passes on every program. Mobile drivers (Adreno) barely optimise SPIR-V themselves:
    # unoptimised shaders cost ~30% GPU time on a Galaxy A05s. Needs Python 3 on the build host (grammar tables).
    option(AIVERSE_SPIRV_OPT "Optimize Vulkan SPIR-V with the vendored SPIRV-Tools" ON)
    if(AIVERSE_SPIRV_OPT)
        set(SPIRV-Headers_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/spirv-headers)
        # the table generators need Python >= 3.9: take the newest interpreter, not the first on PATH
        set(Python3_FIND_STRATEGY VERSION)
        set(SPIRV_SKIP_EXECUTABLES ON CACHE BOOL "" FORCE)
        set(SPIRV_SKIP_TESTS ON CACHE BOOL "" FORCE)
        set(SPIRV_WERROR OFF CACHE BOOL "" FORCE)
        set(SKIP_SPIRV_TOOLS_INSTALL ON CACHE BOOL "" FORCE)
        set(SPIRV_TOOLS_BUILD_STATIC ON CACHE BOOL "" FORCE)
        add_subdirectory(third_party/spirv-tools EXCLUDE_FROM_ALL)
    endif()
    add_subdirectory(third_party/glslang)
    add_library(aiverse_gfx_vulkan STATIC engine/gfx/vulkan/VkApi.cpp engine/gfx/vulkan/VkShaderCompiler.cpp engine/gfx/vulkan/VkGlslText.cpp engine/gfx/vulkan/VkSurface.cpp
        engine/gfx/vulkan/GfxVulkan.cpp engine/gfx/vulkan/VkResources.cpp engine/gfx/vulkan/VkDraw.cpp
        engine/gfx/vulkan/VkCompute.cpp engine/gfx/vulkan/VkRayTracing.cpp engine/gfx/vulkan/VkTextureTable.cpp)
    target_include_directories(aiverse_gfx_vulkan PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vulkan/include)
    target_compile_definitions(aiverse_gfx_vulkan PUBLIC AIVERSE_WITH_VULKAN=1)
    target_link_libraries(aiverse_gfx_vulkan PRIVATE aiverse_glslang PUBLIC ${CMAKE_DL_LIBS})
    # WebGPU web backend (docs/webgpu.md): host-only GLSL -> SPIR-V step of the offline WGSL translator.
    # Never linked into a game or the wasm; Tint (SPIR-V -> WGSL) runs after it, see tools/webgpu/.
    # tools/ and tests/ are absent from a game's exported sources (aiversebuild exportSources).
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/webgpu/glsl_webgpu_spv.cpp")
    if(AIVERSE_BUILD_TESTS)
        add_executable(aiverse_glsl_webgpu_spv tools/webgpu/glsl_webgpu_spv.cpp)
    else()
        add_executable(aiverse_glsl_webgpu_spv EXCLUDE_FROM_ALL tools/webgpu/glsl_webgpu_spv.cpp)
    endif()
    target_compile_features(aiverse_glsl_webgpu_spv PRIVATE cxx_std_20)
    target_link_libraries(aiverse_glsl_webgpu_spv PRIVATE aiverse_glslang)
    endif()
    if(AIVERSE_BUILD_TESTS AND Python3_Interpreter_FOUND)
        add_test(NAME webgpu_glsl_prepare
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/webgpu/check_webgpu_prepare.py"
                $<TARGET_FILE:aiverse_glsl_webgpu_spv>
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/webgpu/fixture_webgpu_prepare.comp.glsl")
    endif()
    # Smoke app programs -> shader corpus without a GPU (tools/webgpu/smoke.mjs packs their WGSL).
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/webgpu/webgpu_smoke_corpus.cpp")
        add_executable(aiverse_webgpu_smoke_corpus EXCLUDE_FROM_ALL tests/webgpu/webgpu_smoke_corpus.cpp engine/gfx/vulkan/VkGlslText.cpp)
        target_include_directories(aiverse_webgpu_smoke_corpus PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_features(aiverse_webgpu_smoke_corpus PRIVATE cxx_std_20)
    endif()
    if(AIVERSE_BUILD_TESTS)   # offscreen device; skips without a Vulkan driver (CI: Mesa lavapipe)
        add_executable(aiverse_vulkan_two_pass_hiz_tests tests/render/vulkan_two_pass_hiz.cpp)
        target_link_libraries(aiverse_vulkan_two_pass_hiz_tests PRIVATE aiverse_gfx_vulkan aiverse_glslang)
        add_test(NAME vulkan_two_pass_hiz COMMAND aiverse_vulkan_two_pass_hiz_tests)
        set_tests_properties(vulkan_two_pass_hiz PROPERTIES SKIP_RETURN_CODE 77 LABELS "Render")
        add_executable(aiverse_vulkan_lod_fade_tests tests/render/vulkan_lod_fade.cpp)
        target_link_libraries(aiverse_vulkan_lod_fade_tests PRIVATE aiverse_gfx_vulkan aiverse_glslang)
        add_test(NAME vulkan_lod_fade COMMAND aiverse_vulkan_lod_fade_tests)
        set_tests_properties(vulkan_lod_fade PROPERTIES SKIP_RETURN_CODE 77 LABELS "Render")
        add_executable(aiverse_vulkan_tests tests/render/vulkan_tests.cpp)
        target_link_libraries(aiverse_vulkan_tests PRIVATE aiverse_gfx_vulkan)
        add_test(NAME vulkan_backend COMMAND aiverse_vulkan_tests)
        # Ray tracing stage 0/1: real VK_KHR_ray_query (lavapipe in CI/dev), SKIP 77 without it.
        add_executable(aiverse_rt_vulkan_accel_tests tests/render/rt_vulkan_accel.cpp engine/render/RtScene.cpp)
        target_link_libraries(aiverse_rt_vulkan_accel_tests PRIVATE aiverse_gfx_vulkan)
        add_test(NAME rt_vulkan_accel COMMAND aiverse_rt_vulkan_accel_tests)
        set_tests_properties(rt_vulkan_accel PROPERTIES SKIP_RETURN_CODE 77 LABELS "Render")
        # GL_EXT_ray_query debug kernel -> SPIR-V 1.4 and the debug blit, CPU only (vendored glslang).
        add_executable(aiverse_rt_shader_compile_tests tests/render/rt_shader_compile.cpp)
        target_link_libraries(aiverse_rt_shader_compile_tests PRIVATE aiverse_gfx_vulkan aiverse_glslang)
        add_test(NAME rt_shader_compile COMMAND aiverse_rt_shader_compile_tests)
        set_tests_properties(rt_shader_compile PROPERTIES LABELS "Render")
        # Bindless texture tables (RT materials): descriptor indexing on the real driver, skip without one.
        add_executable(aiverse_vulkan_texture_table_test tests/render/vulkan_texture_table.cpp engine/render/RtMaterials.cpp)
        target_link_libraries(aiverse_vulkan_texture_table_test PRIVATE aiverse_gfx_vulkan aiverse_engine)   # Json: subsurface presets
        add_test(NAME vulkan_texture_table COMMAND aiverse_vulkan_texture_table_test)
        set_tests_properties(vulkan_texture_table PROPERTIES LABELS "Render;RT")
        # RT material/instance tables (CPU) and surface G-buffer / RT hit shader compile (vendored glslang).
        add_executable(aiverse_rt_material_tables_test tests/render/rt_material_tables.cpp engine/render/RtMaterials.cpp)
        target_include_directories(aiverse_rt_material_tables_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_rt_material_tables_test PRIVATE aiverse_engine)   # Json: subsurface presets (Subsurface.h)
        add_test(NAME rt_material_tables COMMAND aiverse_rt_material_tables_test)
        add_executable(aiverse_rt_gbuffer_shader_compile_test tests/render/rt_gbuffer_shader_compile.cpp)
        target_link_libraries(aiverse_rt_gbuffer_shader_compile_test PRIVATE aiverse_gfx_vulkan aiverse_glslang)
        add_test(NAME rt_gbuffer_shader_compile COMMAND aiverse_rt_gbuffer_shader_compile_test)
        set_tests_properties(rt_material_tables rt_gbuffer_shader_compile PROPERTIES LABELS "Render;RT;Prisma")
        # Surface G-buffer through the real Renderer3D + PRISMA on the Vulkan device (skips without a driver).
        add_executable(aiverse_rt_gbuffer_vulkan_test tests/render/rt_gbuffer_vulkan.cpp)
        target_link_libraries(aiverse_rt_gbuffer_vulkan_test PRIVATE aiverse_runtime)
        add_test(NAME rt_gbuffer_vulkan COMMAND aiverse_rt_gbuffer_vulkan_test)
        set_tests_properties(rt_gbuffer_vulkan PROPERTIES LABELS "Render;RT;Prisma")
        # RT reflections (rt/reflections): catalog/params/plan, kernel -> SPIR-V, derived SSR hit (CPU).
        add_executable(aiverse_rt_reflections_params_test tests/render/rt_reflections_params.cpp)
        target_link_libraries(aiverse_rt_reflections_params_test PRIVATE aiverse_runtime aiverse_glslang)
        add_test(NAME rt_reflections_params COMMAND aiverse_rt_reflections_params_test)
        # Hit materials through the TLAS, off-screen mirror reflection (full / hybrid), energy, no-RT device.
        add_executable(aiverse_rt_reflections_vulkan_test tests/render/rt_reflections_vulkan.cpp)
        target_link_libraries(aiverse_rt_reflections_vulkan_test PRIVATE aiverse_runtime)
        add_test(NAME rt_reflections_vulkan COMMAND aiverse_rt_reflections_vulkan_test)
        set_tests_properties(rt_reflections_vulkan PROPERTIES SKIP_RETURN_CODE 77)
        add_executable(aiverse_rt_denoise_vulkan_test tests/render/rt_denoise_vulkan.cpp)
        target_link_libraries(aiverse_rt_denoise_vulkan_test PRIVATE aiverse_runtime)
        add_test(NAME rt_denoise_vulkan COMMAND aiverse_rt_denoise_vulkan_test)
        set_tests_properties(rt_denoise_vulkan PROPERTIES SKIP_RETURN_CODE 77)
        # Reflection chain RT -> box probe -> environment on one mirror floor (integration/rt-20261129).
        add_executable(aiverse_rt_reflection_chain_vulkan_test tests/render/rt_reflection_chain_vulkan.cpp)
        target_link_libraries(aiverse_rt_reflection_chain_vulkan_test PRIVATE aiverse_runtime)
        add_test(NAME rt_reflection_chain_vulkan COMMAND aiverse_rt_reflection_chain_vulkan_test)
        set_tests_properties(rt_reflection_chain_vulkan PROPERTIES SKIP_RETURN_CODE 77)
        # Hit lighting = raster lighting: one point lamp, closed room, wall vs its mirror image (integration/rt-20261129).
        add_executable(aiverse_rt_hit_lighting_vulkan_test tests/render/rt_hit_lighting_vulkan.cpp)
        target_link_libraries(aiverse_rt_hit_lighting_vulkan_test PRIVATE aiverse_runtime)
        add_test(NAME rt_hit_lighting_vulkan COMMAND aiverse_rt_hit_lighting_vulkan_test)
        set_tests_properties(rt_hit_lighting_vulkan PROPERTIES SKIP_RETURN_CODE 77)
        add_executable(aiverse_rt_quality_governor_test tests/render/rt_quality_governor.cpp)
        target_link_libraries(aiverse_rt_quality_governor_test PRIVATE aiverse_runtime)
        add_test(NAME rt_quality_governor COMMAND aiverse_rt_quality_governor_test)
        add_executable(aiverse_rt_shading_complete_vulkan_test tests/render/rt_shading_complete_vulkan.cpp)
        target_link_libraries(aiverse_rt_shading_complete_vulkan_test PRIVATE aiverse_runtime)
        add_test(NAME rt_shading_complete_vulkan COMMAND aiverse_rt_shading_complete_vulkan_test)
        set_tests_properties(rt_shading_complete_vulkan PROPERTIES SKIP_RETURN_CODE 77)
        # RT dynamic geometry (skinning / morph pose buffers + BLAS refit, refit budget, trees, foliage
        # switch, custom renderer providers) and terrain chunks in the TLAS + mirror over terrain.
        add_executable(aiverse_rt_dynamic_geometry_vulkan_test tests/render/rt_dynamic_geometry_vulkan.cpp)
        target_link_libraries(aiverse_rt_dynamic_geometry_vulkan_test PRIVATE aiverse_runtime)
        add_test(NAME rt_dynamic_geometry_vulkan COMMAND aiverse_rt_dynamic_geometry_vulkan_test)
        set_tests_properties(rt_dynamic_geometry_vulkan PROPERTIES SKIP_RETURN_CODE 77 LABELS "Render;RT")
        add_executable(aiverse_rt_terrain_vulkan_test tests/render/rt_terrain_vulkan.cpp)
        target_link_libraries(aiverse_rt_terrain_vulkan_test PRIVATE aiverse_runtime aiverse_game_view)
        add_test(NAME rt_terrain_vulkan COMMAND aiverse_rt_terrain_vulkan_test)
        set_tests_properties(rt_terrain_vulkan PROPERTIES SKIP_RETURN_CODE 77 LABELS "Render;RT;Prisma")
        set_tests_properties(rt_reflections_params rt_reflections_vulkan rt_reflection_chain_vulkan rt_denoise_vulkan rt_hit_lighting_vulkan rt_shading_complete_vulkan rt_quality_governor PROPERTIES LABELS "Render;RT;Prisma")
        # On lavapipe these frames take minutes of CPU each; run in parallel they starved each other until a frame
        # fence passed its 120 s bound (rt_denoise / rt_hit_lighting aborted in main CI). Even with only the RT tests
        # serialised, the rest of the -j4 suite starved rt_reflections_vulkan past 300 s, so they run alone
        # (RUN_SERIAL) with a 900 s fence bound.
        set_tests_properties(rt_gbuffer_vulkan rt_reflections_vulkan rt_reflection_chain_vulkan rt_denoise_vulkan
            rt_hit_lighting_vulkan rt_shading_complete_vulkan rt_dynamic_geometry_vulkan rt_terrain_vulkan
            PROPERTIES RUN_SERIAL TRUE ENVIRONMENT "AIVERSE_VK_GPU_WAIT_SECONDS=900" TIMEOUT 3600)
        add_executable(aiverse_lighting_vulkan_compute_shader tests/render/lighting_vulkan_compute_shader.cpp)
        target_link_libraries(aiverse_lighting_vulkan_compute_shader PRIVATE aiverse_gfx_vulkan)
        add_test(NAME lighting_vulkan_compute_shader COMMAND aiverse_lighting_vulkan_compute_shader)
        set_tests_properties(lighting_vulkan_compute_shader PROPERTIES LABELS "Lighting")
        # Screen-space reflection shaders (forward water/model SSR, PRISMA pass): GLSL ES 3.00, GLSL 3.30
        # and SPIR-V front ends, CPU only (no driver needed).
        add_executable(aiverse_ssr_shader_compile_test tests/render/ssr_shader_compile.cpp)
        target_link_libraries(aiverse_ssr_shader_compile_test PRIVATE aiverse_gfx_vulkan aiverse_glslang)
        add_test(NAME ssr_shader_compile COMMAND aiverse_ssr_shader_compile_test)
        set_tests_properties(ssr_shader_compile PROPERTIES LABELS "Lighting;Prisma")

        # Real headless Vulkan VIVID ID/depth + async one-pixel RHI oracle.
        # No driver is a registered SKIP, not an invented GPU PASS.
        add_executable(aiverse_vivid_vulkan_sculpt_id_tests
            tests/vivid/vulkan_sculpt_id.cpp)
        target_link_libraries(aiverse_vivid_vulkan_sculpt_id_tests PRIVATE
            aiverse_gfx_vulkan aiverse_models)
        target_compile_features(aiverse_vivid_vulkan_sculpt_id_tests
            PRIVATE cxx_std_20)
        add_test(NAME vivid_vulkan_sculpt_id
            COMMAND aiverse_vivid_vulkan_sculpt_id_tests)
        set_tests_properties(vivid_vulkan_sculpt_id
            PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()

# Native GLES3 VIVID GPU-ID + PBO/fence readback acceptance. Does not link a
# game client or platform window; skips on systems without EGL/GLES3 driver.
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "linux")
    add_executable(aiverse_vivid_gles_sculpt_id_tests
        tests/vivid/gles_sculpt_id.cpp
        engine/gfx/gl/GfxGL.cpp)
    target_link_libraries(aiverse_vivid_gles_sculpt_id_tests PRIVATE
        aiverse_models EGL GLESv2)
    target_compile_features(aiverse_vivid_gles_sculpt_id_tests
        PRIVATE cxx_std_20)
    add_test(NAME vivid_gles_sculpt_id
        COMMAND aiverse_vivid_gles_sculpt_id_tests)
    set_tests_properties(vivid_gles_sculpt_id PROPERTIES SKIP_RETURN_CODE 77)
endif()

# GL backend redundant-state filter and native base-vertex draws on a real
# EGL/GLES3 context (Mesa llvmpipe is enough); skips without EGL/GLES3.
# AIVERSE_GL_BENCH=<draws> [AIVERSE_GL_BENCH_VARY=1] also times CPU submission.
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "linux")
    add_executable(aiverse_gl_state_cache_gpu_tests
        tests/render/gl_state_cache_gpu.cpp
        engine/gfx/gl/GfxGL.cpp)
    target_include_directories(aiverse_gl_state_cache_gpu_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_gl_state_cache_gpu_tests PRIVATE EGL GLESv2)
    target_compile_features(aiverse_gl_state_cache_gpu_tests PRIVATE cxx_std_20)
    add_test(NAME gl_state_cache_gpu COMMAND aiverse_gl_state_cache_gpu_tests)
    set_tests_properties(gl_state_cache_gpu PROPERTIES SKIP_RETURN_CODE 77 LABELS "GLES;GPU")
endif()

# The platform files define main(); they are compiled into each executable through an OBJECT
# library so that the entry point lands in the final binary on every toolchain.
# Native plugins bridge + store/ads/analytics/privacy services (engine/platform/Plugins.h, engine/services). No window
# needed, so tests link it directly; platform backends live in the runtime sources.
# Desktop mock store/ads: on for development builds; aiversebuild turns it off in packaged games unless
# game.json lists a mock (plugins.cmake sets AIVERSE_MOCK_PLUGINS), so they are not even compiled in.
if(NOT DEFINED AIVERSE_MOCK_PLUGINS)
    set(AIVERSE_MOCK_PLUGINS ON)
endif()
add_library(aiverse_plugins STATIC
    engine/platform/Plugins.cpp
    engine/platform/PluginJson.cpp
    engine/services/Store.cpp
    engine/services/Ads.cpp
    engine/services/Analytics.cpp      # analytics / privacy (ATT, consent) services + their Lua tables
    engine/services/Privacy.cpp
    engine/services/ServicesLua.cpp
    engine/services/Social.cpp engine/services/Push.cpp engine/services/Links.cpp engine/services/Consent.cpp   # social / push / links / consent services
    # device telemetry (docs/device-telemetry.md): opt-in session/upload queue + platform vitals and crash capture
    engine/services/Telemetry.cpp engine/platform/DeviceVitals.cpp engine/platform/CrashCapture.cpp)
set_property(SOURCE engine/services/Telemetry.cpp APPEND PROPERTY COMPILE_DEFINITIONS "AIVERSE_ENGINE_VERSION=\"${PROJECT_VERSION}\"")
target_include_directories(aiverse_plugins PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(aiverse_plugins PUBLIC aiverse_lua ${CMAKE_DL_LIBS})   # ServicesLua (analytics.* / privacy.* for the UI Lua); dladdr (CrashCapture)
if(APPLE)
    target_link_libraries(aiverse_plugins PUBLIC objc)   # DeviceVitals: NSProcessInfo.thermalState through the ObjC runtime
endif()
if(AIVERSE_MOCK_PLUGINS)
    target_sources(aiverse_plugins PRIVATE engine/services/MockPlugins.cpp engine/services/MockClientPlugins.cpp)
    target_compile_definitions(aiverse_plugins PUBLIC AIVERSE_WITH_MOCK_PLUGINS=1)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    # Device telemetry: histogram, scrubbing, opt-in, queue/retry, vitals, a real crash in a child process.
    add_executable(aiverse_device_telemetry_test tests/services/DeviceTelemetry.cpp)
    target_link_libraries(aiverse_device_telemetry_test PRIVATE aiverse_plugins)
    target_compile_features(aiverse_device_telemetry_test PRIVATE cxx_std_20)
    aiverse_keep_test_asserts(aiverse_device_telemetry_test)
    add_test(NAME device_telemetry COMMAND aiverse_device_telemetry_test)
    # Studio Device Telemetry reader without a window (the Studio app itself needs WebKitGTK / Cocoa / WebView2)
    add_executable(aiverse_studio_telemetry_test apps/studio-native/tests/StudioTelemetryTests.cpp apps/studio-native/StudioTelemetry.cpp)
    target_include_directories(aiverse_studio_telemetry_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_studio_telemetry_test PRIVATE aiverse_engine aiverse_pack)
    aiverse_keep_test_asserts(aiverse_studio_telemetry_test)
    add_test(NAME studio_telemetry COMMAND aiverse_studio_telemetry_test)
    if(Python3_Interpreter_FOUND)
        add_test(NAME telemetry_server COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/telemetry_server_test.py)
    endif()
endif()

# NVIDIA DLSS for the PRISMA "dlss" effect (engine/render/PrismaDlss.h): only with the user's
# own NGX SDK, never vendored (proprietary). Windows + Vulkan backend.
set(AIVERSE_DLSS_SDK_DIR "" CACHE PATH "NVIDIA DLSS SDK folder (include/, lib/Windows_x86_64/); empty = no DLSS")
set(AIVERSE_WITH_DLSS OFF)
if(AIVERSE_DLSS_SDK_DIR AND WIN32 AND AIVERSE_VULKAN)
    list(APPEND AIVERSE_RUNTIME_SRC engine/render/PrismaDlssNgx.cpp)
    set(AIVERSE_WITH_DLSS ON)
else()
    if(AIVERSE_DLSS_SDK_DIR)
        message(WARNING "AIVERSE_DLSS_SDK_DIR is set, but DLSS needs Windows and AIVERSE_VULKAN=ON; building without it")
    endif()
    list(APPEND AIVERSE_RUNTIME_SRC engine/render/PrismaDlssStub.cpp)
endif()
add_library(aiverse_runtime OBJECT ${AIVERSE_RUNTIME_SRC})
# Packaged clients link an archive of the runtime objects. The linker extracts
# only translation units needed by the client, while editor and test targets
# keep the existing complete OBJECT runtime contract.
# The Xcode generator creates no archive for a library that has only another target's objects,
# so the archive gets one source of its own.
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/aiverse_client_runtime_archive.cpp"
    CONTENT "extern const char aiverseClientRuntimeArchive[] = \"aiverse_client_runtime\";\n")
add_library(aiverse_client_runtime STATIC $<TARGET_OBJECTS:aiverse_runtime>
    "${CMAKE_CURRENT_BINARY_DIR}/aiverse_client_runtime_archive.cpp")
target_link_libraries(aiverse_client_runtime PUBLIC
    "$<TARGET_PROPERTY:aiverse_runtime,INTERFACE_LINK_LIBRARIES>")
# The archive must carry every usage requirement of the runtime, not only its
# libraries: Web link flags (-sUSE_WEBGL2, memory growth, idbfs) and public
# definitions/includes are set on aiverse_runtime later in this file.
target_link_options(aiverse_client_runtime INTERFACE
    "$<TARGET_PROPERTY:aiverse_runtime,INTERFACE_LINK_OPTIONS>")
target_compile_definitions(aiverse_client_runtime INTERFACE
    "$<TARGET_PROPERTY:aiverse_runtime,INTERFACE_COMPILE_DEFINITIONS>")
target_compile_options(aiverse_client_runtime INTERFACE
    "$<TARGET_PROPERTY:aiverse_runtime,INTERFACE_COMPILE_OPTIONS>")
target_include_directories(aiverse_client_runtime INTERFACE
    "$<TARGET_PROPERTY:aiverse_runtime,INTERFACE_INCLUDE_DIRECTORIES>")
if(AIVERSE_VULKAN)
    target_link_libraries(aiverse_runtime PUBLIC aiverse_gfx_vulkan)
endif()
target_link_libraries(aiverse_runtime PUBLIC aiverse_engine aiverse_models aiverse_imgui aiverse_pack aiverse_zstd_dec aiverse_plugins)
target_link_libraries(aiverse_runtime PUBLIC aiverse_postfx_data aiverse_shader_graph)   # postfx agent
# Renderer3D owns MACRO tile replay even when the optional path is off.
# Keep the evaluator dependency on the runtime owner, not on individual
# applications. The client archive forwards these PUBLIC link libraries.
target_link_libraries(aiverse_runtime PUBLIC aiverse_macro_gpu)
if(AIVERSE_WITH_DLSS)
    find_library(AIVERSE_NGX_LIBRARY NAMES nvsdk_ngx_d nvsdk_ngx_s
        PATHS "${AIVERSE_DLSS_SDK_DIR}/lib/Windows_x86_64/x64" "${AIVERSE_DLSS_SDK_DIR}/lib/Windows_x86_64/x86_64"
        NO_DEFAULT_PATH)
    if(NOT AIVERSE_NGX_LIBRARY)
        message(FATAL_ERROR "AIVERSE_DLSS_SDK_DIR: nvsdk_ngx_d.lib not found under ${AIVERSE_DLSS_SDK_DIR}/lib/Windows_x86_64")
    endif()
    target_include_directories(aiverse_runtime PUBLIC "${AIVERSE_DLSS_SDK_DIR}/include")
    target_compile_definitions(aiverse_runtime PUBLIC AIVERSE_HAS_DLSS=1)
    target_link_libraries(aiverse_runtime PUBLIC "${AIVERSE_NGX_LIBRARY}")
endif()
if(AIVERSE_TEXTURE_WITH_LIBKTX)
    target_link_libraries(aiverse_runtime PUBLIC aiverse_texture_libktx)
endif()
if(AIVERSE_TEXTURE_WITH_OPENEXR)
    target_link_libraries(aiverse_runtime PUBLIC OpenEXR::OpenEXR)
    target_compile_definitions(aiverse_runtime PUBLIC AIVERSE_TEXTURE_WITH_OPENEXR=1)
endif()
# NEREID world headers are engine code (engine/world/nereid): the runtime links no library package.

if(APPLE)
    set_source_files_properties(engine/platform/macos/PlatformMac.mm engine/platform/ios/PlatformIOS.mm
        engine/gfx/metal/GfxMetal.mm engine/platform/apple/PluginsApple.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(aiverse_runtime PUBLIC "-framework Metal" "-framework QuartzCore" "-framework Foundation")
    if(AIVERSE_PLATFORM STREQUAL "macos")
        target_link_libraries(aiverse_runtime PUBLIC "-framework Cocoa")
    else()
        # UIKit no longer re-exports CoreGraphics to the linker; PlatformIOS uses CGRect/CGPoint functions directly.
        target_link_libraries(aiverse_runtime PUBLIC "-framework UIKit" "-framework CoreGraphics")
        if(_aiverse_ar_native STREQUAL "arkit")
            set_source_files_properties(engine/xr/ArKitBackend.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
            target_link_libraries(aiverse_runtime PUBLIC "-framework ARKit" "-framework AVFoundation")
            target_compile_definitions(aiverse_runtime PUBLIC AIVERSE_ARKIT=1)
        endif()
    endif()
elseif(AIVERSE_PLATFORM STREQUAL "android")
    set(GLUE ${ANDROID_NDK}/sources/android/native_app_glue)
    add_library(native_app_glue STATIC ${GLUE}/android_native_app_glue.c)
    target_include_directories(native_app_glue PUBLIC ${GLUE})
    target_compile_options(native_app_glue PRIVATE -w)   # NDK sample source (unused parameters under -Werror)
    target_link_libraries(aiverse_runtime PUBLIC native_app_glue android EGL GLESv3 log)
    if(_aiverse_ar_native STREQUAL "arcore")
        target_include_directories(aiverse_runtime PRIVATE "${ARCORE_INCLUDE_DIR}")
        target_link_libraries(aiverse_runtime PUBLIC "${ARCORE_LIB_DIR}/${ANDROID_ABI}/libarcore_sdk_c.so")
        target_compile_definitions(aiverse_runtime PUBLIC AIVERSE_ARCORE=1)
    endif()
elseif(AIVERSE_PLATFORM STREQUAL "web")
    option(AIVERSE_WEBGL_CONTEXT_ACCEPTANCE
        "Expose read-only WebGL2 lifecycle counters for browser GPU recovery acceptance" OFF)
    if(AIVERSE_WEBGL_CONTEXT_ACCEPTANCE)
        target_compile_definitions(aiverse_runtime PRIVATE AIVERSE_WEBGL_CONTEXT_ACCEPTANCE=1)
    endif()
    # WebGPU backend (docs/webgpu.md, feature webgpu-web): compiled in with the emdawnwebgpu port; chosen at
    # run time by ?gfx=, game.json "graphics" ({"web": "webgpu"|"webgl2"}), else WebGPU when the build ships
    # a WGSL pack (AIVERSE_WEBGPU_PACK), WebGL2 otherwise and as the fallback.
    option(AIVERSE_WEBGPU "Web: compile the WebGPU backend next to WebGL2 (emdawnwebgpu port)" OFF)
    set(AIVERSE_WEBGPU_PACK "" CACHE FILEPATH "Web: WGSL pack (tools/webgpu/wgsl_pack.py) copied next to index.html of game builds")
    target_sources(aiverse_runtime PRIVATE engine/gfx/webgpu/GfxWebGPU.cpp engine/gfx/vulkan/VkGlslText.cpp)   # without the option: stubs only
    if(AIVERSE_WEBGPU)
        target_compile_definitions(aiverse_runtime PUBLIC AIVERSE_WITH_WEBGPU=1)
        # Engine headers keep their WebGPU compute bodies (GiGpuVulkanShaders.h, SpectraFxComputeShaders.h):
        # every target of the build must see the same definitions.
        target_compile_definitions(aiverse_engine PUBLIC AIVERSE_WITH_WEBGPU=1)
        if(AIVERSE_WEBGPU_PACK)   # a build that ships the pack starts on WebGPU (GraphicsSettings.h wantWebGPU)
            target_compile_definitions(aiverse_runtime PRIVATE AIVERSE_WEBGPU_DEFAULT=1)
        endif()
        target_compile_options(aiverse_runtime PUBLIC --use-port=emdawnwebgpu)
        target_link_options(aiverse_runtime PUBLIC --use-port=emdawnwebgpu)
    endif()
    # -lidbfs.js: userDataDir() is persisted in IndexedDB (engine/platform/web)
    target_link_options(aiverse_runtime PUBLIC -sUSE_WEBGL2=1 -sMAX_WEBGL_VERSION=2 -sMIN_WEBGL_VERSION=2 -sALLOW_MEMORY_GROWTH=1 -lidbfs.js)
elseif(AIVERSE_PLATFORM STREQUAL "windows")
    target_link_libraries(aiverse_runtime PUBLIC opengl32 user32 gdi32 shell32)
    option(AIVERSE_OPENXR "Enable the optional LENS OpenXR host for Windows OpenGL" OFF)
    if(AIVERSE_OPENXR)
        find_package(OpenXR CONFIG REQUIRED)
        target_sources(aiverse_runtime PRIVATE engine/render/OpenXrStereo.cpp engine/xr/OpenXrInput.cpp)
        target_compile_definitions(aiverse_runtime PUBLIC AIVERSE_WITH_OPENXR=1)
        target_link_libraries(aiverse_runtime PUBLIC OpenXR::openxr_loader)
    endif()
else()
    target_link_libraries(aiverse_runtime PUBLIC X11 EGL GLESv2)
    find_path(AIVERSE_XCURSOR_INCLUDE X11/Xcursor/Xcursor.h)
    find_library(AIVERSE_XCURSOR_LIB Xcursor)
    if(AIVERSE_XCURSOR_INCLUDE AND AIVERSE_XCURSOR_LIB)
        target_include_directories(aiverse_runtime PRIVATE ${AIVERSE_XCURSOR_INCLUDE})
        target_compile_definitions(aiverse_runtime PRIVATE AIVERSE_WITH_XCURSOR=1)
        target_link_libraries(aiverse_runtime PRIVATE ${AIVERSE_XCURSOR_LIB})
    endif()
endif()

# Shared presentation visibility field; independent of game genre.
add_library(aiverse_view_visibility STATIC engine/view/VisibilityField.cpp)
add_library(AIVERSE::view_visibility ALIAS aiverse_view_visibility)
target_include_directories(aiverse_view_visibility PUBLIC "${PROJECT_SOURCE_DIR}")
target_link_libraries(aiverse_view_visibility PUBLIC aiverse_models)

# Spline roads, shared by every project and client (docs/roads.md): data + geometry (Fixed, no GPU) and the view.
add_library(aiverse_roads STATIC engine/roads/RoadNet.cpp engine/roads/RoadNetworkData.cpp engine/roads/RoadTypes.cpp)
add_library(AIVERSE::roads ALIAS aiverse_roads)
target_include_directories(aiverse_roads PUBLIC "${PROJECT_SOURCE_DIR}")
target_link_libraries(aiverse_roads PUBLIC aiverse_engine)
add_library(aiverse_roads_view STATIC engine/roads/RoadKit.cpp)   # the road kit also builds water shores (GameShoreView)
add_library(AIVERSE::roads_view ALIAS aiverse_roads_view)
target_link_libraries(aiverse_roads_view PUBLIC aiverse_roads aiverse_models aiverse_render2d)
# The road view draws only a map "roadNetwork"; the simulation's road data (aiverse_roads) stays linked.
aiverse_game_module(AIVERSE_GAME_WITH_ROADS "Include the spline road view (map \"roadNetwork\")"
    engine/game/disabled/RoadView.cpp TARGET aiverse_roads_view engine/roads/RoadView.cpp)

add_library(aiverse_game_view STATIC engine/view/game/GameView.cpp engine/view/game/GameTerrain.cpp
    engine/view/game/GameShoreView.cpp engine/view/game/GameGroundCover.cpp engine/view/game/GameLiquids.cpp
    engine/view/game/GameShapes.cpp engine/view/game/GameLook.cpp engine/view/game/GameAnimate.cpp
    engine/view/game/GameViewDraw.cpp engine/view/game/GamePortrait.cpp
    engine/view/game/GameLights.cpp engine/view/game/GameLightsData.cpp engine/view/game/GameGroundFx.cpp engine/view/game/GameTerrainRender.cpp engine/view/game/GameTerrainDetailMesh.cpp
    engine/view/game/GameFieldView.cpp
    engine/view/game/DirectControls.cpp   # top-down hero sticks / buttons / follow camera (agent-topdown-control)
    engine/view/game/EncounterDecals.cpp   # boss encounters: telegraph decals, status rings (agent-df-encounters-glue)
    engine/view/game/GamePlanetRender.cpp engine/view/game/GamePlanetView.cpp engine/view/game/GamePlanetGroundFx.cpp engine/view/game/GamePlanetFlora.cpp)
# visual terrain detail surface (agent-terrain): shared by the view and the editor core (sculpt, validate)
# + the planet surface maths (GamePlanet*: float cube-sphere surface, detail grid synthesis; editor planet detail ops)
add_library(aiverse_terrain_detail STATIC engine/view/game/GameTerrainLook.cpp engine/view/game/GameTerrainDetail.cpp engine/view/game/GamePlanet.cpp engine/view/game/GamePlanetDetail.cpp)
target_link_libraries(aiverse_terrain_detail PUBLIC aiverse_game)
target_link_libraries(aiverse_game_view PUBLIC aiverse_game aiverse_models aiverse_imgui aiverse_roads_view)
# Public Caverns visual host headers expose the Box3D geometry types.
target_include_directories(aiverse_game_view INTERFACE "${PROJECT_SOURCE_DIR}/third_party/box3d/include")
target_link_libraries(aiverse_game_view PUBLIC aiverse_terrain_detail)
target_link_libraries(aiverse_game_view PUBLIC aiverse_view_visibility)
# Transitional host adapter consumes the engine View. The dependency points
# from the game module into the engine, never back into an RTS implementation.
target_link_libraries(aiverse_game_view PUBLIC AIVERSE::view)
target_link_libraries(aiverse_game_view PUBLIC aiverse_world)   # GameWaterNereid.h: NEREID manifest parsing (engine/world)
target_link_libraries(aiverse_game_view PUBLIC aiverse_fluid_render)   # GameLiquids.cpp: LIQUA liquid surfaces
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN AND NOT ANDROID AND NOT IOS)
    add_executable(aiverse_scene_history_test tests/game/scene_history.cpp)
    target_link_libraries(aiverse_scene_history_test PRIVATE aiverse_runtime aiverse_game_view aiverse_content_reader)
    add_test(NAME scene_history COMMAND aiverse_scene_history_test)
endif()

# Helper: package content + platform metadata around an executable.
include(platform/cmake/ThirdPartyNotices.cmake)

option(AIVERSE_PRECOMPILE_METAL "Precompile macOS client Metal shaders after linking (requires GUI and Metal Toolchain)" OFF)
set(AIVERSE_METAL_CONTENT_DIR "" CACHE PATH "Resolved loose content override for native client shader capture")
set(AIVERSE_METAL_CAPTURE_MAP "0" CACHE STRING "Map index for build-time Metal variant capture")

# OFF: the client is not packaged with a copy of the content (the editor's per-project build: it runs the client on
# the project folder through AIVERSE_CONTENT, and the build dir lives inside that folder).
option(AIVERSE_CLIENT_BUNDLE_CONTENT "Copy the game content next to / into the client executable" ON)

function(aiverse_package_app target)
    aiverse_package_notices(${target})
    # the editor's project file (<Title>.aiverse, legacy .aiverse) is not game content: dropped from loose dev bundles
    file(GLOB _aiverse_projfiles RELATIVE "${AIVERSE_CONTENT_DIR}" "${AIVERSE_CONTENT_DIR}/*.aiverse" "${AIVERSE_CONTENT_DIR}/*.aiverse")
    set(_aiverse_rm_exe "")
    foreach(f ${_aiverse_projfiles})
        list(APPEND _aiverse_rm_exe "$<TARGET_FILE_DIR:${target}>/content/${f}")
    endforeach()
    if(AIVERSE_PLATFORM STREQUAL "macos" OR AIVERSE_PLATFORM STREQUAL "ios")
        set_target_properties(${target} PROPERTIES
            MACOSX_BUNDLE TRUE
            OUTPUT_NAME "${AIVERSE_GAME_EXECUTABLE}"
            MACOSX_BUNDLE_BUNDLE_NAME "${AIVERSE_GAME_NAME}"
            MACOSX_BUNDLE_GUI_IDENTIFIER "${AIVERSE_GAME_ID}"
            MACOSX_BUNDLE_BUNDLE_VERSION "${AIVERSE_GAME_BUILD}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${AIVERSE_GAME_VERSION}"
            XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${AIVERSE_GAME_ID}")
        if(AIVERSE_PLATFORM STREQUAL "ios" AND AIVERSE_GEN_DIR AND EXISTS "${AIVERSE_GEN_DIR}/Assets.xcassets")
            target_sources(${target} PRIVATE "${AIVERSE_GEN_DIR}/Assets.xcassets")
            set_source_files_properties("${AIVERSE_GEN_DIR}/Assets.xcassets" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
            set_target_properties(${target} PROPERTIES XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon")
        endif()
        if(AIVERSE_PLATFORM STREQUAL "macos" AND AIVERSE_GEN_DIR AND EXISTS "${AIVERSE_GEN_DIR}/AppIcon.icns")
            target_sources(${target} PRIVATE "${AIVERSE_GEN_DIR}/AppIcon.icns")
            set_source_files_properties("${AIVERSE_GEN_DIR}/AppIcon.icns" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
        endif()
        if(AIVERSE_PLATFORM STREQUAL "ios")
            set_target_properties(${target} PROPERTIES
                MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/platform/ios/Info.plist.in"
                XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
                XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "15.0"
                XCODE_ATTRIBUTE_CODE_SIGN_STYLE "Automatic"
                XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${AIVERSE_APPLE_TEAM_ID}"
                # CocoaPods' aggregate Pods_<target>.framework is built into PODS_CONFIGURATION_BUILD_DIR, but this
                # target's BUILT_PRODUCTS_DIR is CMake's own folder: the linker has to be told where to look
                XCODE_ATTRIBUTE_FRAMEWORK_SEARCH_PATHS "$(inherited) $(PODS_CONFIGURATION_BUILD_DIR)"
                # static Swift pods (ad SDKs) pull swiftCompatibility* from the default toolchain; this app has no
                # Swift sources, and TOOLCHAIN_DIR may name another toolchain (Xcode 26: the Metal toolchain)
                XCODE_ATTRIBUTE_LIBRARY_SEARCH_PATHS "$(inherited) $(DEVELOPER_DIR)/Toolchains/XcodeDefault.xctoolchain/usr/lib/swift/$(PLATFORM_NAME) $(SDKROOT)/usr/lib/swift"
                XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "$(inherited) /usr/lib/swift @executable_path/Frameworks")
            set(res_dir "$<TARGET_BUNDLE_DIR:${target}>")
        else()
            set_target_properties(${target} PROPERTIES
                MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/platform/macos/Info.plist.in")
            set(res_dir "$<TARGET_BUNDLE_CONTENT_DIR:${target}>/Resources")
        endif()
        set(_aiverse_rm_bundle "")
        foreach(f ${_aiverse_projfiles})
            list(APPEND _aiverse_rm_bundle "${res_dir}/content/${f}")
        endforeach()
        if(IOS AND target STREQUAL "aiverse_renderbench" AND CMAKE_GENERATOR STREQUAL "Xcode" AND NOT AIVERSE_CONTENT_PACK)
            # Xcode resolves the device/simulator suffix only at build time.
            find_package(Python3 REQUIRED COMPONENTS Interpreter)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} "-DPYTHON=${Python3_EXECUTABLE}" "-DSCENE=${AIVERSE_CONTENT_DIR}" "-DASSETS=${AIVERSE_ENGINE_ASSETS}"
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/demos/museum/BundleIOS.cmake"
                VERBATIM)
        elseif(AIVERSE_PLATFORM STREQUAL "ios" AND CMAKE_GENERATOR STREQUAL "Xcode"
               AND (AIVERSE_CONTENT_PACK OR AIVERSE_CLIENT_BUNDLE_CONTENT))
            # The bundle path of an Xcode iOS target is known only at build time (device/simulator suffix):
            # platform/ios/BundleContent.cmake reads it from Xcode's environment.
            string(REPLACE ";" "|" _aiverse_rm_ios "${_aiverse_projfiles}")
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} "-DPACK=${AIVERSE_CONTENT_PACK}" "-DCONTENT=${AIVERSE_CONTENT_DIR}"
                    "-DASSETS=${AIVERSE_ENGINE_ASSETS}" "-DRM=${_aiverse_rm_ios}"
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/platform/ios/BundleContent.cmake"
                COMMENT "Bundling content" VERBATIM)
        elseif(AIVERSE_CONTENT_PACK)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory "${res_dir}/content"
                COMMAND ${CMAKE_COMMAND} -E copy "${AIVERSE_CONTENT_PACK}" "${res_dir}/content/content.rpak"
                COMMENT "Bundling content pack" VERBATIM)
        elseif(AIVERSE_CLIENT_BUNDLE_CONTENT)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory "${res_dir}"
                COMMAND ${CMAKE_COMMAND} -E copy_directory "${AIVERSE_CONTENT_DIR}" "${res_dir}/content"
                COMMAND ${CMAKE_COMMAND} -E rm -rf "${res_dir}/content/Builds" "${res_dir}/content/logs" ${_aiverse_rm_bundle}   # project outputs, project file
                COMMAND ${CMAKE_COMMAND} -E copy_directory "${AIVERSE_ENGINE_ASSETS}" "${res_dir}/content/engine"
                COMMENT "Bundling content" VERBATIM)
        endif()
        if(AIVERSE_PRECOMPILE_METAL AND AIVERSE_PLATFORM STREQUAL "macos" AND target STREQUAL "aiverse_client")
            if(AIVERSE_CONTENT_PACK)
                message(FATAL_ERROR "Precompile Metal against loose staging content before creating content.rpak")
            endif()
            find_package(Python3 COMPONENTS Interpreter REQUIRED)
            set(_metal_content "${res_dir}/content")
            if(AIVERSE_METAL_CONTENT_DIR)
                set(_metal_content "${AIVERSE_METAL_CONTENT_DIR}")
            endif()
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/metal/precompile.py"
                    --executable "$<TARGET_FILE:${target}>" --content "${_metal_content}"
                    --work-dir "${CMAKE_CURRENT_BINARY_DIR}/metal-precompile" --map "${AIVERSE_METAL_CAPTURE_MAP}"
                COMMENT "Precompiling Metal libraries and host-GPU pipelines" VERBATIM)
        endif()
    elseif(AIVERSE_PLATFORM STREQUAL "web")
        set_target_properties(${target} PROPERTIES OUTPUT_NAME "index" SUFFIX ".html")
        # WebGPU: offline-translated WGSL of the game's programs (docs/webgpu.md, W3). A file next to
        # index.html that the page fetches only when it runs on WebGPU, so WebGL2 visits download nothing
        # extra and index.data (fast startup) stays as it was.
        if(AIVERSE_WEBGPU AND AIVERSE_WEBGPU_PACK)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${AIVERSE_WEBGPU_PACK}" "$<TARGET_FILE_DIR:${target}>/shaders.wgslpack"
                VERBATIM)
        endif()
        if(AIVERSE_CONTENT_PACK)
            target_link_options(${target} PRIVATE "--preload-file=${AIVERSE_CONTENT_PACK}@/content/content.rpak")
            # index.data is written at link time: relink when only the content pack changed.
            set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${AIVERSE_CONTENT_PACK}")
        else()
            target_link_options(${target} PRIVATE
                "--preload-file=${AIVERSE_CONTENT_DIR}@/content"
                "--preload-file=${AIVERSE_ENGINE_ASSETS}@/content/engine")
            # index.data is written at link time: relink when a content file changes (#485, #486).
            # CONFIGURE_DEPENDS re-globs on every build, so added files count too.
            file(GLOB_RECURSE _aiverse_web_content CONFIGURE_DEPENDS LIST_DIRECTORIES false
                "${AIVERSE_CONTENT_DIR}/*" "${AIVERSE_ENGINE_ASSETS}/*")
            set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS ${_aiverse_web_content})
        endif()
        # Protected build, online key (docs/protected-build.md): aiversebuild generates the activation pre-js.
        if(AIVERSE_WEB_PRE_JS)
            target_link_options(${target} PRIVATE "--pre-js=${AIVERSE_WEB_PRE_JS}")
            set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${AIVERSE_WEB_PRE_JS}")
        endif()
        set(player_shell "${CMAKE_CURRENT_SOURCE_DIR}/platform/web/shell.html")
        if(NOT AIVERSE_WEB_PRE_JS)
            include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/WebPlayerShell.cmake")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${player_shell}")
            aiverse_web_player_shell("${player_shell}" "${CMAKE_CURRENT_BINARY_DIR}/${target}-shell.html")
            set(player_shell "${CMAKE_CURRENT_BINARY_DIR}/${target}-shell.html")
        endif()
        target_link_options(${target} PRIVATE "--shell-file=${player_shell}")
        set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${player_shell}")
    elseif(AIVERSE_PLATFORM STREQUAL "windows" OR AIVERSE_PLATFORM STREQUAL "linux")
        set_target_properties(${target} PROPERTIES OUTPUT_NAME "${AIVERSE_GAME_EXECUTABLE}")
        if(WIN32)
            set_target_properties(${target} PROPERTIES WIN32_EXECUTABLE TRUE)
        endif()
        if(AIVERSE_CONTENT_PACK)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${target}>/content"
                COMMAND ${CMAKE_COMMAND} -E copy "${AIVERSE_CONTENT_PACK}" "$<TARGET_FILE_DIR:${target}>/content/content.rpak"
                COMMENT "Copying content pack next to the executable")
        elseif(AIVERSE_CLIENT_BUNDLE_CONTENT)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_directory "${AIVERSE_CONTENT_DIR}" "$<TARGET_FILE_DIR:${target}>/content"
                COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_FILE_DIR:${target}>/content/Builds" "$<TARGET_FILE_DIR:${target}>/content/logs" ${_aiverse_rm_exe}   # project outputs, .aiverse
                COMMAND ${CMAKE_COMMAND} -E copy_directory "${AIVERSE_ENGINE_ASSETS}" "$<TARGET_FILE_DIR:${target}>/content/engine"
                COMMENT "Copying content next to the executable")
        endif()
    endif()
endfunction()

# AIVERSE_SCENE_CLIENT=ON (aiversebuild: explicit game.json "module": "scene" only): the packaged
# client is apps/client/SceneMain.cpp on the platform runtime only - no simulation, renderer, UI,
# scripting or audio. AIVERSE_GAME_CLIENT_TARGETS lists the targets that receive the GameClient
# sources and libraries below; it is empty for the scene client.
option(AIVERSE_SCENE_CLIENT "Package the minimal scene client instead of the game client" OFF)
if(AIVERSE_SCENE_CLIENT AND (AIVERSE_BUILD_TESTS OR AIVERSE_BUILD_STUDIO_HTML5))
    message(FATAL_ERROR "AIVERSE_SCENE_CLIENT=ON is for packaged clients only; turn off the editor, tests and HTML5 Studio")
endif()
if(AIVERSE_SCENE_CLIENT)
    set(AIVERSE_GAME_CLIENT_TARGETS "")
    set(_aiverse_client_entry apps/client/SceneMain.cpp)
else()
    set(AIVERSE_GAME_CLIENT_TARGETS aiverse_client main)
    set(_aiverse_client_entry apps/client/main.cpp)
endif()
if(AIVERSE_BUILD_CLIENT)
    if(AIVERSE_SCENE_CLIENT AND AIVERSE_PLATFORM STREQUAL "android")
        add_library(main SHARED ${_aiverse_client_entry})
        target_link_libraries(main PRIVATE aiverse_client_runtime)
        set_target_properties(main PROPERTIES LINK_FLAGS "-u ANativeActivity_onCreate")
        aiverse_package_notices(main)
        set(AIVERSE_CLIENT_TARGET main)
    elseif(AIVERSE_SCENE_CLIENT)
        add_executable(aiverse_client ${_aiverse_client_entry})
        target_link_libraries(aiverse_client PRIVATE aiverse_client_runtime)
        aiverse_package_app(aiverse_client)
        set(AIVERSE_CLIENT_TARGET aiverse_client)
    elseif(AIVERSE_PLATFORM STREQUAL "android")
        add_library(main SHARED apps/client/main.cpp)
        target_link_libraries(main PRIVATE aiverse_client_runtime aiverse_game_view aiverse_i18n AIVERSE::InputFlow)
        # Android game client is SHARED, not covered by the executable host scan.
        target_link_libraries(main PRIVATE AIVERSE::native_modules)
        target_link_libraries(main PRIVATE aiverse_game_audio)
        # Keep ANativeActivity_onCreate from the glue library.
        set_target_properties(main PROPERTIES LINK_FLAGS "-u ANativeActivity_onCreate")
        aiverse_package_notices(main)
        set(AIVERSE_CLIENT_TARGET main)
    else()
        add_executable(aiverse_client apps/client/main.cpp)
        target_link_libraries(aiverse_client PRIVATE aiverse_client_runtime aiverse_game_view aiverse_i18n AIVERSE::InputFlow)
        target_link_libraries(aiverse_client PRIVATE aiverse_game_audio)
        aiverse_package_app(aiverse_client)
        set(AIVERSE_CLIENT_TARGET aiverse_client)
        if(NOT EMSCRIPTEN)   # web builds ship to the site: never embed the local source path in index.wasm
                target_compile_definitions(aiverse_client PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")   # actor / voxel hosts: engine dir in a dev build
        endif()
        # actor (first / third person) and voxel projects run in the same client (apps/client/main.cpp dispatches
        # on game.json "module"); their hosts are added in engine/actor and games/voxel-sandbox/native (aiverse_client_hosts)
    endif()
    if(AIVERSE_BRIDGE_ORIGIN OR AIVERSE_BRIDGE_BUILD OR AIVERSE_BRIDGE_PROJECT)
        if(AIVERSE_SCENE_CLIENT)
            message(FATAL_ERROR "Agent Bridge requires the regular game host; scene host adapter pending")
        endif()
        string(LENGTH "${AIVERSE_BRIDGE_BUILD}" bridge_build_len)
        string(LENGTH "${AIVERSE_BRIDGE_PROJECT}" bridge_project_len)
        if(NOT AIVERSE_BRIDGE_ORIGIN MATCHES "^https://[A-Za-z0-9][A-Za-z0-9.-]*(:[0-9]+)?$" OR
           NOT AIVERSE_BRIDGE_BUILD MATCHES "^[0-9a-f]+$" OR NOT bridge_build_len EQUAL 40 OR
           NOT AIVERSE_BRIDGE_PROJECT MATCHES "^[0-9a-f]+$" OR NOT bridge_project_len EQUAL 64)
            message(FATAL_ERROR "Invalid Agent Bridge identity")
        endif()
        target_compile_definitions(${AIVERSE_CLIENT_TARGET} PRIVATE
            "$<$<OR:$<CONFIG:Debug>,$<BOOL:${AIVERSE_MARKUP_RELEASE}>>:AIVERSE_BRIDGE_ORIGIN=\"${AIVERSE_BRIDGE_ORIGIN}\">"
            "$<$<OR:$<CONFIG:Debug>,$<BOOL:${AIVERSE_MARKUP_RELEASE}>>:AIVERSE_BRIDGE_BUILD=\"${AIVERSE_BRIDGE_BUILD}\">"
            "$<$<OR:$<CONFIG:Debug>,$<BOOL:${AIVERSE_MARKUP_RELEASE}>>:AIVERSE_BRIDGE_PROJECT=\"${AIVERSE_BRIDGE_PROJECT}\">")
        target_link_libraries(${AIVERSE_CLIENT_TARGET} PRIVATE "$<$<OR:$<CONFIG:Debug>,$<BOOL:${AIVERSE_MARKUP_RELEASE}>>:aiverse_meta_codec>")
    endif()
    # Mach-O keeps otherwise unused functions from directly linked client
    # objects unless dead stripping is requested explicitly. Static archives
    # above select translation units; this also removes unreachable sections.
    if(AIVERSE_PLATFORM STREQUAL "macos" OR AIVERSE_PLATFORM STREQUAL "ios")
        target_link_options(aiverse_client PRIVATE "LINKER:-dead_strip")
    endif()
    # Native plugins (platforms agent): C++ / Objective-C++ sources compiled into the game itself,
    # so AIVERSE_PLUGIN(...) static registration is never dropped by the linker.
    if(AIVERSE_PLUGIN_SOURCES)
        target_sources(${AIVERSE_CLIENT_TARGET} PRIVATE ${AIVERSE_PLUGIN_SOURCES})
        if(APPLE)
            foreach(src ${AIVERSE_PLUGIN_SOURCES})
                if(src MATCHES "\\.(m|mm)$")
                    set_source_files_properties(${src} PROPERTIES COMPILE_FLAGS "-fobjc-arc")
                endif()
            endforeach()
        endif()
    endif()
    foreach(fw ${AIVERSE_PLUGIN_FRAMEWORKS})
        target_link_libraries(${AIVERSE_CLIENT_TARGET} PRIVATE "-framework ${fw}")
    endforeach()
    # Desktop SDKs the developer installs (e.g. Steamworks): headers, import libraries, and shared
    # libraries copied next to the executable (rpath $ORIGIN / @loader_path finds them there).
    if(AIVERSE_PLUGIN_INCLUDE_DIRS)
        target_include_directories(${AIVERSE_CLIENT_TARGET} SYSTEM PRIVATE ${AIVERSE_PLUGIN_INCLUDE_DIRS})
    endif()
    if(AIVERSE_PLUGIN_LIBRARIES)
        target_link_libraries(${AIVERSE_CLIENT_TARGET} PRIVATE ${AIVERSE_PLUGIN_LIBRARIES})
    endif()
    if(AIVERSE_PLUGIN_RUNTIME_FILES)
        add_custom_command(TARGET ${AIVERSE_CLIENT_TARGET} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${AIVERSE_PLUGIN_RUNTIME_FILES} "$<TARGET_FILE_DIR:${AIVERSE_CLIENT_TARGET}>")
        if(UNIX AND NOT APPLE)
            set_target_properties(${AIVERSE_CLIENT_TARGET} PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
        elseif(APPLE)
            set_target_properties(${AIVERSE_CLIENT_TARGET} PROPERTIES BUILD_RPATH "@loader_path" INSTALL_RPATH "@loader_path")
        endif()
    endif()
endif()

# ---------------------------------------------------------------------------
# Light baker (agent-lightbake): offline CPU path tracer (BVH, threads) for lightmaps + light probes,
# automatic lightmap UVs (xatlas, MIT), bake folder writer. Host only: editor, MCP, tests.
# ---------------------------------------------------------------------------
if(AIVERSE_BUILD_TOOLS OR AIVERSE_BUILD_TESTS OR AIVERSE_BUILD_STUDIO_HTML5)
    find_package(Threads REQUIRED)
    add_library(aiverse_xatlas STATIC third_party/xatlas/xatlas.cpp)
    target_include_directories(aiverse_xatlas PUBLIC third_party/xatlas)
    if(NOT MSVC)
        target_compile_options(aiverse_xatlas PRIVATE -w)
    endif()
    add_library(aiverse_bake STATIC engine/bake/Baker.cpp engine/bake/BakerProbes.cpp
        engine/bake/BakeScene.cpp engine/bake/CapturedBake.cpp engine/bake/LightmapUnwrap.cpp engine/bake/LightmapWrite.cpp engine/bake/Denoise.cpp)
    target_link_libraries(aiverse_bake PUBLIC aiverse_models aiverse_xatlas Threads::Threads)
    target_include_directories(aiverse_bake PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_bake_tests tests/bake/bake_tests.cpp)
    target_link_libraries(aiverse_bake_tests PRIVATE aiverse_bake aiverse_models aiverse_zstd_dec)
    target_compile_definitions(aiverse_bake_tests PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    add_test(NAME bake_tests COMMAND aiverse_bake_tests)
    if(APPLE AND NOT CMAKE_CROSSCOMPILING AND CMAKE_OBJCXX_COMPILER)
        add_executable(aiverse_bake_metal_variants tests/bake/metal_variants.mm)
        target_include_directories(aiverse_bake_metal_variants PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_options(aiverse_bake_metal_variants PRIVATE -fobjc-arc)
        target_link_libraries(aiverse_bake_metal_variants PRIVATE "-framework Foundation" "-framework Metal")
        add_test(NAME bake_metal_variants COMMAND aiverse_bake_metal_variants)
        set_tests_properties(bake_metal_variants PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()

if(AIVERSE_BUILD_TOOLS OR AIVERSE_BUILD_STUDIO_HTML5)
    # Editor core: project/map documents and the operation registry shared by the editor and aiversemcp.
    add_library(aiverse_editor_core STATIC apps/editor/core/MapDoc.cpp apps/editor/core/MapDocPlanet.cpp apps/editor/core/Workspace.cpp apps/editor/core/StudioPlayTools.cpp apps/editor/core/Net.cpp apps/editor/core/McpInstall.cpp apps/editor/core/Projects.cpp
    apps/editor/core/DataOps.cpp apps/editor/core/BalanceOps.cpp apps/editor/core/NumberOps.cpp apps/editor/core/HapticsOps.cpp apps/editor/core/NeuralModelOps.cpp apps/editor/core/XrOps.cpp apps/editor/core/ShellCommand.cpp
    apps/editor/core/SimTools.cpp apps/editor/core/ScenarioOps.cpp apps/editor/core/SchemaOps.cpp apps/editor/core/PruneOps.cpp apps/editor/core/CampaignOps.cpp apps/editor/core/StrategicOps.cpp
    apps/editor/core/ToolchainOps.cpp apps/editor/core/CloudBuildOps.cpp apps/editor/core/WorldInspect.cpp)   # scenario_run, rules_lint, rules_schema keys
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_game aiverse_pack) # Studio history uses shared SHA-256
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/ProjectFileEdits.cpp apps/editor/core/ProjectHistoryPersistence.cpp apps/editor/core/MapHistoryPersistence.cpp)
    target_link_libraries(aiverse_editor_core PUBLIC AIVERSE::lib_nereid_water)   # erosion zone ops (NereidErosion soils)
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_i18n)   # editor messages (editorText)
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_postfx_data)   # postfx_* ops (postfx agent)
    target_link_libraries(aiverse_editor_core PRIVATE AIVERSE::lib_work_budget)
    target_link_libraries(aiverse_editor_core PRIVATE AIVERSE::lib_prestige_layers)   # number_format_preview, prestige_preview (NumberOps)
    target_link_libraries(aiverse_editor_core PUBLIC AIVERSE::lib_behavior) # AI authoring and native Studio diagnostics
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/PrismaOps.cpp)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/LightBakeOps.cpp)   # lightbake_* ops (agent-lightbake)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/HumanCreatorOps.cpp)   # human_* ops (VIVID Human Creator)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/BuildingBridgeOps.cpp) # building_* and bridge_* ops
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/BuildingModuleOps.cpp) # building_module_* (runtime functional modules)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/LockstepOps.cpp)       # lockstep_* (engine/net/lockstep)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/OnlineOps.cpp)         # online_* (engine/net/online)
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_online_lua)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/ModsOps.cpp)           # mods_* (engine/mods, player mods)
    target_link_libraries(aiverse_editor_core PRIVATE aiverse_mods)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/SoundGenOps.cpp)       # audio_generate_* (engine/audio/gen)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/SpeechOps.cpp)         # speech_* (VOCE, docs/speech.md)
    target_link_libraries(aiverse_editor_core PRIVATE aiverse_speech_neural)          # speech_preview of "neural" voices
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/VoiceOps.cpp)          # voice_* (docs/voice-chat.md)
    target_link_libraries(aiverse_editor_core PRIVATE aiverse_voice)
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_audio)
    target_link_libraries(aiverse_editor_core PRIVATE aiverse_neural)   # neural_* ops (SYNAPSE)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/PlaytestOps.cpp)       # playtest_* (engine/playtest, docs/playtest.md)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/MapCollab.cpp apps/editor/core/MapCollabSession.cpp apps/editor/core/MapCollabPresence.cpp apps/editor/core/MapCollabFiles.cpp apps/editor/core/MapCollabJournal.cpp)   # map as a COLLAB document (docs/collab.md)
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_collab)
    if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
        add_executable(aiverse_collab_studio_tests tests/collab/collab_studio_map_tests.cpp)
        target_link_libraries(aiverse_collab_studio_tests PRIVATE aiverse_editor_core)
        add_test(NAME collab_studio_tests COMMAND aiverse_collab_studio_tests)
    endif()
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/TimeTravelOps.cpp)     # timetravel_* (engine/net/lockstep/TimeTravel.h)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/LiquaOps.cpp)          # liqua_* (engine/fluid)
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_net)
    target_link_libraries(aiverse_editor_core PRIVATE aiverse_models)
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_vivid_human)
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_bake)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/NativeBuild.cpp apps/editor/core/NativeBuildOps.cpp)   # per-project editor build with the project's C++ modules
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_terrain_detail)
    target_include_directories(aiverse_editor_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    if(TARGET aiverse_battle_load)   # battle_net_simulate (agent-net-mobile)
        target_sources(aiverse_editor_core PRIVATE apps/editor/core/BattleNetOps.cpp)
        target_link_libraries(aiverse_editor_core PUBLIC aiverse_battle_load)
        target_compile_definitions(aiverse_editor_core PRIVATE AIVERSE_BATTLE_OPS=1)
    endif()
    if(WIN32)
        target_link_libraries(aiverse_editor_core PUBLIC ws2_32)
    endif()
endif()

# ---------------------------------------------------------------------------
# Build-time audio compression (host tools and tests only; games just decode): IMA ADPCM and
# OGG Vorbis encoders (libvorbis, BSD), profiles from audio.json, used by aiversebuild per target.
# ---------------------------------------------------------------------------
if(AIVERSE_BUILD_TOOLS OR AIVERSE_BUILD_TESTS)
    add_library(aiverse_vorbisenc STATIC
        third_party/vorbis/src/ogg/bitwise.c third_party/vorbis/src/ogg/framing.c
        third_party/vorbis/src/vorbis/analysis.c third_party/vorbis/src/vorbis/bitrate.c third_party/vorbis/src/vorbis/block.c third_party/vorbis/src/vorbis/codebook.c third_party/vorbis/src/vorbis/envelope.c third_party/vorbis/src/vorbis/floor0.c third_party/vorbis/src/vorbis/floor1.c third_party/vorbis/src/vorbis/info.c third_party/vorbis/src/vorbis/lookup.c third_party/vorbis/src/vorbis/lpc.c third_party/vorbis/src/vorbis/lsp.c third_party/vorbis/src/vorbis/mapping0.c third_party/vorbis/src/vorbis/mdct.c third_party/vorbis/src/vorbis/psy.c third_party/vorbis/src/vorbis/registry.c third_party/vorbis/src/vorbis/res0.c third_party/vorbis/src/vorbis/sharedbook.c third_party/vorbis/src/vorbis/smallft.c third_party/vorbis/src/vorbis/synthesis.c third_party/vorbis/src/vorbis/vorbisenc.c third_party/vorbis/src/vorbis/window.c)
    target_include_directories(aiverse_vorbisenc PUBLIC third_party/vorbis/include PRIVATE third_party/vorbis/src/vorbis)
    target_compile_options(aiverse_vorbisenc PRIVATE $<IF:$<BOOL:${MSVC}>,/w,-w>)
    if(NOT MSVC)
        target_link_libraries(aiverse_vorbisenc PUBLIC m)
    endif()
    add_library(aiverse_audiopack STATIC tools/audiopack/AudioPack.cpp)
    target_link_libraries(aiverse_audiopack PUBLIC aiverse_audio aiverse_vorbisenc)
    add_executable(aiverse_audiopack_tool tools/audiopack/main.cpp)
    set_target_properties(aiverse_audiopack_tool PROPERTIES OUTPUT_NAME aiverse_audiopack)
    target_link_libraries(aiverse_audiopack_tool PRIVATE aiverse_audiopack)
endif()

# build/project-migrate-5 (docs/api-versioning.md): project migration to the current API major, shared by
# aiversebuild --migrate and the MCP / Studio operation project_migrate.
# Game-only source exports omit host tools, including tools/migrate.
if(AIVERSE_BUILD_TOOLS OR AIVERSE_BUILD_TESTS OR TARGET aiverse_editor_core)
    add_library(aiverse_project_migrate STATIC tools/migrate/ProjectMigrate.cpp)
    target_link_libraries(aiverse_project_migrate PUBLIC aiverse_engine)
    target_compile_features(aiverse_project_migrate PUBLIC cxx_std_20)
endif()

if(AIVERSE_BUILD_TOOLS)
    add_executable(aiversebuild tools/aiversebuild/main.cpp tools/aiversebuild/FileRules.cpp tools/aiversebuild/Plugins.cpp)
    target_sources(aiversebuild PRIVATE tools/aiversebuild/TextureCompress.cpp)   # agent-unity-materials: ASTC packaging
    target_sources(aiversebuild PRIVATE tools/aiversebuild/Toolchains.cpp tools/aiversebuild/ToolchainInstall.cpp)   # toolchains agent
    target_link_libraries(aiversebuild PRIVATE aiverse_engine aiverse_pack_writer aiverse_audiopack aiverse_plugins aiverse_project_migrate)
    set_property(SOURCE tools/aiversebuild/main.cpp APPEND PROPERTY COMPILE_DEFINITIONS "AIVERSE_ENGINE_VERSION=\"${PROJECT_VERSION}\"")
    add_executable(assetpipe tools/assetpipe/main.cpp)
    target_link_libraries(assetpipe PRIVATE aiverse_pack_writer)
    target_compile_definitions(assetpipe PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    target_compile_definitions(aiversebuild PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
endif()

if(AIVERSE_BUILD_TOOLS OR AIVERSE_BUILD_STUDIO_HTML5)
    # MCP server for AI agents: drives the running editor live, or edits project files directly.
    add_executable(aiversemcp tools/mcp/main.cpp)
    target_link_libraries(aiversemcp PRIVATE aiverse_editor_core)
    target_compile_definitions(aiversemcp PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
endif()

# PULSE is a host-side observer. Standalone consumers need only the public header.
add_library(aiverse_pulse INTERFACE)
add_library(AIVERSE::Pulse ALIAS aiverse_pulse)
target_include_directories(aiverse_pulse INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(aiverse_pulse INTERFACE cxx_std_20)
if(AIVERSE_BUILD_TESTS AND AIVERSE_DESKTOP)
    foreach(part recorder client route recovery source match)
        add_executable(aiverse_pulse_${part}_test tests/pulse/${part}.cpp)
        target_link_libraries(aiverse_pulse_${part}_test PRIVATE AIVERSE::Pulse)
        add_test(NAME pulse_${part} COMMAND aiverse_pulse_${part}_test)
    endforeach()
    target_link_libraries(aiverse_pulse_match_test PRIVATE aiverse_engine aiverse_pack)
    target_link_libraries(aiverse_pulse_source_test PRIVATE aiverse_lua aiverse_engine)
    set_tests_properties(pulse_source PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    target_sources(aiverse_pulse_route_test PRIVATE engine/platform/PluginJson.cpp)
    option(AIVERSE_PULSE_GPU_TESTS "Run opt-in PULSE offscreen device timing tests" OFF)
    if(AIVERSE_PULSE_GPU_TESTS AND AIVERSE_PLATFORM MATCHES "^(linux|macos)$")
        add_executable(aiverse_pulse_gl_device tests/pulse/gl_device.cpp
            engine/gfx/gl/GfxGL.cpp engine/platform/PluginJson.cpp)
        target_link_libraries(aiverse_pulse_gl_device PRIVATE AIVERSE::Pulse)
        add_test(NAME pulse_gl_device COMMAND aiverse_pulse_gl_device)
        set_tests_properties(pulse_gl_device PROPERTIES LABELS GPU TIMEOUT 60)
        if(APPLE)
            target_link_libraries(aiverse_pulse_gl_device PRIVATE "-framework OpenGL")
        else()
            target_link_libraries(aiverse_pulse_gl_device PRIVATE EGL GLESv2)
            set_tests_properties(pulse_gl_device PROPERTIES ENVIRONMENT "EGL_PLATFORM=surfaceless;AIVERSE_GLES_GPU_TIMING=1")
            if(TARGET aiverse_gfx_vulkan)
                add_executable(aiverse_pulse_vulkan_device tests/pulse/vulkan_device.cpp engine/platform/PluginJson.cpp)
                target_link_libraries(aiverse_pulse_vulkan_device PRIVATE AIVERSE::Pulse aiverse_gfx_vulkan)
                add_test(NAME pulse_vulkan_device COMMAND aiverse_pulse_vulkan_device)
                set_tests_properties(pulse_vulkan_device PROPERTIES LABELS GPU TIMEOUT 60)
            endif()
        endif()
    endif()
    if(Python3_Interpreter_FOUND)
        foreach(part survey regression reproduce resolve diagnose baseline overhead autotune)
            add_test(NAME pulse_${part} COMMAND "${Python3_EXECUTABLE}" -B
                     "${CMAKE_CURRENT_SOURCE_DIR}/tests/pulse/test_${part}.py")
        endforeach()
        add_test(NAME pulse_experiment COMMAND "${Python3_EXECUTABLE}" -B
                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/pulse/test_experiment.py")
        add_test(NAME pulse_analysis COMMAND "${Python3_EXECUTABLE}" -B
                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/pulse/test_analysis.py")
        add_test(NAME pulse_pipeline COMMAND "${Python3_EXECUTABLE}" -B
                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/pulse/pipeline.py" $<TARGET_FILE:aiverse_pulse_recorder_test>)
        if(TARGET aiversemcp)
            add_test(NAME pulse_mcp COMMAND "${Python3_EXECUTABLE}" -B
                     "${CMAKE_CURRENT_SOURCE_DIR}/tests/pulse/pipeline.py" $<TARGET_FILE:aiverse_pulse_recorder_test>
                     $<TARGET_FILE:aiversemcp>)
        endif()
    endif()
endif()

# Model converter (models agent): formats the runtime does not read -> glTF sidecars (assimp, BSD-3).
# Host only. AIVERSE_ASSIMP=ON uses an installed assimp (find_package) or downloads v5.4.3 from GitHub
# at configure time (AIVERSE_FETCH_ASSIMP); OFF keeps the tools working with pre-converted sidecars.
if(AIVERSE_BUILD_TOOLS)
    option(AIVERSE_ASSIMP "Model converter (modelconv, aiversebuild) built with assimp" OFF)
    option(AIVERSE_FETCH_ASSIMP "Download assimp when AIVERSE_ASSIMP=ON and no installed one is found" ON)
    add_library(aiverse_modelconv STATIC tools/models/ModelConvert.cpp)
    target_link_libraries(aiverse_modelconv PUBLIC aiverse_pack_writer)
    if(AIVERSE_ASSIMP)
        find_package(assimp CONFIG QUIET)
        if(NOT assimp_FOUND AND AIVERSE_FETCH_ASSIMP)
            include(FetchContent)
            set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
            set(ASSIMP_BUILD_ASSIMP_TOOLS OFF CACHE BOOL "" FORCE)
            set(ASSIMP_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
            set(ASSIMP_INSTALL OFF CACHE BOOL "" FORCE)
            set(ASSIMP_BUILD_ALL_EXPORTERS_BY_DEFAULT OFF CACHE BOOL "" FORCE)
            set(ASSIMP_BUILD_GLTF_EXPORTER ON CACHE BOOL "" FORCE)
            set(ASSIMP_BUILD_USD_IMPORTER OFF CACHE BOOL "" FORCE)
            set(ASSIMP_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
            set(ASSIMP_BUILD_ZLIB ON CACHE BOOL "" FORCE)
            set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
            FetchContent_Declare(assimp GIT_REPOSITORY https://github.com/assimp/assimp.git GIT_TAG v5.4.3 GIT_SHALLOW TRUE)
            FetchContent_MakeAvailable(assimp)
        endif()
        if(TARGET assimp::assimp)
            target_link_libraries(aiverse_modelconv PRIVATE assimp::assimp)
        elseif(TARGET assimp)
            target_link_libraries(aiverse_modelconv PRIVATE assimp)
        else()
            message(FATAL_ERROR "AIVERSE_ASSIMP=ON: assimp not found (install it or allow AIVERSE_FETCH_ASSIMP)")
        endif()
        target_compile_definitions(aiverse_modelconv PRIVATE AIVERSE_HAVE_ASSIMP=1)
    endif()
    add_executable(modelconv tools/models/modelconv.cpp)
    target_link_libraries(modelconv PRIVATE aiverse_modelconv aiverse_models)
    target_link_libraries(aiversebuild PRIVATE aiverse_modelconv)
endif()

# Native Windows offscreen targets for engine integration and render probes.
if(WIN32)
    add_library(aiverse_gfx_direct3d STATIC engine/gfx/d3d/Direct3D.cpp engine/gfx/d3d/GfxDirect3D.cpp)
    target_include_directories(aiverse_gfx_direct3d PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_gfx_direct3d PRIVATE d3d11 d3d9 user32 d3dcompiler)
    if(AIVERSE_BUILD_TESTS)
        add_executable(aiverse_direct3d_device_tests tests/render/direct3d_device.cpp)
        target_link_libraries(aiverse_direct3d_device_tests PRIVATE aiverse_gfx_direct3d d3dcompiler)
        add_test(NAME render_direct3d11_warp COMMAND aiverse_direct3d_device_tests 11)
        add_test(NAME render_direct3d9_hal COMMAND aiverse_direct3d_device_tests 9)
        add_executable(aiverse_direct3d_rhi_tests tests/render/direct3d_rhi.cpp)
        target_link_libraries(aiverse_direct3d_rhi_tests PRIVATE aiverse_gfx_direct3d)
        add_test(NAME render_direct3d11_rhi COMMAND aiverse_direct3d_rhi_tests 11)
        add_test(NAME render_direct3d9_rhi COMMAND aiverse_direct3d_rhi_tests 9)
        add_test(NAME render_direct3d11_window COMMAND aiverse_direct3d_rhi_tests 11 --window)
        add_test(NAME render_direct3d9_window COMMAND aiverse_direct3d_rhi_tests 9 --window)
        set_tests_properties(render_direct3d9_hal render_direct3d9_rhi render_direct3d9_window render_direct3d11_window PROPERTIES LABELS "GPU")
    endif()
endif()

# Self-contained headless software device. Native consumers opt in explicitly.
add_library(aiverse_gfx_cpu STATIC engine/gfx/cpu/GfxCpu.cpp)
target_include_directories(aiverse_gfx_cpu PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
if(AIVERSE_BUILD_TESTS)   # ray tracing CPU contracts (instances, BLAS cache, masks, userId), no GPU
    add_executable(aiverse_rt_scene_contract_tests tests/render/rt_scene_contract.cpp engine/render/RtScene.cpp)
    target_link_libraries(aiverse_rt_scene_contract_tests PRIVATE aiverse_gfx_cpu)
    add_test(NAME rt_scene_contract COMMAND aiverse_rt_scene_contract_tests)
    set_tests_properties(rt_scene_contract PROPERTIES LABELS "Render")
endif()
if((AIVERSE_BUILD_TOOLS OR AIVERSE_BUILD_RENDER_SDK) AND AIVERSE_DESKTOP)
    add_library(aiverse_headless_model_frame STATIC engine/render/HeadlessModelFrame.cpp)
    target_link_libraries(aiverse_headless_model_frame PUBLIC aiverse_models PRIVATE aiverse_gfx_cpu aiverse_zstd_dec)
    if(WIN32)
        target_link_libraries(aiverse_headless_model_frame PRIVATE aiverse_gfx_direct3d)
    endif()
endif()
if(AIVERSE_BUILD_TOOLS AND AIVERSE_DESKTOP)
    add_executable(aiverse_cpu_capture apps/modelview/cpu_capture.cpp)
    add_library(aiverse_headless_model_capture STATIC apps/modelview/HeadlessModelCapture.cpp)
    target_link_libraries(aiverse_headless_model_capture PRIVATE aiverse_headless_model_frame)
    target_link_libraries(aiverse_cpu_capture PRIVATE aiverse_headless_model_capture)
endif()
if(AIVERSE_BUILD_RENDER_SDK)
    add_subdirectory(sdk/render)
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_cpu_device_tests tests/render/cpu_device.cpp)
    target_link_libraries(aiverse_cpu_device_tests PRIVATE aiverse_gfx_cpu)
    add_test(NAME render_cpu_device COMMAND aiverse_cpu_device_tests)
    if(TARGET aiverse_cpu_capture AND Python3_Interpreter_FOUND AND AIVERSE_OBJ)
        add_test(NAME render_cpu_textured_model
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/render/headless_model_capture.py $<TARGET_FILE:aiverse_cpu_capture>)
    endif()
endif()

# Exported game sources omit the optional desktop examples.
if(AIVERSE_DESKTOP AND EXISTS "${PROJECT_SOURCE_DIR}/demos/transmute/NativeHost.cpp")
    add_executable(aiverse_transmute_native EXCLUDE_FROM_ALL
        demos/transmute/NativeHost.cpp demos/transmute/Scene.cpp demos/transmute/main.cpp)
    target_compile_definitions(aiverse_transmute_native PRIVATE TRANSMUTE_NATIVE_WINDOW=1)
    target_link_libraries(aiverse_transmute_native PRIVATE
        aiverse_runtime aiverse_world AIVERSE::InputFlow AIVERSE::lib_transmute)
endif()

# Model viewer (models agent): models, materials, clips and quality tiers as the game renders them.
if(AIVERSE_BUILD_TOOLS AND AIVERSE_DESKTOP)
    add_executable(aiverse_modelview
        apps/modelview/main.cpp apps/modelview/Gallery.cpp
        apps/modelview/NativeScenePreview.cpp
        $<TARGET_OBJECTS:aiverse_runtime>)
    target_link_libraries(aiverse_modelview PRIVATE aiverse_headless_model_capture aiverse_runtime aiverse_game_view AIVERSE::View AIVERSE::libraries)
endif()

# Catalog preview (docs/packages.md § Web viewer): materials / models of catalog packages through
# Renderer3D. Web: the website's catalog/viewer page (own shell, files fetched by the page into /view);
# desktop: the same viewer for checks and screenshots (--src <view folder>).
option(AIVERSE_BUILD_CATALOGVIEW "Build the package catalog preview (web page / desktop)" OFF)
if(AIVERSE_BUILD_CATALOGVIEW AND (AIVERSE_DESKTOP OR EMSCRIPTEN))
    add_executable(aiverse_catalogview apps/catalogview/main.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_link_libraries(aiverse_catalogview PRIVATE aiverse_runtime AIVERSE::View)
    if(EMSCRIPTEN)
        set_target_properties(aiverse_catalogview PROPERTIES OUTPUT_NAME "index" SUFFIX ".html")
        target_link_options(aiverse_catalogview PRIVATE
            "--shell-file=${CMAKE_CURRENT_SOURCE_DIR}/apps/catalogview/shell.html"
            "-sFORCE_FILESYSTEM=1"
            "-sEXPORTED_FUNCTIONS=['_main','_cv_select','_cv_shape','_cv_lod','_cv_wire','_cv_clusters','_cv_zoom','_cv_bsp_layers']"
            "-sEXPORTED_RUNTIME_METHODS=['FS','ccall','UTF8ToString']")
        set_property(TARGET aiverse_catalogview APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/apps/catalogview/shell.html")
    endif()
endif()

if(AIVERSE_BUILD_TOOLS)
    add_executable(aiverse_i18n_tool tools/i18n/main.cpp)
    set_target_properties(aiverse_i18n_tool PROPERTIES OUTPUT_NAME aiverse_i18n)
    target_link_libraries(aiverse_i18n_tool PRIVATE aiverse_i18n_tables)
    target_compile_definitions(aiverse_i18n_tool PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
endif()

# A narrow acceptance executable may link the packaged archive without
# enabling the full headless runner or relaxing any OFF-mode admission rule.
option(AIVERSE_BUILD_GAMECORE_MODULE_PARITY "Build native packaged GameCore acceptance probe" OFF)
if(AIVERSE_BUILD_GAMECORE_MODULE_PARITY)
    if(NOT AIVERSE_DESKTOP OR EMSCRIPTEN)
        message(FATAL_ERROR "GameCore module parity probe requires native desktop")
    endif()
    add_executable(aiverse_gamecore_module_parity tests/build/gamecore_module_parity.cpp)
    target_link_libraries(aiverse_gamecore_module_parity PRIVATE aiverse_game)
endif()

if(AIVERSE_BUILD_HEADLESS)
    add_executable(aiverse_headless apps/headless/main.cpp)
    target_link_libraries(aiverse_headless PRIVATE aiverse_game aiverse_net)   # aiverse_net: lockstep desync reports
    if(UNIX AND NOT EMSCRIPTEN AND NOT ANDROID AND NOT IOS)
        add_executable(aiverse_community_llm_host
            apps/headless/CommunityLlmHost.cpp
            examples/native/universal_ai_gather/native/GatherModule.cpp)
        target_link_libraries(aiverse_community_llm_host PRIVATE aiverse_game AIVERSE::lib_behavior)
    endif()
endif()

if(AIVERSE_BUILD_SERVER)
    add_executable(aiverse_server apps/server/main.cpp)
    target_link_libraries(aiverse_server PRIVATE aiverse_net_game)
    add_executable(aiverse_netbot apps/netbot/main.cpp)
    target_link_libraries(aiverse_netbot PRIVATE aiverse_net_game aiverse_i18n)
endif()
# Hosted battles (agent-net-mobile): battle tool (the load harness library is defined next to aiverse_net_server).
# The persistent city server (docs/city-server.md): one authoritative simulation, clients get what is near them.
add_library(aiverse_net_city STATIC engine/net/city/CityNet.cpp engine/net/city/CityMirror.cpp)
target_link_libraries(aiverse_net_city PUBLIC aiverse_net aiverse_game)
target_include_directories(aiverse_net_city PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
add_library(aiverse_net_city_meta STATIC engine/net/city/CityMeta.cpp)   # accounts in the meta service (module "world")
target_link_libraries(aiverse_net_city_meta PUBLIC aiverse_net_city aiverse::meta AIVERSE::meta_world)
if(AIVERSE_BUILD_SERVER)
    add_executable(aiverse_city apps/city/main.cpp)
    target_link_libraries(aiverse_city PRIVATE aiverse_net_city aiverse_net_city_meta)
endif()

if(AIVERSE_BUILD_SERVER AND TARGET aiverse_battle_load)
    add_executable(aiverse_battle apps/battle/main.cpp)
    target_link_libraries(aiverse_battle PRIVATE aiverse_battle_load aiverse_battle_units)
endif()

if(AIVERSE_BUILD_TESTS)
    enable_testing()
    add_executable(aiverse_net_tests tests/net_tests.cpp)
    target_link_libraries(aiverse_net_tests PRIVATE aiverse_net_game aiverse_i18n)
    add_test(NAME aiverse_net_tests COMMAND aiverse_net_tests)
    set_tests_properties(aiverse_net_tests PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        ENVIRONMENT "AIVERSE_TEMPLATES_DIR=${AIVERSE_TEMPLATES_DIR}")
    if(TARGET aiverse_battle_load)
        add_executable(aiverse_battle_tests tests/net_mobile/battle_tests.cpp)
        target_link_libraries(aiverse_battle_tests PRIVATE aiverse_battle_load aiverse_battle_units)
        target_compile_definitions(aiverse_battle_tests PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
        add_test(NAME aiverse_battle_tests COMMAND aiverse_battle_tests)
    endif()
    # Online backend: the C++ client against the reference server (tools/online/server.py) with a real battle server
    # allocation and tickets; the driver starts the servers and skips the meta part without the meta service binary.
    if(NOT EMSCRIPTEN)
        add_executable(aiverse_online_tests tests/online/online_client_tests.cpp)
        target_link_libraries(aiverse_online_tests PRIVATE aiverse_online aiverse_online_lua)
        target_link_libraries(aiverse_online_tests PRIVATE aiverse_voice_relay_server)   # party voice tickets admitted by a real relay
    endif()
    # Remote backend hooks: MessagePack / encodings, request-response HTTP, plain HTTP server, external
    # matches (Server::reserve, tickets, spectators, ExternalMatchEnd), server extensions.
    add_executable(aiverse_remote_tests tests/remote_tests.cpp)
    target_link_libraries(aiverse_remote_tests PRIVATE aiverse_meta_codec aiverse_net_game aiverse_pack)
    target_compile_definitions(aiverse_remote_tests PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    add_test(NAME aiverse_remote_tests COMMAND aiverse_remote_tests)
    # The engine's one copy of CRC-32 / Adler-32 / PNG writer / base64 / SHA-256 (engine/data): vectors and goldens.
    add_executable(aiverse_byte_codecs_test tests/data/byte_codecs_test.cpp)
    target_include_directories(aiverse_byte_codecs_test PRIVATE ${PROJECT_SOURCE_DIR})
    add_test(NAME byte_codecs COMMAND aiverse_byte_codecs_test)
    add_executable(aiverse_core_kernels_test tests/core/core_kernels_test.cpp)   # hash/curve kernels vs replaced copies
    target_include_directories(aiverse_core_kernels_test PRIVATE ${PROJECT_SOURCE_DIR})
    add_test(NAME core_kernels COMMAND aiverse_core_kernels_test)
    # One suite in ordered parts (build memory; run order = part order, see tests/UnitTests.h).
    add_subdirectory(games/bunker-wars/tests)   # a game's own module tests, outside the engine suite
    add_executable(aiverse_tests tests/tests.cpp tests/tests_content.cpp tests/tests_view.cpp tests/tests_model_formats.cpp
        tests/tests_world.cpp tests/tests_script_commands.cpp tests/tests_editor.cpp tests/tests_gameplay_kits.cpp)
    target_link_libraries(aiverse_tests PRIVATE aiverse_game aiverse_i18n aiverse_pack_writer aiverse_models)
    target_link_libraries(aiverse_tests PRIVATE aiverse_postfx_data)   # postfx agent
    # This recording-RHI target compiles Renderer3D directly rather than
    # inheriting the runtime target's evaluator dependency.
    target_link_libraries(aiverse_tests PRIVATE aiverse_macro_gpu)
    target_link_libraries(aiverse_tests PRIVATE aiverse_game aiverse_game_audio aiverse_audiopack)
    target_link_libraries(aiverse_tests PRIVATE aiverse_game_fx)
    target_link_libraries(aiverse_tests PRIVATE aiverse_net_city aiverse_net_city_meta)   # the city server (agent-gta2)
    target_link_libraries(aiverse_tests PRIVATE aiverse_terrain_detail)   # terrain detail surface tests (agent-terrain)
    target_link_libraries(aiverse_tests PRIVATE aiverse_game_view)   # fog of war look parsing (view, no GPU)
    # view.entity_fx draw tests: the 3D renderer against a recording gfx::Device (no GPU; platform stubs in tests.cpp)
    target_sources(aiverse_tests PRIVATE ${AIVERSE_RENDERER3D_PASSES}
        ${AIVERSE_RENDERER3D_MODEL_PASSES} engine/render/RtMaterials.cpp engine/render/Lights.cpp
        engine/render/Renderer3DReflect.cpp engine/render/Renderer3DMirror.cpp engine/render/Renderer3DProbes.cpp engine/render/Renderer3DTrace.cpp engine/render/Prisma.cpp engine/render/PhysicalSky.cpp engine/render/LocalFog.cpp engine/render/GeometryScene.cpp
        engine/render/Renderer3DRayTracing.cpp engine/render/RtScene.cpp engine/render/RtReflections.cpp engine/render/RtDenoise.cpp engine/render/RtDeform.cpp)
    target_sources(aiverse_tests PRIVATE engine/render/PrismaScreenLighting.cpp)   # LENS per-camera PostFx pool test
    target_sources(aiverse_tests PRIVATE engine/render/BakedLighting.cpp engine/render/Renderer3DBaked.cpp)   # agent-lightbake
    target_sources(aiverse_tests PRIVATE engine/ui/UiLua.cpp)    # UI Lua sandbox (no RmlUi)
    target_link_libraries(aiverse_tests PRIVATE aiverse_lua)
    target_link_libraries(aiverse_tests PRIVATE aiverse_plugins)     # native plugins bridge, store/ads services
    target_sources(aiverse_tests PRIVATE tools/aiversebuild/Toolchains.cpp)   # toolchain detection (fake HOME)
    target_sources(aiverse_tests PRIVATE tools/aiversebuild/Plugins.cpp)   # plugin step: Info.plist / SKAdNetwork / Podfile (agent-sdk-plugins)
    if(TARGET aiverse_modelconv)   # model conversion step of packs (models agent)
        target_link_libraries(aiverse_tests PRIVATE aiverse_modelconv)
        target_compile_definitions(aiverse_tests PRIVATE AIVERSE_TEST_MODELCONV=1)
    endif()
    target_link_libraries(aiverse_tests PRIVATE aiverse_plugins)     # native plugins bridge, store/ads services
    if(TARGET aiverse_editor_core)   # planet map documents (MapDoc world block)
        target_link_libraries(aiverse_tests PRIVATE aiverse_editor_core)
        target_compile_definitions(aiverse_tests PRIVATE AIVERSE_TESTS_EDITOR_CORE=1)
    endif()
    target_compile_definitions(aiverse_tests PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    # aiverse_models compiles out FBX privately when AIVERSE_FBX=OFF.
    # Expose the same selection to its test runner, so a disabled loader
    # checks its rejection path instead of trying to parse cube.fbx.
    if(NOT AIVERSE_FBX)
        target_compile_definitions(aiverse_tests PRIVATE AIVERSE_NO_FBX=1)
    endif()
    add_test(NAME aiverse_tests COMMAND aiverse_tests)
    # AIVERSE LENS: ECS camera entities, authoring state and read-only render snapshots.
    add_executable(aiverse_ecs_camera_tests tests/render/ecs_camera.cpp)
    target_include_directories(aiverse_ecs_camera_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME ecs_camera COMMAND aiverse_ecs_camera_tests)
    add_executable(aiverse_camera_scheduler_tests tests/render/camera_scheduler.cpp)
    target_include_directories(aiverse_camera_scheduler_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME camera_scheduler COMMAND aiverse_camera_scheduler_tests)
    add_executable(aiverse_camera_rt_pool_tests tests/render/camera_rt_pool.cpp)
    target_include_directories(aiverse_camera_rt_pool_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME camera_rt_pool COMMAND aiverse_camera_rt_pool_tests)
    add_executable(aiverse_camera_rig_tests tests/render/camera_rig.cpp)
    target_include_directories(aiverse_camera_rig_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME camera_rig COMMAND aiverse_camera_rig_tests)
    add_executable(aiverse_camera_behavior_tests tests/render/camera_behavior.cpp)
    target_include_directories(aiverse_camera_behavior_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_camera_behavior_tests PRIVATE aiverse_engine)
    add_test(NAME camera_behavior COMMAND aiverse_camera_behavior_tests)
    add_executable(aiverse_camera_rail_path_tests tests/render/camera_rail_path.cpp)
    target_include_directories(aiverse_camera_rail_path_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME camera_rail_path COMMAND aiverse_camera_rail_path_tests)
    add_executable(aiverse_camera_exr_tests tests/render/camera_exr.cpp)
    target_include_directories(aiverse_camera_exr_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME camera_exr COMMAND aiverse_camera_exr_tests)
    add_executable(aiverse_camera_temporal_tests tests/render/camera_temporal.cpp)
    target_include_directories(aiverse_camera_temporal_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME camera_temporal COMMAND aiverse_camera_temporal_tests)
    add_executable(aiverse_camera_layout_tests tests/render/camera_layout.cpp)
    target_include_directories(aiverse_camera_layout_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME camera_layout COMMAND aiverse_camera_layout_tests)
    add_executable(aiverse_camera_capture_views_tests tests/render/camera_capture_views.cpp)
    target_include_directories(aiverse_camera_capture_views_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME camera_capture_views COMMAND aiverse_camera_capture_views_tests)
    add_executable(aiverse_camera_scene_asset_tests tests/render/camera_scene_asset.cpp)
    target_include_directories(aiverse_camera_scene_asset_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_camera_scene_asset_tests PRIVATE aiverse_engine)
    add_test(NAME camera_scene_asset COMMAND aiverse_camera_scene_asset_tests)
    add_executable(aiverse_camera_lens_physics_tests tests/render/camera_lens_physics.cpp)
    target_include_directories(aiverse_camera_lens_physics_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_camera_lens_physics_tests PRIVATE aiverse_engine)
    add_test(NAME camera_lens_physics COMMAND aiverse_camera_lens_physics_tests)
    add_executable(aiverse_camera_capture_graph_tests tests/render/camera_capture_graph.cpp)
    target_include_directories(aiverse_camera_capture_graph_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME camera_capture_graph COMMAND aiverse_camera_capture_graph_tests)
    add_executable(aiverse_camera_oblique_tests tests/render/camera_oblique.cpp)
    target_include_directories(aiverse_camera_oblique_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME camera_oblique COMMAND aiverse_camera_oblique_tests)
    add_executable(aiverse_camera_png_tests tests/render/camera_png.cpp)
    target_include_directories(aiverse_camera_png_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME camera_png COMMAND aiverse_camera_png_tests)
    add_executable(aiverse_camera_frustum_tests tests/render/camera_frustum.cpp)
    target_include_directories(aiverse_camera_frustum_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME camera_frustum COMMAND aiverse_camera_frustum_tests)
    add_executable(aiverse_camera_hdr_resolve_tests tests/render/camera_hdr_resolve.cpp)
    target_include_directories(aiverse_camera_hdr_resolve_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME camera_hdr_resolve COMMAND aiverse_camera_hdr_resolve_tests)
    add_executable(aiverse_camera_client_adapter_tests tests/render/camera_client_adapter.cpp)
    target_include_directories(aiverse_camera_client_adapter_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    # Native host registration injects gen/NativeRegistry.cpp into runtime-linked
    # executables; the NativeRegistrar implementation belongs to aiverse_game.
    target_link_libraries(aiverse_camera_client_adapter_tests PRIVATE aiverse_runtime aiverse_game aiverse_content_reader)
    add_test(NAME camera_client_adapter COMMAND aiverse_camera_client_adapter_tests)
    add_executable(aiverse_camera_model_snapshot_tests tests/render/camera_model_snapshot.cpp)
    aiverse_keep_test_asserts(aiverse_camera_model_snapshot_tests)
    target_include_directories(aiverse_camera_model_snapshot_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_camera_model_snapshot_tests PRIVATE aiverse_engine AIVERSE::view aiverse_zstd_dec)
    add_test(NAME camera_model_snapshot COMMAND aiverse_camera_model_snapshot_tests)
    add_executable(aiverse_camera_terrain_prepared_api_tests tests/render/camera_terrain_prepared_api.cpp)
    target_include_directories(aiverse_camera_terrain_prepared_api_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_camera_terrain_prepared_api_tests PRIVATE aiverse_engine AIVERSE::view)
    add_test(NAME camera_terrain_prepared_api COMMAND aiverse_camera_terrain_prepared_api_tests)
    add_executable(aiverse_camera_sprite_vfx_prepared_api_tests tests/render/camera_sprite_vfx_prepared_api.cpp)
    target_include_directories(aiverse_camera_sprite_vfx_prepared_api_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_camera_sprite_vfx_prepared_api_tests PRIVATE aiverse_engine AIVERSE::view)
    add_test(NAME camera_sprite_vfx_prepared_api COMMAND aiverse_camera_sprite_vfx_prepared_api_tests)
    if(TARGET aiverse_editor_core)
        add_executable(aiverse_editor_scene_adapter_tests tests/editor/scene_entity_adapter_tests.cpp)
        target_link_libraries(aiverse_editor_scene_adapter_tests PRIVATE aiverse_editor_core)
        add_test(NAME editor_scene_adapter COMMAND aiverse_editor_scene_adapter_tests)
        add_executable(aiverse_editor_scene_picking_tests tests/editor/scene_picking_tests.cpp)
        target_link_libraries(aiverse_editor_scene_picking_tests PRIVATE aiverse_editor_core)
        add_test(NAME editor_scene_picking COMMAND aiverse_editor_scene_picking_tests)
        add_executable(aiverse_editor_scene_gizmo_tests tests/editor/scene_gizmo_tests.cpp)
        target_link_libraries(aiverse_editor_scene_gizmo_tests PRIVATE aiverse_editor_core)
        add_test(NAME editor_scene_gizmo COMMAND aiverse_editor_scene_gizmo_tests)
        add_executable(aiverse_editor_oriented_collider_tests tests/editor/scene_oriented_collider_tests.cpp)
        target_link_libraries(aiverse_editor_oriented_collider_tests PRIVATE aiverse_editor_core)
        add_test(NAME editor_oriented_collider COMMAND aiverse_editor_oriented_collider_tests)
        add_executable(aiverse_editor_scene_rotation_tests tests/editor/scene_rotation_tests.cpp)
        target_link_libraries(aiverse_editor_scene_rotation_tests PRIVATE aiverse_editor_core)
        add_test(NAME editor_scene_rotation COMMAND aiverse_editor_scene_rotation_tests)
        # Studio's shell commands: no console window, exit codes, output, quoting (Windows); build cancel (all)
        add_executable(aiverse_editor_shell_command_tests tests/editor/shell_command_tests.cpp)
        target_link_libraries(aiverse_editor_shell_command_tests PRIVATE aiverse_editor_core)
        add_test(NAME editor_shell_command COMMAND aiverse_editor_shell_command_tests)
        set_tests_properties(editor_shell_command PROPERTIES TIMEOUT 60)
        # Review fixes 2026-11-21: agent-link handshake/token/line-cap and Lua inspector sandbox.
        add_executable(aiverse_editor_agent_link_tests tests/editor/agent_link_tests.cpp)
        target_link_libraries(aiverse_editor_agent_link_tests PRIVATE aiverse_editor_core)
        add_test(NAME editor_agent_link COMMAND aiverse_editor_agent_link_tests)
        add_executable(aiverse_editor_lua_inspector_sandbox_tests tests/editor/lua_inspector_sandbox_tests.cpp)
        target_link_libraries(aiverse_editor_lua_inspector_sandbox_tests PRIVATE aiverse_engine aiverse_lua)
        add_test(NAME editor_lua_inspector_sandbox COMMAND aiverse_editor_lua_inspector_sandbox_tests)
        set_tests_properties(editor_lua_inspector_sandbox PROPERTIES TIMEOUT 30)
    endif()
    add_executable(aiverse_build_tool_tests tests/editor/build_tool.cpp)
    target_include_directories(aiverse_build_tool_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME editor_build_tool COMMAND aiverse_build_tool_tests "${CMAKE_CURRENT_BINARY_DIR}/build-tool-fixture")
endif()

# ---------------------------------------------------------------------------
# In-game UI (UI agent): RmlUi (HTML/CSS) rendered through the RHI, fonts via stb_truetype.
# Documents live in engine/assets/ui; a game overrides any of them with <game>/ui/<same name>.
# ---------------------------------------------------------------------------
file(GLOB AIVERSE_RMLUI_SRC CONFIGURE_DEPENDS
    third_party/rmlui/Source/Core/*.cpp third_party/rmlui/Source/Core/Elements/*.cpp
    third_party/rmlui/Source/Core/Layout/*.cpp third_party/rmlui/Source/Debugger/*.cpp)
add_library(aiverse_rmlui STATIC ${AIVERSE_RMLUI_SRC})
target_include_directories(aiverse_rmlui PUBLIC third_party/rmlui/Include)
target_compile_definitions(aiverse_rmlui PUBLIC RMLUI_STATIC_LIB PRIVATE RMLUI_VERSION="6.3")
if(NOT MSVC)
    target_compile_options(aiverse_rmlui PRIVATE -w)
endif()

# Lua 5.4: target aiverse_lua is defined by the scripting block below (deterministic build, no os/io libs).
# RmlUi's Lua plugin (<script>, onclick="...", rmlui.* in documents)
file(GLOB AIVERSE_RMLUI_LUA_SRC CONFIGURE_DEPENDS third_party/rmlui/Source/Lua/*.cpp third_party/rmlui/Source/Lua/Elements/*.cpp)
add_library(aiverse_rmlui_lua STATIC ${AIVERSE_RMLUI_LUA_SRC})
target_link_libraries(aiverse_rmlui_lua PUBLIC aiverse_rmlui aiverse_lua)
if(NOT MSVC)
    target_compile_options(aiverse_rmlui_lua PRIVATE -w)
endif()

add_library(aiverse_ui STATIC engine/ui/UiLayer.cpp engine/ui/UiPatch.cpp engine/ui/UiScreenReader.cpp engine/ui/UiRender.cpp engine/ui/UiFont.cpp engine/ui/UiTextFit.cpp engine/ui/UiStb.cpp engine/ui/UiKeyboard.cpp engine/ui/UiLua.cpp
    engine/ui/UiLinear.cpp engine/ui/UiModelView.cpp)   # linear UI blending (ui-linear)
target_include_directories(aiverse_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE third_party/stb)
target_link_libraries(aiverse_ui PUBLIC aiverse_rmlui aiverse_rmlui_lua aiverse_lua aiverse_engine aiverse_text)
option(AIVERSE_CLIENT_WITH_FX "Include SpectraFX particles in packaged clients" ON)
foreach(t ${AIVERSE_GAME_CLIENT_TARGETS})
    if(TARGET ${t})
        target_sources(${t} PRIVATE apps/client/ClientMods.cpp apps/client/ClientUi.cpp apps/client/ClientActions.cpp apps/client/ClientScript.cpp apps/client/ClientScriptCmd.cpp apps/client/ClientScriptUi.cpp apps/client/Minimap.cpp apps/client/Lobby.cpp apps/client/ClientPlanet.cpp apps/client/MinimapPlanet.cpp)
        target_link_libraries(${t} PRIVATE aiverse_ui aiverse_net aiverse_mods aiverse_online_lua)   # aiverse_mods: player mods (ClientMods.cpp)
        if(NOT EMSCRIPTEN)
            target_link_libraries(${t} PRIVATE aiverse_net_server)
        endif()
        if(AIVERSE_AR_PROBE)
            target_sources(${t} PRIVATE apps/client/ClientArProbe.cpp)
            target_compile_definitions(${t} PRIVATE AIVERSE_AR_PROBE=1)
        endif()
        if(AIVERSE_CLIENT_WITH_FX)
            target_sources(${t} PRIVATE apps/client/ClientFx.cpp)
            target_link_libraries(${t} PRIVATE aiverse_game_fx)
        else()
            target_compile_definitions(${t} PRIVATE AIVERSE_CLIENT_NO_FX=1)
        endif()
    endif()
endforeach()

# ---------------------------------------------------------------------------
# 2D games (2D-mode agent): tile maps + autotiling (deterministic, part of the game library),
# sprite batch + textures (RHI only), sprite/tile presentation in the RTS view.
# ---------------------------------------------------------------------------
target_sources(aiverse_game PRIVATE engine/game/Tiles.cpp)
# terrain / map generator (agent-terrain-gen): integer noise, erosion, biomes, fair starts, presets, planets
aiverse_game_module(AIVERSE_GAME_WITH_MAPGEN "Include the map generator (map \"generate\" blocks)"
    engine/game/disabled/MapGen.cpp
    engine/game/gen/GenNoise.cpp engine/game/gen/GenField.cpp engine/game/gen/GenTerrain.cpp
    engine/game/gen/GenContent.cpp engine/game/gen/GenCity.cpp engine/game/gen/GenPlanet.cpp engine/game/gen/GenWorld.cpp engine/game/gen/MapGen.cpp)
add_library(aiverse_render2d STATIC engine/render/SpriteBatch.cpp engine/render/TextureCache.cpp)
target_include_directories(aiverse_render2d PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE third_party/stb)
target_link_libraries(aiverse_render2d PUBLIC aiverse_pack)   # protected build: wipe plaintext pixels after upload
target_sources(aiverse_game_view PRIVATE engine/view/game/GameSpriteShadow.cpp)
# sprite types (rules types with a "sprite" block) and tile maps (map "tiles")
aiverse_game_module(AIVERSE_GAME_WITH_2D_VIEW "Include the 2D view (sprite types, map \"tiles\")"
    engine/game/disabled/Rts2DView.cpp TARGET aiverse_game_view
    engine/view/game/GameSprites.cpp engine/view/game/GameTileView.cpp)
target_link_libraries(aiverse_game_view PUBLIC aiverse_render2d)
if(TARGET aiverse_editor_core)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/TileOps.cpp)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/TerrainOps.cpp apps/editor/core/TerrainDetailOps.cpp apps/editor/core/TerrainScatterOps.cpp)   # terrain agent: sculpt, materials, heightmaps
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/GenOps.cpp)       # terrain-gen agent: map_generate, gen_presets
endif()

# ---------------------------------------------------------------------------
# Texture atlases (atlas agent). aiverse_atlas: runtime manifest/page reader, CPU image source and
# the GPU texture lookup (TextureLibrary, through gfx::Device only). aiverse_atlas_builder: host-only
# packer used by aiversebuild/assetpipe at build time.
# ---------------------------------------------------------------------------
add_library(aiverse_atlas STATIC engine/atlas/AtlasFormat.cpp engine/atlas/ImageDecode.cpp engine/atlas/TextureLibrary.cpp)
target_include_directories(aiverse_atlas PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE third_party/stb)
target_link_libraries(aiverse_atlas PUBLIC aiverse_engine)
foreach(t ${AIVERSE_GAME_CLIENT_TARGETS})
    if(TARGET ${t})
        target_link_libraries(${t} PRIVATE aiverse_atlas)
    endif()
endforeach()
if(TARGET aiverse_render2d)
    target_link_libraries(aiverse_render2d PUBLIC aiverse_atlas)  # TextureCache resolves atlased sprites
endif()
if(AIVERSE_BUILD_TOOLS OR AIVERSE_BUILD_TESTS)
    add_library(aiverse_atlas_builder STATIC tools/atlas/AtlasPacker.cpp tools/atlas/AtlasMesh.cpp tools/atlas/AtlasBuild.cpp)
    target_include_directories(aiverse_atlas_builder PRIVATE third_party/stb_image_write)
    target_link_libraries(aiverse_atlas_builder PUBLIC aiverse_atlas aiverse_pack_writer)
    foreach(t aiversebuild assetpipe aiverse_tests)
        if(TARGET ${t})
            target_link_libraries(${t} PRIVATE aiverse_atlas_builder)
        endif()
    endforeach()
endif()
if(TARGET aiverse_editor_core) # lighting agent: light_* / lighting_set operations
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/LightOps.cpp apps/editor/core/PhysisOps.cpp)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/PlanetOps.cpp apps/editor/core/PlanetDetailOps.cpp)   # planet-render agent: planet sculpt / paint
    target_include_directories(aiverse_editor_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include) # shared planetary forest document validator
endif()
if(TARGET aiverse_tests) # lighting agent: GPU-free lighting logic under test
    target_sources(aiverse_tests PRIVATE engine/view/game/GameLightsData.cpp engine/render/QualityGovernor.cpp)
endif()

# ---------------------------------------------------------------------------
# Overlays (overlays agent): data-driven helper elements (build grids, ranges, rally lines, damage
# numbers, bars). aiverse_overlay_data: GPU-free schema / validation / templates, shared by the view and
# the editor core (MCP overlay_* operations); the evaluator + renderer live in aiverse_game_view.
# ---------------------------------------------------------------------------
add_library(aiverse_overlay_data STATIC engine/view/game/GameOverlayData.cpp)
target_link_libraries(aiverse_overlay_data PUBLIC aiverse_game)
target_include_directories(aiverse_overlay_data PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_sources(aiverse_game_view PRIVATE engine/view/game/GameOverlays.cpp engine/view/game/GameOverlaysDraw.cpp)
target_link_libraries(aiverse_game_view PUBLIC aiverse_overlay_data)
if(TARGET aiverse_editor_core)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/OverlayOps.cpp)
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_overlay_data)
endif()
# grid fields in the editor (field_* MCP ops, Scene preview)
if(TARGET aiverse_editor_core)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/FieldOps.cpp)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/RaidOps.cpp)   # extraction raids (agent-extraction)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/RouteOps.cpp)   # Bunker Wars routes / screen
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/RoadOps.cpp)    # spline roads (docs/roads.md)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/FogOps.cpp)     # fog presets / memory (docs/fog-of-war.md)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/WaterOps.cpp)   # water from splines (docs/water.md)
endif()

# VFX tools (vfx tools agent): Unity particle importer tests (Python, stdlib only) and the fx_* editor
# operations (list / get / set / delete / templates / import_unity / bind; fx_preview in the editor GUI).
# ---------------------------------------------------------------------------
if(AIVERSE_BUILD_TESTS)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME unity_vfx_importer COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/importers/unity_vfx/test_import.py)
        if(TARGET aiverse_clipinfo)   # host tool: not built for Android / iOS / web
            add_test(NAME unity_anim_importer COMMAND ${CMAKE_COMMAND} -E env AIVERSE_CLIPINFO=$<TARGET_FILE:aiverse_clipinfo>
                     ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/importers/unity_anim/test_unity_anim.py)
        endif()
    endif()
endif()
if(TARGET aiverse_editor_core)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/FxOps.cpp apps/editor/core/FxTemplates.cpp apps/editor/core/SpectraGpuFileOps.cpp)
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_game_fx)
endif()

# Splash & icons (splash agent). aiverse_splash: game.json "splash" timeline + the in-engine loading
# screen (RHI quads, GLSL + MSL) driven by apps/client/ClientSplash.cpp. aiverse_branding: host-only
# icon / launch screen generation (resize, .ico, .icns, Android/iOS/web/Linux sets, previews) used
# by aiversebuild, the editor core (branding_* / icons_preview / splash_preview) and the tests.
# ---------------------------------------------------------------------------
add_library(aiverse_splash STATIC engine/splash/SplashData.cpp engine/splash/SplashScreen.cpp engine/splash/SplashBoot.cpp)
target_include_directories(aiverse_splash PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(aiverse_splash PUBLIC aiverse_engine aiverse_atlas)
if(AIVERSE_BUILD_TESTS)   # game.json "splash" choices: engine screen, changed, own, none, map loading
    add_executable(aiverse_splash_choice_tests tests/splash/choice.cpp)
    target_link_libraries(aiverse_splash_choice_tests PRIVATE aiverse_splash)
    add_test(NAME splash_choice COMMAND aiverse_splash_choice_tests)
    # splash::Boot multi-frame steps (stepUntil / stepProgress / overlayFades) on the headless CPU device
    add_executable(aiverse_splash_boot_steps_tests tests/splash/boot_steps.cpp)
    target_link_libraries(aiverse_splash_boot_steps_tests PRIVATE aiverse_splash aiverse_gfx_cpu)
    add_test(NAME splash_boot_steps COMMAND aiverse_splash_boot_steps_tests)
endif()
# aiversebuild: window colour before the first frame (0xRRGGBB from game.json splash.background)
set(AIVERSE_SPLASH_BACKGROUND "" CACHE STRING "Window background before the first frame, 0xRRGGBB (set by aiversebuild)")
foreach(t ${AIVERSE_GAME_CLIENT_TARGETS})
    if(TARGET ${t})
        target_sources(${t} PRIVATE apps/client/ClientSplash.cpp apps/client/ClientLoading.cpp)
        target_link_libraries(${t} PRIVATE aiverse_splash)
        if(AIVERSE_SPLASH_BACKGROUND)
            target_compile_definitions(${t} PRIVATE AIVERSE_SPLASH_BACKGROUND=${AIVERSE_SPLASH_BACKGROUND})
        endif()
    endif()
endforeach()
# Generated packaging assets (aiversebuild --target ...): Windows icon resource, iOS launch storyboard.
if(TARGET aiverse_client AND AIVERSE_PLATFORM STREQUAL "windows" AND AIVERSE_GEN_DIR AND EXISTS "${AIVERSE_GEN_DIR}/app.rc")
    enable_language(RC)
    target_sources(aiverse_client PRIVATE "${AIVERSE_GEN_DIR}/app.rc")
endif()
set(AIVERSE_IOS_LAUNCH_STORYBOARD "")   # Info.plist: launch storyboard key when aiversebuild generated one
if(TARGET aiverse_client AND AIVERSE_PLATFORM STREQUAL "ios" AND AIVERSE_GEN_DIR AND EXISTS "${AIVERSE_GEN_DIR}/LaunchScreen.storyboard")
    target_sources(aiverse_client PRIVATE "${AIVERSE_GEN_DIR}/LaunchScreen.storyboard")
    set_property(TARGET aiverse_client APPEND PROPERTY RESOURCE "${AIVERSE_GEN_DIR}/LaunchScreen.storyboard")
    set(AIVERSE_IOS_LAUNCH_STORYBOARD "<key>UILaunchStoryboardName</key><string>LaunchScreen</string>")
endif()
if(AIVERSE_BUILD_TOOLS OR AIVERSE_BUILD_TESTS OR TARGET aiverse_editor_core)
    add_library(aiverse_branding STATIC tools/branding/BrandImage.cpp tools/branding/Icons.cpp tools/branding/Splash.cpp)
    target_include_directories(aiverse_branding PRIVATE third_party/stb_image_write)
    target_link_libraries(aiverse_branding PUBLIC aiverse_splash)
    set(ui_art_data "${CMAKE_CURRENT_BINARY_DIR}/UiArtData.cpp")
    add_custom_command(OUTPUT "${ui_art_data}"
        COMMAND "${CMAKE_COMMAND}" "-DOUT=${ui_art_data}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/art2d/EmbedArt.cmake"
        DEPENDS tools/art2d/EmbedArt.cmake tools/art2d/frames.png tools/art2d/resources.png
                tools/art2d/kingdoms.png tools/art2d/depths.png tools/art2d/stations.png tools/art2d/alien.png
        VERBATIM)
    add_library(aiverse_ui_art STATIC tools/art2d/UiSprites.cpp tools/art2d/UiControls.cpp tools/art2d/UiPaint.cpp "${ui_art_data}")
    target_link_libraries(aiverse_ui_art PUBLIC aiverse_branding PRIVATE AIVERSE::lib_themes)
    if(AIVERSE_BUILD_TOOLS)
        add_executable(aiverse_ui_sprites tools/art2d/ui_sprites_main.cpp)
        target_link_libraries(aiverse_ui_sprites PRIVATE aiverse_ui_art)
    endif()
    if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
        add_executable(aiverse_ui_sprite_tests tests/ui_sprites.cpp engine/ui/UiPatch.cpp)
        target_link_libraries(aiverse_ui_sprite_tests PRIVATE aiverse_ui_art aiverse_rmlui)
        add_test(NAME ui_sprites COMMAND aiverse_ui_sprite_tests)
        if(TARGET aiversemcp AND Python3_EXECUTABLE)
            if(TARGET aiverse_ui_sprites)
                add_test(NAME ui_constructor_review COMMAND ${Python3_EXECUTABLE}
                    ${PROJECT_SOURCE_DIR}/tests/ui_constructor.py $<TARGET_FILE:aiverse_ui_sprites>)
            endif()
            add_test(NAME ui_sprites_mcp COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/editor/ui_sprites_mcp.py
                     $<TARGET_FILE:aiversemcp> ${PROJECT_SOURCE_DIR})
        endif()
    endif()
    foreach(t aiversebuild aiverse_tests)
        if(TARGET ${t})
            target_link_libraries(${t} PRIVATE aiverse_branding)
        endif()
    endforeach()
    if(TARGET aiversebuild)
        target_sources(aiversebuild PRIVATE tools/aiversebuild/Branding.cpp)
    endif()
endif()
if(TARGET aiverse_editor_core)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/BrandingOps.cpp)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/DeviceLinkOps.cpp)
    target_link_libraries(aiverse_editor_core PRIVATE AIVERSE::lib_devicelink)
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_branding PRIVATE aiverse_ui_art)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/UiOps.cpp)   # UI agent: game screens + ui_preview
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/LocalizationOps.cpp)   # i18n_*: languages, agent translation, fonts, fit
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/VideoOps.cpp)   # video_*: REEL codecs, file info, picture at a time
    target_link_libraries(aiverse_editor_core PRIVATE aiverse_video)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/SplatOps.cpp)   # splat_*: scans list/info/convert/preview/place
    target_link_libraries(aiverse_editor_core PRIVATE aiverse_splat)
    # game wizard ("Сделать игру"): a whole project from art + idea (docs/game-wizard.md)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/GameWizard.cpp apps/editor/core/GameWizardContent.cpp
        apps/editor/core/GameWizardTutorial.cpp apps/editor/core/GameWizardMeta.cpp apps/editor/core/WizardOps.cpp
        apps/editor/core/WizardAgent.cpp)
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_lua)
endif()

# Material library and procedural textures (models agent): material_* / texture_* editor operations
# (materials.json, rules view "materials" / "assign"); the Materials window previews them.
if(TARGET aiverse_editor_core)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/AnimationOps.cpp apps/editor/core/AnimationDocument.cpp apps/editor/core/MaterialOps.cpp apps/editor/core/ShaderGraphOps.cpp apps/editor/core/GeometryOps.cpp tools/aiversebuild/TextureCompress.cpp)
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_models aiverse_pack)
endif()
if(TARGET aiversemcp)   # KTX2 zstd in aiverse_models: aiversemcp links no pack writer, so it takes the decoder
    target_link_libraries(aiversemcp PRIVATE aiverse_models aiverse_zstd_dec)
endif()

# ---------------------------------------------------------------------------
# Scripting (scripting agent): Lua 5.4 (third_party/lua, MIT) compiled as C without the os / io /
# package / debug libraries (same build on web, iOS, Android, desktop). Simulation scripts are
# deterministic (fx numbers, float guard in aiverse_luaconf.h); docs/scripting.md.
# ---------------------------------------------------------------------------
include(platform/cmake/AiverseLua.cmake)
# The stock Lua VM and standard mechanics are always linked. Only project
# simulation script loading/dispatch can be omitted from packaged clients.
option(AIVERSE_GAME_WITH_USER_SCRIPTS "Include project simulation Lua script dispatch" ON)
if(NOT AIVERSE_GAME_WITH_USER_SCRIPTS)
    if(AIVERSE_BUILD_TESTS OR AIVERSE_BUILD_HEADLESS OR AIVERSE_BUILD_SERVER OR AIVERSE_BUILD_STUDIO_HTML5)
        message(FATAL_ERROR "AIVERSE_GAME_WITH_USER_SCRIPTS=OFF is for packaged clients only")
    endif()
    target_compile_definitions(aiverse_game PRIVATE AIVERSE_GAME_NO_USER_SCRIPTS=1)
endif()
target_sources(aiverse_game PRIVATE engine/game/ScriptTerritory.cpp)
target_sources(aiverse_game PRIVATE engine/game/ScriptGrid.cpp)
target_sources(aiverse_game PRIVATE engine/game/Script.cpp engine/game/ScriptEngine.cpp engine/game/ScriptApi.cpp engine/game/ScriptCommands.cpp
    engine/game/GameplayActions.cpp engine/game/NativeLua.cpp
    engine/game/ScriptStd.cpp engine/game/ScriptIeee.cpp)
if(NOT MSVC)
    # one IEEE operation per binding: never contract into FMA (ScriptIeee.cpp)
    set_source_files_properties(engine/game/ScriptIeee.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
endif()
# grid fields (G5): data, kernels, Lua `field` table (docs/fields.md)
target_sources(aiverse_game PRIVATE engine/game/GridFields.cpp engine/game/GridFieldData.cpp engine/game/GridFieldsApi.cpp)
# extraction raids (agent-extraction): match loop, extraction points, raid inventory, interactables, receipts, bot, Lua `raid`
target_sources(aiverse_game PRIVATE engine/game/RaidQueries.cpp)
aiverse_game_module(AIVERSE_GAME_WITH_RAID "Include extraction match lifecycle (rules \"raid\")"
    engine/game/disabled/Raid.cpp engine/game/Raid.cpp engine/game/RaidData.cpp engine/game/RaidBot.cpp engine/game/RaidApi.cpp)
target_sources(aiverse_game PRIVATE engine/game/DrivingApi.cpp engine/game/ServicesApi.cpp engine/game/Prompts.cpp engine/game/PromptApi.cpp)
aiverse_game_module(AIVERSE_GAME_WITH_COMMERCE "Include city commerce (rules \"commerce\")"
    engine/game/disabled/Commerce.cpp engine/game/Commerce.cpp engine/game/CommerceApi.cpp)
aiverse_game_module(AIVERSE_GAME_WITH_CAREERS "Include career ladders (rules \"careers\")"
    engine/game/disabled/Career.cpp engine/game/Career.cpp engine/game/CareerApi.cpp)
target_sources(aiverse_game PRIVATE engine/game/Sensors.cpp engine/game/FieldOps.cpp)   # radar / sonar / jammers, field operations
# top-down heroes (agent-topdown-control): rules "topDown", stick input commands, aim / auto-fire (docs/direct-control.md)
target_sources(aiverse_game PRIVATE engine/game/DirectControlInput.cpp)
aiverse_game_module(AIVERSE_GAME_WITH_DIRECT_CONTROL "Include direct character control (rules \"topDown\")"
    engine/game/disabled/DirectControl.cpp engine/game/DirectControl.cpp)
# in-match progression (agent-df-progression-glue): match-progression package on real units, rules "progression" (docs/progression.md)
aiverse_game_module(AIVERSE_GAME_WITH_PROGRESSION "Include match progression (rules \"progression\")"
    engine/game/disabled/Progression.cpp
    engine/game/Progression.cpp engine/game/ProgressionData.cpp engine/game/ProgressionApi.cpp)
# boss encounters (agent-df-encounters-glue): rules "encounters" over the boss-encounters library package (docs/encounters.md)
aiverse_game_module(AIVERSE_GAME_WITH_ENCOUNTERS "Include boss encounters (rules \"encounters\")"
    engine/game/disabled/Encounters.cpp engine/game/Encounters.cpp engine/game/EncountersApi.cpp)
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN AND AIVERSE_GAME_WITH_ENCOUNTERS)
    add_executable(aiverse_ecs_ai_director_encounters_test tests/ecs_ai_director_encounters_test.cpp)
    target_link_libraries(aiverse_ecs_ai_director_encounters_test PRIVATE aiverse_game AIVERSE::lib_behavior)
    add_test(NAME ecs_ai_director_encounters_test COMMAND aiverse_ecs_ai_director_encounters_test)
endif()
# per-map overrides of rules blocks (map "rules": topDown tuning, raid, progression, encounters; docs/game-format.md)
target_sources(aiverse_game PRIVATE engine/game/MapRules.cpp)
# boss encounters (engine/mechanics) and planet seas (engine/world/nereid) are engine headers: no library link.
# map environment (weather, wind, zones, trample fields, auto skills on splines, fog options)
target_sources(aiverse_game PRIVATE engine/game/Environment.cpp engine/game/EnvironmentData.cpp)
# driving (agent-gta2): the top-down hero drives vehicles of the vehicle-controllers library (docs/driving.md)
aiverse_game_module(AIVERSE_GAME_WITH_DRIVING "Include grid-map vehicle host (rules \"driving\")"
    engine/game/disabled/Driving.cpp engine/game/Driving.cpp)
# Bunker Wars routes, groups, multiscreen (docs/game-format.md § Routes)
target_sources(aiverse_game PRIVATE engine/game/Routes.cpp engine/game/RoutesData.cpp engine/game/ScriptRoutes.cpp)
aiverse_game_module(AIVERSE_GAME_WITH_ARSENAL "Include hero weapons (rules \"arsenal\")"
    engine/game/disabled/Arsenal.cpp engine/game/Arsenal.cpp)
# traffic (agent-traffic): AI cars on lanes, signalised junctions, pedestrians (docs/traffic.md)
aiverse_game_module(AIVERSE_GAME_WITH_TRAFFIC "Include city traffic (rules \"traffic\") in the simulation"
    engine/game/disabled/Traffic.cpp
    engine/game/Traffic.cpp engine/game/TrafficCity.cpp engine/game/TrafficPopulation.cpp engine/game/TrafficCommute.cpp engine/game/TrafficGangs.cpp)
# spline roads (agent-roads): road types + library, map roadNetwork, shared geometry (docs/roads.md)
target_sources(aiverse_game PRIVATE engine/game/TrafficRoads.cpp)
target_link_libraries(aiverse_game PUBLIC aiverse_roads)
# water from splines: editor-time / presentation data (never read by the simulation; the editor bakes it into cells)
target_sources(aiverse_game PRIVATE engine/view/game/GameWater.cpp)
# the engine's standard Lua library (rule-level mechanics) is compiled in: engine/game/lua/*.lua
file(GLOB AIVERSE_STD_LUA CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/engine/game/lua/*.lua)
set(AIVERSE_STD_LUA_H ${CMAKE_CURRENT_BINARY_DIR}/gen/StdLua.h)
add_custom_command(OUTPUT ${AIVERSE_STD_LUA_H}
    COMMAND ${CMAKE_COMMAND} -DOUT=${AIVERSE_STD_LUA_H} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}/engine/game/lua -P ${CMAKE_CURRENT_SOURCE_DIR}/engine/game/lua/embed.cmake
    DEPENDS ${AIVERSE_STD_LUA} ${CMAKE_CURRENT_SOURCE_DIR}/engine/game/lua/embed.cmake VERBATIM)
target_sources(aiverse_game PRIVATE ${AIVERSE_STD_LUA_H})
target_include_directories(aiverse_game PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/gen)
target_link_libraries(aiverse_game PUBLIC aiverse_lua)
if(TARGET aiverse_editor_core)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/ScriptOps.cpp)
endif()
target_sources(aiverse_game_view PRIVATE engine/view/game/GameViewScript.cpp engine/view/game/ScriptSound.cpp)

# Generic GPU canvases and Lua world-space paint layers.
target_sources(aiverse_game_view PRIVATE engine/render/RenderTexture.cpp engine/view/game/GamePaintLayers.cpp engine/view/game/GameGroundCanvas.cpp)

# Shared region gesture input; gameplay remains in project Lua ability effects.
option(AIVERSE_CLIENT_WITH_CITY "Include persistent city server client in packaged clients" ON)
foreach(t ${AIVERSE_GAME_CLIENT_TARGETS})
    if(TARGET ${t})
        target_sources(${t} PRIVATE apps/client/ClientRegionInput.cpp)
        target_sources(${t} PRIVATE apps/client/ClientDirectControl.cpp)   # top-down heroes (agent-topdown-control)
        target_sources(${t} PRIVATE apps/client/ClientViewCamera.cpp)   # ECS screen camera (lens.screen)
        target_sources(${t} PRIVATE apps/client/ClientCommerce.cpp)   # city economy (agent-gta2)
        if(AIVERSE_CLIENT_WITH_CITY)
            target_sources(${t} PRIVATE apps/client/ClientCity.cpp)   # a seat in a city on a server
            target_link_libraries(${t} PRIVATE aiverse_net_city)
        else()
            target_sources(${t} PRIVATE apps/client/ClientCityStub.cpp)
        endif()
    endif()
endforeach()

if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_ui_viewport_tests tests/ui_viewport.cpp tests/ui_font_effects.cpp tests/ui_screen_reader.cpp tests/ui_touch_scroll.cpp)
    target_link_libraries(aiverse_ui_viewport_tests PRIVATE aiverse_ui)
    target_compile_definitions(aiverse_ui_viewport_tests PRIVATE AIVERSE_UI_ASSETS="${CMAKE_CURRENT_SOURCE_DIR}/engine/assets/ui")
    add_test(NAME aiverse_ui_viewport_tests COMMAND aiverse_ui_viewport_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    # build/project-migrate-5 + build/api-version-policy (docs/api-versioning.md)
    add_executable(aiverse_project_migrate_tests tests/project_migrate_test.cpp)
    target_link_libraries(aiverse_project_migrate_tests PRIVATE aiverse_project_migrate)
    add_test(NAME project_migrate COMMAND aiverse_project_migrate_tests)
endif()

# ---------------------------------------------------------------------------
# Project files `<Title>.aiverse` (legacy `.aiverse`) and opening them from the OS (project-file agent): ProjectFile /
# FileAssoc in the editor core (Linux mime + .desktop, Windows HKCU registry, macOS LaunchServices),
# the editor's own Info.plist (document type com.aiverse.project) and the document icon drawn by
# aiverse_projicon (tools/branding/ProjectIcon.*).
# ---------------------------------------------------------------------------
if(TARGET aiverse_editor_core)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/ProjectFile.cpp apps/editor/core/FileAssoc.cpp)
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_project_migrate)   # MCP project_migrate (build/project-migrate-5)
    set_property(SOURCE apps/editor/core/ProjectFile.cpp APPEND PROPERTY COMPILE_DEFINITIONS "AIVERSE_ENGINE_VERSION=\"${PROJECT_VERSION}\"")
    if(WIN32)
        target_link_libraries(aiverse_editor_core PUBLIC advapi32 shell32)
    elseif(APPLE)
        target_link_libraries(aiverse_editor_core PUBLIC "-framework CoreServices")
    endif()
endif()
if(TARGET aiverse_branding)
    target_sources(aiverse_branding PRIVATE tools/branding/ProjectIcon.cpp)
    if(NOT CMAKE_CROSSCOMPILING)
        add_executable(aiverse_projicon tools/branding/projicon_main.cpp)
        target_link_libraries(aiverse_projicon PRIVATE aiverse_branding)
    endif()
endif()
# Project-local C++ module build selection (no graphics or game execution).
if(AIVERSE_BUILD_TESTS AND Python3_Interpreter_FOUND)
    if(NOT CMAKE_CROSSCOMPILING)
        add_executable(aiverse_asset_license_audit tests/asset_license_audit.cpp engine/core/Fixed.cpp engine/data/Json.cpp)
        target_include_directories(aiverse_asset_license_audit PRIVATE ${PROJECT_SOURCE_DIR})
        set(_asset_import_tools "")
        if(TARGET splatconv)
            list(APPEND _asset_import_tools $<TARGET_FILE:splatconv>)
            add_dependencies(aiverse_asset_license_audit splatconv)
        endif()
        add_test(NAME asset_license_import COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/asset_license_import.py $<TARGET_FILE:aiverse_asset_license_audit> ${_asset_import_tools})
        set_tests_properties(asset_license_import PROPERTIES TIMEOUT 60 LABELS "Build")
    endif()
    add_test(NAME native_project_build COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/native_project_build.py ${CMAKE_COMMAND})
    # The game's WGSL pack ships next to index.html, not inside content.rpak (aiversebuild --estimate, no toolchain).
    if(TARGET aiversebuild)
        add_test(NAME aiversebuild_content_skips_wgslpack COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/build/content_pack_wgslpack_test.py $<TARGET_FILE:aiversebuild>)
        set_tests_properties(aiversebuild_content_skips_wgslpack PROPERTIES TIMEOUT 600 LABELS "Build")
    endif()
endif()

# builds-branch tooling: index.json, and a packaged aiversemcp run from an unpacked tools-only Linux zip
if(AIVERSE_BUILD_TESTS AND Python3_Interpreter_FOUND)
    if(TARGET aiversemcp)
        add_test(NAME scenario_timeline_mcp COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/scenario_timeline_mcp.py
            $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
        add_test(NAME time_series_mcp COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/time_series_mcp.py
            $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
        add_test(NAME selection_targeting_mcp COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/editor/selection_targeting_mcp.py
            $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
        add_test(NAME terraweave_photo_mcp COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/terraweave_photo_mcp.py $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
        add_test(NAME terraweave_meadow_mcp COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/terraweave_meadow_mcp.py $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
        add_test(NAME audio_sound_gen_mcp COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/audio/sound_gen_mcp.py $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
        add_test(NAME speech_mcp COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/speech/speech_mcp.py $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
        add_test(NAME voice_mcp COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/voice/voice_mcp.py $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
        # Tools the removed ImGui editor served: standalone refusal + headless device_list (the live Studio
        # half runs with --studio, see docs/agents/mcp-coverage.md).
        if(EXISTS "${AIVERSE_TEMPLATES_DIR}/skirmish/game.json")
            add_test(NAME studio_editor_tool_ports COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/studio_plugins/editor_tool_ports.py
                --mcp $<TARGET_FILE:aiversemcp> --template "${AIVERSE_TEMPLATES_DIR}/skirmish")
            set_tests_properties(studio_editor_tool_ports PROPERTIES LABELS "EDITOR" TIMEOUT 120)
        endif()
    endif()
    if(TARGET aiversemcp AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME release_tools COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/release/test_release.py $<TARGET_FILE:aiversemcp> "${AIVERSE_TEMPLATES_DIR}")
    else()
        add_test(NAME release_tools COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/release/test_release.py)
    endif()
    # A game's exported sources (aiversebuild exportSources) configure on their own: every target of the root
    # CMakeLists.txt must have its files in the exported set or be guarded (symlinked tree: not on Windows).
    if(NOT WIN32)
        add_test(NAME export_configure COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/build/export_configure_test.py)
        set_tests_properties(export_configure PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600 LABELS "Build")
    endif()
endif()

# Project import (shared Python pipeline + editor/MCP bridge).
if(TARGET aiverse_editor_core)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/PortOps.cpp apps/editor/core/PackageOps.cpp
        apps/editor/core/PackageTool.cpp)
endif()
if(AIVERSE_BUILD_TESTS AND Python3_Interpreter_FOUND)
    add_test(NAME project_importer COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/importers/port/test_port.py)
    add_test(NAME unity_ui_importer COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/importers/unity_ui/test_import.py)
    if(TARGET aiverse_headless)
        set_tests_properties(project_importer PROPERTIES ENVIRONMENT "AIVERSE_PORT_HEADLESS=$<TARGET_FILE:aiverse_headless>")
    endif()
    add_test(NAME world_importer COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/importers/port/test_world.py)
    if(TARGET aiverse_headless)
        set_tests_properties(world_importer PROPERTIES ENVIRONMENT "AIVERSE_PORT_HEADLESS=$<TARGET_FILE:aiverse_headless>")
    endif()
    # Package catalog client (tools/pkg): local index, no network
    add_test(NAME aiverse_pkg COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/pkg/test_aiverse_pkg.py)
    add_test(NAME asset_packs COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/pkg/test_asset_packs.py)
    add_test(NAME aiverse_signing COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/pkg/test_aiverse_signing.py)
    # Cloud build tool (tools/cloudbuild): fake gh, real git repos, no network
    add_test(NAME cloud_build COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/cloudbuild/test_cloud_build.py)
    add_test(NAME branding_loader COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/branding/logo/loader.py --check)
    # Total Annihilation importer + HPI unpacker on made-up data (tools/importers/ta)
    add_test(NAME ta_importer COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/importers/ta/test_ta.py)
    if(TARGET aiverse_headless)
        set_tests_properties(ta_importer PROPERTIES ENVIRONMENT "AIVERSE_PORT_HEADLESS=$<TARGET_FILE:aiverse_headless>")
    endif()
endif()

# Unity URP materials, Shader Graph conversion and texture importer settings (agent-unity-materials):
# Python importer tests, aiverse_graphcheck (engine Shader Graph compiler on converted graphs), KTX2/ASTC writer tests.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_graphcheck tools/importers/unity_materials/graphcheck.cpp)
    target_link_libraries(aiverse_graphcheck PRIVATE aiverse_shader_graph)
    target_sources(aiverse_tests PRIVATE tools/aiversebuild/TextureCompress.cpp)
    if(Python3_Interpreter_FOUND)
        add_test(NAME unity_materials COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/importers/unity_materials/test_materials.py)
        set_tests_properties(unity_materials PROPERTIES ENVIRONMENT "AIVERSE_GRAPHCHECK=$<TARGET_FILE:aiverse_graphcheck>")
    endif()
endif()

# XR stage X2 (roadmap xr-ar): OpenXR binding table + live run against an OpenXR runtime with XR_MND_headless
# (Monado). Built when the Khronos loader is installed; exits 77 (SKIP) when no such runtime is running.
if(AIVERSE_BUILD_TESTS AND NOT AIVERSE_PLATFORM STREQUAL "web")
    find_package(OpenXR CONFIG QUIET)
    if(OpenXR_FOUND)
        add_executable(aiverse_openxr_input_tests tests/xr/openxr_input_tests.cpp engine/xr/OpenXrInput.cpp)
        target_include_directories(aiverse_openxr_input_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_features(aiverse_openxr_input_tests PRIVATE cxx_std_20)
        target_link_libraries(aiverse_openxr_input_tests PRIVATE OpenXR::openxr_loader)
        add_test(NAME xr_openxr_input COMMAND aiverse_openxr_input_tests)
        set_tests_properties(xr_openxr_input PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    endif()
    # XR stage X3: rig commands in the ECS tick (both numeric modes follow the build) and the presentation driver.
    add_executable(aiverse_xr_rig_tests tests/xr/xr_rig_tests.cpp engine/core/Fixed.cpp engine/data/Json.cpp)
    target_include_directories(aiverse_xr_rig_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
    target_compile_features(aiverse_xr_rig_tests PRIVATE cxx_std_20)
    add_test(NAME xr_rig COMMAND aiverse_xr_rig_tests)
    # XR stage X4: grab and throw (commands, holds, throws, physics bridge on a test scene, estimator, driver).
    add_executable(aiverse_xr_grab_tests tests/xr/xr_grab_tests.cpp engine/core/Fixed.cpp engine/data/Json.cpp)
    target_include_directories(aiverse_xr_grab_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
    target_compile_features(aiverse_xr_grab_tests PRIVATE cxx_std_20)
    add_test(NAME xr_grab COMMAND aiverse_xr_grab_tests)
    # XR stage X5: teleport (arc, landing checks, validated jumps, cooldown, driver and fade).
    add_executable(aiverse_xr_teleport_tests tests/xr/xr_teleport_tests.cpp engine/core/Fixed.cpp engine/data/Json.cpp)
    target_include_directories(aiverse_xr_teleport_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
    target_compile_features(aiverse_xr_teleport_tests PRIVATE cxx_std_20)
    add_test(NAME xr_teleport COMMAND aiverse_xr_teleport_tests)
    # XR stage X6: in-world UI panels (hit tests, pointer events, XR.UI context, poke, persistence).
    add_executable(aiverse_xr_world_ui_tests tests/xr/xr_world_ui_tests.cpp engine/core/Fixed.cpp engine/data/Json.cpp)
    target_include_directories(aiverse_xr_world_ui_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
    target_compile_features(aiverse_xr_world_ui_tests PRIVATE cxx_std_20)
    add_test(NAME xr_world_ui COMMAND aiverse_xr_world_ui_tests)
    # XR stage X6b: drawing in-world panels (quad matrix, laser and cursor from the world UI driver).
    add_executable(aiverse_xr_panel_view_tests tests/xr/xr_panel_view_tests.cpp engine/core/Fixed.cpp engine/data/Json.cpp)
    target_include_directories(aiverse_xr_panel_view_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
    target_compile_features(aiverse_xr_panel_view_tests PRIVATE cxx_std_20)
    add_test(NAME xr_panel_view COMMAND aiverse_xr_panel_view_tests)
    # XR stage X2b: controller haptics through the shared haptics system (XR controllers as gamepad slots).
    add_executable(aiverse_xr_haptics_tests tests/xr/xr_haptics_tests.cpp engine/platform/haptics/HapticsCommon.cpp
                   engine/platform/haptics/HapticsNone.cpp engine/core/Fixed.cpp engine/data/Json.cpp)
    target_include_directories(aiverse_xr_haptics_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
    target_compile_features(aiverse_xr_haptics_tests PRIVATE cxx_std_20)
    add_test(NAME xr_haptics COMMAND aiverse_xr_haptics_tests)
    # XR stage X7: phone AR core (recorded sessions, planes, hit tests, anchors, ECS mirror).
    add_executable(aiverse_xr_ar_session_tests tests/xr/ar_session_tests.cpp engine/core/Fixed.cpp engine/data/Json.cpp)
    target_include_directories(aiverse_xr_ar_session_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
    target_compile_features(aiverse_xr_ar_session_tests PRIVATE cxx_std_20)
    add_test(NAME xr_ar_session COMMAND aiverse_xr_ar_session_tests)
    # XR stage X8: conversions shared by the ARCore / ARKit backends (poses, plane outlines, light) and the stub.
    add_executable(aiverse_xr_ar_native_mapping_tests tests/xr/ar_native_mapping_tests.cpp engine/xr/ArNativeNone.cpp
                   engine/core/Fixed.cpp engine/data/Json.cpp)
    target_include_directories(aiverse_xr_ar_native_mapping_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
    target_compile_features(aiverse_xr_ar_native_mapping_tests PRIVATE cxx_std_20)
    add_test(NAME xr_ar_native_mapping COMMAND aiverse_xr_ar_native_mapping_tests)
    # XR stage X8b: AR device probe on a recorded session.
    add_executable(aiverse_xr_ar_probe_tests tests/xr/ar_probe_tests.cpp engine/xr/ArNativeNone.cpp engine/core/Fixed.cpp engine/data/Json.cpp)
    target_include_directories(aiverse_xr_ar_probe_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
    target_compile_features(aiverse_xr_ar_probe_tests PRIVATE cxx_std_20)
    add_test(NAME xr_ar_probe COMMAND aiverse_xr_ar_probe_tests)
    # XR stage X9a: WebXR frame protocol (decoder against frames packed by engine/platform/web/webxr.js).
    add_executable(aiverse_xr_webxr_protocol_tests tests/xr/webxr_protocol_tests.cpp engine/core/Fixed.cpp engine/data/Json.cpp)
    target_include_directories(aiverse_xr_webxr_protocol_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
    target_compile_features(aiverse_xr_webxr_protocol_tests PRIVATE cxx_std_20)
    add_test(NAME xr_webxr_protocol COMMAND aiverse_xr_webxr_protocol_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/xr/fixtures/webxr_frames.json)
    # XR stage X10b: tool helpers behind the xr_* MCP ops.
    add_executable(aiverse_xr_tools_tests tests/xr/xr_tools_tests.cpp engine/core/Fixed.cpp engine/data/Json.cpp)
    target_include_directories(aiverse_xr_tools_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
    target_compile_features(aiverse_xr_tools_tests PRIVATE cxx_std_20)
    add_test(NAME xr_tools COMMAND aiverse_xr_tools_tests)
    if(TARGET aiversemcp AND Python3_Interpreter_FOUND)
        add_test(NAME xr_mcp_recording COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/xr/mcp_recording.py $<TARGET_FILE:aiversemcp>)
    endif()
    find_program(AIVERSE_XR_NODE node)
    if(AIVERSE_XR_NODE)
        add_test(NAME xr_webxr_pack COMMAND ${AIVERSE_XR_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/xr/webxr_pack.mjs)
    endif()
endif()

# The game client's core (GameClient: menus, script UI, view scripts, input, audio): AiverseGame's
# main.cpp adds only the entry point; the editor's Game window hosts the same code (apps/editor/ClientHost.cpp).
# GameClient is split by responsibility (build memory): GameClient.cpp (members, init, frame, render
# services), input, match lifecycle and the Debug LivePatch / MARKUP hooks.
set(AIVERSE_GAME_CLIENT_SOURCES apps/client/GameClient.cpp apps/client/GameClientInput.cpp
    apps/client/GameClientMatch.cpp apps/client/GameClientLivePatch.cpp
    apps/client/ClientTelemetry.cpp   # opt-in device telemetry host (docs/device-telemetry.md)
    apps/client/ClientVideo.cpp       # REEL: VideoSource entities play with sound and in-world screens (docs/video.md)
    apps/client/ClientClip.cpp        # REEL: one-button clip recording (Clip.Record, docs/video.md)
    apps/client/ClientCutscene.cpp    # REEL: full-screen intro / cutscene videos (Video.Skip, docs/video.md)
    apps/client/ClientSplats.cpp      # splat scans: SplatScene entities (docs/splats.md)
    apps/client/ClientVoice.cpp)      # voice chat in the client (docs/voice-chat.md)
set(AIVERSE_CLIENT_CORE_SOURCES apps/client/ClientLoading.cpp ${AIVERSE_GAME_CLIENT_SOURCES} apps/client/ClientUi.cpp apps/client/ClientActions.cpp apps/client/ClientScript.cpp apps/client/ClientMods.cpp
    apps/client/ClientScriptCmd.cpp apps/client/ClientScriptUi.cpp apps/client/Minimap.cpp apps/client/Lobby.cpp apps/client/ClientFx.cpp
    apps/client/ClientPlanet.cpp apps/client/MinimapPlanet.cpp apps/client/ClientRegionInput.cpp
    apps/client/ClientBaked.cpp   # ClientBaked: the map's baked lighting (agent-lightbake)
    apps/client/ClientDirectControl.cpp apps/client/ClientViewCamera.cpp apps/client/ClientCommerce.cpp apps/client/ClientCity.cpp
    apps/client/ClientGameActionsLua.cpp)   # shared sendPercent/useAbility UI Lua; independent of gamepad
foreach(t ${AIVERSE_GAME_CLIENT_TARGETS})
    if(TARGET ${t})
        target_link_libraries(${t} PRIVATE aiverse_content_reader)   # streamed world: worker-thread project reader
        target_link_libraries(${t} PRIVATE aiverse_video_runtime)    # REEL video (ClientVideo.cpp)
        target_link_libraries(${t} PRIVATE aiverse_splat)            # splat scans (ClientSplats.cpp)
        if(AIVERSE_NEURAL_VOICES)
            target_link_libraries(${t} PRIVATE aiverse_speech_neural)   # VOCE "neural" voices (GameClient.cpp)
            target_compile_definitions(${t} PRIVATE AIVERSE_NEURAL_VOICES=1)
        endif()
        # GameClient uses Caverns payload types even with optional physics disabled.
        target_include_directories(${t} PRIVATE "${PROJECT_SOURCE_DIR}/third_party/box3d/include")
        target_sources(${t} PRIVATE ${AIVERSE_GAME_CLIENT_SOURCES})
        target_sources(${t} PRIVATE apps/client/ClientBaked.cpp)   # agent-lightbake
    endif()
endforeach()
# LivePatch Stage 35: desktop Debug native code hot reload in the game client (opt-in, AIVERSE_NATIVE_HOT_RELOAD).
if(AIVERSE_NATIVE_HOT_RELOAD AND TARGET aiverse_client AND TARGET aiverse_native_hot)
    target_link_libraries(aiverse_client PRIVATE aiverse_native_hot)
    target_compile_definitions(aiverse_client PRIVATE AIVERSE_NATIVE_HOT_RELOAD=1)
    set_target_properties(aiverse_client PROPERTIES ENABLE_EXPORTS ON)
    if(EMSCRIPTEN)
        # Keeps and exports every symbol, so a side module resolves engine C++ (GameCore, Json, libc++) from the game.
        # Archives are linked whole: aiverse_link_archives_once (platform/cmake/link_archives_once.py) drops the repeats CMake adds for
        # ordering (they would define the same symbols twice).
        target_link_options(aiverse_client PRIVATE -sMAIN_MODULE=1)
        aiverse_link_archives_once(aiverse_client)
    endif()
endif()
# Editor: play the project as in the game client, hosted in the Game window or in AiverseGame (apps/editor/EditorClientPlay.cpp)
set(_aiverse_test_hosted_view OFF)
if(AIVERSE_BUILD_TESTS AND (AIVERSE_PLATFORM STREQUAL "linux" OR AIVERSE_PLATFORM STREQUAL "macos"))
    set(_aiverse_test_hosted_view ON)
endif()
if(AIVERSE_BUILD_STUDIO_HTML5 OR _aiverse_test_hosted_view)
    # Shared game runtime host; editor shells own controls and native surfaces.
    # Existing in-game overlay rendering remains inside GameClient, not Studio UI.
    add_library(aiverse_hosted_client STATIC apps/client/HostedClient.cpp ${AIVERSE_CLIENT_CORE_SOURCES})
    if(NOT EMSCRIPTEN)
        target_link_libraries(aiverse_hosted_client PRIVATE aiverse_net_server)
    endif()
    target_include_directories(aiverse_hosted_client PUBLIC "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_hosted_client PUBLIC aiverse_runtime aiverse_game_view
        aiverse_net_city aiverse_splash aiverse_net aiverse_game_audio aiverse_atlas
        aiverse_ui aiverse_game_fx aiverse_i18n aiverse_content_reader AIVERSE::InputFlow aiverse_mods aiverse_video_runtime aiverse_online_lua aiverse_splat)
endif()
if(AIVERSE_ENABLE_PHYSICS)
    add_library(aiverse_deformed_mesh STATIC engine/view/game/DeformationMesh.cpp)
    target_link_libraries(aiverse_deformed_mesh PUBLIC aiverse_game_view AIVERSE::physics)
    set_property(SOURCE apps/client/GameClientMatch.cpp APPEND PROPERTY COMPILE_DEFINITIONS AIVERSE_DEFORMED_MESH=1)
    foreach(t ${AIVERSE_GAME_CLIENT_TARGETS} aiverse_hosted_client)
        if(TARGET ${t})
            target_link_libraries(${t} PRIVATE aiverse_deformed_mesh)
        endif()
    endforeach()
endif()
# Voice chat in game clients (game.json "voice", docs/voice-chat.md). Packaging turns it off for games without voice.
option(AIVERSE_CLIENT_WITH_VOICE "Include voice chat (Opus, microphone) in packaged clients" ON)
foreach(t ${AIVERSE_GAME_CLIENT_TARGETS} aiverse_hosted_client)
    if(TARGET ${t})
        if(AIVERSE_CLIENT_WITH_VOICE)
            target_link_libraries(${t} PRIVATE aiverse_voice_chat)
            if(TARGET aiverse_voice_relay_server)   # party voice on the standalone relay (online backend parties)
                target_link_libraries(${t} PRIVATE aiverse_voice_relay_server)
            endif()
        else()
            target_compile_definitions(${t} PRIVATE AIVERSE_CLIENT_NO_VOICE=1)
        endif()
    endif()
endforeach()
if(_aiverse_test_hosted_view)
    add_executable(aiverse_hosted_view_tests tests/hosted_view.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_link_libraries(aiverse_hosted_view_tests PRIVATE aiverse_runtime)
    if(TARGET aiverse_hosted_client)
        target_link_libraries(aiverse_hosted_view_tests PRIVATE aiverse_hosted_client)
        target_compile_definitions(aiverse_hosted_view_tests PRIVATE AIVERSE_TEST_HOSTED_CLIENT=1)
    endif()
    if(AIVERSE_PLATFORM STREQUAL "macos" AND TARGET aiverse_hosted_client)
        add_executable(aiverse_client_controls_frame tests/render/client_controls_frame.cpp)
        target_link_libraries(aiverse_client_controls_frame PRIVATE aiverse_client_runtime aiverse_hosted_client)
        add_test(NAME client_controls_frame COMMAND aiverse_client_controls_frame
            "${PROJECT_SOURCE_DIR}/demos/client-command-controls" "${PROJECT_SOURCE_DIR}/engine/assets")
        set_tests_properties(client_controls_frame PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE
            ENVIRONMENT "AIVERSE_BACKGROUND=1;AIVERSE_AUDIO=off;AIVERSE_SHADOWS=off")
        add_executable(aiverse_client_hybrid_ao_frame tests/render/client_hybrid_ao_frame.cpp)
        target_link_libraries(aiverse_client_hybrid_ao_frame PRIVATE aiverse_client_runtime aiverse_hosted_client)
        add_test(NAME client_hybrid_ao_frame COMMAND aiverse_client_hybrid_ao_frame
            "${PROJECT_SOURCE_DIR}/tests/render/fixtures/hybrid-ao-client"
            "${PROJECT_SOURCE_DIR}/engine/assets"
            "${CMAKE_CURRENT_BINARY_DIR}/hybrid-ao-client-captures")
        set_tests_properties(client_hybrid_ao_frame PROPERTIES
            LABELS "Lighting;LumaWeave;HybridTracing;GPU;Metal"
            TIMEOUT 180 RUN_SERIAL TRUE
            ENVIRONMENT "AIVERSE_BACKGROUND=1;AIVERSE_AUDIO=off;AIVERSE_SHADOWS=off;AIVERSE_SEED=7")
    endif()
    add_test(NAME aiverse_hosted_view_tests COMMAND aiverse_hosted_view_tests)
endif()

# Reusable algorithms are public to external native game modules as well as engine code.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_library_tests tests/libraries/tests.cpp)
    target_link_libraries(aiverse_library_tests PRIVATE AIVERSE::libraries)
    add_test(NAME aiverse_library_tests COMMAND aiverse_library_tests)
    add_executable(aiverse_oath_inventory_tests tests/libraries/oath_inventory_tests.cpp)
    target_link_libraries(aiverse_oath_inventory_tests PRIVATE aiverse_engine AIVERSE::gameplay_native)
    add_test(NAME library_oath_inventory COMMAND aiverse_oath_inventory_tests)
    add_executable(aiverse_oath_tests tests/libraries/oath_tests.cpp)
    target_link_libraries(aiverse_oath_tests PRIVATE AIVERSE::lib_tag_conditions AIVERSE::lib_ecs_impact_damage)
    add_test(NAME library_oath COMMAND aiverse_oath_tests)
    add_executable(aiverse_fold_tests tests/libraries/fold_tests.cpp)
    target_link_libraries(aiverse_fold_tests PRIVATE AIVERSE::lib_portals_rewind)
    add_test(NAME library_fold COMMAND aiverse_fold_tests)

    add_executable(aiverse_library_noise_tests tests/libraries/noise_tests.cpp)
    target_link_libraries(aiverse_library_noise_tests PRIVATE AIVERSE::lib_noise)
    add_test(NAME library_noise COMMAND aiverse_library_noise_tests)
    add_executable(aiverse_library_devicelink_tests tests/libraries/devicelink_tests.cpp)
    target_link_libraries(aiverse_library_devicelink_tests PRIVATE AIVERSE::lib_devicelink)
    add_test(NAME library_devicelink COMMAND aiverse_library_devicelink_tests ${CMAKE_CURRENT_SOURCE_DIR}/libraries/devices/profiles)
    add_executable(aiverse_forensics_tests tests/libraries/forensics_tests.cpp)
    target_link_libraries(aiverse_forensics_tests PRIVATE AIVERSE::libraries)
    add_test(NAME library_forensics COMMAND aiverse_forensics_tests)
    add_executable(aiverse_glyph_tests tests/libraries/glyph_tests.cpp)
    target_link_libraries(aiverse_glyph_tests PRIVATE AIVERSE::lib_object_interactions aiverse_i18n_tables)
    if(MSVC)
        target_compile_options(aiverse_glyph_tests PRIVATE /W4 /WX)
    else()
        target_compile_options(aiverse_glyph_tests PRIVATE -Wall -Wextra -Werror -pedantic)
    endif()
    add_test(NAME library_glyph COMMAND aiverse_glyph_tests)
    add_executable(aiverse_library_process_simulation_tests tests/libraries/process_simulation_tests.cpp)
    target_link_libraries(aiverse_library_process_simulation_tests PRIVATE AIVERSE::lib_process_simulation)
    if(MSVC)
        target_compile_options(aiverse_library_process_simulation_tests PRIVATE /W4 /WX)
    else()
        target_compile_options(aiverse_library_process_simulation_tests PRIVATE -Wall -Wextra -Werror -pedantic)
    endif()
    add_test(NAME library_process_simulation COMMAND aiverse_library_process_simulation_tests)
    add_executable(aiverse_library_process_optimizer_tests tests/libraries/process_optimizer_tests.cpp)
    target_link_libraries(aiverse_library_process_optimizer_tests PRIVATE AIVERSE::lib_process_simulation)
    if(MSVC)
        target_compile_options(aiverse_library_process_optimizer_tests PRIVATE /W4 /WX)
    else()
        target_compile_options(aiverse_library_process_optimizer_tests PRIVATE -Wall -Wextra -Werror -pedantic)
    endif()
    add_test(NAME library_process_optimizer COMMAND aiverse_library_process_optimizer_tests)
    add_executable(aiverse_library_process_validation_tests tests/libraries/process_validation_tests.cpp)
    target_link_libraries(aiverse_library_process_validation_tests PRIVATE AIVERSE::lib_process_simulation)
    if(MSVC)
        target_compile_options(aiverse_library_process_validation_tests PRIVATE /W4 /WX)
    else()
        target_compile_options(aiverse_library_process_validation_tests PRIVATE -Wall -Wextra -Werror -pedantic)
    endif()
    add_test(NAME library_process_validation COMMAND aiverse_library_process_validation_tests)
endif()

# Meta-game policies: CPU-only tests, usable independently of a game or GPU.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_meta_tests tests/meta/tests.cpp)
    target_link_libraries(aiverse_meta_tests PRIVATE aiverse::meta)
    add_test(NAME aiverse_meta_tests COMMAND aiverse_meta_tests)
endif()

if(AIVERSE_BUILD_TOOLS)
    add_executable(aiverse_meta_validate tools/meta/validate.cpp)
    target_link_libraries(aiverse_meta_validate PRIVATE aiverse::meta)
endif()

if(AIVERSE_BUILD_TESTS AND Python3_Interpreter_FOUND)
    add_test(NAME meta_native_link COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/meta/native_link.py ${CMAKE_COMMAND})
endif()


if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_gameplay_tests tests/libraries/gameplay_tests.cpp)
    target_link_libraries(aiverse_gameplay_tests PRIVATE AIVERSE::gameplay_native aiverse_engine)
    add_test(NAME aiverse_gameplay_tests COMMAND aiverse_gameplay_tests)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME aiverse_gameplay_generated COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/libraries/generate_gameplay.py --check)
        add_test(NAME aiverse_gameplay_tools COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/libraries/gameplay_tools.py)
        # Python tempfile on some macOS runners chooses /var/folders/...,
        # where nested CMake configure_file() has failed with ENOTTY.
        # Use the build filesystem for temporary project checks instead.
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/aiverse-test-tmp")
        set_tests_properties(aiverse_gameplay_tools PROPERTIES
            ENVIRONMENT "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}/aiverse-test-tmp")
        # Test the headless executable built from THIS worktree/config,
        # not a stale build/.temp binary or an inherited shell setting.
        if(TARGET aiverse_headless)
            set_tests_properties(aiverse_gameplay_tools PROPERTIES
                ENVIRONMENT "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}/aiverse-test-tmp;AIVERSE_HEADLESS=$<TARGET_FILE:aiverse_headless>")
        endif()
    endif()
endif()

# Reusable application packages: host policies remain independent of the simulation.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_app_tests tests/libraries/app_tests.cpp)
    target_link_libraries(aiverse_app_tests PRIVATE AIVERSE::libraries)
    add_test(NAME aiverse_app_tests COMMAND aiverse_app_tests)
    if(TARGET aiverse::meta)
        add_executable(aiverse_app_meta_tests tests/libraries/app_meta_tests.cpp)
        target_link_libraries(aiverse_app_meta_tests PRIVATE AIVERSE::libraries aiverse::meta)
        add_test(NAME aiverse_app_meta_tests COMMAND aiverse_app_meta_tests)
    endif()
endif()
if(AIVERSE_BUILD_TOOLS)
    add_executable(aiverse_app_tools tools/libraries/app_main.cpp)
    target_link_libraries(aiverse_app_tools PRIVATE AIVERSE::gameplay_native aiverse_engine)
endif()

# Extended meta service remains host-side, outside deterministic match callbacks.
if(AIVERSE_BUILD_TOOLS)
    add_executable(aiverse_meta_service tools/meta/service_main.cpp)
    target_link_libraries(aiverse_meta_service PRIVATE aiverse::meta)
endif()
# Online backend end to end (docs/online-backend.md): reference server + battle server + meta service + C++ client.
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_online_tests AND TARGET aiverse_battle AND TARGET aiverse_server AND TARGET aiverse_meta_service
   AND TARGET aiverse_voice_relay_app)
    add_test(NAME online_backend COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/online/online_backend_test.py
        --client $<TARGET_FILE:aiverse_online_tests> --battle $<TARGET_FILE:aiverse_battle> --server $<TARGET_FILE:aiverse_server>
        --meta $<TARGET_FILE:aiverse_meta_service> --voice $<TARGET_FILE:aiverse_voice_relay_app>)
    set_tests_properties(online_backend PROPERTIES LABELS "NET" TIMEOUT 300)
    if(WIN32)
        # Avoid CPU contention during the initial worker startup window on Windows CI.
        set_tests_properties(online_backend PROPERTIES RUN_SERIAL TRUE)
    endif()
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_meta_service_tests tests/meta/service_tests.cpp)
    target_link_libraries(aiverse_meta_service_tests PRIVATE aiverse::meta AIVERSE::meta_world)
    add_test(NAME meta_service COMMAND aiverse_meta_service_tests ${CMAKE_CURRENT_SOURCE_DIR}/examples/meta/service.json)
endif()

# FPS is an independent GameModule; RTS lockstep remains available unchanged.
add_subdirectory(engine/actor)

# Live ECS region attachment and authority-crossing fixture, without game assets.
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_engine AND TARGET aiverse_world)
    add_executable(aiverse_region_ecs_bridge_test tests/world/region_ecs_bridge_test.cpp)
    target_link_libraries(aiverse_region_ecs_bridge_test PRIVATE aiverse_engine aiverse_world)
    add_test(NAME region_ecs_bridge_test COMMAND aiverse_region_ecs_bridge_test)
    set_tests_properties(region_ecs_bridge_test PROPERTIES LABELS "World;ECS")
endif()


# Host-only offline TerraWeave atlas baker: not linked into any game module.
# Uses the same optional WorldScene Horizon manifest and pure C++20 bake API.
if(AIVERSE_BUILD_TOOLS AND NOT EMSCRIPTEN)
    add_executable(aiverse_horizon_bake tools/horizon/main.cpp)
    target_link_libraries(aiverse_horizon_bake PRIVATE aiverse_world aiverse_models aiverse_zstd_dec)
endif()
# Opt-in additive scene collision namespaces use the existing
# aiverse_world / CollisionStream library. Define these after engine/actor
# has created aiverse_world, not in the early aiverse_engine-only test group.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_ecs_scene_collision_namespaces_test
        tests/ecs_scene_collision_namespaces_test.cpp)
    target_link_libraries(aiverse_ecs_scene_collision_namespaces_test PRIVATE
        aiverse_world aiverse_engine)
    add_test(NAME ecs_scene_collision_namespaces_test
        COMMAND aiverse_ecs_scene_collision_namespaces_test)

    add_executable(aiverse_ecs_scene_collision_bridge_test
        tests/ecs_scene_collision_bridge_test.cpp)
    target_link_libraries(aiverse_ecs_scene_collision_bridge_test PRIVATE
        aiverse_world aiverse_engine)
    add_test(NAME ecs_scene_collision_bridge_test
        COMMAND aiverse_ecs_scene_collision_bridge_test)
endif()

# Real genre-adapter validation: both production GameModules, v9 disk states,
# canonical command order, COW snapshots, replay and FPS ECS authority.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_ecs_real_host_replay_test
        tests/ecs_real_host_replay_test.cpp)
    target_link_libraries(aiverse_ecs_real_host_replay_test PRIVATE
        aiverse_game aiverse_actor)
    target_compile_definitions(aiverse_ecs_real_host_replay_test PRIVATE
        AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    add_test(NAME ecs_real_host_replay_test COMMAND aiverse_ecs_real_host_replay_test)
endif()
# Demonstrate that one ECS projectile/impact mechanic can serve unrelated
# shooter and strategy hosts. Public libraries + shared collision only;
# neither aiverse_game nor aiverse_actor is linked to the test.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_ecs_projectile_composition_test
        tests/ecs_projectile_composition_test.cpp)
    target_link_libraries(aiverse_ecs_projectile_composition_test PRIVATE
        aiverse_engine aiverse_world AIVERSE::libraries)
    add_test(NAME ecs_projectile_composition_test
        COMMAND aiverse_ecs_projectile_composition_test)
    add_executable(aiverse_ecs_cross_host_projectile_test
        tests/ecs_cross_host_projectile_test.cpp)
    target_link_libraries(aiverse_ecs_cross_host_projectile_test PRIVATE
        aiverse_engine aiverse_world AIVERSE::libraries)
    add_test(NAME ecs_cross_host_projectile_test
        COMMAND aiverse_ecs_cross_host_projectile_test)
    add_executable(aiverse_ecs_cross_host_weapon_pipeline_test
        tests/ecs_cross_host_weapon_pipeline_test.cpp)
    target_link_libraries(aiverse_ecs_cross_host_weapon_pipeline_test PRIVATE
        aiverse_engine aiverse_world AIVERSE::libraries)
    add_test(NAME ecs_cross_host_weapon_pipeline_test
        COMMAND aiverse_ecs_cross_host_weapon_pipeline_test)
    add_executable(aiverse_ecs_cross_genre_anatomy_test
        tests/ecs_cross_genre_anatomy_test.cpp)
    target_link_libraries(aiverse_ecs_cross_genre_anatomy_test PRIVATE
        aiverse_engine AIVERSE::lib_anatomy_damage)
    add_test(NAME ecs_cross_genre_anatomy_test
        COMMAND aiverse_ecs_cross_genre_anatomy_test "${CMAKE_CURRENT_SOURCE_DIR}/examples/libraries/mechanics/anatomy")
    add_executable(aiverse_ecs_kinematic_projectile_test
        tests/ecs_kinematic_projectile_test.cpp)
    target_link_libraries(aiverse_ecs_kinematic_projectile_test PRIVATE
        aiverse_engine aiverse_world AIVERSE::libraries)
    add_test(NAME ecs_kinematic_projectile_test
        COMMAND aiverse_ecs_kinematic_projectile_test)
    add_executable(aiverse_ecs_cross_host_impact_queue_test
        tests/ecs_cross_host_impact_queue_test.cpp)
    target_link_libraries(aiverse_ecs_cross_host_impact_queue_test PRIVATE
        aiverse_engine AIVERSE::lib_ecs_impact_queue)
    add_test(NAME ecs_cross_host_impact_queue_test
        COMMAND aiverse_ecs_cross_host_impact_queue_test)
    add_executable(aiverse_nexus_damage_tests tests/libraries/nexus_damage_tests.cpp)
    target_link_libraries(aiverse_nexus_damage_tests PRIVATE AIVERSE::lib_ecs_impact_damage)
    add_test(NAME library_nexus_damage COMMAND aiverse_nexus_damage_tests)
    add_executable(aiverse_nexus_channels_tests tests/libraries/nexus_channels_tests.cpp)
    target_link_libraries(aiverse_nexus_channels_tests PRIVATE
        aiverse_engine AIVERSE::lib_ecs_locomotion AIVERSE::lib_ecs_impact_damage)
    add_test(NAME library_nexus_channels COMMAND aiverse_nexus_channels_tests)
    add_executable(aiverse_ecs_integer_health_commit_test
        tests/ecs_integer_health_commit_test.cpp)
    target_link_libraries(aiverse_ecs_integer_health_commit_test PRIVATE
        aiverse_engine AIVERSE::lib_ecs_impact_damage)
    add_test(NAME ecs_integer_health_commit_test
        COMMAND aiverse_ecs_integer_health_commit_test)
    add_executable(aiverse_ecs_hitscan_selection_test
        tests/ecs_hitscan_selection_test.cpp)
    target_link_libraries(aiverse_ecs_hitscan_selection_test PRIVATE
        aiverse_engine aiverse_world AIVERSE::libraries)
    add_test(NAME ecs_hitscan_selection_test
        COMMAND aiverse_ecs_hitscan_selection_test)
    add_executable(aiverse_ecs_hitscan_resolution_test
        tests/ecs_hitscan_resolution_test.cpp)
    target_link_libraries(aiverse_ecs_hitscan_resolution_test PRIVATE
        aiverse_engine aiverse_world AIVERSE::libraries)
    add_test(NAME ecs_hitscan_resolution_test
        COMMAND aiverse_ecs_hitscan_resolution_test)
    # Reactive targets (museum range hall and any native project): zones, reset, gating, replay.
    add_executable(aiverse_ecs_reactive_targets_test
        tests/ecs_reactive_targets_test.cpp)
    target_link_libraries(aiverse_ecs_reactive_targets_test PRIVATE
        aiverse_engine aiverse_world AIVERSE::lib_ecs_reactive_targets)
    add_test(NAME ecs_reactive_targets_test
        COMMAND aiverse_ecs_reactive_targets_test)
    # NEREID Water stage 1: native shared ECS sampling in unrelated host modules.
    add_executable(aiverse_ecs_nereid_water_test tests/ecs_nereid_water_test.cpp)
    target_link_libraries(aiverse_ecs_nereid_water_test PRIVATE
        aiverse_engine AIVERSE::lib_nereid_water)
    add_test(NAME ecs_nereid_water_test COMMAND aiverse_ecs_nereid_water_test)
    # NEREID stage 2: shared deterministic buoyancy/drag policy.
    add_executable(aiverse_ecs_nereid_buoyancy_test tests/ecs_nereid_buoyancy_test.cpp)
    target_link_libraries(aiverse_ecs_nereid_buoyancy_test PRIVATE
        aiverse_engine AIVERSE::lib_nereid_buoyancy)
    add_test(NAME ecs_nereid_buoyancy_test COMMAND aiverse_ecs_nereid_buoyancy_test)
    # NEREID on spheres: radial sampling, currents and buoyancy for planet seas.
    add_executable(aiverse_ecs_nereid_sphere_water_test tests/ecs_nereid_sphere_water_test.cpp)
    target_link_libraries(aiverse_ecs_nereid_sphere_water_test PRIVATE
        aiverse_engine AIVERSE::lib_nereid_buoyancy)
    add_test(NAME ecs_nereid_sphere_water_test COMMAND aiverse_ecs_nereid_sphere_water_test)
    # NEREID stage 3: deterministic polygon/spline shapes and native persistence.
    add_executable(aiverse_ecs_nereid_geometry_test tests/ecs_nereid_geometry_test.cpp)
    target_link_libraries(aiverse_ecs_nereid_geometry_test PRIVATE
        aiverse_engine AIVERSE::lib_nereid_water)
    add_test(NAME ecs_nereid_geometry_test COMMAND aiverse_ecs_nereid_geometry_test)
    add_executable(aiverse_ecs_nereid_river_grade_test tests/ecs_nereid_river_grade_test.cpp)
    target_link_libraries(aiverse_ecs_nereid_river_grade_test PRIVATE aiverse_models aiverse_world aiverse_zstd_dec AIVERSE::lib_nereid_water)
    add_test(NAME ecs_nereid_river_grade_test COMMAND aiverse_ecs_nereid_river_grade_test)
    # NEREID stage 4: transient spatial query index, parity and rollback.
    add_executable(aiverse_ecs_nereid_query_index_test tests/ecs_nereid_query_index_test.cpp)
    target_link_libraries(aiverse_ecs_nereid_query_index_test PRIVATE
        aiverse_engine AIVERSE::lib_nereid_water)
    add_test(NAME ecs_nereid_query_index_test COMMAND aiverse_ecs_nereid_query_index_test)
    # NEREID stage 5: read-only legacy waterNetwork raster import parity.
    # Link only legacy water's data source rather than all RTS/editor/renderer.
    add_executable(aiverse_ecs_nereid_legacy_raster_test
        tests/ecs_nereid_legacy_raster_test.cpp
        engine/view/game/GameWater.cpp)
    target_link_libraries(aiverse_ecs_nereid_legacy_raster_test PRIVATE
        aiverse_engine AIVERSE::lib_nereid_water)
    add_test(NAME ecs_nereid_legacy_raster_test
        COMMAND aiverse_ecs_nereid_legacy_raster_test)
    # NEREID stage 6: adaptive/indexed sampling parity and native-game setup.
    add_executable(aiverse_ecs_nereid_native_pipeline_test
        tests/ecs_nereid_native_pipeline_test.cpp)
    target_link_libraries(aiverse_ecs_nereid_native_pipeline_test PRIVATE
        aiverse_engine AIVERSE::lib_nereid_buoyancy)
    add_test(NAME ecs_nereid_native_pipeline_test
        COMMAND aiverse_ecs_nereid_native_pipeline_test)
    # Diagnostic only: performance timings must not be a CI correctness gate.
    add_executable(aiverse_ecs_nereid_sampling_bench
        tests/ecs_nereid_sampling_bench.cpp)
    target_link_libraries(aiverse_ecs_nereid_sampling_bench PRIVATE
        aiverse_engine AIVERSE::lib_nereid_water)
    # NEREID stage 7B: presentation-only surface mesh, no gfx dependency.
    add_executable(aiverse_ecs_nereid_surface_mesh_test
        tests/ecs_nereid_surface_mesh_test.cpp)
    target_link_libraries(aiverse_ecs_nereid_surface_mesh_test PRIVATE
        aiverse_engine AIVERSE::lib_nereid_water)
    add_test(NAME ecs_nereid_surface_mesh_test COMMAND aiverse_ecs_nereid_surface_mesh_test)
    add_executable(aiverse_scene_capture_cache_policy_test tests/render/scene_capture_cache_policy.cpp)
    target_include_directories(aiverse_scene_capture_cache_policy_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_scene_capture_cache_policy_test PRIVATE cxx_std_20)
    add_test(NAME scene_capture_cache_policy COMMAND aiverse_scene_capture_cache_policy_test)
    set_tests_properties(scene_capture_cache_policy PROPERTIES LABELS "NEREID;Render;CPU")
    add_executable(aiverse_nereid_ripple_index_test tests/render/nereid_ripple_index.cpp)
    target_include_directories(aiverse_nereid_ripple_index_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nereid_ripple_index_test PRIVATE cxx_std_20)
    add_test(NAME nereid_ripple_index COMMAND aiverse_nereid_ripple_index_test)
    add_executable(aiverse_nereid_ripple_atlas_test tests/render/nereid_ripple_atlas.cpp)
    target_include_directories(aiverse_nereid_ripple_atlas_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nereid_ripple_atlas_test PRIVATE cxx_std_20)
    add_test(NAME nereid_ripple_atlas COMMAND aiverse_nereid_ripple_atlas_test)
    add_executable(aiverse_nereid_ripple_scheduler_test tests/render/nereid_ripple_scheduler.cpp)
    target_include_directories(aiverse_nereid_ripple_scheduler_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nereid_ripple_scheduler_test PRIVATE cxx_std_20)
    add_test(NAME nereid_ripple_scheduler COMMAND aiverse_nereid_ripple_scheduler_test)
    add_executable(aiverse_nereid_ripple_feedback_test tests/render/nereid_ripple_feedback.cpp)
    target_include_directories(aiverse_nereid_ripple_feedback_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nereid_ripple_feedback_test PRIVATE cxx_std_20)
    add_test(NAME nereid_ripple_feedback COMMAND aiverse_nereid_ripple_feedback_test)
    add_executable(aiverse_nereid_water_governor_test tests/render/nereid_water_governor.cpp)
    target_include_directories(aiverse_nereid_water_governor_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nereid_water_governor_test PRIVATE cxx_std_20)
    add_test(NAME nereid_water_governor COMMAND aiverse_nereid_water_governor_test)
    add_executable(aiverse_nereid_mobile_lite_test tests/render/nereid_mobile_lite.cpp)
    target_include_directories(aiverse_nereid_mobile_lite_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nereid_mobile_lite_test PRIVATE cxx_std_20)
    add_test(NAME nereid_mobile_lite COMMAND aiverse_nereid_mobile_lite_test)
    add_executable(aiverse_shader_source_storage_test tests/render/shader_source_storage.cpp)
    target_include_directories(aiverse_shader_source_storage_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_shader_source_storage_test PRIVATE cxx_std_20)
    add_test(NAME shader_source_storage COMMAND aiverse_shader_source_storage_test)
    # NEREID stage 7C: Renderer3D source/GLSL/MSL bridge contract.
    add_executable(aiverse_ecs_nereid_renderer_contract_test
        tests/ecs_nereid_renderer_contract_test.cpp)
    target_link_libraries(aiverse_ecs_nereid_renderer_contract_test PRIVATE
        aiverse_engine aiverse_world aiverse_models AIVERSE::lib_nereid_water)
    add_test(NAME ecs_nereid_renderer_contract_test
        COMMAND aiverse_ecs_nereid_renderer_contract_test)
    # Legacy cell water -> NEREID conversion (CPU-only).
    add_executable(aiverse_game_water_nereid_test tests/game_water_nereid_test.cpp)
    target_link_libraries(aiverse_game_water_nereid_test PRIVATE
        aiverse_engine aiverse_world aiverse_models AIVERSE::lib_nereid_water)
    add_test(NAME game_water_nereid_test COMMAND aiverse_game_water_nereid_test)
    # NEREID large-world ocean LOD: legacy coverage, stitched rings (CPU-only).
    add_executable(aiverse_ecs_nereid_ocean_lod_test
        tests/ecs_nereid_ocean_lod_test.cpp)
    target_link_libraries(aiverse_ecs_nereid_ocean_lod_test PRIVATE
        aiverse_engine aiverse_world aiverse_models AIVERSE::lib_nereid_water)
    add_test(NAME ecs_nereid_ocean_lod_test
        COMMAND aiverse_ecs_nereid_ocean_lod_test
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/nereid/ocean-large-world.json)
    add_executable(aiverse_ecs_nereid_spectral_sea_test tests/ecs_nereid_spectral_sea_test.cpp)
    target_link_libraries(aiverse_ecs_nereid_spectral_sea_test PRIVATE aiverse_models aiverse_world aiverse_zstd_dec AIVERSE::lib_nereid_water)
    add_test(NAME ecs_nereid_spectral_sea_test COMMAND aiverse_ecs_nereid_spectral_sea_test)
    # NEREID stages 41-44: JSON links, reference/indexed/scene flow parity
    # and shader-only water mesh upload identity (CPU-only).
    add_executable(aiverse_ecs_nereid_confluence_contract_test
        tests/ecs_nereid_confluence_contract_test.cpp)
    target_link_libraries(aiverse_ecs_nereid_confluence_contract_test PRIVATE
        aiverse_engine aiverse_world AIVERSE::lib_nereid_water)
    add_test(NAME ecs_nereid_confluence_contract_test
        COMMAND aiverse_ecs_nereid_confluence_contract_test)
    # Review fixes 2026-11-21: rock erosion, flood carry/flow/ports, wake cull, cascades.
    add_executable(aiverse_ecs_nereid_review_fixes_test
        tests/ecs_nereid_review_fixes_test.cpp)
    target_link_libraries(aiverse_ecs_nereid_review_fixes_test PRIVATE
        aiverse_engine aiverse_world AIVERSE::lib_nereid_water)
    add_test(NAME ecs_nereid_review_fixes_test
        COMMAND aiverse_ecs_nereid_review_fixes_test)
    # Review fixes 2026-11-21: TerraWeave resident tile rebuilds, dirty records, wind patch uploads.
    add_executable(aiverse_terraweave_review_fixes_test tests/terraweave_review_fixes_test.cpp)
    target_link_libraries(aiverse_terraweave_review_fixes_test PRIVATE
        aiverse_world aiverse_models aiverse_macro_gpu aiverse_zstd_dec AIVERSE::lib_nereid_water)
    add_test(NAME terraweave_review_fixes COMMAND aiverse_terraweave_review_fixes_test)

    # Header-only, platform-independent geometry clipmap topology and plans.
    add_executable(aiverse_geometry_clipmap_test tests/geometry_clipmap_test.cpp)
    target_include_directories(aiverse_geometry_clipmap_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME geometry_clipmap COMMAND aiverse_geometry_clipmap_test)
    set_tests_properties(geometry_clipmap PROPERTIES LABELS "TerraWeave;Renderer3D;CPU")

    add_executable(aiverse_geometry_clipmap_height_test tests/geometry_clipmap_height_test.cpp)
    target_include_directories(aiverse_geometry_clipmap_height_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME geometry_clipmap_height COMMAND aiverse_geometry_clipmap_height_test)
    set_tests_properties(geometry_clipmap_height PROPERTIES LABELS "TerraWeave;Renderer3D;RHI;CPU")

    add_executable(aiverse_geometry_clipmap_gpu_test tests/geometry_clipmap_gpu_test.cpp)
    target_include_directories(aiverse_geometry_clipmap_gpu_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_geometry_clipmap_gpu_test PRIVATE Threads::Threads aiverse_macro)
    add_test(NAME geometry_clipmap_gpu_contract COMMAND aiverse_geometry_clipmap_gpu_test)
    set_tests_properties(geometry_clipmap_gpu_contract PROPERTIES LABELS "TerraWeave;Renderer3D;RHI;CPU")

    add_executable(aiverse_geometry_clipmap_coverage_test tests/geometry_clipmap_coverage_test.cpp)
    target_include_directories(aiverse_geometry_clipmap_coverage_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME geometry_clipmap_coverage COMMAND aiverse_geometry_clipmap_coverage_test)
    set_tests_properties(geometry_clipmap_coverage PROPERTIES LABELS "TerraWeave;Renderer3D;CPU")

    add_executable(aiverse_geometry_clipmap_masked_test tests/geometry_clipmap_masked_test.cpp)
    target_include_directories(aiverse_geometry_clipmap_masked_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME geometry_clipmap_masked COMMAND aiverse_geometry_clipmap_masked_test)
    set_tests_properties(geometry_clipmap_masked PROPERTIES LABELS "TerraWeave;Renderer3D;CPU")

    add_executable(aiverse_terrain_control_map_test tests/terrain_control_map_test.cpp)
    target_include_directories(aiverse_terrain_control_map_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_terrain_control_map_test PRIVATE Threads::Threads)
    add_test(NAME terrain_control_map COMMAND aiverse_terrain_control_map_test)
    set_tests_properties(terrain_control_map PROPERTIES LABELS "TerraWeave;Renderer3D;RHI;CPU")
    # Shared stochastic tiling of repeating ground PBR maps: deterministic
    # tile-period metric (plain / legacy detile / stochastic) and shader wiring.
    add_executable(aiverse_stochastic_tile_tests tests/render/stochastic_tile_test.cpp)
    target_include_directories(aiverse_stochastic_tile_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_stochastic_tile_tests PRIVATE Threads::Threads aiverse_macro)
    add_test(NAME stochastic_tile COMMAND aiverse_stochastic_tile_tests)
    set_tests_properties(stochastic_tile PROPERTIES LABELS "PRISMA;TerraWeave;Renderer3D;CPU")
    # Real NativeModule instantiated by GameCore, exercising GameSave and COW.
    add_executable(aiverse_ecs_native_unit_integration_test tests/ecs_native_unit_integration_test.cpp)
    target_link_libraries(aiverse_ecs_native_unit_integration_test PRIVATE aiverse_game)
    target_compile_definitions(aiverse_ecs_native_unit_integration_test PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    add_test(NAME ecs_native_unit_integration_test COMMAND aiverse_ecs_native_unit_integration_test)
    add_executable(aiverse_ecs_ai_waypoints_gamecore_test tests/ecs_ai_waypoints_gamecore_test.cpp
        examples/native/universal_ai/native/WaypointModule.cpp)
    target_link_libraries(aiverse_ecs_ai_waypoints_gamecore_test PRIVATE aiverse_game AIVERSE::lib_behavior)
    add_test(NAME ecs_ai_waypoints_gamecore_test COMMAND aiverse_ecs_ai_waypoints_gamecore_test
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/native/universal_ai)
    set_tests_properties(ecs_ai_waypoints_gamecore_test PROPERTIES LABELS "AI;ECS" TIMEOUT 120)
    add_executable(aiverse_ecs_transmute_gamecore_test tests/ecs_transmute_gamecore_test.cpp)
    target_link_libraries(aiverse_ecs_transmute_gamecore_test PRIVATE aiverse_game aiverse_net AIVERSE::lib_behavior AIVERSE::lib_transmute)
    add_test(NAME ecs_transmute_gamecore_test COMMAND aiverse_ecs_transmute_gamecore_test
        "${PROJECT_SOURCE_DIR}/tests/checksums/games/triggerlab"
        "${PROJECT_SOURCE_DIR}/examples/native/transmute/ai/transmute.json")

    add_executable(aiverse_ecs_ai_gather_gamecore_test tests/ecs_ai_gather_gamecore_test.cpp
        examples/native/universal_ai_gather/native/GatherModule.cpp)
    target_link_libraries(aiverse_ecs_ai_gather_gamecore_test PRIVATE aiverse_game AIVERSE::lib_behavior)
    add_test(NAME ecs_ai_gather_gamecore_test COMMAND aiverse_ecs_ai_gather_gamecore_test
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/native/universal_ai_gather)
    set_tests_properties(ecs_ai_gather_gamecore_test PROPERTIES LABELS "AI;ECS" TIMEOUT 180)
    # Gameplay Lua -> C++ port (2026-12-05): the sample projects' native modules reproduce the outcomes of
    # their former Lua rules (baseline recorded from the Lua version: tests/lua_port/baseline.txt).
    add_executable(aiverse_lua_port_parity_test tests/lua_port_parity_test.cpp
        examples/genres/rts/action-rpg/native/GameRules.cpp examples/genres/rts/survivors/native/GameRules.cpp
        examples/genres/rts/tower-defense/native/GameRules.cpp examples/genres/rts/moba/native/GameRules.cpp
        examples/genres/rts/idle/native/GameRules.cpp examples/genres/rts/city-builder/native/GameRules.cpp
        examples/genres/rts/colony/native/GameRules.cpp examples/genres/rts/survival/native/GameRules.cpp
        demos/order-upgrade/native/CourtyardRules.cpp demos/campaign-encounter/native/EncounterRules.cpp
        demos/selection-targeting/native/SelectionRules.cpp)
    target_link_libraries(aiverse_lua_port_parity_test PRIVATE aiverse_game)
    # The baseline digests are bit-exact goldens: compared in the deterministic mode only; the float
    # build still plays every project and seed to the end.
    if(AIVERSE_NUMERIC_MODE STREQUAL "float")
        add_test(NAME lua_port_parity COMMAND aiverse_lua_port_parity_test ${CMAKE_CURRENT_SOURCE_DIR})
    else()
        add_test(NAME lua_port_parity COMMAND aiverse_lua_port_parity_test ${CMAKE_CURRENT_SOURCE_DIR}
            --expect ${CMAKE_CURRENT_SOURCE_DIR}/tests/lua_port/baseline.txt)
    endif()
    set_tests_properties(lua_port_parity PROPERTIES LABELS "Gameplay;ECS" TIMEOUT 600)

    # Native module sources that no other Linux target compiles (examples, demos, game modules built only by
    # aiversebuild for their projects). Compile-only, never linked: an engine API change that breaks one of them
    # fails the build here instead of in a user's project (ECS-only E4.0).
    set(AIVERSE_NATIVE_SOURCES_CHECK
        demos/fog-memory/native/FogTour.cpp
        examples/meta/native/Main.cpp
        examples/native/income/Income.cpp
        examples/native/libraries/ActionBotsConsumer.cpp
        examples/native/libraries/AppConsumer.cpp
        examples/native/libraries/BotConsumer.cpp
        examples/native/libraries/CardsTurnsConsumer.cpp
        examples/native/libraries/EncounterConsumer.cpp
        examples/native/libraries/LibraryDemo.cpp
        examples/native/libraries/ProductionSurvivalConsumer.cpp
        examples/native/libraries/ProgressionConsumer.cpp
        examples/native/libraries/PuzzlesConsumer.cpp
        examples/native/libraries/SystemsConsumer.cpp
        examples/native/libraries/ToolkitConsumer.cpp
        examples/native/libraries/VehiclesSportsConsumer.cpp
        examples/native/strategy/AdmissionConsumer.cpp
        examples/native/strategy/Probe.cpp
        examples/native/strategy/SessionProbe.cpp
        examples/native/strategy/Strategy.cpp
        examples/native/universal_ai_director/native/DirectorModule.cpp
        examples/native/universal_ai_gather/native/CommunityServerExtension.cpp
        examples/native/world_processes/WorldProcessesModule.cpp
        examples/native/world_processes/planet-demo/native/WorldProcessesModule.cpp
        games/bunker-wars/native/bw-ai/BwAIModule.cpp
       )
    add_library(aiverse_native_sources_check OBJECT ${AIVERSE_NATIVE_SOURCES_CHECK})
    target_link_libraries(aiverse_native_sources_check PRIVATE aiverse_game AIVERSE::lib_behavior)
    target_include_directories(aiverse_native_sources_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include
        ${CMAKE_CURRENT_SOURCE_DIR}/libraries/..)
    foreach(_native_src IN LISTS AIVERSE_NATIVE_SOURCES_CHECK)
        get_filename_component(_native_src_dir "${CMAKE_CURRENT_SOURCE_DIR}/${_native_src}" DIRECTORY)
        set_source_files_properties(${_native_src} PROPERTIES INCLUDE_DIRECTORIES "${_native_src_dir};${_native_src_dir}/..")
    endforeach()

    add_executable(aiverse_unit_authored_pose_test tests/unit_authored_pose_test.cpp)
    target_link_libraries(aiverse_unit_authored_pose_test PRIVATE aiverse_runtime aiverse_game aiverse_game_view)
    target_compile_definitions(aiverse_unit_authored_pose_test PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    add_test(NAME unit_authored_pose_test COMMAND aiverse_unit_authored_pose_test)
    # V1 visuals: vehicle body pitch / roll / drop and wheel lifts reach the host view's draw transform (CPU only).
    add_executable(aiverse_vehicle_body_presentation_test tests/view/vehicle_body_presentation.cpp)
    target_link_libraries(aiverse_vehicle_body_presentation_test PRIVATE aiverse_runtime aiverse_game aiverse_game_view)
    add_test(NAME vehicle_body_presentation COMMAND aiverse_vehicle_body_presentation_test)
    add_executable(aiverse_volume_test tests/volume_test.cpp)
    target_link_libraries(aiverse_volume_test PRIVATE aiverse_pack_writer)
    add_test(NAME volume_blocks COMMAND aiverse_volume_test)

    add_executable(aiverse_scenario_timeline_test tests/scenario_timeline_test.cpp)
    target_link_libraries(aiverse_scenario_timeline_test PRIVATE aiverse_engine)
    add_test(NAME scenario_timeline COMMAND aiverse_scenario_timeline_test)

    add_executable(aiverse_ecs_native_persistence_test tests/ecs_native_persistence_test.cpp)
    target_link_libraries(aiverse_ecs_native_persistence_test PRIVATE aiverse_engine)
    add_test(NAME ecs_native_persistence_test COMMAND aiverse_ecs_native_persistence_test)
    # Optional ECHO zone/portal hearing: persistent ECS and dual-native-host regression.
    add_executable(aiverse_ecs_echo_acoustics_test tests/ecs_echo_acoustics_test.cpp)
    target_link_libraries(aiverse_ecs_echo_acoustics_test PRIVATE aiverse_engine AIVERSE::libraries)
    add_test(NAME ecs_echo_acoustics_test COMMAND aiverse_ecs_echo_acoustics_test)
    # FRACTURE structural support uses shared ECS authority; no genre-host dependency.
    add_executable(aiverse_ecs_fracture_structure_test tests/ecs_fracture_structure_test.cpp)
    target_link_libraries(aiverse_ecs_fracture_structure_test PRIVATE aiverse_engine AIVERSE::libraries)
    add_test(NAME ecs_fracture_structure_test COMMAND aiverse_ecs_fracture_structure_test)
    # SHATTER destruction core (D1): engine only, no libraries/.
    add_executable(aiverse_destruction_core_test tests/destruction_core_test.cpp)
    target_link_libraries(aiverse_destruction_core_test PRIVATE aiverse_engine)
    add_test(NAME destruction_core COMMAND aiverse_destruction_core_test)
    set_tests_properties(destruction_core PROPERTIES LABELS "DESTRUCTION;ECS;PERSISTENCE")
    add_executable(aiverse_destruction_load_test tests/destruction_load_test.cpp)
    target_link_libraries(aiverse_destruction_load_test PRIVATE aiverse_engine)
    add_test(NAME destruction_load COMMAND aiverse_destruction_load_test)
    set_tests_properties(destruction_load PROPERTIES LABELS "DESTRUCTION;ECS")
    add_executable(aiverse_destruction_debris_test tests/destruction_debris_test.cpp)
    target_link_libraries(aiverse_destruction_debris_test PRIVATE aiverse_engine)
    add_test(NAME destruction_debris COMMAND aiverse_destruction_debris_test)
    set_tests_properties(destruction_debris PROPERTIES LABELS "DESTRUCTION;ECS")
    add_executable(aiverse_destruction_split_test tests/destruction_split_test.cpp)
    target_link_libraries(aiverse_destruction_split_test PRIVATE aiverse_engine)
    add_test(NAME destruction_split COMMAND aiverse_destruction_split_test)
    set_tests_properties(destruction_split PROPERTIES LABELS "DESTRUCTION;ECS")
    add_executable(aiverse_destruction_adapters_test tests/destruction_adapters_test.cpp)
    target_link_libraries(aiverse_destruction_adapters_test PRIVATE aiverse_engine AIVERSE::mechanics)
    add_test(NAME destruction_adapters COMMAND aiverse_destruction_adapters_test)
    set_tests_properties(destruction_adapters PROPERTIES LABELS "DESTRUCTION;ECS")
    add_executable(aiverse_destruction_net_test tests/destruction_net_test.cpp)
    target_link_libraries(aiverse_destruction_net_test PRIVATE aiverse_engine)
    add_test(NAME destruction_net COMMAND aiverse_destruction_net_test)
    set_tests_properties(destruction_net PROPERTIES LABELS "DESTRUCTION;ECS;NET")
    add_executable(aiverse_destruction_shards_test tests/destruction_shards_test.cpp)
    target_link_libraries(aiverse_destruction_shards_test PRIVATE aiverse_engine)
    add_test(NAME destruction_shards COMMAND aiverse_destruction_shards_test)
    set_tests_properties(destruction_shards PROPERTIES LABELS "DESTRUCTION")
    if(TARGET AIVERSE::physics)   # float-mode debris bridge to Box3D
        add_executable(aiverse_destruction_box3d_test tests/destruction_box3d_test.cpp)
        target_link_libraries(aiverse_destruction_box3d_test PRIVATE AIVERSE::physics)
        add_test(NAME destruction_box3d COMMAND aiverse_destruction_box3d_test)
        set_tests_properties(destruction_box3d PROPERTIES LABELS "DESTRUCTION;PHYSICS")
    endif()
    # AETHER persistent ECS gas species / PHYSIS bridge acceptance.
    add_executable(aiverse_ecs_aether_gas_test tests/ecs_aether_gas_test.cpp)
    target_link_libraries(aiverse_ecs_aether_gas_test PRIVATE aiverse_engine AIVERSE::libraries)
    add_test(NAME ecs_aether_gas_test COMMAND aiverse_ecs_aether_gas_test)
    # EVOLVE forest demo (PHYSIS climate, NEREID water, TerraWeave forest ecology) and its rollback / save-load /
    # continuation acceptance: the native scene acceptance of the SPATIUM-migrated EVOLVE, PHYSIS and NEREID indices
    # (issue #490). Needs physics (the gameplay host includes the Box3D scene).
    if(AIVERSE_ENABLE_PHYSICS)
        add_executable(aiverse_evolve_forest_demo examples/world/world_processes_native/EvolveForestDemo.cpp)
        target_link_libraries(aiverse_evolve_forest_demo PRIVATE aiverse_engine AIVERSE::libraries AIVERSE::physics)
        if(Python3_Interpreter_FOUND)
            add_test(NAME evolve_forest_demo_acceptance
                     COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/evolve-demo-acceptance.py $<TARGET_FILE:aiverse_evolve_forest_demo>
                             --map ${CMAKE_SOURCE_DIR}/examples/native/world_processes/evolve-forest-demo.json)
            set_tests_properties(evolve_forest_demo_acceptance PROPERTIES LABELS "SPATIUM;EVOLVE;PHYSIS;NEREID")
        endif()
    endif()
    add_executable(aiverse_world_processes_inspector_test tests/world_processes_inspector_test.cpp)
    target_link_libraries(aiverse_world_processes_inspector_test PRIVATE aiverse_engine AIVERSE::libraries)
    add_test(NAME world_processes_inspector_test COMMAND aiverse_world_processes_inspector_test)
    add_executable(aiverse_world_processes_authoring_test tests/world_processes_authoring_test.cpp)
    target_link_libraries(aiverse_world_processes_authoring_test PRIVATE aiverse_engine AIVERSE::libraries)
    add_test(NAME world_processes_authoring_test COMMAND aiverse_world_processes_authoring_test)
    add_executable(aiverse_ecs_library_access_test tests/ecs_library_access_test.cpp)
    target_link_libraries(aiverse_ecs_library_access_test PRIVATE aiverse_engine AIVERSE::libraries)
    add_test(NAME ecs_library_access_test COMMAND aiverse_ecs_library_access_test)
    add_executable(aiverse_ecs_library_surface_access_test tests/ecs_library_surface_access_test.cpp engine/game/Surface.cpp)
    target_link_libraries(aiverse_ecs_library_surface_access_test PRIVATE aiverse_engine AIVERSE::libraries)
    add_test(NAME ecs_library_surface_access_test COMMAND aiverse_ecs_library_surface_access_test)
    add_executable(aiverse_world_processes_map_hydration_test tests/world_processes_map_hydration_test.cpp)
    target_link_libraries(aiverse_world_processes_map_hydration_test PRIVATE aiverse_engine AIVERSE::libraries)
    add_test(NAME world_processes_map_hydration_test COMMAND aiverse_world_processes_map_hydration_test)
    add_executable(aiverse_world_processes_linked_test tests/world_processes_linked_test.cpp)
    target_link_libraries(aiverse_world_processes_linked_test PRIVATE aiverse_engine AIVERSE::libraries)
    add_test(NAME world_processes_linked_test COMMAND aiverse_world_processes_linked_test)
    # Optional real native game host, using the same fixture as the existing native RTS tests.
    add_executable(aiverse_world_processes_gamecore_native_test tests/world_processes_gamecore_native_test.cpp)
    target_link_libraries(aiverse_world_processes_gamecore_native_test PRIVATE aiverse_game AIVERSE::libraries)
    if(TARGET AIVERSE::physics)
        target_link_libraries(aiverse_world_processes_gamecore_native_test PRIVATE AIVERSE::physics)
        target_compile_definitions(aiverse_world_processes_gamecore_native_test PRIVATE AIVERSE_PLANET_FOREST_PHYSICS_HOST=1)
    endif()
    target_compile_definitions(aiverse_world_processes_gamecore_native_test PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    add_test(NAME world_processes_gamecore_native_test COMMAND aiverse_world_processes_gamecore_native_test)
    set_tests_properties(world_processes_gamecore_native_test PROPERTIES
        ENVIRONMENT "AIVERSE_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR};AIVERSE_TEMPLATES_DIR=${AIVERSE_TEMPLATES_DIR}")
    add_executable(aiverse_terraweave_caverns_planet_authority_test
        tests/terraweave_caverns_planet_authority_test.cpp)
    target_link_libraries(aiverse_terraweave_caverns_planet_authority_test PRIVATE aiverse_game aiverse_world)
    add_test(NAME terraweave_caverns_planet_authority
        COMMAND aiverse_terraweave_caverns_planet_authority_test)
    set_tests_properties(terraweave_caverns_planet_authority PROPERTIES LABELS "TerraWeave;Caverns;ECS;CPU")
    add_executable(aiverse_ecs_cross_host_timed_mechanics_test
        tests/ecs_cross_host_timed_mechanics_test.cpp)
    target_link_libraries(aiverse_ecs_cross_host_timed_mechanics_test PRIVATE
        aiverse_engine aiverse_world AIVERSE::lib_ecs_timed_mechanics)
    add_test(NAME ecs_cross_host_timed_mechanics_test
        COMMAND aiverse_ecs_cross_host_timed_mechanics_test)
    add_executable(aiverse_ecs_cross_host_locomotion_test
        tests/ecs_cross_host_locomotion_test.cpp)
    target_link_libraries(aiverse_ecs_cross_host_locomotion_test PRIVATE
        aiverse_engine AIVERSE::lib_ecs_locomotion)
    add_test(NAME ecs_cross_host_locomotion_test
        COMMAND aiverse_ecs_cross_host_locomotion_test)
    add_executable(aiverse_ecs_cross_host_inventory_test
        tests/ecs_cross_host_inventory_test.cpp)
    target_link_libraries(aiverse_ecs_cross_host_inventory_test PRIVATE
        aiverse_engine AIVERSE::lib_ecs_inventory)
    add_test(NAME ecs_cross_host_inventory_test
        COMMAND aiverse_ecs_cross_host_inventory_test)
    add_executable(aiverse_ecs_fixed_regeneration_policy_test
        tests/ecs_fixed_regeneration_policy_test.cpp)
    target_link_libraries(aiverse_ecs_fixed_regeneration_policy_test PRIVATE
        aiverse_engine AIVERSE::lib_ecs_timed_mechanics)
    add_test(NAME ecs_fixed_regeneration_policy_test
        COMMAND aiverse_ecs_fixed_regeneration_policy_test)
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/games/voxel-sandbox/native/CMakeLists.txt")   # absent in exported game builds
    add_subdirectory(games/voxel-sandbox/native games/voxel-sandbox)   # a game's own code, outside the engine
endif()

# Opt-in end-to-end reusable library host, excluded from normal builds.
option(AIVERSE_BUILD_LIBRARY_SHOWCASE "Build native library integration showcase" OFF)
if(AIVERSE_BUILD_LIBRARY_SHOWCASE)
    if(NOT TARGET aiverse::meta)
        add_subdirectory(engine/meta)
    endif()
    add_executable(aiverse_library_showcase examples/libraries/showcase/main.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_compile_definitions(aiverse_library_showcase PRIVATE AIVERSE_LIBRARY_ENGINE_ROOT="${AIVERSE_BAKED_SOURCE_DIR}")
    target_link_libraries(aiverse_library_showcase PRIVATE aiverse_runtime aiverse_game_view aiverse_ui aiverse_i18n aiverse::meta AIVERSE::gameplay_native)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_runtime_library_tests tests/libraries/runtime_tests.cpp)
    target_link_libraries(aiverse_runtime_library_tests PRIVATE AIVERSE::gameplay_native aiverse_engine)
    add_test(NAME aiverse_runtime_library_tests COMMAND aiverse_runtime_library_tests)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_systems_tests tests/libraries/systems_tests.cpp)
    target_link_libraries(aiverse_systems_tests PRIVATE AIVERSE::libraries)
    add_test(NAME aiverse_systems_tests COMMAND aiverse_systems_tests)
    add_executable(aiverse_systems_engine_tests tests/libraries/systems_engine_tests.cpp)
    target_link_libraries(aiverse_systems_engine_tests PRIVATE AIVERSE::gameplay_native aiverse_game)
    add_test(NAME aiverse_systems_engine_tests COMMAND aiverse_systems_engine_tests)
endif()

# LiveOps shares the meta aggregate; independently testable without GPU or network.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_meta_liveops_tests tests/meta/liveops_tests.cpp)
    target_link_libraries(aiverse_meta_liveops_tests PRIVATE aiverse::meta)
    add_test(NAME meta_liveops COMMAND aiverse_meta_liveops_tests ${CMAKE_CURRENT_SOURCE_DIR}/examples/meta/service.json ${CMAKE_CURRENT_SOURCE_DIR}/examples/meta/liveops.json)
    if(Python3_Interpreter_FOUND)
        add_test(NAME meta_liveops_schema COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/meta/generate_liveops.py --check)
    endif()
endif()

# Reusable bot adapters: real engine integration, isolated from the reference FPS bot.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_library_aiverse_bot_tests tests/libraries/bots/aiverse_tests.cpp)
    target_link_libraries(aiverse_library_aiverse_bot_tests PRIVATE AIVERSE::aiverse_bots)
    add_test(NAME library_aiverse_bots COMMAND aiverse_library_aiverse_bot_tests ${AIVERSE_TEMPLATES_DIR}/skirmish)
endif()
if(TARGET aiverse_actor AND (AIVERSE_BUILD_TESTS OR AIVERSE_BUILD_TOOLS))
    add_executable(aiverse_bot_match examples/libraries/bots/main.cpp)
    target_link_libraries(aiverse_bot_match PRIVATE AIVERSE::aiverse_bots AIVERSE::combatant_bots)
endif()
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_world)
    add_executable(aiverse_parallax_tests tests/libraries/parallax_tests.cpp)
    target_link_libraries(aiverse_parallax_tests PRIVATE AIVERSE::lib_physical_interactions)
    add_test(NAME library_parallax COMMAND aiverse_parallax_tests)
endif()

if(AIVERSE_BUILD_TESTS AND TARGET aiverse_actor)
    add_executable(aiverse_library_combatant_bot_tests tests/libraries/bots/combatant_tests.cpp)
    target_link_libraries(aiverse_library_combatant_bot_tests PRIVATE AIVERSE::combatant_bots)
    add_test(NAME library_combatant_bots COMMAND aiverse_library_combatant_bot_tests)
endif()

if(TARGET aiverse_actor AND (AIVERSE_BUILD_TESTS OR AIVERSE_BUILD_TOOLS))
    add_executable(aiverse_navmesh tools/libraries/navmesh_main.cpp)
    target_link_libraries(aiverse_navmesh PRIVATE AIVERSE::combatant_bots)
endif()
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_actor)
    add_executable(aiverse_library_navmesh_tests tests/libraries/bots/navmesh_tests.cpp)
    target_link_libraries(aiverse_library_navmesh_tests PRIVATE AIVERSE::combatant_bots)
    add_test(NAME library_navmesh COMMAND aiverse_library_navmesh_tests)
endif()

if(AIVERSE_BUILD_TESTS AND TARGET aiverse_world)
    add_executable(aiverse_library_action_bots_tests tests/libraries/action_bots_tests.cpp)
    target_link_libraries(aiverse_library_action_bots_tests PRIVATE AIVERSE::mechanics)
    add_test(NAME library_action_bots COMMAND aiverse_library_action_bots_tests ${PROJECT_SOURCE_DIR})
endif()

# Policy packages added 2026-11-22 (nav-links, volume-nav, structure-destruction, portals-rewind,
# item-affixes, quest-journal, wounds-disease, herds-taming, colonist-relations, utility-networks, railways, ...).
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_world)
    add_executable(aiverse_library_policy_mechanics_tests tests/libraries/policy_mechanics_tests.cpp)
    target_include_directories(aiverse_library_policy_mechanics_tests PRIVATE ${PROJECT_SOURCE_DIR}/tests/libraries)
    target_link_libraries(aiverse_library_policy_mechanics_tests PRIVATE AIVERSE::mechanics)
    add_test(NAME library_policy_mechanics COMMAND aiverse_library_policy_mechanics_tests)
    add_executable(aiverse_chronos_tests tests/libraries/chronos_tests.cpp)
    target_link_libraries(aiverse_chronos_tests PRIVATE AIVERSE::lib_portals_rewind)
    add_test(NAME library_chronos COMMAND aiverse_chronos_tests)
    add_executable(aiverse_chronos_ecs_tests tests/libraries/chronos_ecs_tests.cpp)
    target_link_libraries(aiverse_chronos_ecs_tests PRIVATE AIVERSE::lib_portals_rewind AIVERSE::lib_physical_interactions)
    add_test(NAME library_chronos_ecs COMMAND aiverse_chronos_ecs_tests)
    if(EXISTS "${PROJECT_SOURCE_DIR}/demos/mechanics520/Runtime.cpp")
        add_executable(aiverse_mechanics520_lab_tests tests/libraries/mechanics520_lab_tests.cpp
            demos/mechanics520/Runtime.cpp demos/mechanics520/Canvas.cpp
            demos/mechanics520/Chronos.cpp demos/mechanics520/Nexus.cpp demos/mechanics520/Polaris.cpp
            demos/mechanics520/Palimpsest.cpp demos/mechanics520/Oath.cpp demos/mechanics520/Resonance.cpp
            demos/mechanics520/Parallax.cpp demos/mechanics520/Forensics.cpp demos/mechanics520/Umbra.cpp
            demos/mechanics520/Fold.cpp demos/mechanics520/Glyph.cpp)
        target_link_libraries(aiverse_mechanics520_lab_tests PRIVATE
            AIVERSE::gameplay_native AIVERSE::InputFlow aiverse_engine aiverse_world aiverse_imgui aiverse_net)
        add_test(NAME mechanics520_lab COMMAND aiverse_mechanics520_lab_tests)
    endif()
    foreach(_group IN ITEMS Time Rules Physics)
        add_executable(aiverse_project_${_group}_tests tests/libraries/${_group}Bindings.cpp)
        target_link_libraries(aiverse_project_${_group}_tests PRIVATE AIVERSE::gameplay_native aiverse_game)
        add_test(NAME mechanics520_project_${_group} COMMAND aiverse_project_${_group}_tests)
    endforeach()
    if(EXISTS "${PROJECT_SOURCE_DIR}/examples/native/mechanics520/native/Workshop.cpp")
        foreach(_group IN ITEMS Time Rules Physics)
            add_executable(aiverse_actions_${_group}_tests tests/libraries/${_group}Actions.cpp)
            target_link_libraries(aiverse_actions_${_group}_tests PRIVATE AIVERSE::gameplay_native aiverse_game)
            add_test(NAME mechanics520_actions_${_group} COMMAND aiverse_actions_${_group}_tests
                "${PROJECT_SOURCE_DIR}/examples/native/mechanics520")
        endforeach()
        foreach(_case time_view network view input)
            if(_case STREQUAL "view" AND NOT TARGET aiverse_game_view)
                continue()
            endif()
            set(_src tests/libraries/mechanics520_${_case}_tests.cpp)
            if(_case STREQUAL "time_view")
                set(_src tests/libraries/TimeView.cpp)
            endif()
            set(_test aiverse_mechanics520_${_case}_tests)
            add_executable(${_test} ${_src})
            target_link_libraries(${_test} PRIVATE AIVERSE::gameplay_native aiverse_game)
            if(_case STREQUAL "view")
                target_link_libraries(${_test} PRIVATE aiverse_runtime aiverse_game_view aiverse_content_reader)
            elseif(_case STREQUAL "network")
                target_link_libraries(${_test} PRIVATE aiverse_net)
            elseif(_case STREQUAL "input")
                target_link_libraries(${_test} PRIVATE AIVERSE::InputFlow)
            endif()
            add_test(NAME mechanics520_${_case} COMMAND ${_test} "${PROJECT_SOURCE_DIR}/examples/native/mechanics520")
        endforeach()
        set_tests_properties(mechanics520_network PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77)
        add_executable(aiverse_mechanics520_actions_tests tests/libraries/mechanics520_actions_tests.cpp)
        target_link_libraries(aiverse_mechanics520_actions_tests PRIVATE AIVERSE::gameplay_native AIVERSE::lib_behavior aiverse_game)
        # Keep replay content paths relative and the fixture on the build volume.
        set(_workshop_replay "${CMAKE_CURRENT_BINARY_DIR}/mechanics520-actions.rpl")
        add_test(NAME mechanics520_actions COMMAND aiverse_mechanics520_actions_tests
            examples/native/mechanics520 "${_workshop_replay}")
        set_tests_properties(mechanics520_actions PROPERTIES FIXTURES_SETUP workshop_replay
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        add_executable(aiverse_mechanics520_bench tests/libraries/mechanics520_bench.cpp)
        target_link_libraries(aiverse_mechanics520_bench PRIVATE AIVERSE::gameplay_native aiverse_game)
        add_test(NAME mechanics520_bench COMMAND aiverse_mechanics520_bench "${_workshop_replay}")
        set_tests_properties(mechanics520_bench PROPERTIES FIXTURES_REQUIRED workshop_replay
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        unset(_workshop_replay)
        add_executable(aiverse_mechanics520_project_tests tests/libraries/mechanics520_project_tests.cpp)
        target_link_libraries(aiverse_mechanics520_project_tests PRIVATE AIVERSE::gameplay_native aiverse_game)
        add_test(NAME mechanics520_project COMMAND aiverse_mechanics520_project_tests
            "${PROJECT_SOURCE_DIR}/examples/native/mechanics520")
        if(TARGET aiversemcp AND Python3_Interpreter_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/tools/mcp/test_mechanics_stdio.py")
            add_test(NAME mechanics520_project_stdio COMMAND "${Python3_EXECUTABLE}"
                "${PROJECT_SOURCE_DIR}/tools/mcp/test_mechanics_stdio.py"
                $<TARGET_FILE:aiversemcp> $<TARGET_FILE:aiverse_mechanics520_project_tests>)
            set_tests_properties(mechanics520_project_stdio PROPERTIES TIMEOUT 240)
        endif()
    endif()
    add_executable(aiverse_mechanics520_replay_tests tests/libraries/mechanics520_replay_tests.cpp)
    target_link_libraries(aiverse_mechanics520_replay_tests PRIVATE
        AIVERSE::lib_portals_rewind AIVERSE::lib_ecs_impact_damage aiverse_net)
    add_test(NAME mechanics520_replay COMMAND aiverse_mechanics520_replay_tests)
    add_executable(aiverse_mechanics520_rules_host_tests tests/libraries/rules_host_tests.cpp)
    target_link_libraries(aiverse_mechanics520_rules_host_tests PRIVATE AIVERSE::gameplay_native aiverse_game)
    add_test(NAME mechanics520_rules_host COMMAND aiverse_mechanics520_rules_host_tests)
endif()

if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_palimpsest_tests tests/libraries/palimpsest_tests.cpp)
    target_link_libraries(aiverse_palimpsest_tests PRIVATE AIVERSE::lib_portals_rewind AIVERSE::lib_physical_interactions)
    add_test(NAME library_palimpsest COMMAND aiverse_palimpsest_tests)
endif()

# boss-encounters (telegraphs, statuses, boss brain, schedule, mob behaviour): tests + headless reference fight.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_library_encounter_tests tests/libraries/encounter_tests.cpp)
    target_link_libraries(aiverse_library_encounter_tests PRIVATE AIVERSE::lib_boss_encounters)
    add_test(NAME library_encounters COMMAND aiverse_library_encounter_tests ${PROJECT_SOURCE_DIR})
endif()
# building-gen (procedural enterable buildings from boxes).
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_library_building_tests tests/libraries/building_tests.cpp)
    target_link_libraries(aiverse_library_building_tests PRIVATE AIVERSE::lib_building_gen)
    add_test(NAME library_building_gen COMMAND aiverse_library_building_tests)
endif()
# Universal functional building properties (doors, large/small gates, retractable roof)
# do not depend on any genre module, Studio, GPU or legacy factory/barracks preset.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_library_building_feature_tests tests/libraries/building_feature_tests.cpp)
    target_link_libraries(aiverse_library_building_feature_tests PRIVATE AIVERSE::lib_building_style)
    add_test(NAME library_building_features COMMAND aiverse_library_building_feature_tests ${PROJECT_SOURCE_DIR})
    add_executable(aiverse_building_surface_pattern_tests tests/libraries/building_surface_pattern_tests.cpp)
    target_link_libraries(aiverse_building_surface_pattern_tests PRIVATE AIVERSE::lib_building_style)
    add_test(NAME library_building_surface_patterns COMMAND aiverse_building_surface_pattern_tests)
endif()
# Pure StructureGraph: functional layout without engine, renderer, material
# catalog or Studio dependencies; standalone C++20 compilation contract.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_building_structure_graph_tests tests/libraries/building_structure_graph_tests.cpp)
    target_compile_features(aiverse_building_structure_graph_tests PRIVATE cxx_std_20)
    target_include_directories(aiverse_building_structure_graph_tests PRIVATE ${PROJECT_SOURCE_DIR})
    add_test(NAME library_building_structure_graph COMMAND aiverse_building_structure_graph_tests)
    add_executable(aiverse_building_lift_authored_test tests/building_lift_authored.cpp)
    target_link_libraries(aiverse_building_lift_authored_test PRIVATE aiverse_engine)
    add_test(NAME building_lift_authored COMMAND aiverse_building_lift_authored_test)
    if(TARGET aiverse_world)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            add_executable(aiverse_building_lift_authored_collision_test tests/building_lift_authored_collision.cpp)
            target_link_libraries(aiverse_building_lift_authored_collision_test PRIVATE aiverse_engine aiverse_world)
            add_test(NAME building_lift_collision_fixture COMMAND "${Python3_EXECUTABLE}"
                "${PROJECT_SOURCE_DIR}/tools/importers/bim/test_lift_collision_fixture.py"
                "${PROJECT_BINARY_DIR}/lift-collision-fixture.json")
            set_tests_properties(building_lift_collision_fixture PROPERTIES FIXTURES_SETUP authored_lift_collision)
            add_test(NAME building_lift_authored_collision COMMAND aiverse_building_lift_authored_collision_test
                "${PROJECT_BINARY_DIR}/lift-collision-fixture.json")
            set_tests_properties(building_lift_authored_collision PROPERTIES FIXTURES_REQUIRED authored_lift_collision LABELS "BIM;PHYSICS")
            add_executable(aiverse_building_lift_authored_ecs_test tests/building_lift_authored_ecs.cpp)
            target_link_libraries(aiverse_building_lift_authored_ecs_test PRIVATE aiverse_engine aiverse_world)
            add_test(NAME building_lift_authored_ecs COMMAND aiverse_building_lift_authored_ecs_test
                "${PROJECT_BINARY_DIR}/lift-collision-fixture.json")
            set_tests_properties(building_lift_authored_ecs PROPERTIES FIXTURES_REQUIRED authored_lift_collision LABELS "BIM;ECS")
            add_executable(aiverse_spatial_box_batch_test tests/spatial_box_batch.cpp)
            target_link_libraries(aiverse_spatial_box_batch_test PRIVATE aiverse_engine aiverse_world)
            add_test(NAME spatial_box_batch COMMAND aiverse_spatial_box_batch_test)
        endif()
    endif()
endif()
# Genre-neutral native integration executable: actual Simulation, world
# collision, native navigation and admitted generic Replica loopback.
if((AIVERSE_BUILD_TOOLS OR AIVERSE_BUILD_TESTS) AND NOT EMSCRIPTEN AND
   NOT ANDROID AND NOT IOS AND TARGET aiverse_world AND TARGET aiverse_net_replica)
    add_executable(aiverse_building_world_example examples/world/runtime-building/main.cpp)
    target_link_libraries(aiverse_building_world_example PRIVATE
        AIVERSE::lib_building_style aiverse_engine aiverse_world
        aiverse_models aiverse_zstd_dec aiverse_net_replica)
    if(AIVERSE_BUILD_TESTS)
        add_test(NAME building_native_world_replica
            COMMAND aiverse_building_world_example ${PROJECT_SOURCE_DIR})
        set_tests_properties(building_native_world_replica PROPERTIES LABELS "ECS;NETWORK")
        add_test(NAME building_native_world_lockstep
            COMMAND aiverse_building_world_example ${PROJECT_SOURCE_DIR} --lockstep)
        set_tests_properties(building_native_world_lockstep PROPERTIES LABELS "ECS;NETWORK;PERSISTENCE")
        if(TARGET aiverse_building_lift_authored_ecs_test)
            add_executable(aiverse_building_authored_world_test tests/building_authored_world_test.cpp)
            target_link_libraries(aiverse_building_authored_world_test PRIVATE
                AIVERSE::lib_building_style aiverse_engine aiverse_world aiverse_models aiverse_zstd_dec aiverse_net_replica)
            add_test(NAME building_authored_world COMMAND aiverse_building_authored_world_test
                "${PROJECT_BINARY_DIR}/lift-collision-fixture.json"
                "${PROJECT_BINARY_DIR}/lift-collision-fixture.glb")
            set_tests_properties(building_authored_world PROPERTIES
                FIXTURES_REQUIRED authored_lift_collision LABELS "BIM;ECS;PERSISTENCE")
        endif()
    endif()
    # Runtime functional modules (doors, gates, operable windows, roof):
    # open/close/toggle with speed on the real Simulation + collision + nav.
    if(AIVERSE_BUILD_TESTS)
        add_executable(aiverse_building_modules_test tests/building_modules_test.cpp)
        target_link_libraries(aiverse_building_modules_test PRIVATE
            AIVERSE::lib_building_style aiverse_engine aiverse_world aiverse_models aiverse_zstd_dec)
        add_test(NAME building_functional_modules
            COMMAND aiverse_building_modules_test ${PROJECT_SOURCE_DIR})
        set_tests_properties(building_functional_modules PROPERTIES LABELS "ECS;PERSISTENCE")
    endif()
    # Authored lift recording: native glTF decoder + animation parity.
    # Optional CPU thumbnail route reuses the existing headless capture tool.
    add_executable(aiverse_bim_lift_replay_check tools/buildings/bim_lift_replay_check.cpp)
    target_link_libraries(aiverse_bim_lift_replay_check PRIVATE
        aiverse_engine aiverse_models aiverse_zstd_dec)
    if(TARGET aiverse_headless_model_frame)
        target_compile_definitions(aiverse_bim_lift_replay_check PRIVATE AIVERSE_BIM_REPLAY_CAPTURE=1)
        target_link_libraries(aiverse_bim_lift_replay_check PRIVATE aiverse_headless_model_frame)
    endif()
    # Real captures of the authoritative module states (headless Renderer3D).
    if(TARGET aiverse_headless_model_frame)
        add_executable(aiverse_building_modules_capture tools/buildings/building_modules_capture.cpp)
        target_link_libraries(aiverse_building_modules_capture PRIVATE AIVERSE::lib_building_style
            aiverse_engine aiverse_world aiverse_models aiverse_zstd_dec aiverse_headless_model_frame)
    endif()
    if(TARGET aiverse_physics)
        target_link_libraries(aiverse_building_world_example PRIVATE AIVERSE::physics)
        target_compile_definitions(aiverse_building_world_example PRIVATE AIVERSE_BUILDING_PHYSIS_EXAMPLE=1)
        if(AIVERSE_BUILD_TESTS)
            add_test(NAME building_native_world_physis
                COMMAND aiverse_building_world_example ${PROJECT_SOURCE_DIR} --physis)
            set_tests_properties(building_native_world_physis PROPERTIES LABELS "PHYSIS")
        endif()
    endif()
endif()
# building-style (settings of generated buildings as style files) and its .glb exporter.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_library_building_style_tests tests/libraries/building_style_tests.cpp)
    target_link_libraries(aiverse_library_building_style_tests PRIVATE AIVERSE::lib_building_style)
    add_test(NAME library_building_style COMMAND aiverse_library_building_style_tests ${PROJECT_SOURCE_DIR})
    add_executable(aiverse_library_bridge_generator_tests tests/libraries/bridge_generator_tests.cpp)
    target_link_libraries(aiverse_library_bridge_generator_tests PRIVATE AIVERSE::lib_building_style)
    add_test(NAME library_bridge_generator COMMAND aiverse_library_bridge_generator_tests ${PROJECT_SOURCE_DIR})
    add_executable(aiverse_bridge_world_integration_tests tests/libraries/bridge_world_integration_tests.cpp)
    target_link_libraries(aiverse_bridge_world_integration_tests PRIVATE aiverse_roads aiverse_roads_view)
    add_test(NAME bridge_world_integration COMMAND aiverse_bridge_world_integration_tests)
endif()
# Runtime generation uses the SAME header-only CPU library in packaged games.
# This targeted test has no Studio, renderer, modelviewer or filesystem runtime dependency.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_library_building_runtime_tests tests/libraries/building_runtime_tests.cpp)
    target_link_libraries(aiverse_library_building_runtime_tests PRIVATE AIVERSE::lib_building_style)
    add_test(NAME library_building_runtime COMMAND aiverse_library_building_runtime_tests ${PROJECT_SOURCE_DIR})
endif()
if((AIVERSE_BUILD_TOOLS OR AIVERSE_BUILD_TESTS) AND NOT EMSCRIPTEN AND NOT ANDROID AND NOT IOS)
    add_executable(aiverse_building_export tools/buildings/building_style_export.cpp)
    target_link_libraries(aiverse_building_export PRIVATE AIVERSE::lib_building_style)
endif()
# gear-tiers (protective gear slots, absorption, wear, capacity).
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_library_gear_tests tests/libraries/gear_tests.cpp)
    target_link_libraries(aiverse_library_gear_tests PRIVATE AIVERSE::lib_gear_tiers)
    add_test(NAME library_gear COMMAND aiverse_library_gear_tests)
endif()
# snapshot-delta (record diffs for authoritative snapshots).
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_library_delta_tests tests/libraries/delta_tests.cpp)
    target_link_libraries(aiverse_library_delta_tests PRIVATE AIVERSE::lib_snapshot_delta)
    add_test(NAME library_snapshot_delta COMMAND aiverse_library_delta_tests)
endif()
# last-standing (safe zone phases, bombardment, supply drops, air insertion, standings, lobby).
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_library_last_standing_tests tests/libraries/last_standing_tests.cpp)
    target_link_libraries(aiverse_library_last_standing_tests PRIVATE AIVERSE::lib_last_standing)
    add_test(NAME library_last_standing COMMAND aiverse_library_last_standing_tests ${PROJECT_SOURCE_DIR})
endif()
# Genre library suites that used to run only in CI through tests/libraries/run.py. They check the acceptance
# criteria of docs/capability-status.json (D1, P3, Q1, Q2, Q5, I1, T1, C2, ...), so ./run-tests.sh must run them.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_strategy_library_tests tests/libraries/strategy_tests.cpp)
    target_link_libraries(aiverse_strategy_library_tests PRIVATE aiverse_engine AIVERSE::libraries)
    add_test(NAME strategy_libraries COMMAND aiverse_strategy_library_tests)
    add_executable(aiverse_prestige_layers_tests tests/libraries/prestige_tests.cpp)
    target_link_libraries(aiverse_prestige_layers_tests PRIVATE aiverse_engine AIVERSE::lib_prestige_layers)
    add_test(NAME prestige_layers COMMAND aiverse_prestige_layers_tests)
    add_executable(aiverse_anatomy_damage_tests tests/libraries/anatomy_tests.cpp)
    target_link_libraries(aiverse_anatomy_damage_tests PRIVATE aiverse_engine AIVERSE::lib_anatomy_damage)
    add_test(NAME library_anatomy_damage COMMAND aiverse_anatomy_damage_tests "${CMAKE_CURRENT_SOURCE_DIR}/examples/libraries/mechanics/anatomy")
    # Isolate the Release wall-clock benchmark from other CTest workers.
    set_tests_properties(library_anatomy_damage PROPERTIES RUN_SERIAL TRUE)
    add_executable(aiverse_anatomy_example examples/libraries/mechanics/anatomy/AnatomyExample.cpp)
    target_link_libraries(aiverse_anatomy_example PRIVATE aiverse_engine AIVERSE::lib_anatomy_damage)
    add_test(NAME library_anatomy_example COMMAND aiverse_anatomy_example "${CMAKE_CURRENT_SOURCE_DIR}/examples/libraries/mechanics/anatomy")
    add_executable(aiverse_mesh_fracture_tests tests/libraries/mesh_fracture_tests.cpp)
    target_link_libraries(aiverse_mesh_fracture_tests PRIVATE AIVERSE::lib_mesh_fracture)
    add_test(NAME library_mesh_fracture COMMAND aiverse_mesh_fracture_tests)
    if(WIN32)
        # Measure the Voronoi median without competing CTest processes on Windows.
        set_tests_properties(library_mesh_fracture PROPERTIES RUN_SERIAL TRUE)
    endif()
    add_executable(aiverse_library_puzzles_tests tests/libraries/puzzles_tests.cpp)
    add_executable(aiverse_puzzles_example examples/libraries/mechanics/puzzles/PuzzlesExample.cpp)
    add_executable(aiverse_library_cards_turns_tests tests/libraries/cards_turns_tests.cpp)
    add_executable(aiverse_cards_turns_example examples/libraries/mechanics/cards-turns/main.cpp)
    add_executable(aiverse_library_vehicles_sports_tests tests/libraries/vehicles_sports_tests.cpp)
    add_executable(aiverse_vehicles_sports_example examples/libraries/mechanics/vehicles-sports/VehiclesSportsExample.cpp)
    add_executable(aiverse_library_production_survival_tests tests/libraries/production_survival_tests.cpp)
    add_executable(aiverse_library_production_survival_example examples/libraries/mechanics/production-survival/production_survival.cpp)
    foreach(_aiverse_gt aiverse_library_puzzles_tests aiverse_puzzles_example aiverse_library_cards_turns_tests
            aiverse_cards_turns_example aiverse_library_vehicles_sports_tests aiverse_vehicles_sports_example
            aiverse_library_production_survival_tests aiverse_library_production_survival_example)
        target_link_libraries(${_aiverse_gt} PRIVATE aiverse_engine AIVERSE::gameplay_native)
    endforeach()
    add_test(NAME library_puzzles COMMAND aiverse_library_puzzles_tests ${PROJECT_SOURCE_DIR})
    add_test(NAME library_puzzles_example COMMAND ${CMAKE_COMMAND}
        -DEXAMPLE=$<TARGET_FILE:aiverse_puzzles_example>
        -DLEVELS=${PROJECT_SOURCE_DIR}/examples/libraries/mechanics/puzzles/levels.json
        -P ${PROJECT_SOURCE_DIR}/examples/libraries/mechanics/puzzles/run_twice.cmake)
    add_test(NAME library_cards_turns COMMAND aiverse_library_cards_turns_tests ${PROJECT_SOURCE_DIR})
    add_test(NAME library_cards_turns_example COMMAND aiverse_cards_turns_example ${PROJECT_SOURCE_DIR}/examples/libraries/mechanics/cards-turns 7)
    set_tests_properties(library_cards_turns_example PROPERTIES PASS_REGULAR_EXPRESSION "deterministic replay: identical, winners: yes")
    add_test(NAME library_vehicles_sports COMMAND aiverse_library_vehicles_sports_tests ${PROJECT_SOURCE_DIR})
    add_test(NAME library_vehicles_sports_example COMMAND ${CMAKE_COMMAND}
        -DEXAMPLE=$<TARGET_FILE:aiverse_vehicles_sports_example>
        -DDATA=${PROJECT_SOURCE_DIR}/examples/libraries/mechanics/vehicles-sports
        -P ${PROJECT_SOURCE_DIR}/tests/libraries/vehicles_sports_example.cmake)
    add_test(NAME library_production_survival COMMAND aiverse_library_production_survival_tests ${PROJECT_SOURCE_DIR})
    add_test(NAME library_production_survival_example COMMAND aiverse_library_production_survival_example
        ${PROJECT_SOURCE_DIR}/examples/libraries/mechanics/production-survival --quiet)
endif()
# docs/capability-status.json stays honest: libraries exist, listed tests run here, "core" areas name their tests.
if(AIVERSE_BUILD_TESTS AND Python3_EXECUTABLE)
    add_test(NAME genre_registry COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/genre/check_registry.py ${PROJECT_SOURCE_DIR})
endif()
if(AIVERSE_BUILD_TESTS OR AIVERSE_BUILD_TOOLS)
    add_executable(aiverse_encounter tools/libraries/encounter_main.cpp)
    target_link_libraries(aiverse_encounter PRIVATE AIVERSE::lib_boss_encounters)
endif()
# voxel packages (world, light, mesh, gen, ticks, nav, replication): tests + headless check/benchmark (docs/voxel.md).
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_library_voxel_tests tests/libraries/voxel_tests.cpp)
    target_link_libraries(aiverse_library_voxel_tests PRIVATE AIVERSE::lib_voxel_world AIVERSE::lib_voxel_light AIVERSE::lib_voxel_mesh AIVERSE::lib_voxel_gen AIVERSE::lib_voxel_ticks AIVERSE::lib_voxel_nav AIVERSE::lib_voxel_replication)
    add_test(NAME library_voxel COMMAND aiverse_library_voxel_tests)
endif()
if(AIVERSE_BUILD_TESTS OR AIVERSE_BUILD_TOOLS)
    add_executable(aiverse_voxel tools/libraries/voxel_main.cpp)
    target_link_libraries(aiverse_voxel PRIVATE AIVERSE::lib_voxel_world AIVERSE::lib_voxel_light AIVERSE::lib_voxel_mesh AIVERSE::lib_voxel_gen AIVERSE::lib_voxel_ticks AIVERSE::lib_voxel_nav AIVERSE::lib_voxel_replication)
    if(AIVERSE_BUILD_TESTS)
        add_test(NAME voxel_headless COMMAND aiverse_voxel --content ${PROJECT_SOURCE_DIR}/examples/libraries/voxel --radius 3 --edits 500 --verify)
    endif()
endif()
# match-progression (perks, xp, offers, pickups, summons, battle deck): tests + headless run.
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_world)
    add_executable(aiverse_library_progression_tests tests/libraries/perks_tests.cpp)
    target_link_libraries(aiverse_library_progression_tests PRIVATE AIVERSE::mechanics)
    add_test(NAME library_progression COMMAND aiverse_library_progression_tests ${PROJECT_SOURCE_DIR})
endif()
if(TARGET aiverse_world AND (AIVERSE_BUILD_TESTS OR AIVERSE_BUILD_TOOLS))
    add_executable(aiverse_progression tools/libraries/progression_main.cpp)
    target_link_libraries(aiverse_progression PRIVATE AIVERSE::mechanics)
    if(AIVERSE_BUILD_TESTS)
        add_test(NAME progression_headless COMMAND aiverse_progression --root ${PROJECT_SOURCE_DIR} --verify)
    endif()
endif()

# GPU-free PRISMA graph planner tests; included by default in the unified CTest runner.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_prisma_graph_tests tests/render/prisma_graph.cpp)
    target_include_directories(aiverse_prisma_graph_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME prisma_graph COMMAND aiverse_prisma_graph_tests)
    add_executable(aiverse_prisma_lens_water_tests tests/render/prisma_lens_water.cpp)
    target_link_libraries(aiverse_prisma_lens_water_tests PRIVATE aiverse_postfx_data)
    add_test(NAME prisma_lens_water COMMAND aiverse_prisma_lens_water_tests)
    add_executable(aiverse_prisma_volume_tests tests/render/prisma_volume.cpp)
    target_link_libraries(aiverse_prisma_volume_tests PRIVATE aiverse_postfx_data)
    add_test(NAME prisma_volume COMMAND aiverse_prisma_volume_tests)
    # 2026-11-22 effects (AO, SSR, lens flare, SMAA, distortion, streaks, halation, haze,
    # FSR 1, DLSS route, histogram metering, stylization graphs): GPU-free contract test.
    add_executable(aiverse_prisma_compositor_tests tests/render/prisma_compositor.cpp)
    target_link_libraries(aiverse_prisma_compositor_tests PRIVATE aiverse_postfx_data)
    add_test(NAME prisma_compositor COMMAND aiverse_prisma_compositor_tests)
    add_executable(aiverse_prisma_new_effects_tests tests/render/prisma_new_effects.cpp)
    target_link_libraries(aiverse_prisma_new_effects_tests PRIVATE aiverse_postfx_data)
    add_test(NAME prisma_new_effects COMMAND aiverse_prisma_new_effects_tests)
    set_tests_properties(prisma_new_effects PROPERTIES LABELS "Prisma")
    if(Python3_EXECUTABLE)
        add_test(NAME prisma_style_presets_fresh COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/prisma/make_style_presets.py --check)
        set_tests_properties(prisma_style_presets_fresh PROPERTIES LABELS "Prisma")
    endif()
endif()

if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_alpha_coverage_mips_test tests/render/alpha_coverage_mips.cpp)
    target_include_directories(aiverse_alpha_coverage_mips_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME alpha_coverage_mips COMMAND aiverse_alpha_coverage_mips_test)
    add_executable(aiverse_shader_graph_tests tests/shader_graph/compiler.cpp)
    target_link_libraries(aiverse_shader_graph_tests PRIVATE aiverse_shader_graph aiverse_postfx_data aiverse_fx)
    add_test(NAME shader_graph COMMAND aiverse_shader_graph_tests)
endif()

# Asset-free HDR visual regression fixture (opt-in, uses the actual backends).
option(AIVERSE_BUILD_HDR_TESTS "Build HDR GPU validation scene" OFF)
if(AIVERSE_BUILD_HDR_TESTS AND AIVERSE_DESKTOP)
    add_executable(aiverse_hdr_policy tests/render/hdr_policy.cpp)
    target_link_libraries(aiverse_hdr_policy PRIVATE aiverse_postfx_data)
    add_test(NAME hdr_policy COMMAND aiverse_hdr_policy)
    add_executable(aiverse_hdr_scene tests/render/hdr_scene.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_link_libraries(aiverse_hdr_scene PRIVATE aiverse_runtime)
    if(AIVERSE_PLATFORM STREQUAL "macos")
        add_executable(aiverse_hdr_gl tests/render/hdr_gl.mm engine/gfx/gl/GfxGL.cpp $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_hdr_gl PRIVATE aiverse_runtime "-framework OpenGL")
        set_source_files_properties(tests/render/hdr_gl.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc -Wno-deprecated-declarations")
    endif()
endif()

# Ray tracing through Renderer3D (frustum-independent RT selection, registered objects) on an
# offscreen Vulkan device: lavapipe ray query in CI/dev, SKIP 77 without it.
if(AIVERSE_BUILD_TESTS AND AIVERSE_VULKAN AND AIVERSE_PLATFORM STREQUAL "linux")
    add_executable(aiverse_rt_renderer_vulkan_tests tests/render/rt_renderer_vulkan.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_link_libraries(aiverse_rt_renderer_vulkan_tests PRIVATE aiverse_runtime)
    add_test(NAME rt_renderer_vulkan COMMAND aiverse_rt_renderer_vulkan_tests)
    set_tests_properties(rt_renderer_vulkan PROPERTIES SKIP_RETURN_CODE 77 LABELS "Render")
endif()

# NEREID spectral sea in the production renderer (docs/nereid/spectral-sea.md): Vulkan on Linux, Metal on macOS; the GLES twin
# needs AIVERSE_GLES_CAPTURE_GPU_TESTS.
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_world AND TARGET aiverse_client_runtime AND (APPLE OR (AIVERSE_VULKAN AND AIVERSE_PLATFORM STREQUAL "linux")))
    add_executable(aiverse_nereid_sea_renderer_test tests/render/nereid_sea_renderer.cpp)
    target_link_libraries(aiverse_nereid_sea_renderer_test PRIVATE aiverse_client_runtime aiverse_world)
    if(NOT APPLE)
        target_compile_definitions(aiverse_nereid_sea_renderer_test PRIVATE NEREID_SEA_VULKAN=1)
        target_link_libraries(aiverse_nereid_sea_renderer_test PRIVATE aiverse_gfx_vulkan)
    endif()
    add_test(NAME nereid_sea_renderer COMMAND aiverse_nereid_sea_renderer_test)
    set_tests_properties(nereid_sea_renderer PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600 LABELS "NEREID;PRISMA;GPU;Render")
endif()

# Headless Vulkan host of the same HDR / GI scene (Linux, Android device push).
if(AIVERSE_BUILD_HDR_TESTS AND AIVERSE_VULKAN AND AIVERSE_PLATFORM MATCHES "^(linux|android)$")
    add_executable(aiverse_hdr_vulkan tests/render/hdr_vulkan.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_link_libraries(aiverse_hdr_vulkan PRIVATE aiverse_runtime)
    if(AIVERSE_BUILD_TESTS)
        foreach(_case dynamic_gi compute_gi compute_gi_cascades compute_gi_scroll)
            add_test(NAME lighting_${_case}_vulkan COMMAND aiverse_hdr_vulkan)
        endforeach()
        set_tests_properties(lighting_dynamic_gi_vulkan PROPERTIES ENVIRONMENT "AIVERSE_DYNAMIC_GI_VERIFY=1")
        set_tests_properties(lighting_compute_gi_vulkan PROPERTIES ENVIRONMENT "AIVERSE_COMPUTE_GI_VERIFY=1")
        set_tests_properties(lighting_compute_gi_cascades_vulkan PROPERTIES
            ENVIRONMENT "AIVERSE_COMPUTE_GI_VERIFY=1;AIVERSE_COMPUTE_GI_CASCADES=3")
        set_tests_properties(lighting_compute_gi_scroll_vulkan PROPERTIES
            ENVIRONMENT "AIVERSE_COMPUTE_GI_VERIFY=1;AIVERSE_COMPUTE_GI_CASCADES=2;AIVERSE_COMPUTE_GI_SCROLL=1")
        foreach(_fx dof motion ao ssr ssr_gbuffer flare smaa distort streaks halation haze fsr histogram)
            add_test(NAME prisma_${_fx}_vulkan COMMAND aiverse_hdr_vulkan)
            set_tests_properties(prisma_${_fx}_vulkan PROPERTIES ENVIRONMENT "AIVERSE_PRISMA_EFFECT_TEST=${_fx}"
                LABELS "Lighting;GPU;Vulkan;Prisma" TIMEOUT 120 RUN_SERIAL TRUE SKIP_RETURN_CODE 77
                PASS_REGULAR_EXPRESSION "PRISMA ${_fx}: (diff [0-9.]+ )?PASS|HDR Vulkan: skipped" FAIL_REGULAR_EXPRESSION "FAIL")
        endforeach()
        add_test(NAME lighting_baked_vulkan COMMAND aiverse_hdr_vulkan)
        set_tests_properties(lighting_baked_vulkan PROPERTIES ENVIRONMENT "AIVERSE_BAKED_LIGHTING_TEST=1"
            LABELS "Lighting;GPU;Vulkan" TIMEOUT 120 RUN_SERIAL TRUE SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "Baked lighting: .*PASS|HDR Vulkan: skipped" FAIL_REGULAR_EXPRESSION "FAIL")
        add_test(NAME lighting_luma_vulkan COMMAND aiverse_hdr_vulkan)
        set_tests_properties(lighting_luma_vulkan PROPERTIES ENVIRONMENT "AIVERSE_LUMA_VERIFY=1"
            LABELS "Lighting;GPU;Vulkan" TIMEOUT 180 RUN_SERIAL TRUE SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "Luma GPU 14:.*PASS|HDR Vulkan: skipped" FAIL_REGULAR_EXPRESSION "FAIL")
        set_tests_properties(lighting_dynamic_gi_vulkan lighting_compute_gi_vulkan lighting_compute_gi_cascades_vulkan lighting_compute_gi_scroll_vulkan
            PROPERTIES LABELS "Lighting;GPU;Vulkan" TIMEOUT 120 RUN_SERIAL TRUE SKIP_RETURN_CODE 77
            PASS_REGULAR_EXPRESSION "Dynamic GI GPU 5:.*PASS|HDR Vulkan: skipped" FAIL_REGULAR_EXPRESSION "FAIL")
    endif()
endif()

# Independently selectable CPU cable geometry; no renderer, physics or GPU link.
add_library(aiverse_cables STATIC EXCLUDE_FROM_ALL engine/cables/Cables.cpp)
add_library(AIVERSE::cables ALIAS aiverse_cables)
target_include_directories(aiverse_cables PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
if(NOT MSVC)
    target_compile_options(aiverse_cables PRIVATE -Wall -Wextra)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_cables_tests tests/cables/cables.cpp)
    target_link_libraries(aiverse_cables_tests PRIVATE AIVERSE::cables)
    add_test(NAME cables_geometry COMMAND aiverse_cables_tests)
endif()

# Modeling library (docs/modeling.md): libraries layer above the engine, shared by the editor, MCP, the CLI and
# CPU tests. Link it as AIVERSE::lib_modeling. Header: <aiverselib/modeling/Modeling.h>.
if(AIVERSE_DESKTOP AND (TARGET aiverse_editor_core OR AIVERSE_BUILD_TESTS))
    add_library(aiverse_modeling STATIC libraries/modeling/Inspector.cpp libraries/modeling/VolumeCsg.cpp
        libraries/modeling/Cable.cpp libraries/modeling/Geometry.cpp libraries/modeling/Boolean.cpp
        libraries/modeling/Advanced.cpp libraries/modeling/Document.cpp libraries/modeling/Export.cpp
        libraries/modeling/Clips.cpp libraries/modeling/Recipes.cpp libraries/modeling/MeshOps.cpp
        libraries/modeling/Parts.cpp libraries/modeling/Script.cpp
        libraries/modeling/Viewport.cpp libraries/modeling/Describe.cpp
        libraries/modeling/Collision.cpp libraries/modeling/Fracture.cpp libraries/modeling/Destruction.cpp
        libraries/modeling/Curves.cpp
        libraries/modeling/Edges.cpp
        libraries/modeling/Joints.cpp
        libraries/modeling/TextureBake.cpp
        libraries/modeling/Generators.cpp
        libraries/modeling/Sculpt.cpp)
    # 3D text and logos, model from a picture (docs/modeling.md); built-in fonts embedded at configure time.
    include(cmake/ModelingEmbedFonts.cmake)
    aiverse_modeling_embed_fonts(${CMAKE_CURRENT_BINARY_DIR}/generated/modeling_fonts.cpp)
    target_sources(aiverse_modeling PRIVATE libraries/modeling/Outline.cpp libraries/modeling/ImageMatch.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/generated/modeling_fonts.cpp)
    set_source_files_properties(libraries/modeling/Outline.cpp PROPERTIES INCLUDE_DIRECTORIES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb)
    add_library(AIVERSE::lib_modeling ALIAS aiverse_modeling)
    target_link_libraries(aiverse_modeling PUBLIC aiverse_models aiverse_pack AIVERSE::cables PRIVATE AIVERSE::lib_noise aiverse_lua)
    target_include_directories(aiverse_modeling PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include
        PRIVATE ${CMAKE_CURRENT_BINARY_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb_image_write)
endif()

if(TARGET aiverse_editor_core)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/ModelingOps.cpp apps/editor/core/ModelingImageOps.cpp apps/editor/core/ModelingGeneratorOps.cpp apps/editor/core/StudioPlugin.cpp apps/editor/core/PreviewEncoding.cpp)
    if(AIVERSE_MOTION_DIRECTOR)   # motion_* operations (Motion Director, 4.1.0)
        target_sources(aiverse_editor_core PRIVATE apps/editor/core/MotionDirectorOps.cpp)
        target_compile_definitions(aiverse_editor_core PRIVATE AIVERSE_MOTION_DIRECTOR=1)
        target_link_libraries(aiverse_editor_core PRIVATE aiverse_neural_motion)   # provider neural.locomotion
    endif()
    if(AIVERSE_VIDEO_MOCAP)   # mocap_* operations (MIMIC video mocap, 4.2.0 preview)
        target_sources(aiverse_editor_core PRIVATE apps/editor/core/MocapOps.cpp)
        target_compile_definitions(aiverse_editor_core PRIVATE AIVERSE_VIDEO_MOCAP=1)
        target_link_libraries(aiverse_editor_core PRIVATE aiverse_neural aiverse_video)
    endif()
    target_link_libraries(aiverse_editor_core PRIVATE ${CMAKE_DL_LIBS})
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_modeling)
endif()

# The Medical SDK plugin (module, Studio panel, packaging, assets and tests) lives in
# https://github.com/chromealex/AIVERSE-SDK-Medical. Its prepare.py exports this engine
# into a separate source tree and replaces this block with cmake/MedicalSDK.cmake.
if(AIVERSE_BUILD_MEDICAL_SDK AND TARGET aiverse_editor_core)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/medical-sdk/Plugin.cpp")
        message(FATAL_ERROR "AIVERSE_BUILD_MEDICAL_SDK needs a tree prepared by AIVERSE-SDK-Medical/prepare.py")
    endif()
endif()

if(AIVERSE_BUILD_TESTS AND TARGET aiverse_editor_core)
    add_executable(aiverse_inspector_tests tests/modeling/inspector.cpp)
    target_link_libraries(aiverse_inspector_tests PRIVATE aiverse_editor_core aiverse_modeling aiverse_models aiverse_zstd_dec)
    add_test(NAME model_inspector COMMAND aiverse_inspector_tests ${CMAKE_SOURCE_DIR}/apps/studio-web/src/graphs/inspectorDemo.json)
    if(TARGET aiversemcp AND Python3_EXECUTABLE)
        add_test(NAME transmute_mcp COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tools/mcp/test_transmute_stdio.py" $<TARGET_FILE:aiversemcp>)
    endif()
    if(TARGET aiversemcp AND Python3_Interpreter_FOUND)
        add_test(NAME studio_plugin_manager COMMAND ${Python3_EXECUTABLE} -B
            ${CMAKE_SOURCE_DIR}/tests/studio_plugin_manager.py)
        # The Python files the packaged Studio stages (apps/studio-native AIVERSE_STUDIO_PKG_TOOLS) import and run alone.
        add_test(NAME studio_bundle_tools COMMAND ${Python3_EXECUTABLE} -B
            ${CMAKE_SOURCE_DIR}/tests/studio_plugins/bundle_tools.py)
        if(TARGET aiverse_medical_sdk AND EXISTS "${AIVERSE_MEDICAL_WEB_DIST}/panel.js")
            add_test(NAME medical_plugin_lifecycle COMMAND ${Python3_EXECUTABLE} -B
                ${CMAKE_SOURCE_DIR}/tests/medical_plugin.py $<TARGET_FILE:aiversemcp>
                $<TARGET_FILE:aiverse_medical_sdk> "${AIVERSE_MEDICAL_WEB_DIST}")
            foreach(op IN ITEMS anatomy_atlas medical_viewer)
                add_test(NAME ${op}_mcp COMMAND ${Python3_EXECUTABLE} -B
                    ${CMAKE_SOURCE_DIR}/tests/medical_plugin.py $<TARGET_FILE:aiversemcp>
                    $<TARGET_FILE:aiverse_medical_sdk> "${AIVERSE_MEDICAL_WEB_DIST}" ${op})
            endforeach()
        endif()
        add_test(NAME model_inspector_mcp COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/modeling/inspector_mcp.py $<TARGET_FILE:aiversemcp> ${CMAKE_SOURCE_DIR} $<TARGET_FILE:aiverse_modeling_cli>)
    endif()
    # Generic Studio plugin loader with fake legacy and aiverse-studio-plugin-1 modules.
    add_library(aiverse_fake_plugin_base MODULE tests/studio_plugins/fake_modules.cpp)
    target_compile_definitions(aiverse_fake_plugin_base PRIVATE AIVERSE_FAKE_DEPENDENT=0)
    add_library(aiverse_fake_plugin_dependent MODULE tests/studio_plugins/fake_modules.cpp)
    target_compile_definitions(aiverse_fake_plugin_dependent PRIVATE AIVERSE_FAKE_DEPENDENT=1)
    add_executable(aiverse_studio_plugin_loader_tests tests/studio_plugins/loader_test.cpp)
    target_include_directories(aiverse_studio_plugin_loader_tests PRIVATE ${CMAKE_SOURCE_DIR})
    target_link_libraries(aiverse_studio_plugin_loader_tests PRIVATE aiverse_editor_core)
    add_dependencies(aiverse_studio_plugin_loader_tests aiverse_fake_plugin_base aiverse_fake_plugin_dependent)
    add_test(NAME studio_plugin_loader COMMAND aiverse_studio_plugin_loader_tests
        $<TARGET_FILE:aiverse_fake_plugin_base> $<TARGET_FILE:aiverse_fake_plugin_dependent>)
    add_executable(aiverse_studio_plugin_op_calls_tests tests/studio_plugins/op_calls_test.cpp)
    target_include_directories(aiverse_studio_plugin_op_calls_tests PRIVATE ${CMAKE_SOURCE_DIR})
    target_link_libraries(aiverse_studio_plugin_op_calls_tests PRIVATE aiverse_editor_core)
    add_test(NAME studio_plugin_op_calls COMMAND aiverse_studio_plugin_op_calls_tests)
    add_executable(aiverse_studio_frame_policy_tests tests/studio_plugins/frame_policy_test.cpp)
    target_include_directories(aiverse_studio_frame_policy_tests PRIVATE ${CMAKE_SOURCE_DIR})
    add_test(NAME studio_frame_policy COMMAND aiverse_studio_frame_policy_tests)
    add_executable(aiverse_modeling_volume_tests tests/modeling/volume_fields.cpp)
    target_link_libraries(aiverse_modeling_volume_tests PRIVATE aiverse_modeling aiverse_zstd_dec)
    add_test(NAME modeling_volume_fields COMMAND aiverse_modeling_volume_tests)
    add_executable(aiverse_modeling_mesh_ops_tests tests/modeling/mesh_ops.cpp)
    target_link_libraries(aiverse_modeling_mesh_ops_tests PRIVATE aiverse_modeling aiverse_zstd_dec)
    add_test(NAME modeling_mesh_ops COMMAND aiverse_modeling_mesh_ops_tests)
    add_executable(aiverse_modeling_parts_tests tests/modeling/parts.cpp)
    target_link_libraries(aiverse_modeling_parts_tests PRIVATE aiverse_modeling aiverse_zstd_dec)
    add_test(NAME modeling_parts COMMAND aiverse_modeling_parts_tests)
    add_executable(aiverse_modeling_generators_tests tests/modeling/generators.cpp)
    target_link_libraries(aiverse_modeling_generators_tests PRIVATE aiverse_modeling aiverse_zstd_dec)
    add_test(NAME modeling_generators COMMAND aiverse_modeling_generators_tests ${CMAKE_CURRENT_SOURCE_DIR}/examples/modeling/generators)
    add_executable(aiverse_modeling_script_tests tests/modeling/script.cpp)
    target_link_libraries(aiverse_modeling_script_tests PRIVATE aiverse_modeling aiverse_zstd_dec)
    add_test(NAME modeling_script COMMAND aiverse_modeling_script_tests)
    add_executable(aiverse_modeling_viewport_tests tests/modeling/viewport.cpp)
    target_link_libraries(aiverse_modeling_viewport_tests PRIVATE aiverse_modeling aiverse_zstd_dec)
    add_test(NAME modeling_viewport COMMAND aiverse_modeling_viewport_tests)
    add_executable(aiverse_modeling_texture_bake_tests tests/modeling/texture_bake.cpp)
    target_link_libraries(aiverse_modeling_texture_bake_tests PRIVATE aiverse_modeling aiverse_zstd_dec)
    target_compile_definitions(aiverse_modeling_texture_bake_tests PRIVATE AIVERSE_MODELING_EXAMPLES="${CMAKE_CURRENT_SOURCE_DIR}/examples/modeling")
    add_test(NAME modeling_texture_bake COMMAND aiverse_modeling_texture_bake_tests)
    add_test(NAME modeling_fur COMMAND aiverse_modeling_texture_bake_tests --fur)
    if(TARGET aiverse_headless_model_frame)
        add_executable(aiverse_modeling_fur_frame EXCLUDE_FROM_ALL tests/modeling/fur_frame.cpp)
        target_link_libraries(aiverse_modeling_fur_frame PRIVATE aiverse_headless_model_frame)
    endif()
    add_executable(aiverse_modeling_image_text_tests tests/modeling/image_text.cpp)
    target_link_libraries(aiverse_modeling_image_text_tests PRIVATE aiverse_modeling aiverse_zstd_dec)
    add_test(NAME modeling_image_text COMMAND aiverse_modeling_image_text_tests)
    add_executable(aiverse_modeling_curves_tests tests/modeling/curves.cpp)
    target_link_libraries(aiverse_modeling_curves_tests PRIVATE aiverse_modeling aiverse_zstd_dec)
    add_test(NAME modeling_curves COMMAND aiverse_modeling_curves_tests)
    add_executable(aiverse_modeling_edges_tests tests/modeling/edges.cpp)
    target_link_libraries(aiverse_modeling_edges_tests PRIVATE aiverse_modeling aiverse_zstd_dec)
    add_test(NAME modeling_edges COMMAND aiverse_modeling_edges_tests)
    add_executable(aiverse_modeling_sculpt_tests tests/modeling/sculpt.cpp)
    target_link_libraries(aiverse_modeling_sculpt_tests PRIVATE aiverse_modeling aiverse_zstd_dec)
    add_test(NAME modeling_sculpt COMMAND aiverse_modeling_sculpt_tests)
    add_executable(aiverse_modeling_examples_tests tests/modeling/examples.cpp)
    target_link_libraries(aiverse_modeling_examples_tests PRIVATE aiverse_modeling aiverse_zstd_dec)
    add_executable(aiverse_modeling_physics_tests tests/modeling/physics.cpp)
    target_link_libraries(aiverse_modeling_physics_tests PRIVATE aiverse_modeling aiverse_zstd_dec)
    target_compile_definitions(aiverse_modeling_physics_tests PRIVATE AIVERSE_MODELING_EXAMPLES="${CMAKE_CURRENT_SOURCE_DIR}/examples/modeling/scripts")
    if(TARGET AIVERSE::physics)   # drop test bodies into a real Box3D scene when the physics owner is built
        target_link_libraries(aiverse_modeling_physics_tests PRIVATE AIVERSE::physics)
        target_compile_definitions(aiverse_modeling_physics_tests PRIVATE AIVERSE_MODELING_TEST_BOX3D=1)
    endif()
    add_test(NAME modeling_physics COMMAND aiverse_modeling_physics_tests)
    add_executable(aiverse_modeling_joints_tests tests/modeling/joints.cpp)
    target_link_libraries(aiverse_modeling_joints_tests PRIVATE aiverse_modeling aiverse_zstd_dec)
    if(TARGET AIVERSE::physics)   # run the exported joint scene in a real Box3D World when the physics owner is built
        target_link_libraries(aiverse_modeling_joints_tests PRIVATE AIVERSE::physics)
        target_compile_definitions(aiverse_modeling_joints_tests PRIVATE AIVERSE_MODELING_TEST_BOX3D=1)
    endif()
    add_test(NAME modeling_joints COMMAND aiverse_modeling_joints_tests)
    add_test(NAME modeling_examples COMMAND aiverse_modeling_examples_tests ${CMAKE_CURRENT_SOURCE_DIR}/examples/modeling/scripts)
    add_executable(aiverse_modeling_surface_tests tests/modeling/surface.cpp)
    target_link_libraries(aiverse_modeling_surface_tests PRIVATE aiverse_modeling aiverse_zstd_dec)
    add_test(NAME modeling_surface COMMAND aiverse_modeling_surface_tests)
    add_executable(aiverse_modeling_image_text_mcp_tests tests/modeling/image_text_mcp.cpp)
    target_link_libraries(aiverse_modeling_image_text_mcp_tests PRIVATE aiverse_editor_core aiverse_modeling aiverse_models aiverse_zstd_dec)
    add_test(NAME modeling_image_text_mcp COMMAND aiverse_modeling_image_text_mcp_tests ${CMAKE_CURRENT_SOURCE_DIR})
    add_executable(aiverse_modeling_tests tests/modeling/modeling.cpp)
    target_link_libraries(aiverse_modeling_tests PRIVATE aiverse_editor_core aiverse_modeling aiverse_models aiverse_zstd_dec)
    add_test(NAME modeling_authoring COMMAND aiverse_modeling_tests)
endif()

if(TARGET aiverse_editor_core AND AIVERSE_BUILD_TOOLS)
    add_executable(aiverse_modeling_cli tools/modeling/main.cpp)
    set_target_properties(aiverse_modeling_cli PROPERTIES OUTPUT_NAME aiverse_modeling)
    if(AIVERSE_BUILD_TESTS AND Python3_Interpreter_FOUND)
        add_test(NAME destruction_bake COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/destruction_bake.py $<TARGET_FILE:aiverse_modeling_cli>)
        set_tests_properties(destruction_bake PROPERTIES LABELS "DESTRUCTION;MODELING")
        add_test(NAME modeling_volume_csg COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/modeling/volume_csg.py $<TARGET_FILE:aiverse_modeling_cli>)
        add_test(NAME modeling_fur_mcp COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/modeling/fur_mcp.py $<TARGET_FILE:aiversemcp>)
        add_test(NAME modeling_forma COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/modeling/forma_import.py $<TARGET_FILE:aiverse_modeling_cli> $<TARGET_FILE:aiversemcp>)
        if(NOT AIVERSE_MOTION_DIRECTOR AND TARGET aiversemcp)
            add_test(NAME animation_motion_director_flag_off COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/animation/motion_director_flag_off.py $<TARGET_FILE:aiversemcp> ${CMAKE_SOURCE_DIR})
        endif()
        if(NOT AIVERSE_VIDEO_MOCAP AND TARGET aiversemcp)
            add_test(NAME animation_video_mocap_flag_off COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/animation/video_mocap_flag_off.py $<TARGET_FILE:aiversemcp> ${CMAKE_SOURCE_DIR})
        endif()
        if(AIVERSE_VIDEO_MOCAP)
            add_test(NAME animation_video_mocap_ops COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/animation/video_mocap_ops.py $<TARGET_FILE:aiverse_modeling_cli> ${CMAKE_SOURCE_DIR} "$<$<TARGET_EXISTS:aiverse_video_core_test>:$<TARGET_FILE:aiverse_video_core_test>>" "$<$<TARGET_EXISTS:aiverse_video_mocap_estimate_tests>:$<TARGET_FILE:aiverse_video_mocap_estimate_tests>>")
            set_tests_properties(animation_video_mocap_ops PROPERTIES LABELS "ANIMATION")
            if(TARGET aiversemcp)
                add_test(NAME animation_video_mocap_hands COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/animation/video_mocap_hands.py $<TARGET_FILE:aiversemcp>)
                set_tests_properties(animation_video_mocap_hands PROPERTIES LABELS "ANIMATION")
            endif()
        endif()
        if(AIVERSE_MOTION_DIRECTOR)
            add_test(NAME animation_motion_director_ops COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tests/animation/motion_director_ops.py $<TARGET_FILE:aiverse_modeling_cli> ${CMAKE_SOURCE_DIR})
        endif()
    endif()
    target_link_libraries(aiverse_modeling_cli PRIVATE aiverse_editor_core aiverse_modeling aiverse_models aiverse_zstd_dec)
endif()
if(TARGET aiverse_modeling AND NOT MSVC)
    target_compile_options(aiverse_modeling PRIVATE -Wall -Wextra)
endif()

# Optional standalone physics example; normal RTS/FPS clients do not create a physics world.
if(AIVERSE_ENABLE_PHYSICS)
    option(AIVERSE_BUILD_PHYSICS_DEMO "Build the interactive Box3D sandbox" ${AIVERSE_DESKTOP})
    option(AIVERSE_BUILD_CAVERNS_PLANET_DEMO "Build the optional native planetary Caverns chamber" OFF)
    option(AIVERSE_CAVERNS_PLANET_DEMO_SMOKE "Register graphical Caverns scenario tests (requires display)" OFF)
    if(AIVERSE_CAVERNS_PLANET_DEMO_SMOKE AND (NOT AIVERSE_BUILD_CAVERNS_PLANET_DEMO OR NOT AIVERSE_DESKTOP OR NOT AIVERSE_BUILD_TESTS))
        message(FATAL_ERROR "Caverns demo smoke requires desktop demo and tests")
    endif()
    if(AIVERSE_BUILD_TESTS)
        add_executable(aiverse_physics_tests tests/physics/tests.cpp)
        target_link_libraries(aiverse_physics_tests PRIVATE AIVERSE::physics)
        add_test(NAME physics_runtime COMMAND aiverse_physics_tests ${PROJECT_SOURCE_DIR}/examples/physics/scene.json)
        add_executable(aiverse_mechanics520_combined_tests tests/libraries/mechanics520_combined_tests.cpp)
        target_link_libraries(aiverse_mechanics520_combined_tests PRIVATE AIVERSE::gameplay_native AIVERSE::physics)
        add_test(NAME mechanics520_combined COMMAND aiverse_mechanics520_combined_tests)
        add_executable(aiverse_mechanics520_physics_host_tests tests/libraries/mechanics520_physics_host_tests.cpp)
        target_link_libraries(aiverse_mechanics520_physics_host_tests PRIVATE AIVERSE::gameplay_native AIVERSE::physics)
        add_test(NAME mechanics520_physics_host COMMAND aiverse_mechanics520_physics_host_tests)
        add_executable(aiverse_nexus_impulse_tests tests/physics/nexus_impulse.cpp)
        target_link_libraries(aiverse_nexus_impulse_tests PRIVATE AIVERSE::physics)
        add_test(NAME physics_nexus_impulse COMMAND aiverse_nexus_impulse_tests)
        add_executable(aiverse_polaris_scene_test tests/physics/polaris_scene.cpp)
        target_link_libraries(aiverse_polaris_scene_test PRIVATE AIVERSE::physics)
        add_test(NAME polaris_scene COMMAND aiverse_polaris_scene_test)
        set_tests_properties(polaris_scene PROPERTIES LABELS "Gameplay;POLARIS;PHYSICS")
        add_executable(aiverse_physics_scene_tests tests/physics/scene_tests.cpp)
        target_link_libraries(aiverse_physics_scene_tests PRIVATE AIVERSE::physics)
        if(NOT MSVC)
            target_compile_options(aiverse_physics_scene_tests PRIVATE -Wall -Wextra)
        endif()
        add_test(NAME physics_scene COMMAND aiverse_physics_scene_tests ${PROJECT_SOURCE_DIR}/examples/physics/scene.json)
        add_executable(aiverse_static_box_batch_test tests/physics/static_box_batch.cpp)
        target_include_directories(aiverse_static_box_batch_test PRIVATE ${PROJECT_SOURCE_DIR})
        add_test(NAME static_box_batch COMMAND aiverse_static_box_batch_test)
        add_executable(aiverse_static_box_scene_test tests/physics/static_box_scene.cpp)
        target_link_libraries(aiverse_static_box_scene_test PRIVATE AIVERSE::physics)
        add_test(NAME static_box_scene COMMAND aiverse_static_box_scene_test)
        set_tests_properties(static_box_batch static_box_scene PROPERTIES LABELS "PHYSICS;BIM")
        add_executable(aiverse_static_box_bindings_test tests/physics/static_box_bindings.cpp)
        target_include_directories(aiverse_static_box_bindings_test PRIVATE ${PROJECT_SOURCE_DIR})
        add_test(NAME static_box_bindings COMMAND aiverse_static_box_bindings_test)
        add_executable(aiverse_static_box_ecs_test tests/physics/static_box_ecs.cpp)
        target_link_libraries(aiverse_static_box_ecs_test PRIVATE AIVERSE::physics)
        add_test(NAME static_box_ecs COMMAND aiverse_static_box_ecs_test)
        set_tests_properties(static_box_bindings static_box_ecs PROPERTIES LABELS "PHYSICS;BIM;ECS")
        add_executable(aiverse_static_box_persistence_test tests/physics/static_box_persistence.cpp)
        target_include_directories(aiverse_static_box_persistence_test PRIVATE ${PROJECT_SOURCE_DIR})
        add_test(NAME static_box_persistence COMMAND aiverse_static_box_persistence_test)
        add_executable(aiverse_static_box_registry_test tests/physics/static_box_registry.cpp)
        target_include_directories(aiverse_static_box_registry_test PRIVATE ${PROJECT_SOURCE_DIR})
        add_test(NAME static_box_registry COMMAND aiverse_static_box_registry_test)
        set_tests_properties(static_box_persistence static_box_registry PROPERTIES LABELS "PHYSICS;BIM;ECS")
        add_executable(aiverse_static_box_simulation_test tests/physics/static_box_simulation.cpp)
        target_link_libraries(aiverse_static_box_simulation_test PRIVATE aiverse_engine AIVERSE::physics)
        add_test(NAME static_box_simulation COMMAND aiverse_static_box_simulation_test)
        set_tests_properties(static_box_simulation PROPERTIES LABELS "PHYSICS;BIM;ECS")
        add_executable(aiverse_static_box_orientation_test tests/physics/static_box_orientation.cpp)
        target_include_directories(aiverse_static_box_orientation_test PRIVATE ${PROJECT_SOURCE_DIR})
        add_test(NAME static_box_orientation COMMAND aiverse_static_box_orientation_test)
        add_executable(aiverse_static_box_oriented_scene_test tests/physics/static_box_oriented_scene.cpp)
        target_link_libraries(aiverse_static_box_oriented_scene_test PRIVATE AIVERSE::physics)
        add_test(NAME static_box_oriented_scene COMMAND aiverse_static_box_oriented_scene_test)
        set_tests_properties(static_box_orientation static_box_oriented_scene PROPERTIES LABELS "PHYSICS;BIM;ECS")




        add_executable(aiverse_world_processes_planet_host_test tests/world_processes_planet_host_test.cpp)
        target_link_libraries(aiverse_world_processes_planet_host_test PRIVATE aiverse_game aiverse_world aiverse_models aiverse_zstd_dec AIVERSE::libraries AIVERSE::physics)
        add_test(NAME world_processes_planet_host_test COMMAND aiverse_world_processes_planet_host_test)
        set_tests_properties(world_processes_planet_host_test PROPERTIES LABELS "PHYSICS;WorldProcesses")
        add_executable(aiverse_planet_forest_visual_test tests/planet_forest_visual_test.cpp)
        target_link_libraries(aiverse_planet_forest_visual_test PRIVATE aiverse_game_view aiverse_zstd_dec AIVERSE::libraries)
        add_test(NAME planet_forest_visual COMMAND aiverse_planet_forest_visual_test)
        set_tests_properties(planet_forest_visual PROPERTIES LABELS "WorldProcesses;TerraWeave")
        add_executable(aiverse_terraweave_caverns_planet_collision_test
            tests/terraweave_caverns_planet_collision_test.cpp)
        target_link_libraries(aiverse_terraweave_caverns_planet_collision_test PRIVATE
            aiverse_game_view aiverse_models aiverse_world AIVERSE::physics)
        add_test(NAME terraweave_caverns_planet_collision
            COMMAND aiverse_terraweave_caverns_planet_collision_test)
        set_tests_properties(terraweave_caverns_planet_collision PROPERTIES
            LABELS "TerraWeave;Caverns;PHYSICS")
    endif()
    if(AIVERSE_BUILD_CAVERNS_PLANET_DEMO AND AIVERSE_DESKTOP)
        add_executable(aiverse_caverns_planet_demo examples/world/terraweave_native/PlanetCavernsDemo.cpp $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_caverns_planet_demo PRIVATE aiverse_runtime aiverse_game_view aiverse_models aiverse_world AIVERSE::physics)
        if(AIVERSE_CAVERNS_PLANET_DEMO_SMOKE)
            find_package(Python3 COMPONENTS Interpreter REQUIRED)
            foreach(scenario IN ITEMS chamber portal swim moving_restore portal_restore swim_restore)
                add_test(NAME terraweave_caverns_demo_${scenario}
                    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/caverns/native_demo_smoke.py"
                        "$<TARGET_FILE:aiverse_caverns_planet_demo>" "${scenario}"
                        "${CMAKE_BINARY_DIR}/caverns-demo-reports")
                set_tests_properties(terraweave_caverns_demo_${scenario} PROPERTIES
                    LABELS "TerraWeave;Caverns;PHYSICS;Renderer3D;NativeDemo"
                    TIMEOUT 900 RESOURCE_LOCK caverns_native_display)
            endforeach()
        endif()
    endif()
    if(AIVERSE_BUILD_PHYSICS_DEMO AND AIVERSE_DESKTOP)
        add_executable(aiverse_physics_demo examples/physics/main.cpp $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_physics_demo PRIVATE AIVERSE::physics aiverse_runtime aiverse_i18n)
        target_compile_definitions(aiverse_physics_demo PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    endif()
endif()

# Multiplayer physics sandbox place on replica + physics::Scene (agent-place, docs/replica.md "First milestone").
# Library aiverse_place (server, client logic, bots, SimNet load harness); executable aiverse_place
# (target aiverse_place_app): serve / bots / load everywhere, the graphical client on desktop builds.
if(AIVERSE_ENABLE_PHYSICS AND NOT EMSCRIPTEN)
    add_library(aiverse_place STATIC apps/place/PlaceProtocol.cpp apps/place/PlaceServer.cpp apps/place/PlaceClient.cpp apps/place/PlacePredict.cpp apps/place/PlaceSim.cpp
                apps/place/PlaceAdmission.cpp apps/place/PlaceLink.cpp)
    target_link_libraries(aiverse_place PUBLIC aiverse_net_replica AIVERSE::physics)
    target_include_directories(aiverse_place PUBLIC ${PROJECT_SOURCE_DIR})

    # Explicit native performance-acceptance mode for Debug test builds:
    # retain Debug symbols, asserts, Box3D validation, scene/substeps, 4G
    # network traffic and the strict <5ms tick budget. Optimizing only
    # the production hot-path dependencies avoids measuring a 523-body
    # load against -O0 libraries while leaving ordinary Debug builds alone.
    # OFF by default; the one-pass performance gate enables it explicitly.
    option(AIVERSE_PLACE_FAST_DEBUG
        "Enable -O2 for Place/Box3D/replica hot paths in Debug, retaining assertions"
        OFF)
    if(AIVERSE_PLACE_FAST_DEBUG)
        if(CMAKE_CXX_COMPILER_ID MATCHES "^(AppleClang|Clang|GNU)$")
            foreach(_place_hot_target IN ITEMS
                    aiverse_place aiverse_net_replica aiverse_net
                    aiverse_physics box3d)
                if(TARGET ${_place_hot_target})
                    target_compile_options(${_place_hot_target} PRIVATE
                        "$<$<CONFIG:Debug>:-O2>")
                endif()
            endforeach()
        else()
            message(WARNING "AIVERSE_PLACE_FAST_DEBUG is only implemented for AppleClang/Clang/GNU")
        endif()
    endif()
    option(AIVERSE_BUILD_PLACE_CLIENT "Build the graphical client into aiverse_place" ${AIVERSE_BUILD_CLIENT})
    if(AIVERSE_BUILD_PLACE_CLIENT AND AIVERSE_DESKTOP)
        add_executable(aiverse_place_app apps/place/main.cpp apps/place/PlaceView.cpp $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_place_app PRIVATE aiverse_place aiverse_runtime aiverse_i18n)
        target_compile_definitions(aiverse_place_app PRIVATE AIVERSE_PLACE_CLIENT=1 AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    else()
        add_executable(aiverse_place_app apps/place/main.cpp)
        target_link_libraries(aiverse_place_app PRIVATE aiverse_place)
    endif()
    target_sources(aiverse_place_app PRIVATE apps/place/StudioSession.cpp)
    set_target_properties(aiverse_place_app PROPERTIES OUTPUT_NAME aiverse_place)
    if(NOT MSVC)
        target_compile_options(aiverse_place PRIVATE -Wall -Wextra)
        target_compile_options(aiverse_place_app PRIVATE -Wall -Wextra)
    endif()
    if(AIVERSE_BUILD_TESTS)
        add_executable(aiverse_place_tests tests/place/place_tests.cpp)
        target_link_libraries(aiverse_place_tests PRIVATE aiverse_place aiverse_lua)
        if(NOT MSVC)
            target_compile_options(aiverse_place_tests PRIVATE -Wall -Wextra)
        endif()
        add_test(NAME place COMMAND aiverse_place_tests ${PROJECT_SOURCE_DIR}/examples/place/scene.json)
        # The place test includes a strict measured server-tick (<5 ms) performance
        # budget. Never co-schedule it with heavyweight CTests: competing
        # workers distort wall-clock time without changing simulation work.
        # Preserve the original performance threshold and all functional checks.
        set_tests_properties(place PROPERTIES RUN_SERIAL TRUE)
        # Place hosting: tickets, gate, reconnect, suspend, WebSocket (agent-place-secure, docs/replica.md § Place hosting)
        add_executable(aiverse_place_input_tests tests/place/place_input_tests.cpp)
        target_include_directories(aiverse_place_input_tests PRIVATE ${PROJECT_SOURCE_DIR})
        add_test(NAME place_input COMMAND aiverse_place_input_tests)
        add_executable(aiverse_place_secure_tests tests/place/place_secure_tests.cpp)
        target_link_libraries(aiverse_place_secure_tests PRIVATE aiverse_place)
        if(NOT MSVC)
            target_compile_options(aiverse_place_secure_tests PRIVATE -Wall -Wextra)
        endif()
        add_test(NAME place_secure COMMAND aiverse_place_secure_tests)
        if(Python3_EXECUTABLE AND AIVERSE_DESKTOP)
            add_test(NAME place_studio_group COMMAND "${Python3_EXECUTABLE}"
                "${PROJECT_SOURCE_DIR}/tests/place/studio_group.py" $<TARGET_FILE:aiverse_place_app>
                "${PROJECT_SOURCE_DIR}/examples/place/scene.json")
            set_tests_properties(place_studio_group PROPERTIES TIMEOUT 150)
        endif()
    endif()
endif()

# VIVID stage 5D: real macOS scene/renderer visual acceptance preview.
# GUI-driven, NOT a CTest (requires drawable, snapshots and actual shadows).
# The runtime object library owns the platform entry point (aiverseMain).
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos")
    add_executable(aiverse_vivid_renderer_preview tests/vivid/renderer_preview.cpp)
    target_link_libraries(aiverse_vivid_renderer_preview PRIVATE
        aiverse_runtime AIVERSE::vivid_actor AIVERSE::MotionWeave aiverse_zstd_dec)
    target_compile_features(aiverse_vivid_renderer_preview PRIVATE cxx_std_20)
endif()

# VIVID Creator: interactive DNA + rig/eye/skin/hair authoring with
# MotionWeave and native Model/ShaderGraph preview. Separate from the
# general editor and optional for non-desktop builds.
if(AIVERSE_DESKTOP AND (AIVERSE_BUILD_TOOLS OR AIVERSE_BUILD_TESTS))
    add_executable(aiverse_vivid_creator tools/vivid-creator/main.cpp)
    target_link_libraries(aiverse_vivid_creator PRIVATE
        aiverse_runtime AIVERSE::vivid_human AIVERSE::vivid_actor
        AIVERSE::MotionWeave aiverse_zstd_dec)
    target_compile_features(aiverse_vivid_creator PRIVATE cxx_std_20)
    target_compile_definitions(aiverse_vivid_creator PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
endif()

option(AIVERSE_BUILD_ANATOMY_FPS_DEMO "Build the interactive 3D SPAS-12 anatomy dismemberment FPS demo" OFF)
if(AIVERSE_BUILD_ANATOMY_FPS_DEMO AND AIVERSE_DESKTOP)
    add_executable(aiverse_demo_anatomy_fps_spas demos/anatomy-fps-spas/main.cpp)
    target_link_libraries(aiverse_demo_anatomy_fps_spas PRIVATE
        aiverse_runtime
        aiverse_audio
        AIVERSE::vivid_human
        AIVERSE::vivid_render
        AIVERSE::InputFlow
        AIVERSE::lib_anatomy_damage
        AIVERSE::lib_mesh_fracture
        AIVERSE::physics
        box3d::box3d
        aiverse_zstd_dec)
    target_compile_features(aiverse_demo_anatomy_fps_spas PRIVATE cxx_std_20)
    # Stage presets, building styles and UI font next to the executable so direct double-click launches work anywhere.
    add_custom_command(TARGET aiverse_demo_anatomy_fps_spas POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:aiverse_demo_anatomy_fps_spas>/presets"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/examples/libraries/mechanics/anatomy/humanoid_sof.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/examples/libraries/mechanics/anatomy/humanoid_flesh.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/examples/libraries/mechanics/anatomy/combat_mech.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/examples/libraries/mechanics/anatomy/spider_arachnid.json"
            "$<TARGET_FILE_DIR:aiverse_demo_anatomy_fps_spas>/presets"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:aiverse_demo_anatomy_fps_spas>/styles"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/engine/assets/building-styles/industrial-steel.json"
            "${CMAKE_CURRENT_SOURCE_DIR}/engine/assets/building-styles/modern.json"
            "$<TARGET_FILE_DIR:aiverse_demo_anatomy_fps_spas>/styles"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/engine/assets/fonts/ui.ttf"
            "$<TARGET_FILE_DIR:aiverse_demo_anatomy_fps_spas>/ui.ttf"
        COMMENT "Staging anatomy FPS demo presets, building styles, and font next to executable")
endif()

# Geometry visibility verification uses the same renderer on GL and Metal.
if(AIVERSE_BUILD_TESTS AND AIVERSE_DESKTOP)
    add_executable(aiverse_geometry_preview tests/geometry/preview.cpp)
    target_link_libraries(aiverse_geometry_preview PRIVATE aiverse_runtime)
    # V1 visuals capture fixture: a suspended car diving and rolling over a kerb (AIVERSE_SCREENSHOT).
    add_executable(aiverse_vehicle_body_capture tests/view/vehicle_body_capture.cpp)
    target_link_libraries(aiverse_vehicle_body_capture PRIVATE aiverse_runtime)
endif()

option(AIVERSE_ENABLE_CLOTH "Build optional presentation XPBD cloth" OFF)
if(AIVERSE_ENABLE_CLOTH)
    add_subdirectory(engine/cloth)
elseif(AIVERSE_BUILD_MEDICAL_SDK)
    add_subdirectory(engine/cloth EXCLUDE_FROM_ALL)
endif()

# LIQUA volumetric liquids (header-only core; GPU twin runners live with the compute twins below).
add_subdirectory(engine/fluid)

# Offline surface proxies (host tool) reuse the model format, PNG encoder and ordinary rendering paths.
if(TARGET aiverse_modeling)
    add_library(aiverse_surface_proxy STATIC tools/modeling/SurfaceProxy.cpp)
    target_link_libraries(aiverse_surface_proxy PUBLIC aiverse_modeling PRIVATE aiverse_branding)
endif()
if(TARGET aiverse_editor_core)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/SurfaceProxyOps.cpp)
    target_link_libraries(aiverse_editor_core PUBLIC aiverse_surface_proxy)
endif()
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_modeling)
    add_executable(aiverse_surface_proxy_tests tests/geometry/surface_proxy.cpp)
    target_link_libraries(aiverse_surface_proxy_tests PRIVATE aiverse_editor_core aiverse_modeling aiverse_zstd_dec)
    add_test(NAME surface_proxy COMMAND aiverse_surface_proxy_tests)
endif()
if(AIVERSE_BUILD_TESTS AND AIVERSE_DESKTOP AND TARGET aiverse_modeling)
    add_executable(aiverse_surface_proxy_preview tests/geometry/surface_preview.cpp)
    target_link_libraries(aiverse_surface_proxy_preview PRIVATE aiverse_runtime aiverse_surface_proxy)
endif()
if(AIVERSE_BUILD_TESTS AND AIVERSE_DESKTOP AND TARGET aiverse_modeling)
    add_executable(aiverse_geometry_bench tools/geometrybench/main.cpp)
    target_link_libraries(aiverse_geometry_bench PRIVATE aiverse_runtime aiverse_surface_proxy)
endif()

option(AIVERSE_BUILD_AUTOLOD "Build offline meshoptimizer LOD tools" OFF)
option(AIVERSE_BUILD_STRATA "Build opt-in Strata import-time virtual geometry builder" ON)
option(AIVERSE_RUNTIME_AUTOLOD "Generate missing rigid-model LODs during upload preparation" ON)
# meshoptimizer is a portable import-time dependency: not used during a render
# frame. Share its exact implementation with the optional offline worker.
if(AIVERSE_RUNTIME_AUTOLOD OR AIVERSE_BUILD_STRATA OR (AIVERSE_BUILD_AUTOLOD AND AIVERSE_DESKTOP))
    if(NOT TARGET aiverse_meshoptimizer_lod)
        add_library(aiverse_meshoptimizer_lod STATIC
            third_party/meshoptimizer/src/allocator.cpp
            third_party/meshoptimizer/src/indexgenerator.cpp
            third_party/meshoptimizer/src/simplifier.cpp
            third_party/meshoptimizer/src/vcacheoptimizer.cpp)
        target_include_directories(aiverse_meshoptimizer_lod PUBLIC third_party/meshoptimizer/src)
    endif()
endif()
# Modeling decimate (libraries/modeling/MeshOps.cpp) uses the same meshoptimizer simplifier when it is built.
if(TARGET aiverse_modeling AND TARGET aiverse_meshoptimizer_lod)
    target_link_libraries(aiverse_modeling PRIVATE aiverse_meshoptimizer_lod)
    target_compile_definitions(aiverse_modeling PRIVATE AIVERSE_MODELING_MESHOPT=1)
endif()
# Modeling unwrap (MeshOps.cpp) charts and packs UVs with the baker's xatlas copy when it is built.
if(TARGET aiverse_modeling AND TARGET aiverse_xatlas)
    target_link_libraries(aiverse_modeling PRIVATE aiverse_xatlas)
    target_compile_definitions(aiverse_modeling PRIVATE AIVERSE_MODELING_XATLAS=1)
endif()
# Modeling asset packs (docs/modeling-packages.md): documents -> a "models" package of AIVERSE-PACKAGES; MCP
# modeling_pack_* in the editor core, publication through tools/pkg/publish_package.py.
if(TARGET aiverse_modeling)
    target_sources(aiverse_modeling PRIVATE libraries/modeling/AssetPack.cpp)
endif()
if(TARGET aiverse_editor_core)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/ModelingPackOps.cpp)
endif()
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_editor_core)
    add_executable(aiverse_modeling_pack_tests tests/modeling/asset_pack.cpp)
    target_link_libraries(aiverse_modeling_pack_tests PRIVATE aiverse_editor_core aiverse_modeling aiverse_models aiverse_zstd_dec)
    add_test(NAME modeling_asset_pack COMMAND aiverse_modeling_pack_tests ${CMAKE_CURRENT_SOURCE_DIR}/examples/modeling/scripts ${CMAKE_CURRENT_SOURCE_DIR})
    if(Python3_EXECUTABLE)
        add_test(NAME modeling_pack_publish COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/pkg/test_publish_package.py)
    endif()
endif()
if(AIVERSE_BUILD_STRATA)
    add_library(aiverse_strata_builder STATIC
        engine/render/StrataBuilder.cpp
        engine/render/StrataSeamTopology.cpp)
    target_link_libraries(aiverse_strata_builder PUBLIC aiverse_meshoptimizer_lod)
    target_include_directories(aiverse_strata_builder PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    add_library(aiverse_strata_model_adapter STATIC
        engine/render/StrataModelAdapter.cpp
        engine/render/StrataCooked.cpp
        engine/render/StrataSourceSeams.cpp)
    target_link_libraries(aiverse_strata_model_adapter PUBLIC aiverse_strata_builder aiverse_models)
    target_include_directories(aiverse_strata_model_adapter PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    # Per-pass CPU reference selection, using existing Geometry.cpp projection.
    # Output is non-submitting source-local index ranges, not GPU commands.
    add_library(aiverse_strata_view STATIC engine/render/StrataView.cpp)
    target_link_libraries(aiverse_strata_view PUBLIC aiverse_strata_model_adapter aiverse_models)
    target_include_directories(aiverse_strata_view PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    # Offline archive IO is independently linkable by native import/editor
    # tools without pulling the complete renderer or a gfx::Device.
    add_library(aiverse_strata_disk STATIC
        engine/render/StrataDiskPages.cpp
        engine/render/StrataStreamingCoordinator.cpp)
    target_link_libraries(aiverse_strata_disk PUBLIC aiverse_strata_model_adapter
        PRIVATE aiverse_zstd_dec)
    if(TARGET aiverse_zstd)   # the compact mesh-page writer compresses
        target_compile_definitions(aiverse_strata_disk PRIVATE AIVERSE_STRATA_ZSTD_WRITE=1)
    endif()
    target_include_directories(aiverse_strata_disk PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR})
    if(NOT EMSCRIPTEN)
        find_package(Threads REQUIRED)
        target_link_libraries(aiverse_strata_disk PUBLIC Threads::Threads)
    endif()
    # Portable Vulkan/GLES3/WebGL2 fallback: CPU-selected LOD frontiers and
    # immutable auxiliary INDEX-only data. Original Model VB stays owned by
    # Renderer3D/GlobalGeometryPool; no second Strata vertex allocator.
    add_library(aiverse_strata_portable STATIC
        engine/render/StrataPortableRender.cpp
        engine/render/StrataDebugView.cpp
        engine/render/StrataIndexResidency.cpp
        engine/render/StrataIndexPages.cpp)
    target_link_libraries(aiverse_strata_portable PUBLIC
        aiverse_strata_view aiverse_models aiverse_strata_disk)
    target_include_directories(aiverse_strata_portable PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR})
    # GPU metadata is a non-drawing, source-revision-checked storage buffer.
    # Original GPU geometry MUST remain owned by GlobalGeometryPool.
    add_library(aiverse_strata_gpu_scene STATIC engine/render/StrataGpuScene.cpp)
    target_link_libraries(aiverse_strata_gpu_scene PUBLIC aiverse_strata_model_adapter)
    target_include_directories(aiverse_strata_gpu_scene PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    # Metal/Vulkan diagnostic GPU cluster selection. Vulkan also writes
    # guarded indexed indirect candidates, but Renderer3D is still the
    # exclusive production draw owner (no automatic GPU raster switch).
    add_library(aiverse_strata_gpu_culling STATIC engine/render/StrataGpuCulling.cpp)
    target_link_libraries(aiverse_strata_gpu_culling PUBLIC
        aiverse_strata_gpu_scene aiverse_strata_view)
    target_include_directories(aiverse_strata_gpu_culling PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    # Shared-gfx indirect argument preflight. No live draw path is selected:
    # renderer ownership/parity gates are explicit and default Legacy.
    add_library(aiverse_strata_render_routing STATIC
        engine/render/StrataRenderRouting.cpp
        engine/render/StrataRendererPreview.cpp
        engine/render/StrataVulkanIndirectContract.cpp)
    target_link_libraries(aiverse_strata_render_routing PUBLIC
        aiverse_strata_gpu_scene aiverse_strata_view)
    target_include_directories(aiverse_strata_render_routing PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    if(TARGET aiverse_editor_core)
        target_link_libraries(aiverse_editor_core PUBLIC aiverse_strata_model_adapter aiverse_strata_disk)
        target_compile_definitions(aiverse_editor_core PRIVATE AIVERSE_STRATA_EDITOR_ENABLED=1)
    endif()
    # GeometryScene is still the only instance owner. This option exposes
    # opt-in CPU staging at scene load, not a second draw submission path.
    target_link_libraries(aiverse_runtime PUBLIC
        aiverse_strata_view aiverse_strata_gpu_scene
        aiverse_strata_gpu_culling aiverse_strata_render_routing
        aiverse_strata_portable)
    target_compile_definitions(aiverse_runtime PRIVATE AIVERSE_STRATA_STAGING_ENABLED=1)
    option(AIVERSE_STRATA_PREFILTER_BENCHMARK "Measure STRATA selection on a physical GPU" OFF)
    if(AIVERSE_STRATA_PREFILTER_BENCHMARK)
        # Keep this diagnostic runnable with the Android toolchain and desktop tests disabled.
        add_executable(aiverse_strata_spatial_benchmark
            tests/render/strata_spatial_benchmark.cpp
            engine/render/StrataGpuScene.cpp engine/render/StrataGpuCulling.cpp
            engine/render/GlobalGeometryPool.cpp engine/render/Geometry.cpp
            engine/render/StrataView.cpp engine/data/Json.cpp
            engine/core/Fixed.cpp engine/core/FixedMath.cpp)
        target_include_directories(aiverse_strata_spatial_benchmark PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_features(aiverse_strata_spatial_benchmark PRIVATE cxx_std_20)
        if(AIVERSE_PLATFORM STREQUAL "macos")
            enable_language(OBJCXX)
            target_sources(aiverse_strata_spatial_benchmark PRIVATE
                tests/render/strata_spatial_benchmark_metal.mm engine/gfx/metal/GfxMetal.mm)
            set_source_files_properties(tests/render/strata_spatial_benchmark_metal.mm
                PROPERTIES COMPILE_FLAGS "-fobjc-arc")
            target_link_libraries(aiverse_strata_spatial_benchmark PRIVATE Threads::Threads
                "-framework Metal" "-framework QuartzCore" "-framework Foundation")
        elseif(TARGET aiverse_gfx_vulkan)
            target_link_libraries(aiverse_strata_spatial_benchmark PRIVATE aiverse_gfx_vulkan)
            if(ANDROID)
                target_link_libraries(aiverse_strata_spatial_benchmark PRIVATE android log)
            endif()
        else()
            message(FATAL_ERROR "The STRATA prefilter benchmark requires macOS Metal or Vulkan")
        endif()
        if(AIVERSE_BUILD_TESTS AND NOT CMAKE_CROSSCOMPILING)
            add_test(NAME strata_spatial_benchmark COMMAND aiverse_strata_spatial_benchmark)
            set_tests_properties(strata_spatial_benchmark PROPERTIES
                LABELS "STRATA;SPATIUM;GPU" TIMEOUT 300 RUN_SERIAL TRUE)
        endif()
    endif()
    if(AIVERSE_BUILD_TESTS)
        add_executable(aiverse_strata_builder_tests tests/render/strata_builder.cpp)
        target_link_libraries(aiverse_strata_builder_tests PRIVATE aiverse_strata_builder)
        add_test(NAME strata_builder COMMAND aiverse_strata_builder_tests)
        add_executable(aiverse_strata_seams_tests tests/render/strata_seams.cpp)
        target_link_libraries(aiverse_strata_seams_tests PRIVATE
            aiverse_strata_builder)
        add_test(NAME strata_seams COMMAND aiverse_strata_seams_tests)
        add_executable(aiverse_strata_model_adapter_tests tests/render/strata_model_adapter.cpp)
        target_link_libraries(aiverse_strata_model_adapter_tests PRIVATE
            aiverse_strata_model_adapter aiverse_zstd_dec)
        add_test(NAME strata_model_adapter COMMAND aiverse_strata_model_adapter_tests)
        add_executable(aiverse_strata_cooked_tests tests/render/strata_cooked.cpp)
        target_link_libraries(aiverse_strata_cooked_tests PRIVATE
            aiverse_strata_model_adapter aiverse_zstd_dec)
        add_test(NAME strata_cooked COMMAND aiverse_strata_cooked_tests)
        # Manual load-time benchmark on a real asset (no CTest: needs an external model).
        add_executable(aiverse_strata_stage_bench tests/render/strata_stage_bench.cpp)
        target_link_libraries(aiverse_strata_stage_bench PRIVATE
            aiverse_strata_model_adapter aiverse_zstd_dec)
        add_executable(aiverse_strata_stage_probe tools/strata/stage_probe.cpp)
        target_link_libraries(aiverse_strata_stage_probe PRIVATE
            aiverse_strata_model_adapter aiverse_zstd_dec)
        # Cook: writes cooked STRATA hierarchies + index-page archives for a scene.
        add_executable(aiverse_strata_cook tools/strata/cook.cpp)
        target_link_libraries(aiverse_strata_cook PRIVATE
            aiverse_strata_disk aiverse_strata_model_adapter aiverse_zstd_dec)
        add_executable(aiverse_strata_source_seams_tests
            tests/render/strata_source_seams.cpp)
        target_link_libraries(aiverse_strata_source_seams_tests PRIVATE
            aiverse_strata_model_adapter aiverse_zstd_dec)
        add_test(NAME strata_source_seams
            COMMAND aiverse_strata_source_seams_tests)
        add_executable(aiverse_strata_view_tests tests/render/strata_view.cpp)
        target_link_libraries(aiverse_strata_view_tests PRIVATE aiverse_strata_view aiverse_zstd_dec)
        add_test(NAME strata_view COMMAND aiverse_strata_view_tests)
        # Stage18.4: opt-in CPU-only deterministic trace; not GPU timing/FPS.
        add_executable(aiverse_strata_lod_benchmark
            tests/render/strata_lod_benchmark.cpp)
        target_include_directories(aiverse_strata_lod_benchmark PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR})
        add_test(NAME strata_lod_benchmark COMMAND aiverse_strata_lod_benchmark)
        add_executable(aiverse_strata_gpu_scene_tests tests/render/strata_gpu_scene.cpp)
        target_link_libraries(aiverse_strata_gpu_scene_tests PRIVATE
            aiverse_strata_gpu_scene aiverse_zstd_dec)
        add_test(NAME strata_gpu_scene COMMAND aiverse_strata_gpu_scene_tests)
        add_executable(aiverse_strata_gpu_culling_tests tests/render/strata_gpu_culling.cpp)
        target_link_libraries(aiverse_strata_gpu_culling_tests PRIVATE
            aiverse_strata_gpu_culling aiverse_zstd_dec)
        add_test(NAME strata_gpu_culling COMMAND aiverse_strata_gpu_culling_tests)
        if(AIVERSE_VULKAN AND NOT EMSCRIPTEN)
            add_executable(aiverse_strata_vulkan_kernel_tests
                tests/render/strata_vulkan_kernel.cpp)
            target_link_libraries(aiverse_strata_vulkan_kernel_tests PRIVATE
                aiverse_strata_render_routing aiverse_strata_gpu_culling aiverse_gfx_vulkan aiverse_zstd_dec)
            add_test(NAME strata_vulkan_compile
                COMMAND aiverse_strata_vulkan_kernel_tests --compile-only)
            add_test(NAME strata_vulkan_kernel
                COMMAND aiverse_strata_vulkan_kernel_tests)
            set_tests_properties(strata_vulkan_kernel PROPERTIES SKIP_RETURN_CODE 77)
            option(AIVERSE_SPATIUM_VULKAN_OWNER_TESTS "Require native Vulkan SPATIUM owner acceptance" OFF)
            if(AIVERSE_SPATIUM_VULKAN_OWNER_TESTS)
                add_test(NAME strata_vulkan_spatium_owner
                    COMMAND aiverse_strata_vulkan_kernel_tests --require-spatium)
                set_tests_properties(strata_vulkan_spatium_owner PROPERTIES
                    LABELS "STRATA;SPATIUM;GPU;Vulkan" TIMEOUT 180 RUN_SERIAL TRUE)
            endif()
            option(AIVERSE_SPATIUM_VULKAN_CALIBRATION_TESTS "Require physical Vulkan complete-batch calibration acceptance" OFF)
            if(AIVERSE_SPATIUM_VULKAN_CALIBRATION_TESTS)
                add_test(NAME strata_vulkan_spatium_calibration
                    COMMAND aiverse_strata_vulkan_kernel_tests --require-spatium-calibration)
                set_tests_properties(strata_vulkan_spatium_calibration PROPERTIES
                    LABELS "STRATA;SPATIUM;GPU;Vulkan;Performance" TIMEOUT 300 RUN_SERIAL TRUE)
            endif()
        endif()
        add_executable(aiverse_strata_render_routing_tests
            tests/render/strata_render_routing.cpp)
        target_link_libraries(aiverse_strata_render_routing_tests PRIVATE
            aiverse_strata_render_routing aiverse_zstd_dec)
        add_test(NAME strata_render_routing COMMAND aiverse_strata_render_routing_tests)
        add_executable(aiverse_strata_portable_tests tests/render/strata_portable.cpp)
        target_link_libraries(aiverse_strata_portable_tests PRIVATE
            aiverse_strata_portable aiverse_zstd_dec)
        add_test(NAME strata_portable COMMAND aiverse_strata_portable_tests)
        add_executable(aiverse_strata_debug_view_tests
            tests/render/strata_debug_view.cpp)
        target_link_libraries(aiverse_strata_debug_view_tests PRIVATE
            aiverse_strata_portable aiverse_zstd_dec)
        add_test(NAME strata_debug_view COMMAND aiverse_strata_debug_view_tests)
        add_executable(aiverse_strata_index_residency_tests
            tests/render/strata_index_residency.cpp)
        target_link_libraries(aiverse_strata_index_residency_tests PRIVATE
            aiverse_strata_portable aiverse_zstd_dec)
        add_test(NAME strata_index_residency COMMAND aiverse_strata_index_residency_tests)
        add_executable(aiverse_strata_index_pages_tests
            tests/render/strata_index_pages.cpp)
        target_link_libraries(aiverse_strata_index_pages_tests PRIVATE
            aiverse_strata_portable aiverse_zstd_dec)
        add_test(NAME strata_index_pages COMMAND aiverse_strata_index_pages_tests)
        if(NOT EMSCRIPTEN)
            add_executable(aiverse_strata_disk_pages_tests
                tests/render/strata_disk_pages.cpp)
            target_link_libraries(aiverse_strata_disk_pages_tests PRIVATE
                aiverse_strata_portable aiverse_zstd_dec)
            add_test(NAME strata_disk_pages COMMAND aiverse_strata_disk_pages_tests)
            add_executable(aiverse_strata_streaming_coordinator_tests
                tests/render/strata_streaming_coordinator.cpp)
            target_link_libraries(aiverse_strata_streaming_coordinator_tests PRIVATE
                aiverse_strata_disk aiverse_zstd_dec)
            add_test(NAME strata_streaming_coordinator
                COMMAND aiverse_strata_streaming_coordinator_tests)
        endif()
    endif()
    # The GPU parity runner opens a real macOS CAMetalLayer and compiles MSL at
    # runtime. Keep it manual/opt-in: focused CPU/mocked CTests have no window.
    option(AIVERSE_STRATA_METAL_GPU_TESTS "Build actual Strata Metal GPU parity runner" OFF)
    if(AIVERSE_STRATA_METAL_GPU_TESTS AND AIVERSE_PLATFORM STREQUAL "macos")
        add_executable(aiverse_strata_metal_mesh_pages tests/render/strata_metal_mesh_pages.mm engine/gfx/metal/GfxMetal.mm)
        target_compile_options(aiverse_strata_metal_mesh_pages PRIVATE -fobjc-arc)
        target_link_libraries(aiverse_strata_metal_mesh_pages PRIVATE aiverse_strata_portable aiverse_zstd_dec
            Threads::Threads "-framework Metal" "-framework QuartzCore" "-framework Foundation")
        add_test(NAME strata_metal_mesh_pages COMMAND aiverse_strata_metal_mesh_pages)
        set_tests_properties(strata_metal_mesh_pages PROPERTIES LABELS "METAL;GPU;STRATA" TIMEOUT 60)
        add_executable(aiverse_metal_lod_fade tests/render/metal_lod_fade.mm)
        target_include_directories(aiverse_metal_lod_fade PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_options(aiverse_metal_lod_fade PRIVATE -fobjc-arc)
        target_link_libraries(aiverse_metal_lod_fade PRIVATE "-framework Metal" "-framework Foundation")
        add_test(NAME metal_lod_fade COMMAND aiverse_metal_lod_fade)
        add_executable(aiverse_metal_two_pass_hiz tests/render/metal_two_pass_hiz.mm engine/gfx/metal/GfxMetal.mm)
        target_include_directories(aiverse_metal_two_pass_hiz PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        set_source_files_properties(tests/render/metal_two_pass_hiz.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
        target_link_libraries(aiverse_metal_two_pass_hiz PRIVATE Threads::Threads
            "-framework Metal" "-framework QuartzCore" "-framework Foundation")
        add_test(NAME strata_metal_two_pass_hiz COMMAND aiverse_metal_two_pass_hiz)
        set_tests_properties(strata_metal_two_pass_hiz PROPERTIES LABELS "METAL;GPU;STRATA" TIMEOUT 60)
        add_executable(aiverse_strata_metal_parity
            tests/render/strata_metal_parity.cpp
            $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_strata_metal_parity PRIVATE
            aiverse_runtime aiverse_strata_render_routing aiverse_strata_gpu_culling aiverse_strata_gpu_scene)
        add_test(NAME strata_metal_spatium_parity COMMAND aiverse_strata_metal_parity)
        set_tests_properties(strata_metal_spatium_parity PROPERTIES
            LABELS "STRATA;SPATIUM;GPU;METAL" TIMEOUT 180 RUN_SERIAL TRUE)
        option(AIVERSE_SPATIUM_METAL_ICB_PROBE_TESTS "Require native Metal SPATIUM ICB raster probe" OFF)
        if(AIVERSE_SPATIUM_METAL_ICB_PROBE_TESTS)
            add_test(NAME strata_metal_spatium_icb_probe COMMAND aiverse_strata_metal_parity)
            set_tests_properties(strata_metal_spatium_icb_probe PROPERTIES
                ENVIRONMENT "AIVERSE_SPATIUM_METAL_ICB_PROBE=1;AIVERSE_EXPERIMENTAL_METAL_ICB=1;AIVERSE_GPU_ENCODED_ICB=1"
                LABELS "STRATA;SPATIUM;GPU;METAL;ICB" TIMEOUT 240 RUN_SERIAL TRUE)
        endif()
        # Stage 17.4: opt-in native Metal GPU per-node temporal mask parity.
        # Three consecutive frames, asynchronously checked against CPU LOD.
        add_executable(aiverse_strata_metal_temporal
            tests/render/strata_metal_temporal.cpp
            $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_strata_metal_temporal PRIVATE
            aiverse_runtime aiverse_strata_gpu_culling aiverse_strata_gpu_scene)
        # Stage 11: separate real Metal raster A/B; shares original source
        # VB/IB and Strata pooled index sidecar, no production draw switch.
        add_executable(aiverse_strata_metal_raster_parity
            tests/render/strata_metal_raster_parity.cpp
            $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_strata_metal_raster_parity PRIVATE
            aiverse_runtime aiverse_strata_render_routing
            aiverse_strata_gpu_scene aiverse_strata_gpu_culling)
        option(AIVERSE_SPATIUM_METAL_PBR_PROBE_TESTS "Require native Renderer3D Metal SPATIUM PBR ICB parity" OFF)
        if(AIVERSE_SPATIUM_METAL_PBR_PROBE_TESTS)
            add_test(NAME strata_metal_spatium_pbr_probe COMMAND aiverse_strata_metal_raster_parity)
            set_tests_properties(strata_metal_spatium_pbr_probe PROPERTIES
                ENVIRONMENT "AIVERSE_SPATIUM_METAL_PBR_PROBE=1;AIVERSE_EXPERIMENTAL_METAL_ICB=1;AIVERSE_GPU_ENCODED_ICB=1"
                LABELS "STRATA;SPATIUM;GPU;METAL;ICB;PBR" TIMEOUT 240 RUN_SERIAL TRUE)
            add_test(NAME strata_metal_spatium_pbr_multi COMMAND aiverse_strata_metal_raster_parity)
            set_tests_properties(strata_metal_spatium_pbr_multi PROPERTIES
                ENVIRONMENT "AIVERSE_SPATIUM_METAL_PBR_PROBE=1;AIVERSE_SPATIUM_METAL_PBR_MULTI=1;AIVERSE_EXPERIMENTAL_METAL_ICB=1;AIVERSE_GPU_ENCODED_ICB=1;AIVERSE_STRATA_RASTER_CAPTURE_PREFIX=strata-raster-multi"
                LABELS "STRATA;SPATIUM;GPU;METAL;ICB;PBR" TIMEOUT 240 RUN_SERIAL TRUE)
            add_test(NAME strata_metal_spatium_pbr_batched COMMAND aiverse_strata_metal_raster_parity)
            set_tests_properties(strata_metal_spatium_pbr_batched PROPERTIES
                ENVIRONMENT "AIVERSE_SPATIUM_METAL_PBR_PROBE=1;AIVERSE_SPATIUM_METAL_PBR_BATCHED=1;AIVERSE_EXPERIMENTAL_METAL_ICB=1;AIVERSE_GPU_ENCODED_ICB=1;AIVERSE_STRATA_RASTER_CAPTURE_PREFIX=strata-raster-batched"
                LABELS "STRATA;SPATIUM;GPU;METAL;ICB;PBR" TIMEOUT 240 RUN_SERIAL TRUE)
            add_test(NAME strata_metal_spatium_pbr_mixed_generic COMMAND aiverse_strata_metal_raster_parity)
            set_tests_properties(strata_metal_spatium_pbr_mixed_generic PROPERTIES
                ENVIRONMENT "AIVERSE_SPATIUM_METAL_PBR_PROBE=1;AIVERSE_SPATIUM_METAL_PBR_BATCHED=1;AIVERSE_SPATIUM_METAL_MIXED_GENERIC=1;AIVERSE_EXPERIMENTAL_METAL_ICB=1;AIVERSE_GPU_ENCODED_ICB=1;AIVERSE_GPU_AUTHORED_DRAWS=1;AIVERSE_GPU_ICB_RIGID=0;AIVERSE_GPU_ICB_LOD=off;AIVERSE_GPU_TWO_PASS_HIZ=off;AIVERSE_GPU_ICB_MIN_COMMANDS=2;AIVERSE_BATCH_AUTO=0;AIVERSE_GPU_ICB_ADAPTIVE=0;AIVERSE_ADAPTIVE_DRAW_GROUPS=0;AIVERSE_STRATA_RASTER_CAPTURE_PREFIX=strata-raster-mixed-generic"
                LABELS "STRATA;SPATIUM;GPU;METAL;ICB;PBR" TIMEOUT 240 RUN_SERIAL TRUE)
            option(AIVERSE_SPATIUM_METAL_PBR_COST_TESTS "Collect paired native Metal whole-frame timing after strict PBR parity" OFF)
            if(AIVERSE_SPATIUM_METAL_PBR_COST_TESTS)
                add_test(NAME strata_metal_spatium_pbr_cost COMMAND aiverse_strata_metal_raster_parity)
                set_tests_properties(strata_metal_spatium_pbr_cost PROPERTIES
                    ENVIRONMENT "AIVERSE_SPATIUM_METAL_PBR_PROBE=1;AIVERSE_SPATIUM_METAL_PBR_BATCHED=1;AIVERSE_SPATIUM_METAL_PBR_COST=1;AIVERSE_EXPERIMENTAL_METAL_ICB=1;AIVERSE_GPU_ENCODED_ICB=1;AIVERSE_STRATA_RASTER_CAPTURE_PREFIX=strata-raster-cost"
                    LABELS "STRATA;SPATIUM;GPU;METAL;ICB;PBR;PERF" TIMEOUT 240 RUN_SERIAL TRUE)
            endif()
        endif()
        # Stage 12: actual Renderer3D 2-view pixel and shadow Depth32Float
        # parity, using the SAME GlobalGeometryPool and no extra draw owner.
        add_executable(aiverse_strata_metal_depth_multiview_parity
            tests/render/strata_metal_depth_multiview_parity.cpp
            $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_strata_metal_depth_multiview_parity PRIVATE
            aiverse_runtime aiverse_strata_render_routing
            aiverse_strata_gpu_scene)
        # Stage 13: actual Metal planar-reflection RTT + textured material
        # and UV-boundary parity, still no production Strata raster route.
        add_executable(aiverse_strata_metal_reflection_material_parity
            tests/render/strata_metal_reflection_material_parity.cpp
            $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_strata_metal_reflection_material_parity PRIVATE
            aiverse_runtime aiverse_strata_render_routing
            aiverse_strata_gpu_scene)
        # Stage 14: new portable CPU-selected LOD path, selected clusters
        # through the SAME production Renderer3D on actual Metal hardware.
        # Vulkan/GLES3 compile contract is in strata_portable_tests.
        add_executable(aiverse_strata_metal_portable_parity
            tests/render/strata_metal_portable_parity.cpp
            $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_strata_metal_portable_parity PRIVATE
            aiverse_runtime aiverse_strata_portable)
    endif()
endif()
if(AIVERSE_RUNTIME_AUTOLOD)
    target_sources(aiverse_models PRIVATE engine/render/AutoLodRuntime.cpp)
    target_link_libraries(aiverse_models PUBLIC aiverse_meshoptimizer_lod)
    target_compile_definitions(aiverse_models PRIVATE AIVERSE_RUNTIME_AUTOLOD=1)
    if(AIVERSE_BUILD_TESTS)
        add_executable(aiverse_auto_lod_tests tests/render/auto_lod_runtime.cpp)
        target_link_libraries(aiverse_auto_lod_tests PRIVATE aiverse_models aiverse_zstd_dec)
        add_test(NAME auto_lod_runtime COMMAND aiverse_auto_lod_tests)
    endif()
endif()

if(AIVERSE_BUILD_AUTOLOD AND AIVERSE_DESKTOP)
    add_executable(aiverse_model_lod_transition_test tests/render/ModelLodTransition.cpp)
    target_include_directories(aiverse_model_lod_transition_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    aiverse_keep_test_asserts(aiverse_model_lod_transition_test)
    add_test(NAME model_lod_transition COMMAND aiverse_model_lod_transition_test)
    add_executable(aiverse_model_visibility_test tests/render/ModelVisibility.cpp)
    target_include_directories(aiverse_model_visibility_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    aiverse_keep_test_asserts(aiverse_model_visibility_test)
    add_executable(aiverse_lod_simplify tools/models/lod_simplify.cpp)
    target_link_libraries(aiverse_lod_simplify PRIVATE aiverse_meshoptimizer_lod)
endif()

option(AIVERSE_BUILD_RENDERBENCH "Build the Sponza rendering benchmark" OFF)
if(AIVERSE_BUILD_RENDERBENCH AND AIVERSE_DESKTOP)
    add_executable(aiverse_static_light_grid_test tests/render/StaticLightGrid.cpp)
    target_include_directories(aiverse_static_light_grid_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    aiverse_keep_test_asserts(aiverse_static_light_grid_test)
    add_test(NAME static_light_grid COMMAND aiverse_static_light_grid_test)
    add_executable(aiverse_interior_volumes_test tests/render/InteriorVolumes.cpp)   # occluded hemisphere ambient
    target_include_directories(aiverse_interior_volumes_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_interior_volumes_test PRIVATE aiverse_engine)
    aiverse_keep_test_asserts(aiverse_interior_volumes_test)
    add_test(NAME interior_volumes COMMAND aiverse_interior_volumes_test)
    add_executable(aiverse_walk_controls_test tests/render/WalkControls.cpp)   # renderbench --walk time of day + light switches
    target_include_directories(aiverse_walk_controls_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_walk_controls_test PRIVATE aiverse_engine aiverse_models)   # WalkSwitchBindings: render::Model
    aiverse_keep_test_asserts(aiverse_walk_controls_test)
    add_test(NAME walk_controls COMMAND aiverse_walk_controls_test)
    add_executable(aiverse_walk_start_test tests/render/WalkStart.cpp)
    target_include_directories(aiverse_walk_start_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    aiverse_keep_test_asserts(aiverse_walk_start_test)
    add_test(NAME walk_start COMMAND aiverse_walk_start_test)
    add_executable(aiverse_walk_body_cam_test tests/render/WalkBodyCam.cpp)
    target_include_directories(aiverse_walk_body_cam_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_walk_body_cam_test PRIVATE aiverse_engine)
    aiverse_keep_test_asserts(aiverse_walk_body_cam_test)
    add_test(NAME walk_body_cam COMMAND aiverse_walk_body_cam_test)
    add_executable(aiverse_geometry_inputs_test tests/render/GeometryInputs.cpp)
    target_include_directories(aiverse_geometry_inputs_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_geometry_inputs_test PRIVATE aiverse_engine)
    aiverse_keep_test_asserts(aiverse_geometry_inputs_test)
    add_test(NAME geometry_inputs COMMAND aiverse_geometry_inputs_test)
    add_executable(aiverse_walk_stats_test tests/render/WalkStats.cpp)
    target_include_directories(aiverse_walk_stats_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    aiverse_keep_test_asserts(aiverse_walk_stats_test)
    add_test(NAME walk_stats COMMAND aiverse_walk_stats_test)
    add_executable(aiverse_model_texture_budget_test tests/render/ModelTextureBudget.cpp)
    target_include_directories(aiverse_model_texture_budget_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_model_texture_budget_test PRIVATE aiverse_engine)
    aiverse_keep_test_asserts(aiverse_model_texture_budget_test)
    add_test(NAME model_texture_budget COMMAND aiverse_model_texture_budget_test)
    add_executable(aiverse_camera_tour_test tests/render/CameraTour.cpp)
    target_link_libraries(aiverse_camera_tour_test PRIVATE aiverse_engine)
    aiverse_keep_test_asserts(aiverse_camera_tour_test)
    add_test(NAME camera_tour COMMAND aiverse_camera_tour_test ${CMAKE_CURRENT_SOURCE_DIR}/tools/renderbench/sponza-tour-draft.json)
    add_executable(aiverse_reinstance tools/renderbench/reinstance.cpp)
    target_link_libraries(aiverse_reinstance PRIVATE aiverse_engine)
    add_executable(aiverse_probe_visibility tools/renderbench/probe_visibility.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_link_libraries(aiverse_probe_visibility PRIVATE aiverse_runtime)
endif()

if(AIVERSE_BUILD_RENDERBENCH AND (AIVERSE_DESKTOP OR IOS OR EMSCRIPTEN))
    execute_process(COMMAND git describe --always --dirty WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} OUTPUT_VARIABLE BENCH_REV OUTPUT_STRIP_TRAILING_WHITESPACE)
    add_executable(aiverse_renderbench apps/renderbench/main.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_link_libraries(aiverse_renderbench PRIVATE aiverse_runtime aiverse_splash)   # --walk loading screen (BenchSplash.h)
    # Web mounts engine assets in the virtual filesystem.
    set(_bench_assets "${AIVERSE_ENGINE_ASSETS}")
    if(EMSCRIPTEN)
        set(_bench_assets "/content/engine")
    endif()
    target_compile_definitions(aiverse_renderbench PRIVATE AIVERSE_BENCH_REVISION="${BENCH_REV}" AIVERSE_BENCH_BUILD="${CMAKE_BUILD_TYPE}"
        AIVERSE_BENCH_ENGINE_ASSETS="${_bench_assets}")   # --walk control bar: engine UI font
    if(TARGET aiverse_physics)   # --walk: engine kinematic character over the scene geometry
        target_link_libraries(aiverse_renderbench PRIVATE AIVERSE::physics)
        target_compile_definitions(aiverse_renderbench PRIVATE AIVERSE_BENCH_WALK=1)
        # Hall 6 shooting range (apps/renderbench/WalkRange.h): shared reactive targets, SpectraFX, audio.
        if(TARGET aiverse_fx AND TARGET aiverse_audio AND TARGET aiverse_world)
            target_link_libraries(aiverse_renderbench PRIVATE aiverse_fx aiverse_audio aiverse_world AIVERSE::lib_ecs_reactive_targets)
            target_compile_definitions(aiverse_renderbench PRIVATE AIVERSE_BENCH_RANGE=1)
        endif()
        if(TARGET aiverse_world)   # recipe "terra": TerraWeave forest + Horizon around the scene (BenchTerra.h)
            target_link_libraries(aiverse_renderbench PRIVATE aiverse_world)
            target_compile_definitions(aiverse_renderbench PRIVATE AIVERSE_BENCH_TERRA=1)
        endif()
    endif()
    if(TARGET aiverse_vivid_human)   # recipe "vivid": VIVID digital humans (apps/renderbench/VividHumans.h)
        target_link_libraries(aiverse_renderbench PRIVATE aiverse_vivid_human aiverse_vivid_render)
        target_link_libraries(aiverse_renderbench PRIVATE aiverse_speech)
        target_compile_definitions(aiverse_renderbench PRIVATE AIVERSE_BENCH_VIVID=1)
    endif()
    if(EMSCRIPTEN)
        if(NOT AIVERSE_ENABLE_PHYSICS OR NOT EXISTS "${AIVERSE_CONTENT_DIR}/scene.json")
            message(FATAL_ERROR "The web museum requires physics and a portable museum scene")
        endif()
        target_link_options(aiverse_renderbench PRIVATE "-sPTHREAD_POOL_SIZE=12" "-sSTACK_SIZE=4MB"
            "-sINITIAL_MEMORY=256MB" "-sMAXIMUM_MEMORY=4GB")
        aiverse_package_app(aiverse_renderbench)
    endif()
    if(IOS)
        if(NOT AIVERSE_ENABLE_PHYSICS OR NOT EXISTS "${AIVERSE_CONTENT_DIR}/scene.json")
            message(FATAL_ERROR "iOS museum requires physics and a generated museum scene in AIVERSE_CONTENT_DIR")
        endif()
        target_sources(aiverse_renderbench PRIVATE apps/renderbench/MuseumIOS.mm)
        target_link_libraries(aiverse_renderbench PRIVATE aiverse_game_view)
        target_compile_definitions(aiverse_renderbench PRIVATE AIVERSE_MUSEUM_IOS=1)
        aiverse_package_app(aiverse_renderbench)
    endif()
    if(AIVERSE_PLATFORM STREQUAL "macos")
        add_executable(aiverse_renderbench_gl apps/renderbench/gl_mac.mm engine/gfx/gl/GfxGL.cpp $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_renderbench_gl PRIVATE aiverse_runtime "-framework OpenGL")
        target_compile_definitions(aiverse_renderbench_gl PRIVATE AIVERSE_BENCH_REVISION="${BENCH_REV}" AIVERSE_BENCH_BUILD="${CMAKE_BUILD_TYPE}")
        set_source_files_properties(apps/renderbench/gl_mac.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc -Wno-deprecated-declarations")
    endif()
endif()

if(TARGET aiverse_geometry_bench AND TARGET aiverse_meshoptimizer_lod)
    target_link_libraries(aiverse_geometry_bench PRIVATE aiverse_meshoptimizer_lod)
    target_compile_definitions(aiverse_geometry_bench PRIVATE AIVERSE_BENCH_AUTOLOD=1)
endif()

if(AIVERSE_BUILD_TESTS AND AIVERSE_DESKTOP AND TARGET aiverse_modeling)
    add_executable(aiverse_instance_preview tests/geometry/instance_preview.cpp)
    target_link_libraries(aiverse_instance_preview PRIVATE aiverse_runtime aiverse_modeling)
endif()

# Compute profiler and CPU/GPU policy (engine/compute): catalog, capture window, scope attribution, load-adaptive choice.
if(AIVERSE_BUILD_TESTS AND AIVERSE_DESKTOP)
    add_executable(aiverse_compute_profile_test tests/compute/compute_profile_test.cpp)
    target_include_directories(aiverse_compute_profile_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_compute_profile_test PRIVATE cxx_std_20)
    target_link_libraries(aiverse_compute_profile_test PRIVATE Threads::Threads)
    add_test(NAME compute_profile COMMAND aiverse_compute_profile_test)
    add_executable(aiverse_compute_policy_test tests/compute/compute_policy_test.cpp)
    target_include_directories(aiverse_compute_policy_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_compute_policy_test PRIVATE cxx_std_20)
    target_link_libraries(aiverse_compute_policy_test PRIVATE Threads::Threads)
    add_test(NAME compute_policy COMMAND aiverse_compute_policy_test)
    # REEL video core (docs/video.md) and the ffmpeg cross-check (skipped when ffmpeg is not installed).
    add_executable(aiverse_video_core_test tests/video/video_core_test.cpp)
    target_link_libraries(aiverse_video_core_test PRIVATE aiverse_video)
    add_test(NAME video_core COMMAND aiverse_video_core_test)
    set_tests_properties(video_core PROPERTIES LABELS "VIDEO" TIMEOUT 300)   # Debug under Rosetta is ~30x slower
    add_executable(aiverse_video_codec_config_test tests/video/video_codec_config_test.cpp)
    target_link_libraries(aiverse_video_codec_config_test PRIVATE aiverse_video)
    add_test(NAME video_codec_config COMMAND aiverse_video_codec_config_test)
    set_tests_properties(video_codec_config PROPERTIES LABELS "VIDEO" TIMEOUT 120)
    if(Python3_EXECUTABLE)
        # H.264/HEVC parameter sets, keyframes and Annex B output against ffprobe/ffmpeg (skipped without ffmpeg).
        add_test(NAME video_codec_interop COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/video/video_codec_interop.py $<TARGET_FILE:aiverse_video_codec_config_test>)
        set_tests_properties(video_codec_interop PROPERTIES LABELS "VIDEO" TIMEOUT 300 SKIP_RETURN_CODE 77)
    endif()
    add_executable(aiverse_video_clip_test tests/video/video_clip_test.cpp)
    target_link_libraries(aiverse_video_clip_test PRIVATE aiverse_video_runtime)
    add_test(NAME video_clip COMMAND aiverse_video_clip_test)
    set_tests_properties(video_clip PROPERTIES LABELS "VIDEO" TIMEOUT 300)
    add_executable(aiverse_video_camera_test tests/video/video_camera_test.cpp)
    target_link_libraries(aiverse_video_camera_test PRIVATE aiverse_video)
    add_test(NAME video_camera COMMAND aiverse_video_camera_test)
    if(APPLE AND NOT IOS)   # a command-line tool gets its Info.plist embedded: camera prompt, Continuity Camera devices
        target_link_options(aiverse_video_camera_test PRIVATE
            "LINKER:-sectcreate,__TEXT,__info_plist,${CMAKE_CURRENT_SOURCE_DIR}/tests/video/camera_test_Info.plist")
    endif()
    set_tests_properties(video_camera PROPERTIES LABELS "VIDEO" TIMEOUT 120)
    add_executable(aiverse_video_player_test tests/video/video_player_test.cpp)
    target_link_libraries(aiverse_video_player_test PRIVATE aiverse_video_runtime)
    add_test(NAME video_player COMMAND aiverse_video_player_test WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(video_player PROPERTIES LABELS "VIDEO" TIMEOUT 120)
    if(Python3_EXECUTABLE AND TARGET aiversemcp)
        add_test(NAME video_ops COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/video/video_ops.py
            $<TARGET_FILE:aiversemcp> $<TARGET_FILE:aiverse_video_core_test>)
        set_tests_properties(video_ops PROPERTIES LABELS "VIDEO;MCP" TIMEOUT 180)
        # clip_record runs the real game client next to aiversemcp: skipped without it or without a display
        add_test(NAME video_clip_ops COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/video/video_clip_ops.py
            $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
        set_tests_properties(video_clip_ops PROPERTIES LABELS "VIDEO;MCP" TIMEOUT 600 SKIP_RETURN_CODE 77)
    endif()
    if(Python3_EXECUTABLE AND TARGET aiversemcp)   # splat_* ops (docs/splats.md G5)
        add_test(NAME splat_ops COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/render/splat_ops.py
            $<TARGET_FILE:aiversemcp>)
        set_tests_properties(splat_ops PROPERTIES LABELS "SPLAT;MCP" TIMEOUT 180)
    endif()
    if(Python3_EXECUTABLE)
        add_test(NAME video_ffmpeg_interop COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/video/video_ffmpeg_interop.py $<TARGET_FILE:aiverse_video_core_test>)
        set_tests_properties(video_ffmpeg_interop PROPERTIES LABELS "VIDEO" TIMEOUT 300 SKIP_RETURN_CODE 77)
    endif()
    # The demo in the real game client (needs a display; skipped without DISPLAY).
    if(Python3_Interpreter_FOUND AND TARGET aiverse_client AND AIVERSE_PLATFORM STREQUAL "linux")
        add_test(NAME video_demo_frames COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/video/video_demo_frames.py
            $<TARGET_FILE:aiverse_client>)
        set_tests_properties(video_demo_frames PROPERTIES LABELS "VIDEO" TIMEOUT 1800 SKIP_RETURN_CODE 77 RUN_SERIAL TRUE)
    endif()
endif()

# Skill metadata is checked alongside native integration; isolation is a host-only build check.
if(AIVERSE_BUILD_TESTS AND Python3_Interpreter_FOUND)
    add_test(NAME skill_catalog COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/skills/catalog.py check)
    add_test(NAME skill_routing COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/skills/catalog_test.py)
    add_test(NAME skill_audit COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/skills/audit.py --strict)
    add_test(NAME skill_audit_parser COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/skills/audit_test.py)
    add_test(NAME genre_free_engine COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/genre/check_engine_genre_free.py ${CMAKE_CURRENT_SOURCE_DIR})   # no genres or game names in the engine; debt in tools/genre/engine_genre_debt.json only shrinks
    add_test(NAME ecs_only_engine COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/ecs/check_ecs.py ${CMAKE_CURRENT_SOURCE_DIR})   # ECS only: all findings fail
    add_test(NAME ecs_strict_gate COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/ecs/strict_gate.py)
    add_test(NAME compute_twin_catalog COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/compute/check_twin_catalog.py ${CMAKE_CURRENT_SOURCE_DIR})   # every Gpu*.h is a catalogued compute twin (engine/compute/ComputeTwinCatalog.h) or a support header with a reason
    add_test(NAME numeric_mode_debt COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/numeric/check_numeric_mode.py ${CMAKE_CURRENT_SOURCE_DIR})   # fixed point optional: uses of Fixed::raw/fromRaw/kFracBits/kOne outside engine/core only shrink (tools/numeric/numeric_mode_debt.json)
    add_test(NAME studio_template_kits COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/apps/studio-native/tests/template_kits_check.py ${CMAKE_CURRENT_SOURCE_DIR})   # genres exist only as Studio template kits
    add_test(NAME msvc_string_limits COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/msvc/check_string_limits.py ${CMAKE_CURRENT_SOURCE_DIR})   # C2026: no string literal piece over 16380 bytes
    # tools behind workflow skills (skills/ai/aiverse-bots-tune, verification/aiverse-determinism-triage, aiverse-visual-qa)
    add_test(NAME tool_bot_sweep COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/bots/test_sweep.py)
    add_test(NAME tool_playtest COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/playtest/test_playtest.py)   # agent playtest driver (docs/playtest.md)
    # This fixture starts three processes and uses a three-second hang detector.
    # Competing disk-heavy tests can starve all three before their first tick.
    set_tests_properties(tool_playtest PROPERTIES RUN_SERIAL TRUE)
    add_test(NAME tool_determinism_diff COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/determinism/test_diff.py)
    add_test(NAME tool_screenshot_compare COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/visual/test_compare.py)
    add_test(NAME tool_difficulty_curve COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tools/balance/test_curve.py)
    add_test(NAME tool_economy_model COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/balance/test_economy_model.py)
    add_test(NAME tool_store_composite COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/store/test_composite.py)
    # Terminal build monitor: warnings/errors parser, pinned diagnostic UI and logs.
    add_test(NAME tool_aiverse_progress COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_aiverse_progress.py)
    set_tests_properties(tool_aiverse_progress PROPERTIES LABELS "TOOLS")
endif()

if(AIVERSE_BUILD_TESTS AND Python3_Interpreter_FOUND AND UNIX AND NOT CMAKE_CROSSCOMPILING)
    add_test(NAME skill_library_isolation COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/skills/isolation.py)
    # Nested CMake probes require a working writable temporary volume.
    # CTest-created directories inherit the verified build filesystem.
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/aiverse-test-tmp")
    set_tests_properties(skill_library_isolation PROPERTIES
        TIMEOUT 600
        ENVIRONMENT "TMPDIR=${CMAKE_CURRENT_BINARY_DIR}/aiverse-test-tmp")
endif()

# ---------------------------------------------------------------------------
# Spine 2D skeletal animation (engine/spine). aiverse_spine is GPU-free (data, pose,
# animation state, draw lists: tests and tools link it); the RHI renderer and the client's UI views
# (apps/client/ClientSpine.cpp, <img src="#spine:NAME"/>) go into every target that hosts GameClient.
# ---------------------------------------------------------------------------
add_library(aiverse_spine STATIC engine/spine/SpineData.cpp engine/spine/SpineSkeleton.cpp)
target_include_directories(aiverse_spine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(aiverse_spine PUBLIC aiverse_engine)
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    # Portrait playback components and their free step functions (GPU-free, no template packages).
    add_executable(aiverse_spine_components_test tests/render/spine_components.cpp)
    target_include_directories(aiverse_spine_components_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_compile_definitions(aiverse_spine_components_test PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    target_link_libraries(aiverse_spine_components_test PRIVATE aiverse_spine)
    add_test(NAME spine_components COMMAND aiverse_spine_components_test)
endif()
option(AIVERSE_CLIENT_WITH_SPINE "Include Spine UI animation in packaged clients" ON)
option(AIVERSE_CLIENT_WITH_GAMEPAD "Include gamepad controls in packaged clients" ON)
foreach(t ${AIVERSE_GAME_CLIENT_TARGETS} aiverse_hosted_client)
    if(TARGET ${t})
        if(t STREQUAL "aiverse_hosted_client" OR AIVERSE_CLIENT_WITH_SPINE)
            target_sources(${t} PRIVATE engine/spine/SpineRender.cpp apps/client/ClientSpine.cpp)
            target_link_libraries(${t} PRIVATE aiverse_spine)
        else()
            target_sources(${t} PRIVATE apps/client/ClientSpineDisabled.cpp)
            target_compile_definitions(${t} PRIVATE AIVERSE_CLIENT_NO_SPINE=1)
        endif()
        target_sources(${t} PRIVATE apps/client/ClientServices.cpp apps/client/ClientGamepadKeys.cpp)   # key names: keyboard hotkeys, with or without gamepad
        if(NOT t STREQUAL "aiverse_hosted_client")
            target_sources(${t} PRIVATE apps/client/ClientGameActionsLua.cpp)
        endif()
        if(t STREQUAL "aiverse_hosted_client" OR AIVERSE_CLIENT_WITH_GAMEPAD)
            target_sources(${t} PRIVATE apps/client/ClientGamepad.cpp apps/client/ClientGamepadHost.cpp)
        else()
            target_sources(${t} PRIVATE apps/client/ClientGamepadDisabled.cpp)
        endif()
        target_link_libraries(${t} PRIVATE aiverse_render2d)
    endif()
endforeach()
if(TARGET aiverse_tests)
    target_link_libraries(aiverse_tests PRIVATE aiverse_spine)
    target_sources(aiverse_tests PRIVATE apps/client/ClientServices.cpp)   # UI Lua services tables (plugins.on)
endif()
# Gamepads (engine/platform/Gamepad.h): common state + one backend per platform.
if(TARGET aiverse_runtime)
    target_sources(aiverse_runtime PRIVATE engine/platform/gamepad/GamepadCommon.cpp)
    if(AIVERSE_PLATFORM STREQUAL "macos" OR AIVERSE_PLATFORM STREQUAL "ios")
        target_sources(aiverse_runtime PRIVATE engine/platform/gamepad/GamepadApple.mm)
        target_link_libraries(aiverse_runtime PUBLIC "-framework GameController")
    elseif(AIVERSE_PLATFORM STREQUAL "android")
        target_sources(aiverse_runtime PRIVATE engine/platform/gamepad/GamepadAndroid.cpp)
    elseif(AIVERSE_PLATFORM STREQUAL "web")
        target_sources(aiverse_runtime PRIVATE engine/platform/gamepad/GamepadWeb.cpp)
    elseif(AIVERSE_PLATFORM STREQUAL "windows")
        target_sources(aiverse_runtime PRIVATE engine/platform/gamepad/GamepadWin.cpp)
    elseif(AIVERSE_PLATFORM STREQUAL "linux")
        target_sources(aiverse_runtime PRIVATE engine/platform/gamepad/GamepadLinux.cpp)
    else()
        target_sources(aiverse_runtime PRIVATE engine/platform/gamepad/GamepadNone.cpp)
    endif()
endif()
if(TARGET aiverse_tests)
    target_sources(aiverse_tests PRIVATE engine/platform/gamepad/GamepadCommon.cpp engine/platform/gamepad/GamepadNone.cpp apps/client/ClientGamepad.cpp apps/client/ClientGamepadKeys.cpp)
endif()
# Microphone permission for voice chat (engine/platform/Microphone.h): one backend per platform.
if(TARGET aiverse_runtime)
    if(AIVERSE_PLATFORM STREQUAL "macos" OR AIVERSE_PLATFORM STREQUAL "ios")
        target_sources(aiverse_runtime PRIVATE engine/platform/microphone/MicrophoneApple.mm)
        set_source_files_properties(engine/platform/microphone/MicrophoneApple.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
        target_link_libraries(aiverse_runtime PUBLIC "-framework AVFoundation")
    elseif(AIVERSE_PLATFORM STREQUAL "android")
        target_sources(aiverse_runtime PRIVATE engine/platform/microphone/MicrophoneAndroid.cpp)
    else()
        target_sources(aiverse_runtime PRIVATE engine/platform/microphone/MicrophoneNone.cpp)
    endif()
endif()
# Camera permission for REEL CameraCapture (engine/platform/CameraPermission.h): one backend per platform.
if(TARGET aiverse_runtime)
    if(AIVERSE_PLATFORM STREQUAL "macos" OR AIVERSE_PLATFORM STREQUAL "ios")
        target_sources(aiverse_runtime PRIVATE engine/platform/camera/CameraPermissionApple.mm)
        set_source_files_properties(engine/platform/camera/CameraPermissionApple.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    elseif(AIVERSE_PLATFORM STREQUAL "android")
        target_sources(aiverse_runtime PRIVATE engine/platform/camera/CameraPermissionAndroid.cpp)
    else()
        target_sources(aiverse_runtime PRIVATE engine/platform/camera/CameraPermissionNone.cpp)
    endif()
endif()
# Haptic feedback (engine/platform/Haptics.h): shared system + one backend per platform (presentation only).
if(TARGET aiverse_runtime)
    target_sources(aiverse_runtime PRIVATE engine/platform/haptics/HapticsCommon.cpp)
    if(AIVERSE_PLATFORM STREQUAL "macos" OR AIVERSE_PLATFORM STREQUAL "ios")
        target_sources(aiverse_runtime PRIVATE engine/platform/haptics/HapticsApple.mm)
        set_source_files_properties(engine/platform/haptics/HapticsApple.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
        target_link_libraries(aiverse_runtime PUBLIC "-framework CoreHaptics")
    elseif(AIVERSE_PLATFORM STREQUAL "android")
        target_sources(aiverse_runtime PRIVATE engine/platform/haptics/HapticsAndroid.cpp)
    elseif(AIVERSE_PLATFORM STREQUAL "web")
        target_sources(aiverse_runtime PRIVATE engine/platform/haptics/HapticsWeb.cpp)
    elseif(AIVERSE_PLATFORM STREQUAL "windows")
        target_sources(aiverse_runtime PRIVATE engine/platform/haptics/HapticsWin.cpp)
    elseif(AIVERSE_PLATFORM STREQUAL "linux")
        target_sources(aiverse_runtime PRIVATE engine/platform/haptics/HapticsLinux.cpp)
    else()
        target_sources(aiverse_runtime PRIVATE engine/platform/haptics/HapticsNone.cpp)
    endif()
endif()
# System text-to-speech for the screen reader (engine/platform/SystemSpeech.h, VOCE S5): one backend per platform.
if(TARGET aiverse_runtime)
    if(AIVERSE_PLATFORM STREQUAL "macos" OR AIVERSE_PLATFORM STREQUAL "ios")
        target_sources(aiverse_runtime PRIVATE engine/platform/speech/SystemSpeechApple.mm)
        set_source_files_properties(engine/platform/speech/SystemSpeechApple.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
        target_link_libraries(aiverse_runtime PUBLIC "-framework AVFoundation")
    elseif(AIVERSE_PLATFORM STREQUAL "web")
        target_sources(aiverse_runtime PRIVATE engine/platform/speech/SystemSpeechWeb.cpp)
    elseif(AIVERSE_PLATFORM STREQUAL "windows")
        target_sources(aiverse_runtime PRIVATE engine/platform/speech/SystemSpeechWin.cpp)
        target_link_libraries(aiverse_runtime PUBLIC ole32)
    elseif(AIVERSE_PLATFORM STREQUAL "linux")
        target_sources(aiverse_runtime PRIVATE engine/platform/speech/SystemSpeechLinux.cpp)
    elseif(AIVERSE_PLATFORM STREQUAL "android")
        # engine/platform/android/PlatformAndroid.cpp implements it over AiverseActivity / SystemSpeech.java
    else()
        target_sources(aiverse_runtime PRIVATE engine/platform/speech/SystemSpeechNone.cpp)
    endif()
endif()
if(AIVERSE_BUILD_TESTS)   # envelopes, rules, mixer, fake-backend device system, event sources
    add_executable(aiverse_haptics_tests tests/haptics_tests.cpp engine/platform/haptics/HapticsCommon.cpp engine/platform/haptics/HapticsNone.cpp)
    target_link_libraries(aiverse_haptics_tests PRIVATE aiverse_engine)
    add_test(NAME haptics COMMAND aiverse_haptics_tests)
endif()
if(AIVERSE_BUILD_TESTS AND Python3_Interpreter_FOUND)   # UI.Windows audio bank importer (synthetic data, no game files)
    add_test(NAME uiwindows_audio_importer COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/importers/fmod/test_import_audio.py)
endif()
# The project's native modules (<content>/native, engine/game/native/Build.cmake) after every engine target, so a
# module's CMake may link aiverse_net / aiverse_grpc / aiverse_plugins / server libraries and call
# aiverse_protobuf_generate (docs/native-modules.md § Engine libraries); before the Windows manifest pass below.
aiverse_native_configure()

# Exercise real HUD clicks only when this project is linked into the host.
if(TARGET aiverse_client_controls_frame AND TARGET aiverse_native_project_mechanics
        AND EXISTS "${PROJECT_SOURCE_DIR}/tests/render/mechanics520_controls_frame.cpp")
    if(APPLE AND NOT IOS AND AIVERSE_NUMERIC_MODE STREQUAL "deterministic" AND Python3_Interpreter_FOUND
            AND TARGET aiverse_server AND TARGET aiverse_client AND TARGET aiverse_battle
            AND TARGET aiverse_mechanics520_network_tests AND TARGET aiverse_online_tests)
        add_test(NAME mechanics520_recovery COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tests/online/graphical_recovery.py" "$<TARGET_FILE_DIR:aiverse_server>" --workshop)
        add_test(NAME mechanics520_recovery_loss COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tests/online/graphical_recovery.py" "$<TARGET_FILE_DIR:aiverse_server>"
            --workshop --standard --profile bad --seed 54000)
        set_tests_properties(mechanics520_recovery mechanics520_recovery_loss PROPERTIES
            TIMEOUT 240 RUN_SERIAL TRUE LABELS "NET;METAL"
            ENVIRONMENT "AIVERSE_BACKGROUND=1;AIVERSE_AUDIO=off;AIVERSE_SHADOWS=off")
    endif()
    add_executable(aiverse_mechanics520_controls_frame tests/render/mechanics520_controls_frame.cpp)
    target_link_libraries(aiverse_mechanics520_controls_frame PRIVATE
        aiverse_client_runtime aiverse_hosted_client AIVERSE::gameplay_native)
    foreach(_device IN ITEMS mouse touch)
        set(_hud_test mechanics520_hud_${_device})
        set(_hud_args "${PROJECT_SOURCE_DIR}/examples/native/mechanics520" "${PROJECT_SOURCE_DIR}/engine/assets" ${_device})
        add_test(NAME ${_hud_test} COMMAND aiverse_mechanics520_controls_frame ${_hud_args})
        add_test(NAME ${_hud_test}_ru COMMAND aiverse_mechanics520_controls_frame ${_hud_args} ru)
        set_tests_properties(${_hud_test} ${_hud_test}_ru PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE
            ENVIRONMENT "AIVERSE_BACKGROUND=1;AIVERSE_AUDIO=off;AIVERSE_SHADOWS=off")
    endforeach()
endif()

# Windows: every executable gets platform/windows/utf8.manifest (activeCodePage UTF-8). Paths in the
# engine are UTF-8 std::strings; without it the narrow CRT/STL file APIs use the legacy ANSI code page
# and a project in a folder like "Моя стратегия" cannot be opened. MSVC merges .manifest sources into
# its own manifest; MinGW links it as resource 1 of type RT_MANIFEST (24) via a generated .rc.
if(WIN32)
    set(AIVERSE_UTF8_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/platform/windows/utf8.manifest")
    if(MSVC)
        set(AIVERSE_UTF8_MANIFEST_SOURCE "${AIVERSE_UTF8_MANIFEST}")
    else()
        enable_language(RC)
        set(AIVERSE_UTF8_MANIFEST_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/aiverse_utf8_manifest.rc")
        file(CONFIGURE OUTPUT "${AIVERSE_UTF8_MANIFEST_SOURCE}" @ONLY
             CONTENT "// Generated by CMakeLists.txt: UTF-8 code page manifest\n1 24 \"@AIVERSE_UTF8_MANIFEST@\"\n")
    endif()
    function(aiverse_utf8_manifest dir)
        get_property(targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
        foreach(t IN LISTS targets)
            get_target_property(type ${t} TYPE)
            if(type STREQUAL "EXECUTABLE")
                target_sources(${t} PRIVATE "${AIVERSE_UTF8_MANIFEST_SOURCE}")
            endif()
        endforeach()
        get_property(subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
        foreach(d IN LISTS subdirs)
            aiverse_utf8_manifest("${d}")
        endforeach()
    endfunction()
    aiverse_utf8_manifest("${CMAKE_CURRENT_SOURCE_DIR}")
endif()

if(AIVERSE_BUILD_HDR_TESTS AND AIVERSE_DESKTOP)
    add_executable(aiverse_shadow_batches tests/render/shadow_batches.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_link_libraries(aiverse_shadow_batches PRIVATE aiverse_runtime)
endif()

# Local reflection probes: GPU-free box projection, selection, packing and JSON in CTest.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_reflection_probes_test tests/render/reflection_probes.cpp)
    target_include_directories(aiverse_reflection_probes_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_reflection_probes_test PRIVATE aiverse_engine)
    add_test(NAME reflection_probes_unit COMMAND aiverse_reflection_probes_test)
    set_tests_properties(reflection_probes_unit PROPERTIES LABELS "Renderer3D;Lighting" TIMEOUT 60)
endif()
# Real backend (window / Xvfb): `aiverse_reflection_probes_gpu <prefix>` bakes a probe and checks the floor pixels.
if(AIVERSE_DESKTOP AND (AIVERSE_BUILD_HDR_TESTS OR AIVERSE_BUILD_TESTS))
    add_executable(aiverse_reflection_probes_gpu tests/render/reflection_probes_gpu.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_include_directories(aiverse_reflection_probes_gpu PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_reflection_probes_gpu PRIVATE aiverse_runtime aiverse_game)
endif()

# Planar mirrors: GPU-free math/JSON in CTest; `aiverse_planar_mirror <prefix>` is the real-backend check.
if(AIVERSE_DESKTOP AND (AIVERSE_BUILD_HDR_TESTS OR AIVERSE_BUILD_TESTS))
    add_executable(aiverse_planar_mirror tests/render/planar_mirror.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_include_directories(aiverse_planar_mirror PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_planar_mirror PRIVATE aiverse_runtime aiverse_game)
    if(AIVERSE_BUILD_TESTS)
        add_test(NAME planar_mirror_unit COMMAND aiverse_planar_mirror --unit)
        set_tests_properties(planar_mirror_unit PROPERTIES LABELS "Renderer3D" TIMEOUT 60)
    endif()
endif()

# CPU material palette regression is part of ordinary desktop CTest.
# The visual A/B mode remains a separate manual GPU check.
if(AIVERSE_DESKTOP AND (AIVERSE_BUILD_HDR_TESTS OR AIVERSE_BUILD_TESTS))
    add_executable(aiverse_material_batches tests/render/material_batches.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    # NativeRegistry.cpp is injected for runtime executables; link its existing owner.
    target_link_libraries(aiverse_material_batches PRIVATE aiverse_runtime aiverse_game)
    if(AIVERSE_BUILD_TESTS)
        add_test(NAME material_batches_unit COMMAND aiverse_material_batches --unit)
        set_tests_properties(material_batches_unit PROPERTIES LABELS "Renderer3D;TEXTURE_GRAPH" TIMEOUT 60)
    endif()
endif()

# Split rules files from Python tools: rules_io (read / write back) and split_rules.
if(AIVERSE_BUILD_TESTS AND Python3_Interpreter_FOUND)
    add_test(NAME rules_files COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/rules/test_rules.py)
    add_test(NAME virtual_texture_pack
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/render/virtual_texture_pack.py)
endif()

# Opt-in real Linux EGL/GLES3 texture-array GPU acceptance. No mock driver
# and no silent SKIP: failure to create ES3 context exits nonzero.
option(AIVERSE_TEXTURE_GLES_GPU_TESTS
    "Enable native Linux EGL/GLES3 Texture2DArray GPU readback acceptance" OFF)
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "linux"
   AND AIVERSE_TEXTURE_GLES_GPU_TESTS)
    add_executable(aiverse_gles_texture_array_gpu_test
        tests/render/gles_texture_array_gpu.cpp)
    target_include_directories(aiverse_gles_texture_array_gpu_test
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_gles_texture_array_gpu_test
        PRIVATE aiverse_runtime EGL GLESv2)
    add_test(NAME gles_texture_array_gpu COMMAND aiverse_gles_texture_array_gpu_test)
    set_tests_properties(gles_texture_array_gpu PROPERTIES
        LABELS "TextureRHI;GLES;GPU" TIMEOUT 45)
endif()

# Opt-in standalone WebGL2 acceptance app using the production Device,
# VirtualTextureStreamer, canvas lifecycle and standard web shell.
# The normal web client is not modified by the test.
if(AIVERSE_PLATFORM STREQUAL "web" AND AIVERSE_WEBGL_CONTEXT_ACCEPTANCE)
    add_executable(aiverse_webgl_vt_acceptance
        tests/render/webgl2_vt_integration.cpp
        $<TARGET_OBJECTS:aiverse_runtime>)
    target_link_libraries(aiverse_webgl_vt_acceptance PRIVATE aiverse_runtime)
    target_include_directories(aiverse_webgl_vt_acceptance
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set_target_properties(aiverse_webgl_vt_acceptance
        PROPERTIES OUTPUT_NAME "webgl-vt-acceptance" SUFFIX ".html")
    target_link_options(aiverse_webgl_vt_acceptance PRIVATE
        "--shell-file=${CMAKE_CURRENT_SOURCE_DIR}/platform/web/shell.html")
endif()

# WebGPU web backend smoke app (docs/webgpu.md): production platform + Device, standard web shell.
# tools/webgpu/smoke.mjs drives it in headless Chromium on WebGPU and on the WebGL2 fallback.
if(AIVERSE_PLATFORM STREQUAL "web")   # without AIVERSE_WEBGPU it exercises the WebGL2 path only
    add_executable(aiverse_webgpu_smoke tests/webgpu/webgpu_smoke_app.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_link_libraries(aiverse_webgpu_smoke PRIVATE aiverse_runtime)
    target_include_directories(aiverse_webgpu_smoke PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set_target_properties(aiverse_webgpu_smoke PROPERTIES OUTPUT_NAME "webgpu-smoke" SUFFIX ".html")
    target_link_options(aiverse_webgpu_smoke PRIVATE "--shell-file=${CMAKE_CURRENT_SOURCE_DIR}/platform/web/shell.html")
    # WGSL pack of the smoke programs (aiverse_webgpu_smoke_corpus -> wgsl_corpus.py -> wgsl_pack.py, needs Tint
    # on the host): mounted where the backend looks for it. Without it the WebGPU case cannot draw.
    set(AIVERSE_WEBGPU_SMOKE_PACK "" CACHE FILEPATH "WebGPU smoke: WGSL pack of the smoke programs")
    if(AIVERSE_WEBGPU_SMOKE_PACK)
        target_link_options(aiverse_webgpu_smoke PRIVATE "--preload-file=${AIVERSE_WEBGPU_SMOKE_PACK}@/shaders.wgslpack")
        set_property(TARGET aiverse_webgpu_smoke APPEND PROPERTY LINK_DEPENDS "${AIVERSE_WEBGPU_SMOKE_PACK}")
    endif()
    # Compute GI in the browser (W6): Renderer3D room with the GPU GI bridge, no ASYNCIFY (game-build conditions).
    # The page fetches shaders.wgslpack next to it (graphics programs + the GI kernel; tools/webgpu/gi_web.mjs).
    if(AIVERSE_WEBGPU)
        add_executable(aiverse_webgpu_gi EXCLUDE_FROM_ALL tests/webgpu/webgpu_gi_app.cpp $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_webgpu_gi PRIVATE aiverse_runtime)
        target_include_directories(aiverse_webgpu_gi PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        set_target_properties(aiverse_webgpu_gi PROPERTIES OUTPUT_NAME "webgpu-gi" SUFFIX ".html")
        target_link_options(aiverse_webgpu_gi PRIVATE "--shell-file=${CMAKE_CURRENT_SOURCE_DIR}/platform/web/shell.html")
        # Asynchronous GPU twin of the game's ORCA (W6d): pipelined avoidance on the page's WebGPU device, no
        # ASYNCIFY; checksums against a CPU run. The page fetches shaders.wgslpack (with the SPATIUM ORCA kernel).
        add_executable(aiverse_webgpu_orca EXCLUDE_FROM_ALL tests/webgpu/webgpu_orca_app.cpp $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_webgpu_orca PRIVATE aiverse_runtime aiverse_game)
        target_include_directories(aiverse_webgpu_orca PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        set_target_properties(aiverse_webgpu_orca PROPERTIES OUTPUT_NAME "webgpu-orca" SUFFIX ".html")
        target_link_options(aiverse_webgpu_orca PRIVATE "--shell-file=${CMAKE_CURRENT_SOURCE_DIR}/platform/web/shell.html")
    endif()
    # GPU twins in the browser (W4): the native compute twin fixtures on WebGPU against their CPU references.
    # Test-only flags: -sASYNCIFY (blocking readbacks yield to the browser) and C++ exceptions (fixture checks).
    # The page fetches shaders.wgslpack next to it (tools/webgpu/compute_web.mjs records and packs it).
    if(AIVERSE_WEBGPU)
        add_executable(aiverse_compute_gpu_web EXCLUDE_FROM_ALL tests/webgpu/compute_gpu_web.cpp engine/game/gen/GenNoise.cpp
            engine/audio/gen/NoteRender.cpp engine/audio/gen/MusicCompose.cpp engine/audio/gen/DescribeWords.cpp
            engine/voice/VoiceDsp.cpp engine/core/Fixed.cpp engine/gfx/webgpu/GfxWebGPU.cpp engine/gfx/vulkan/VkGlslText.cpp)
        target_include_directories(aiverse_compute_gpu_web PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_definitions(aiverse_compute_gpu_web PRIVATE AIVERSE_WITH_WEBGPU=1)
        target_compile_features(aiverse_compute_gpu_web PRIVATE cxx_std_20)
        target_compile_options(aiverse_compute_gpu_web PRIVATE -fexceptions --use-port=emdawnwebgpu)
        target_link_libraries(aiverse_compute_gpu_web PRIVATE aiverse_engine aiverse_speech aiverse_neural)
        # Neural model fixtures need a larger regular C++ stack, separate from the Asyncify buffer.
        target_link_options(aiverse_compute_gpu_web PRIVATE --use-port=emdawnwebgpu -fexceptions -sASYNCIFY=1 -sASYNCIFY_STACK_SIZE=1048576 -sSTACK_SIZE=2097152
            -sINITIAL_MEMORY=268435456 -sEXIT_RUNTIME=1)
        # Emscripten 6.0.13 can promote aggregate arguments to v128 in the JS exception
        # trampolines under size LTO. JS cannot pass these values during Asyncify rewind.
        # Keep SIMD enabled and limit only the test page's LLVM link-time optimization.
        if(AIVERSE_WEB_SIMD AND AIVERSE_WEB_OPTIMIZE_SIZE AND NOT AIVERSE_WEB_EXCEPTIONS STREQUAL "wasm")
            target_link_options(aiverse_compute_gpu_web PRIVATE "$<$<CONFIG:Release,MinSizeRel>:-Wl,--lto-O1>")
        endif()
        set_target_properties(aiverse_compute_gpu_web PROPERTIES OUTPUT_NAME "compute-gpu-web" SUFFIX ".html")
    endif()
endif()

# WebGPU web backend: WGSL pack reader and binding parser (CPU).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_wgsl_pack_test tests/webgpu/wgsl_pack_test.cpp)
    target_include_directories(aiverse_wgsl_pack_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_wgsl_pack_test PRIVATE cxx_std_20)
    add_test(NAME webgpu_wgsl_pack COMMAND aiverse_wgsl_pack_test)
    add_executable(aiverse_web_graphics_settings_test tests/webgpu/web_graphics_settings.cpp engine/data/Json.cpp engine/core/Fixed.cpp)
    target_include_directories(aiverse_web_graphics_settings_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_web_graphics_settings_test PRIVATE cxx_std_20)
    add_test(NAME webgpu_web_graphics_settings COMMAND aiverse_web_graphics_settings_test)
endif()

# GPU-independent descriptor validation; a foundation for subsequent texture backends.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_texture_contract_test tests/render/texture_contract.cpp)
    target_include_directories(aiverse_texture_contract_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME texture_contract COMMAND aiverse_texture_contract_test)
    add_executable(aiverse_render_target_set_test tests/render/render_target_set.cpp)
    target_include_directories(aiverse_render_target_set_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME render_target_set COMMAND aiverse_render_target_set_test)
    add_executable(aiverse_ktx2_layers_test tests/render/ktx2_layers.cpp)
    target_link_libraries(aiverse_ktx2_layers_test PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME ktx2_layers COMMAND aiverse_ktx2_layers_test)
    add_executable(aiverse_ktx2_transcode_test tests/render/ktx2_transcode.cpp)
    target_link_libraries(aiverse_ktx2_transcode_test PRIVATE aiverse_models aiverse_zstd_dec)
    if(AIVERSE_TEXTURE_WITH_LIBKTX)
        target_link_libraries(aiverse_ktx2_transcode_test PRIVATE aiverse_texture_libktx)
    endif()
    add_test(NAME ktx2_transcode COMMAND aiverse_ktx2_transcode_test)
    add_executable(aiverse_texture_asset_test tests/render/texture_asset.cpp)
    target_link_libraries(aiverse_texture_asset_test PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME texture_asset COMMAND aiverse_texture_asset_test)
    add_executable(aiverse_hdr_texture_test tests/render/hdr_texture.cpp)
    target_include_directories(aiverse_hdr_texture_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME hdr_texture COMMAND aiverse_hdr_texture_test)
    add_executable(aiverse_exr_texture_test tests/render/exr_texture.cpp)
    target_include_directories(aiverse_exr_texture_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    if(AIVERSE_TEXTURE_WITH_OPENEXR)
        target_link_libraries(aiverse_exr_texture_test PRIVATE OpenEXR::OpenEXR)
        target_compile_definitions(aiverse_exr_texture_test PRIVATE AIVERSE_TEXTURE_WITH_OPENEXR=1)
    endif()
    add_test(NAME exr_texture COMMAND aiverse_exr_texture_test)
    add_executable(aiverse_dds_layers_test tests/render/dds_layers.cpp)
    target_link_libraries(aiverse_dds_layers_test PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME dds_layers COMMAND aiverse_dds_layers_test)
    add_executable(aiverse_texture_streaming_test tests/render/texture_streaming.cpp)
    target_include_directories(aiverse_texture_streaming_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME texture_streaming COMMAND aiverse_texture_streaming_test)
    add_executable(aiverse_texture_mip_residency_test tests/render/texture_mip_residency.cpp)
    target_include_directories(aiverse_texture_mip_residency_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME texture_mip_residency COMMAND aiverse_texture_mip_residency_test)
    add_executable(aiverse_texture_resident_streamer_test tests/render/texture_resident_streamer.cpp)
    target_include_directories(aiverse_texture_resident_streamer_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME texture_resident_streamer COMMAND aiverse_texture_resident_streamer_test)
    add_executable(aiverse_virtual_texture_pages_test tests/render/virtual_texture_pages.cpp)
    target_include_directories(aiverse_virtual_texture_pages_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME virtual_texture_pages COMMAND aiverse_virtual_texture_pages_test)
    add_executable(aiverse_sun_vsm_clipmap_test tests/render/sun_vsm_clipmap.cpp)
    target_include_directories(aiverse_sun_vsm_clipmap_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME sun_vsm_clipmap COMMAND aiverse_sun_vsm_clipmap_test)
    set_tests_properties(sun_vsm_clipmap PROPERTIES LABELS "Render;Lighting;VSM")
    add_executable(aiverse_sun_vsm_receiver_feedback_test tests/render/sun_vsm_receiver_feedback.cpp)
    target_include_directories(aiverse_sun_vsm_receiver_feedback_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME sun_vsm_receiver_feedback COMMAND aiverse_sun_vsm_receiver_feedback_test)
    set_tests_properties(sun_vsm_receiver_feedback PROPERTIES LABELS "Render;Lighting;VSM")
    add_executable(aiverse_sun_vsm_caster_roster_test tests/render/sun_vsm_caster_roster.cpp)
    target_include_directories(aiverse_sun_vsm_caster_roster_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME sun_vsm_caster_roster COMMAND aiverse_sun_vsm_caster_roster_test)
    set_tests_properties(sun_vsm_caster_roster PROPERTIES LABELS "Render;Lighting;VSM")
    add_executable(aiverse_sun_vsm_sampling_test tests/render/sun_vsm_sampling.cpp)
    target_include_directories(aiverse_sun_vsm_sampling_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME sun_vsm_sampling COMMAND aiverse_sun_vsm_sampling_test)
    set_tests_properties(sun_vsm_sampling PROPERTIES LABELS "Render;Lighting;VSM")
    add_executable(aiverse_sun_vsm_depth_atlas_test tests/render/sun_vsm_depth_atlas.cpp)
    target_include_directories(aiverse_sun_vsm_depth_atlas_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME sun_vsm_depth_atlas COMMAND aiverse_sun_vsm_depth_atlas_test)
    set_tests_properties(sun_vsm_depth_atlas PROPERTIES LABELS "Render;Lighting;VSM")
    # Native offscreen tests exercise the production backend. No window and no
    # alternate clear shader or allocator; keep them reachable by the default runner.
    if(AIVERSE_PLATFORM STREQUAL "macos")
        add_executable(aiverse_sun_vsm_depth_atlas_metal tests/render/sun_vsm_depth_atlas_gpu.cpp)
        target_compile_definitions(aiverse_sun_vsm_depth_atlas_metal PRIVATE AIVERSE_SUN_VSM_TEST_METAL=1)
        target_link_libraries(aiverse_sun_vsm_depth_atlas_metal PRIVATE aiverse_client_runtime Threads::Threads)
        add_test(NAME sun_vsm_depth_atlas_metal COMMAND aiverse_sun_vsm_depth_atlas_metal)
        set_tests_properties(sun_vsm_depth_atlas_metal PROPERTIES LABELS "Render;Lighting;VSM;Metal;GPU" TIMEOUT 90)
        add_executable(aiverse_sun_vsm_renderer_casters_metal tests/render/sun_vsm_renderer_casters_gpu.cpp)
        target_compile_definitions(aiverse_sun_vsm_renderer_casters_metal PRIVATE AIVERSE_SUN_VSM_TEST_METAL=1)
        target_link_libraries(aiverse_sun_vsm_renderer_casters_metal PRIVATE aiverse_client_runtime aiverse_world aiverse_models AIVERSE::vivid_actor Threads::Threads)
        if(AIVERSE_BUILD_STRATA)
            target_compile_definitions(aiverse_sun_vsm_renderer_casters_metal PRIVATE AIVERSE_SUN_VSM_TEST_STRATA=1)
            target_link_libraries(aiverse_sun_vsm_renderer_casters_metal PRIVATE aiverse_strata_model_adapter aiverse_zstd_dec)
        endif()
        add_test(NAME sun_vsm_renderer_casters_metal COMMAND aiverse_sun_vsm_renderer_casters_metal)
        set_tests_properties(sun_vsm_renderer_casters_metal PROPERTIES LABELS "Render;Lighting;VSM;Metal;GPU" TIMEOUT 180 RUN_SERIAL TRUE)
    endif()
    if(TARGET aiverse_gfx_vulkan AND AIVERSE_DESKTOP)
        add_executable(aiverse_sun_vsm_depth_atlas_vulkan tests/render/sun_vsm_depth_atlas_gpu.cpp)
        target_compile_definitions(aiverse_sun_vsm_depth_atlas_vulkan PRIVATE AIVERSE_SUN_VSM_TEST_VULKAN=1)
        target_link_libraries(aiverse_sun_vsm_depth_atlas_vulkan PRIVATE aiverse_gfx_vulkan Threads::Threads)
        add_test(NAME sun_vsm_depth_atlas_vulkan COMMAND aiverse_sun_vsm_depth_atlas_vulkan)
        set_tests_properties(sun_vsm_depth_atlas_vulkan PROPERTIES LABELS "Render;Lighting;VSM;Vulkan;GPU" SKIP_RETURN_CODE 77 TIMEOUT 90)
        add_executable(aiverse_sun_vsm_renderer_casters_vulkan tests/render/sun_vsm_renderer_casters_gpu.cpp)
        target_compile_definitions(aiverse_sun_vsm_renderer_casters_vulkan PRIVATE AIVERSE_SUN_VSM_TEST_VULKAN=1)
        target_link_libraries(aiverse_sun_vsm_renderer_casters_vulkan PRIVATE aiverse_client_runtime aiverse_world aiverse_models AIVERSE::vivid_actor aiverse_gfx_vulkan Threads::Threads)
        if(AIVERSE_BUILD_STRATA)
            target_compile_definitions(aiverse_sun_vsm_renderer_casters_vulkan PRIVATE AIVERSE_SUN_VSM_TEST_STRATA=1)
            target_link_libraries(aiverse_sun_vsm_renderer_casters_vulkan PRIVATE aiverse_strata_model_adapter aiverse_zstd_dec)
        endif()
        add_test(NAME sun_vsm_renderer_casters_vulkan COMMAND aiverse_sun_vsm_renderer_casters_vulkan)
        set_tests_properties(sun_vsm_renderer_casters_vulkan PROPERTIES LABELS "Render;Lighting;VSM;Vulkan;GPU" SKIP_RETURN_CODE 77 TIMEOUT 180 RUN_SERIAL TRUE)
    endif()
    add_executable(aiverse_sun_shadow_cascade_settings_test tests/render/sun_shadow_cascade_settings.cpp)
    target_link_libraries(aiverse_sun_shadow_cascade_settings_test PRIVATE aiverse_engine)
    target_include_directories(aiverse_sun_shadow_cascade_settings_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME sun_shadow_cascade_settings COMMAND aiverse_sun_shadow_cascade_settings_test)
    set_tests_properties(sun_shadow_cascade_settings PROPERTIES LABELS "Render;Lighting;VSM")
    add_executable(aiverse_virtual_texture_page_table_test tests/render/virtual_texture_page_table.cpp)
    target_include_directories(aiverse_virtual_texture_page_table_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME virtual_texture_page_table COMMAND aiverse_virtual_texture_page_table_test)
    add_executable(aiverse_virtual_texture_streamer_test tests/render/virtual_texture_streamer.cpp)
    target_include_directories(aiverse_virtual_texture_streamer_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME virtual_texture_streamer COMMAND aiverse_virtual_texture_streamer_test)
    add_executable(aiverse_virtual_texture_mip_pipeline_test tests/render/virtual_texture_mip_pipeline.cpp)
    target_include_directories(aiverse_virtual_texture_mip_pipeline_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME virtual_texture_mip_pipeline COMMAND aiverse_virtual_texture_mip_pipeline_test)
    add_executable(aiverse_virtual_texture_disk_queue_test tests/render/virtual_texture_disk_queue.cpp)
    target_include_directories(aiverse_virtual_texture_disk_queue_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_virtual_texture_disk_queue_test PRIVATE Threads::Threads)
    add_test(NAME virtual_texture_disk_queue COMMAND aiverse_virtual_texture_disk_queue_test)
    add_executable(aiverse_virtual_texture_file_streamer_test tests/render/virtual_texture_file_streamer.cpp)
    target_include_directories(aiverse_virtual_texture_file_streamer_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_virtual_texture_file_streamer_test PRIVATE Threads::Threads)
    add_test(NAME virtual_texture_file_streamer COMMAND aiverse_virtual_texture_file_streamer_test)
    add_executable(aiverse_virtual_texture_prefetch_test tests/render/virtual_texture_prefetch.cpp)
    target_include_directories(aiverse_virtual_texture_prefetch_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME virtual_texture_prefetch COMMAND aiverse_virtual_texture_prefetch_test)
    add_executable(aiverse_virtual_texture_feedback_test tests/render/virtual_texture_feedback.cpp)
    target_include_directories(aiverse_virtual_texture_feedback_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME virtual_texture_feedback COMMAND aiverse_virtual_texture_feedback_test)
    add_executable(aiverse_virtual_texture_feedback_pass_test tests/render/virtual_texture_feedback_pass.cpp)
    target_include_directories(aiverse_virtual_texture_feedback_pass_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_virtual_texture_feedback_pass_test PRIVATE Threads::Threads)
    add_test(NAME virtual_texture_feedback_pass COMMAND aiverse_virtual_texture_feedback_pass_test)
    # Portable C++ contract checks for mixed Metal ICB material snapshots
    # and fragment-only Shader Graph pipeline identity (no native GPU needed).
    add_executable(aiverse_gpu_icb_material_contract_test tests/render/gpu_icb_material_contract.cpp)
    target_include_directories(aiverse_gpu_icb_material_contract_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME gpu_icb_material_contract COMMAND aiverse_gpu_icb_material_contract_test)
    # Optional shader compiler: do not fail platforms that do not ship
    # glslangValidator, but register a real failing test when it is present.
    find_package(Python3 QUIET COMPONENTS Interpreter)
    find_program(AIVERSE_GLSLANG_VALIDATOR NAMES glslangValidator)
    if(Python3_Interpreter_FOUND AND AIVERSE_GLSLANG_VALIDATOR)
        add_test(NAME virtual_texture_feedback_shaders
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/render/check_virtual_texture_feedback_shaders.py")
        add_test(NAME virtual_texture_sampling_glsl
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/render/check_virtual_texture_sampling_shaders.py"
                --backend glsl)
        add_test(NAME virtual_texture_sampling_vulkan_spirv
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/render/check_virtual_texture_sampling_shaders.py"
                --backend vulkan)
    endif()
    if(APPLE AND Python3_Interpreter_FOUND)
        find_program(AIVERSE_XCRUN NAMES xcrun)
        if(AIVERSE_XCRUN)
            add_test(NAME virtual_texture_feedback_msl
                COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/render/check_virtual_texture_feedback_msl.py")
            add_test(NAME virtual_texture_sampling_msl
                COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/render/check_virtual_texture_sampling_shaders.py"
                    --backend metal)
        endif()
    endif()
endif()

# MACRO native GPU parity uses the production backends, not recording RHI.
option(AIVERSE_MACRO_GPU_TESTS "Build native Metal/Vulkan MACRO compute and renderer acceptance" OFF)
if(AIVERSE_BUILD_TESTS AND AIVERSE_MACRO_GPU_TESTS AND NOT EMSCRIPTEN)
    if(AIVERSE_PLATFORM STREQUAL "macos")
        # Use the production runtime archive: MetalShaderAssets now needs
        # PlatformCommon::readContentFile, with the platform/pack/plugin
        # dependencies already owned by the runtime. Do not compile a
        # duplicate GfxMetal.mm or provide a test-only content-reader stub.
        add_executable(aiverse_macro_gpu_screen_metal tests/render/macro_gpu_screen_native.cpp)
        target_compile_definitions(aiverse_macro_gpu_screen_metal PRIVATE AIVERSE_MACRO_TEST_METAL=1)
        target_link_libraries(aiverse_macro_gpu_screen_metal PRIVATE
            aiverse_macro_gpu aiverse_client_runtime Threads::Threads)
        add_test(NAME macro_gpu_screen_metal COMMAND aiverse_macro_gpu_screen_metal)
        set_tests_properties(macro_gpu_screen_metal PROPERTIES LABELS "MACRO;GPU;Metal" TIMEOUT 90)
        # Production selected-geometry replay, separate from the uploaded
        # attachment compute fixture. Native scene pixels + depth are read
        # only for acceptance, not by the runtime MACRO implementation.
        add_executable(aiverse_macro_renderer_metal tests/render/macro_renderer_metal.cpp)
        target_link_libraries(aiverse_macro_renderer_metal PRIVATE aiverse_client_runtime Threads::Threads)
        add_test(NAME macro_renderer_metal COMMAND aiverse_macro_renderer_metal
            "${CMAKE_CURRENT_BINARY_DIR}/macro-renderer-metal-captures")
        set_tests_properties(macro_renderer_metal PROPERTIES
            LABELS "MACRO;GPU;Metal;Renderer3D" TIMEOUT 180
            ENVIRONMENT "AIVERSE_MACRO_LOCAL_TILES=0;AIVERSE_MACRO_AUTO_DETAIL=0")
        # No diagnostic image reads in the measured submissions. Native
        # per-view timestamp scope + shared three-camera replay budget.
        add_executable(aiverse_macro_renderer_multiview_metal tests/render/macro_renderer_multiview_metal.cpp)
        target_link_libraries(aiverse_macro_renderer_multiview_metal PRIVATE aiverse_client_runtime Threads::Threads)
        add_test(NAME macro_renderer_multiview_metal COMMAND aiverse_macro_renderer_multiview_metal)
        set_tests_properties(macro_renderer_multiview_metal PROPERTIES
            LABELS "MACRO;GPU;Metal;Renderer3D;Performance" TIMEOUT 240
            ENVIRONMENT "AIVERSE_MACRO_LOCAL_TILES=0;AIVERSE_MACRO_AUTO_DETAIL=0;AIVERSE_METAL_SCOPE_DIAGNOSTICS=1")
        if(NOT TARGET aiverse_strata_portable)
            message(FATAL_ERROR "MACRO native material/STRATA acceptance requires the existing portable STRATA target")
        endif()
        add_executable(aiverse_macro_renderer_materials_metal tests/render/macro_renderer_materials_metal.cpp)
        target_link_libraries(aiverse_macro_renderer_materials_metal PRIVATE
            aiverse_client_runtime aiverse_strata_portable Threads::Threads)
        add_test(NAME macro_renderer_materials_metal COMMAND aiverse_macro_renderer_materials_metal
            "${CMAKE_CURRENT_BINARY_DIR}/macro-renderer-materials-metal-captures" dedicated)
        if(Python3_Interpreter_FOUND)
            add_test(NAME macro_particle_material_mix_metal
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/render/macro_particle_mix_native.py
                    "${CMAKE_CURRENT_BINARY_DIR}/macro-particle-mix-captures" --native $<TARGET_FILE:aiverse_macro_renderer_materials_metal>)
            add_test(NAME macro_explicit_grain_substrate_metal
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/render/macro_particle_mix_native.py
                    "${CMAKE_CURRENT_BINARY_DIR}/macro-substrate-captures" --substrate --native $<TARGET_FILE:aiverse_macro_renderer_materials_metal>)
            set_tests_properties(macro_particle_material_mix_metal macro_explicit_grain_substrate_metal PROPERTIES
                LABELS "MACRO;GPU;Metal;Renderer3D" TIMEOUT 120
                ENVIRONMENT "AIVERSE_BACKGROUND=1;AIVERSE_METAL_CPU_MDI=0;AIVERSE_MACRO_LOCAL_TILES=0;AIVERSE_PRISMA_MACRO_FOCUS=0")
        endif()
        add_test(NAME macro_renderer_materials_pooled_metal COMMAND aiverse_macro_renderer_materials_metal
            "${CMAKE_CURRENT_BINARY_DIR}/macro-renderer-materials-pooled-metal-captures" pooled)
        set_tests_properties(macro_renderer_materials_metal macro_renderer_materials_pooled_metal PROPERTIES
            LABELS "MACRO;GPU;Metal;Renderer3D;STRATA" TIMEOUT 240)
        set_tests_properties(macro_renderer_materials_metal PROPERTIES ENVIRONMENT
            "AIVERSE_MACRO_LOCAL_TILES=0;AIVERSE_METAL_CPU_MDI=0;AIVERSE_EXPERIMENTAL_METAL_ICB=0;AIVERSE_GPU_ENCODED_ICB=0;AIVERSE_BATCH_AUTO=0;AIVERSE_GEOMETRY_POOL=1;AIVERSE_RENDER_SAFE=0")
        set_tests_properties(macro_renderer_materials_pooled_metal PROPERTIES ENVIRONMENT
            "AIVERSE_MACRO_LOCAL_TILES=0;AIVERSE_METAL_CPU_MDI=1;AIVERSE_EXPERIMENTAL_METAL_ICB=0;AIVERSE_GPU_ENCODED_ICB=0;AIVERSE_BATCH_AUTO=0;AIVERSE_GEOMETRY_POOL=1;AIVERSE_RENDER_SAFE=0")
        # Separate explicit GPU ICB acceptance: never enable experimental
        # GPU ICB in the ordinary CPU-only material/STRATA controls.
        add_test(NAME macro_renderer_icb_metal COMMAND aiverse_macro_renderer_materials_metal
            "${CMAKE_CURRENT_BINARY_DIR}/macro-renderer-icb-metal-captures" pooled icb)
        set_tests_properties(macro_renderer_icb_metal PROPERTIES
            LABELS "MACRO;GPU;Metal;Renderer3D;ICB" TIMEOUT 240 RUN_SERIAL TRUE
            ENVIRONMENT "AIVERSE_MACRO_LOCAL_TILES=0;AIVERSE_MACRO_AUTO_DETAIL=0;AIVERSE_PRISMA_TEMPORAL=1;AIVERSE_PRISMA_JITTER=0;AIVERSE_MACRO_TEMPORAL_RECEIVERS=1;AIVERSE_MACRO_TEMPORAL_MRT=1;AIVERSE_METAL_CPU_MDI=1;AIVERSE_EXPERIMENTAL_METAL_ICB=1;AIVERSE_GPU_ENCODED_ICB=1;AIVERSE_GPU_AUTHORED_DRAWS=1;AIVERSE_MACRO_GPU_ICB=1;AIVERSE_GPU_ICB_RIGID=0;AIVERSE_GPU_ICB_MIN_COMMANDS=2;AIVERSE_GPU_ICB_ADAPTIVE=0;AIVERSE_ADAPTIVE_DRAW_GROUPS=0;AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_PBR=0;AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_VT=0;AIVERSE_EXPERIMENTAL_ICB_MIXED_PBR=0;AIVERSE_EXPERIMENTAL_ICB_MIXED_VT=0;AIVERSE_BATCH_AUTO=0;AIVERSE_GEOMETRY_POOL=1;AIVERSE_RENDER_SAFE=0")
        add_test(NAME macro_renderer_gallery_metal COMMAND aiverse_macro_renderer_materials_metal
            "${CMAKE_CURRENT_BINARY_DIR}/macro-gallery-metal-captures" dedicated gallery)
        set_tests_properties(macro_renderer_gallery_metal PROPERTIES LABELS "MACRO;GPU;Metal;Renderer3D;Visual" TIMEOUT 900 RUN_SERIAL TRUE
            ENVIRONMENT "AIVERSE_MACRO_LOCAL_TILES=0;AIVERSE_MACRO_AUTO_DETAIL=0;AIVERSE_METAL_CPU_MDI=0;AIVERSE_EXPERIMENTAL_METAL_ICB=0;AIVERSE_GPU_ENCODED_ICB=0;AIVERSE_BATCH_AUTO=0;AIVERSE_RENDER_SAFE=0")
    endif()
    if(TARGET aiverse_gfx_vulkan AND AIVERSE_DESKTOP)
        add_executable(aiverse_macro_gpu_screen_vulkan tests/render/macro_gpu_screen_native.cpp)
        target_compile_definitions(aiverse_macro_gpu_screen_vulkan PRIVATE AIVERSE_MACRO_TEST_VULKAN=1)
        target_link_libraries(aiverse_macro_gpu_screen_vulkan PRIVATE aiverse_macro_gpu aiverse_gfx_vulkan Threads::Threads)
        add_test(NAME macro_gpu_screen_vulkan COMMAND aiverse_macro_gpu_screen_vulkan)
        set_tests_properties(macro_gpu_screen_vulkan PROPERTIES LABELS "MACRO;GPU;Vulkan" SKIP_RETURN_CODE 77 TIMEOUT 90)
        # Compile the same strict scene/material fixtures as Metal; no
        # substituted depth or compute-only acceptance on the Vulkan route.
        if(NOT TARGET aiverse_strata_portable)
            message(FATAL_ERROR "MACRO Vulkan material acceptance requires portable STRATA")
        endif()
        add_executable(aiverse_macro_renderer_vulkan tests/render/macro_renderer_metal.cpp)
        target_compile_definitions(aiverse_macro_renderer_vulkan PRIVATE AIVERSE_MACRO_TEST_VULKAN=1)
        target_link_libraries(aiverse_macro_renderer_vulkan PRIVATE aiverse_client_runtime aiverse_gfx_vulkan Threads::Threads)
        add_test(NAME macro_renderer_vulkan COMMAND aiverse_macro_renderer_vulkan
            "${CMAKE_CURRENT_BINARY_DIR}/macro-renderer-vulkan-captures")
        add_executable(aiverse_macro_renderer_materials_vulkan tests/render/macro_renderer_materials_metal.cpp)
        target_compile_definitions(aiverse_macro_renderer_materials_vulkan PRIVATE AIVERSE_MACRO_TEST_VULKAN=1)
        target_link_libraries(aiverse_macro_renderer_materials_vulkan PRIVATE
            aiverse_client_runtime aiverse_gfx_vulkan aiverse_strata_portable
            aiverse_strata_gpu_culling aiverse_strata_render_routing Threads::Threads)
        add_test(NAME macro_renderer_materials_vulkan COMMAND aiverse_macro_renderer_materials_vulkan
            "${CMAKE_CURRENT_BINARY_DIR}/macro-renderer-materials-vulkan-captures" dedicated)
        add_test(NAME macro_renderer_gallery_vulkan COMMAND aiverse_macro_renderer_materials_vulkan
            "${CMAKE_CURRENT_BINARY_DIR}/macro-gallery-vulkan-captures" dedicated gallery)
        set_tests_properties(macro_renderer_gallery_vulkan PROPERTIES LABELS "MACRO;GPU;Vulkan;Renderer3D;Visual" TIMEOUT 900 RUN_SERIAL TRUE SKIP_RETURN_CODE 77
            ENVIRONMENT "AIVERSE_MACRO_LOCAL_TILES=0;AIVERSE_MACRO_AUTO_DETAIL=0;AIVERSE_BATCH_AUTO=0;AIVERSE_RENDER_SAFE=0")
        set_tests_properties(macro_renderer_vulkan macro_renderer_materials_vulkan PROPERTIES
            LABELS "MACRO;GPU;Vulkan;Renderer3D;STRATA" SKIP_RETURN_CODE 77 TIMEOUT 600
            ENVIRONMENT "AIVERSE_MACRO_LOCAL_TILES=0;AIVERSE_MACRO_AUTO_DETAIL=0;AIVERSE_BATCH_AUTO=0;AIVERSE_RENDER_SAFE=0")
    endif()
endif()

# Explicitly opt-in REAL GPU acceptance; never run on CPU-only Linux or
# silently skip when a Mac lacks a working Metal GPU / drawable.
# The binary compiles the production Metal RHI directly, without the
# platform application main() or any game/genre dependency.
option(AIVERSE_TEXTURE_METAL_GPU_TESTS
    "Opt-in real Metal GPU texture acceptance (macOS hardware required)" OFF)
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos"
   AND AIVERSE_TEXTURE_METAL_GPU_TESTS)
    add_executable(aiverse_metal_texture_gpu_test
        tests/render/metal_texture_gpu.mm
        engine/gfx/metal/GfxMetal.mm)
    target_include_directories(aiverse_metal_texture_gpu_test
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set_source_files_properties(tests/render/metal_texture_gpu.mm
        PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(aiverse_metal_texture_gpu_test PRIVATE
        Threads::Threads
        "-framework Metal" "-framework QuartzCore" "-framework Foundation")
    add_test(NAME metal_texture_gpu COMMAND aiverse_metal_texture_gpu_test)
    set_tests_properties(metal_texture_gpu PROPERTIES
        LABELS "METAL;GPU;TEXTURE_RHI" TIMEOUT 60)
endif()

# High-risk experimental GPU-authored Metal ICB must NEVER run in the
# default 23 source CTests or the ordinary --metal GPU acceptance.
# Explicit opt-in runs in an isolated process to contain AGX driver faults.
option(AIVERSE_TEXTURE_METAL_ICB_GPU_TESTS
    "Opt-in GPU-encoded Metal ICB graph-material ABI acceptance on a native Mac" OFF)
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos"
   AND AIVERSE_TEXTURE_METAL_ICB_GPU_TESTS)
    add_executable(aiverse_metal_texture_icb_graph_gpu_test
        tests/render/metal_icb_graph_gpu.mm
        engine/gfx/metal/GfxMetal.mm)
    target_include_directories(aiverse_metal_texture_icb_graph_gpu_test
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set_source_files_properties(tests/render/metal_icb_graph_gpu.mm
        PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(aiverse_metal_texture_icb_graph_gpu_test PRIVATE
        "-framework Metal" "-framework QuartzCore" "-framework Foundation")
    add_test(NAME metal_texture_icb_graph_gpu
        COMMAND aiverse_metal_texture_icb_graph_gpu_test)
    set_tests_properties(metal_texture_icb_graph_gpu PROPERTIES
        LABELS "METAL;GPU;TEXTURE_RHI;EXPERIMENTAL_ICB" TIMEOUT 90
        ENVIRONMENT "AIVERSE_EXPERIMENTAL_METAL_ICB=1;AIVERSE_GPU_ENCODED_ICB=1;AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_PBR=1;AIVERSE_ICB_TRACE=1")
endif()



# Full production Renderer3D/Shader Graph GPU-encoded ICB scene comparison.
# Opt-in is independent of the low-level Metal material ABI acceptance:
# this target links the *actual* renderer/graph compiler and captures output
# of a synthetic two-material scene (direct vs GPU-authored render path).
# May exercise unsafe driver ICB code; NEVER register by default.
option(AIVERSE_TEXTURE_METAL_RENDERER_GRAPH_GPU_TESTS
    "Opt-in production Renderer3D Shader Graph mixed Metal GPU ICB pixel comparison" OFF)
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos"
   AND AIVERSE_TEXTURE_METAL_RENDERER_GRAPH_GPU_TESTS)
    add_executable(aiverse_metal_renderer_graph_icb_gpu_test
        tests/render/metal_renderer_graph_icb_gpu.cpp
        $<TARGET_OBJECTS:aiverse_runtime>)
    target_include_directories(aiverse_metal_renderer_graph_icb_gpu_test
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_metal_renderer_graph_icb_gpu_test PRIVATE
        aiverse_runtime aiverse_shader_graph)
    add_test(NAME metal_renderer_graph_icb_gpu
        COMMAND aiverse_metal_renderer_graph_icb_gpu_test)
    set_tests_properties(metal_renderer_graph_icb_gpu PROPERTIES
        LABELS "METAL;GPU;TEXTURE_RHI;EXPERIMENTAL_ICB;RENDERER3D;SHADER_GRAPH"
        TIMEOUT 120
        ENVIRONMENT "AIVERSE_EXPERIMENTAL_METAL_ICB=1;AIVERSE_GPU_ENCODED_ICB=1;AIVERSE_GPU_AUTHORED_DRAWS=1;AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_PBR=1;AIVERSE_EXPERIMENTAL_ICB_MIXED_PBR=1;AIVERSE_EXPERIMENTAL_ICB_SHADER_GRAPH=1;AIVERSE_GPU_ICB_ADAPTIVE=0;AIVERSE_ADAPTIVE_DRAW_GROUPS=0;AIVERSE_GPU_ICB_MIN_COMMANDS=2;AIVERSE_ICB_TRACE=1")
endif()


# Risky, independently gated production Shader Graph + disk-backed VT
# *mixed per-command atlas* Metal GPU-encoded ICB regression. Never add this
# test to the safe --metal or default CTest matrix; run from a separate build.
option(AIVERSE_TEXTURE_METAL_GRAPH_VT_ICB_GPU_TESTS
    "Opt-in production Shader Graph, disk VT and heterogeneous Metal GPU ICB pixel acceptance" OFF)
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos"
   AND AIVERSE_TEXTURE_METAL_GRAPH_VT_ICB_GPU_TESTS)
    add_executable(aiverse_metal_renderer_graph_vt_icb_gpu_test
        tests/render/metal_renderer_graph_vt_icb_gpu.cpp
        $<TARGET_OBJECTS:aiverse_runtime>)
    target_include_directories(aiverse_metal_renderer_graph_vt_icb_gpu_test
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_metal_renderer_graph_vt_icb_gpu_test PRIVATE
        aiverse_runtime aiverse_shader_graph Threads::Threads)
    add_test(NAME metal_renderer_graph_vt_icb_gpu
        COMMAND aiverse_metal_renderer_graph_vt_icb_gpu_test)
    set_tests_properties(metal_renderer_graph_vt_icb_gpu PROPERTIES
        LABELS "METAL;GPU;TEXTURE_RHI;EXPERIMENTAL_ICB;RENDERER3D;SHADER_GRAPH;VIRTUAL_TEXTURE"
        TIMEOUT 120
        ENVIRONMENT "AIVERSE_EXPERIMENTAL_METAL_ICB=1;AIVERSE_GPU_ENCODED_ICB=1;AIVERSE_GPU_AUTHORED_DRAWS=1;AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_PBR=1;AIVERSE_EXPERIMENTAL_ICB_MIXED_PBR=1;AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_VT=1;AIVERSE_EXPERIMENTAL_ICB_MIXED_VT=1;AIVERSE_EXPERIMENTAL_ICB_SHADER_GRAPH=1;AIVERSE_GPU_ICB_ADAPTIVE=0;AIVERSE_ADAPTIVE_DRAW_GROUPS=0;AIVERSE_GPU_ICB_MIN_COMMANDS=2;AIVERSE_ICB_TRACE=1")
endif()


# Isolated, high-risk production Shader Graph + VT missing-page and UV
# Repeat/MirrorRepeat seam pixel oracle on real Metal GPU-encoded ICB.
# Remains OFF for ordinary CTest and --metal acceptance; configure in a
# dedicated build cache because GPU ICB driver faults are not recoverable.
option(AIVERSE_TEXTURE_METAL_GRAPH_VT_SEAM_GPU_TESTS
    "Opt-in real Renderer3D graph VT missing-page and Repeat/MirrorRepeat Metal GPU ICB pixel oracle" OFF)
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos"
   AND AIVERSE_TEXTURE_METAL_GRAPH_VT_SEAM_GPU_TESTS)
    add_executable(aiverse_metal_renderer_graph_vt_seam_gpu_test
        tests/render/metal_renderer_graph_vt_seam_gpu.cpp
        $<TARGET_OBJECTS:aiverse_runtime>)
    target_include_directories(aiverse_metal_renderer_graph_vt_seam_gpu_test
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_metal_renderer_graph_vt_seam_gpu_test PRIVATE
        aiverse_runtime aiverse_shader_graph Threads::Threads)
    add_test(NAME metal_renderer_graph_vt_seam_gpu
        COMMAND aiverse_metal_renderer_graph_vt_seam_gpu_test)
    set_tests_properties(metal_renderer_graph_vt_seam_gpu PROPERTIES
        LABELS "METAL;GPU;TEXTURE_RHI;EXPERIMENTAL_ICB;RENDERER3D;SHADER_GRAPH;VIRTUAL_TEXTURE"
        TIMEOUT 120
        ENVIRONMENT "AIVERSE_EXPERIMENTAL_METAL_ICB=1;AIVERSE_GPU_ENCODED_ICB=1;AIVERSE_GPU_AUTHORED_DRAWS=1;AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_PBR=1;AIVERSE_EXPERIMENTAL_ICB_MIXED_PBR=1;AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_VT=1;AIVERSE_EXPERIMENTAL_ICB_MIXED_VT=1;AIVERSE_EXPERIMENTAL_ICB_SHADER_GRAPH=1;AIVERSE_GPU_ICB_ADAPTIVE=0;AIVERSE_ADAPTIVE_DRAW_GROUPS=0;AIVERSE_GPU_ICB_MIN_COMMANDS=2;AIVERSE_ICB_TRACE=1")
endif()


# Canonical Metal VT bilinear/gutter correctness against an independent
# original-logical-texel CPU oracle. Separate from GPU-authored ICB fixtures:
# this gate checks shader sampling math before high-level renderer parity.
# No default GPU/driver test should silently run this additional workload.
option(AIVERSE_TEXTURE_METAL_VT_BILINEAR_GPU_TESTS
    "Opt-in native Metal canonical VT nonuniform bilinear/gutter CPU pixel oracle" OFF)
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos"
   AND AIVERSE_TEXTURE_METAL_VT_BILINEAR_GPU_TESTS)
    add_executable(aiverse_metal_vt_bilinear_gpu_test
        tests/render/metal_vt_bilinear_gpu.mm
        engine/gfx/metal/GfxMetal.mm)
    target_include_directories(aiverse_metal_vt_bilinear_gpu_test
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set_source_files_properties(tests/render/metal_vt_bilinear_gpu.mm
        PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(aiverse_metal_vt_bilinear_gpu_test PRIVATE
        Threads::Threads
        "-framework Metal" "-framework QuartzCore" "-framework Foundation")
    add_test(NAME metal_vt_bilinear_gpu COMMAND aiverse_metal_vt_bilinear_gpu_test)
    set_tests_properties(metal_vt_bilinear_gpu PROPERTIES
        LABELS "METAL;GPU;TEXTURE_RHI;VIRTUAL_TEXTURE;BILINEAR_ORACLE" TIMEOUT 120)
endif()


# Full production Renderer3D compiled graph + disk-backed nonuniform VT
# gutters through heterogeneous Metal GPU-authored ICB, including a
# separate original-source CPU seam oracle. Isolated opt-in test process.
option(AIVERSE_TEXTURE_METAL_GRAPH_VT_GUTTER_GPU_TESTS
    "Opt-in production graph plus nonuniform VT gutters and mixed Metal GPU ICB scene pixel oracle" OFF)
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos"
   AND AIVERSE_TEXTURE_METAL_GRAPH_VT_GUTTER_GPU_TESTS)
    add_executable(aiverse_metal_renderer_graph_vt_gutter_gpu_test
        tests/render/metal_renderer_graph_vt_gutter_gpu.cpp
        $<TARGET_OBJECTS:aiverse_runtime>)
    target_include_directories(aiverse_metal_renderer_graph_vt_gutter_gpu_test
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_metal_renderer_graph_vt_gutter_gpu_test PRIVATE
        aiverse_runtime aiverse_shader_graph Threads::Threads)
    add_test(NAME metal_renderer_graph_vt_gutter_gpu
        COMMAND aiverse_metal_renderer_graph_vt_gutter_gpu_test)
    set_tests_properties(metal_renderer_graph_vt_gutter_gpu PROPERTIES
        LABELS "METAL;GPU;TEXTURE_RHI;EXPERIMENTAL_ICB;RENDERER3D;SHADER_GRAPH;VIRTUAL_TEXTURE;BILINEAR_ORACLE"
        PASS_REGULAR_EXPRESSION "PASS: production Renderer3D Shader Graph nonuniform guttered disk VT mixed Metal GPU ICB seam parity"
        FAIL_REGULAR_EXPRESSION "FAIL:"
        TIMEOUT 120
        ENVIRONMENT "AIVERSE_EXPERIMENTAL_METAL_ICB=1;AIVERSE_GPU_ENCODED_ICB=1;AIVERSE_GPU_AUTHORED_DRAWS=1;AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_PBR=1;AIVERSE_EXPERIMENTAL_ICB_MIXED_PBR=1;AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_VT=1;AIVERSE_EXPERIMENTAL_ICB_MIXED_VT=1;AIVERSE_EXPERIMENTAL_ICB_SHADER_GRAPH=1;AIVERSE_GPU_ICB_ADAPTIVE=0;AIVERSE_ADAPTIVE_DRAW_GROUPS=0;AIVERSE_GPU_ICB_MIN_COMMANDS=2;AIVERSE_ICB_TRACE=1")
    # Indexed VT currently requires the safe direct fallback even with ICB enabled.
    add_test(NAME metal_renderer_indexed_vt_gpu
        COMMAND aiverse_metal_renderer_graph_vt_gutter_gpu_test)
    set_tests_properties(metal_renderer_indexed_vt_gpu PROPERTIES
        LABELS "METAL;GPU;TEXTURE_RHI;EXPERIMENTAL_ICB;RENDERER3D;SHADER_GRAPH;VIRTUAL_TEXTURE;BILINEAR_ORACLE"
        PASS_REGULAR_EXPRESSION "PASS: production Renderer3D indexed VT nonuniform direct and ICB fallback parity"
        FAIL_REGULAR_EXPRESSION "FAIL:"
        TIMEOUT 120
        ENVIRONMENT "AIVERSE_TEST_INDEXED_VT=1;AIVERSE_EXPERIMENTAL_METAL_ICB=1;AIVERSE_GPU_ENCODED_ICB=1;AIVERSE_GPU_AUTHORED_DRAWS=1;AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_PBR=1;AIVERSE_EXPERIMENTAL_ICB_MIXED_PBR=1;AIVERSE_EXPERIMENTAL_ICB_PER_COMMAND_VT=1;AIVERSE_EXPERIMENTAL_ICB_MIXED_VT=1;AIVERSE_EXPERIMENTAL_ICB_SHADER_GRAPH=1;AIVERSE_GPU_ICB_ADAPTIVE=0;AIVERSE_ADAPTIVE_DRAW_GROUPS=0;AIVERSE_GPU_ICB_MIN_COMMANDS=2;AIVERSE_ICB_TRACE=1")
endif()


# The macOS application delegate can exit the process without returning
# the test fixture's aiverseMain() status. Never mark a real native GPU
# acceptance PASS when its log contains a failed runtime assertion.
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos")
    foreach(_texture_gpu_ctest IN ITEMS
        metal_texture_gpu
        metal_texture_icb_graph_gpu
        metal_renderer_graph_icb_gpu
        metal_renderer_graph_vt_icb_gpu
        metal_renderer_graph_vt_seam_gpu
        metal_vt_bilinear_gpu
        metal_renderer_graph_vt_gutter_gpu
        metal_renderer_indexed_vt_gpu)
        if(TEST ${_texture_gpu_ctest})
            set_tests_properties(${_texture_gpu_ctest} PROPERTIES
                FAIL_REGULAR_EXPRESSION "FAIL:" RUN_SERIAL TRUE)
        endif()
    endforeach()
endif()

# Enforce the SpectraFX core/consumer direction independently of FPS/RTS/Editor.
if(AIVERSE_BUILD_TESTS AND Python3_Interpreter_FOUND)
    add_test(NAME spectrafx_architecture
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/spectrafx/check_boundaries.py)
    set_tests_properties(spectrafx_architecture PROPERTIES LABELS "SpectraFX;Architecture")
endif()

# Genre-neutral Niagara-style graph compiler: headless CPU fallback contract.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_vfx_graph_tests tests/vfx_graph_compiler_test.cpp)
    target_include_directories(aiverse_vfx_graph_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_vfx_graph_tests PRIVATE aiverse_fx)
    add_test(NAME vfx_graph_compiler COMMAND aiverse_vfx_graph_tests)
    set_tests_properties(vfx_graph_compiler PROPERTIES LABELS "SpectraFX")
endif()

# Universal VFX ECS presenter is read-only and independent of genre GameModules.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_vfx_ecs_tests tests/vfx_ecs_presentation_test.cpp)
    target_include_directories(aiverse_vfx_ecs_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
    target_link_libraries(aiverse_vfx_ecs_tests PRIVATE aiverse_fx aiverse_engine)
    add_test(NAME vfx_ecs_presentation COMMAND aiverse_vfx_ecs_tests)
    set_tests_properties(vfx_ecs_presentation PROPERTIES LABELS "SpectraFX")
endif()

# Standalone SpectraFX API compile smoke and GPU-free authored contract checks.
# Keep these separate from the large monolithic runtime tests: missing C++
# symbols/API mismatches in new inline headers must fail immediately.
if(AIVERSE_BUILD_TESTS AND AIVERSE_DESKTOP)
    add_library(aiverse_spectrafx_header_smoke OBJECT tests/spectrafx_compile_smoke.cpp)
    target_include_directories(aiverse_spectrafx_header_smoke PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_spectrafx_header_smoke PRIVATE aiverse_runtime aiverse_fx)
    add_executable(aiverse_spectrafx_contract_tests tests/spectrafx_contract_test.cpp)
    target_include_directories(aiverse_spectrafx_contract_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_spectrafx_contract_tests PRIVATE aiverse_fx)
    add_test(NAME spectrafx_contract COMMAND aiverse_spectrafx_contract_tests)
    set_tests_properties(spectrafx_contract PROPERTIES LABELS "SpectraFX")
    add_executable(aiverse_spectrafx_functional_volume_test tests/spectrafx_functional_volume_test.cpp)
    target_include_directories(aiverse_spectrafx_functional_volume_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_spectrafx_functional_volume_test PRIVATE aiverse_fx)
    # #340: ARM64 GCC Release aborts even on pre-SPATIUM main with FP
    # contraction enabled. Keep the full oracle and -O3, but use separate
    # floating-point operations for this test translation unit only.
    # This is a targeted toolchain workaround, not a proven root-cause fix.
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
       AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
        target_compile_options(aiverse_spectrafx_functional_volume_test PRIVATE
            "$<$<CONFIG:Release>:-ffp-contract=off>")
    endif()
    add_test(NAME spectrafx_functional_volume COMMAND aiverse_spectrafx_functional_volume_test)
    set_tests_properties(spectrafx_functional_volume PROPERTIES LABELS "SpectraFX")
endif()

# Actual Apple Metal GPU compute acceptance. Unlike CPU-only contract tests,
# this compiles MSL at runtime and dispatches the same evolution, depth-sort
# and compaction shaders used by HybridPlayback, then reads the GPU results.
# A runner without an available Metal device reports SKIPPED (exit 77).
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos")
    add_executable(aiverse_spectrafx_metal_gpu_test tests/spectrafx_metal_gpu.mm)
    target_include_directories(aiverse_spectrafx_metal_gpu_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_spectrafx_metal_gpu_test PRIVATE
        "-framework Metal" "-framework Foundation")
    add_test(NAME spectrafx_metal_gpu COMMAND aiverse_spectrafx_metal_gpu_test)
    set_tests_properties(spectrafx_metal_gpu PROPERTIES
        LABELS "SpectraFX;MetalGPU"
        SKIP_RETURN_CODE 77)
endif()

# Metal rasterization acceptance for the exact SpectraFX billboard MSL:
# validates source-instance lookup and alpha/additive pixel output offscreen.
# Runs independently of the previously passing compute-only MSL test.
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos")
    add_executable(aiverse_spectrafx_metal_billboard_test
        tests/spectrafx_metal_billboard.mm)
    target_include_directories(aiverse_spectrafx_metal_billboard_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_spectrafx_metal_billboard_test PRIVATE
        "-framework Metal" "-framework Foundation")
    add_test(NAME spectrafx_metal_billboard
        COMMAND aiverse_spectrafx_metal_billboard_test)
    set_tests_properties(spectrafx_metal_billboard PROPERTIES
        LABELS "SpectraFX;MetalGPU"
        SKIP_RETURN_CODE 77)
endif()

# Metal evidence parser guards against false-green suites with skipped
# hardware tests. Standard-library-only; runs on any host with Python.
if(AIVERSE_BUILD_TESTS AND Python3_Interpreter_FOUND)
    add_test(NAME spectrafx_metal_evidence_parser
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/spectrafx/test_verify_metal_ctest.py)
    set_tests_properties(spectrafx_metal_evidence_parser PROPERTIES
        LABELS "SpectraFX;Architecture")
endif()

# Portable visual evidence review of seven real P6 screenshots.
# Runs hermetic synthetic fixtures; actual screenshots are analyzed separately.
if(AIVERSE_BUILD_TESTS AND Python3_Interpreter_FOUND)
    add_test(NAME spectrafx_visual_review_parser
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/spectrafx/test_review_frames.py)
    set_tests_properties(spectrafx_visual_review_parser PROPERTIES
        LABELS "SpectraFX;TOOLS")
endif()

# Production Metal RHI acceptance: two independent offscreen camera views,
# real compute->gfx::Device draw, RGBA pixel readback and 3-in-flight resource churn.
# Explicitly compiles the production Metal backend without linking PlatformMac's main().
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos")
    add_executable(aiverse_spectrafx_metal_rhi_test
        tests/spectrafx_metal_rhi.mm engine/gfx/metal/GfxMetal.mm)
    target_include_directories(aiverse_spectrafx_metal_rhi_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(aiverse_spectrafx_metal_rhi_test PRIVATE "-fobjc-arc")
    target_link_libraries(aiverse_spectrafx_metal_rhi_test PRIVATE
        "-framework Metal" "-framework Foundation"
        "-framework QuartzCore")
    add_test(NAME spectrafx_metal_rhi COMMAND aiverse_spectrafx_metal_rhi_test)
    set_tests_properties(spectrafx_metal_rhi PROPERTIES
        LABELS "SpectraFX;MetalGPU;RHI"
        SKIP_RETURN_CODE 77)
endif()

# Pure native Editor Preview controls: pause/step, invalid JSON and failed
# revision retries. No ImGui, platform or Metal backend needed for this gate.
if(AIVERSE_BUILD_TESTS AND AIVERSE_DESKTOP)
    add_executable(aiverse_spectrafx_preview_policy_tests
        tests/spectrafx_preview_policy.cpp)
    target_include_directories(aiverse_spectrafx_preview_policy_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME spectrafx_preview_policy
        COMMAND aiverse_spectrafx_preview_policy_tests)
    set_tests_properties(spectrafx_preview_policy PROPERTIES
        LABELS "SpectraFX;EDITOR;Architecture")
endif()

# Real HybridPlayback retirement policy with a controlled Metal-capable RHI.
# This checks slot/fence ownership and reset semantics, not hardware shaders.
if(AIVERSE_BUILD_TESTS AND AIVERSE_DESKTOP)
    add_executable(aiverse_spectrafx_retirement_tests
        tests/spectrafx_retirement_test.cpp)
    target_include_directories(aiverse_spectrafx_retirement_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_spectrafx_retirement_tests PRIVATE aiverse_fx)
    add_test(NAME spectrafx_retirement COMMAND aiverse_spectrafx_retirement_tests)
    set_tests_properties(spectrafx_retirement PROPERTIES
        LABELS "SpectraFX;Architecture")
endif()

# Real Renderer3D + SpectraFxSceneHost offscreen scene acceptance. The
# platform OBJECT target supplies the production Metal backend and main();
# the fixture provides aiverseMain and creates its own tiny CAMetalLayer.
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos")
    add_executable(aiverse_spectrafx_metal_scene_test
        tests/spectrafx_metal_scene.mm $<TARGET_OBJECTS:aiverse_runtime>)
    target_include_directories(aiverse_spectrafx_metal_scene_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(aiverse_spectrafx_metal_scene_test PRIVATE "-fobjc-arc")
    target_link_libraries(aiverse_spectrafx_metal_scene_test PRIVATE
        aiverse_runtime aiverse_fx aiverse_render2d)
    add_test(NAME spectrafx_metal_scene
        COMMAND aiverse_spectrafx_metal_scene_test)
    set_tests_properties(spectrafx_metal_scene PROPERTIES
        LABELS "SpectraFX;MetalGPU;RHI;Renderer3D"
        SKIP_RETURN_CODE 77)
endif()

# Production GPU-owned allocator acceptance (Stages 110–115).
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos")
    add_executable(aiverse_spectrafx_metal_allocator_test
        tests/spectrafx_metal_allocator.mm $<TARGET_OBJECTS:aiverse_runtime>)
    target_include_directories(aiverse_spectrafx_metal_allocator_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(aiverse_spectrafx_metal_allocator_test PRIVATE "-fobjc-arc")
    target_link_libraries(aiverse_spectrafx_metal_allocator_test PRIVATE
        aiverse_runtime aiverse_fx aiverse_render2d)
    add_test(NAME spectrafx_metal_allocator COMMAND aiverse_spectrafx_metal_allocator_test)
    add_test(NAME spectrafx_metal_volumetric_scene
        COMMAND aiverse_spectrafx_metal_allocator_test --volumetric-scene)
    add_test(NAME spectrafx_metal_functional_hybrid
        COMMAND aiverse_spectrafx_metal_allocator_test --functional-hybrid)
    add_test(NAME spectrafx_metal_scene_effect_errors
        COMMAND aiverse_spectrafx_metal_allocator_test --scene-effect-errors)
    set_tests_properties(spectrafx_metal_allocator PROPERTIES
        LABELS "SpectraFX;MetalGPU;RHI" SKIP_RETURN_CODE 77 TIMEOUT 300)
    set_tests_properties(spectrafx_metal_volumetric_scene PROPERTIES
        LABELS "SpectraFX;MetalGPU;Volumetrics" SKIP_RETURN_CODE 77 TIMEOUT 300)
    set_tests_properties(spectrafx_metal_functional_hybrid PROPERTIES
        LABELS "SpectraFX;MetalGPU;Volumetrics" SKIP_RETURN_CODE 77 TIMEOUT 300)
    set_tests_properties(spectrafx_metal_scene_effect_errors PROPERTIES
        LABELS "SpectraFX;MetalGPU;Volumetrics" SKIP_RETURN_CODE 77 TIMEOUT 300)
endif()

# Data-driven entity effects shared by every host (table + presenter).
if(AIVERSE_BUILD_TESTS AND AIVERSE_DESKTOP)
    add_executable(aiverse_spectrafx_entity_effects_tests
        tests/spectrafx_entity_effects_test.cpp)
    target_include_directories(aiverse_spectrafx_entity_effects_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_spectrafx_entity_effects_tests PRIVATE aiverse_fx)
    add_test(NAME spectrafx_entity_effects COMMAND aiverse_spectrafx_entity_effects_tests)
    set_tests_properties(spectrafx_entity_effects PROPERTIES LABELS "SpectraFX")
endif()

# CPU/GPU linkage: one asset on the Metal compute kernel and on its CPU twin
# (kernel state parity, emitter image parity, particles/ms perf print).
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos")
    add_executable(aiverse_spectrafx_cpu_gpu_parity_test
        tests/spectrafx_cpu_gpu_parity.mm $<TARGET_OBJECTS:aiverse_runtime>)
    target_include_directories(aiverse_spectrafx_cpu_gpu_parity_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(aiverse_spectrafx_cpu_gpu_parity_test PRIVATE "-fobjc-arc")
    target_link_libraries(aiverse_spectrafx_cpu_gpu_parity_test PRIVATE
        aiverse_runtime aiverse_fx aiverse_render2d)
    add_test(NAME spectrafx_cpu_gpu_parity
        COMMAND aiverse_spectrafx_cpu_gpu_parity_test)
    set_tests_properties(spectrafx_cpu_gpu_parity PROPERTIES
        LABELS "SpectraFX;MetalGPU;RHI"
        SKIP_RETURN_CODE 77)
endif()

# Real TerraWeave forest render acceptance on production Apple Metal RHI.
# Unlike CPU Arbor/Flora tests, this exercises Renderer3D with actual uploaded
# BranchLOD and alpha-masked eight-view impostor models and GPU readback.
# A missing Metal device is a failure; never silently green via CTest SKIP.
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos")
    add_executable(aiverse_terraweave_metal_forest_test
        tests/terraweave_metal_forest.mm $<TARGET_OBJECTS:aiverse_runtime>)
    target_include_directories(aiverse_terraweave_metal_forest_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(aiverse_terraweave_metal_forest_test PRIVATE "-fobjc-arc")
    target_link_libraries(aiverse_terraweave_metal_forest_test PRIVATE
        aiverse_runtime aiverse_models aiverse_world aiverse_zstd_dec
        aiverse_render2d)
    add_test(NAME terraweave_metal_forest
        COMMAND aiverse_terraweave_metal_forest_test)
    set_tests_properties(terraweave_metal_forest PROPERTIES
        LABELS "TERRAWEAVE;MetalGPU;RHI;Renderer3D")
endif()

# Universal subsurface block (docs/subsurface.md) through the production Renderer3D on the real Linux GLES3
# (EGL pbuffer) and Vulkan offscreen devices: back-lit leaf, point lamp behind, wax thickness, former frames.
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "linux" AND AIVERSE_VULKAN)
    add_executable(aiverse_subsurface_frame tests/render/subsurface_frame.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_include_directories(aiverse_subsurface_frame PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_subsurface_frame PRIVATE aiverse_runtime EGL GLESv2)
    add_test(NAME subsurface_frame_gles3 COMMAND aiverse_subsurface_frame gles3)
    add_test(NAME subsurface_frame_vulkan COMMAND aiverse_subsurface_frame vulkan)
    set_tests_properties(subsurface_frame_gles3 subsurface_frame_vulkan PROPERTIES
        LABELS "Render;Material;GPU;LinuxGPU" SKIP_RETURN_CODE 77 TIMEOUT 300 RUN_SERIAL TRUE)
endif()
# Subsurface block on the CPU: presets, JSON, legacy packing, glTF extensions, graph outputs and every SUBSURFACE
# shader permutation compiled as GLSL ES 3.00 / 3.30 / Vulkan SPIR-V (MSL twin checked as text).
if(TARGET aiverse_macro_appearance_shaders_tests AND AIVERSE_VULKAN AND TARGET aiverse_glslang)
    target_compile_definitions(aiverse_macro_appearance_shaders_tests PRIVATE AIVERSE_MACRO_GLSLANG=1)
    target_link_libraries(aiverse_macro_appearance_shaders_tests PRIVATE aiverse_gfx_vulkan aiverse_glslang)
endif()
if(TARGET aiverse_macro_analytic_tests AND AIVERSE_VULKAN AND TARGET aiverse_glslang)
    target_compile_definitions(aiverse_macro_analytic_tests PRIVATE AIVERSE_MACRO_GLSLANG=1)
    target_link_libraries(aiverse_macro_analytic_tests PRIVATE aiverse_gfx_vulkan aiverse_glslang)
endif()
if(AIVERSE_BUILD_TESTS AND AIVERSE_VULKAN AND TARGET aiverse_glslang)
    add_executable(aiverse_subsurface_tests tests/render/subsurface_tests.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_include_directories(aiverse_subsurface_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_subsurface_tests PRIVATE aiverse_runtime aiverse_glslang)
    add_test(NAME subsurface COMMAND aiverse_subsurface_tests ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(subsurface PROPERTIES LABELS "Render;Material;SHADERS" TIMEOUT 300)
endif()

# Linux forest parity gate: exercise the REAL Vulkan offscreen and GLES3
# EGL-pbuffer RHI, not just Vulkan shader translation or CMake compilation.
# These use the same production Renderer3D and ArborForestAdapter as Metal.
# Each test refuses unavailable backend/driver instead of reporting SKIPPED.
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "linux" AND AIVERSE_VULKAN)
    add_executable(aiverse_terraweave_linux_forest_backends
        tests/terraweave_linux_forest_backends.cpp
        $<TARGET_OBJECTS:aiverse_runtime>)
    target_include_directories(aiverse_terraweave_linux_forest_backends
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_terraweave_linux_forest_backends PRIVATE
        aiverse_runtime aiverse_models aiverse_world aiverse_zstd_dec
        aiverse_render2d EGL GLESv2)
    add_test(NAME terraweave_vulkan_forest
        COMMAND aiverse_terraweave_linux_forest_backends vulkan)
    add_test(NAME terraweave_gles3_forest
        COMMAND aiverse_terraweave_linux_forest_backends gles3)
    if(DEFINED ENV{GITHUB_ACTIONS})
        # Mesa pbuffer does not need X11 or DRI3 on hosted Linux runners.
        set_tests_properties(terraweave_gles3_forest PROPERTIES ENVIRONMENT "EGL_PLATFORM=surfaceless")
    endif()
    set_tests_properties(terraweave_vulkan_forest terraweave_gles3_forest
        PROPERTIES LABELS "TERRAWEAVE;Renderer3D;RHI;LinuxGPU")
endif()

if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_android_gpu_exit tests/android_gpu_exit.cpp)
    target_include_directories(aiverse_android_gpu_exit PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME android_gpu_exit COMMAND aiverse_android_gpu_exit)
    add_executable(aiverse_android_input_watchdog tests/android_input_watchdog.cpp)
    target_include_directories(aiverse_android_input_watchdog PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME android_input_watchdog COMMAND aiverse_android_input_watchdog)
    add_executable(aiverse_gl_program_build_pool tests/gl_program_build_pool.cpp)
    target_include_directories(aiverse_gl_program_build_pool PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    find_package(Threads REQUIRED)
    target_link_libraries(aiverse_gl_program_build_pool PRIVATE Threads::Threads)
    add_test(NAME gl_program_build_pool COMMAND aiverse_gl_program_build_pool)
endif()

# Versioned VFX graph assets, CPU fallback, exposed parameters and live reload.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_vfx_assets_tests tests/vfx_graph_assets_test.cpp)
    target_include_directories(aiverse_vfx_assets_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_vfx_assets_tests PRIVATE aiverse_fx)
    add_test(NAME vfx_graph_assets COMMAND aiverse_vfx_assets_tests)
    set_tests_properties(vfx_graph_assets PROPERTIES LABELS "SpectraFX")
endif()

# LENS Stage 20: exercise SpriteBatch partial GPU initialization and
# failed/retried idle barriers with a fault-injecting CPU-only gfx::Device.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_object_deformation_tests tests/render/object_deformation.cpp)
    target_include_directories(aiverse_object_deformation_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_object_deformation_tests PRIVATE aiverse_runtime aiverse_game_view aiverse_content_reader)
    if(TARGET aiverse_deformed_mesh)
        add_executable(aiverse_deformation_mesh_tests tests/physics/deformation_mesh.cpp)
        target_link_libraries(aiverse_deformation_mesh_tests PRIVATE aiverse_deformed_mesh aiverse_runtime aiverse_content_reader)
        add_test(NAME deformation_mesh COMMAND aiverse_deformation_mesh_tests)
        if(AIVERSE_PLATFORM STREQUAL "macos")
            add_test(NAME deformation_mesh_metal COMMAND aiverse_deformation_mesh_tests --metal)
        endif()
    endif()
    add_test(NAME object_deformation COMMAND aiverse_object_deformation_tests)
    if(AIVERSE_PLATFORM STREQUAL "macos")
        add_test(NAME object_deformation_metal COMMAND aiverse_object_deformation_tests --metal)
    endif()
    add_executable(aiverse_lens_sprite_gpu_faults tests/render/lens_sprite_gpu_fault_injection.cpp)
    target_include_directories(aiverse_lens_sprite_gpu_faults PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_lens_sprite_gpu_faults PRIVATE aiverse_runtime aiverse_game_view aiverse_content_reader)
    add_test(NAME lens_sprite_gpu_faults COMMAND aiverse_lens_sprite_gpu_faults)
    set_tests_properties(lens_sprite_gpu_faults PROPERTIES LABELS "LENS;RHI")
    if(AIVERSE_PLATFORM STREQUAL "macos")
        add_executable(aiverse_material_technique_frame tests/render/material_technique_frame.cpp)
        add_executable(aiverse_additive_blend_frame tests/render/additive_blend_frame.cpp)
        target_link_libraries(aiverse_additive_blend_frame PRIVATE aiverse_client_runtime aiverse_fx)
        add_test(NAME additive_blend_frame COMMAND aiverse_additive_blend_frame)
        set_tests_properties(additive_blend_frame PROPERTIES LABELS "Material;SpectraFX;GPU;Metal" TIMEOUT 90 RUN_SERIAL TRUE ENVIRONMENT "AIVERSE_BACKGROUND=1")
        target_include_directories(aiverse_material_technique_frame PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_material_technique_frame PRIVATE aiverse_client_runtime)
        add_test(NAME material_technique_frame COMMAND aiverse_material_technique_frame ${CMAKE_CURRENT_SOURCE_DIR}/demos/material-techniques)
        set_tests_properties(material_technique_frame PROPERTIES LABELS "Material;GPU;Metal" SKIP_RETURN_CODE 77 TIMEOUT 90)
        add_executable(aiverse_season_cover_frame tests/render/season_cover_frame.cpp)
        target_link_libraries(aiverse_season_cover_frame PRIVATE aiverse_client_runtime aiverse_game_view)
        add_test(NAME season_cover_frame COMMAND aiverse_season_cover_frame)
        set_tests_properties(season_cover_frame PROPERTIES LABELS "TerraWeave;PHYSIS;GPU;Metal"
            SKIP_RETURN_CODE 77 TIMEOUT 120 RUN_SERIAL TRUE
            ENVIRONMENT "AIVERSE_BACKGROUND=1;AIVERSE_SEASON_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/season-cover-captures")
        # Native tile-period capture of the production terrain material function.
        add_executable(aiverse_stochastic_tile_frame tests/render/stochastic_tile_frame.cpp)
        target_include_directories(aiverse_stochastic_tile_frame PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_stochastic_tile_frame PRIVATE aiverse_client_runtime)
        add_test(NAME stochastic_tile_frame COMMAND aiverse_stochastic_tile_frame)
        set_tests_properties(stochastic_tile_frame PROPERTIES LABELS "PRISMA;TerraWeave;GPU;Metal" SKIP_RETURN_CODE 77 TIMEOUT 120
            RUN_SERIAL TRUE ENVIRONMENT "AIVERSE_BACKGROUND=1;AIVERSE_STOCHASTIC_TILE_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/stochastic-tile-captures")
        if(CMAKE_OBJCXX_COMPILER)
            add_executable(aiverse_stochastic_tile_metal_compile tests/render/stochastic_tile_metal_compile.mm)
            target_include_directories(aiverse_stochastic_tile_metal_compile PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
            target_compile_options(aiverse_stochastic_tile_metal_compile PRIVATE -fobjc-arc)
            target_link_libraries(aiverse_stochastic_tile_metal_compile PRIVATE aiverse_macro "-framework Foundation" "-framework Metal")
            add_test(NAME stochastic_tile_metal_compile COMMAND aiverse_stochastic_tile_metal_compile)
            set_tests_properties(stochastic_tile_metal_compile PROPERTIES LABELS "PRISMA;TerraWeave;SHADERS;Metal" SKIP_RETURN_CODE 77)
        endif()
        if(TARGET aiverse_modeling)
            add_executable(aiverse_model_triplanar_frame tests/render/model_triplanar_frame.cpp)
            target_link_libraries(aiverse_model_triplanar_frame PRIVATE aiverse_client_runtime aiverse_modeling)
            add_test(NAME model_triplanar_frame COMMAND aiverse_model_triplanar_frame)
            set_tests_properties(model_triplanar_frame PROPERTIES LABELS "Material;GPU;Metal" SKIP_RETURN_CODE 77 TIMEOUT 90)
        endif()
        add_executable(aiverse_prisma_compositor_metal tests/render/prisma_compositor_metal.cpp)
        target_link_libraries(aiverse_prisma_compositor_metal PRIVATE aiverse_runtime aiverse_content_reader)
        add_test(NAME prisma_compositor_metal COMMAND aiverse_prisma_compositor_metal)
        set_tests_properties(prisma_compositor_metal PROPERTIES LABELS "PRISMA;GPU;Metal" SKIP_RETURN_CODE 77 TIMEOUT 90)
        add_executable(aiverse_bsp_metal_frame tests/render/quake3_bsp_frame.cpp)
        target_include_directories(aiverse_bsp_metal_frame PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_bsp_metal_frame PRIVATE aiverse_runtime aiverse_content_reader)
        add_test(NAME quake3_bsp_frame COMMAND aiverse_bsp_metal_frame)
        set_tests_properties(quake3_bsp_frame PROPERTIES LABELS "BSP;GPU;Metal" SKIP_RETURN_CODE 77 TIMEOUT 120)
        add_executable(aiverse_lens_metal_frame tests/render/lens_metal_frame.cpp)
        target_include_directories(aiverse_lens_metal_frame PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_lens_metal_frame PRIVATE aiverse_runtime aiverse_game_view aiverse_content_reader)
        add_test(NAME lens_metal_frame COMMAND aiverse_lens_metal_frame)
        set_tests_properties(lens_metal_frame PROPERTIES LABELS "LENS;GPU;Metal" SKIP_RETURN_CODE 77 TIMEOUT 90)
    endif()
endif()

# SpectraFX graph CRUD is shared by the GUI Workspace and standalone MCP server.
# It is deliberately independent of RTS/FPS and reuses the CPU EffectDef compiler.
if(TARGET aiverse_editor_core)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/SpectraGraphOps.cpp)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/SpectraFunctionOps.cpp)
endif()
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_editor_core)
    add_executable(aiverse_vfx_ops_tests tests/vfx_graph_ops_test.cpp)
    target_include_directories(aiverse_vfx_ops_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_vfx_ops_tests PRIVATE aiverse_editor_core aiverse_fx aiverse_zstd_dec)
    add_test(NAME vfx_graph_ops COMMAND aiverse_vfx_ops_tests)
    set_tests_properties(vfx_graph_ops PROPERTIES LABELS "SpectraFX")
endif()

# Stage 44 — pure C++20 SPFX-V2 checkpoint/ZIP/privacy diagnostics, no GPU.
# Keep this test runnable on headless Linux and macOS without Metal hardware.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_vfx_spfx_diagnostics_test
        tests/vfx_spfx_diagnostics_test.cpp)
    target_include_directories(aiverse_vfx_spfx_diagnostics_test
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    aiverse_keep_test_asserts(aiverse_vfx_spfx_diagnostics_test)
    add_test(NAME vfx_spfx_diagnostics
        COMMAND aiverse_vfx_spfx_diagnostics_test)
    set_tests_properties(vfx_spfx_diagnostics
        PROPERTIES LABELS "SpectraFX")
endif()

# SpectraFX GPU backend policy and legacy CPU fallback must be testable headlessly.
# A separate Metal device smoke test is still required for actual compute/draw QA.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_vfx_gpu_tests tests/vfx_gpu_backend_test.cpp)
    target_include_directories(aiverse_vfx_gpu_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_vfx_gpu_tests PRIVATE aiverse_fx)
    add_test(NAME vfx_gpu_backend COMMAND aiverse_vfx_gpu_tests)
    set_tests_properties(vfx_gpu_backend PROPERTIES LABELS "SpectraFX")
    if(TARGET aiverse_gfx_vulkan)
        add_executable(aiverse_spectrafx_vulkan_allocator_test tests/spectrafx_vulkan_allocator.cpp)
        target_include_directories(aiverse_spectrafx_vulkan_allocator_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_spectrafx_vulkan_allocator_test PRIVATE aiverse_fx aiverse_gfx_vulkan)
        add_test(NAME spectrafx_vulkan_allocator COMMAND aiverse_spectrafx_vulkan_allocator_test)
        set_tests_properties(spectrafx_vulkan_allocator PROPERTIES LABELS "SpectraFX;VulkanGPU;RHI" SKIP_RETURN_CODE 77 TIMEOUT 300)
    endif()
endif()

# PHYSIS authoritative environment simulation is independent of all genre modules.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physis_core_test tests/physis_core_test.cpp)
    target_link_libraries(aiverse_physis_core_test PRIVATE aiverse_engine)
    add_test(NAME physis_core COMMAND aiverse_physis_core_test)
    set_tests_properties(physis_core PROPERTIES LABELS "PHYSIS")
endif()

# PHYSIS Stage 2: independent climate zones and weather fronts.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physis_climate_test tests/physis_climate_test.cpp)
    target_link_libraries(aiverse_physis_climate_test PRIVATE aiverse_engine)
    add_test(NAME physis_climate COMMAND aiverse_physis_climate_test)
    set_tests_properties(physis_climate PROPERTIES LABELS "PHYSIS")
endif()

# PHYSIS Stage 3: material-specific accumulation / read-only environmental responses.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physis_environment_test tests/physis_environment_test.cpp)
    target_link_libraries(aiverse_physis_environment_test PRIVATE aiverse_engine)
    add_test(NAME physis_environment COMMAND aiverse_physis_environment_test)
    set_tests_properties(physis_environment PROPERTIES LABELS "PHYSIS")
    add_executable(aiverse_physis_snowpack_test tests/physis_snowpack_test.cpp)
    target_link_libraries(aiverse_physis_snowpack_test PRIVATE aiverse_engine)
    add_test(NAME physis_snowpack COMMAND aiverse_physis_snowpack_test)
    set_tests_properties(physis_snowpack PROPERTIES LABELS "PHYSIS;PERSISTENCE;TerraWeave;MACRO")
    add_executable(aiverse_physis_snowpack_model_test tests/physis_snowpack_model_test.cpp)
    target_include_directories(aiverse_physis_snowpack_model_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME physis_snowpack_model COMMAND aiverse_physis_snowpack_model_test)
    set_tests_properties(physis_snowpack_model PROPERTIES LABELS "PHYSIS;MACRO")
    add_executable(aiverse_physis_area_snowpack_test tests/physis_area_snowpack_test.cpp)
    target_include_directories(aiverse_physis_area_snowpack_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME physis_area_snowpack COMMAND aiverse_physis_area_snowpack_test)
    set_tests_properties(physis_area_snowpack PROPERTIES LABELS "PHYSIS;MACRO")
    # Link the actual shared canonical sphere topology without a genre host.
    add_executable(aiverse_physis_planet_snowpack_test tests/physis_planet_snowpack_test.cpp
        engine/game/Surface.cpp)
    target_link_libraries(aiverse_physis_planet_snowpack_test PRIVATE aiverse_engine)
    add_test(NAME physis_planet_snowpack COMMAND aiverse_physis_planet_snowpack_test)
    set_tests_properties(physis_planet_snowpack PROPERTIES LABELS "PHYSIS;PERSISTENCE;TerraWeave;MACRO")
    add_executable(aiverse_terraweave_snow_lattice_test tests/terraweave_snow_lattice_test.cpp)
    target_include_directories(aiverse_terraweave_snow_lattice_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME terraweave_snow_lattice COMMAND aiverse_terraweave_snow_lattice_test)
    set_tests_properties(terraweave_snow_lattice PROPERTIES LABELS "TerraWeave;MACRO")
    add_executable(aiverse_physis_snow_contact_model_test tests/physis_snow_contact_model_test.cpp)
    target_include_directories(aiverse_physis_snow_contact_model_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME physis_snow_contact_model COMMAND aiverse_physis_snow_contact_model_test)
    set_tests_properties(physis_snow_contact_model PROPERTIES LABELS "PHYSIS;TerraWeave;MACRO")
    add_executable(aiverse_physis_snow_contacts_test tests/physis_snow_contacts_test.cpp
        engine/game/Surface.cpp)
    target_link_libraries(aiverse_physis_snow_contacts_test PRIVATE aiverse_engine)
    add_test(NAME physis_snow_contacts COMMAND aiverse_physis_snow_contacts_test)
    set_tests_properties(physis_snow_contacts PROPERTIES LABELS "PHYSIS;PERSISTENCE;TerraWeave;MACRO")
    add_executable(aiverse_physis_snow_native_policy_test tests/physis_snow_native_policy_test.cpp)
    target_include_directories(aiverse_physis_snow_native_policy_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME physis_snow_native_policy COMMAND aiverse_physis_snow_native_policy_test)
    set_tests_properties(physis_snow_native_policy PROPERTIES LABELS "PHYSIS;TerraWeave;MACRO")
    add_executable(aiverse_terraweave_snow_refinement_test tests/terraweave_snow_refinement_test.cpp)
    target_include_directories(aiverse_terraweave_snow_refinement_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME terraweave_snow_refinement COMMAND aiverse_terraweave_snow_refinement_test)
    set_tests_properties(terraweave_snow_refinement PROPERTIES LABELS "TerraWeave;PHYSIS;MACRO")
    add_executable(aiverse_terraweave_planet_snow_tracks_test tests/terraweave_planet_snow_tracks_test.cpp)
    target_include_directories(aiverse_terraweave_planet_snow_tracks_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME terraweave_planet_snow_tracks COMMAND aiverse_terraweave_planet_snow_tracks_test)
    set_tests_properties(terraweave_planet_snow_tracks PROPERTIES LABELS "TerraWeave;PHYSIS;MACRO")
    add_executable(aiverse_terraweave_planet_snow_mesh_test tests/terraweave_planet_snow_mesh_test.cpp)
    target_include_directories(aiverse_terraweave_planet_snow_mesh_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME terraweave_planet_snow_mesh COMMAND aiverse_terraweave_planet_snow_mesh_test)
    set_tests_properties(terraweave_planet_snow_mesh PROPERTIES LABELS "TerraWeave;PHYSIS;MACRO")
    add_executable(aiverse_terraweave_planet_snow_region_test tests/terraweave_planet_snow_region_test.cpp)
    target_include_directories(aiverse_terraweave_planet_snow_region_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME terraweave_planet_snow_region COMMAND aiverse_terraweave_planet_snow_region_test)
    set_tests_properties(terraweave_planet_snow_region PROPERTIES LABELS "TerraWeave;PHYSIS;MACRO")
    add_executable(aiverse_planet_snow_optical_weight_test tests/planet_snow_optical_weight_test.cpp)
    target_include_directories(aiverse_planet_snow_optical_weight_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME planet_snow_optical_weight COMMAND aiverse_planet_snow_optical_weight_test)
    set_tests_properties(planet_snow_optical_weight PROPERTIES LABELS "TerraWeave;MACRO")
    add_executable(aiverse_planet_snow_gi_publication_test tests/planet_snow_gi_publication_test.cpp)
    target_link_libraries(aiverse_planet_snow_gi_publication_test PRIVATE aiverse_game aiverse_world)
    add_test(NAME planet_snow_gi_publication COMMAND aiverse_planet_snow_gi_publication_test)
    set_tests_properties(planet_snow_gi_publication PROPERTIES LABELS "TerraWeave;MACRO;LumaWeave")
    add_executable(aiverse_planet_snow_leaf_publication tests/render/planet_snow_leaf_publication.cpp)
    target_include_directories(aiverse_planet_snow_leaf_publication PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_planet_snow_leaf_publication PRIVATE aiverse_runtime aiverse_game_view aiverse_content_reader)
    add_test(NAME planet_snow_leaf_publication COMMAND aiverse_planet_snow_leaf_publication)
    set_tests_properties(planet_snow_leaf_publication PROPERTIES LABELS "TerraWeave;MACRO;Renderer3D;RHI")
    if(TARGET AIVERSE::physics)
        add_executable(aiverse_physis_snow_box3d_test tests/physis_snow_box3d_test.cpp
            engine/game/Surface.cpp)
        target_link_libraries(aiverse_physis_snow_box3d_test PRIVATE aiverse_engine AIVERSE::physics)
        add_test(NAME physis_snow_box3d COMMAND aiverse_physis_snow_box3d_test)
        set_tests_properties(physis_snow_box3d PROPERTIES LABELS "PHYSIS;TerraWeave;MACRO;Box3D")
        add_executable(aiverse_terraweave_planet_snow_collision_test
            tests/terraweave_planet_snow_collision_test.cpp engine/game/Surface.cpp)
        target_include_directories(aiverse_terraweave_planet_snow_collision_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
        target_link_libraries(aiverse_terraweave_planet_snow_collision_test PRIVATE aiverse_engine AIVERSE::physics)
        add_test(NAME terraweave_planet_snow_collision COMMAND aiverse_terraweave_planet_snow_collision_test)
        set_tests_properties(terraweave_planet_snow_collision PROPERTIES LABELS "PHYSIS;TerraWeave;MACRO;Box3D")
    endif()
endif()

# PHYSIS Stage 4: deterministic disaster overlays, no game genre dependencies.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physis_disasters_test tests/physis_disasters_test.cpp)
    target_link_libraries(aiverse_physis_disasters_test PRIVATE aiverse_engine)
    add_test(NAME physis_disasters COMMAND aiverse_physis_disasters_test)
    set_tests_properties(physis_disasters PROPERTIES LABELS "PHYSIS")
endif()

# PHYSIS Stage 5: generic Simulation tick, Archive persistence, headless view snapshots.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physis_integration_test tests/physis_integration_test.cpp)
    target_link_libraries(aiverse_physis_integration_test PRIVATE aiverse_engine)
    add_test(NAME physis_integration COMMAND aiverse_physis_integration_test)
    set_tests_properties(physis_integration PROPERTIES LABELS "PHYSIS")
    # Stage 78: PHYSIS per-entity nature contacts and NEREID canonical
    # water samples coexist on one genre-independent authoritative World.
    add_executable(aiverse_physis_nereid_contacts_test
        tests/physis_nereid_nature_contacts_test.cpp)
    target_link_libraries(aiverse_physis_nereid_contacts_test PRIVATE
        aiverse_engine AIVERSE::lib_nereid_water)
    add_test(NAME physis_nereid_contacts COMMAND
        aiverse_physis_nereid_contacts_test)
    set_tests_properties(physis_nereid_contacts PROPERTIES LABELS
        "PHYSIS;NEREID;ECS")
    # Stage 79: structural load/fracture exposure reuses PHYSIS force output
    # and nature contacts, without runtime Box3D/TerraWeave dependency.
    add_executable(aiverse_physis_nature_stress_test
        tests/physis_nature_stress_test.cpp)
    target_link_libraries(aiverse_physis_nature_stress_test PRIVATE aiverse_engine)
    add_test(NAME physis_nature_stress COMMAND aiverse_physis_nature_stress_test)
    set_tests_properties(physis_nature_stress PROPERTIES LABELS "PHYSIS;ECS")
    # Stage 82: durable, deduplicated host fracture event handoff.
    # PHYSIS never owns TerraWeave/Box3D physics bodies.
    add_executable(aiverse_physis_fracture_outbox_test
        tests/physis_fracture_outbox_test.cpp)
    target_link_libraries(aiverse_physis_fracture_outbox_test PRIVATE aiverse_engine)
    add_test(NAME physis_fracture_outbox COMMAND aiverse_physis_fracture_outbox_test)
    set_tests_properties(physis_fracture_outbox PROPERTIES LABELS "PHYSIS;ECS;PERSISTENCE")
    # Stage 87: host-owned root binding and fall ledger persist independently
    # of the TerraWeave branch. The REAL Box3D bridge is optional until Terra
    # headers have been integrated by the respective owning agent.
    add_executable(aiverse_physis_nature_fall_host_test
        tests/physis_nature_fall_host_test.cpp)
    target_link_libraries(aiverse_physis_nature_fall_host_test PRIVATE aiverse_engine)
    add_test(NAME physis_nature_fall_host COMMAND aiverse_physis_nature_fall_host_test)
    set_tests_properties(physis_nature_fall_host PROPERTIES
        LABELS "PHYSIS;ECS;PERSISTENCE")
endif()

# Stage 87 real cross-system test is deliberately opt-in only once the
# separate TerraWeave branch has been integrated into the SAME checkout.
# PHYSIS-only branches must neither copy TerraWeave's source nor build a stub
# claiming to test the actual Box3D falling plant implementation.
if(AIVERSE_BUILD_TESTS AND AIVERSE_ENABLE_PHYSICS AND
   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/engine/world/TerraWeaveRootEvents.h" AND
   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/engine/world/TerraWeaveFallenPhysics.h" AND
   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/engine/world/TerraWeaveEcsAuthority.h" AND
   TARGET aiverse_physics)
    add_executable(aiverse_physis_terraweave_fall_bridge_test
        tests/physis_terraweave_fall_bridge_test.cpp)
    # TerraWeaveEcsAuthority.h transitively reads the NEREID shoreline
    # policy through TerraWeaveNereidSoilBridge.h. AIVERSE::lib_nereid_water
    # exports libraries/include for "engine/world/nereid/NereidErosion.h".
    # Do not compensate with a global compiler include path.
    target_link_libraries(aiverse_physis_terraweave_fall_bridge_test PRIVATE
        aiverse_engine aiverse_physics aiverse_models aiverse_zstd_dec
        AIVERSE::lib_nereid_water)
    add_test(NAME physis_terraweave_fall_bridge
        COMMAND aiverse_physis_terraweave_fall_bridge_test)
    set_tests_properties(physis_terraweave_fall_bridge PROPERTIES
        LABELS "PHYSIS;TERRAWEAVE;PHYSICS;ECS")
endif()

# PHYSIS Stage 8: deterministic spatial wind and seeded gust volumes.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physis_wind_test tests/physis_wind_test.cpp)
    target_link_libraries(aiverse_physis_wind_test PRIVATE aiverse_engine)
    add_test(NAME physis_wind COMMAND aiverse_physis_wind_test)
    set_tests_properties(physis_wind PROPERTIES LABELS "PHYSIS")
endif()

# PHYSIS Stage 9: composable fixed-point gravity policy, independent of Box3D.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physis_gravity_test tests/physis_gravity_test.cpp)
    target_link_libraries(aiverse_physis_gravity_test PRIVATE aiverse_engine)
    add_test(NAME physis_gravity COMMAND aiverse_physis_gravity_test)
    set_tests_properties(physis_gravity PROPERTIES LABELS "PHYSIS")
endif()

# PHYSIS Stage 10: ECS hurricane/tornado forcing, moving tracks and weather coupling.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physis_storm_test tests/physis_storm_test.cpp)
    target_link_libraries(aiverse_physis_storm_test PRIVATE aiverse_engine)
    add_test(NAME physis_storm COMMAND aiverse_physis_storm_test)
    set_tests_properties(physis_storm PROPERTIES LABELS "PHYSIS")
endif()

# PHYSIS Stage 11: CPU ECS force outputs and optional Box3D Scene integration.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physis_forces_test tests/physis_forces_test.cpp)
    target_link_libraries(aiverse_physis_forces_test PRIVATE aiverse_engine)
    add_test(NAME physis_forces COMMAND aiverse_physis_forces_test)
    set_tests_properties(physis_forces PROPERTIES LABELS "PHYSIS")
    if(AIVERSE_ENABLE_PHYSICS)
        add_executable(aiverse_physis_box3d_test tests/physis_box3d_test.cpp)
        target_link_libraries(aiverse_physis_box3d_test PRIVATE AIVERSE::physics)
        add_test(NAME physis_box3d COMMAND aiverse_physis_box3d_test)
        set_tests_properties(physis_box3d PROPERTIES LABELS "PHYSIS;PHYSICS")
    endif()
endif()

# PHYSIS Stage 13: unified immutable NatureFieldSample for native consumers.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physis_presentation_test tests/physis_presentation_test.cpp)
    target_link_libraries(aiverse_physis_presentation_test PRIVATE aiverse_engine)
    add_test(NAME physis_presentation COMMAND aiverse_physis_presentation_test)
    set_tests_properties(physis_presentation PROPERTIES LABELS "PHYSIS")
    add_executable(aiverse_physis_nature_presentation_test tests/physis_nature_presentation_test.cpp)
    target_link_libraries(aiverse_physis_nature_presentation_test PRIVATE aiverse_engine)
    add_test(NAME physis_nature_presentation COMMAND aiverse_physis_nature_presentation_test)
    set_tests_properties(physis_nature_presentation PROPERTIES LABELS "PHYSIS")
    # Parallel grid passes: bit-identical to serial for every lane count;
    # `aiverse_physis_parallel_test bench 1024 10` prints the speedup.
    add_executable(aiverse_physis_parallel_test tests/physis_parallel_test.cpp)
    target_link_libraries(aiverse_physis_parallel_test PRIVATE aiverse_engine)
    add_test(NAME physis_parallel COMMAND aiverse_physis_parallel_test)
    set_tests_properties(physis_parallel PROPERTIES LABELS "PHYSIS")
    add_executable(aiverse_physis_streaming_test tests/physis_streaming_test.cpp)
    target_link_libraries(aiverse_physis_streaming_test PRIVATE aiverse_engine)
    add_test(NAME physis_streaming COMMAND aiverse_physis_streaming_test)
    set_tests_properties(physis_streaming PROPERTIES LABELS "PHYSIS;PERSISTENCE")
    if(AIVERSE_SIM_PHYSIS)
        # Map-data install for any GameModule + presentation config/wind adapters.
        add_executable(aiverse_physis_nature_runtime_test tests/physis_nature_runtime_test.cpp)
        target_link_libraries(aiverse_physis_nature_runtime_test PRIVATE aiverse_engine)
        add_test(NAME physis_nature_runtime COMMAND aiverse_physis_nature_runtime_test)
        set_tests_properties(physis_nature_runtime PROPERTIES LABELS "PHYSIS;TERRAWEAVE;NEREID")
        # Tornadoes: path, life, wind, fire, debris, carried objects, host damage,
        # map install, save/load and checksums (engine/physis/PhysisTornado.h).
        add_executable(aiverse_physis_tornado_test tests/physis_tornado_test.cpp)
        target_link_libraries(aiverse_physis_tornado_test PRIVATE aiverse_engine)
        add_test(NAME physis_tornado COMMAND aiverse_physis_tornado_test)
        set_tests_properties(physis_tornado PROPERTIES LABELS "PHYSIS;PERSISTENCE")
        # Fire whirl, water / waterspouts, ground scour (PhysisTornadoNature.h).
        add_executable(aiverse_physis_firestorm_test tests/physis_firestorm_test.cpp)
        target_link_libraries(aiverse_physis_firestorm_test PRIVATE aiverse_engine)
        add_test(NAME physis_firestorm COMMAND aiverse_physis_firestorm_test)
        set_tests_properties(physis_firestorm PROPERTIES LABELS "PHYSIS;PERSISTENCE")
    endif()
    if(TARGET aiverse_fx AND TARGET aiverse_audio AND TARGET aiverse_models)
        # PHYSIS -> SpectraFX / audio planners and TerraWeave grass overlay
        # (CPU only; no device, no audio hardware).
        add_executable(aiverse_physis_nature_cues_test tests/physis_nature_cues_test.cpp)
        target_link_libraries(aiverse_physis_nature_cues_test PRIVATE
            aiverse_engine aiverse_fx aiverse_audio aiverse_models aiverse_zstd_dec)
        add_test(NAME physis_nature_cues COMMAND aiverse_physis_nature_cues_test)
        set_tests_properties(physis_nature_cues PROPERTIES LABELS "PHYSIS;TERRAWEAVE;VFX;AUDIO")
        add_executable(aiverse_physis_tornado_cues_test tests/physis_tornado_cues_test.cpp)
        target_link_libraries(aiverse_physis_tornado_cues_test PRIVATE
            aiverse_engine aiverse_fx aiverse_audio aiverse_models aiverse_zstd_dec)
        add_test(NAME physis_tornado_cues COMMAND aiverse_physis_tornado_cues_test)
        set_tests_properties(physis_tornado_cues PROPERTIES LABELS "PHYSIS;VFX;AUDIO")
    endif()
endif()

# PHYSIS Stage 14: genre-neutral read-only diagnostics for editor/host overlays.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physis_diagnostics_test tests/physis_diagnostics_test.cpp)
    target_link_libraries(aiverse_physis_diagnostics_test PRIVATE aiverse_engine)
    add_test(NAME physis_diagnostics COMMAND aiverse_physis_diagnostics_test)
    set_tests_properties(physis_diagnostics PROPERTIES LABELS "PHYSIS")
endif()

# PHYSIS Stage 16: transient snapshot-backed spatial broadphase, bit-exact parity.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physis_spatial_index_test tests/physis_spatial_index_test.cpp)
    target_link_libraries(aiverse_physis_spatial_index_test PRIVATE aiverse_engine)
    add_test(NAME physis_spatial_index COMMAND aiverse_physis_spatial_index_test)
    set_tests_properties(physis_spatial_index PROPERTIES LABELS "PHYSIS")
endif()

# PHYSIS Stage 17: renderer-independent heatmap palette and editor preview fixture.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physis_editor_view_test tests/physis_editor_view_test.cpp)
    target_link_libraries(aiverse_physis_editor_view_test PRIVATE aiverse_engine)
    add_test(NAME physis_editor_view COMMAND aiverse_physis_editor_view_test)
    set_tests_properties(physis_editor_view PROPERTIES LABELS "PHYSIS")
endif()

# PHYSIS Stage 18: projected debug geometry and atomic map-document Inspector
# authoring. The authoring test needs the existing editor_core/MapDoc library;
# geometry remains engine-only and is built in all headless PHYSIS test jobs.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physis_scene_geometry_test tests/physis_scene_geometry_test.cpp)
    target_link_libraries(aiverse_physis_scene_geometry_test PRIVATE aiverse_engine)
    add_test(NAME physis_scene_geometry COMMAND aiverse_physis_scene_geometry_test)
    set_tests_properties(physis_scene_geometry PROPERTIES LABELS "PHYSIS")
    add_executable(aiverse_physis_project_config_test tests/physis_project_config_test.cpp)
    target_link_libraries(aiverse_physis_project_config_test PRIVATE aiverse_engine)
    add_test(NAME physis_project_config COMMAND aiverse_physis_project_config_test)
    set_tests_properties(physis_project_config PROPERTIES LABELS "PHYSIS")

    if(TARGET aiverse_editor_core)
        add_executable(aiverse_physis_authoring_test tests/physis_authoring_test.cpp)
        target_link_libraries(aiverse_physis_authoring_test PRIVATE aiverse_editor_core)
        add_test(NAME physis_authoring COMMAND aiverse_physis_authoring_test)
        set_tests_properties(physis_authoring PROPERTIES LABELS "PHYSIS;EDITOR")
        if(TARGET aiverse_fx AND TARGET aiverse_audio AND TARGET aiverse_models)
            # Editor «Живая природа»: private preview World, ignition, live read-only.
            add_executable(aiverse_physis_nature_preview_test tests/physis_nature_preview_test.cpp)
            target_link_libraries(aiverse_physis_nature_preview_test PRIVATE
                aiverse_editor_core aiverse_fx aiverse_audio aiverse_models aiverse_zstd_dec)
            add_test(NAME physis_nature_preview COMMAND aiverse_physis_nature_preview_test)
            set_tests_properties(physis_nature_preview PROPERTIES LABELS "PHYSIS;EDITOR;VFX")
        endif()
        if(TARGET aiversemcp AND Python3_Interpreter_FOUND)
            add_test(NAME physis_mcp COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/physis_mcp_smoke.py
                $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
            set_tests_properties(physis_mcp PROPERTIES LABELS "PHYSIS;EDITOR;MCP" TIMEOUT 30)
        endif()
    endif()
endif()

# PHYSIS Stage 49: independent POSIX journal path/fd regression.
# Deliberately compiles without ECS/net/Box3D to prove the low-level I/O ABI.
if(AIVERSE_BUILD_TESTS AND UNIX AND NOT EMSCRIPTEN)
    add_executable(aiverse_physis_journal_posix_io_test
        tests/physis_journal_posix_io_test.cpp)
    target_include_directories(aiverse_physis_journal_posix_io_test
        PRIVATE "${CMAKE_SOURCE_DIR}")
    add_test(NAME physis_journal_posix_io
        COMMAND aiverse_physis_journal_posix_io_test)
    set_tests_properties(physis_journal_posix_io
        PROPERTIES LABELS "PHYSIS;PERSISTENCE;SECURITY")
    # Stage 54: exercise the real lock + pinned I/O headers together,
    # without linking ECS, networking or the editor.
    add_executable(aiverse_physis_journal_locked_io_test
        tests/physis_journal_locked_io_test.cpp)
    target_include_directories(aiverse_physis_journal_locked_io_test
        PRIVATE "${CMAKE_SOURCE_DIR}")
    target_compile_features(aiverse_physis_journal_locked_io_test
        PRIVATE cxx_std_20)
    add_test(NAME physis_journal_locked_io
        COMMAND aiverse_physis_journal_locked_io_test)
    set_tests_properties(physis_journal_locked_io
        PROPERTIES LABELS "PHYSIS;PERSISTENCE;SECURITY")
    # Stage 59: real fork/SIGKILL crash recovery with the pinned journal.
    add_executable(aiverse_physis_journal_crash_recovery_test
        tests/physis_journal_crash_recovery_test.cpp)
    target_include_directories(aiverse_physis_journal_crash_recovery_test
        PRIVATE "${CMAKE_SOURCE_DIR}")
    target_compile_features(aiverse_physis_journal_crash_recovery_test
        PRIVATE cxx_std_20)
    add_test(NAME physis_journal_crash_recovery
        COMMAND aiverse_physis_journal_crash_recovery_test)
    set_tests_properties(physis_journal_crash_recovery
        PROPERTIES LABELS "PHYSIS;PERSISTENCE;SECURITY")
endif()

# PHYSIS Stage 19: deterministic authored field assets and editor Move gizmo
# transaction contracts. No genre module dependency; authoring uses MapDoc.
if(AIVERSE_BUILD_TESTS)
    # Stage 23: native field registry and tick-boundary command reconciliation.
    # Stage 24: editor command gateway and authenticated server ingress.
    # Stage 25: remote edit protocol over existing reliable net::Conn.
    # Stage 26: native loopback admin endpoint and durable journal checks.
    add_executable(aiverse_physis_admin_journal_test tests/physis_admin_journal_test.cpp)
    target_link_libraries(aiverse_physis_admin_journal_test PRIVATE aiverse_net)
    add_test(NAME physis_admin_journal COMMAND aiverse_physis_admin_journal_test)
    set_tests_properties(physis_admin_journal PROPERTIES LABELS "PHYSIS;NETWORK;PERSISTENCE")
    add_executable(aiverse_physis_remote_edit_test tests/physis_remote_edit_test.cpp)
    target_link_libraries(aiverse_physis_remote_edit_test PRIVATE aiverse_net)
    add_test(NAME physis_remote_edit COMMAND aiverse_physis_remote_edit_test)
    set_tests_properties(physis_remote_edit PROPERTIES LABELS "PHYSIS;NETWORK")
    add_executable(aiverse_physis_live_edit_test tests/physis_live_edit_test.cpp)
    target_link_libraries(aiverse_physis_live_edit_test PRIVATE aiverse_engine)
    add_test(NAME physis_live_edit COMMAND aiverse_physis_live_edit_test)
    set_tests_properties(physis_live_edit PROPERTIES LABELS "PHYSIS;EDITOR")
    add_executable(aiverse_physis_field_runtime_test tests/physis_field_runtime_test.cpp)
    target_link_libraries(aiverse_physis_field_runtime_test PRIVATE aiverse_engine)
    add_test(NAME physis_field_runtime COMMAND aiverse_physis_field_runtime_test)
    set_tests_properties(physis_field_runtime PROPERTIES LABELS "PHYSIS")
    add_executable(aiverse_physis_field_assets_test tests/physis_field_assets_test.cpp)
    target_link_libraries(aiverse_physis_field_assets_test PRIVATE aiverse_engine)
    add_test(NAME physis_field_assets COMMAND aiverse_physis_field_assets_test)
    set_tests_properties(physis_field_assets PROPERTIES LABELS "PHYSIS")
    if(TARGET aiverse_editor_core)
        add_executable(aiverse_physis_field_authoring_test tests/physis_field_authoring_test.cpp)
        target_link_libraries(aiverse_physis_field_authoring_test PRIVATE aiverse_editor_core)
        add_test(NAME physis_field_authoring COMMAND aiverse_physis_field_authoring_test)
        set_tests_properties(physis_field_authoring PROPERTIES LABELS "PHYSIS;EDITOR")
    endif()
endif()

# TerraWeave genre-independent deterministic terrain/biome/foliage core.
# Header-only engine/world API: also usable from native project modules.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    # Reproduce duplicate header identity even on filesystems where pragma
    # once normally succeeds: include both the real header and a separate
    # copy. No graphics API or GPU required.
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/engine/gfx/Gfx.h"
        "${CMAKE_CURRENT_BINARY_DIR}/aiverse-gfx-header-alias/Gfx.h" COPYONLY)
    add_executable(aiverse_gfx_header_include_guard_test tests/render/gfx_header_include_guard.cpp)
    target_include_directories(aiverse_gfx_header_include_guard_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/engine/gfx"
        "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_features(aiverse_gfx_header_include_guard_test PRIVATE cxx_std_20)
    add_test(NAME gfx_header_include_guard COMMAND aiverse_gfx_header_include_guard_test)
    set_tests_properties(gfx_header_include_guard PROPERTIES LABELS "RHI")
    # Shared GPU timing service: hardware-free deterministic fan-out test.
    add_executable(aiverse_gpu_timing_router_test tests/gpu_timing_router_test.cpp)
    target_include_directories(aiverse_gpu_timing_router_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    aiverse_keep_test_asserts(aiverse_gpu_timing_router_test)
    add_test(NAME gpu_timing_router COMMAND aiverse_gpu_timing_router_test)
    # Sparse editor terrain is genre independent: click-to-create, shared
    # height borders, camera-dependent visual LOD and flat 4-vertex quad.
    # Colliders remain based on the normal fixed-resolution TerrainPatch.
    if(TARGET aiverse_editor_core)
        add_executable(aiverse_terraweave_sparse_editor_test
            tests/terraweave_sparse_editor_test.cpp)
        target_link_libraries(aiverse_terraweave_sparse_editor_test PRIVATE
            aiverse_editor_core)
        add_test(NAME terraweave_sparse_editor
            COMMAND aiverse_terraweave_sparse_editor_test)
        set_tests_properties(terraweave_sparse_editor PROPERTIES
            LABELS "TERRAWEAVE;EDITOR")
    endif()
    add_executable(aiverse_terraweave_sparse_authoring_lod_test
        tests/terraweave_sparse_authoring_lod_test.cpp)
    target_link_libraries(aiverse_terraweave_sparse_authoring_lod_test PRIVATE
        aiverse_engine aiverse_models aiverse_world aiverse_zstd_dec Threads::Threads)
    aiverse_keep_test_asserts(aiverse_terraweave_sparse_authoring_lod_test)
    add_test(NAME terraweave_sparse_authoring_lod
        COMMAND aiverse_terraweave_sparse_authoring_lod_test)
    set_tests_properties(terraweave_sparse_authoring_lod PROPERTIES
        LABELS "TERRAWEAVE;EDITOR;Renderer3D")

    add_executable(aiverse_terraweave_test tests/terraweave_test.cpp)
    target_link_libraries(aiverse_terraweave_test PRIVATE aiverse_engine Threads::Threads)
    aiverse_keep_test_asserts(aiverse_terraweave_test)
    add_test(NAME terraweave COMMAND aiverse_terraweave_test)
    # Stage70 sparse 4m per-NEREID-body nutrient and v2 archive migration.
    # Source fixtures authored; first real C++ compile/CTest owned by QA.
    add_executable(aiverse_terraweave_micro_nutrient_test
        tests/terraweave_micro_nutrient_test.cpp)
    target_link_libraries(aiverse_terraweave_micro_nutrient_test PRIVATE
        aiverse_engine Threads::Threads)
    aiverse_keep_test_asserts(aiverse_terraweave_micro_nutrient_test)
    add_test(NAME terraweave_micro_nutrient
        COMMAND aiverse_terraweave_micro_nutrient_test)
    # Stage70 targeted sustained nutrient conservation / v3 replay. Distinct
    # from the full real PHYSIS+NEREID+Box3D ECS bridge integration test.
    add_executable(aiverse_terraweave_stage70_sustained_test
        tests/terraweave_stage70_sustained_test.cpp)
    target_link_libraries(aiverse_terraweave_stage70_sustained_test PRIVATE
        aiverse_engine Threads::Threads)
    aiverse_keep_test_asserts(aiverse_terraweave_stage70_sustained_test)
    add_test(NAME terraweave_stage70_sustained
        COMMAND aiverse_terraweave_stage70_sustained_test)
    set_tests_properties(terraweave_stage70_sustained PROPERTIES
        LABELS "TERRAWEAVE;PERSISTENCE")
    # Native headers must compile together: ECS, NEREID, 4m nutrient
    # adapters and optional PHYSIS weather without that feature branch.
    add_executable(aiverse_terraweave_native_micro_compile_test
        tests/terraweave_native_micro_compile_test.cpp)
    target_include_directories(aiverse_terraweave_native_micro_compile_test
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
    target_link_libraries(aiverse_terraweave_native_micro_compile_test PRIVATE
        aiverse_client_runtime aiverse_models aiverse_world aiverse_zstd_dec)   # WorldScene + renderer: runtime archive (only needed objects)
    aiverse_keep_test_asserts(aiverse_terraweave_native_micro_compile_test)
    add_test(NAME terraweave_native_micro_compile
        COMMAND aiverse_terraweave_native_micro_compile_test)
    # The physics adapter is optional: Box3D include paths are provided
    # transitively ONLY by the public AIVERSE::physics target, not by
    # aiverse_world or aiverse_models. Test it separately when enabled.
    if(TARGET aiverse_physics)
        add_executable(aiverse_terraweave_native_micro_physics_compile_test
            tests/terraweave_native_micro_compile_test.cpp)
        target_include_directories(aiverse_terraweave_native_micro_physics_compile_test
            PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                    ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
        target_compile_definitions(aiverse_terraweave_native_micro_physics_compile_test
            PRIVATE AIVERSE_TERRAWEAVE_SMOKE_WITH_PHYSICS=1)
        target_link_libraries(aiverse_terraweave_native_micro_physics_compile_test
            PRIVATE aiverse_client_runtime aiverse_models aiverse_world aiverse_zstd_dec AIVERSE::physics)
        aiverse_keep_test_asserts(aiverse_terraweave_native_micro_physics_compile_test)
        add_test(NAME terraweave_native_micro_physics_compile
            COMMAND aiverse_terraweave_native_micro_physics_compile_test)
    endif()
    add_executable(aiverse_terraweave_arbor_test tests/terraweave_arbor_test.cpp)
    target_link_libraries(aiverse_terraweave_arbor_test PRIVATE aiverse_engine Threads::Threads)
    aiverse_keep_test_asserts(aiverse_terraweave_arbor_test)
    add_test(NAME terraweave_arbor COMMAND aiverse_terraweave_arbor_test)
    add_executable(aiverse_terraweave_flora_test tests/terraweave_flora_test.cpp)
    target_link_libraries(aiverse_terraweave_flora_test PRIVATE aiverse_engine Threads::Threads)
    aiverse_keep_test_asserts(aiverse_terraweave_flora_test)
    add_test(NAME terraweave_flora COMMAND aiverse_terraweave_flora_test)
    # Grown trees, their levels, sprig pictures and grass tufts (CPU, no device).
    add_executable(aiverse_terraweave_grown_plants_test tests/terraweave_grown_plants_test.cpp)
    target_link_libraries(aiverse_terraweave_grown_plants_test PRIVATE aiverse_models aiverse_zstd_dec Threads::Threads)
    aiverse_keep_test_asserts(aiverse_terraweave_grown_plants_test)
    add_test(NAME terraweave_grown_plants COMMAND aiverse_terraweave_grown_plants_test)
    # Hierarchical wind masks: library reuse, rig packing, reference evaluation,
    # node-tree rigs, sidecars and TerraWeave Arbor rigs (CPU, no device).
    add_executable(aiverse_wind_rig_test tests/wind_rig_test.cpp)
    target_link_libraries(aiverse_wind_rig_test PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME wind_rig COMMAND aiverse_wind_rig_test)
    set_tests_properties(wind_rig PROPERTIES LABELS "RENDER;TERRAWEAVE;WIND")
    if(TARGET aiverse_glslang)
        add_executable(aiverse_wind_rig_glsl_test tests/wind_rig_glsl_test.cpp)
        target_include_directories(aiverse_wind_rig_glsl_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_wind_rig_glsl_test PRIVATE aiverse_glslang aiverse_engine)
        add_test(NAME wind_rig_glsl COMMAND aiverse_wind_rig_glsl_test)
        set_tests_properties(wind_rig_glsl PROPERTIES LABELS "RENDER;WIND;SHADERS")
        # Shared light GLSL (static light grid, baked point shadows) on GL 3.3, ES 3.00 and 4.50.
        add_executable(aiverse_light_shaders_glsl_test tests/render/light_shaders_glsl_test.cpp)
        target_include_directories(aiverse_light_shaders_glsl_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_light_shaders_glsl_test PRIVATE aiverse_glslang)
        add_test(NAME light_shaders_glsl COMMAND aiverse_light_shaders_glsl_test)
        set_tests_properties(light_shaders_glsl PROPERTIES LABELS "RENDER;LIGHTS;SHADERS")
        # Sun shadow receiver-plane slope bound (shadowAtSurface) in the model FS, GLSL/MSL twins.
        add_executable(aiverse_sun_shadow_slope_glsl_test tests/render/sun_shadow_slope_glsl_test.cpp)
        target_include_directories(aiverse_sun_shadow_slope_glsl_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_sun_shadow_slope_glsl_test PRIVATE aiverse_glslang)
        add_test(NAME sun_shadow_slope_glsl COMMAND aiverse_sun_shadow_slope_glsl_test)
        set_tests_properties(sun_shadow_slope_glsl PROPERTIES LABELS "RENDER;LIGHTS;SHADERS")
        add_executable(aiverse_stochastic_tile_glsl_test tests/render/stochastic_tile_glsl_test.cpp)
        target_include_directories(aiverse_stochastic_tile_glsl_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_stochastic_tile_glsl_test PRIVATE aiverse_glslang aiverse_macro)
        add_test(NAME stochastic_tile_glsl COMMAND aiverse_stochastic_tile_glsl_test)
        set_tests_properties(stochastic_tile_glsl PROPERTIES LABELS "PRISMA;TerraWeave;SHADERS")
    endif()
    # Every terrain GLSL variant as the GL / WebGL2 backend builds it (header-only, every platform):
    # CPU check for GLSL ES 3.00 reserved identifiers always; glslangValidator compile + link of each
    # ES 300 / GL 330 vertex+fragment pair when the validator is installed (macOS has no vendored glslang).
    add_executable(aiverse_terrain_webgl_glsl_test tests/render/terrain_webgl_glsl.cpp)
    target_include_directories(aiverse_terrain_webgl_glsl_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_terrain_webgl_glsl_test PRIVATE cxx_std_20)
    add_test(NAME terrain_webgl_glsl_reserved COMMAND aiverse_terrain_webgl_glsl_test)
    set_tests_properties(terrain_webgl_glsl_reserved PROPERTIES LABELS "RENDER;TERRAIN;SHADERS")
    find_package(Python3 QUIET COMPONENTS Interpreter)
    find_program(AIVERSE_GLSLANG_VALIDATOR NAMES glslangValidator)
    if(Python3_Interpreter_FOUND AND AIVERSE_GLSLANG_VALIDATOR)
        add_test(NAME terrain_webgl_glsl
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/render/check_terrain_webgl_glsl.py"
                    $<TARGET_FILE:aiverse_terrain_webgl_glsl_test>)
        set_tests_properties(terrain_webgl_glsl PROPERTIES LABELS "RENDER;TERRAIN;SHADERS")
    endif()
    if(TARGET aiverse_gfx_vulkan)
        # Same variants through the Vulkan translator and the vendored glslang (SPIR-V, both stages linked).
        add_executable(aiverse_terrain_vulkan_glsl_test tests/render/terrain_vulkan_glsl.cpp)
        target_include_directories(aiverse_terrain_vulkan_glsl_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_terrain_vulkan_glsl_test PRIVATE aiverse_gfx_vulkan aiverse_glslang)
        add_test(NAME terrain_vulkan_glsl COMMAND aiverse_terrain_vulkan_glsl_test)
        set_tests_properties(terrain_vulkan_glsl PROPERTIES LABELS "RENDER;TERRAIN;SHADERS;VULKAN")
    endif()
    add_executable(aiverse_terraweave_model_test tests/terraweave_model_test.cpp)
    target_link_libraries(aiverse_terraweave_model_test PRIVATE aiverse_models aiverse_zstd_dec)
    aiverse_keep_test_asserts(aiverse_terraweave_model_test)
    add_test(NAME terraweave_model COMMAND aiverse_terraweave_model_test)
    add_executable(aiverse_terraweave_grass_meadow_test tests/terraweave_grass_meadow_test.cpp)
    target_link_libraries(aiverse_terraweave_grass_meadow_test PRIVATE aiverse_engine aiverse_models aiverse_zstd_dec)
    aiverse_keep_test_asserts(aiverse_terraweave_grass_meadow_test)
    add_test(NAME terraweave_grass_meadow COMMAND aiverse_terraweave_grass_meadow_test)
    # terrain editor (4.1.0): shared brush kernel vs the frozen editor kernel, scatter rules, LivePatch terrain payloads
    add_executable(aiverse_terrain_brush_test tests/world/terrain_brush_test.cpp)
    target_link_libraries(aiverse_terrain_brush_test PRIVATE aiverse_engine)
    aiverse_keep_test_asserts(aiverse_terrain_brush_test)
    add_test(NAME terrain_brush COMMAND aiverse_terrain_brush_test)
    add_executable(aiverse_terraweave_heightmap_test tests/terraweave_heightmap_test.cpp)
    target_link_libraries(aiverse_terraweave_heightmap_test PRIVATE aiverse_engine)
    aiverse_keep_test_asserts(aiverse_terraweave_heightmap_test)
    add_test(NAME terraweave_heightmap COMMAND aiverse_terraweave_heightmap_test)
    add_executable(aiverse_terraweave_ops_test tests/terraweave_ops_test.cpp)
    target_link_libraries(aiverse_terraweave_ops_test PRIVATE aiverse_engine)
    aiverse_keep_test_asserts(aiverse_terraweave_ops_test)
    add_test(NAME terraweave_ops COMMAND aiverse_terraweave_ops_test)
    add_executable(aiverse_terraweave_preview_test tests/terraweave_preview_test.cpp)
    # TerraWeaveHorizonScene owns a world::AsyncChunkStream (aiverse_world).
    target_link_libraries(aiverse_terraweave_preview_test PRIVATE aiverse_models aiverse_world aiverse_zstd_dec)
    aiverse_keep_test_asserts(aiverse_terraweave_preview_test)
    add_test(NAME terraweave_preview COMMAND aiverse_terraweave_preview_test)
    add_executable(aiverse_terraweave_erosion_zones_test tests/terraweave_erosion_zones_test.cpp)
    target_link_libraries(aiverse_terraweave_erosion_zones_test PRIVATE aiverse_models aiverse_zstd_dec AIVERSE::lib_nereid_water)
    aiverse_keep_test_asserts(aiverse_terraweave_erosion_zones_test)
    add_test(NAME terraweave_erosion_zones COMMAND aiverse_terraweave_erosion_zones_test)
    add_executable(aiverse_terraweave_forest_scene_test tests/terraweave_forest_scene_test.cpp)
    target_link_libraries(aiverse_terraweave_forest_scene_test PRIVATE aiverse_models aiverse_world aiverse_zstd_dec)
    aiverse_keep_test_asserts(aiverse_terraweave_forest_scene_test)
    add_test(NAME terraweave_forest_scene COMMAND aiverse_terraweave_forest_scene_test)
    # Automatic observer-driven residency planner + tree trunk colliders.
    add_executable(aiverse_terraweave_streaming_test tests/terraweave_streaming_test.cpp)
    target_link_libraries(aiverse_terraweave_streaming_test PRIVATE aiverse_models aiverse_world aiverse_zstd_dec)
    aiverse_keep_test_asserts(aiverse_terraweave_streaming_test)
    add_test(NAME terraweave_streaming COMMAND aiverse_terraweave_streaming_test)
    # Natural limb curvature, growth/senescence stages and limb capsules (+ Box3D bodies).
    add_executable(aiverse_terraweave_tree_lifecycle_test tests/terraweave_tree_lifecycle_test.cpp)
    target_link_libraries(aiverse_terraweave_tree_lifecycle_test PRIVATE aiverse_models aiverse_world aiverse_zstd_dec)
    aiverse_keep_test_asserts(aiverse_terraweave_tree_lifecycle_test)
    add_test(NAME terraweave_tree_lifecycle COMMAND aiverse_terraweave_tree_lifecycle_test)
    # Continuous tree life: one topology, blended age keys, natural snag, tints, pose colliders.
    add_executable(aiverse_terraweave_tree_life_test tests/terraweave_tree_life_test.cpp)
    target_link_libraries(aiverse_terraweave_tree_life_test PRIVATE aiverse_models aiverse_world aiverse_zstd_dec)
    aiverse_keep_test_asserts(aiverse_terraweave_tree_life_test)
    add_test(NAME terraweave_tree_life COMMAND aiverse_terraweave_tree_life_test)
    if(TARGET aiverse_physics)
        add_executable(aiverse_terraweave_tree_lifecycle_physics_test tests/terraweave_tree_lifecycle_test.cpp)
        target_compile_definitions(aiverse_terraweave_tree_lifecycle_physics_test PRIVATE AIVERSE_TERRAWEAVE_TEST_WITH_PHYSICS=1)
        target_link_libraries(aiverse_terraweave_tree_lifecycle_physics_test PRIVATE
            aiverse_models aiverse_world aiverse_zstd_dec AIVERSE::physics)
        aiverse_keep_test_asserts(aiverse_terraweave_tree_lifecycle_physics_test)
        add_test(NAME terraweave_tree_lifecycle_physics COMMAND aiverse_terraweave_tree_lifecycle_physics_test)
    endif()
    if(TARGET aiverse_physics)
        add_executable(aiverse_terraweave_streaming_physics_test tests/terraweave_streaming_test.cpp)
        target_compile_definitions(aiverse_terraweave_streaming_physics_test PRIVATE AIVERSE_TERRAWEAVE_TEST_WITH_PHYSICS=1)
        target_link_libraries(aiverse_terraweave_streaming_physics_test PRIVATE
            aiverse_models aiverse_world aiverse_zstd_dec AIVERSE::physics)
        aiverse_keep_test_asserts(aiverse_terraweave_streaming_physics_test)
        add_test(NAME terraweave_streaming_physics COMMAND aiverse_terraweave_streaming_physics_test)
    endif()
    if(TARGET aiverse_world)
        add_executable(aiverse_terraweave_horizon_test tests/terraweave_horizon_test.cpp)
        target_link_libraries(aiverse_terraweave_horizon_test PRIVATE aiverse_world aiverse_models aiverse_zstd_dec)
        aiverse_keep_test_asserts(aiverse_terraweave_horizon_test)
        add_test(NAME terraweave_horizon COMMAND aiverse_terraweave_horizon_test)
    endif()
    # Desktop editor integration test is optional; isolated CPU CI disables tools/editor.
    if(TARGET aiverse_editor_core)
        add_executable(aiverse_terraweave_editor_test tests/terraweave_editor_test.cpp)
        target_link_libraries(aiverse_terraweave_editor_test PRIVATE aiverse_editor_core aiverse_zstd_dec)
        aiverse_keep_test_asserts(aiverse_terraweave_editor_test)
        add_test(NAME terraweave_editor COMMAND aiverse_terraweave_editor_test)
    endif()
endif() # TerraWeave standalone tests

# SpectraFX graph-v1 capability dispatch: lossless CPU fallback for unsupported modules.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_vfx_graph_runtime_tests tests/vfx_graph_runtime_test.cpp)
    target_include_directories(aiverse_vfx_graph_runtime_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_vfx_graph_runtime_tests PRIVATE aiverse_fx)
    add_test(NAME vfx_graph_runtime COMMAND aiverse_vfx_graph_runtime_tests)
    set_tests_properties(vfx_graph_runtime PROPERTIES LABELS "SpectraFX")
endif()


if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physical_sky_tests tests/render/physical_sky.cpp engine/render/PhysicalSky.cpp)
    target_link_libraries(aiverse_physical_sky_tests PRIVATE aiverse_engine)
    add_test(NAME physical_sky COMMAND aiverse_physical_sky_tests)
endif()

if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_physis_sky_tests tests/render/physis_sky.cpp)
    target_link_libraries(aiverse_physis_sky_tests PRIVATE aiverse_engine)
    add_test(NAME physis_sky COMMAND aiverse_physis_sky_tests)
endif()

if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_local_fog_tests tests/render/local_fog.cpp engine/render/LocalFog.cpp)
    target_link_libraries(aiverse_local_fog_tests PRIVATE aiverse_engine)
    add_test(NAME local_fog COMMAND aiverse_local_fog_tests)
endif()

if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_nereid_flow_map_tests tests/render/nereid_flow_map.cpp)
    target_link_libraries(aiverse_nereid_flow_map_tests PRIVATE aiverse_models AIVERSE::lib_nereid_water)
    add_test(NAME nereid_flow_map COMMAND aiverse_nereid_flow_map_tests)
    add_executable(aiverse_terraweave_rocks_test tests/terraweave_rocks_test.cpp)
    target_link_libraries(aiverse_terraweave_rocks_test PRIVATE aiverse_models aiverse_zstd_dec)
    aiverse_keep_test_asserts(aiverse_terraweave_rocks_test)
    add_test(NAME terraweave_rocks COMMAND aiverse_terraweave_rocks_test)
endif()
if(AIVERSE_BUILD_TOOLS AND TARGET aiverse_modeling)
    add_executable(aiverse_terraweave_rocks tools/terrain/rocks.cpp)
    target_link_libraries(aiverse_terraweave_rocks PRIVATE aiverse_modeling aiverse_zstd_dec)
endif()

if(TARGET aiverse_modeling)
    add_library(aiverse_photo_foliage STATIC tools/terrain/PhotoFoliage.cpp)
    target_link_libraries(aiverse_photo_foliage PRIVATE aiverse_modeling aiverse_branding)
    if(TARGET aiverse_atlas_builder)
        target_link_libraries(aiverse_photo_foliage PRIVATE aiverse_atlas_builder)
    else()
        target_sources(aiverse_photo_foliage PRIVATE tools/atlas/AtlasMesh.cpp)
        target_link_libraries(aiverse_photo_foliage PRIVATE aiverse_atlas)
    endif()
    if(TARGET aiverse_editor_core)
        target_sources(aiverse_editor_core PRIVATE apps/editor/core/PhotoFoliageOps.cpp)
        target_link_libraries(aiverse_editor_core PUBLIC aiverse_photo_foliage)
    endif()
    if(AIVERSE_BUILD_TOOLS)
        add_executable(aiverse_terraweave_vegetation tools/terrain/vegetation.cpp)
        target_link_libraries(aiverse_terraweave_vegetation PRIVATE aiverse_photo_foliage aiverse_modeling aiverse_zstd_dec)
    endif()
    if(AIVERSE_BUILD_TESTS)
        add_executable(aiverse_terraweave_photo_foliage_test tests/terraweave_photo_foliage.cpp)
        target_link_libraries(aiverse_terraweave_photo_foliage_test PRIVATE aiverse_photo_foliage aiverse_modeling aiverse_zstd_dec)
        add_test(NAME terraweave_photo_foliage COMMAND aiverse_terraweave_photo_foliage_test)
    endif()
endif()
if(AIVERSE_BUILD_TOOLS)
    # Grown trees and grass tufts as GLB (docs/terrain/terra-plants.md).
    find_package(Threads REQUIRED)
    add_executable(aiverse_terraweave_plants tools/terrain/plants.cpp)
    target_include_directories(aiverse_terraweave_plants PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_terraweave_plants PRIVATE cxx_std_20)
    target_link_libraries(aiverse_terraweave_plants PRIVATE Threads::Threads)
endif()
if(AIVERSE_BUILD_TOOLS AND TARGET aiverse_modeling)
    add_executable(aiverse_terraweave_landscape tools/terrain/landscape.cpp)
    target_link_libraries(aiverse_terraweave_landscape PRIVATE aiverse_modeling aiverse_world aiverse_zstd_dec AIVERSE::lib_nereid_water)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_terraweave_landscape_test tests/terraweave_landscape_test.cpp)
    target_link_libraries(aiverse_terraweave_landscape_test PRIVATE aiverse_models aiverse_world aiverse_zstd_dec AIVERSE::lib_nereid_water)
    aiverse_keep_test_asserts(aiverse_terraweave_landscape_test)
    add_test(NAME terraweave_landscape COMMAND aiverse_terraweave_landscape_test)
endif()

# LENS CPU-only project authoring shared with MCP.
if(TARGET aiverse_editor_core)
    target_sources(aiverse_editor_core PRIVATE apps/editor/core/LensOps.cpp)
    if(AIVERSE_BUILD_TESTS)
        add_executable(aiverse_lens_ops_tests tests/lens_ops_test.cpp)
        target_link_libraries(aiverse_lens_ops_tests PRIVATE aiverse_editor_core)
        add_test(NAME lens_ops COMMAND aiverse_lens_ops_tests)
    endif()
endif()

if(AIVERSE_BUILD_TESTS AND TARGET aiversemcp AND Python3_EXECUTABLE)
    if(TARGET splatconv AND TARGET aiverse_asset_license_audit)
        add_test(NAME asset_license_workspace COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/asset_license_import.py
            $<TARGET_FILE:aiverse_asset_license_audit> $<TARGET_FILE:splatconv> $<TARGET_FILE:aiversemcp>)
        set_tests_properties(asset_license_workspace PROPERTIES TIMEOUT 120 LABELS "Build")
    endif()
    add_test(NAME locomotion_map_mcp COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/actor/locomotion_mcp.py $<TARGET_FILE:aiversemcp>)
    set_tests_properties(locomotion_map_mcp PROPERTIES TIMEOUT 120 LABELS "EDITOR")
    add_test(NAME studio_animation_preview COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/animation/preview_session.py
        $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(studio_animation_preview PROPERTIES TIMEOUT 60 LABELS "EDITOR")
    add_test(NAME lens_mcp_stdio COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/lens_mcp_test.py
        $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(lens_mcp_stdio PROPERTIES TIMEOUT 60)
    set(_workshop_consumer "")
    if(TARGET aiverse_mechanics520_actions_tests)
        set(_workshop_consumer $<TARGET_FILE:aiverse_mechanics520_actions_tests>)
    endif()
    add_test(NAME ai_graph_mcp_stdio COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/ai_graph_mcp_test.py
        $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR} ${_workshop_consumer})
    unset(_workshop_consumer)
    set_tests_properties(ai_graph_mcp_stdio PROPERTIES TIMEOUT 60 LABELS "MCP;EDITOR")
    add_test(NAME native_simulation_checks_mcp COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/native_simulation_checks_mcp.py
        $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(native_simulation_checks_mcp PROPERTIES LABELS "MCP" TIMEOUT 120)
    add_test(NAME haptics_mcp COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/haptics_mcp.py
        $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(haptics_mcp PROPERTIES LABELS "MCP" TIMEOUT 120)
    add_test(NAME neural_mcp COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/neural_mcp.py
        $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(neural_mcp PROPERTIES LABELS "MCP" TIMEOUT 120)
    add_test(NAME idle_numbers_mcp COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/idle_numbers_mcp.py
        $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(idle_numbers_mcp PROPERTIES LABELS "MCP" TIMEOUT 60)
    add_test(NAME order_upgrade_mcp COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/order_upgrade_mcp.py
        $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(order_upgrade_mcp PROPERTIES LABELS "MCP" TIMEOUT 60)
    add_test(NAME simulation_budget_mcp COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/simulation_budget_mcp_test.py
        $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(simulation_budget_mcp PROPERTIES LABELS "MCP;World" TIMEOUT 60)
    add_test(NAME mods_mcp COMMAND ${Python3_EXECUTABLE}   # player-mods: policy, scaffold, manifest, resolve, preview
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/mods_mcp.py $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(mods_mcp PROPERTIES LABELS "MCP;MODS" TIMEOUT 300
        ENVIRONMENT "AIVERSE_TEMPLATES_DIR=${AIVERSE_TEMPLATES_DIR}")
    add_test(NAME terrain_season_mcp COMMAND ${Python3_EXECUTABLE} -B
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/terrain_season_mcp.py $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(terrain_season_mcp PROPERTIES LABELS "MCP;TerraWeave" TIMEOUT 240)
    add_test(NAME terrain_ground_cover_mcp COMMAND ${Python3_EXECUTABLE} -B
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/terrain_ground_cover_mcp.py $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(terrain_ground_cover_mcp PROPERTIES LABELS "MCP;Terrain" TIMEOUT 240)
    add_test(NAME difficulty_curve_mcp COMMAND ${Python3_EXECUTABLE} -B
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/difficulty_curve_mcp.py $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(difficulty_curve_mcp PROPERTIES LABELS "MCP" TIMEOUT 90 ENVIRONMENT "AIVERSE_TEMPLATES_DIR=${AIVERSE_TEMPLATES_DIR}")
    add_test(NAME playtest_mcp COMMAND ${Python3_EXECUTABLE}   # agent playtest: playtest_run / playtest_report_get (docs/playtest.md)
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/playtest_mcp.py $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(playtest_mcp PROPERTIES LABELS "MCP" TIMEOUT 600 ENVIRONMENT "AIVERSE_TEMPLATES_DIR=${AIVERSE_TEMPLATES_DIR}")
    add_test(NAME liqua_mcp COMMAND ${Python3_EXECUTABLE}   # liqua-fluids: map liqua section ops and preview
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/liqua_mcp.py $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(liqua_mcp PROPERTIES LABELS "MCP;LIQUA" TIMEOUT 300 SKIP_RETURN_CODE 77
        ENVIRONMENT "AIVERSE_TEMPLATES_DIR=${AIVERSE_TEMPLATES_DIR}")
    if(TARGET aiverse_headless)   # lockstep-module: project mode, replay verify, desync report/diff
        add_test(NAME lockstep_mcp COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/lockstep_mcp.py
            $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR} $<TARGET_FILE:aiverse_headless>)
        set_tests_properties(lockstep_mcp PROPERTIES LABELS "MCP;NET" TIMEOUT 300
            ENVIRONMENT "AIVERSE_TEMPLATES_DIR=${AIVERSE_TEMPLATES_DIR}")
        add_test(NAME timetravel_mcp COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/timetravel_mcp.py
            $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR} $<TARGET_FILE:aiverse_headless>)
        set_tests_properties(timetravel_mcp PROPERTIES LABELS "MCP;NET" TIMEOUT 600
            ENVIRONMENT "AIVERSE_TEMPLATES_DIR=${AIVERSE_TEMPLATES_DIR}")
    endif()
    # online-backend: game.json online block, reference server configuration (lockstep queues need deterministic mode)
    add_test(NAME online_mcp COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/online_mcp.py
        $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(online_mcp PROPERTIES LABELS "MCP;NET" TIMEOUT 120 ENVIRONMENT "AIVERSE_TEMPLATES_DIR=${AIVERSE_TEMPLATES_DIR}")
    if(UNIX AND NOT CMAKE_CROSSCOMPILING)
        add_test(NAME planet_forest_mcp_stdio COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/editor/planet_forest_mcp.py
            --binary $<TARGET_FILE:aiversemcp> --engine ${CMAKE_CURRENT_SOURCE_DIR})
        set_tests_properties(planet_forest_mcp_stdio PROPERTIES TIMEOUT 180 LABELS "MCP;WorldProcesses")
    endif()
    add_test(NAME world_persistence_mcp_stdio COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/world/world_persistence_mcp_test.py
        $<TARGET_FILE:aiversemcp> ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(world_persistence_mcp_stdio PROPERTIES LABELS "World;PERSISTENCE;MCP" TIMEOUT 120)
endif()

if(AIVERSE_BUILD_TESTS AND TARGET aiverse_editor_core AND AIVERSE_BUILD_STRATA)
    add_executable(aiverse_strata_editor_test tests/strata_editor_test.cpp)
    target_link_libraries(aiverse_strata_editor_test PRIVATE aiverse_editor_core)
    add_test(NAME strata_editor COMMAND aiverse_strata_editor_test)
endif()

# Stage 14: genuine Apple Metal compute/argument smoke (not a software mock).
# When the macOS runner has no Metal device it exits 77 => CTest SKIP, not PASS.
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos")
    add_executable(aiverse_vfx_metal_smoke tests/vfx_metal_compaction_smoke.mm)
    target_include_directories(aiverse_vfx_metal_smoke PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set_source_files_properties(tests/vfx_metal_compaction_smoke.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(aiverse_vfx_metal_smoke PRIVATE "-framework Metal" "-framework Foundation")
    add_test(NAME vfx_metal_compaction_smoke COMMAND aiverse_vfx_metal_smoke)
    set_tests_properties(vfx_metal_compaction_smoke PROPERTIES
        LABELS "SpectraFX;Metal" SKIP_RETURN_CODE 77)
endif()

# Independent graph instances must share compatible RHI draw submissions.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_vfx_shared_batch_tests tests/vfx_shared_batch_world_test.cpp)
    target_include_directories(aiverse_vfx_shared_batch_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_vfx_shared_batch_tests PRIVATE AIVERSE::spectrafx)
    add_test(NAME vfx_shared_batch_world COMMAND aiverse_vfx_shared_batch_tests)
    set_tests_properties(vfx_shared_batch_world PROPERTIES LABELS "SpectraFX")
endif()

# Stage 15 — generic bounded tick cues, ECS attachments, generation and rollback.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_vfx_cue_scheduler_tests tests/vfx_cue_scheduler_test.cpp)
    target_include_directories(aiverse_vfx_cue_scheduler_tests
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
    target_link_libraries(aiverse_vfx_cue_scheduler_tests PRIVATE AIVERSE::spectrafx)
    add_test(NAME vfx_cue_scheduler COMMAND aiverse_vfx_cue_scheduler_tests)
    set_tests_properties(vfx_cue_scheduler PROPERTIES LABELS "SpectraFX")
endif()

# Lighting main integration: CPU-only source/cluster/indirect composition and
# backend admission contracts. No rendering feature is activated by this.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    foreach(lighting_fixture IN ITEMS
            lumaweave_clusters
            lumaweave_gpu_packet
            gi_lighting_composition
            lighting_gles_admission
            gi_chunked_geometry
            gi_gpu_bvh_validator
            gi_gpu_bvh_validation
            gi_gpu_bvh_sparse_upload
            gi_gpu_chunk_bvh_cache
            gi_gpu_chunk_bvh_lifetime
            gi_gpu_paged_bvh
            gi_gpu_residency_planner
            gi_world_dirty_accumulator
            model_vt_shader_injection
            gi_geometry_scene
            gi_world_geometry_bridge
            gi_terraweave_resident_bridge
            lumaweave_direct_reference
            gi_dynamic_probe_reference
            gi_cpu_trace_budget
            lighting_gi_cpu_sampling
            gi_dynamic_probe_texture
            lighting_cpu_gi_bridge
            lighting_gpu_bridge
            lighting_gi_cascades
            lighting_gi_scrolling
            gi_attention_claim
            lighting_luma_mobile_fallback
            lighting_model_gi_shader_contract
            lighting_terrain_gi_shader_contract)
        add_executable(aiverse_lighting_${lighting_fixture}_test
                       tests/render/${lighting_fixture}.cpp)
        target_include_directories(aiverse_lighting_${lighting_fixture}_test
                                   PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        # fixtures may use engine/data/Json (VirtualShadowHostSettings.h)
        target_link_libraries(aiverse_lighting_${lighting_fixture}_test PRIVATE aiverse_engine)
        add_test(NAME lighting_${lighting_fixture}
                 COMMAND aiverse_lighting_${lighting_fixture}_test)
        set_tests_properties(lighting_${lighting_fixture} PROPERTIES LABELS "Lighting")
    endforeach()
endif()

# LumaWeave Exact tier: fitted bounded clusters, admission, moving-light choreography (CPU).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_lighting_lumaweave_exact_test tests/render/lumaweave_exact.cpp)
    target_include_directories(aiverse_lighting_lumaweave_exact_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_lighting_lumaweave_exact_test PRIVATE aiverse_engine)
    add_test(NAME lighting_lumaweave_exact COMMAND aiverse_lighting_lumaweave_exact_test)
    set_tests_properties(lighting_lumaweave_exact PROPERTIES LABELS "Lighting")

    add_executable(aiverse_lumaweave_hybrid_ao_geometry_cooker_test tests/render/lumaweave_hybrid_ao_geometry_cooker.cpp)
    target_include_directories(aiverse_lumaweave_hybrid_ao_geometry_cooker_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_lumaweave_hybrid_ao_geometry_cooker_test PRIVATE aiverse_engine)
    add_test(NAME lumaweave_hybrid_ao_geometry_cooker COMMAND aiverse_lumaweave_hybrid_ao_geometry_cooker_test)
    set_tests_properties(lumaweave_hybrid_ao_geometry_cooker PROPERTIES LABELS "Lighting;LumaWeave;HybridTracing")

    add_executable(aiverse_lumaweave_hybrid_ao_gpu_layout_test tests/render/lumaweave_hybrid_ao_gpu_layout.cpp engine/render/RtDeform.cpp)
    target_include_directories(aiverse_lumaweave_hybrid_ao_gpu_layout_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_lumaweave_hybrid_ao_gpu_layout_test PRIVATE aiverse_engine)
    add_test(NAME lumaweave_hybrid_ao_gpu_layout COMMAND aiverse_lumaweave_hybrid_ao_gpu_layout_test)
    set_tests_properties(lumaweave_hybrid_ao_gpu_layout PROPERTIES LABELS "Lighting;LumaWeave;HybridTracing")

    # Standalone CPU alpha resource registry: no engine/GPU dependency.
    add_executable(aiverse_lumaweave_hybrid_ao_alpha_registry_test tests/render/lumaweave_hybrid_ao_alpha_registry.cpp)
    target_include_directories(aiverse_lumaweave_hybrid_ao_alpha_registry_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_lumaweave_hybrid_ao_alpha_registry_test PRIVATE cxx_std_20)
    add_test(NAME lumaweave_hybrid_ao_alpha_registry COMMAND aiverse_lumaweave_hybrid_ao_alpha_registry_test)
    set_tests_properties(lumaweave_hybrid_ao_alpha_registry PROPERTIES LABELS "Lighting;LumaWeave;HybridTracing")

    add_executable(aiverse_lumaweave_hybrid_ao_transmission_math_test tests/render/lumaweave_hybrid_ao_transmission_math.cpp)
    target_include_directories(aiverse_lumaweave_hybrid_ao_transmission_math_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_lumaweave_hybrid_ao_transmission_math_test PRIVATE cxx_std_20)
    add_test(NAME lumaweave_hybrid_ao_transmission_math COMMAND aiverse_lumaweave_hybrid_ao_transmission_math_test)
    set_tests_properties(lumaweave_hybrid_ao_transmission_math PROPERTIES LABELS "Lighting;LumaWeave;HybridTracing")

    add_executable(aiverse_lumaweave_hybrid_ao_spatial_mips_test tests/render/lumaweave_hybrid_ao_spatial_mips.cpp)
    target_include_directories(aiverse_lumaweave_hybrid_ao_spatial_mips_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_lumaweave_hybrid_ao_spatial_mips_test PRIVATE cxx_std_20)
    add_test(NAME lumaweave_hybrid_ao_spatial_mips COMMAND aiverse_lumaweave_hybrid_ao_spatial_mips_test)
    set_tests_properties(lumaweave_hybrid_ao_spatial_mips PROPERTIES LABELS "Lighting;LumaWeave;HybridTracing")

    add_executable(aiverse_hybrid_ao_scene_policy_test tests/render/hybrid_ao_scene_policy.cpp)
    target_include_directories(aiverse_hybrid_ao_scene_policy_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_hybrid_ao_scene_policy_test PRIVATE cxx_std_20)
    add_test(NAME hybrid_ao_scene_policy COMMAND aiverse_hybrid_ao_scene_policy_test)
    set_tests_properties(hybrid_ao_scene_policy PROPERTIES LABELS "Lighting;LumaWeave;HybridTracing")

    add_executable(aiverse_gles_compute_source_test tests/render/gles_compute_source.cpp)
    target_include_directories(aiverse_gles_compute_source_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_gles_compute_source_test PRIVATE cxx_std_20)
    add_test(NAME gles_compute_source COMMAND aiverse_gles_compute_source_test)
    set_tests_properties(gles_compute_source PROPERTIES LABELS "GLES;Lighting;LumaWeave;HybridTracing")
endif()

# Native production GLES color/depth copy regression. Opt in on EGL hosts;
# an explicitly requested run must fail, not skip, without a working ES3 context.
option(AIVERSE_GLES_CAPTURE_GPU_TESTS "Enable exact GLES color/depth transfer acceptance" OFF)
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "linux" AND AIVERSE_GLES_CAPTURE_GPU_TESTS)
    add_executable(aiverse_gles_capture_transfer_test
        tests/render/gles_capture_transfer.cpp engine/gfx/gl/GfxGL.cpp)
    target_include_directories(aiverse_gles_capture_transfer_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_gles_capture_transfer_test PRIVATE aiverse_engine EGL GLESv2)
    target_compile_features(aiverse_gles_capture_transfer_test PRIVATE cxx_std_20)
    add_test(NAME gles_capture_transfer COMMAND aiverse_gles_capture_transfer_test)
    set_tests_properties(gles_capture_transfer PROPERTIES
        LABELS "NEREID;GLES;RHI;GPU" TIMEOUT 90 ENVIRONMENT "EGL_PLATFORM=surfaceless")

    add_executable(aiverse_nereid_gles_refraction_reuse_test tests/render/nereid_gles_parity.cpp)
    target_include_directories(aiverse_nereid_gles_refraction_reuse_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_nereid_gles_refraction_reuse_test PRIVATE EGL GLESv2)
    target_compile_features(aiverse_nereid_gles_refraction_reuse_test PRIVATE cxx_std_20)
    add_test(NAME nereid_gles_refraction_reuse COMMAND aiverse_nereid_gles_refraction_reuse_test --refraction-reuse)
    set_tests_properties(nereid_gles_refraction_reuse PROPERTIES
        LABELS "NEREID;GLES;GPU" TIMEOUT 300 RUN_SERIAL TRUE
        ENVIRONMENT "EGL_PLATFORM=surfaceless")

    add_test(NAME nereid_gles_mobile_lite_image COMMAND aiverse_nereid_gles_refraction_reuse_test --mobile-lite)
    set_tests_properties(nereid_gles_mobile_lite_image PROPERTIES
        LABELS "NEREID;GLES;GPU" TIMEOUT 300 RUN_SERIAL TRUE
        ENVIRONMENT "EGL_PLATFORM=surfaceless")
    add_test(NAME nereid_gles_wake_budget_image COMMAND aiverse_nereid_gles_refraction_reuse_test --wake-budget)
    set_tests_properties(nereid_gles_wake_budget_image PROPERTIES
        LABELS "NEREID;GLES;GPU" TIMEOUT 300 RUN_SERIAL TRUE
        ENVIRONMENT "EGL_PLATFORM=surfaceless")
    add_executable(aiverse_nereid_gles_wake_budget_test tests/render/nereid_gles_wake_budget.cpp)
    target_include_directories(aiverse_nereid_gles_wake_budget_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_nereid_gles_wake_budget_test PRIVATE EGL GLESv2)
    target_compile_features(aiverse_nereid_gles_wake_budget_test PRIVATE cxx_std_20)
    add_test(NAME nereid_gles_wake_budget COMMAND aiverse_nereid_gles_wake_budget_test)
    set_tests_properties(nereid_gles_wake_budget PROPERTIES
        LABELS "NEREID;GLES;GPU" TIMEOUT 90 ENVIRONMENT "EGL_PLATFORM=surfaceless")

    add_test(NAME nereid_gles_foam_lod_image COMMAND aiverse_nereid_gles_refraction_reuse_test --foam-lod)
    set_tests_properties(nereid_gles_foam_lod_image PROPERTIES
        LABELS "NEREID;GLES;GPU" TIMEOUT 300 RUN_SERIAL TRUE
        ENVIRONMENT "EGL_PLATFORM=surfaceless")
    add_executable(aiverse_nereid_gles_foam_lod_test tests/render/nereid_gles_foam_lod.cpp)
    target_include_directories(aiverse_nereid_gles_foam_lod_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_nereid_gles_foam_lod_test PRIVATE EGL GLESv2)
    target_compile_features(aiverse_nereid_gles_foam_lod_test PRIVATE cxx_std_20)
    add_test(NAME nereid_gles_foam_lod COMMAND aiverse_nereid_gles_foam_lod_test)
    set_tests_properties(nereid_gles_foam_lod PROPERTIES
        LABELS "NEREID;GLES;GPU" TIMEOUT 90 ENVIRONMENT "EGL_PLATFORM=surfaceless")

    add_test(NAME nereid_gles_ripple_lod_image COMMAND aiverse_nereid_gles_refraction_reuse_test --ripple-lod)
    set_tests_properties(nereid_gles_ripple_lod_image PROPERTIES
        LABELS "NEREID;GLES;GPU" TIMEOUT 300 RUN_SERIAL TRUE
        ENVIRONMENT "EGL_PLATFORM=surfaceless")
    add_executable(aiverse_nereid_gles_ripple_lod_test tests/render/nereid_gles_ripple_lod.cpp)
    target_include_directories(aiverse_nereid_gles_ripple_lod_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_nereid_gles_ripple_lod_test PRIVATE EGL GLESv2)
    target_compile_features(aiverse_nereid_gles_ripple_lod_test PRIVATE cxx_std_20)
    add_test(NAME nereid_gles_ripple_lod COMMAND aiverse_nereid_gles_ripple_lod_test)
    set_tests_properties(nereid_gles_ripple_lod PROPERTIES
        LABELS "NEREID;GLES;GPU" TIMEOUT 90 ENVIRONMENT "EGL_PLATFORM=surfaceless")

    add_executable(aiverse_nereid_gles_ripple_gpu_cull_test tests/render/nereid_gles_ripple_gpu_cull.cpp engine/gfx/gl/GfxGL.cpp)
    target_include_directories(aiverse_nereid_gles_ripple_gpu_cull_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_nereid_gles_ripple_gpu_cull_test PRIVATE aiverse_engine EGL GLESv2)
    target_compile_features(aiverse_nereid_gles_ripple_gpu_cull_test PRIVATE cxx_std_20)
    add_test(NAME nereid_gles_ripple_gpu_cull COMMAND aiverse_nereid_gles_ripple_gpu_cull_test)
    set_tests_properties(nereid_gles_ripple_gpu_cull PROPERTIES
        LABELS "NEREID;GLES;GPU" TIMEOUT 90 ENVIRONMENT "EGL_PLATFORM=surfaceless")

    add_executable(aiverse_nereid_gles_ripple_selection_test tests/render/nereid_gles_ripple_selection.cpp engine/gfx/gl/GfxGL.cpp)
    target_include_directories(aiverse_nereid_gles_ripple_selection_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_nereid_gles_ripple_selection_test PRIVATE aiverse_engine EGL GLESv2)
    target_compile_features(aiverse_nereid_gles_ripple_selection_test PRIVATE cxx_std_20)
    add_test(NAME nereid_gles_ripple_selection COMMAND aiverse_nereid_gles_ripple_selection_test)
    set_tests_properties(nereid_gles_ripple_selection PROPERTIES
        LABELS "NEREID;GLES;GPU" TIMEOUT 90 ENVIRONMENT "EGL_PLATFORM=surfaceless")

    # NEREID spectral sea in the production renderer (docs/nereid/spectral-sea.md).
    add_executable(aiverse_nereid_sea_gles_test tests/render/nereid_sea_renderer.cpp)
    target_include_directories(aiverse_nereid_sea_gles_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(aiverse_nereid_sea_gles_test PRIVATE NEREID_SEA_GLES=1)
    target_link_libraries(aiverse_nereid_sea_gles_test PRIVATE aiverse_client_runtime aiverse_world EGL GLESv2)
    target_compile_features(aiverse_nereid_sea_gles_test PRIVATE cxx_std_20)
    add_test(NAME nereid_sea_gles COMMAND aiverse_nereid_sea_gles_test)
    set_tests_properties(nereid_sea_gles PROPERTIES
        LABELS "NEREID;PRISMA;GLES;GPU" TIMEOUT 600 SKIP_RETURN_CODE 77 ENVIRONMENT "EGL_PLATFORM=surfaceless")

    add_executable(aiverse_gles_capture_lens_prisma_test tests/render/gles_capture_lens_prisma.cpp)
    target_include_directories(aiverse_gles_capture_lens_prisma_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_gles_capture_lens_prisma_test PRIVATE aiverse_client_runtime EGL GLESv2)
    target_compile_features(aiverse_gles_capture_lens_prisma_test PRIVATE cxx_std_20)
    add_test(NAME gles_capture_lens_prisma COMMAND aiverse_gles_capture_lens_prisma_test)
    set_tests_properties(gles_capture_lens_prisma PROPERTIES
        LABELS "NEREID;LENS;PRISMA;GLES;GPU" TIMEOUT 300 RUN_SERIAL TRUE
        ENVIRONMENT "EGL_PLATFORM=surfaceless")

endif()

# SPATIUM flat GPU query: native RHI acceptance against CPU oracle.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    # Register historical standalone regressions as ordinary native CTests.
    # This also makes the unified root runner discover them.
    add_executable(aiverse_resonance_test tests/physics/resonance.cpp engine/core/Fixed.cpp)
    target_include_directories(aiverse_resonance_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_resonance_test PRIVATE cxx_std_20)
    add_test(NAME resonance_policy COMMAND aiverse_resonance_test)
    set_tests_properties(resonance_policy PROPERTIES LABELS "Gameplay;RESONANCE")
    add_executable(aiverse_spatium_base_tests tests/libraries/spatium.cpp)
    target_include_directories(aiverse_spatium_base_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_spatium_base_tests PRIVATE cxx_std_20)
    add_test(NAME spatium_base COMMAND aiverse_spatium_base_tests)
    set_tests_properties(spatium_base PROPERTIES LABELS "SPATIUM" TIMEOUT 60)
    if(TARGET aiverse_world)
        add_executable(aiverse_spatium_collision_tests tests/libraries/spatium_collision.cpp)
        target_include_directories(aiverse_spatium_collision_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_spatium_collision_tests PRIVATE aiverse_world)
        target_compile_features(aiverse_spatium_collision_tests PRIVATE cxx_std_20)
        add_test(NAME spatium_collision COMMAND aiverse_spatium_collision_tests)
        set_tests_properties(spatium_collision PROPERTIES LABELS "SPATIUM" TIMEOUT 60)
        add_executable(aiverse_spatium_world_cast_tests tests/libraries/spatium_world_cast.cpp)
        target_include_directories(aiverse_spatium_world_cast_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_spatium_world_cast_tests PRIVATE aiverse_world)
        target_compile_features(aiverse_spatium_world_cast_tests PRIVATE cxx_std_20)
        add_test(NAME spatium_world_cast COMMAND aiverse_spatium_world_cast_tests)
        set_tests_properties(spatium_world_cast PROPERTIES LABELS "SPATIUM" TIMEOUT 120)
    endif()
    foreach(_spatium_fixture IN ITEMS
        budgeted_buckets candidate_mask caverns clip dense_buckets grid migration morton_bvh
        morton_maintenance performance_router quantized_bvh temporal_visibility terrain_selection terraweave water_bvh wide_bvh
        morton_snapshot morton_delta morton_measured_route legacy_clip_envelope
        morton_batch_workload morton_batch_trial_budget device_background_budget
        metal_icb_instance_rows metal_icb_roster metal_icb_reservations metal_frame_cost
        presentation_work_budget ddgi_cell_range exact_metric segment_cells pairs_knn trees_lists incremental_visibility hzb
        cpu_occlusion swept_events treelet curves shadow_casters portals interest
        structures44 queries44 lights_jfa44 gpu_builds44_cpu queries45 structures45 structures47)
        add_executable(aiverse_spatium_${_spatium_fixture}_tests tests/libraries/spatium_${_spatium_fixture}.cpp)
        target_include_directories(aiverse_spatium_${_spatium_fixture}_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_features(aiverse_spatium_${_spatium_fixture}_tests PRIVATE cxx_std_20)
        set(_spatium_test_name spatium_${_spatium_fixture})
        if(_spatium_fixture STREQUAL "morton_snapshot")
            set(_spatium_test_name spatium_morton_snapshot_policy)
        endif()
        add_test(NAME ${_spatium_test_name} COMMAND aiverse_spatium_${_spatium_fixture}_tests)
        set_tests_properties(${_spatium_test_name} PROPERTIES LABELS "SPATIUM" TIMEOUT 60)
    endforeach()
    # Debug builds of the heavier CPU oracles run close to the 60 s default
    # (structures44: 53 s on the Mac Debug gate); give them headroom.
    set_tests_properties(spatium_structures44 spatium_structures45 spatium_structures47 spatium_queries44 spatium_queries45 PROPERTIES TIMEOUT 240)
    target_link_libraries(aiverse_spatium_trees_lists_tests PRIVATE Threads::Threads)
    # Stage 48: sphere index over the cube-sphere (links the cube-sphere and fixed-point sources).
    add_executable(aiverse_spatium_structures48_tests tests/libraries/spatium_structures48.cpp
        engine/spatial/CubeSphere.cpp engine/core/FixedMath.cpp engine/core/Fixed.cpp)
    target_include_directories(aiverse_spatium_structures48_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_spatium_structures48_tests PRIVATE cxx_std_20)
    add_test(NAME spatium_structures48 COMMAND aiverse_spatium_structures48_tests)
    set_tests_properties(spatium_structures48 PROPERTIES LABELS "SPATIUM" TIMEOUT 240)
    # Stage 49: spherical cell topology (cube-sphere and geodesic sphere).
    add_executable(aiverse_spatium_topology49_tests tests/libraries/spatium_topology49.cpp
        engine/spatial/CubeSphere.cpp engine/core/FixedMath.cpp engine/core/Fixed.cpp)
    target_include_directories(aiverse_spatium_topology49_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_spatium_topology49_tests PRIVATE cxx_std_20)
    add_test(NAME spatium_topology49 COMMAND aiverse_spatium_topology49_tests)
    set_tests_properties(spatium_topology49 PROPERTIES LABELS "SPATIUM" TIMEOUT 240)
    add_executable(aiverse_spatium_migrations_tests tests/libraries/spatium_migrations.cpp)
    target_include_directories(aiverse_spatium_migrations_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} "${PROJECT_SOURCE_DIR}/third_party/box3d/include")
    target_compile_features(aiverse_spatium_migrations_tests PRIVATE cxx_std_20)
    add_test(NAME spatium_migrations COMMAND aiverse_spatium_migrations_tests)
    set_tests_properties(spatium_migrations PROPERTIES LABELS "SPATIUM")
    add_executable(aiverse_spatium_migrations_render_tests tests/libraries/spatium_migrations_render.cpp)
    target_include_directories(aiverse_spatium_migrations_render_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_spatium_migrations_render_tests PRIVATE cxx_std_20)
    add_test(NAME spatium_migrations_render COMMAND aiverse_spatium_migrations_render_tests)
    set_tests_properties(spatium_migrations_render PROPERTIES LABELS "SPATIUM")
    add_executable(aiverse_spatium_migrations_voxel_tests tests/libraries/spatium_migrations_voxel.cpp engine/core/Fixed.cpp)
    target_include_directories(aiverse_spatium_migrations_voxel_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_spatium_migrations_voxel_tests PRIVATE cxx_std_20)
    add_test(NAME spatium_migrations_voxel COMMAND aiverse_spatium_migrations_voxel_tests)
    set_tests_properties(spatium_migrations_voxel PROPERTIES LABELS "SPATIUM")
    # NAV (engine/nav): path search, navigation meshes, incremental planners, ORCA.
    add_executable(aiverse_nav_path_migration_tests tests/libraries/nav_path_migration.cpp engine/core/Fixed.cpp)
    target_include_directories(aiverse_nav_path_migration_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_path_migration_tests PRIVATE cxx_std_20)
    add_test(NAME nav_path_migration COMMAND aiverse_nav_path_migration_tests)
    set_tests_properties(nav_path_migration PROPERTIES LABELS "NAV")
    add_executable(aiverse_umbra_test tests/physics/umbra.cpp engine/core/Fixed.cpp)
    target_include_directories(aiverse_umbra_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_umbra_test PRIVATE cxx_std_20)
    add_test(NAME umbra_policy COMMAND aiverse_umbra_test)
    set_tests_properties(umbra_policy PROPERTIES LABELS "Gameplay;UMBRA")
    add_executable(aiverse_nav_search_tests tests/libraries/nav_search.cpp engine/core/Fixed.cpp)
    target_include_directories(aiverse_nav_search_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_search_tests PRIVATE cxx_std_20)
    add_test(NAME nav_search COMMAND aiverse_nav_search_tests)
    set_tests_properties(nav_search PROPERTIES LABELS "NAV" TIMEOUT 240)
    add_executable(aiverse_nav_links_tests tests/libraries/nav_links.cpp engine/core/Fixed.cpp)
    target_include_directories(aiverse_nav_links_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_links_tests PRIVATE cxx_std_20)
    add_test(NAME nav_links COMMAND aiverse_nav_links_tests)
    set_tests_properties(nav_links PROPERTIES LABELS "NAV" TIMEOUT 240)
    add_executable(aiverse_nav_generation_tests tests/libraries/nav_generation.cpp engine/core/Fixed.cpp)
    target_include_directories(aiverse_nav_generation_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_generation_tests PRIVATE cxx_std_20)
    add_test(NAME nav_generation COMMAND aiverse_nav_generation_tests)
    set_tests_properties(nav_generation PROPERTIES LABELS "NAV" TIMEOUT 240)
    add_executable(aiverse_nav_corridor_tests tests/libraries/nav_corridor.cpp engine/core/Fixed.cpp)
    target_include_directories(aiverse_nav_corridor_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_corridor_tests PRIVATE cxx_std_20)
    add_test(NAME nav_corridor COMMAND aiverse_nav_corridor_tests)
    set_tests_properties(nav_corridor PROPERTIES LABELS "NAV" TIMEOUT 240)
    add_executable(aiverse_nav_circles_tests tests/libraries/nav_circles.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp)
    target_include_directories(aiverse_nav_circles_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_circles_tests PRIVATE cxx_std_20)
    add_test(NAME nav_circles COMMAND aiverse_nav_circles_tests)
    set_tests_properties(nav_circles PROPERTIES LABELS "NAV" TIMEOUT 240)
    add_executable(aiverse_nav_groups_tests tests/libraries/nav_groups.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp)
    target_include_directories(aiverse_nav_groups_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_groups_tests PRIVATE cxx_std_20)
    add_test(NAME nav_groups COMMAND aiverse_nav_groups_tests)
    set_tests_properties(nav_groups PROPERTIES LABELS "NAV" TIMEOUT 240)
    add_executable(aiverse_nav_scheduler_tests tests/libraries/nav_scheduler.cpp)
    target_include_directories(aiverse_nav_scheduler_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_scheduler_tests PRIVATE cxx_std_20)
    add_test(NAME nav_scheduler COMMAND aiverse_nav_scheduler_tests)
    set_tests_properties(nav_scheduler PROPERTIES LABELS "NAV" TIMEOUT 240)
    add_executable(aiverse_nav_volume_tests tests/libraries/nav_volume.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp)
    target_include_directories(aiverse_nav_volume_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_volume_tests PRIVATE cxx_std_20)
    add_test(NAME nav_volume COMMAND aiverse_nav_volume_tests)
    set_tests_properties(nav_volume PROPERTIES LABELS "NAV" TIMEOUT 240)
    add_executable(aiverse_nav_sparse_hierarchy_tests tests/libraries/nav_sparse_hierarchy.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp)
    target_include_directories(aiverse_nav_sparse_hierarchy_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_sparse_hierarchy_tests PRIVATE cxx_std_20)
    add_test(NAME nav_sparse_hierarchy COMMAND aiverse_nav_sparse_hierarchy_tests)
    set_tests_properties(nav_sparse_hierarchy PROPERTIES LABELS "NAV" TIMEOUT 240)
    add_executable(aiverse_nav_sparse_flow_tests tests/libraries/nav_sparse_flow.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp)
    target_include_directories(aiverse_nav_sparse_flow_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_sparse_flow_tests PRIVATE cxx_std_20)
    add_test(NAME nav_sparse_flow COMMAND aiverse_nav_sparse_flow_tests)
    set_tests_properties(nav_sparse_flow PROPERTIES LABELS "NAV" TIMEOUT 240)
    add_executable(aiverse_nav_sparse_anyangle_tests tests/libraries/nav_sparse_anyangle.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp)
    target_include_directories(aiverse_nav_sparse_anyangle_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_sparse_anyangle_tests PRIVATE cxx_std_20)
    # Independent seeded fixtures. Keep the historical name for the search comparisons.
    foreach(group IN ITEMS searches lines links budget big)
        set(test_name nav_sparse_anyangle)
        if(NOT group STREQUAL "searches")
            string(APPEND test_name "_${group}")
        endif()
        add_test(NAME ${test_name} COMMAND aiverse_nav_sparse_anyangle_tests ${group})
        set_tests_properties(${test_name} PROPERTIES LABELS "NAV" TIMEOUT 480)
    endforeach()
    unset(test_name)
    add_executable(aiverse_nav_sphere_tests tests/libraries/nav_sphere.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp engine/spatial/CubeSphere.cpp)
    target_include_directories(aiverse_nav_sphere_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_sphere_tests PRIVATE cxx_std_20)
    add_test(NAME nav_sphere COMMAND aiverse_nav_sphere_tests)
    set_tests_properties(nav_sphere PROPERTIES LABELS "NAV" TIMEOUT 240)
    add_executable(aiverse_nav_sphere_lod_tests tests/libraries/nav_sphere_lod.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp engine/spatial/CubeSphere.cpp)
    target_include_directories(aiverse_nav_sphere_lod_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_sphere_lod_tests PRIVATE cxx_std_20)
    add_test(NAME nav_sphere_lod COMMAND aiverse_nav_sphere_lod_tests)
    set_tests_properties(nav_sphere_lod PROPERTIES LABELS "NAV" TIMEOUT 240)
    add_executable(aiverse_nav_sphere_route_tests tests/libraries/nav_sphere_route.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp engine/spatial/CubeSphere.cpp)
    target_include_directories(aiverse_nav_sphere_route_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_sphere_route_tests PRIVATE cxx_std_20)
    add_test(NAME nav_sphere_route COMMAND aiverse_nav_sphere_route_tests)
    set_tests_properties(nav_sphere_route PROPERTIES LABELS "NAV" TIMEOUT 240)
    add_executable(aiverse_nav_composite_tests tests/libraries/nav_composite.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp)
    target_include_directories(aiverse_nav_composite_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_nav_composite_tests PRIVATE cxx_std_20)
    add_test(NAME nav_composite COMMAND aiverse_nav_composite_tests)
    set_tests_properties(nav_composite PROPERTIES LABELS "NAV" TIMEOUT 240)
    add_executable(aiverse_spatium_lod_obb44_tests tests/libraries/spatium_lod_obb44.cpp engine/render/LocalFog.cpp)
    target_include_directories(aiverse_spatium_lod_obb44_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_spatium_lod_obb44_tests PRIVATE aiverse_macro aiverse_engine)
    target_compile_features(aiverse_spatium_lod_obb44_tests PRIVATE cxx_std_20)
    add_test(NAME spatium_lod_obb44 COMMAND aiverse_spatium_lod_obb44_tests)
    set_tests_properties(spatium_lod_obb44 PROPERTIES LABELS "SPATIUM" TIMEOUT 120)
    # These oracles compare the moved SPATIUM code with a verbatim legacy copy
    # byte for byte. With FP contraction GCC may fuse a*b+c into an FMA at one
    # inlined call site and not at the other, so identical source can round
    # differently. It is on by default where FMA is baseline (Linux arm64 GCC)
    # and reproduces on x86-64 with -mfma. Keep the oracles on separately
    # rounded operations everywhere; production flags are unchanged.
    if(NOT MSVC)
        foreach(_spatium_parity aiverse_spatium_migrations_render_tests aiverse_spatium_lod_obb44_tests)
            target_compile_options(${_spatium_parity} PRIVATE -ffp-contract=off)
        endforeach()
    endif()
    # SIMD rule (docs/simd.md): every compiled backend against the scalar reference, bit for bit.
    add_executable(aiverse_simd_spatial_query_tests tests/simd/spatial_query_simd_tests.cpp)
    target_include_directories(aiverse_simd_spatial_query_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_simd_spatial_query_tests PRIVATE cxx_std_20)
    add_test(NAME simd_spatial_query COMMAND aiverse_simd_spatial_query_tests)
    add_executable(aiverse_simd_grid_tests tests/simd/grid_simd_tests.cpp)
    target_include_directories(aiverse_simd_grid_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_simd_grid_tests PRIVATE cxx_std_20)
    add_test(NAME simd_grid COMMAND aiverse_simd_grid_tests)
    add_executable(aiverse_simd_nav_step_mask_tests tests/simd/nav_step_mask_tests.cpp)
    target_include_directories(aiverse_simd_nav_step_mask_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_simd_nav_step_mask_tests PRIVATE cxx_std_20)
    add_test(NAME simd_nav_step_mask COMMAND aiverse_simd_nav_step_mask_tests)
    add_executable(aiverse_math3d_alignment_tests tests/render/math3d_alignment_test.cpp)
    target_include_directories(aiverse_math3d_alignment_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_math3d_alignment_tests PRIVATE cxx_std_20)
    add_test(NAME math3d_alignment COMMAND aiverse_math3d_alignment_tests)
    set_tests_properties(math3d_alignment PROPERTIES LABELS "SIMD;RENDER" TIMEOUT 60)
    add_executable(aiverse_simd_neighbor_tests tests/simd/neighbor_simd_tests.cpp)
    target_include_directories(aiverse_simd_neighbor_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_simd_neighbor_tests PRIVATE cxx_std_20)
    add_test(NAME simd_neighbor COMMAND aiverse_simd_neighbor_tests)
    set_tests_properties(simd_spatial_query simd_grid simd_nav_step_mask simd_neighbor PROPERTIES LABELS "SIMD" TIMEOUT 120)
    # Before/after timings of the SIMD kernels (diagnostic, not thresholds; still fails on a parity mismatch).
    add_executable(aiverse_simd_bench tests/simd/simd_bench.cpp)
    target_include_directories(aiverse_simd_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_simd_bench PRIVATE cxx_std_20)
    add_test(NAME simd_bench COMMAND aiverse_simd_bench)
    set_tests_properties(simd_bench PROPERTIES LABELS "SIMD;Performance" TIMEOUT 300 RUN_SERIAL TRUE)
    # Timings are diagnostic measurements, not fixed speedup thresholds.
    add_executable(aiverse_spatium_performance_bench tests/libraries/spatium_performance_bench.cpp)
    target_include_directories(aiverse_spatium_performance_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_spatium_performance_bench PRIVATE cxx_std_20)
    add_test(NAME spatium_performance_bench COMMAND aiverse_spatium_performance_bench)
    set_tests_properties(spatium_performance_bench PROPERTIES LABELS "SPATIUM;Performance" TIMEOUT 180 RUN_SERIAL TRUE)
    add_executable(aiverse_polaris_test tests/physics/polaris.cpp engine/core/Fixed.cpp)
    target_include_directories(aiverse_polaris_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_polaris_test PRIVATE cxx_std_20)
    add_test(NAME polaris_pairs COMMAND aiverse_polaris_test)
    set_tests_properties(polaris_pairs PROPERTIES LABELS "Gameplay;POLARIS")
    add_executable(aiverse_spatium_gpu_contract tests/libraries/spatium_gpu_contract.cpp)
    target_include_directories(aiverse_spatium_gpu_contract PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_spatium_gpu_contract PRIVATE cxx_std_20)
    add_test(NAME spatium_gpu_contract COMMAND aiverse_spatium_gpu_contract)
    set_tests_properties(spatium_gpu_contract PROPERTIES LABELS "SPATIUM")
    if(AIVERSE_PLATFORM STREQUAL "macos")
        option(AIVERSE_SPATIUM_METAL_GPU_TESTS "Build native Metal SPATIUM parity runner" OFF)
        if(AIVERSE_SPATIUM_METAL_GPU_TESTS)
            add_executable(aiverse_splat_gpu_metal tests/render/splat_gpu_metal.mm engine/gfx/metal/GfxMetal.mm)
            target_include_directories(aiverse_splat_gpu_metal PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
            target_compile_features(aiverse_splat_gpu_metal PRIVATE cxx_std_20)
            set_source_files_properties(tests/render/splat_gpu_metal.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
            target_link_libraries(aiverse_splat_gpu_metal PRIVATE aiverse_splat Threads::Threads "-framework Metal" "-framework QuartzCore" "-framework Foundation")
            add_test(NAME splat_gpu_metal COMMAND aiverse_splat_gpu_metal)
            set_tests_properties(splat_gpu_metal PROPERTIES LABELS "SPLAT;GPU;METAL" TIMEOUT 600 SKIP_RETURN_CODE 77)
            add_executable(aiverse_spatium_gpu_metal tests/render/spatium_gpu_metal.mm engine/gfx/metal/GfxMetal.mm
                engine/spatial/CubeSphere.cpp engine/core/FixedMath.cpp engine/core/Fixed.cpp)   # stage 48/49 sphere fixtures
            target_include_directories(aiverse_spatium_gpu_metal PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
            target_compile_features(aiverse_spatium_gpu_metal PRIVATE cxx_std_20)
            set_source_files_properties(tests/render/spatium_gpu_metal.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
            target_link_libraries(aiverse_spatium_gpu_metal PRIVATE Threads::Threads "-framework Metal" "-framework QuartzCore" "-framework Foundation")
            add_test(NAME spatium_gpu_metal COMMAND aiverse_spatium_gpu_metal)
            # Debug CPU references dominate the runtime (Metal Debug gate 229 s, Release 18 s).
            set_tests_properties(spatium_gpu_metal PROPERTIES LABELS "SPATIUM;GPU;METAL" TIMEOUT 600 SKIP_RETURN_CODE 77)
            # Twin bench on Metal (same cases as aiverse_twin_bench_vulkan / _gles)
            add_executable(aiverse_twin_bench_metal apps/twinbench/twin_bench_metal.mm engine/gfx/metal/GfxMetal.mm)
            target_include_directories(aiverse_twin_bench_metal PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
            target_compile_features(aiverse_twin_bench_metal PRIVATE cxx_std_20)
            set_source_files_properties(apps/twinbench/twin_bench_metal.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
            target_link_libraries(aiverse_twin_bench_metal PRIVATE aiverse_engine Threads::Threads "-framework Metal" "-framework QuartzCore" "-framework Foundation")
            add_test(NAME twin_bench_metal COMMAND aiverse_twin_bench_metal --reps 3 --sizes 2)
            set_tests_properties(twin_bench_metal PROPERTIES LABELS "GPU;METAL" TIMEOUT 900 SKIP_RETURN_CODE 77)
            add_executable(aiverse_nav_gpu_metal tests/render/nav_gpu_metal.mm engine/gfx/metal/GfxMetal.mm)
            target_include_directories(aiverse_nav_gpu_metal PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
            target_compile_features(aiverse_nav_gpu_metal PRIVATE cxx_std_20)
            set_source_files_properties(tests/render/nav_gpu_metal.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
            # same core sources as the Vulkan / GLES runners (aiverse_engine: Fixed, FixedMath, ...), so a new core
            # dependency of a NAV twin cannot break only the Metal build
            target_link_libraries(aiverse_nav_gpu_metal PRIVATE aiverse_engine aiverse_game Threads::Threads "-framework Metal" "-framework QuartzCore" "-framework Foundation")
            target_compile_definitions(aiverse_nav_gpu_metal PRIVATE AIVERSE_NAV_GPU_MAP_GRID=1)   # map grid request batches, as on Vulkan / GLES
            add_test(NAME nav_gpu_metal COMMAND aiverse_nav_gpu_metal)
            set_tests_properties(nav_gpu_metal PROPERTIES LABELS "NAV;GPU;METAL" TIMEOUT 600 SKIP_RETURN_CODE 77)
            # Game ORCA through the runtime CPU/GPU switch (same check as game_orca_gpu_vulkan / _gles)
            add_executable(aiverse_game_orca_gpu_metal tests/compute/game_orca_gpu_metal.mm engine/gfx/metal/GfxMetal.mm)
            target_include_directories(aiverse_game_orca_gpu_metal PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
            target_compile_features(aiverse_game_orca_gpu_metal PRIVATE cxx_std_20)
            set_source_files_properties(tests/compute/game_orca_gpu_metal.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
            target_link_libraries(aiverse_game_orca_gpu_metal PRIVATE aiverse_engine aiverse_game Threads::Threads "-framework Metal" "-framework QuartzCore" "-framework Foundation")
            add_test(NAME game_orca_gpu_metal COMMAND aiverse_game_orca_gpu_metal)
            set_tests_properties(game_orca_gpu_metal PROPERTIES LABELS "NAV;GPU;METAL" TIMEOUT 600 SKIP_RETURN_CODE 77)
            # GPU twins of library/engine compute algorithms outside SPATIUM and NAV (integer noise, ...)
            add_executable(aiverse_compute_gpu_metal tests/render/compute_gpu_metal.mm engine/gfx/metal/GfxMetal.mm engine/game/gen/GenNoise.cpp engine/audio/gen/NoteRender.cpp engine/audio/gen/MusicCompose.cpp engine/audio/gen/DescribeWords.cpp engine/voice/VoiceDsp.cpp engine/core/Fixed.cpp)
            target_include_directories(aiverse_compute_gpu_metal PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
            target_compile_features(aiverse_compute_gpu_metal PRIVATE cxx_std_20)
            set_source_files_properties(tests/render/compute_gpu_metal.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
            target_link_libraries(aiverse_compute_gpu_metal PRIVATE Threads::Threads "-framework Metal" "-framework QuartzCore" "-framework Foundation")
            target_link_libraries(aiverse_compute_gpu_metal PRIVATE aiverse_speech)
            target_link_libraries(aiverse_compute_gpu_metal PRIVATE aiverse_neural)
            add_test(NAME compute_gpu_metal COMMAND aiverse_compute_gpu_metal)
            set_tests_properties(compute_gpu_metal PROPERTIES LABELS "GPU;METAL" TIMEOUT 600 SKIP_RETURN_CODE 77)
            add_executable(aiverse_video_mocap_gpu_metal tests/render/video_mocap_gpu_metal.mm engine/gfx/metal/GfxMetal.mm)
            target_include_directories(aiverse_video_mocap_gpu_metal PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
            target_compile_features(aiverse_video_mocap_gpu_metal PRIVATE cxx_std_20)
            set_source_files_properties(tests/render/video_mocap_gpu_metal.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
            target_link_libraries(aiverse_video_mocap_gpu_metal PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec Threads::Threads "-framework Metal" "-framework QuartzCore" "-framework Foundation")
            add_test(NAME video_mocap_gpu_metal COMMAND aiverse_video_mocap_gpu_metal)
            set_tests_properties(video_mocap_gpu_metal PROPERTIES LABELS "GPU;METAL;ANIMATION" TIMEOUT 600 SKIP_RETURN_CODE 77)
            add_executable(aiverse_motion_director_gpu_metal tests/render/motion_director_gpu_metal.mm engine/gfx/metal/GfxMetal.mm)
            target_include_directories(aiverse_motion_director_gpu_metal PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
            target_compile_features(aiverse_motion_director_gpu_metal PRIVATE cxx_std_20)
            set_source_files_properties(tests/render/motion_director_gpu_metal.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
            target_link_libraries(aiverse_motion_director_gpu_metal PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec Threads::Threads "-framework Metal" "-framework QuartzCore" "-framework Foundation")
            add_test(NAME motion_director_gpu_metal COMMAND aiverse_motion_director_gpu_metal)
            set_tests_properties(motion_director_gpu_metal PROPERTIES LABELS "GPU;METAL;ANIMATION" TIMEOUT 600 SKIP_RETURN_CODE 77)
            add_executable(aiverse_bake_gpu_metal tests/bake/bake_gpu_metal.mm engine/gfx/metal/GfxMetal.mm)
            target_include_directories(aiverse_bake_gpu_metal PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
            target_compile_features(aiverse_bake_gpu_metal PRIVATE cxx_std_20)
            set_source_files_properties(tests/bake/bake_gpu_metal.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
            target_link_libraries(aiverse_bake_gpu_metal PRIVATE aiverse_bake aiverse_models aiverse_zstd_dec Threads::Threads "-framework Metal" "-framework QuartzCore" "-framework Foundation")
            add_test(NAME bake_gpu_metal COMMAND aiverse_bake_gpu_metal)
            set_tests_properties(bake_gpu_metal PROPERTIES LABELS "GPU;METAL;BAKE" TIMEOUT 900 SKIP_RETURN_CODE 77)
        endif()
    endif()
    if(AIVERSE_VULKAN AND AIVERSE_PLATFORM STREQUAL "linux")
        add_executable(aiverse_splat_gpu_vulkan tests/render/splat_gpu_vulkan.cpp $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_splat_gpu_vulkan PRIVATE aiverse_runtime aiverse_splat)
        add_test(NAME splat_gpu_vulkan COMMAND aiverse_splat_gpu_vulkan)
        set_tests_properties(splat_gpu_vulkan PROPERTIES LABELS "SPLAT;GPU;Vulkan" TIMEOUT 600 SKIP_RETURN_CODE 77)
        add_executable(aiverse_spatium_gpu_vulkan tests/render/spatium_gpu_vulkan.cpp $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_spatium_gpu_vulkan PRIVATE aiverse_runtime)
        add_test(NAME spatium_gpu_vulkan COMMAND aiverse_spatium_gpu_vulkan)
        set_tests_properties(spatium_gpu_vulkan PROPERTIES LABELS "SPATIUM;GPU;Vulkan" TIMEOUT 600 SKIP_RETURN_CODE 77)
        add_executable(aiverse_nav_gpu_vulkan tests/render/nav_gpu_vulkan.cpp $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_nav_gpu_vulkan PRIVATE aiverse_runtime aiverse_game)
        target_compile_definitions(aiverse_nav_gpu_vulkan PRIVATE AIVERSE_NAV_GPU_MAP_GRID=1)   # map grid request batches
        add_test(NAME nav_gpu_vulkan COMMAND aiverse_nav_gpu_vulkan)
        set_tests_properties(nav_gpu_vulkan PROPERTIES LABELS "NAV;GPU;Vulkan" TIMEOUT 600 SKIP_RETURN_CODE 77)
        add_executable(aiverse_compute_gpu_vulkan tests/render/compute_gpu_vulkan.cpp engine/game/gen/GenNoise.cpp engine/audio/gen/NoteRender.cpp engine/audio/gen/MusicCompose.cpp engine/audio/gen/DescribeWords.cpp engine/voice/VoiceDsp.cpp engine/core/Fixed.cpp)
        target_include_directories(aiverse_compute_gpu_vulkan PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_features(aiverse_compute_gpu_vulkan PRIVATE cxx_std_20)
        target_link_libraries(aiverse_compute_gpu_vulkan PRIVATE aiverse_gfx_vulkan)
        target_link_libraries(aiverse_compute_gpu_vulkan PRIVATE aiverse_speech)
        target_link_libraries(aiverse_compute_gpu_vulkan PRIVATE aiverse_neural)
        add_test(NAME compute_gpu_vulkan COMMAND aiverse_compute_gpu_vulkan)
        set_tests_properties(compute_gpu_vulkan PROPERTIES LABELS "GPU;Vulkan" TIMEOUT 600 SKIP_RETURN_CODE 77)
        # MIMIC video mocap GPU twins (engine/animation/capture/GpuCapture.h), tolerance against the CPU pipeline.
        add_executable(aiverse_video_mocap_gpu_vulkan tests/render/video_mocap_gpu_vulkan.cpp)
        target_include_directories(aiverse_video_mocap_gpu_vulkan PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_features(aiverse_video_mocap_gpu_vulkan PRIVATE cxx_std_20)
        target_link_libraries(aiverse_video_mocap_gpu_vulkan PRIVATE AIVERSE::animation_ecs aiverse_gfx_vulkan aiverse_zstd_dec)
        add_test(NAME video_mocap_gpu_vulkan COMMAND aiverse_video_mocap_gpu_vulkan)
        set_tests_properties(video_mocap_gpu_vulkan PROPERTIES LABELS "GPU;Vulkan;ANIMATION" TIMEOUT 600 SKIP_RETURN_CODE 77)
        # Motion Director frame evaluation GPU twin (engine/animation/director/GpuMotionEval.h), tolerance vs evaluateStubFrame.
        add_executable(aiverse_motion_director_gpu_vulkan tests/render/motion_director_gpu_vulkan.cpp)
        target_include_directories(aiverse_motion_director_gpu_vulkan PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_features(aiverse_motion_director_gpu_vulkan PRIVATE cxx_std_20)
        target_link_libraries(aiverse_motion_director_gpu_vulkan PRIVATE AIVERSE::animation_ecs aiverse_gfx_vulkan aiverse_zstd_dec)
        add_test(NAME motion_director_gpu_vulkan COMMAND aiverse_motion_director_gpu_vulkan)
        set_tests_properties(motion_director_gpu_vulkan PROPERTIES LABELS "GPU;Vulkan;ANIMATION" TIMEOUT 600 SKIP_RETURN_CODE 77)
        # GPU lightmap baker vs the CPU path tracer (tolerance: PSNR / mean error, GPU-TWIN exempt baked output)
        add_executable(aiverse_bake_gpu_vulkan tests/bake/bake_gpu_vulkan.cpp)
        target_compile_features(aiverse_bake_gpu_vulkan PRIVATE cxx_std_20)
        target_link_libraries(aiverse_bake_gpu_vulkan PRIVATE aiverse_bake aiverse_models aiverse_zstd_dec aiverse_gfx_vulkan)
        add_test(NAME bake_gpu_vulkan COMMAND aiverse_bake_gpu_vulkan)
        set_tests_properties(bake_gpu_vulkan PROPERTIES LABELS "GPU;Vulkan;BAKE" TIMEOUT 900 SKIP_RETURN_CODE 77)
        # Twin bench: CPU reference vs GPU twin timings and parity (engine/compute/TwinBench.h, apps/twinbench)
        add_executable(aiverse_twin_bench_vulkan apps/twinbench/twin_bench_vulkan.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp)
        target_include_directories(aiverse_twin_bench_vulkan PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_features(aiverse_twin_bench_vulkan PRIVATE cxx_std_20)
        target_link_libraries(aiverse_twin_bench_vulkan PRIVATE aiverse_gfx_vulkan)
        add_test(NAME twin_bench_vulkan COMMAND aiverse_twin_bench_vulkan --reps 3 --sizes 2)
        set_tests_properties(twin_bench_vulkan PROPERTIES LABELS "GPU;Vulkan" TIMEOUT 900 SKIP_RETURN_CODE 77)
        # Game ORCA through the runtime CPU/GPU switch: per-tick checksums identical on either path
        add_executable(aiverse_game_orca_gpu_vulkan tests/compute/game_orca_gpu_vulkan.cpp $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_game_orca_gpu_vulkan PRIVATE aiverse_runtime aiverse_game)
        add_test(NAME game_orca_gpu_vulkan COMMAND aiverse_game_orca_gpu_vulkan)
        set_tests_properties(game_orca_gpu_vulkan PROPERTIES LABELS "NAV;GPU;Vulkan" TIMEOUT 600 SKIP_RETURN_CODE 77)
    endif()
    if(AIVERSE_PLATFORM STREQUAL "linux")
        add_executable(aiverse_twin_bench_gles apps/twinbench/twin_bench_gles.cpp engine/gfx/gl/GfxGL.cpp)
        target_include_directories(aiverse_twin_bench_gles PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_twin_bench_gles PRIVATE aiverse_engine EGL GLESv2)
        target_compile_features(aiverse_twin_bench_gles PRIVATE cxx_std_20)
        add_test(NAME twin_bench_gles COMMAND aiverse_twin_bench_gles --reps 3 --sizes 2)
        set_tests_properties(twin_bench_gles PROPERTIES LABELS "GPU;GLES" TIMEOUT 900 SKIP_RETURN_CODE 77 ENVIRONMENT "EGL_PLATFORM=surfaceless")
        add_executable(aiverse_game_orca_gpu_gles tests/compute/game_orca_gpu_gles.cpp engine/gfx/gl/GfxGL.cpp)
        target_include_directories(aiverse_game_orca_gpu_gles PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_game_orca_gpu_gles PRIVATE aiverse_engine aiverse_game EGL GLESv2)
        target_compile_features(aiverse_game_orca_gpu_gles PRIVATE cxx_std_20)
        add_test(NAME game_orca_gpu_gles COMMAND aiverse_game_orca_gpu_gles)
        set_tests_properties(game_orca_gpu_gles PROPERTIES LABELS "NAV;GPU;GLES" TIMEOUT 600 SKIP_RETURN_CODE 77 ENVIRONMENT "EGL_PLATFORM=surfaceless")
        add_executable(aiverse_splat_gpu_gles tests/render/splat_gpu_gles.cpp engine/gfx/gl/GfxGL.cpp)
        target_include_directories(aiverse_splat_gpu_gles PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_splat_gpu_gles PRIVATE aiverse_engine aiverse_splat EGL GLESv2)
        target_compile_features(aiverse_splat_gpu_gles PRIVATE cxx_std_20)
        add_test(NAME splat_gpu_gles COMMAND aiverse_splat_gpu_gles)
        set_tests_properties(splat_gpu_gles PROPERTIES LABELS "SPLAT;GPU;GLES" TIMEOUT 600 SKIP_RETURN_CODE 77 ENVIRONMENT "EGL_PLATFORM=surfaceless")
        add_executable(aiverse_spatium_gpu_gles tests/render/spatium_gpu_gles.cpp engine/gfx/gl/GfxGL.cpp)
        target_include_directories(aiverse_spatium_gpu_gles PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_spatium_gpu_gles PRIVATE aiverse_engine EGL GLESv2)
        target_compile_features(aiverse_spatium_gpu_gles PRIVATE cxx_std_20)
        add_test(NAME spatium_gpu_gles COMMAND aiverse_spatium_gpu_gles)
        set_tests_properties(spatium_gpu_gles PROPERTIES LABELS "SPATIUM;GPU;GLES" TIMEOUT 600 SKIP_RETURN_CODE 77 ENVIRONMENT "EGL_PLATFORM=surfaceless")
        add_executable(aiverse_nav_gpu_gles tests/render/nav_gpu_gles.cpp engine/gfx/gl/GfxGL.cpp)
        target_include_directories(aiverse_nav_gpu_gles PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_nav_gpu_gles PRIVATE aiverse_engine aiverse_game EGL GLESv2)
        target_compile_definitions(aiverse_nav_gpu_gles PRIVATE AIVERSE_NAV_GPU_MAP_GRID=1)   # map grid request batches
        target_compile_features(aiverse_nav_gpu_gles PRIVATE cxx_std_20)
        add_test(NAME nav_gpu_gles COMMAND aiverse_nav_gpu_gles)
        set_tests_properties(nav_gpu_gles PROPERTIES LABELS "NAV;GPU;GLES" TIMEOUT 600 SKIP_RETURN_CODE 77 ENVIRONMENT "EGL_PLATFORM=surfaceless")
        add_executable(aiverse_compute_gpu_gles tests/render/compute_gpu_gles.cpp engine/gfx/gl/GfxGL.cpp engine/game/gen/GenNoise.cpp engine/audio/gen/NoteRender.cpp engine/audio/gen/MusicCompose.cpp engine/audio/gen/DescribeWords.cpp engine/voice/VoiceDsp.cpp engine/core/Fixed.cpp)
        target_include_directories(aiverse_compute_gpu_gles PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_compute_gpu_gles PRIVATE EGL GLESv2)
        target_link_libraries(aiverse_compute_gpu_gles PRIVATE aiverse_speech)
        target_link_libraries(aiverse_compute_gpu_gles PRIVATE aiverse_neural)
        target_compile_features(aiverse_compute_gpu_gles PRIVATE cxx_std_20)
        add_test(NAME compute_gpu_gles COMMAND aiverse_compute_gpu_gles)
        set_tests_properties(compute_gpu_gles PROPERTIES LABELS "GPU;GLES" TIMEOUT 600 SKIP_RETURN_CODE 77 ENVIRONMENT "EGL_PLATFORM=surfaceless")
        add_executable(aiverse_video_mocap_gpu_gles tests/render/video_mocap_gpu_gles.cpp engine/gfx/gl/GfxGL.cpp)
        target_include_directories(aiverse_video_mocap_gpu_gles PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_video_mocap_gpu_gles PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec EGL GLESv2)
        target_compile_features(aiverse_video_mocap_gpu_gles PRIVATE cxx_std_20)
        add_test(NAME video_mocap_gpu_gles COMMAND aiverse_video_mocap_gpu_gles)
        set_tests_properties(video_mocap_gpu_gles PROPERTIES LABELS "GPU;GLES;ANIMATION" TIMEOUT 600 SKIP_RETURN_CODE 77 ENVIRONMENT "EGL_PLATFORM=surfaceless")
        add_executable(aiverse_motion_director_gpu_gles tests/render/motion_director_gpu_gles.cpp engine/gfx/gl/GfxGL.cpp)
        target_include_directories(aiverse_motion_director_gpu_gles PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_motion_director_gpu_gles PRIVATE AIVERSE::animation_ecs aiverse_zstd_dec EGL GLESv2)
        target_compile_features(aiverse_motion_director_gpu_gles PRIVATE cxx_std_20)
        add_test(NAME motion_director_gpu_gles COMMAND aiverse_motion_director_gpu_gles)
        set_tests_properties(motion_director_gpu_gles PROPERTIES LABELS "GPU;GLES;ANIMATION" TIMEOUT 600 SKIP_RETURN_CODE 77 ENVIRONMENT "EGL_PLATFORM=surfaceless")
        add_executable(aiverse_bake_gpu_gles tests/bake/bake_gpu_gles.cpp engine/gfx/gl/GfxGL.cpp)
        target_include_directories(aiverse_bake_gpu_gles PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_bake_gpu_gles PRIVATE aiverse_bake aiverse_models aiverse_zstd_dec EGL GLESv2)
        target_compile_features(aiverse_bake_gpu_gles PRIVATE cxx_std_20)
        add_test(NAME bake_gpu_gles COMMAND aiverse_bake_gpu_gles)
        set_tests_properties(bake_gpu_gles PROPERTIES LABELS "GPU;GLES;BAKE" TIMEOUT 900 SKIP_RETURN_CODE 77 ENVIRONMENT "EGL_PLATFORM=surfaceless")
    endif()
endif()

# Native EGL production GLDevice compute acceptance. ES3.0/WebGL2 are not
# substitutes for ES3.1. Optional higher SSBO variants report capability skips.
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "linux")
    add_executable(aiverse_lumaweave_gles_compute_test
        tests/render/lumaweave_gles_compute.cpp engine/gfx/gl/GfxGL.cpp)
    target_include_directories(aiverse_lumaweave_gles_compute_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_lumaweave_gles_compute_test PRIVATE aiverse_engine EGL GLESv2)
    target_compile_features(aiverse_lumaweave_gles_compute_test PRIVATE cxx_std_20)
    add_test(NAME lumaweave_gles_compute COMMAND aiverse_lumaweave_gles_compute_test)
    set_tests_properties(lumaweave_gles_compute PROPERTIES
        SKIP_RETURN_CODE 77 LABELS "Lighting;LumaWeave;HybridTracing;GLES;GPU" TIMEOUT 90
        ENVIRONMENT "EGL_PLATFORM=surfaceless")

    # AO-only host owns the actual Renderer/PostProcess vtable. Use the
    # packaged runtime archive (not the platform-main OBJECT list).
    add_executable(aiverse_lumaweave_gles_pbr_test tests/render/lumaweave_gles_pbr.cpp)
    target_include_directories(aiverse_lumaweave_gles_pbr_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_lumaweave_gles_pbr_test PRIVATE aiverse_client_runtime EGL GLESv2)
    target_compile_features(aiverse_lumaweave_gles_pbr_test PRIVATE cxx_std_20)
    add_test(NAME lumaweave_gles_pbr COMMAND aiverse_lumaweave_gles_pbr_test)
    set_tests_properties(lumaweave_gles_pbr PROPERTIES
        SKIP_RETURN_CODE 77 LABELS "Lighting;LumaWeave;HybridTracing;GLES;GPU;PBR" TIMEOUT 90
        ENVIRONMENT "EGL_PLATFORM=surfaceless")
endif()

if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_rt_deform_visibility_caster_test tests/render/rt_deform_visibility_caster.cpp)
    target_include_directories(aiverse_rt_deform_visibility_caster_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_rt_deform_visibility_caster_test PRIVATE aiverse_client_runtime)
    add_test(NAME rt_deform_visibility_caster COMMAND aiverse_rt_deform_visibility_caster_test)
    set_tests_properties(rt_deform_visibility_caster PROPERTIES LABELS "Lighting;RtDeform;CPU")
    if(AIVERSE_PLATFORM STREQUAL "macos" AND AIVERSE_BUILD_STRATA)
        add_executable(aiverse_terraweave_mixed_luma_scene_metal_test tests/render/terraweave_mixed_luma_scene_vulkan.cpp)
        target_compile_definitions(aiverse_terraweave_mixed_luma_scene_metal_test PRIVATE AIVERSE_TERRAIN_TEST_METAL=1)
        target_include_directories(aiverse_terraweave_mixed_luma_scene_metal_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
        target_link_libraries(aiverse_terraweave_mixed_luma_scene_metal_test PRIVATE
            aiverse_client_runtime aiverse_world aiverse_models aiverse_zstd_dec aiverse_macro_gpu)
        if(AIVERSE_ENABLE_PHYSICS)
            target_compile_definitions(aiverse_terraweave_mixed_luma_scene_metal_test PRIVATE AIVERSE_TERRAIN_TEST_CAVERNS=1)
            target_link_libraries(aiverse_terraweave_mixed_luma_scene_metal_test PRIVATE AIVERSE::physics)
            add_test(NAME terraweave_flat_caverns_luma_metal COMMAND aiverse_terraweave_mixed_luma_scene_metal_test --flat-cave)
            set_tests_properties(terraweave_flat_caverns_luma_metal PROPERTIES TIMEOUT 100 LABELS "TerraWeave;Caverns;LumaWeave;Metal;GPU")
        endif()
        add_test(NAME terraweave_mixed_luma_scene_metal COMMAND aiverse_terraweave_mixed_luma_scene_metal_test)
        set_tests_properties(terraweave_mixed_luma_scene_metal PROPERTIES
            SKIP_RETURN_CODE 77 TIMEOUT 240 LABELS "TerraWeave;LumaWeave;STRATA;ECS;Metal;GPU")
    endif()
    if(AIVERSE_VULKAN)
        add_executable(aiverse_rt_deform_visibility_vulkan_test tests/render/rt_deform_visibility_vulkan.cpp)
        target_include_directories(aiverse_rt_deform_visibility_vulkan_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_rt_deform_visibility_vulkan_test PRIVATE aiverse_runtime aiverse_gfx_vulkan aiverse_glslang)
        add_test(NAME rt_deform_visibility_vulkan_compile COMMAND aiverse_rt_deform_visibility_vulkan_test --compile-only)
        add_test(NAME rt_deform_visibility_vulkan COMMAND aiverse_rt_deform_visibility_vulkan_test)
        set_tests_properties(rt_deform_visibility_vulkan PROPERTIES SKIP_RETURN_CODE 77 LABELS "Lighting;RtDeform;Vulkan;GPU")
        add_executable(aiverse_vivid_vulkan_vertex_override_test tests/vivid/vulkan_vertex_override.cpp)
        target_include_directories(aiverse_vivid_vulkan_vertex_override_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(aiverse_vivid_vulkan_vertex_override_test PRIVATE aiverse_runtime aiverse_gfx_vulkan aiverse_glslang aiverse_vivid_actor)
        add_test(NAME vivid_vulkan_vertex_override_compile COMMAND aiverse_vivid_vulkan_vertex_override_test --compile-only)
        add_test(NAME vivid_vulkan_vertex_override COMMAND aiverse_vivid_vulkan_vertex_override_test)
        set_tests_properties(vivid_vulkan_vertex_override PROPERTIES SKIP_RETURN_CODE 77 LABELS "VIVID;Lighting;Vulkan;GPU")
        if(AIVERSE_BUILD_STRATA)
            add_executable(aiverse_terraweave_mixed_luma_scene_vulkan_test
                tests/render/terraweave_mixed_luma_scene_vulkan.cpp)
            target_include_directories(aiverse_terraweave_mixed_luma_scene_vulkan_test PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/include)
            target_link_libraries(aiverse_terraweave_mixed_luma_scene_vulkan_test PRIVATE
                aiverse_client_runtime aiverse_world aiverse_models aiverse_zstd_dec aiverse_macro_gpu aiverse_gfx_vulkan)
            add_test(NAME terraweave_mixed_luma_scene_vulkan
                COMMAND aiverse_terraweave_mixed_luma_scene_vulkan_test)
            set_tests_properties(terraweave_mixed_luma_scene_vulkan PROPERTIES
                SKIP_RETURN_CODE 77 TIMEOUT 240 LABELS "TerraWeave;LumaWeave;STRATA;ECS;Vulkan;GPU")
        endif()
    endif()
endif()

# Exercise the real CPU GI atlas -> PBR receiver, beyond source-string checks.
if(AIVERSE_BUILD_TESTS AND AIVERSE_BUILD_HDR_TESTS AND AIVERSE_DESKTOP)
    add_test(NAME lighting_dynamic_gi_gpu COMMAND aiverse_hdr_scene)
    set_tests_properties(lighting_dynamic_gi_gpu PROPERTIES
        ENVIRONMENT "AIVERSE_DYNAMIC_GI_VERIFY=1" LABELS "Lighting;GPU"
        TIMEOUT 120 RUN_SERIAL TRUE
        PASS_REGULAR_EXPRESSION "Dynamic GI GPU 5:.*PASS"
        FAIL_REGULAR_EXPRESSION "FAIL")
    if(TARGET aiverse_hdr_gl)
        add_test(NAME lighting_dynamic_gi_gl COMMAND aiverse_hdr_gl)
        set_tests_properties(lighting_dynamic_gi_gl PROPERTIES
            ENVIRONMENT "AIVERSE_DYNAMIC_GI_VERIFY=1" LABELS "Lighting;GPU"
            TIMEOUT 120 RUN_SERIAL TRUE
        PASS_REGULAR_EXPRESSION "Dynamic GI GPU 5:.*PASS"
        FAIL_REGULAR_EXPRESSION "FAIL")
    endif()
endif()

if(AIVERSE_BUILD_TESTS AND AIVERSE_BUILD_HDR_TESTS AND AIVERSE_PLATFORM STREQUAL "macos")
    add_test(NAME lighting_icb_gi_gpu COMMAND aiverse_hdr_scene)
    set_tests_properties(lighting_icb_gi_gpu PROPERTIES
        ENVIRONMENT "AIVERSE_DYNAMIC_GI_VERIFY=1;AIVERSE_ICB_GI_VERIFY=1;AIVERSE_EXPERIMENTAL_METAL_ICB=1;AIVERSE_GPU_AUTHORED_DRAWS=1;AIVERSE_GPU_ENCODED_ICB=1;AIVERSE_ICB_TRACE=1"
        LABELS "Lighting;GPU;Experimental" TIMEOUT 120 RUN_SERIAL TRUE
        PASS_REGULAR_EXPRESSION "Dynamic GI GPU 5:.*PASS" FAIL_REGULAR_EXPRESSION "FAIL")
    add_test(NAME lighting_icb_compute_gi_gpu COMMAND aiverse_hdr_scene)
    set_tests_properties(lighting_icb_compute_gi_gpu PROPERTIES
        ENVIRONMENT "AIVERSE_COMPUTE_GI_VERIFY=1;AIVERSE_ICB_GI_VERIFY=1;AIVERSE_EXPERIMENTAL_METAL_ICB=1;AIVERSE_GPU_AUTHORED_DRAWS=1;AIVERSE_GPU_ENCODED_ICB=1"
        LABELS "Lighting;GPU;Experimental" TIMEOUT 120 RUN_SERIAL TRUE
        PASS_REGULAR_EXPRESSION "Dynamic GI GPU 5:.*PASS" FAIL_REGULAR_EXPRESSION "FAIL")
    add_test(NAME lighting_compute_gi_gpu COMMAND aiverse_hdr_scene)
    set_tests_properties(lighting_compute_gi_gpu PROPERTIES
        ENVIRONMENT "AIVERSE_COMPUTE_GI_VERIFY=1" LABELS "Lighting;GPU"
        TIMEOUT 120 RUN_SERIAL TRUE
        PASS_REGULAR_EXPRESSION "Dynamic GI GPU 5:.*PASS"
        FAIL_REGULAR_EXPRESSION "FAIL")
    # Same scene plus a 9000-triangle chunk out of GI reach: residency keeps
    # the GPU path (no CPU fallback) and the pixels still match the reference.
    # Three GPU cascades in one atlas; the checked pixel lies in cascade 0.
    add_test(NAME lighting_compute_gi_gpu_cascades COMMAND aiverse_hdr_scene)
    set_tests_properties(lighting_compute_gi_gpu_cascades PROPERTIES
        ENVIRONMENT "AIVERSE_COMPUTE_GI_VERIFY=1;AIVERSE_COMPUTE_GI_CASCADES=3" LABELS "Lighting;GPU"
        TIMEOUT 120 RUN_SERIAL TRUE
        PASS_REGULAR_EXPRESSION "Dynamic GI GPU 5:.*PASS"
        FAIL_REGULAR_EXPRESSION "FAIL")
    add_test(NAME lighting_compute_gi_gpu_far_world COMMAND aiverse_hdr_scene)
    set_tests_properties(lighting_compute_gi_gpu_far_world PROPERTIES
        ENVIRONMENT "AIVERSE_COMPUTE_GI_VERIFY=1;AIVERSE_COMPUTE_GI_FAR_WORLD=1" LABELS "Lighting;GPU"
        TIMEOUT 120 RUN_SERIAL TRUE
        PASS_REGULAR_EXPRESSION "Dynamic GI GPU 5:.*PASS"
        FAIL_REGULAR_EXPRESSION "FAIL")
    # Scrolling cascades: the focus walks away (all probes recycled and zeroed)
    # and back; the re-traced probes must match the CPU reference again.
    add_test(NAME lighting_compute_gi_gpu_scroll COMMAND aiverse_hdr_scene)
    set_tests_properties(lighting_compute_gi_gpu_scroll PROPERTIES
        ENVIRONMENT "AIVERSE_COMPUTE_GI_VERIFY=1;AIVERSE_COMPUTE_GI_CASCADES=2;AIVERSE_COMPUTE_GI_SCROLL=1" LABELS "Lighting;GPU"
        TIMEOUT 120 RUN_SERIAL TRUE
        PASS_REGULAR_EXPRESSION "Dynamic GI GPU 5:.*PASS"
        FAIL_REGULAR_EXPRESSION "FAIL")
endif()

if(AIVERSE_BUILD_TESTS AND AIVERSE_BUILD_HDR_TESTS AND AIVERSE_DESKTOP)
    add_test(NAME lighting_terrain_gi_gpu COMMAND aiverse_hdr_scene)
    set_tests_properties(lighting_terrain_gi_gpu PROPERTIES
        ENVIRONMENT "AIVERSE_TERRAIN_GI_VERIFY=1" LABELS "Lighting;GPU"
        TIMEOUT 120 RUN_SERIAL TRUE PASS_REGULAR_EXPRESSION "Dynamic GI GPU 5:.*PASS" FAIL_REGULAR_EXPRESSION "FAIL")
    if(TARGET aiverse_hdr_gl)
        add_test(NAME lighting_terrain_gi_gl COMMAND aiverse_hdr_gl)
        set_tests_properties(lighting_terrain_gi_gl PROPERTIES
            ENVIRONMENT "AIVERSE_TERRAIN_GI_VERIFY=1" LABELS "Lighting;GPU"
            TIMEOUT 120 RUN_SERIAL TRUE PASS_REGULAR_EXPRESSION "Dynamic GI GPU 5:.*PASS" FAIL_REGULAR_EXPRESSION "FAIL")
    endif()
endif()

if(AIVERSE_BUILD_TESTS AND TARGET aiverse_renderbench)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(_lighting_auto_backend any)
    if(AIVERSE_PLATFORM STREQUAL "macos")
        set(_lighting_auto_backend gpu)
        # Native Metal only: a fallback-only run must not certify dual RTTs.
        add_test(NAME nereid_governor_metal_dual COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/render/verify_nereid_governor_transition.py
            $<TARGET_FILE:aiverse_renderbench> ${CMAKE_BINARY_DIR}/nereid-governor-metal
            --mode dual --require-all-dual)
        set_tests_properties(nereid_governor_metal_dual PROPERTIES
            LABELS "NEREID;Metal;GPU" RUN_SERIAL TRUE TIMEOUT 650)
    endif()
    add_test(NAME lighting_native_host COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/render/lighting_native_host.py
        $<TARGET_FILE:aiverse_renderbench> ${CMAKE_BINARY_DIR}/lighting-native-host ${_lighting_auto_backend})
    set_tests_properties(lighting_native_host PROPERTIES LABELS "Lighting;GPU" RUN_SERIAL TRUE TIMEOUT 330)
    if(TARGET aiverse_renderbench_gl)
        add_test(NAME lighting_native_host_gl COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/render/lighting_native_host.py
            $<TARGET_FILE:aiverse_renderbench_gl> ${CMAKE_BINARY_DIR}/lighting-native-host-gl cpu)
        set_tests_properties(lighting_native_host_gl PROPERTIES LABELS "Lighting;GPU" RUN_SERIAL TRUE TIMEOUT 330)
    endif()
endif()

if(AIVERSE_BUILD_TESTS AND AIVERSE_BUILD_HDR_TESTS AND AIVERSE_DESKTOP)
    add_test(NAME lighting_graph_gi_gpu COMMAND aiverse_hdr_scene)
    set_tests_properties(lighting_graph_gi_gpu PROPERTIES ENVIRONMENT "AIVERSE_DYNAMIC_GI_VERIFY=1;AIVERSE_GRAPH_GI_VERIFY=1"
        LABELS "Lighting;GPU" TIMEOUT 120 RUN_SERIAL TRUE PASS_REGULAR_EXPRESSION "Dynamic GI GPU 5:.*PASS" FAIL_REGULAR_EXPRESSION "FAIL")
    if(TARGET aiverse_hdr_gl)
        add_test(NAME lighting_graph_gi_gl COMMAND aiverse_hdr_gl)
        set_tests_properties(lighting_graph_gi_gl PROPERTIES ENVIRONMENT "AIVERSE_DYNAMIC_GI_VERIFY=1;AIVERSE_GRAPH_GI_VERIFY=1"
            LABELS "Lighting;GPU" TIMEOUT 120 RUN_SERIAL TRUE PASS_REGULAR_EXPRESSION "Dynamic GI GPU 5:.*PASS" FAIL_REGULAR_EXPRESSION "FAIL")
    endif()
endif()

if(AIVERSE_BUILD_TESTS AND AIVERSE_BUILD_HDR_TESTS AND AIVERSE_PLATFORM STREQUAL "macos")
    # PRISMA Depth of Field and Motion Blur: regular effects (no opt-in flag).
    # 2026-11-22: AO, SSR, lens flare, SMAA, lens distortion, streaks, halation, heat haze,
    # FSR 1 and histogram metering (tests/render/PrismaEffectsScene.h, prismaNewEffect).
    foreach(_fx dof motion ao ssr flare smaa distort streaks halation haze fsr histogram)
        add_test(NAME prisma_${_fx}_gpu COMMAND aiverse_hdr_scene)
        set_tests_properties(prisma_${_fx}_gpu PROPERTIES ENVIRONMENT "AIVERSE_PRISMA_EFFECT_TEST=${_fx}"
            LABELS "Lighting;GPU;Prisma" TIMEOUT 120 RUN_SERIAL TRUE
            PASS_REGULAR_EXPRESSION "PRISMA ${_fx}: (diff [0-9.]+ )?PASS" FAIL_REGULAR_EXPRESSION "FAIL")
        if(TARGET aiverse_hdr_gl)
            add_test(NAME prisma_${_fx}_gl COMMAND aiverse_hdr_gl)
            set_tests_properties(prisma_${_fx}_gl PROPERTIES ENVIRONMENT "AIVERSE_PRISMA_EFFECT_TEST=${_fx}"
                LABELS "Lighting;GPU;Prisma" TIMEOUT 120 RUN_SERIAL TRUE
                PASS_REGULAR_EXPRESSION "PRISMA ${_fx}: (diff [0-9.]+ )?PASS" FAIL_REGULAR_EXPRESSION "FAIL")
        endif()
    endforeach()
    # Baked lightmaps and probes drawn by the real renderer (sun off, pixel check).
    add_test(NAME lighting_baked_gpu COMMAND aiverse_hdr_scene)
    set_tests_properties(lighting_baked_gpu PROPERTIES ENVIRONMENT "AIVERSE_BAKED_LIGHTING_TEST=1"
        LABELS "Lighting;GPU" TIMEOUT 120 RUN_SERIAL TRUE
        PASS_REGULAR_EXPRESSION "Baked lighting: .*PASS" FAIL_REGULAR_EXPRESSION "FAIL")
    if(TARGET aiverse_hdr_gl)
        add_test(NAME lighting_baked_gl COMMAND aiverse_hdr_gl)
        set_tests_properties(lighting_baked_gl PROPERTIES ENVIRONMENT "AIVERSE_BAKED_LIGHTING_TEST=1"
            LABELS "Lighting;GPU" TIMEOUT 120 RUN_SERIAL TRUE
            PASS_REGULAR_EXPRESSION "Baked lighting: .*PASS" FAIL_REGULAR_EXPRESSION "FAIL")
    endif()
    add_test(NAME lighting_luma_gpu COMMAND aiverse_hdr_scene)
    set_tests_properties(lighting_luma_gpu PROPERTIES ENVIRONMENT "AIVERSE_LUMA_VERIFY=1"
        LABELS "Lighting;GPU" TIMEOUT 180 RUN_SERIAL TRUE
        PASS_REGULAR_EXPRESSION "Luma GPU 14:.*PASS" FAIL_REGULAR_EXPRESSION "FAIL")
endif()

if(AIVERSE_BUILD_TESTS AND TARGET aiverse_renderbench AND AIVERSE_PLATFORM STREQUAL "macos")
    add_test(NAME lighting_luma_host COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/render/lighting_luma_host.py
        $<TARGET_FILE:aiverse_renderbench> ${CMAKE_BINARY_DIR}/lighting-luma-host gpu)
    set_tests_properties(lighting_luma_host PROPERTIES LABELS "Lighting;GPU" RUN_SERIAL TRUE TIMEOUT 240)
    if(TARGET aiverse_renderbench_gl)
        add_test(NAME lighting_luma_host_gl COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/render/lighting_luma_host.py
            $<TARGET_FILE:aiverse_renderbench_gl> ${CMAKE_BINARY_DIR}/lighting-luma-host-gl legacy)
        set_tests_properties(lighting_luma_host_gl PROPERTIES LABELS "Lighting;GPU" RUN_SERIAL TRUE TIMEOUT 240)
    endif()
endif()

if(AIVERSE_BUILD_TESTS AND TARGET aiverse_models)
    add_executable(aiverse_lighting_model_geometry_test tests/render/lighting_model_geometry.cpp)
    target_include_directories(aiverse_lighting_model_geometry_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(aiverse_lighting_model_geometry_test PRIVATE aiverse_models aiverse_zstd_dec)
    add_test(NAME lighting_model_geometry COMMAND aiverse_lighting_model_geometry_test)
    set_tests_properties(lighting_model_geometry PROPERTIES LABELS "Lighting")
endif()

if(AIVERSE_BUILD_TESTS AND TARGET aiverse_renderbench)
    add_test(NAME lighting_animated_host COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/render/lighting_animated_host.py
        $<TARGET_FILE:aiverse_renderbench> ${CMAKE_BINARY_DIR}/lighting-animated-host ${_lighting_auto_backend})
    set_tests_properties(lighting_animated_host PROPERTIES LABELS "Lighting;GPU" RUN_SERIAL TRUE TIMEOUT 420)
    if(TARGET aiverse_renderbench_gl)
        add_test(NAME lighting_animated_host_gl COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/render/lighting_animated_host.py
            $<TARGET_FILE:aiverse_renderbench_gl> ${CMAKE_BINARY_DIR}/lighting-animated-host-gl cpu)
        set_tests_properties(lighting_animated_host_gl PROPERTIES LABELS "Lighting;GPU" RUN_SERIAL TRUE TIMEOUT 420)
    endif()
endif()

# ---------------------------------------------------------------------------
# Desktop HTML5 Studio host.
# ---------------------------------------------------------------------------
if(AIVERSE_BUILD_STUDIO_HTML5)
    if((APPLE AND NOT IOS) OR WIN32 OR AIVERSE_PLATFORM STREQUAL "linux")
        add_subdirectory(apps/studio-native)
        if(TARGET aiverse_place_app AND TARGET aiverse_studio_web_assets AND AIVERSE_BUILD_PLACE_CLIENT)
            if(APPLE)
                set(_place_dist "$<TARGET_BUNDLE_CONTENT_DIR:aiverse_studio>/Resources/multiplayer")
            else()
                set(_place_dist "$<TARGET_FILE_DIR:aiverse_studio>")
            endif()
            add_custom_target(aiverse_studio_place_assets
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${_place_dist}"
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:aiverse_place_app>" "${_place_dist}/$<TARGET_FILE_NAME:aiverse_place_app>"
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PROJECT_SOURCE_DIR}/examples/place/scene.json" "${_place_dist}/scene.json"
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${_place_dist}/engine/assets/lang"
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PROJECT_SOURCE_DIR}/engine/assets/lang/en.json" "${PROJECT_SOURCE_DIR}/engine/assets/lang/ru.json" "${_place_dist}/engine/assets/lang"
                DEPENDS aiverse_place_app VERBATIM)
            add_dependencies(aiverse_studio_web_assets aiverse_studio_place_assets)
        endif()
    else()
        message(WARNING "AIVERSE Studio HTML5 requires macOS, Windows or Linux")
    endif()
endif()

# Verification scripts build the editor shipped for the configured target platform.
if(TARGET aiverse_studio)
    add_custom_target(aiverse_desktop_editor DEPENDS aiverse_studio)
endif()

if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "linux" AND EXISTS "${AIVERSE_STUDIO_WEB_DIST}/index.html")
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(STUDIO_WEBKITGTK QUIET IMPORTED_TARGET webkit2gtk-4.1>=2.40)
    endif()
    if(TARGET PkgConfig::STUDIO_WEBKITGTK)
        add_executable(aiverse_studio_linux_web_assets_tests apps/studio-native/tests/StudioLinuxWebAssets.cpp)
        target_include_directories(aiverse_studio_linux_web_assets_tests PRIVATE "${PROJECT_SOURCE_DIR}")
        target_link_libraries(aiverse_studio_linux_web_assets_tests PRIVATE PkgConfig::STUDIO_WEBKITGTK)
        add_test(NAME studio_linux_web_assets COMMAND aiverse_studio_linux_web_assets_tests "${AIVERSE_STUDIO_WEB_DIST}")
        set_tests_properties(studio_linux_web_assets PROPERTIES LABELS "EDITOR;HTML" SKIP_RETURN_CODE 77 TIMEOUT 45)
    endif()
endif()

# Exercise Studio's private renderer even on Linux builds without a desktop shell.
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_gfx_vulkan AND AIVERSE_PLATFORM MATCHES "^(linux|windows|macos)$")
    add_executable(aiverse_studio_vulkan_panel_tests apps/studio-native/tests/StudioBuildingPreviewTests.cpp)
    target_compile_definitions(aiverse_studio_vulkan_panel_tests PRIVATE AIVERSE_TEST_PANEL_VULKAN=1)
    target_include_directories(aiverse_studio_vulkan_panel_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_vulkan_panel_tests PRIVATE aiverse_runtime aiverse_gfx_vulkan AIVERSE::libraries)
    add_test(NAME studio_vulkan_panel COMMAND aiverse_studio_vulkan_panel_tests "${PROJECT_SOURCE_DIR}")
    set_tests_properties(studio_vulkan_panel PROPERTIES LABELS "EDITOR;GPU;Vulkan" SKIP_RETURN_CODE 77 TIMEOUT 120)
    if(TARGET aiverse_studio_verification)
        add_dependencies(aiverse_studio_verification aiverse_studio_vulkan_panel_tests)
    endif()
endif()

# Main integration: exercise virtual material sampling and probe GI together.
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_hdr_scene AND AIVERSE_PLATFORM STREQUAL "macos")
    add_test(NAME lighting_virtual_material_gi_gpu COMMAND aiverse_hdr_scene)
    set_tests_properties(lighting_virtual_material_gi_gpu PROPERTIES
        ENVIRONMENT "AIVERSE_DYNAMIC_GI_VERIFY=1;AIVERSE_VT_GI_VERIFY=1"
        LABELS "Lighting;GPU" TIMEOUT 120 RUN_SERIAL TRUE
        PASS_REGULAR_EXPRESSION "Dynamic GI GPU 5:.*PASS" FAIL_REGULAR_EXPRESSION "FAIL")
endif()
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_modeling AND TARGET aiverse_vivid_human AND TARGET aiverse_branding)
    add_executable(aiverse_vivid_human_wardrobe_tests tests/vivid/human_wardrobe.cpp)
    target_link_libraries(aiverse_vivid_human_wardrobe_tests PRIVATE aiverse_vivid_human aiverse_modeling aiverse_branding aiverse_zstd_dec)
    add_test(NAME vivid_human_wardrobe COMMAND aiverse_vivid_human_wardrobe_tests)
endif()
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_modeling AND TARGET aiverse_vivid_human)
    add_executable(aiverse_vivid_face_shape_tests tests/vivid/human_face_shape.cpp)
    target_link_libraries(aiverse_vivid_face_shape_tests PRIVATE aiverse_vivid_human aiverse_modeling aiverse_zstd_dec)
    add_test(NAME vivid_face_shape COMMAND aiverse_vivid_face_shape_tests)
endif()

# Website capture host for LENS (tools/site/lens_showcase.cpp). Off by default; no engine behaviour.
option(AIVERSE_BUILD_SITE_SHOWCASE "Build tools/site capture hosts" OFF)
if(AIVERSE_BUILD_SITE_SHOWCASE AND AIVERSE_DESKTOP)
    add_executable(aiverse_lens_showcase tools/site/lens_showcase.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_link_libraries(aiverse_lens_showcase PRIVATE aiverse_runtime)
    # STRATA debug view, SpectraFX and MotionWeave website frames
    add_executable(aiverse_fx_showcase tools/site/fx_showcase.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_link_libraries(aiverse_fx_showcase PRIVATE aiverse_runtime aiverse_fx)
    add_executable(aiverse_anim_showcase tools/site/anim_showcase.cpp $<TARGET_OBJECTS:aiverse_runtime>)
    target_link_libraries(aiverse_anim_showcase PRIVATE aiverse_runtime)
    if(AIVERSE_BUILD_STRATA)
        add_executable(aiverse_strata_showcase tools/site/strata_showcase.cpp $<TARGET_OBJECTS:aiverse_runtime>)
        target_link_libraries(aiverse_strata_showcase PRIVATE aiverse_runtime aiverse_strata_portable)
    endif()
endif()

# DLSS runtime library next to the client (the SDK ships it as lib/Windows_x86_64/rel/nvngx_dlss.dll).
if(AIVERSE_WITH_DLSS AND TARGET aiverse_client)
    add_custom_command(TARGET aiverse_client POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${AIVERSE_DLSS_SDK_DIR}/lib/Windows_x86_64/rel/nvngx_dlss.dll" "$<TARGET_FILE_DIR:aiverse_client>"
        COMMENT "Copying nvngx_dlss.dll")
endif()

# One target that builds every PHYSIS test executable defined above, so CI and
# agents never keep a hand-written list that silently misses new tests (a
# registered CTest without its executable fails as "Not Run").
if(AIVERSE_BUILD_TESTS)
    get_property(_aiverse_all_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    set(_aiverse_physis_test_targets)
    foreach(_aiverse_target IN LISTS _aiverse_all_targets)
        if(_aiverse_target MATCHES "^aiverse_physis_.*_tests?$")
            list(APPEND _aiverse_physis_test_targets ${_aiverse_target})
            if(EMSCRIPTEN)   # the tests catch exceptions (off by default in wasm); big grids need a growable heap
                if(NOT AIVERSE_WEB_EXCEPTIONS STREQUAL "wasm")
                    target_compile_options(${_aiverse_target} PRIVATE -fexceptions)
                    target_link_options(${_aiverse_target} PRIVATE -fexceptions)
                endif()
                target_link_options(${_aiverse_target} PRIVATE -sALLOW_MEMORY_GROWTH=1)
            endif()
        endif()
    endforeach()
    add_custom_target(aiverse_physis_tests)
    if(_aiverse_physis_test_targets)
        add_dependencies(aiverse_physis_tests ${_aiverse_physis_test_targets})
    endif()
    # physis_mcp drives the MCP server binary.
    if(TARGET aiversemcp)
        add_dependencies(aiverse_physis_tests aiversemcp)
    endif()
endif()

# Dynamic open-world ownership ledger: ECS v10 persistence, rollback, deterministic transfer.
# This is an independent correctness test; no external game project required.
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_engine)
    add_executable(aiverse_region_entity_ledger_test tests/world/region_entity_ledger_test.cpp)
    target_link_libraries(aiverse_region_entity_ledger_test PRIVATE aiverse_engine aiverse_pack)
    add_test(NAME region_entity_ledger_test COMMAND aiverse_region_entity_ledger_test)
    set_tests_properties(region_entity_ledger_test PROPERTIES LABELS "World;ECS")
endif()

# Bounded shared simulation profiling, deterministic clock fixture.
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_engine)
    add_executable(aiverse_simulation_profile_test tests/simulation_profile_test.cpp)
    target_link_libraries(aiverse_simulation_profile_test PRIVATE aiverse_engine)
    add_test(NAME simulation_profile_test COMMAND aiverse_simulation_profile_test)
    set_tests_properties(simulation_profile_test PROPERTIES LABELS "ECS;EDITOR")
endif()

# W1.3: opted-in region cold-store roundtrip of real ECS component pools.
# This fixture has no external game/genre dependency.
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_engine)
    add_executable(aiverse_region_cold_store_test tests/world/region_cold_store_test.cpp)
    target_link_libraries(aiverse_region_cold_store_test PRIVATE aiverse_engine)
    add_test(NAME region_cold_store_test COMMAND aiverse_region_cold_store_test)
    set_tests_properties(region_cold_store_test PROPERTIES LABELS "World;ECS")
endif()

# S4: paused runtime vital adapter, independent native fixture.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN AND TARGET aiverse_game)
    add_executable(aiverse_runtime_vitals_test tests/runtime_vitals_test.cpp)
    target_link_libraries(aiverse_runtime_vitals_test PRIVATE aiverse_game)
    add_test(NAME runtime_vitals_test COMMAND aiverse_runtime_vitals_test)
    set_tests_properties(runtime_vitals_test PROPERTIES LABELS "ECS;EDITOR")
endif()

# W1.4: real GameCore/NativeModule command -> shared region authority runtime.
# Game map content comes from the normal external template package, not this repo.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN AND TARGET aiverse_game)
    add_executable(aiverse_region_gamecore_integration_test
        tests/world/region_gamecore_integration_test.cpp)
    target_link_libraries(aiverse_region_gamecore_integration_test PRIVATE aiverse_game)
    target_compile_definitions(aiverse_region_gamecore_integration_test PRIVATE
        AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    add_test(NAME region_gamecore_integration_test
        COMMAND aiverse_region_gamecore_integration_test)
    set_tests_properties(region_gamecore_integration_test PROPERTIES LABELS "World;ECS")
endif()

# W1.5: real GameCore world-space admission waits for published collision and
# rebuilds derived bot navigation before the first authoritative simulation tick.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN AND TARGET aiverse_authority)
    add_executable(aiverse_actor_navigation_stream_gate_test
        tests/world/actor_navigation_stream_gate_test.cpp)
    target_link_libraries(aiverse_actor_navigation_stream_gate_test PRIVATE aiverse_authority)
    add_test(NAME actor_navigation_stream_gate_test
        COMMAND aiverse_actor_navigation_stream_gate_test)
    set_tests_properties(actor_navigation_stream_gate_test PROPERTIES LABELS "World;ECS;NETWORK")
endif()

# W1.6: shared VehicleDrive/VehicleOccupant region grouping and actual
# world-space ActorHost seat-slot adapter, no external game dependency.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN AND TARGET aiverse_engine)
    add_executable(aiverse_vehicle_region_group_test
        tests/world/vehicle_region_group_test.cpp)
    target_link_libraries(aiverse_vehicle_region_group_test PRIVATE aiverse_engine)
    add_test(NAME vehicle_region_group_test COMMAND aiverse_vehicle_region_group_test)
    set_tests_properties(vehicle_region_group_test PROPERTIES LABELS "World;ECS;Vehicles")
endif()
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN AND TARGET aiverse_game AND TARGET aiverse_actor)
    add_executable(aiverse_actor_vehicle_region_group_test
        tests/world/actor_vehicle_region_group_test.cpp)
    target_link_libraries(aiverse_actor_vehicle_region_group_test PRIVATE aiverse_game aiverse_actor)
    add_test(NAME actor_vehicle_region_group_test COMMAND aiverse_actor_vehicle_region_group_test)
    set_tests_properties(actor_vehicle_region_group_test PROPERTIES LABELS "World;ECS;Vehicles")
endif()

# W1.7: actual world-space ActorHost positions (CharacterBody, Vehicle)
# share the generic W1 ledger without adding duplicate Transform components.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN AND TARGET aiverse_game AND TARGET aiverse_actor)
    add_executable(aiverse_actor_region_position_test
        tests/world/actor_region_position_test.cpp)
    target_link_libraries(aiverse_actor_region_position_test PRIVATE aiverse_game aiverse_actor)
    add_test(NAME actor_region_position_test COMMAND aiverse_actor_region_position_test)
    set_tests_properties(actor_region_position_test PROPERTIES LABELS "World;ECS;Vehicles")
endif()

# W1.8: post-tick world-space actor region ownership, occupied car group
# migration and dynamic loot tombstones. No external game content.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN AND TARGET aiverse_game AND TARGET aiverse_actor)
    add_executable(aiverse_actor_region_lifecycle_test
        tests/world/actor_region_lifecycle_test.cpp)
    target_link_libraries(aiverse_actor_region_lifecycle_test PRIVATE aiverse_game aiverse_actor)
    add_test(NAME actor_region_lifecycle_test COMMAND aiverse_actor_region_lifecycle_test)
    set_tests_properties(actor_region_lifecycle_test PROPERTIES LABELS "World;ECS;Vehicles")
endif()

# W1.40: ActorHost region residency. Parked loot/vehicles, wake before an
# observer arrives, native save/rollback and a seamless drive whose gameplay
# projection matches an all-resident reference run on every tick.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN AND TARGET aiverse_game AND TARGET aiverse_actor)
    add_executable(aiverse_actor_region_residency_test
        tests/world/actor_region_residency_test.cpp)
    target_link_libraries(aiverse_actor_region_residency_test PRIVATE aiverse_game aiverse_actor)
    add_test(NAME actor_region_residency_test COMMAND aiverse_actor_region_residency_test)
    set_tests_properties(actor_region_residency_test PROPERTIES LABELS "World;ECS;Vehicles" TIMEOUT 300)
endif()

# W1.9: staged movement admission. Real ActorHost/CollisionStream must refuse
# a tick until all requested destination collision is resident.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN AND TARGET aiverse_authority)
    add_executable(aiverse_actor_region_admission_test
        tests/world/actor_region_admission_test.cpp)
    target_link_libraries(aiverse_actor_region_admission_test PRIVATE aiverse_authority)
    add_test(NAME actor_region_admission_test
        COMMAND aiverse_actor_region_admission_test)
    set_tests_properties(actor_region_admission_test PROPERTIES LABELS "World;ECS;NETWORK")
endif()

# W1.11: shared VehicleRace race-grid and checkpoint respawn targets,
# consumed by the existing ActorHost pre-tick streamed collision gate.
if(AIVERSE_BUILD_TESTS AND TARGET aiverse_vehicles)
    add_executable(aiverse_race_region_respawn_gate_test
        tests/world/race_region_respawn_gate_test.cpp)
    target_link_libraries(aiverse_race_region_respawn_gate_test PRIVATE aiverse_vehicles)
    add_test(NAME race_region_respawn_gate_test
        COMMAND aiverse_race_region_respawn_gate_test)
    set_tests_properties(race_region_respawn_gate_test PROPERTIES LABELS "World;Vehicles")
endif()

# W1.15: opt-in deterministic ECS lifecycle dirtiness and rollback-safe
# coalescing. Gameplay actors still retain legacy correctness scans.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN AND TARGET aiverse_engine)
    add_executable(aiverse_region_dirty_queue_test
        tests/world/region_dirty_queue_test.cpp)
    target_link_libraries(aiverse_region_dirty_queue_test PRIVATE aiverse_engine)
    add_test(NAME region_dirty_queue_test COMMAND aiverse_region_dirty_queue_test)
    set_tests_properties(region_dirty_queue_test PROPERTIES LABELS "World;ECS")
endif()

# Warcraft III source importer: no game data or StormLib is required for these
# synthetic format/parser/map-writer acceptance cases. Native integration is a
# separate acceptance gate when a licensed Warcraft III map is available.
if(AIVERSE_BUILD_TESTS)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME warcraft3_importer_python
            COMMAND ${Python3_EXECUTABLE} -m unittest discover
                -s ${CMAKE_CURRENT_SOURCE_DIR}/tests/tools
                -p "test_warcraft3*.py" -v)
        set_tests_properties(warcraft3_importer_python PROPERTIES LABELS "TOOLS;IMPORT")
    endif()
endif()

if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_texture_graph_pipeline_cache_tests tests/render/texture_graph_pipeline_cache.cpp)
    target_include_directories(aiverse_texture_graph_pipeline_cache_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_texture_graph_pipeline_cache_tests PRIVATE cxx_std_20)
    add_test(NAME texture_graph_pipeline_cache COMMAND aiverse_texture_graph_pipeline_cache_tests)
    add_executable(aiverse_texture_graph_shared_scratch_tests tests/render/texture_graph_shared_scratch.cpp)
    target_include_directories(aiverse_texture_graph_shared_scratch_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_texture_graph_shared_scratch_tests PRIVATE cxx_std_20)
    add_test(NAME texture_graph_shared_scratch COMMAND aiverse_texture_graph_shared_scratch_tests)
endif()

if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_texture_graph_liveness_tests tests/render/texture_graph_liveness.cpp)
    target_include_directories(aiverse_texture_graph_liveness_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_texture_graph_liveness_tests PRIVATE cxx_std_20)
    add_test(NAME texture_graph_liveness COMMAND aiverse_texture_graph_liveness_tests)
endif()

if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_texture_graph_pass_schedule_tests tests/render/texture_graph_pass_schedule.cpp)
    target_include_directories(aiverse_texture_graph_pass_schedule_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_texture_graph_pass_schedule_tests PRIVATE cxx_std_20)
    add_test(NAME texture_graph_pass_schedule COMMAND aiverse_texture_graph_pass_schedule_tests)
endif()

if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_texture_graph_dag_lowering_tests tests/render/texture_graph_dag_lowering.cpp)
    target_include_directories(aiverse_texture_graph_dag_lowering_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_texture_graph_dag_lowering_tests PRIVATE cxx_std_20)
    add_test(NAME texture_graph_dag_lowering COMMAND aiverse_texture_graph_dag_lowering_tests)
    add_executable(aiverse_texture_graph_output_reuse_tests tests/render/texture_graph_output_reuse.cpp)
    target_include_directories(aiverse_texture_graph_output_reuse_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_texture_graph_output_reuse_tests PRIVATE cxx_std_20)
    add_test(NAME texture_graph_output_reuse COMMAND aiverse_texture_graph_output_reuse_tests)
    add_executable(aiverse_texture_graph_image_pins_tests tests/render/texture_graph_image_pins.cpp)
    target_include_directories(aiverse_texture_graph_image_pins_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_texture_graph_image_pins_tests PRIVATE cxx_std_20)
    add_test(NAME texture_graph_image_pins COMMAND aiverse_texture_graph_image_pins_tests)
    add_executable(aiverse_texture_graph_group_profile_tests tests/render/texture_graph_group_profile.cpp)
    target_include_directories(aiverse_texture_graph_group_profile_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_texture_graph_group_profile_tests PRIVATE cxx_std_20)
    add_test(NAME texture_graph_group_profile COMMAND aiverse_texture_graph_group_profile_tests)
    add_executable(aiverse_vulkan_scope_timing_tests tests/render/vulkan_scope_timing.cpp)
    target_include_directories(aiverse_vulkan_scope_timing_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_vulkan_scope_timing_tests PRIVATE cxx_std_20)
    add_test(NAME vulkan_scope_timing COMMAND aiverse_vulkan_scope_timing_tests)
    add_executable(aiverse_texture_graph_request_queue_tests tests/render/texture_graph_request_queue.cpp)
    target_include_directories(aiverse_texture_graph_request_queue_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_texture_graph_request_queue_tests PRIVATE cxx_std_20)
    add_test(NAME texture_graph_request_queue COMMAND aiverse_texture_graph_request_queue_tests)
endif()

if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_texture_graph_kernel_source_tests tests/render/texture_graph_kernel_source.cpp)
    target_include_directories(aiverse_texture_graph_kernel_source_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_texture_graph_kernel_source_tests PRIVATE cxx_std_20)
    add_test(NAME texture_graph_kernel_source COMMAND aiverse_texture_graph_kernel_source_tests)
endif()

if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_texture_graph_materialized_dispatch_tests tests/render/texture_graph_materialized_dispatch.cpp)
    target_include_directories(aiverse_texture_graph_materialized_dispatch_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_texture_graph_materialized_dispatch_tests PRIVATE cxx_std_20)
    add_test(NAME texture_graph_materialized_dispatch COMMAND aiverse_texture_graph_materialized_dispatch_tests)
endif()

if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_texture_graph_gpu_resource_cache_tests tests/render/texture_graph_gpu_resource_cache.cpp)
    target_include_directories(aiverse_texture_graph_gpu_resource_cache_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_texture_graph_gpu_resource_cache_tests PRIVATE cxx_std_20)
    add_test(NAME texture_graph_gpu_resource_cache COMMAND aiverse_texture_graph_gpu_resource_cache_tests)
    set_tests_properties(texture_graph_gpu_resource_cache PROPERTIES LABELS "TEXTURE_GRAPH;RHI")
endif()

if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_texture_graph_fusion_tests tests/render/texture_graph_fusion.cpp)
    target_include_directories(aiverse_texture_graph_fusion_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_texture_graph_fusion_tests PRIVATE cxx_std_20)
    add_test(NAME texture_graph_fusion COMMAND aiverse_texture_graph_fusion_tests)
    set_tests_properties(texture_graph_fusion PROPERTIES LABELS "TEXTURE_GRAPH;RHI")
endif()

if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_texture_graph_gpu_texture_transfer_tests tests/render/texture_graph_gpu_texture_transfer.cpp)
    target_include_directories(aiverse_texture_graph_gpu_texture_transfer_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_texture_graph_gpu_texture_transfer_tests PRIVATE cxx_std_20)
    add_test(NAME texture_graph_gpu_texture_transfer COMMAND aiverse_texture_graph_gpu_texture_transfer_tests)
    set_tests_properties(texture_graph_gpu_texture_transfer PROPERTIES LABELS "TEXTURE_GRAPH;RHI")
endif()

option(AIVERSE_TEXTURE_GRAPH_GPU_COPY_TESTS "Opt-in real GPU-only storage buffer to texture acceptance" OFF)
if(AIVERSE_BUILD_TESTS AND AIVERSE_TEXTURE_GRAPH_GPU_COPY_TESTS)
    if(TARGET aiverse_gfx_vulkan)
        add_executable(aiverse_texture_graph_gpu_copy_vulkan_test tests/render/texture_graph_gpu_copy_vulkan.cpp)
        target_link_libraries(aiverse_texture_graph_gpu_copy_vulkan_test PRIVATE aiverse_gfx_vulkan Threads::Threads)
        target_compile_features(aiverse_texture_graph_gpu_copy_vulkan_test PRIVATE cxx_std_20)
        add_test(NAME texture_graph_gpu_copy_vulkan COMMAND aiverse_texture_graph_gpu_copy_vulkan_test)
        set_tests_properties(texture_graph_gpu_copy_vulkan PROPERTIES LABELS "TEXTURE_GRAPH;GPU;Vulkan" TIMEOUT 120 RUN_SERIAL TRUE)
    endif()
    if(AIVERSE_PLATFORM STREQUAL "macos")
        add_executable(aiverse_texture_graph_gpu_copy_metal_test tests/render/texture_graph_gpu_copy_metal.mm engine/gfx/metal/GfxMetal.mm)
        target_include_directories(aiverse_texture_graph_gpu_copy_metal_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_options(aiverse_texture_graph_gpu_copy_metal_test PRIVATE "-fobjc-arc")
        target_compile_features(aiverse_texture_graph_gpu_copy_metal_test PRIVATE cxx_std_20)
        target_link_libraries(aiverse_texture_graph_gpu_copy_metal_test PRIVATE Threads::Threads "-framework Metal" "-framework QuartzCore" "-framework Foundation")
        add_test(NAME texture_graph_gpu_copy_metal COMMAND aiverse_texture_graph_gpu_copy_metal_test)
        set_tests_properties(texture_graph_gpu_copy_metal PROPERTIES LABELS "TEXTURE_GRAPH;GPU;Metal" TIMEOUT 120 RUN_SERIAL TRUE)
    endif()
    if(NOT TARGET aiverse_texture_graph_gpu_copy_vulkan_test AND NOT TARGET aiverse_texture_graph_gpu_copy_metal_test)
        message(FATAL_ERROR "GPU texture copy acceptance requested but neither Metal nor Vulkan was configured")
    endif()
endif()

if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_texture_graph_gpu_texture_budget_tests tests/render/texture_graph_gpu_texture_budget.cpp)
    target_include_directories(aiverse_texture_graph_gpu_texture_budget_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_texture_graph_gpu_texture_budget_tests PRIVATE cxx_std_20)
    add_test(NAME texture_graph_gpu_texture_budget COMMAND aiverse_texture_graph_gpu_texture_budget_tests)
    set_tests_properties(texture_graph_gpu_texture_budget PROPERTIES LABELS "TEXTURE_GRAPH;RHI")
endif()

if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_live_appearance_material_target_tests tests/view/live_appearance_material_target.cpp)
    target_include_directories(aiverse_live_appearance_material_target_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_live_appearance_material_target_tests PRIVATE cxx_std_20)
    add_test(NAME view_live_appearance_material_target COMMAND aiverse_live_appearance_material_target_tests)
endif()

# Opt-in hardware/driver acceptance of the production native texture graph owner.
# A requested backend without a device is a failure, never a green skip.
# Public native graph API, header-only; the host supplies its graphics device.
add_library(aiverse_texture_graph_gpu INTERFACE)
add_library(AIVERSE::texture_graph_gpu ALIAS aiverse_texture_graph_gpu)
target_include_directories(aiverse_texture_graph_gpu INTERFACE "${PROJECT_SOURCE_DIR}")
target_compile_features(aiverse_texture_graph_gpu INTERFACE cxx_std_20)
target_link_libraries(aiverse_texture_graph_gpu INTERFACE aiverse_models AIVERSE::View aiverse_zstd_dec)

option(AIVERSE_TEXTURE_GRAPH_GPU_TESTS "Opt-in native texture graph GPU acceptance" OFF)
if(AIVERSE_BUILD_TESTS AND AIVERSE_TEXTURE_GRAPH_GPU_TESTS)
    if(TARGET aiverse_gfx_vulkan)
        add_executable(aiverse_texture_graph_vulkan_gpu_test tests/render/texture_graph_gpu_acceptance_vulkan.cpp)
        target_link_libraries(aiverse_texture_graph_vulkan_gpu_test PRIVATE AIVERSE::texture_graph_gpu aiverse_gfx_vulkan Threads::Threads)
        target_compile_features(aiverse_texture_graph_vulkan_gpu_test PRIVATE cxx_std_20)
        add_test(NAME texture_graph_vulkan_gpu COMMAND aiverse_texture_graph_vulkan_gpu_test)
        set_tests_properties(texture_graph_vulkan_gpu PROPERTIES LABELS "TEXTURE_GRAPH;GPU;Vulkan" TIMEOUT 240 RUN_SERIAL TRUE)
        add_test(NAME texture_graph_vulkan_offscreen COMMAND aiverse_texture_graph_vulkan_gpu_test --offscreen)
        set_tests_properties(texture_graph_vulkan_offscreen PROPERTIES LABELS "TEXTURE_GRAPH;GPU;Vulkan;EDITOR" TIMEOUT 240 RUN_SERIAL TRUE)
    endif()
    if(AIVERSE_PLATFORM STREQUAL "macos")
        add_executable(aiverse_texture_graph_metal_gpu_test tests/render/texture_graph_gpu_acceptance_metal.mm engine/gfx/metal/GfxMetal.mm)
        target_compile_options(aiverse_texture_graph_metal_gpu_test PRIVATE "-fobjc-arc")
        target_compile_features(aiverse_texture_graph_metal_gpu_test PRIVATE cxx_std_20)
        target_link_libraries(aiverse_texture_graph_metal_gpu_test PRIVATE AIVERSE::texture_graph_gpu Threads::Threads "-framework Metal" "-framework QuartzCore" "-framework Foundation")
        add_test(NAME texture_graph_metal_gpu COMMAND aiverse_texture_graph_metal_gpu_test)
        set_tests_properties(texture_graph_metal_gpu PROPERTIES LABELS "TEXTURE_GRAPH;GPU;Metal" TIMEOUT 240 RUN_SERIAL TRUE)
        add_test(NAME texture_graph_metal_offscreen COMMAND aiverse_texture_graph_metal_gpu_test --offscreen)
        set_tests_properties(texture_graph_metal_offscreen PROPERTIES LABELS "TEXTURE_GRAPH;GPU;Metal;EDITOR" TIMEOUT 240 RUN_SERIAL TRUE ENVIRONMENT "AIVERSE_TEXTURE_GRAPH_REQUIRE_GPU_TIMINGS=1")
    endif()
    if(NOT TARGET aiverse_texture_graph_vulkan_gpu_test AND NOT TARGET aiverse_texture_graph_metal_gpu_test)
        message(FATAL_ERROR "Texture graph GPU acceptance requested but no Metal or Vulkan backend was configured")
    endif()
endif()

# Stage55: full native Caverns fixtures use the same CTest entry point.
if(AIVERSE_BUILD_TESTS AND AIVERSE_DESKTOP AND NOT EMSCRIPTEN)
    include(tests/caverns/IntegrationTests.cmake)
endif()

# MARKUP portable model, clipboard, and opaque readback decoding contracts.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_markup_session_tests tests/markup/markup_session.cpp)
    target_include_directories(aiverse_markup_session_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_session_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_markup_session_tests PRIVATE Threads::Threads)
    add_test(NAME markup_session COMMAND aiverse_markup_session_tests)
    set_tests_properties(markup_session PROPERTIES LABELS "MARKUP;RHI")
endif()

# MARKUP frame-tagged conservative UI geometry coverage.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_markup_ui_coverage_tests tests/markup/markup_ui_coverage.cpp)
    target_include_directories(aiverse_markup_ui_coverage_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_ui_coverage_tests PRIVATE cxx_std_20)
    add_test(NAME markup_ui_coverage COMMAND aiverse_markup_ui_coverage_tests)
    set_tests_properties(markup_ui_coverage PROPERTIES LABELS "MARKUP")
endif()

# MARKUP native UI-layer alpha decoder and bounded statistics (portable).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_markup_alpha_stats_tests tests/markup/markup_alpha_stats.cpp)
    target_include_directories(aiverse_markup_alpha_stats_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_alpha_stats_tests PRIVATE cxx_std_20)
    add_test(NAME markup_alpha_stats COMMAND aiverse_markup_alpha_stats_tests)
    set_tests_properties(markup_alpha_stats PROPERTIES LABELS "MARKUP")
endif()

# MARKUP shared UNORM8 channel decoder and reactive-mask statistics.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_markup_reactive_stats_tests tests/markup/markup_reactive_stats.cpp)
    target_include_directories(aiverse_markup_reactive_stats_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_reactive_stats_tests PRIVATE cxx_std_20)
    add_test(NAME markup_reactive_stats COMMAND aiverse_markup_reactive_stats_tests)
    set_tests_properties(markup_reactive_stats PROPERTIES LABELS "MARKUP")
endif()

# MARKUP frame-scoped PRISMA execution evidence (portable).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_markup_post_execution_tests tests/markup/markup_post_execution.cpp)
    target_include_directories(aiverse_markup_post_execution_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_post_execution_tests PRIVATE cxx_std_20)
    add_test(NAME markup_post_execution COMMAND aiverse_markup_post_execution_tests)
    set_tests_properties(markup_post_execution PROPERTIES LABELS "MARKUP")
endif()

# MARKUP Studio drawable capture slot and frame identity (portable).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_markup_studio_capture_tests tests/markup/markup_studio_capture.cpp)
    target_include_directories(aiverse_markup_studio_capture_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_studio_capture_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_markup_studio_capture_tests PRIVATE Threads::Threads)
    add_test(NAME markup_studio_capture COMMAND aiverse_markup_studio_capture_tests)
    set_tests_properties(markup_studio_capture PROPERTIES LABELS "MARKUP;EDITOR")
endif()

# MARKUP Studio-only owner lease (portable).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_markup_agent_journal_tests tests/markup/markup_agent_journal.cpp)
    target_include_directories(aiverse_markup_agent_journal_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_agent_journal_tests PRIVATE cxx_std_20)
    add_test(NAME markup_agent_journal COMMAND aiverse_markup_agent_journal_tests)
    set_tests_properties(markup_agent_journal PROPERTIES LABELS "MARKUP;EDITOR")
    add_executable(aiverse_markup_fresh_recheck_tests tests/markup/markup_fresh_recheck.cpp)
    target_include_directories(aiverse_markup_fresh_recheck_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_fresh_recheck_tests PRIVATE cxx_std_20)
    add_test(NAME markup_fresh_recheck COMMAND aiverse_markup_fresh_recheck_tests)
    set_tests_properties(markup_fresh_recheck PROPERTIES LABELS "MARKUP;EDITOR")
    add_executable(aiverse_markup_shortcut_input_tests tests/markup/markup_shortcut_input.cpp)
    target_include_directories(aiverse_markup_shortcut_input_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_shortcut_input_tests PRIVATE cxx_std_20)
    add_test(NAME markup_shortcut_input COMMAND aiverse_markup_shortcut_input_tests)
    set_tests_properties(markup_shortcut_input PROPERTIES LABELS "MARKUP;INPUT")
    add_executable(aiverse_markup_drawing_input_tests tests/markup/markup_drawing_input.cpp)
    target_include_directories(aiverse_markup_drawing_input_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_drawing_input_tests PRIVATE cxx_std_20)
    add_test(NAME markup_drawing_input COMMAND aiverse_markup_drawing_input_tests)
    set_tests_properties(markup_drawing_input PROPERTIES LABELS "MARKUP;INPUT")
    add_executable(aiverse_markup_view_tests tests/markup/markup_view.cpp)
    target_include_directories(aiverse_markup_view_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_view_tests PRIVATE cxx_std_20)
    add_test(NAME markup_view COMMAND aiverse_markup_view_tests)
    set_tests_properties(markup_view PROPERTIES LABELS "MARKUP;INPUT")
    add_executable(aiverse_markup_agent_review_tests tests/markup/markup_agent_review.cpp)
    target_include_directories(aiverse_markup_agent_review_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_agent_review_tests PRIVATE cxx_std_20)
    add_test(NAME markup_agent_review COMMAND aiverse_markup_agent_review_tests)
    set_tests_properties(markup_agent_review PROPERTIES LABELS "MARKUP;EDITOR")
    add_executable(aiverse_markup_history_tests tests/markup/markup_history.cpp engine/pack/Sha256.cpp)
    target_include_directories(aiverse_markup_history_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_history_tests PRIVATE cxx_std_20)
    add_test(NAME markup_history COMMAND aiverse_markup_history_tests)
    set_tests_properties(markup_history PROPERTIES LABELS "MARKUP;EDITOR")
    add_executable(aiverse_markup_frame_delivery_tests tests/markup/markup_frame_delivery.cpp)
    target_include_directories(aiverse_markup_frame_delivery_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_frame_delivery_tests PRIVATE cxx_std_20)
    add_test(NAME markup_frame_delivery COMMAND aiverse_markup_frame_delivery_tests)
    set_tests_properties(markup_frame_delivery PROPERTIES LABELS "MARKUP;EDITOR;LIVEPATCH")
    add_executable(aiverse_markup_native_identity_tests tests/markup/markup_native_identity.cpp engine/pack/Sha256.cpp)
    target_include_directories(aiverse_markup_native_identity_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_native_identity_tests PRIVATE cxx_std_20)
    add_test(NAME markup_native_identity COMMAND aiverse_markup_native_identity_tests)
    set_tests_properties(markup_native_identity PROPERTIES LABELS "MARKUP;EDITOR;LIVEPATCH")
    add_executable(aiverse_markup_reviewed_draft_tests tests/markup/markup_reviewed_draft.cpp)
    target_include_directories(aiverse_markup_reviewed_draft_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_reviewed_draft_tests PRIVATE cxx_std_20)
    add_test(NAME markup_reviewed_draft COMMAND aiverse_markup_reviewed_draft_tests)
    set_tests_properties(markup_reviewed_draft PROPERTIES LABELS "MARKUP;EDITOR;LIVEPATCH")
    add_executable(aiverse_markup_object_authority_tests tests/markup/markup_object_authority.cpp)
    target_include_directories(aiverse_markup_object_authority_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_object_authority_tests PRIVATE cxx_std_20)
    add_test(NAME markup_object_authority COMMAND aiverse_markup_object_authority_tests)
    set_tests_properties(markup_object_authority PROPERTIES LABELS "MARKUP;EDITOR;LIVEPATCH")
endif()

# MARKUP local Object transaction review gates (portable, actual shared Session).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_markup_object_outcome_tests tests/markup/markup_object_outcome.cpp)
    target_include_directories(aiverse_markup_object_outcome_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_object_outcome_tests PRIVATE cxx_std_20)
    add_test(NAME markup_object_outcome COMMAND aiverse_markup_object_outcome_tests)
    set_tests_properties(markup_object_outcome PROPERTIES LABELS "MARKUP;EDITOR;LIVEPATCH")
    add_executable(aiverse_markup_object_transaction_tests tests/markup/markup_object_transaction.cpp engine/pack/Sha256.cpp)
    target_include_directories(aiverse_markup_object_transaction_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_object_transaction_tests PRIVATE cxx_std_20)
    add_test(NAME markup_object_transaction COMMAND aiverse_markup_object_transaction_tests)
    set_tests_properties(markup_object_transaction PROPERTIES LABELS "MARKUP;EDITOR;LIVEPATCH")
endif()

# MARKUP same-pause frame refresh lifecycle (portable).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_markup_refresh_tests tests/markup/markup_refresh.cpp)
    target_include_directories(aiverse_markup_refresh_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_refresh_tests PRIVATE cxx_std_20)
    add_test(NAME markup_refresh COMMAND aiverse_markup_refresh_tests)
    set_tests_properties(markup_refresh PROPERTIES LABELS "MARKUP;EDITOR")
endif()

# MARKUP Scene document/camera capture identity (portable).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_markup_scene_capture_tests tests/markup/markup_scene_capture.cpp)
    target_include_directories(aiverse_markup_scene_capture_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_scene_capture_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_markup_scene_capture_tests PRIVATE Threads::Threads)
    add_test(NAME markup_scene_capture COMMAND aiverse_markup_scene_capture_tests)
    set_tests_properties(markup_scene_capture PROPERTIES LABELS "MARKUP;EDITOR")
endif()

# MARKUP developer-edit authoring (LivePatch Object payloads) and history thread.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_markup_edits_tests tests/markup/markup_edits.cpp)
    target_include_directories(aiverse_markup_edits_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_edits_tests PRIVATE cxx_std_20)
    add_test(NAME markup_edits COMMAND aiverse_markup_edits_tests)
    set_tests_properties(markup_edits PROPERTIES LABELS "MARKUP")
endif()

# MARKUP redaction: paint-over regions and text scrubbing before export.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_markup_redact_tests tests/markup/markup_redact.cpp)
    target_include_directories(aiverse_markup_redact_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_redact_tests PRIVATE cxx_std_20)
    add_test(NAME markup_redact COMMAND aiverse_markup_redact_tests)
    set_tests_properties(markup_redact PROPERTIES LABELS "MARKUP")
endif()

# MARKUP local clip diagnostic counters (portable, no GPU).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_markup_perf_tests tests/markup/markup_perf.cpp)
    target_include_directories(aiverse_markup_perf_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_perf_tests PRIVATE cxx_std_20)
    add_test(NAME markup_perf COMMAND aiverse_markup_perf_tests)
    set_tests_properties(markup_perf PROPERTIES LABELS "MARKUP")
endif()

# MARKUP short clip ring buffer.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_markup_clip_tests tests/markup/markup_clip.cpp)
    target_include_directories(aiverse_markup_clip_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(aiverse_markup_clip_tests PRIVATE cxx_std_20)
    add_test(NAME markup_clip COMMAND aiverse_markup_clip_tests)
    set_tests_properties(markup_clip PROPERTIES LABELS "MARKUP")
endif()

# MARKUP repro bundle: deterministic replay to the marked frame, with developer
# edits authored by MarkupEdits and applied by the LivePatch Object owner.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_markup_causes_tests tests/markup/markup_causes.cpp)
    target_include_directories(aiverse_markup_causes_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_markup_causes_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_markup_causes_tests PRIVATE aiverse_engine aiverse_imgui aiverse_i18n_tables)
    add_test(NAME markup_causes COMMAND aiverse_markup_causes_tests)
    set_tests_properties(markup_causes PROPERTIES LABELS "MARKUP" WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

    if(EXISTS "${AIVERSE_TEMPLATES_DIR}/skirmish/maps/valley.json" AND AIVERSE_GAME_WITH_USER_SCRIPTS)
        add_executable(aiverse_markup_causes_game tests/markup/markup_causes_game.cpp engine/pack/Sha256.cpp)
        target_link_libraries(aiverse_markup_causes_game PRIVATE aiverse_game)
        add_test(NAME markup_causes_game COMMAND aiverse_markup_causes_game "${AIVERSE_TEMPLATES_DIR}/skirmish")
        set_tests_properties(markup_causes_game PROPERTIES LABELS "MARKUP;ECS" TIMEOUT 90)
    endif()

    # Dedicated packed fixture with the pinned Python Bridge SDK. Never enabled in a shipped client.
    if(AIVERSE_MARKUP_TRACE_TEST)
        if(NOT APPLE OR IOS OR NOT TARGET aiverse_client OR NOT AIVERSE_BRIDGE_ORIGIN OR
           NOT AIVERSE_CONTENT_PACK OR NOT Python3_EXECUTABLE OR NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
            message(FATAL_ERROR "MARKUP trace test requires a macOS Debug client, Bridge identity, Python and fixture pack")
        endif()
        target_compile_definitions(aiverse_client PRIVATE AIVERSE_MARKUP_TRACE_TEST=1)
        # A translated Intel CTest otherwise launches universal Python as
        # x86_64, even for an arm64 build with native Bridge SDK extensions.
        set(_markup_trace_python "${Python3_EXECUTABLE}")
        if(CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
            list(PREPEND _markup_trace_python /usr/bin/arch -arm64)
        endif()
        add_test(NAME markup_trace_host COMMAND ${_markup_trace_python} -B
                 "${PROJECT_SOURCE_DIR}/tests/markup/trace_host.py" "$<TARGET_FILE:aiverse_client>" "${AIVERSE_CONTENT_PACK}")
        set_tests_properties(markup_trace_host PROPERTIES LABELS "MARKUP;GPU;Metal" TIMEOUT 210)
    endif()

    add_executable(aiverse_markup_repro_tests tests/markup/markup_repro.cpp)
    target_include_directories(aiverse_markup_repro_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_markup_repro_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_markup_repro_tests PRIVATE aiverse_game aiverse_actor)
    add_test(NAME markup_repro COMMAND aiverse_markup_repro_tests)
    set_tests_properties(markup_repro PROPERTIES LABELS "MARKUP")
endif()

if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos")
    add_executable(aiverse_selection_window_metal tests/render/selection_window_metal.cpp)
    target_link_libraries(aiverse_selection_window_metal PRIVATE aiverse_client_runtime Threads::Threads)
    add_test(NAME selection_window_metal COMMAND aiverse_selection_window_metal)
    set_tests_properties(selection_window_metal PROPERTIES LABELS "GPU;Metal;Renderer3D" TIMEOUT 180
        ENVIRONMENT "AIVERSE_BACKGROUND=1")
    add_executable(aiverse_selection_outline_metal tests/render/selection_outline_metal.cpp)
    target_link_libraries(aiverse_selection_outline_metal PRIVATE aiverse_client_runtime Threads::Threads)
    add_test(NAME selection_outline_metal COMMAND aiverse_selection_outline_metal)
    set_tests_properties(selection_outline_metal PROPERTIES LABELS "GPU;Metal;Renderer3D" TIMEOUT 180)
endif()

# MARKUP native opaque replay acceptance on the production Renderer3D/PRISMA.
# The producer is Debug-only; a Release (NDEBUG) build exits 77 (skipped).
if(AIVERSE_BUILD_TESTS AND AIVERSE_PLATFORM STREQUAL "macos")
    add_executable(aiverse_markup_causes_metal tests/markup/markup_causes.cpp tests/markup/markup_causes_metal.mm
        engine/render/ImGuiLayer.cpp engine/gfx/metal/GfxMetal.mm)
    target_compile_definitions(aiverse_markup_causes_metal PRIVATE AIVERSE_CAUSES_METAL=1)
    set_source_files_properties(tests/markup/markup_causes_metal.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(aiverse_markup_causes_metal PRIVATE aiverse_engine aiverse_imgui aiverse_i18n_tables
        "-framework Metal" "-framework QuartzCore" "-framework Foundation")
    add_test(NAME markup_causes_metal COMMAND aiverse_markup_causes_metal)
    set_tests_properties(markup_causes_metal PROPERTIES LABELS "MARKUP;GPU;Metal" SKIP_RETURN_CODE 77
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" TIMEOUT 60)

    add_executable(aiverse_markup_opaque_metal tests/markup/markup_opaque_native.cpp)
    target_link_libraries(aiverse_markup_opaque_metal PRIVATE aiverse_client_runtime Threads::Threads)
    add_test(NAME markup_opaque_metal COMMAND aiverse_markup_opaque_metal)
    set_tests_properties(markup_opaque_metal PROPERTIES
        LABELS "MARKUP;GPU;Metal;Renderer3D" SKIP_RETURN_CODE 77 TIMEOUT 180
        ENVIRONMENT "AIVERSE_MACRO_LOCAL_TILES=0;AIVERSE_MACRO_AUTO_DETAIL=0")
endif()
if(AIVERSE_BUILD_TESTS AND AIVERSE_DESKTOP AND NOT EMSCRIPTEN AND TARGET aiverse_gfx_vulkan)
    add_executable(aiverse_markup_opaque_vulkan tests/markup/markup_opaque_native.cpp)
    target_compile_definitions(aiverse_markup_opaque_vulkan PRIVATE AIVERSE_MARKUP_TEST_VULKAN=1)
    target_link_libraries(aiverse_markup_opaque_vulkan PRIVATE aiverse_client_runtime aiverse_gfx_vulkan Threads::Threads)
    add_test(NAME markup_opaque_vulkan COMMAND aiverse_markup_opaque_vulkan)
    set_tests_properties(markup_opaque_vulkan PROPERTIES
        LABELS "MARKUP;GPU;Vulkan;Renderer3D" SKIP_RETURN_CODE 77 TIMEOUT 180
        ENVIRONMENT "AIVERSE_MACRO_LOCAL_TILES=0;AIVERSE_MACRO_AUTO_DETAIL=0")
endif()

# Player mods: signatures, manifest rules, trust, order, conflicts and overlay (docs/mods.md).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_mods_tests tests/mods/mods_test.cpp)
    target_link_libraries(aiverse_mods_tests PRIVATE aiverse_mods aiverse_crypto)
    add_test(NAME mods COMMAND aiverse_mods_tests)
    set_tests_properties(mods PROPERTIES LABELS "MODS")
endif()

# Portable paused LivePatch transaction/HotReload adapter contract.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_livepatch_session_tests tests/livepatch/livepatch_session.cpp)
    target_include_directories(aiverse_livepatch_session_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_session_tests PRIVATE cxx_std_20)
    add_test(NAME livepatch_session COMMAND aiverse_livepatch_session_tests)
    set_tests_properties(livepatch_session PROPERTIES LABELS "LIVEPATCH")
endif()

if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_livepatch_material_tests tests/livepatch/material_patch.cpp)
    target_include_directories(aiverse_livepatch_material_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_material_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_livepatch_material_tests PRIVATE AIVERSE::texture_graph_gpu aiverse_shader_graph aiverse_engine aiverse_meta_codec aiverse_pack Threads::Threads)
    add_test(NAME livepatch_material COMMAND aiverse_livepatch_material_tests)
    set_tests_properties(livepatch_material PROPERTIES LABELS "LIVEPATCH;AGENT_BRIDGE")
endif()

# LivePatch Stage 31: authoritative object edits (recorded player-0 system command, exact rollback, replay).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_livepatch_object_tests tests/livepatch/object_patch.cpp)
    target_include_directories(aiverse_livepatch_object_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_object_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_livepatch_object_tests PRIVATE aiverse_game aiverse_actor aiverse_pack)
    add_test(NAME livepatch_object COMMAND aiverse_livepatch_object_tests)
    set_tests_properties(livepatch_object PROPERTIES LABELS "LIVEPATCH")
    add_executable(aiverse_livepatch_component_tests tests/livepatch/component_patch.cpp)
    target_include_directories(aiverse_livepatch_component_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_component_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_livepatch_component_tests PRIVATE aiverse_game aiverse_actor aiverse_pack)
    add_test(NAME livepatch_component COMMAND aiverse_livepatch_component_tests)
    set_tests_properties(livepatch_component PROPERTIES LABELS "LIVEPATCH")
endif()

# LivePatch Stage 38: UI file overlay patches (Kind Ui): address rules, text validation, preview/rollback/accept.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_livepatch_ui_tests tests/livepatch/ui_patch.cpp)
    target_include_directories(aiverse_livepatch_ui_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_ui_tests PRIVATE cxx_std_20)
    add_test(NAME livepatch_ui COMMAND aiverse_livepatch_ui_tests)
    set_tests_properties(livepatch_ui PROPERTIES LABELS "LIVEPATCH")
    # Terrain editor (4.1.0): terrain strokes on a paused frame (Kind Logic, target terrain)
    add_executable(aiverse_livepatch_terrain_tests tests/livepatch/terrain_patch.cpp)
    target_include_directories(aiverse_livepatch_terrain_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_terrain_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_livepatch_terrain_tests PRIVATE aiverse_engine)
    add_test(NAME livepatch_terrain COMMAND aiverse_livepatch_terrain_tests)
    set_tests_properties(livepatch_terrain PROPERTIES LABELS "LIVEPATCH")
endif()

# LivePatch Stage 40: type look authoring and per-entity looks (Kind Material look:/entity-look: targets).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_livepatch_look_tests tests/livepatch/look_patch.cpp)
    target_include_directories(aiverse_livepatch_look_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_look_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_livepatch_look_tests PRIVATE aiverse_engine)
    add_test(NAME livepatch_look COMMAND aiverse_livepatch_look_tests)
    set_tests_properties(livepatch_look PROPERTIES LABELS "LIVEPATCH")
endif()

# LivePatch Stage 33: live data reload (recorded chunk commands, rules tuning owner, rollback, replay, save load).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_livepatch_logic_tests tests/livepatch/logic_patch.cpp)
    target_include_directories(aiverse_livepatch_logic_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_logic_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_livepatch_logic_tests PRIVATE aiverse_game aiverse_actor)
    add_test(NAME livepatch_logic COMMAND aiverse_livepatch_logic_tests)
    set_tests_properties(livepatch_logic PROPERTIES LABELS "LIVEPATCH")
endif()

# LivePatch Stage 34: generated project C++ module (golden output of tools/agent_bridge/native_module.py) with a
# Stage 33 live config reload.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_livepatch_native_tests tests/livepatch/native_module.cpp tests/livepatch/generated/PulseModule.cpp)
    target_include_directories(aiverse_livepatch_native_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_native_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_livepatch_native_tests PRIVATE aiverse_game aiverse_actor)
    add_test(NAME livepatch_native COMMAND aiverse_livepatch_native_tests)
    set_tests_properties(livepatch_native PROPERTIES LABELS "LIVEPATCH")
endif()

# LivePatch Stage 46: new types on a paused match (target "types").
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_livepatch_types_tests tests/livepatch/types_patch.cpp)
    target_include_directories(aiverse_livepatch_types_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_types_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_livepatch_types_tests PRIVATE aiverse_game aiverse_actor)
    add_test(NAME livepatch_types COMMAND aiverse_livepatch_types_tests)
    set_tests_properties(livepatch_types PROPERTIES LABELS "LIVEPATCH")
endif()

# LivePatch Stage 36: mobile hot relaunch bundle and preview parity (old build v1 + data preview, rebuilt build v2).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_livepatch_relaunch_tests tests/livepatch/relaunch.cpp
        tests/livepatch/generated/PulseModule.cpp tests/livepatch/relaunch_v2_module.cpp)
    target_include_directories(aiverse_livepatch_relaunch_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_relaunch_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_livepatch_relaunch_tests PRIVATE aiverse_game aiverse_actor aiverse_meta_codec aiverse_pack)
    add_test(NAME livepatch_relaunch COMMAND aiverse_livepatch_relaunch_tests)
    set_tests_properties(livepatch_relaunch PROPERTIES LABELS "LIVEPATCH")
endif()

# LivePatch Stage 39: Lua twin of a native module (lua:<id>): parity with C++ and with the rebuilt C++ edit.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_livepatch_lua_twin_tests tests/livepatch/lua_twin.cpp
        tests/livepatch/generated/PulseModule.cpp tests/livepatch/relaunch_v2_module.cpp)
    target_include_directories(aiverse_livepatch_lua_twin_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_lua_twin_tests PRIVATE cxx_std_20)
    target_compile_definitions(aiverse_livepatch_lua_twin_tests PRIVATE
        AIVERSE_LUA_TWIN_DIR="${PROJECT_SOURCE_DIR}/tests/livepatch/twins")
    target_link_libraries(aiverse_livepatch_lua_twin_tests PRIVATE aiverse_game aiverse_actor)
    add_test(NAME livepatch_lua_twin COMMAND aiverse_livepatch_lua_twin_tests)
    set_tests_properties(livepatch_lua_twin PROPERTIES LABELS "LIVEPATCH")
endif()

# Player mods: a mod's Lua twin reaches the simulation through the content overlay (docs/mods.md).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_mods_logic_tests tests/mods/mods_logic.cpp
        tests/livepatch/generated/PulseModule.cpp tests/livepatch/relaunch_v2_module.cpp)
    target_include_directories(aiverse_mods_logic_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_definitions(aiverse_mods_logic_tests PRIVATE
        AIVERSE_LUA_TWIN_DIR="${PROJECT_SOURCE_DIR}/tests/livepatch/twins")
    target_link_libraries(aiverse_mods_logic_tests PRIVATE aiverse_game aiverse_actor aiverse_mods)
    add_test(NAME mods_logic COMMAND aiverse_mods_logic_tests)
    set_tests_properties(mods_logic PROPERTIES LABELS "MODS;LIVEPATCH")
endif()

# LivePatch Stage 35: desktop shared-library hot reload of a generated native module (code:<id> live data target).
# Not on Windows: a DLL cannot leave engine symbols to be resolved from the host at load time, as the module
# does on Linux and macOS (-undefined dynamic_lookup), so pulse.dll does not link with MSVC or MinGW.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN AND NOT ANDROID AND NOT IOS AND NOT WIN32)
    aiverse_native_hot_library(TARGET aiverse_livepatch_pulse_v2 ID pulse
        OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/livepatch-test-modules" SOURCES tests/livepatch/generated/v2/PulseModule.cpp)
    add_executable(aiverse_livepatch_hot_tests tests/livepatch/native_hot.cpp tests/livepatch/generated/PulseModule.cpp)
    target_include_directories(aiverse_livepatch_hot_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_hot_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_livepatch_hot_tests PRIVATE aiverse_native_hot aiverse_actor)
    set_target_properties(aiverse_livepatch_hot_tests PROPERTIES ENABLE_EXPORTS ON)
    target_compile_definitions(aiverse_livepatch_hot_tests PRIVATE AIVERSE_PULSE_V2_LIB="$<TARGET_FILE:aiverse_livepatch_pulse_v2>")
    add_dependencies(aiverse_livepatch_hot_tests aiverse_livepatch_pulse_v2)
    foreach(abi IN ITEMS 1 2)
        set(fixture aiverse_livepatch_old_abi_${abi})
        add_library(${fixture} SHARED tests/livepatch/old_native_abi.cpp)
        target_compile_features(${fixture} PRIVATE cxx_std_20)
        target_include_directories(${fixture} PRIVATE "${PROJECT_SOURCE_DIR}")
        target_compile_definitions(${fixture} PRIVATE AIVERSE_TEST_OLD_ABI=${abi})
        target_compile_definitions(aiverse_livepatch_hot_tests PRIVATE AIVERSE_OLD_ABI_${abi}="$<TARGET_FILE:${fixture}>")
        add_dependencies(aiverse_livepatch_hot_tests ${fixture})
    endforeach()
    add_test(NAME livepatch_hot COMMAND aiverse_livepatch_hot_tests)
    set_tests_properties(livepatch_hot PROPERTIES LABELS "LIVEPATCH")
endif()

# LivePatch Stage 32: model and sound uploads (framing, importer validation, owner transactions).
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_livepatch_asset_tests tests/livepatch/asset_patch.cpp)
    target_include_directories(aiverse_livepatch_asset_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_asset_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_livepatch_asset_tests PRIVATE aiverse_models aiverse_audio aiverse_engine)
    add_test(NAME livepatch_asset COMMAND aiverse_livepatch_asset_tests)
    set_tests_properties(livepatch_asset PROPERTIES LABELS "LIVEPATCH")
endif()
# Sound generation (4.1.0): sound-gen:/music-gen: edits on pause rendered on the device.
if(AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN)
    add_executable(aiverse_livepatch_sound_gen_tests tests/livepatch/sound_gen_patch.cpp)
    target_include_directories(aiverse_livepatch_sound_gen_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_sound_gen_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_livepatch_sound_gen_tests PRIVATE aiverse_audio aiverse_engine)
    add_test(NAME livepatch_sound_gen COMMAND aiverse_livepatch_sound_gen_tests)
    set_tests_properties(livepatch_sound_gen PROPERTIES LABELS "LIVEPATCH")
    if(Python3_EXECUTABLE)
        add_test(NAME livepatch_pack_sound_gen COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/livepatch/pack_sound_gen_test.py)
        set_tests_properties(livepatch_pack_sound_gen PROPERTIES LABELS "LIVEPATCH")
    endif()
endif()

if(AIVERSE_BUILD_TESTS AND AIVERSE_DESKTOP)
    add_executable(aiverse_livepatch_effect_tests tests/livepatch/effect_patch.cpp)
    target_include_directories(aiverse_livepatch_effect_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_effect_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_livepatch_effect_tests PRIVATE aiverse_fx aiverse_engine)
    add_test(NAME livepatch_effect COMMAND aiverse_livepatch_effect_tests)
    set_tests_properties(livepatch_effect PROPERTIES LABELS "LIVEPATCH;SpectraFX")
    add_executable(aiverse_livepatch_entity_effects_tests tests/livepatch/entity_effects_patch.cpp)
    target_include_directories(aiverse_livepatch_entity_effects_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_features(aiverse_livepatch_entity_effects_tests PRIVATE cxx_std_20)
    target_link_libraries(aiverse_livepatch_entity_effects_tests PRIVATE aiverse_fx aiverse_engine)
    add_test(NAME livepatch_entity_effects COMMAND aiverse_livepatch_entity_effects_tests)
    set_tests_properties(livepatch_entity_effects PROPERTIES LABELS "LIVEPATCH;SpectraFX")
endif()

# Standalone MCP reuses the same CPU Asset History/transaction owner as Studio.
# No GUI or graphics target is linked. Minimal tools packages without SQLite
# retain guarded untracked creation only when no project checkpoint exists.
option(AIVERSE_MCP_ASSET_HISTORY "Enable shared native Asset History in standalone MCP" ON)
if(TARGET aiversemcp AND AIVERSE_DESKTOP AND AIVERSE_MCP_ASSET_HISTORY)
    set(_aiverse_mcp_history_supported FALSE)
    if(TARGET SQLite::SQLite3)
        target_link_libraries(aiversemcp PRIVATE SQLite::SQLite3)
        set(_aiverse_mcp_history_supported TRUE)
    elseif(WIN32 AND MSVC)
        target_link_libraries(aiversemcp PRIVATE winsqlite3)
        target_compile_definitions(aiversemcp PRIVATE AIVERSE_WINSQLITE=1)
        set(_aiverse_mcp_history_supported TRUE)
    else()
        find_package(SQLite3 QUIET)
        if(TARGET SQLite::SQLite3)
            target_link_libraries(aiversemcp PRIVATE SQLite::SQLite3)
            set(_aiverse_mcp_history_supported TRUE)
        endif()
    endif()
    if(_aiverse_mcp_history_supported)
        target_sources(aiversemcp PRIVATE apps/studio-native/StudioAssetCatalog.cpp apps/studio-native/StudioAssetTransfers.cpp)
        target_compile_definitions(aiversemcp PRIVATE AIVERSE_MCP_ASSET_HISTORY=1)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            set_property(SOURCE apps/studio-native/StudioAssetTransfers.cpp APPEND PROPERTY COMPILE_OPTIONS -O1)
        endif()
    else()
        message(WARNING "Standalone MCP Asset History unavailable: install SQLite development files or use native Studio for tracked AI assets")
    endif()
endif()

# ---------------------------------------------------------------------------
# Precompiled standard headers
# ---------------------------------------------------------------------------
# One precompiled header of the common standard headers, built once in aiverse_pch and reused by every
# in-repository C++ target whose flags match it. Most compile time of a clean build is spent in
# standard headers, and about half of it in single-file test executables, which a per-target PCH cannot
# help. Targets with other flags, C/Objective-C sources or third-party sources keep compiling without it.
# MSVC only (Visual Studio and Ninja generators): Clang rejects a reused PCH when targets differ in
# language options such as -pthread from Threads::Threads; GCC/Clang CI builds use ccache, which does not
# cache PCH compiles; Xcode builds a PCH per target instead of reusing one. Other compilers are unchanged.
option(AIVERSE_PCH "Precompile common standard headers once and reuse them in engine, app and test targets (MSVC only)" ON)
if(AIVERSE_PCH AND CMAKE_GENERATOR MATCHES "Ninja|Visual Studio" AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set(_aiverse_pch_headers
        algorithm array atomic charconv chrono cmath compare concepts condition_variable cstddef cstdint cstdio
        cstdlib cstring deque exception filesystem format forward_list fstream functional iomanip iosfwd istream
        iterator limits list locale map memory mutex new optional set span sstream stdexcept string string_view
        system_error thread tuple type_traits unordered_map unordered_set utility variant vector)
    list(TRANSFORM _aiverse_pch_headers PREPEND "<")
    list(TRANSFORM _aiverse_pch_headers APPEND ">")
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/aiverse_pch.cpp" CONTENT "// Builds the shared precompiled header.\n")
    add_library(aiverse_pch STATIC "${CMAKE_CURRENT_BINARY_DIR}/aiverse_pch.cpp")
    target_precompile_headers(aiverse_pch PRIVATE ${_aiverse_pch_headers})

    # Flags that change what a header means must match; warning flags may differ.
    function(_aiverse_pch_flags target out)
        get_target_property(_opts ${target} COMPILE_OPTIONS)
        if(NOT _opts)
            set(_opts "")
        endif()
        list(FILTER _opts EXCLUDE REGEX "^[-/][Ww]|^/bigobj$")
        set(_key "${_opts}")
        foreach(_prop CXX_STANDARD CXX_EXTENSIONS POSITION_INDEPENDENT_CODE MSVC_RUNTIME_LIBRARY)
            get_target_property(_v ${target} ${_prop})
            string(APPEND _key "|${_v}")
        endforeach()
        set(${out} "${_key}" PARENT_SCOPE)
    endfunction()

    function(_aiverse_pch_targets dir out)
        get_property(_targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
        get_property(_subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
        foreach(_sub IN LISTS _subdirs)
            _aiverse_pch_targets("${_sub}" _more)
            list(APPEND _targets ${_more})
        endforeach()
        set(${out} ${_targets} PARENT_SCOPE)
    endfunction()

    _aiverse_pch_flags(aiverse_pch _aiverse_pch_key)
    get_property(_aiverse_pch_defs DIRECTORY PROPERTY COMPILE_DEFINITIONS)
    _aiverse_pch_targets("${CMAKE_CURRENT_SOURCE_DIR}" _aiverse_pch_all)
    set(_aiverse_pch_tp "${CMAKE_CURRENT_SOURCE_DIR}/third_party")
    set(_aiverse_pch_count 0)
    foreach(_t IN LISTS _aiverse_pch_all)
        get_target_property(_type ${_t} TYPE)
        get_target_property(_dir ${_t} SOURCE_DIR)
        get_target_property(_own ${_t} PRECOMPILE_HEADERS)
        get_target_property(_reuse ${_t} PRECOMPILE_HEADERS_REUSE_FROM)
        cmake_path(IS_PREFIX _aiverse_pch_tp "${_dir}" _tp)
        if(_t STREQUAL "aiverse_pch" OR NOT _type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|OBJECT_LIBRARY)$"
           OR _tp OR _own OR _reuse)
            continue()
        endif()
        _aiverse_pch_flags(${_t} _key)
        if(NOT _key STREQUAL _aiverse_pch_key)
            continue()
        endif()
        # A define of the PCH must be set the same way in the target (MSVC warns C4651 otherwise).
        get_property(_defs DIRECTORY "${_dir}" PROPERTY COMPILE_DEFINITIONS)
        set(_ok TRUE)
        foreach(_d IN LISTS _aiverse_pch_defs)
            if(NOT _d IN_LIST _defs)
                set(_ok FALSE)
            endif()
        endforeach()
        get_target_property(_srcs ${_t} SOURCES)
        set(_cxx 0)
        foreach(_s IN LISTS _srcs)
            if(_s MATCHES "^\$<")
                continue()   # generator expressions (object libraries) bring no sources of their own
            endif()
            cmake_path(ABSOLUTE_PATH _s BASE_DIRECTORY "${_dir}" OUTPUT_VARIABLE _abs)
            cmake_path(IS_PREFIX _aiverse_pch_tp "${_abs}" _tp)
            if(_s MATCHES "\.(c|m|mm)$" OR (_s MATCHES "\.(cpp|cc|cxx)$" AND _tp))
                # third-party and non-C++ sources of a target compile as before
                set_source_files_properties("${_abs}" TARGET_DIRECTORY ${_t} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
            elseif(_s MATCHES "\.(cpp|cc|cxx)$")
                math(EXPR _cxx "${_cxx} + 1")
                get_source_file_property(_sopts "${_abs}" TARGET_DIRECTORY ${_t} COMPILE_OPTIONS)
                get_source_file_property(_sflags "${_abs}" TARGET_DIRECTORY ${_t} COMPILE_FLAGS)
                if(_sopts OR _sflags)
                    set_source_files_properties("${_abs}" TARGET_DIRECTORY ${_t} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
                endif()
            endif()
        endforeach()
        if(_ok AND _cxx GREATER 0)
            target_precompile_headers(${_t} REUSE_FROM aiverse_pch)
            math(EXPR _aiverse_pch_count "${_aiverse_pch_count} + 1")
        endif()
    endforeach()
    message(STATUS "Precompiled standard headers: reused by ${_aiverse_pch_count} targets")
endif()

# SHATTER demo: stone gate cut by the modeling library, hit at one pillar; frames from the CPU capture backend
# (examples/destruction/gate_demo.cpp). Needs the modeling library and the headless model frame.
if(AIVERSE_BUILD_TOOLS AND AIVERSE_DESKTOP AND TARGET aiverse_modeling AND TARGET aiverse_headless_model_frame)
    add_executable(aiverse_shatter_gate_demo examples/destruction/gate_demo.cpp)
    target_link_libraries(aiverse_shatter_gate_demo PRIVATE aiverse_engine aiverse_headless_model_frame aiverse_modeling aiverse_zstd_dec)
    if(AIVERSE_BUILD_TESTS)
        add_test(NAME destruction_demo COMMAND aiverse_shatter_gate_demo ${CMAKE_CURRENT_BINARY_DIR}/shatter-demo 60 0 0)
        set_tests_properties(destruction_demo PROPERTIES LABELS "DESTRUCTION")
    endif()
    # First-person shooting at a generated eight-storey building with a car below (examples/destruction/building_demo.cpp).
    add_executable(aiverse_shatter_building_demo examples/destruction/building_demo.cpp)
    target_link_libraries(aiverse_shatter_building_demo PRIVATE aiverse_engine aiverse_headless_model_frame aiverse_modeling aiverse_zstd_dec)
    if(AIVERSE_BUILD_TESTS)
        add_test(NAME destruction_building_demo COMMAND aiverse_shatter_building_demo ${CMAKE_CURRENT_BINARY_DIR}/shatter-building 330 0 0)
        set_tests_properties(destruction_building_demo PROPERTIES LABELS "DESTRUCTION")
    endif()
endif()

# Agent and test runs must not take keyboard focus from the person at the computer: every registered test starts its
# windows with AIVERSE_NO_FOCUS=1 (engine/platform/WindowPresence.h: shown, never activated; macOS tests that also set
# AIVERSE_BACKGROUND=1 stay off screen). Applied last, after every add_subdirectory, so it reaches all directories.
# set_property(TEST ... DIRECTORY) needs CMake 3.28; older CMake (Macs with 3.27) covers the tests of this directory
# only (the large majority), run-tests.sh exports the variable for the rest.
function(aiverse_tests_without_focus dir)
    get_property(_tests DIRECTORY "${dir}" PROPERTY TESTS)
    if(_tests)
        set_property(TEST ${_tests} DIRECTORY "${dir}" APPEND PROPERTY ENVIRONMENT "AIVERSE_NO_FOCUS=1")
    endif()
    get_property(_subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
    foreach(_sub IN LISTS _subdirs)
        aiverse_tests_without_focus("${_sub}")
    endforeach()
endfunction()

# Numeric mode (docs/numeric-mode.md): lockstep sessions, rollback over inputs and the lockstep match server refuse a
# float build by design (engine/net/LockstepMode.h), so their suites (and the voice relay tests, which ride the lockstep
# server) run only in the deterministic build. Every other
# suite runs in both modes; bit-exact goldens inside them are checked only when kDeterministicSimulation.
if(AIVERSE_NUMERIC_MODE STREQUAL "float" AND AIVERSE_BUILD_TESTS)
    foreach(_aiverse_det_test IN ITEMS aiverse_net_tests aiverse_battle_tests ecs_cow_rollback_session_test
            building_native_world_lockstep voice_net voice_chat aiverse_remote_tests)
        if(TEST ${_aiverse_det_test})
            set_tests_properties(${_aiverse_det_test} PROPERTIES DISABLED TRUE)
        endif()
    endforeach()
endif()

if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.28)
    aiverse_tests_without_focus("${CMAKE_CURRENT_SOURCE_DIR}")
else()
    get_property(_aiverse_top_tests DIRECTORY PROPERTY TESTS)
    if(_aiverse_top_tests)
        set_property(TEST ${_aiverse_top_tests} APPEND PROPERTY ENVIRONMENT "AIVERSE_NO_FOCUS=1")
    endif()
endif()
