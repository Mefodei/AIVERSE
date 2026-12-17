// Match every other guard. An old binary must be refused before the host invokes any factory.
#include "engine/game/NativeAbi.h"
#include <cstdlib>

AIVERSE_NATIVE_API const aiverse::game::AiverseNativeModuleAbi* aiverse_native_module_abi_v1() {
    using namespace aiverse::game;
    static_assert(AIVERSE_TEST_OLD_ABI < kNativeModuleAbi);
    static const AiverseNativeModuleAbi table{
        AIVERSE_TEST_OLD_ABI, sizeof(NativeModule), sizeof(NativeState), nativeToolchainId(), "pulse", 1,
        []() -> NativeModule* { std::abort(); }, [](NativeModule*) { std::abort(); }};
    return &table;
}
