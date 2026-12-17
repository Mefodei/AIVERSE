#include "NativeHotReload.h"
#include "NativeAbi.h"
#include "engine/pack/Sha256.h"
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if defined(_WIN32)
#include <windows.h>
#elif !defined(__EMSCRIPTEN__) || defined(AIVERSE_NATIVE_HOT_WEB)
#include <dlfcn.h>
#endif

namespace aiverse::game {

// Platform gate only; hosts use it in Debug builds (GameClient: !NDEBUG), tests in any configuration.
// Web: only the opt-in dynamic flavour (AIVERSE_NATIVE_HOT_RELOAD on Emscripten defines AIVERSE_NATIVE_HOT_WEB: every
// object -fPIC, the client linked with -sMAIN_MODULE=1) loads WebAssembly side modules through dlopen.
#if (defined(__EMSCRIPTEN__) && !defined(AIVERSE_NATIVE_HOT_WEB)) || defined(__ANDROID__) || (defined(__APPLE__) && defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)
bool nativeHotReloadAvailable() noexcept { return false; }
std::optional<LoadedNativeCode> loadNativeCode(const std::string&, const std::string&, std::string* why) {
    if (why) *why = "native hot reload is available only on desktop platforms";
    return std::nullopt;
}
#else
bool nativeHotReloadAvailable() noexcept { return true; }

namespace {
struct Library {
#if defined(_WIN32)
    HMODULE h = nullptr;
    void* symbol(const char* n) const { return reinterpret_cast<void*>(GetProcAddress(h, n)); }
#else
    void* h = nullptr;
    void* symbol(const char* n) const { return dlsym(h, n); }
#endif
    // Never unloaded while the process runs (see NativeHotReload.h).
};
} // namespace

std::optional<LoadedNativeCode> loadNativeCode(const std::string& path, const std::string& expectedId, std::string* why) {
    auto fail = [&](const std::string& r) -> std::optional<LoadedNativeCode> { if (why) *why = r; return std::nullopt; };
    std::ifstream in(path, std::ios::binary);
    if (!in) return fail("cannot read the library");
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty() || bytes.size() > (256u << 20)) return fail("library size");
#if defined(__EMSCRIPTEN__)
    // dlopen compiles synchronously; browsers refuse that above 8 MiB on the main thread.
    if (bytes.size() > kNativeWebModuleMaxBytes) return fail("side module above 8 MiB (strip debug info: -g0)");
    if (bytes.compare(0, 8, std::string("\0asm\x01\0\0\0", 8)) != 0) return fail("not a WebAssembly module");
#endif
    const auto digest = pack::sha256(bytes.data(), bytes.size());
    const std::string hash = pack::toHex(digest.data(), digest.size());
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path copy = fs::temp_directory_path(ec) /
                          ("aiverse-live-" + expectedId + "-" + hash.substr(0, 16) + fs::path(path).extension().string());
    if (ec) return fail("no temporary folder");
    if (!fs::exists(copy, ec)) {
        std::ofstream out(copy, std::ios::binary);
        out.write(bytes.data(), std::streamsize(bytes.size()));
        if (!out) return fail("cannot stage the library copy");
    }
    auto lib = std::make_shared<Library>();
#if defined(_WIN32)
    lib->h = LoadLibraryW(copy.wstring().c_str());
#else
    lib->h = dlopen(copy.string().c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
    if (!lib->h) return fail("the library does not load (missing engine symbols? build the host with exports)");
    using Entry = const AiverseNativeModuleAbi* (*)();
    const auto entry = reinterpret_cast<Entry>(lib->symbol(kNativeModuleAbiSymbol));
    if (!entry) return fail("no aiverse_native_module_abi_v1 export");
    const AiverseNativeModuleAbi* abi = entry();
    if (!abi) return fail("missing native module ABI table");
    if (abi->abi != kNativeModuleAbi)
        return fail("native module ABI " + std::to_string(abi->abi) + " is incompatible, rebuild with the AIVERSE 5.0 SDK (ABI " +
                    std::to_string(kNativeModuleAbi) + ")");
    if (abi->moduleSize != sizeof(NativeModule) || abi->stateSize != sizeof(NativeState))
        return fail("NativeModule layout differs from this engine");
    if (!abi->toolchain || std::strcmp(abi->toolchain, nativeToolchainId()) != 0)
        return fail("built with another compiler or standard library");
    if (!abi->id || expectedId != abi->id) return fail("module id differs");
    if (!abi->create || !abi->destroy) return fail("incomplete ABI table");
    NativeModule* raw = abi->create();
    if (!raw) return fail("factory returned null");
    LoadedNativeCode out;
    out.id = abi->id;
    out.version = abi->version;
    out.sha256 = hash;
    out.instance = std::shared_ptr<NativeModule>(raw, [lib, destroy = abi->destroy](NativeModule* m) { destroy(m); });
    return out;
}
#endif

std::string nativeCodeFolder() {
    const char* dir = std::getenv("AIVERSE_LIVEPATCH_MODULES");
    return dir && *dir ? std::string(dir) : std::string("livepatch-modules");
}

bool stageNativeCode(const std::string& folder, const std::string& id, const std::string& sha256,
                     const std::string& bytes, std::string* why) {
    auto fail = [&](const std::string& r) { if (why) *why = r; return false; };
    if (id.empty() || id.size() > 48 || !(id[0] >= 'a' && id[0] <= 'z')) return fail("module id");
    for (char c : id)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return fail("module id");
    if (bytes.empty() || bytes.size() > kNativeWebModuleMaxBytes) return fail("module size");
    const auto digest = pack::sha256(bytes.data(), bytes.size());
    if (pack::toHex(digest.data(), digest.size()) != sha256) return fail("module hash differs from the proposal");
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(folder, ec);
#if defined(__EMSCRIPTEN__)
    const char* ext = ".wasm";
#elif defined(_WIN32)
    const char* ext = ".dll";
#elif defined(__APPLE__)
    const char* ext = ".dylib";
#else
    const char* ext = ".so";
#endif
    const fs::path path = fs::path(folder) / (id + "." + sha256.substr(0, 16) + ext);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), std::streamsize(bytes.size()));
    if (!out) return fail("cannot write the module");
    return true;
}

std::vector<std::string> offerNativeCodeFolder(NativeModules& modules, const std::string& folder, const std::string& id,
                                               std::string* why) {
    std::vector<std::string> offered;
    namespace fs = std::filesystem;
    std::error_code ec;
    for (const auto& item : fs::directory_iterator(folder, ec)) {
        const std::string name = item.path().filename().string();
        const std::string ext = item.path().extension().string();
#if defined(__EMSCRIPTEN__)
        if (!item.is_regular_file() || ext != ".wasm") continue;
#else
        if (!item.is_regular_file() || (ext != ".so" && ext != ".dylib" && ext != ".dll")) continue;
#endif
        if (name.rfind(id + ".", 0) != 0 && name.rfind("lib" + id + ".", 0) != 0) continue;
        auto code = loadNativeCode(item.path().string(), id, why);
        if (!code) continue;
        if (modules.offerCode(id, code->sha256, code->instance, why)) offered.push_back(code->sha256);
    }
    return offered;
}

} // namespace aiverse::game
