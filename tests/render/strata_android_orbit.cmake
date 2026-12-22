# Opt-in via CMAKE_PROJECT_TOP_LEVEL_INCLUDES on an Android NDK build.
function(strata_android_orbit)
    if(NOT ANDROID OR NOT TARGET aiverse_gfx_vulkan OR NOT TARGET aiverse_strata_portable)
        message(FATAL_ERROR "The STRATA Android orbit requires NDK, STRATA and Vulkan")
    endif()
    add_executable(aiverse_strata_android_orbit tests/render/strata_android_orbit.cpp)
    target_link_libraries(aiverse_strata_android_orbit PRIVATE
        aiverse_strata_portable aiverse_gfx_vulkan aiverse_zstd_dec android log)
    target_link_options(aiverse_strata_android_orbit PRIVATE -s)
endfunction()
cmake_language(DEFER CALL strata_android_orbit)
