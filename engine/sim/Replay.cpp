#include "Replay.h"
#include "../data/JsonCompose.h"
#include "../core/Hash.h"
#include <fstream>
#include <iterator>

namespace aiverse {

std::string Replay::encode() const {
    ByteWriter w;
    w.u32(kMagic); w.u32(version);
    w.str(module); w.str(rulesPath); w.str(mapPath);
    w.u64(dataHash); w.u64(seed); w.u32(tickRate); w.u32(inputDelay);
    w.u32(endTick); w.u64(finalChecksum); w.u32(checksumInterval);
    w.u32(uint32_t(commands.size()));
    for (auto& c : commands) writeCommand(w, c);
    w.u32(uint32_t(checksums.size()));
    for (auto& [t, h] : checksums) { w.u32(t); w.u64(h); }
    if (version >= 2) { w.u8(uint8_t(numericMode)); w.str(buildId); }
    return std::string(reinterpret_cast<const char*>(w.buf.data()), w.buf.size());
}

bool Replay::save(const std::string& path) const {
    const auto bytes = encode();
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f.write(bytes.data(), std::streamsize(bytes.size()));
    return bool(f);
}

bool Replay::load(const std::string& path, std::string* err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { if (err) *err = "cannot open " + path; return false; }
    return decode(std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()), err);
}

bool Replay::decode(const std::string& bytes, std::string* err) {
    ByteReader r(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    if (r.u32() != kMagic) { if (err) *err = "not a replay file"; return false; }
    const uint32_t fileVersion = r.u32();
    if (fileVersion == 1 || fileVersion == 2) {
        if (err) *err = "AIVERSE 4.x or earlier replay. Play it in the original game version. AIVERSE 5 cannot convert replays.";
        return false;
    }
    if (fileVersion != kVersion) { if (err) *err = "unsupported replay version"; return false; }
    module = r.str(); rulesPath = r.str(); mapPath = r.str();
    dataHash = r.u64(); seed = r.u64(); tickRate = r.u32(); inputDelay = r.u32();
    endTick = r.u32(); finalChecksum = r.u64(); checksumInterval = r.u32();
    uint32_t n = r.u32();
    commands.clear();
    for (uint32_t i = 0; i < n && r.ok(); ++i) commands.push_back(readCommand(r));
    uint32_t m = r.u32();
    checksums.clear();
    for (uint32_t i = 0; i < m && r.ok(); ++i) { uint32_t t = r.u32(); uint64_t h = r.u64(); checksums.emplace_back(t, h); }
    version = fileVersion;
    const uint8_t mode = r.u8();
    if (mode > uint8_t(NumericMode::Float)) { if (err) *err = "unknown numeric mode in replay"; return false; }
    numericMode = NumericMode(mode); buildId = r.str();
    if (!r.ok()) { if (err) *err = "truncated replay"; return false; }
    return true;
}

#ifndef AIVERSE_ENGINE_VERSION
#define AIVERSE_ENGINE_VERSION "dev"
#endif

std::string Replay::currentBuildId() {
#if defined(__clang__)
    const std::string compiler = "clang-" __clang_version__;
#elif defined(__GNUC__)
    const std::string compiler = "gcc-" __VERSION__;
#elif defined(_MSC_VER)
    const std::string compiler = "msvc-" + std::to_string(_MSC_FULL_VER);
#else
    const std::string compiler = "cc";
#endif
#if defined(__EMSCRIPTEN__)
    const char* os = "web";
#elif defined(__ANDROID__)
    const char* os = "android";
#elif defined(__APPLE__)
    const char* os = "apple";
#elif defined(_WIN32)
    const char* os = "windows";
#elif defined(__linux__)
    const char* os = "linux";
#else
    const char* os = "other";
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    const char* arch = "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
    const char* arch = "x64";
#elif defined(__wasm__)
    const char* arch = "wasm";
#else
    const char* arch = "other";
#endif
    std::string id = std::string("aiverse-") + AIVERSE_ENGINE_VERSION + "|" + compiler + "|" + os + "-" + arch + "|" +
                     numericModeName(kNumericMode);
    for (char& ch : id) if (ch == ' ') ch = '_';
    return id;
}

bool Replay::playableHere(std::string* why) const {
    auto refuse = [&](std::string reason) { if (why) *why = std::move(reason); return false; };
    if (version != kVersion) return refuse("unsupported replay version");
    if (numericMode != kNumericMode)
        return refuse(std::string("replay was recorded in the ") + numericModeName(numericMode) + " numeric mode, this build is " +
                      numericModeName(kNumericMode));
    if (numericMode == NumericMode::Float && buildId != currentBuildId())
        return refuse("float replay from another build (" + buildId + "); float results are only reproducible on the same build");
    return true;
}

uint64_t hashFileContents(const std::vector<std::string>& paths) {
    Hasher h;
    for (auto& p : paths) {
        std::ifstream f(p, std::ios::binary);
        std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        h.str(s);
    }
    return h.value();
}

uint64_t hashGameData(const std::string& rulesPath, const std::string& mapPath) {
    std::vector<std::string> files;
    try { files = composedFiles(rulesPath, fileReader()); } catch (const std::exception&) { files = {rulesPath}; }
    files.push_back(mapPath);
    return hashFileContents(files);
}

} // namespace aiverse
