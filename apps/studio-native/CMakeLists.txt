# Completely separate, opt-in executable, no ImGui editor source files.
# OBJCXX was enabled by the root CMakeLists before creating targets.
# The sidecar metadata files are authoritative. This SQLite database is a
# regenerable local GUID index; no data is migrated into the game runtime.
# Shared host (StudioHost) + one thin shell per OS: mac/ (Cocoa, WKWebView, Metal), win/ (Win32, WebView2, Vulkan).
# Shared terrain preview headers expose Caverns collision value types.
include_directories("${PROJECT_SOURCE_DIR}/third_party/box3d/include")
set(AIVERSE_STUDIO_SOURCES StudioHost.cpp StudioScene.cpp StudioGameSurface.cpp StudioFacialGpuPreview.cpp
    StudioSession.cpp StudioHumanCreator.cpp StudioAssetCatalog.cpp StudioAssetTransfers.cpp StudioPreviewRenderer.cpp
    StudioTelemetry.cpp)   # Device Telemetry window: collection server reader
# GCC's Release optimizer can exceed the memory available for a single
# translation unit in the project Studio build. Keep these large dispatch
# and preview files buildable on an 8 GiB Linux host.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set_property(SOURCE StudioHost.cpp StudioScene.cpp StudioSession.cpp APPEND PROPERTY
        COMPILE_OPTIONS "$<$<CONFIG:Release>:-O1;--param=ggc-min-expand=20;--param=ggc-min-heapsize=32768>")
endif()
# The HTML5 bundle is rebuilt by the Studio build whenever apps/studio-web changes (needs npm); without this the staged
# UI silently stays at the last manual `npm run build`. -DAIVERSE_STUDIO_WEB_BUILD=OFF stages a prebuilt bundle as is.
# Windows: npm.cmd first. The extensionless `npm` next to it is a POSIX shell script that execute_process cannot run
# ("Abnormal exit", release.yml engine-windows on v4.1.0).
if(WIN32)
    find_program(AIVERSE_NPM NAMES npm.cmd npm)
else()
    find_program(AIVERSE_NPM NAMES npm npm.cmd)
endif()
if(AIVERSE_NPM)
    set(_aiverse_web_build_default ON)
else()
    set(_aiverse_web_build_default OFF)
endif()
option(AIVERSE_STUDIO_WEB_BUILD "Rebuild apps/studio-web into AIVERSE_STUDIO_WEB_DIST when its sources change" ${_aiverse_web_build_default})
if(AIVERSE_STUDIO_WEB_BUILD)
    if(NOT AIVERSE_NPM)
        message(FATAL_ERROR "AIVERSE_STUDIO_WEB_BUILD needs npm (Node.js); install it or pass -DAIVERSE_STUDIO_WEB_BUILD=OFF")
    endif()
    set(_aiverse_web "${PROJECT_SOURCE_DIR}/apps/studio-web")
    file(GLOB_RECURSE _aiverse_web_sources CONFIGURE_DEPENDS "${_aiverse_web}/src/*")
    set(_aiverse_web_stamp "${CMAKE_CURRENT_BINARY_DIR}/studio-web-bundle.stamp")
    add_custom_command(OUTPUT "${_aiverse_web_stamp}"
        COMMAND "${CMAKE_COMMAND}" "-Dweb=${_aiverse_web}" "-Dnpm=${AIVERSE_NPM}" "-Dout=${AIVERSE_STUDIO_WEB_DIST}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/BuildWebAssets.cmake"
        COMMAND "${CMAKE_COMMAND}" -E touch "${_aiverse_web_stamp}"
        DEPENDS ${_aiverse_web_sources} "${_aiverse_web}/index.html" "${_aiverse_web}/package.json"
                "${_aiverse_web}/vite.config.ts" "${_aiverse_web}/tsconfig.json" "${CMAKE_CURRENT_SOURCE_DIR}/BuildWebAssets.cmake"
        COMMENT "Building the Studio HTML5 bundle (apps/studio-web)"
        VERBATIM)
    add_custom_target(aiverse_studio_web_bundle DEPENDS "${_aiverse_web_stamp}")
elseif(NOT EXISTS "${AIVERSE_STUDIO_WEB_DIST}/index.html")
    message(FATAL_ERROR "HTML5 bundle missing: build apps/studio-web (npm run build) or set AIVERSE_STUDIO_WEB_DIST")
endif()
# Python the packaged Studio runs for Plugin Manager (tools/pkg next to tools/studio-plugins). Every module
# aiverse_pkg.py or manager.py imports must be listed: tests/studio_plugins/bundle_tools.py stages exactly these lists
# (read from this file) and imports them in isolation.
set(AIVERSE_STUDIO_PKG_TOOLS aiverse_pkg.py aiverse_signing.py asset_packs.py)
set(AIVERSE_STUDIO_PLUGIN_TOOLS manager.py catalog.json verified-authors.json)
list(TRANSFORM AIVERSE_STUDIO_PKG_TOOLS PREPEND "${PROJECT_SOURCE_DIR}/tools/pkg/" OUTPUT_VARIABLE STUDIO_PKG_TOOL_FILES)
list(TRANSFORM AIVERSE_STUDIO_PLUGIN_TOOLS PREPEND "${PROJECT_SOURCE_DIR}/tools/studio-plugins/" OUTPUT_VARIABLE STUDIO_PLUGIN_TOOL_FILES)
set(STUDIO_CAPTION_FONT "${PROJECT_SOURCE_DIR}/engine/assets/fonts/ui.ttf" "${PROJECT_SOURCE_DIR}/engine/assets/fonts/LICENSE-ui.txt")
set(STUDIO_NATURE_TEXTURES
    "${PROJECT_SOURCE_DIR}/engine/assets/fx/physis/flame_16x4.png"
    "${PROJECT_SOURCE_DIR}/engine/assets/fx/physis/smoke_8x8.png"
    "${PROJECT_SOURCE_DIR}/engine/assets/fx/physis/LICENSE-fx.txt")
if(WIN32)
    list(APPEND AIVERSE_STUDIO_SOURCES ../editor/EditorSpeech.cpp)
    include(win/StudioWindows.cmake)
elseif(AIVERSE_PLATFORM STREQUAL "linux")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GTK_STUDIO REQUIRED IMPORTED_TARGET webkit2gtk-4.1>=2.40)
    find_package(SQLite3 REQUIRED)
    if(NOT TARGET aiverse_gfx_vulkan)
        message(FATAL_ERROR "Linux Studio requires AIVERSE_VULKAN=ON")
    endif()
    add_executable(aiverse_studio linux/Main.cpp ../editor/EditorSpeech.cpp ${AIVERSE_STUDIO_SOURCES})
    target_include_directories(aiverse_studio PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_definitions(aiverse_studio PRIVATE AIVERSE_STUDIO_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    target_link_libraries(aiverse_studio PRIVATE PkgConfig::GTK_STUDIO aiverse_hosted_client SQLite::SQLite3
        aiverse_lua aiverse_editor_core aiverse_runtime aiverse_fx aiverse_game_view aiverse_gfx_vulkan
        AIVERSE::vivid_human AIVERSE::libraries)
    target_sources(aiverse_studio PRIVATE $<TARGET_OBJECTS:aiverse_runtime>)
    set_target_properties(aiverse_studio PROPERTIES OUTPUT_NAME AiverseStudio)
    add_custom_target(aiverse_studio_web_assets
        COMMAND "${CMAKE_COMMAND}" "-Dsource=${AIVERSE_STUDIO_WEB_DIST}" "-Ddestination=$<TARGET_FILE_DIR:aiverse_studio>/studio-web" -P "${CMAKE_CURRENT_SOURCE_DIR}/StageWebAssets.cmake"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:aiversemcp>" "$<TARGET_FILE_DIR:aiverse_studio>/$<TARGET_FILE_NAME:aiversemcp>"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:aiverse_studio>/tools/studio-plugins" "$<TARGET_FILE_DIR:aiverse_studio>/tools/pkg"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${STUDIO_PKG_TOOL_FILES} "$<TARGET_FILE_DIR:aiverse_studio>/tools/pkg"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${STUDIO_PLUGIN_TOOL_FILES} "$<TARGET_FILE_DIR:aiverse_studio>/tools/studio-plugins"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:aiverse_studio>/engine/fx/physis" "$<TARGET_FILE_DIR:aiverse_studio>/engine/fonts"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${STUDIO_NATURE_TEXTURES} "$<TARGET_FILE_DIR:aiverse_studio>/engine/fx/physis"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${STUDIO_CAPTION_FONT} "$<TARGET_FILE_DIR:aiverse_studio>/engine/fonts"
        DEPENDS aiversemcp
        VERBATIM)
    add_dependencies(aiverse_studio aiverse_studio_web_assets)
else()
    find_package(SQLite3 REQUIRED)
    add_executable(aiverse_studio MACOSX_BUNDLE mac/Main.mm mac/StudioAssetSchemeHandler.mm ../editor/EditorSpeech_mac.mm ${AIVERSE_STUDIO_SOURCES})
    target_include_directories(aiverse_studio PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio PRIVATE aiverse_hosted_client SQLite::SQLite3 aiverse_lua aiverse_editor_core aiverse_runtime aiverse_fx aiverse_game_view AIVERSE::vivid_human AIVERSE::libraries "-framework Cocoa" "-weak_framework ScreenCaptureKit" "-framework WebKit" "-framework AVFoundation" "-framework Speech")
    target_sources(aiverse_studio PRIVATE $<TARGET_OBJECTS:aiverse_runtime>)
    target_compile_definitions(aiverse_studio PRIVATE AIVERSE_STUDIO_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    set_source_files_properties(mac/Main.mm mac/StudioAssetSchemeHandler.mm ../editor/EditorSpeech_mac.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    set(AIVERSE_STUDIO_BUNDLE_ID "com.aiverse.studio.html5" CACHE STRING "Studio application bundle identifier")
    set_target_properties(aiverse_studio PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/mac/StudioInfo.plist.in"
        OUTPUT_NAME AiverseStudioHTML5
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "${AIVERSE_STUDIO_BUNDLE_ID}")
    if(EXISTS "${AIVERSE_STUDIO_WEB_DIST}/index.html" OR AIVERSE_STUDIO_WEB_BUILD)
        # Run even when only frontend assets changed. CMake 3.22 uses CMP0112
        # NEW, so TARGET_BUNDLE_CONTENT_DIR does not introduce a reverse dependency.
        add_custom_target(aiverse_studio_web_assets
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:aiverse_studio>/MacOS"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:aiversemcp>" "$<TARGET_BUNDLE_CONTENT_DIR:aiverse_studio>/MacOS/$<TARGET_FILE_NAME:aiversemcp>"
            COMMAND "${CMAKE_COMMAND}" "-Dsource=${AIVERSE_STUDIO_WEB_DIST}" "-Ddestination=$<TARGET_BUNDLE_CONTENT_DIR:aiverse_studio>/Resources/studio-web" -P "${CMAKE_CURRENT_SOURCE_DIR}/StageWebAssets.cmake"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:aiverse_studio>/Resources/tools/studio-plugins" "$<TARGET_BUNDLE_CONTENT_DIR:aiverse_studio>/Resources/tools/pkg"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${STUDIO_PKG_TOOL_FILES} "$<TARGET_BUNDLE_CONTENT_DIR:aiverse_studio>/Resources/tools/pkg"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${STUDIO_PLUGIN_TOOL_FILES} "$<TARGET_BUNDLE_CONTENT_DIR:aiverse_studio>/Resources/tools/studio-plugins"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:aiverse_studio>/Resources/engine/fx/physis"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${STUDIO_NATURE_TEXTURES} "$<TARGET_BUNDLE_CONTENT_DIR:aiverse_studio>/Resources/engine/fx/physis"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:aiverse_studio>/Resources/engine/fonts"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${STUDIO_CAPTION_FONT} "$<TARGET_BUNDLE_CONTENT_DIR:aiverse_studio>/Resources/engine/fonts"
            VERBATIM)
        add_dependencies(aiverse_studio aiverse_studio_web_assets)
    else()
        message(FATAL_ERROR "HTML5 bundle missing: build on BUILD_VOLUME and set AIVERSE_STUDIO_WEB_DIST")
    endif()
endif()
if(TARGET aiverse_studio_web_bundle)
    add_dependencies(aiverse_studio_web_assets aiverse_studio_web_bundle)
endif()
if(TARGET aiverse_studio)
    if(TARGET aiverse_authority_worker)
        add_custom_target(aiverse_studio_authority_worker
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:aiverse_studio>"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:aiverse_actor_server>" "$<TARGET_FILE_DIR:aiverse_studio>/$<TARGET_FILE_NAME:aiverse_actor_server>"
            DEPENDS aiverse_actor_server VERBATIM)
        add_dependencies(aiverse_studio aiverse_studio_authority_worker)
    endif()
    option(AIVERSE_STUDIO_MARKUP_LOCAL_OBJECT "Native-confirmed local MARKUP Object transaction (Debug only)" ON)
    if(AIVERSE_STUDIO_MARKUP_LOCAL_OBJECT)
        target_compile_definitions(aiverse_studio PRIVATE AIVERSE_STUDIO_MARKUP_LOCAL_OBJECT=1)
    endif()
    find_package(Git QUIET)
    set(markup_identity_header "${CMAKE_CURRENT_BINARY_DIR}/StudioMarkupBuildIdentity.generated.h")
    add_custom_target(aiverse_studio_markup_identity
        COMMAND "${CMAKE_COMMAND}" "-DGIT_EXECUTABLE=${GIT_EXECUTABLE}"
            "-DSOURCE_ROOT=${PROJECT_SOURCE_DIR}" "-DOUTPUT_HEADER=${markup_identity_header}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/StudioMarkupBuildIdentity.cmake"
        BYPRODUCTS "${markup_identity_header}"
        VERBATIM)
    add_dependencies(aiverse_studio aiverse_studio_markup_identity)
    target_include_directories(aiverse_studio PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    if(TARGET aiversebuild)
        add_custom_target(aiverse_studio_build_tool
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:aiverse_studio>"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:aiversebuild>"
                "$<TARGET_FILE_DIR:aiverse_studio>/$<TARGET_FILE_NAME:aiversebuild>"
            DEPENDS aiversebuild
            VERBATIM)
        add_dependencies(aiverse_studio aiverse_studio_build_tool)
    endif()
    if(TARGET aiverse_client)
        # Dev fallback to the build tree's client; release packages (AIVERSE_PORTABLE_PATHS) use only the bundled
        # Helpers/AiverseGame.app, so no build path is compiled in.
        if(NOT AIVERSE_PORTABLE_PATHS)
            target_compile_definitions(aiverse_studio PRIVATE AIVERSE_STUDIO_GAME_CLIENT="$<TARGET_FILE:aiverse_client>")
        endif()
        add_dependencies(aiverse_studio aiverse_client)
        if(APPLE)
            add_custom_target(aiverse_studio_game_player
                COMMAND "${CMAKE_COMMAND}" -E copy_directory "$<TARGET_BUNDLE_DIR:aiverse_client>"
                    "$<TARGET_BUNDLE_CONTENT_DIR:aiverse_studio>/Helpers/AiverseGame.app"
                COMMAND "${CMAKE_COMMAND}" -E copy_directory "${AIVERSE_ENGINE_ASSETS}"
                    "$<TARGET_BUNDLE_CONTENT_DIR:aiverse_studio>/Helpers/AiverseGame.app/Contents/Resources/content/engine"
                DEPENDS aiverse_client
                VERBATIM)
            add_dependencies(aiverse_studio aiverse_studio_game_player)
        elseif(AIVERSE_PLATFORM MATCHES "^(linux|windows)$")
            if(WIN32)
                set(studio_player_name AiverseGame.exe)
            else()
                set(studio_player_name aiverse_client)
            endif()
            add_custom_target(aiverse_studio_game_player
                COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:aiverse_studio>"
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:aiverse_client>"
                    "$<TARGET_FILE_DIR:aiverse_studio>/${studio_player_name}"
                COMMAND "${CMAKE_COMMAND}" -E copy_directory "${AIVERSE_ENGINE_ASSETS}"
                    "$<TARGET_FILE_DIR:aiverse_studio>/content/engine"
                DEPENDS aiverse_client
                VERBATIM)
            add_dependencies(aiverse_studio aiverse_studio_game_player)
        endif()
    endif()
    target_sources(aiverse_studio PRIVATE ../actor/client.cpp)
    target_compile_definitions(aiverse_studio PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}")
    target_link_libraries(aiverse_studio PRIVATE aiverse_ui aiverse_authority aiverse_render2d aiverse_roads_view aiverse_pack AIVERSE::MotionWeave AIVERSE::View)
endif()
# Portable Studio image codec contract: compile the actual private stb
# implementation using diagnostics as errors, not a globally disabled -W
# category. Exercise real lossless PNG and lossy JPEG memory roundtrips.
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_studio_image_codecs_tests
        tests/StudioImageCodecsWarningTests.cpp)
    target_include_directories(aiverse_studio_image_codecs_tests
        PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_options(aiverse_studio_image_codecs_tests PRIVATE
        $<$<CXX_COMPILER_ID:AppleClang,Clang,GNU>:-Werror=unused-function>
        $<$<CXX_COMPILER_ID:AppleClang,Clang,GNU>:-Werror=missing-field-initializers>
        $<$<CXX_COMPILER_ID:AppleClang,Clang,GNU>:-Werror=deprecated-declarations>)
    add_test(NAME studio_image_codecs COMMAND aiverse_studio_image_codecs_tests)
    set_tests_properties(studio_image_codecs PROPERTIES LABELS "EDITOR;TOOLS"
        PASS_REGULAR_EXPRESSION "Studio image codecs PASS"
        FAIL_REGULAR_EXPRESSION "Studio image codecs FAIL")
endif()

# Linked native preview acceptance on the same production Scene and RHI.
if(AIVERSE_BUILD_TESTS AND (APPLE OR (AIVERSE_PLATFORM STREQUAL "linux" AND TARGET aiverse_gfx_vulkan)))
    add_executable(aiverse_studio_preview_gpu_tests
        tests/StudioPreviewSessionsGpuTests.cpp StudioPreviewRenderer.cpp StudioScene.cpp
        StudioFacialGpuPreview.cpp StudioAssetCatalog.cpp)
    target_include_directories(aiverse_studio_preview_gpu_tests PRIVATE
        "${PROJECT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/third_party/box3d/include")
    target_link_libraries(aiverse_studio_preview_gpu_tests PRIVATE aiverse_ui aiverse_audio
        SQLite::SQLite3 aiverse_editor_core aiverse_runtime aiverse_fx aiverse_game_view
        AIVERSE::vivid_human AIVERSE::libraries)
    target_sources(aiverse_studio_preview_gpu_tests PRIVATE $<TARGET_OBJECTS:aiverse_runtime>)
    if(APPLE)
        target_link_libraries(aiverse_studio_preview_gpu_tests PRIVATE "-framework Cocoa")
        set(_studio_preview_gpu_backend Metal)
    else()
        target_link_libraries(aiverse_studio_preview_gpu_tests PRIVATE aiverse_gfx_vulkan)
        set(_studio_preview_gpu_backend Vulkan)
    endif()
    add_test(NAME studio_preview_gpu COMMAND aiverse_studio_preview_gpu_tests
        "${CMAKE_CURRENT_BINARY_DIR}/preview-gpu-captures")
    set_tests_properties(studio_preview_gpu PROPERTIES
        LABELS "EDITOR;GPU;${_studio_preview_gpu_backend}" RUN_SERIAL TRUE TIMEOUT 360
        PASS_REGULAR_EXPRESSION "Studio independent native GPU preview PASS"
        FAIL_REGULAR_EXPRESSION "Studio independent native GPU preview FAIL")
endif()

if(AIVERSE_BUILD_TESTS AND APPLE)
    add_executable(aiverse_studio_building_topology_tests tests/StudioBuildingTopologyTests.cpp)
    target_include_directories(aiverse_studio_building_topology_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_building_topology_tests PRIVATE aiverse_editor_core AIVERSE::libraries)
    add_test(NAME studio_building_topology COMMAND aiverse_studio_building_topology_tests "${PROJECT_SOURCE_DIR}")
    set_tests_properties(studio_building_topology PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_building_preview_tests tests/StudioBuildingPreviewTests.cpp)
    target_include_directories(aiverse_studio_building_preview_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_building_preview_tests PRIVATE aiverse_editor_core aiverse_runtime aiverse_game_view AIVERSE::libraries "-framework Cocoa")
    target_sources(aiverse_studio_building_preview_tests PRIVATE $<TARGET_OBJECTS:aiverse_runtime>)
    add_test(NAME studio_building_preview COMMAND aiverse_studio_building_preview_tests "${PROJECT_SOURCE_DIR}")
    set_tests_properties(studio_building_preview PROPERTIES LABELS "EDITOR;GPU;Metal" TIMEOUT 90)
    add_executable(aiverse_studio_metal_lighting_tests tests/StudioMetalLightingTests.mm StudioScene.cpp StudioFacialGpuPreview.cpp StudioAssetCatalog.cpp)
    target_include_directories(aiverse_studio_metal_lighting_tests PRIVATE "${PROJECT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/third_party/box3d/include")
    target_link_libraries(aiverse_studio_metal_lighting_tests PRIVATE aiverse_ui aiverse_audio SQLite::SQLite3 aiverse_editor_core aiverse_runtime aiverse_fx aiverse_game_view AIVERSE::libraries "-framework Cocoa")
    target_sources(aiverse_studio_metal_lighting_tests PRIVATE $<TARGET_OBJECTS:aiverse_runtime>)
    add_test(NAME studio_metal_lighting COMMAND aiverse_studio_metal_lighting_tests "${CMAKE_CURRENT_BINARY_DIR}/metal-lighting-captures")
    add_test(NAME studio_scene_utf8_labels COMMAND aiverse_studio_metal_lighting_tests
        "${CMAKE_CURRENT_BINARY_DIR}/scene-label-captures" "${PROJECT_SOURCE_DIR}/engine/assets")
    set_tests_properties(studio_metal_lighting PROPERTIES LABELS "EDITOR;LIGHTING" TIMEOUT 180 PASS_REGULAR_EXPRESSION "Studio Metal lighting PASS" FAIL_REGULAR_EXPRESSION "Studio Metal lighting FAIL")
    # Real GPU SpectraFX preview: the Scene owns all device work and renders
    # into its normal depth-tested HDR pass; no browser/ImGui fake frames.
    add_executable(aiverse_studio_spectrafx_preview_tests
        tests/StudioSpectraPreviewTests.mm StudioScene.cpp
        StudioFacialGpuPreview.cpp StudioAssetCatalog.cpp)
    target_include_directories(aiverse_studio_spectrafx_preview_tests
        PRIVATE "${PROJECT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/third_party/box3d/include")
    target_link_libraries(aiverse_studio_spectrafx_preview_tests PRIVATE aiverse_ui aiverse_audio
        SQLite::SQLite3 aiverse_editor_core aiverse_runtime aiverse_fx
        aiverse_game_view AIVERSE::vivid_human AIVERSE::libraries "-framework Cocoa")
    target_sources(aiverse_studio_spectrafx_preview_tests
        PRIVATE $<TARGET_OBJECTS:aiverse_runtime>)
    set_source_files_properties(tests/StudioSpectraPreviewTests.mm
        PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    add_test(NAME studio_spectrafx_preview
        COMMAND aiverse_studio_spectrafx_preview_tests)
    add_test(NAME studio_spectrafx_fire_smoke
        COMMAND aiverse_studio_spectrafx_preview_tests)
    set_tests_properties(studio_spectrafx_fire_smoke PROPERTIES
        ENVIRONMENT "AIVERSE_SPECTRA_FIRE_GRAPH_PATH=${PROJECT_SOURCE_DIR}/examples/spectrafx/fire_smoke_v2.vfx.json;AIVERSE_SPECTRA_ENGINE_ASSETS=${PROJECT_SOURCE_DIR}/engine/assets/"
        LABELS "EDITOR;SpectraFX;GPU;Volumetrics" TIMEOUT 120
        PASS_REGULAR_EXPRESSION "Studio SpectraFX Metal preview PASS"
        FAIL_REGULAR_EXPRESSION "Studio SpectraFX Metal preview FAIL")
    set_tests_properties(studio_spectrafx_preview PROPERTIES
        LABELS "EDITOR;SpectraFX;GPU" TIMEOUT 90
        PASS_REGULAR_EXPRESSION "Studio SpectraFX Metal preview PASS"
        FAIL_REGULAR_EXPRESSION "Studio SpectraFX Metal preview FAIL")
    add_executable(aiverse_studio_render_lighting_tests tests/StudioRenderLightingTests.cpp StudioSession.cpp StudioHumanCreator.cpp StudioAssetCatalog.cpp StudioAssetTransfers.cpp)
    target_include_directories(aiverse_studio_render_lighting_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_render_lighting_tests PRIVATE aiverse_lua aiverse_editor_core SQLite::SQLite3)
    add_test(NAME studio_render_lighting COMMAND aiverse_studio_render_lighting_tests "${CMAKE_CURRENT_BINARY_DIR}/render-lighting-fixture")
    set_tests_properties(studio_render_lighting PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_human_appearance_session_tests tests/StudioHumanLookSessionTests.cpp StudioSession.cpp StudioHumanCreator.cpp StudioAssetCatalog.cpp StudioAssetTransfers.cpp)
    target_include_directories(aiverse_studio_human_appearance_session_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_human_appearance_session_tests PRIVATE aiverse_lua aiverse_editor_core SQLite::SQLite3)
    add_test(NAME studio_human_appearance_session COMMAND aiverse_studio_human_appearance_session_tests)
    set_tests_properties(studio_human_appearance_session PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_liqua_session_tests tests/StudioLiquaTests.cpp StudioSession.cpp StudioHumanCreator.cpp StudioAssetCatalog.cpp StudioAssetTransfers.cpp)
    target_include_directories(aiverse_studio_liqua_session_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_liqua_session_tests PRIVATE aiverse_lua aiverse_editor_core SQLite::SQLite3 aiverse_vivid_human aiverse_modeling)
    add_test(NAME studio_liqua_session COMMAND aiverse_studio_liqua_session_tests)
    set_tests_properties(studio_liqua_session PROPERTIES LABELS "EDITOR;LIQUA" TIMEOUT 90)
    add_executable(aiverse_studio_human_creator_tests tests/StudioHumanCreatorTests.cpp)
    target_include_directories(aiverse_studio_human_creator_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_human_creator_tests PRIVATE aiverse_zstd_dec)
    add_test(NAME studio_human_creator COMMAND aiverse_studio_human_creator_tests)
    set_tests_properties(studio_human_creator PROPERTIES LABELS "EDITOR" PASS_REGULAR_EXPRESSION "studio human creator PASS")
    add_executable(aiverse_studio_content_tests tests/StudioContentDirectoryTests.cpp)
    target_include_directories(aiverse_studio_content_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_content_directory COMMAND aiverse_studio_content_tests)
    set_tests_properties(studio_content_directory PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_asset_transfer_tests tests/StudioAssetTransferTests.cpp StudioAssetCatalog.cpp StudioAssetTransfers.cpp)
    target_include_directories(aiverse_studio_asset_transfer_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_asset_transfer_tests PRIVATE SQLite::SQLite3 aiverse_editor_core)
    add_test(NAME studio_asset_transfers COMMAND aiverse_studio_asset_transfer_tests)
    set_tests_properties(studio_asset_transfers PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_move_journal_tests tests/StudioMoveJournalTests.cpp)
    target_include_directories(aiverse_studio_move_journal_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_move_journal_tests PRIVATE aiverse_editor_core)
    add_test(NAME studio_move_journal COMMAND aiverse_studio_move_journal_tests)
    set_tests_properties(studio_move_journal PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_asset_catalog_tests tests/StudioAssetCatalogTests.cpp StudioAssetCatalog.cpp)
    target_include_directories(aiverse_studio_asset_catalog_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_asset_catalog_tests PRIVATE SQLite::SQLite3 aiverse_editor_core)
    add_test(NAME studio_asset_catalog COMMAND aiverse_studio_asset_catalog_tests)
    set_tests_properties(studio_asset_catalog PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_session_tests tests/StudioSessionTests.cpp StudioSession.cpp StudioHumanCreator.cpp StudioAssetCatalog.cpp StudioAssetTransfers.cpp)
    target_include_directories(aiverse_studio_session_tests PRIVATE "${PROJECT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/third_party/box3d/include")
    target_link_libraries(aiverse_studio_session_tests PRIVATE aiverse_lua aiverse_editor_core SQLite::SQLite3)
    add_executable(aiverse_studio_fps_lighting_contract_tests tests/StudioActorLightingContractTests.cpp)
    target_include_directories(aiverse_studio_fps_lighting_contract_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_fps_lighting_contract COMMAND aiverse_studio_fps_lighting_contract_tests)
    set_tests_properties(studio_fps_lighting_contract PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_fps_lighting_document_tests tests/StudioActorLightingDocumentTests.cpp)
    target_include_directories(aiverse_studio_fps_lighting_document_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_fps_lighting_document_tests PRIVATE aiverse_editor_core)
    add_test(NAME studio_fps_lighting_document COMMAND aiverse_studio_fps_lighting_document_tests)
    set_tests_properties(studio_fps_lighting_document PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_light_preview_math_tests tests/StudioLightPreviewMathTests.cpp)
    target_include_directories(aiverse_studio_light_preview_math_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_light_preview_math COMMAND aiverse_studio_light_preview_math_tests)
    set_tests_properties(studio_light_preview_math PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_authored_lights_tests tests/StudioAuthoredLightsTests.cpp)
    target_include_directories(aiverse_studio_authored_lights_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_authored_lights_tests PRIVATE aiverse_editor_core aiverse_game_view)
    add_test(NAME studio_authored_lights COMMAND aiverse_studio_authored_lights_tests)
    set_tests_properties(studio_authored_lights PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_pbr_adapter_tests tests/StudioPbrMaterialPreviewTests.cpp)
    target_include_directories(aiverse_studio_pbr_adapter_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_pbr_adapter_tests PRIVATE aiverse_editor_core)
    add_test(NAME studio_pbr_adapter COMMAND aiverse_studio_pbr_adapter_tests)
    set_tests_properties(studio_pbr_adapter PROPERTIES LABELS "EDITOR")
    # Project Asset GUID + typed facial input bridge; GPU acceptance is
    # tested separately from this portable binding contract.
    add_executable(aiverse_studio_facial_preview_binding_tests
        tests/StudioFacialPreviewBindingTests.cpp StudioAssetCatalog.cpp)
    target_include_directories(aiverse_studio_facial_preview_binding_tests
        PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_facial_preview_binding_tests
        PRIVATE SQLite::SQLite3 aiverse_editor_core AIVERSE::vivid_human)
    add_test(NAME studio_facial_preview_binding
        COMMAND aiverse_studio_facial_preview_binding_tests)
    set_tests_properties(studio_facial_preview_binding PROPERTIES LABELS "EDITOR")

    # Stage 185: compiler/CPU proof of the real imported-model semantic
    # MotionWeave facial layer, including 52 channels and existing eye IK.
    add_executable(aiverse_studio_facial_runtime_tests
        tests/StudioFacialRuntimeTests.cpp)
    target_include_directories(aiverse_studio_facial_runtime_tests
        PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_facial_runtime_tests
        PRIVATE aiverse_models aiverse_zstd_dec AIVERSE::libraries)
    add_test(NAME studio_facial_runtime
        COMMAND aiverse_studio_facial_runtime_tests)
    set_tests_properties(studio_facial_runtime PROPERTIES LABELS "EDITOR")

    add_executable(aiverse_studio_facial_gpu_tests
        tests/StudioFacialGpuTests.mm StudioFacialGpuPreview.cpp StudioAssetCatalog.cpp)
    target_include_directories(aiverse_studio_facial_gpu_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_facial_gpu_tests PRIVATE
        SQLite::SQLite3 aiverse_editor_core aiverse_runtime AIVERSE::vivid_human AIVERSE::libraries
        "-framework Cocoa" "-framework QuartzCore" "-framework Metal")
    set_source_files_properties(tests/StudioFacialGpuTests.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    add_test(NAME studio_facial_gpu COMMAND aiverse_studio_facial_gpu_tests)
    set_tests_properties(studio_facial_gpu PROPERTIES LABELS "EDITOR;GPU" TIMEOUT 60)

    # Facial Control Rig authoring is project-local and native validated.
    add_executable(aiverse_studio_facial_rig_tests tests/StudioFacialRigDocumentTests.cpp)
    target_include_directories(aiverse_studio_facial_rig_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_facial_rig_tests PRIVATE aiverse_editor_core)
    add_test(NAME studio_facial_rig_document COMMAND aiverse_studio_facial_rig_tests)
    set_tests_properties(studio_facial_rig_document PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_shader_graph_draft_tests tests/StudioShaderGraphDraftTests.cpp)
    target_include_directories(aiverse_studio_shader_graph_draft_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_shader_graph_draft_tests PRIVATE aiverse_editor_core)
    add_test(NAME studio_shader_graph_draft COMMAND aiverse_studio_shader_graph_draft_tests)
    set_tests_properties(studio_shader_graph_draft PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_shader_graph_name_tests tests/StudioShaderGraphValidationTests.cpp)
    target_include_directories(aiverse_studio_shader_graph_name_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_shader_graph_name COMMAND aiverse_studio_shader_graph_name_tests)
    set_tests_properties(studio_shader_graph_name PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_material_validation_tests tests/StudioMaterialValidationTests.cpp)
    target_include_directories(aiverse_studio_material_validation_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_material_validation COMMAND aiverse_studio_material_validation_tests)
    add_executable(aiverse_studio_macro_material_patch_tests tests/StudioMacroMaterialPatchTests.cpp)
    target_include_directories(aiverse_studio_macro_material_patch_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_macro_material_patch_tests PRIVATE aiverse_editor_core)
    add_test(NAME studio_macro_material_patch COMMAND aiverse_studio_macro_material_patch_tests)
    set_tests_properties(studio_macro_material_patch PROPERTIES LABELS "EDITOR;MACRO")
    find_program(AIVERSE_STUDIO_NODE node)
    if(AIVERSE_STUDIO_NODE)
        add_test(NAME studio_bridge COMMAND "${AIVERSE_STUDIO_NODE}" --experimental-strip-types --test
            "${PROJECT_SOURCE_DIR}/apps/studio-web/tests/bridge.test.mjs")
        add_test(NAME studio_material_schema
            COMMAND "${AIVERSE_STUDIO_NODE}" --experimental-strip-types --test
            "${PROJECT_SOURCE_DIR}/apps/studio-web/tests/materialSchema.test.mjs")
    endif()
    set_tests_properties(studio_material_validation PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_lighting_validation_tests tests/StudioLightingValidationTests.cpp)
    target_include_directories(aiverse_studio_lighting_validation_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_lighting_validation COMMAND aiverse_studio_lighting_validation_tests)
    set_tests_properties(studio_lighting_validation PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_model_picking_tests tests/StudioModelPickingTests.cpp)
    target_include_directories(aiverse_studio_model_picking_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_model_picking_tests PRIVATE aiverse_editor_core)
    add_test(NAME studio_model_picking COMMAND aiverse_studio_model_picking_tests)
    set_tests_properties(studio_model_picking PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_visual_picking_tests tests/StudioVisualPickingTests.cpp)
    target_include_directories(aiverse_studio_visual_picking_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_visual_picking_tests PRIVATE aiverse_editor_core)
    add_test(NAME studio_visual_picking COMMAND aiverse_studio_visual_picking_tests)
    set_tests_properties(studio_visual_picking PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_document_visuals_tests tests/StudioDocumentVisualsTests.cpp)
    target_include_directories(aiverse_studio_document_visuals_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_document_visuals_tests PRIVATE aiverse_editor_core)
    add_test(NAME studio_document_visuals COMMAND aiverse_studio_document_visuals_tests)
    set_tests_properties(studio_document_visuals PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_scene_nodes_tests tests/StudioSceneNodesTests.cpp)
    target_include_directories(aiverse_studio_scene_nodes_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_scene_nodes_tests PRIVATE aiverse_editor_core)
    add_test(NAME studio_scene_nodes COMMAND aiverse_studio_scene_nodes_tests)
    set_tests_properties(studio_scene_nodes PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_terrain_tests tests/StudioTerrainGeometryTests.cpp)
    target_include_directories(aiverse_studio_terrain_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_terrain_tests PRIVATE aiverse_editor_core)
    add_test(NAME studio_terrain_geometry COMMAND aiverse_studio_terrain_tests)
    set_tests_properties(studio_terrain_geometry PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_spectra_transfer_tests tests/StudioSpectraTransferLeaseTests.cpp)
    target_include_directories(aiverse_studio_spectra_transfer_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_spectra_transfer COMMAND aiverse_studio_spectra_transfer_tests)
    set_tests_properties(studio_spectra_transfer PROPERTIES LABELS "EDITOR;SpectraFX")
    add_executable(aiverse_studio_spectra_error_report_tests tests/StudioSpectraErrorReportTests.cpp)
    target_include_directories(aiverse_studio_spectra_error_report_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_spectra_error_report_tests PRIVATE aiverse_editor_core)
    add_test(NAME studio_spectra_error_report COMMAND aiverse_studio_spectra_error_report_tests)
    set_tests_properties(studio_spectra_error_report PROPERTIES LABELS "EDITOR;SpectraFX"
        PASS_REGULAR_EXPRESSION "Studio SpectraFX error report PASS")
    add_executable(aiverse_studio_viewport_layout_tests tests/StudioViewportLayoutTests.cpp)
    target_include_directories(aiverse_studio_viewport_layout_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_viewport_layout COMMAND aiverse_studio_viewport_layout_tests)
    set_tests_properties(studio_viewport_layout PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_preview_asset_versions_tests tests/StudioPreviewAssetVersionsTests.cpp)
    target_include_directories(aiverse_studio_preview_asset_versions_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_preview_asset_versions COMMAND aiverse_studio_preview_asset_versions_tests)
    set_tests_properties(studio_preview_asset_versions PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_preview_asset_audit_tests tests/StudioPreviewAssetAuditTests.cpp)
    target_include_directories(aiverse_studio_preview_asset_audit_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_preview_asset_audit COMMAND aiverse_studio_preview_asset_audit_tests)
    set_tests_properties(studio_preview_asset_audit PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_preview_map_scope_tests tests/StudioPreviewMapReadScopeTests.cpp)
    target_include_directories(aiverse_studio_preview_map_scope_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_preview_map_scope COMMAND aiverse_studio_preview_map_scope_tests)
    set_tests_properties(studio_preview_map_scope PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_preview_installed_package_tests tests/StudioInstalledPreviewPackageTests.cpp)
    target_include_directories(aiverse_studio_preview_installed_package_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_preview_installed_package_tests PRIVATE aiverse_engine aiverse_pack)
    add_test(NAME studio_preview_installed_package COMMAND aiverse_studio_preview_installed_package_tests)
    set_tests_properties(studio_preview_installed_package PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_preview_package_scopes_tests tests/StudioPreviewPackageScopesTests.cpp)
    target_include_directories(aiverse_studio_preview_package_scopes_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_preview_package_scopes COMMAND aiverse_studio_preview_package_scopes_tests)
    set_tests_properties(studio_preview_package_scopes PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_preview_web_owners_tests tests/StudioPreviewWebOwnersTests.cpp)
    target_include_directories(aiverse_studio_preview_web_owners_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_preview_web_owners COMMAND aiverse_studio_preview_web_owners_tests)
    set_tests_properties(studio_preview_web_owners PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_scene_shortcut_input_tests tests/StudioSceneShortcutInputTests.cpp)
    target_include_directories(aiverse_studio_scene_shortcut_input_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_scene_shortcut_input COMMAND aiverse_studio_scene_shortcut_input_tests)
    set_tests_properties(studio_scene_shortcut_input PROPERTIES LABELS "EDITOR;INPUT")
    add_executable(aiverse_studio_scene_edit_input_tests tests/StudioSceneEditInputTests.cpp)
    target_include_directories(aiverse_studio_scene_edit_input_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_scene_edit_input COMMAND aiverse_studio_scene_edit_input_tests)
    set_tests_properties(studio_scene_edit_input PROPERTIES LABELS "EDITOR;INPUT")
    add_executable(aiverse_studio_scene_navigation_input_tests tests/StudioSceneNavigationInputTests.cpp)
    target_include_directories(aiverse_studio_scene_navigation_input_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_scene_navigation_input COMMAND aiverse_studio_scene_navigation_input_tests)
    set_tests_properties(studio_scene_navigation_input PROPERTIES LABELS "EDITOR;INPUT")
    add_executable(aiverse_studio_preview_input_tests tests/StudioPreviewInputTests.cpp)
    target_include_directories(aiverse_studio_preview_input_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_preview_input COMMAND aiverse_studio_preview_input_tests)
    set_tests_properties(studio_preview_input PROPERTIES LABELS "EDITOR;INPUT")
    add_executable(aiverse_studio_background_pointer_tests tests/StudioBackgroundPointerTests.cpp)
    target_include_directories(aiverse_studio_background_pointer_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_background_pointer COMMAND aiverse_studio_background_pointer_tests)
    set_tests_properties(studio_background_pointer PROPERTIES LABELS "EDITOR;INPUT")
    add_executable(aiverse_studio_panel_input_tests tests/StudioPanelInputTests.cpp
        "${PROJECT_SOURCE_DIR}/engine/data/Json.cpp" "${PROJECT_SOURCE_DIR}/engine/core/Fixed.cpp")
    target_include_directories(aiverse_studio_panel_input_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    # StudioPanelInputOwners::closeSender/cancelAll call the speech backend.
    # Link the same implementation as Studio; this fixture does not start
    # microphone recognition or require a permission prompt.
    if(APPLE)
        target_sources(aiverse_studio_panel_input_tests PRIVATE ../editor/EditorSpeech_mac.mm)
        target_link_libraries(aiverse_studio_panel_input_tests PRIVATE
            "-framework Foundation" "-framework AVFoundation" "-framework Speech")
    else()
        target_sources(aiverse_studio_panel_input_tests PRIVATE ../editor/EditorSpeech.cpp)
    endif()
    add_test(NAME studio_panel_input COMMAND aiverse_studio_panel_input_tests)
    set_tests_properties(studio_panel_input PROPERTIES LABELS "EDITOR;INPUT")
    add_executable(aiverse_studio_preview_sessions_tests tests/StudioPreviewSessionsTests.cpp)
    target_include_directories(aiverse_studio_preview_sessions_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_preview_sessions COMMAND aiverse_studio_preview_sessions_tests)
    set_tests_properties(studio_preview_sessions PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_preview_readback_tests tests/StudioPreviewReadbackTests.cpp)
    target_include_directories(aiverse_studio_preview_readback_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    find_package(Threads REQUIRED)
    target_link_libraries(aiverse_studio_preview_readback_tests PRIVATE Threads::Threads)
    add_test(NAME studio_preview_readback COMMAND aiverse_studio_preview_readback_tests)
    set_tests_properties(studio_preview_readback PROPERTIES LABELS "EDITOR")
    add_executable(aiverse_studio_render_thread_tests tests/StudioRenderThreadTests.cpp)
    target_include_directories(aiverse_studio_render_thread_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    find_package(Threads REQUIRED)
    target_link_libraries(aiverse_studio_render_thread_tests PRIVATE Threads::Threads)
    add_test(NAME studio_render_thread COMMAND aiverse_studio_render_thread_tests)
    set_tests_properties(studio_render_thread PROPERTIES LABELS "EDITOR")
    add_test(NAME splat_studio COMMAND aiverse_studio_session_tests --splats "${PROJECT_SOURCE_DIR}")
    set_tests_properties(splat_studio PROPERTIES LABELS "EDITOR;SPLAT")
    add_test(NAME pulse_studio COMMAND aiverse_studio_session_tests --pulse "${PROJECT_SOURCE_DIR}")
    set_tests_properties(pulse_studio PROPERTIES LABELS "EDITOR")
    add_test(NAME studio_session COMMAND aiverse_studio_session_tests)
    if(Python3_EXECUTABLE AND TARGET aiversemcp)
        add_test(NAME terraweave_photo_studio COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/terraweave_photo_mcp.py
            $<TARGET_FILE:aiversemcp> ${PROJECT_SOURCE_DIR} $<TARGET_FILE:aiverse_studio_session_tests>)
    endif()
    # The recovery test opens "fixture" by ID from its temporary engine root.
    # An inherited package catalog would redirect that lookup outside the fixture.
    set_tests_properties(studio_session PROPERTIES
        LABELS "EDITOR"
        ENVIRONMENT "AIVERSE_AGENT_LINK_DIR=${CMAKE_CURRENT_BINARY_DIR}/session-test-agent-link"
        ENVIRONMENT_MODIFICATION "AIVERSE_TEMPLATES_DIR=unset:")
endif()

# Keep dependency-light input/history contracts in the ordinary CTest inventory.
if(AIVERSE_BUILD_TESTS)
    find_program(AIVERSE_STUDIO_SCENE_NODE node)
    if(AIVERSE_STUDIO_SCENE_NODE)
        add_test(NAME studio_scene_input_queue COMMAND "${AIVERSE_STUDIO_SCENE_NODE}" --experimental-strip-types --test
            "${PROJECT_SOURCE_DIR}/apps/studio-web/tests/sceneInputQueue.test.mjs"
            "${PROJECT_SOURCE_DIR}/apps/studio-web/tests/sceneInputDevices.test.mjs"
            "${PROJECT_SOURCE_DIR}/apps/studio-web/tests/bridge.test.mjs")
        set_tests_properties(studio_scene_input_queue PROPERTIES LABELS "EDITOR;INPUT")
    endif()
    add_executable(aiverse_studio_scene_capture_generation_tests tests/StudioSceneCaptureGenerationTests.cpp)
    target_include_directories(aiverse_studio_scene_capture_generation_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    add_test(NAME studio_scene_capture_generation COMMAND aiverse_studio_scene_capture_generation_tests)
    set_tests_properties(studio_scene_capture_generation PROPERTIES LABELS "EDITOR;INPUT")
    add_executable(aiverse_studio_wizard_dictation_tests tests/StudioWizardDictationTests.cpp)
    target_include_directories(aiverse_studio_wizard_dictation_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_wizard_dictation_tests PRIVATE aiverse_engine)
    add_test(NAME studio_wizard_dictation COMMAND aiverse_studio_wizard_dictation_tests)
    add_executable(aiverse_studio_owner_history_tests tests/StudioOwnerHistoryTests.cpp)
    target_include_directories(aiverse_studio_owner_history_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_owner_history_tests PRIVATE aiverse_engine aiverse_pack)
    add_test(NAME studio_owner_history COMMAND aiverse_studio_owner_history_tests)
    set_tests_properties(studio_owner_history PROPERTIES LABELS "EDITOR")
    if(Python3_Interpreter_FOUND)
        add_test(NAME studio_scene_input_source_contract
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tools/studio/test_scene_tools.py")
        set_tests_properties(studio_scene_input_source_contract PROPERTIES LABELS "EDITOR;INPUT")
        if(APPLE)
            set(studio_distribution "$<TARGET_BUNDLE_DIR:aiverse_studio>")
        else()
            set(studio_distribution "$<TARGET_FILE_DIR:aiverse_studio>")
        endif()
        set(studio_player_check)
        if(TARGET aiverse_client)
            set(studio_player_check --require-player)
        endif()
        add_test(NAME studio_standalone_bundle
            COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/standalone_bundle.py"
                "${studio_distribution}" ${studio_player_check})
        set_tests_properties(studio_standalone_bundle PROPERTIES LABELS "EDITOR;MCP")
        add_test(NAME studio_wizard_art_download
            COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tests/wizard_art_download.py")
    endif()
    if(TARGET SQLite::SQLite3 AND TARGET aiverse_editor_core)
        add_executable(aiverse_studio_building_bridge_tests
            tests/StudioBuildingBridgeTests.cpp
            StudioSession.cpp StudioHumanCreator.cpp
            StudioAssetCatalog.cpp
            StudioAssetTransfers.cpp)
        target_include_directories(aiverse_studio_building_bridge_tests PRIVATE
            "${PROJECT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/third_party/box3d/include")
        target_link_libraries(aiverse_studio_building_bridge_tests PRIVATE
            SQLite::SQLite3 aiverse_lua aiverse_editor_core aiverse_models aiverse_zstd_dec
            aiverse_vivid_human aiverse_modeling AIVERSE::libraries)
        add_test(NAME studio_building_bridge
            COMMAND aiverse_studio_building_bridge_tests "${PROJECT_SOURCE_DIR}")
        set_tests_properties(studio_building_bridge PROPERTIES LABELS "EDITOR"
            PASS_REGULAR_EXPRESSION "studio building bridge PASS")
    endif()
    if(TARGET aiversemcp AND Python3_Interpreter_FOUND)
        add_test(NAME studio_mcp_registry
            COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/mcp/audit_registry.py"
                "$<TARGET_FILE:aiversemcp>" --engine "${PROJECT_SOURCE_DIR}")
        set_tests_properties(studio_mcp_registry PROPERTIES LABELS "EDITOR;MCP" TIMEOUT 90)
    endif()
endif()

foreach(target aiverse_studio aiverse_studio_session_tests aiverse_studio_human_appearance_session_tests aiverse_studio_human_creator_tests
        aiverse_studio_render_lighting_tests aiverse_studio_metal_lighting_tests)
    if(TARGET ${target})
        target_link_libraries(${target} PRIVATE aiverse_vivid_human aiverse_modeling)
    endif()
endforeach()
if(APPLE)
    add_executable(aiverse_vivid_assemble ../../tools/vivid-creator/assemble.cpp)
    target_include_directories(aiverse_vivid_assemble PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_vivid_assemble PRIVATE aiverse_vivid_human aiverse_modeling aiverse_zstd_dec)
endif()

if(AIVERSE_BUILD_TESTS)
    get_property(studio_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    list(FILTER studio_test_targets INCLUDE REGEX "^aiverse_studio_.*_tests$")
    add_custom_target(aiverse_studio_verification DEPENDS aiverse_studio aiversemcp ${studio_test_targets})
endif()
