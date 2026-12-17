// Versioned C ABI of a project native module built as a shared library for desktop Debug hot reload
// (docs/livepatch.md, Stage 35). The module source is the same as for the static build (docs/native-modules.md);
// the shared-library variant adds one exported C entry point with AIVERSE_NATIVE_MODULE_EXPORT. The engine loads it
// only in desktop Debug builds (engine/game/NativeHotReload.h) and refuses any mismatch of the ABI version, the
// NativeModule layout or the compiler/standard library identity, because C++ descriptors cross the library boundary.
#pragma once
#include <cstdint>
#include "Native.h"

namespace aiverse::game {

// Keep the lookup symbol stable so older tables are diagnosed before create(). ABI 3 registers static systems.
inline constexpr uint32_t kNativeModuleAbi = 3;

#define AIVERSE_ABI_STR2(x) #x
#define AIVERSE_ABI_STR(x) AIVERSE_ABI_STR2(x)
#if defined(__clang__)
#define AIVERSE_ABI_CC "clang " __clang_version__
#elif defined(__GNUC__)
#define AIVERSE_ABI_CC "gcc " __VERSION__
#elif defined(_MSC_VER)
#define AIVERSE_ABI_CC "msvc " AIVERSE_ABI_STR(_MSC_FULL_VER)
#else
#define AIVERSE_ABI_CC "unknown"
#endif
#if defined(_LIBCPP_VERSION)
#define AIVERSE_ABI_STDLIB " libc++ " AIVERSE_ABI_STR(_LIBCPP_VERSION)
#elif defined(__GLIBCXX__)
#define AIVERSE_ABI_STDLIB " libstdc++ " AIVERSE_ABI_STR(__GLIBCXX__)
#else
#define AIVERSE_ABI_STDLIB ""
#endif
// Web (livepatch-web-code): a side module must come from the same emsdk as the main module.
#if defined(__EMSCRIPTEN__)
#define AIVERSE_ABI_EM " emscripten " AIVERSE_ABI_STR(__EMSCRIPTEN_major__) "." AIVERSE_ABI_STR(__EMSCRIPTEN_minor__) "." AIVERSE_ABI_STR(__EMSCRIPTEN_tiny__)
#else
#define AIVERSE_ABI_EM ""
#endif
inline const char* nativeToolchainId() noexcept { return AIVERSE_ABI_CC AIVERSE_ABI_STDLIB AIVERSE_ABI_EM; }

extern "C" {
struct AiverseNativeModuleAbi {
    uint32_t abi;                 // kNativeModuleAbi
    uint32_t moduleSize;          // sizeof(NativeModule)
    uint32_t stateSize;           // sizeof(NativeState)
    const char* toolchain;        // nativeToolchainId()
    const char* id;               // module id (rules.json nativeModules id)
    uint32_t version;             // module version
    aiverse::game::NativeModule* (*create)();
    void (*destroy)(aiverse::game::NativeModule*);
};
}
inline constexpr const char* kNativeModuleAbiSymbol = "aiverse_native_module_abi_v1";

} // namespace aiverse::game

// In the module source, under the shared-library build only (AIVERSE_NATIVE_HOT is defined by
// aiverse_native_module_hot in CMake): AIVERSE_NATIVE_MODULE_EXPORT(pulse, 1, createPulseModule)
#if defined(_WIN32)
#define AIVERSE_NATIVE_API extern "C" __declspec(dllexport)
#else
#define AIVERSE_NATIVE_API extern "C" __attribute__((visibility("default")))
#endif
#define AIVERSE_NATIVE_MODULE_EXPORT(ID, VERSION, FACTORY)                                                      \
    AIVERSE_NATIVE_API const ::aiverse::game::AiverseNativeModuleAbi* aiverse_native_module_abi_v1() {         \
        static const ::aiverse::game::AiverseNativeModuleAbi abi{                                               \
            ::aiverse::game::kNativeModuleAbi, uint32_t(sizeof(::aiverse::game::NativeModule)),                 \
            uint32_t(sizeof(::aiverse::game::NativeState)), ::aiverse::game::nativeToolchainId(), #ID, VERSION, \
            [] { return FACTORY().release(); }, [](::aiverse::game::NativeModule* m) { delete m; }};            \
        return &abi;                                                                                            \
    }
