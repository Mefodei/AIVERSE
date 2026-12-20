// aiversebuild — packages a game (content folder with game.json) for every platform.
//
//   aiversebuild --project <project dir or .aiverse> --target <macos|ios|android|web|windows|linux|all>
//            [--engine <engine dir>] [--out <dir>] [--config Debug|Release]
//            [--generate-only] [--team <Apple team id>] [--jobs N] [--portable-paths] [--numeric-mode M]
//            [--no-pack] [--pack-level N] [--no-atlas] [--audio auto|off|desktop|mobile|web]
//            [--split | --no-split] [--chunk-size 8MB] [--base-size 40MB] [--total-size 1GB] [--fill-base]
//
// Split builds (game.json "packaging", see splitConfig): the app ships only the base pack with
// what the game needs to start; the rest goes to <out>/<target>/chunks/ for upload, downloaded
// at runtime from packaging.sources (engine/pack/Chunks.h).
//
// Content (game folder + engine/assets) ships as one compressed resource pack
// content/content.rpak; --no-pack ships the loose folder instead (debugging). Every build prints
// a size report and writes it to <out>/<target>/size-report.txt (+ size-report.json for the
// editor). Small 2D images are packed into texture atlases per platform profile (= target; page
// size limit from game.json "atlas", see docs/game-format.md); --no-atlas ships them as is.
// Sounds and music are re-encoded per target the same way (audio.json "build" profiles, see
// tools/audiopack): desktop targets use "desktop", ios/android "mobile", web "web"; --audio
// <profile> forces one, --audio off ships the files as they are.
//
// Outputs (default <project>/Builds/<target>):
//   macos    <Name>.app                     (universal arm64+x86_64, ad-hoc signed)
//   ios      Xcode project (self-contained export) + simulator build check
//   android  Gradle project (self-contained export) + APK when the Android SDK is found
//   web      index.html / .js / .wasm / .data
//   windows  <Name>.exe + content (MSVC on Windows; MinGW cross-compiler elsewhere),
//            otherwise a source package with build.bat
//   linux    <Name> + content
//
// Toolchains (tools/aiversebuild/Toolchains.h): every build first checks what the target needs
// (cmake, emsdk, JDK, Android SDK, Xcode, ...), also outside PATH, and puts the found folders on
// PATH for its children. Missing tools fail the build with exit code 3 and a line
//   AIVERSE_MISSING_TOOLCHAIN <target>: <id>,<id>
// (the editor offers to install them); --install-missing installs them first.
//   aiversebuild --check-toolchain <target> [--json]      what is there / missing
//   aiversebuild --install-toolchain <target|id>          install into ~/.aiverse/toolchains
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>   // SetFileAttributesW: hide Builds/.temp
#elif defined(__APPLE__)
#include <sys/sysctl.h>   // hw.memsize: Android compile job limit
#else
#include <unistd.h>       // sysconf: Android compile job limit
#endif
#include "UiSpriteSheets.h"
#include "engine/data/JsonCompose.h"
#include "engine/net/lockstep/ProjectMultiplayer.h"
#include "Notices.h"
#include "BridgeNetwork.h"
#include "engine/platform/EngineDir.h"
#include "engine/core/ApiVersion.h"
#include "tools/migrate/ProjectMigrate.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <iostream>
#include <map>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "engine/data/Json.h"
#include "engine/data/AssetLicenses.h"
#include "engine/pack/FileCopy.h"
#include "engine/pack/Pack.h"
#include "engine/pack/PackWriter.h"
#include "engine/pack/ProtectedKey.h"
#include "engine/pack/Unpacker.h"
#include "tools/atlas/AtlasBuild.h"
#include "tools/audiopack/AudioPack.h"
#include "tools/aiversebuild/Branding.h"
#include "ShellPath.h"
#include "tools/aiversebuild/FileRules.h"
#include "tools/aiversebuild/TextureCompress.h"
#include "tools/aiversebuild/BuildSize.h"
#include "tools/aiversebuild/WebGraphics.h"
#include "tools/aiversebuild/Plugins.h"
#include "tools/aiversebuild/Toolchains.h"
#include "tools/aiversebuild/ToolchainUtil.h"
#include "tools/aiversebuild/SimModuleEvidence.h"
#include "tools/aiversebuild/WebExceptions.h"
#include "tools/aiversebuild/WebShaderWarmup.h"
#include "tools/models/ModelConvert.h"

#ifndef AIVERSE_SOURCE_DIR
#define AIVERSE_SOURCE_DIR "."
#endif

namespace fs = std::filesystem;
using aiverse::Json;

namespace {

// ------------------------------------------------------------------ utils
#if defined(_WIN32)
constexpr const char* kHost = "windows";
constexpr char kPathSep = ';';
#elif defined(__APPLE__)
constexpr const char* kHost = "macos";
constexpr char kPathSep = ':';
#else
constexpr const char* kHost = "linux";
constexpr char kPathSep = ':';
#endif

struct Options {
    fs::path project, engine, out;
    std::string target, config = "Release", team;
    std::string shaderWarmup; // --shader-warmup: overrides packaging.targets.web.shaderWarmup
    std::string bridgeOrigin,bridgeBuild,bridgeProject; // nonsecret opt-in Debug identity
    fs::path bridgeCa;      // --bridge-ca: local bridge CA (PEM) trusted by the Android Debug variant only
    bool markup = false;    // --markup: Debug + the bridge profile written by tools/agent_bridge/run_bridge.py
    // --markup-release or game.json "markup.release": MARKUP, LivePatch and the bridge client also in Release
    // (docs/markup.md "MARKUP in a Release build"). Never together with the protected build.
    bool markupRelease = false;
    // --ar or game.json "xr.ar": the phone's AR backend (iOS ARKit; Android ARCore needs ARCORE_SDK_DIR, see
    // docs/agents/xr.md); --ar-probe also logs AR tracking/planes/anchors to the device console (device check).
    bool ar = false, arProbe = false;
    fs::path bridgeHome;    // --bridge-home: the bridge home of run_bridge.py --home (else $AIVERSE_BRIDGE_HOME)
    bool generateOnly = false;
    bool estimate = false;    // --estimate: content packs and size-report.json only, no app build (editor Build window)
    bool checkEngineModules = false;
    bool pack = true;
    int packLevel = 0;        // 0 = by config: 19 for Release, 3 for Debug
    bool atlas = true;
    std::string profile;      // current target: selects the atlas page size
    Json gameJson;
    std::map<std::string, fs::path> packFiles; // atlas + audio + split settings key -> built pack (shared by targets with equal settings)
    std::string audio = "auto";                 // auto (by target) | off | audio profile name
    std::map<std::string, fs::path> staged;     // game folder with audio re-encoded, per audio profile
    // Split builds: command-line overrides of game.json "packaging" (-1 / empty = not given).
    int split = -1, fillBase = -1;
    std::string chunkSize, baseSize, totalSize;
    std::string plugins;      // --plugins a,b: native plugins instead of game.json "plugins" (tools/aiversebuild/Plugins.h)
    unsigned jobs = std::max(2u, std::thread::hardware_concurrency());
    bool jobsGiven = false;        // --jobs on the command line: used as is, also for Android and the MSVC compiler cap
    bool installMissing = false;   // --install-missing: install what the target needs, then build
    bool install = false;          // --install (Android: adb install -r + start; iOS with --team: devicectl install + start); with --markup it also pairs (no code to type)
    bool precompileMetal = false;  // --precompile-metal: macOS ships offline .metallib + pipeline archive
    bool portablePaths = false;    // --portable-paths (or AIVERSE_PORTABLE_PATHS=ON): no build-machine paths in binaries
    std::string numericMode;       // --numeric-mode deterministic|float; empty: game.json simulation.numericMode, else float
    bool protect = false;          // --protect: protected build (game.json "protection" also turns it on)
    // Protected build key, generated once per invocation (lazy, see protectedKey()): the plaintext
    // key seals the resource pack; the scrambled form is compiled into the game binary.
    bool keyReady = false;
    aiverse::pack::Key protectKey{};
    // Debug build of a project whose game.json turns protection on: built unprotected (protection is
    // Release-only), so development, MARKUP and LivePatch keep working.
    bool protectSkip = false;
    // Online ("server") key source: build secret compiled in (scrambled), build id and the grant nonce.
    aiverse::pack::Key buildSecret{};
    aiverse::pack::BuildId buildId{};
    aiverse::pack::GrantNonce grantNonce{};
    // Stage 5: the build's own layout for the key compiled into the binary (random share + byte order).
    aiverse::pack::KeyLayout keyLayout{};
    // Stage 6: per-build obfuscation seed (hidden literals / constants, code layout), < 2^63.
    uint64_t obfSeed = 0;
};

// Physical memory in GiB, 0 when unknown.
double physicalMemoryGiB() {
#if defined(_WIN32)
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof(m);
    return GlobalMemoryStatusEx(&m) ? double(m.ullTotalPhys) / (1024.0 * 1024 * 1024) : 0.0;
#elif defined(__APPLE__)
    uint64_t bytes = 0;
    size_t len = sizeof(bytes);
    return sysctlbyname("hw.memsize", &bytes, &len, nullptr, 0) == 0 ? double(bytes) / (1024.0 * 1024 * 1024) : 0.0;
#else
    const long pages = sysconf(_SC_PHYS_PAGES), page = sysconf(_SC_PAGE_SIZE);
    return pages > 0 && page > 0 ? double(pages) * double(page) / (1024.0 * 1024 * 1024) : 0.0;
#endif
}

// Parallel compile jobs for the Android NDK build. Gradle's CMake/ninja otherwise runs one job per
// core, and an engine translation unit can take several GB in clang: 32 jobs on a 32 GB machine run
// out of memory ("LLVM ERROR: out of memory"). Without --jobs: about 5 GB per job, at most one per core.
unsigned androidCompileJobs(const Options& o) {
    if (o.jobsGiven) return std::max(1u, o.jobs);
    const double gib = physicalMemoryGiB();
    if (gib <= 0) return o.jobs;
    return std::clamp(unsigned(gib / 5.0), 1u, o.jobs);
}

// Parallel cl.exe processes for the Visual Studio build (MultiToolTask CL_MPCount, a cap across the whole
// build with EnforceProcessCountAcrossBuilds). The default is one per core; a Debug engine build with 21 cl.exe
// peaked at 28.6 GB committed on a 32 GB machine. Without --jobs: about 2 GB of physical memory per cl.exe.
unsigned msvcCompileJobs(const Options& o) {
    if (o.jobsGiven) return std::max(1u, o.jobs);
    const double gib = physicalMemoryGiB();
    if (gib <= 0) return o.jobs;
    return std::clamp(unsigned(gib / 2.0), 1u, o.jobs);
}

// game.json "module": "scene": the project has no game module. It ships the minimal scene client
// (apps/client/SceneMain.cpp, CMake AIVERSE_SCENE_CLIENT) and only its own files, no engine/assets.
bool sceneClient(const Options& o) { return o.gameJson.getStr("module", "") == "scene"; }

// Spline roads anywhere in the project: a roads/ folder, rules "roadTypes", or a map "roadNetwork".
bool projectUsesRoads(const Options& o) {
    std::error_code ec;
    if (fs::is_directory(o.project / "roads", ec)) return true;
    try {
        const Json rules = aiverse::readComposedJson((o.project / o.gameJson.getStr("rules", "rules.json")).string(), aiverse::fileReader());
        if (!rules["roadTypes"].isNull()) return true;
    } catch (const std::exception&) { return true; }   // unreadable rules: keep everything
    for (auto it = fs::recursive_directory_iterator(o.project / "maps", ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->path().extension() != ".json") continue;
        try {
            const Json m = Json::parseFile(it->path().string());
            if (!m["roadNetwork"].isNull() || !m["rules"]["roadTypes"].isNull()) return true;
        } catch (const std::exception&) { return true; }
    }
    return false;
}

// True when any project data file (JSON, Lua, RML/RCSS, glTF) contains one of `needles`; with `native`, the
// project's native C++ sources count too. A project that cannot be scanned counts as using everything.
bool projectTextContains(const Options& o, std::initializer_list<const char*> needles, bool native = false) {
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(o.project, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (it->is_directory(ec)) {
            if (name == "Builds" || name == "Logs" || name == "logs" || name == "dist" || name == ".aiverse" ||
                name == "node_modules" || name == ".git" || (!native && name == "native") || name == "source")
                it.disable_recursion_pending();
            continue;
        }
        const std::string ext = it->path().extension().string();
        const bool code = native && (ext == ".cpp" || ext == ".h" || ext == ".hpp" || ext == ".cc" || ext == ".mm");
        if (!code && ext != ".json" && ext != ".lua" && ext != ".rml" && ext != ".rcss" && ext != ".gltf") continue;
        if (it->file_size(ec) > 64ull * 1024 * 1024) continue;
        std::ifstream in(it->path(), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        for (const char* n : needles) if (text.find(n) != std::string::npos) return true;
    }
    return !!ec;   // could not scan the project: keep everything
}

// engine/assets/materials holds only the checkerboard terrain the editor's empty project copies;
// the PBR libraries are catalog packages installed into the project (tools/pkg/aiverse_pkg.py add
// terrain-pbr / vegetation-pbr). The runtime never reads engine/materials. Ship it only to a
// project whose own data names an engine/materials/ path.
bool projectUsesEngineMaterials(const Options& o) { return projectTextContains(o, {"engine/materials/"}); }

// engine/assets/fx/physis: the fire, smoke and fireball flipbooks (1.6 MB of PNG) of the PHYSIS nature
// presentation (engine/world/PhysisNatureCues.h, PhysisTornadoCues.h). The game client runs it only for maps
// with a "physis" block (engine/physis/PhysisAutoInstall.cpp); generated maps and native project code are
// kept conservatively, and so is any project file that names the flipbooks or PHYSIS at all.
bool projectUsesPhysisFx(const Options& o) { return projectTextContains(o, {"physis", "\"generate\""}, true); }

struct Game {
    std::string name = "Game", id = "com.example.game", version = "0.1.0", orientation = "landscape";
    int build = 1;
    std::string exe;   // file-system friendly name
    std::string icon;  // relative to project
};

void step(const std::string& s) { std::cout << "\n==> " << s << std::endl; }
void info(const std::string& s) { std::cout << "    " << s << std::endl; }
[[noreturn]] void die(const std::string& s) { std::cout << "ОШИБКА: " << s << std::endl; std::exit(1); }

using aiverse::build::quote;
using aiverse::build::removeTree;

int run(const std::string& cmd) {
    std::cout << "    $ " << cmd << std::endl;
    std::cout.flush();
    int rc = std::system(aiverse::build::tc::sysCmd(cmd).c_str());
#if !defined(_WIN32)
    if (rc != -1 && WIFEXITED(rc)) rc = WEXITSTATUS(rc);
#endif
    return rc;
}
void mustRun(const std::string& cmd) { if (run(cmd) != 0) die("команда завершилась с ошибкой"); }

// Intermediates (CMake build trees, packs, staged audio, Gradle project, xcodebuild data) live in the
// hidden <out>/.temp so <out> (the project's Builds/) holds only finished builds. Inside an output that is
// already hidden (the editor's estimate in Builds/.temp/estimate) they go straight under it.
fs::path tempDir(const Options& o) {
    const std::string leaf = o.out.filename().string();
    if (o.out.parent_path().filename() == ".temp" || (!leaf.empty() && leaf[0] == '.')) return o.out / "work";
    return o.out / ".temp";
}

fs::path findTool(const std::string& name) {
    const char* path = std::getenv("PATH");
    if (!path) return {};
    std::stringstream ss(path);
    std::string dir;
    while (std::getline(ss, dir, kPathSep)) {
        for (const char* ext : {"", ".exe", ".bat", ".cmd"}) {
            fs::path p = fs::path(dir) / (name + ext);
            std::error_code ec;
            if (fs::exists(p, ec) && !fs::is_directory(p, ec)) return p;
        }
    }
    return {};
}

std::string readText(const fs::path& p) { std::ifstream f(p, std::ios::binary); std::stringstream ss; ss << f.rdbuf(); return ss.str(); }
void writeText(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f << s;
    if (!f) die("не удалось записать " + p.string());
}
std::string replaceAll(std::string s, const std::string& a, const std::string& b) {
    for (size_t pos = 0; (pos = s.find(a, pos)) != std::string::npos; pos += b.size()) s.replace(pos, a.size(), b);
    return s;
}
// fs::copy / copy_file(overwrite_existing) fail on MinGW when the destination exists (see FileCopy.h).
void copyDir(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    // a project's outputs live inside it (Builds/ holds `to` itself when staging the project): never copied
    const bool project = fs::exists(from / "game.json", ec);
    if (!project) {
        if (!aiverse::pack::copyTree(from, to, ec)) die("не удалось скопировать " + from.string() + " -> " + to.string() + ": " + ec.message());
        return;
    }
    fs::create_directories(to, ec);
    for (auto it = fs::directory_iterator(from, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (name == "Builds" || name == "dist" || name == "logs" || name == "Logs" || name == ".aiverse" || name == "asset-licenses.json") continue;
        if (it->path().extension() == ".aiverse" || it->path().extension() == ".rtsproj") continue;   // editor project file (current / legacy)
        std::error_code e2;
        const bool ok = it->is_directory(e2) ? aiverse::pack::copyTree(it->path(), to / name, e2) : aiverse::pack::copyFileReplace(it->path(), to / name, e2);
        if (!ok) die("не удалось скопировать " + it->path().string() + " -> " + (to / name).string() + ": " + e2.message());
    }
}
void copyFile(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    if (to.has_parent_path()) fs::create_directories(to.parent_path(), ec);   // e.g. Builds/android removed by the user
    if (!aiverse::pack::copyFileReplace(from, to, ec)) die("не удалось скопировать " + from.string() + " -> " + to.string() + ": " + ec.message());
}
std::string sanitize(const std::string& s) {
    std::string o;
    for (char c : s) o += (std::isalnum(static_cast<unsigned char>(c)) ? c : (c == ' ' || c == '-' || c == '_') ? '_' : '_');
    while (o.find("__") != std::string::npos) o = replaceAll(o, "__", "_");
    if (o.empty()) o = "Game";
    return o;
}

// ------------------------------------------------------------------ content pack
// "~/x", "${HOME}/x" and paths relative to the project.
fs::path expandPath(const std::string& p, const fs::path& base) {
    std::string s = p;
    for (size_t a; (a = s.find("${")) != std::string::npos;) {
        size_t b = s.find('}', a);
        if (b == std::string::npos) break;
        const char* v = std::getenv(s.substr(a + 2, b - a - 2).c_str());
        s.replace(a, b - a + 1, v ? v : "");
    }
    if (!s.empty() && s[0] == '~') if (const char* h = std::getenv("HOME")) s = h + s.substr(1);
    fs::path r(s);
    return r.is_relative() ? base / r : r;
}

// game.json "imports": third-party archives unpacked into the pack at build time, e.g.
//   {"source": "~/Games/war2/DATA/MAINDAT.WAR", "prefix": "imported/war2", "optional": true}
// Optional sources may be missing (CI, other machines); the build then goes without them.
void addImports(const Options& o, aiverse::pack::PackWriter& w, aiverse::pack::IgnoreRules& rules, std::vector<std::string>& notes) {
    Json m;
    try { m = Json::parseFile((o.project / "game.json").string()); } catch (const std::exception&) { return; }
    const Json& imports = m["imports"];
    if (imports.size() == 0) return;
    aiverse::pack::UnpackerRegistry reg;
    reg.addDefaultDirs(o.engine.string(), o.project.string());
    for (auto& e : reg.errors()) info("предупреждение: плагин пропущен: " + e);
    for (auto& im : imports.items()) {
        std::string src = im.getStr("source");
        if (src.empty()) die("game.json: imports: у элемента нет \"source\"");
        fs::path path = expandPath(src, o.project);
        std::error_code ec;
        if (!fs::exists(path, ec)) {
            if (im.getBool("optional")) { info("импорт пропущен (нет файла): " + path.string()); notes.push_back("пропущен импорт: " + src); continue; }
            die("game.json: imports: не найден " + path.string() + " (добавьте \"optional\": true, если его может не быть)");
        }
        // An archive kept inside the game folder must not also land in the pack as a raw file.
        fs::path rel = fs::relative(path, o.project, ec);
        if (!ec && !rel.empty() && rel.native()[0] != '.') rules.add(rel.generic_string());
        aiverse::pack::ImportOptions io;
        io.format = im.getStr("format");
        io.prefix = im.getStr("prefix");
        io.external = im.getBool("external");
        for (auto& g : im["include"].items()) io.include.push_back(g.str());
        aiverse::pack::ImportResult r;
        std::string err;
        if (!aiverse::pack::importArchive(reg, path.string(), io, w, &r, &err)) die("импорт " + src + ": " + err);
        info("импорт: " + src + " (" + r.format + ") -> " + (io.prefix.empty() ? "/" : io.prefix + "/") + ", файлов " + std::to_string(r.files) +
             (r.external ? ", внешний контент" : ""));
    }
}

aiverse::atlas::AtlasConfig atlasConfig(const Options& o) {
    try {
        aiverse::atlas::AtlasConfig c = aiverse::atlas::AtlasConfig::fromGame(o.gameJson, o.profile);
        if (!o.atlas) c.enabled = false;
        return c;
    } catch (const std::exception& e) {
        die(e.what());
    }
}

// Machine-readable build report (editor Build window): pack totals, heaviest entries, atlases.
Json packReportJson(const aiverse::pack::WriteStats& st, const aiverse::atlas::AtlasStats& as) {
    Json j = Json::object();
    j.set("rawBytes", Json::number(int64_t(st.rawBytes)));
    j.set("packBytes", Json::number(int64_t(st.packBytes)));
    j.set("entries", Json::number(int64_t(st.items.size())));
    j.set("duplicates", Json::number(int64_t(st.duplicates)));
    std::vector<const aiverse::pack::WriteStats::Item*> top;
    for (auto& it : st.items) top.push_back(&it);
    std::stable_sort(top.begin(), top.end(), [](auto* a, auto* b) { return a->storedSize > b->storedSize; });
    Json t = Json::array();
    for (size_t i = 0; i < top.size() && i < 15; ++i) {
        Json e = Json::object();
        e.set("path", Json::string(top[i]->path));
        e.set("rawBytes", Json::number(int64_t(top[i]->rawSize)));
        e.set("storedBytes", Json::number(int64_t(top[i]->storedSize)));
        t.push(std::move(e));
    }
    j.set("top", std::move(t));
    Json r = Json::object();
    r.set("pack", std::move(j));
    r.set("atlas", as.toJson());
    return r;
}

// ------------------------------------------------------------------ split builds
// game.json "packaging" (all optional, the user decides):
//   {"split": true, "chunkSize": "8MB", "baseSize": "40MB", "totalSize": "1GB", "fillBase": false,
//    "base": ["maps/intro.json"], "order": ["maps/scena00*", "sprites/*"],
//    "sources": ["https://cdn.example.com/mygame/{hash}/"],
//    "targets": {"web": {"split": true, "baseSize": "15MB"}, "windows": {"split": false}}}
// Per-target blocks override the common settings; command-line flags override both.
uint64_t parseSize(const Json& j, const std::string& where) {
    if (j.isNumber()) return uint64_t(std::max<int64_t>(0, j.integer()));
    std::string s = j.str();
    if (s.empty()) return 0;
    size_t i = 0;
    while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '.')) ++i;
    if (i == 0) die(where + ": размер \"" + s + "\" — ожидается число с KB/MB/GB");
    double v = std::atof(s.substr(0, i).c_str());
    std::string unit;
    for (char c : s.substr(i)) if (!std::isspace(static_cast<unsigned char>(c))) unit += char(std::toupper(static_cast<unsigned char>(c)));
    double mul = unit.empty() || unit == "B" ? 1 : unit == "K" || unit == "KB" ? 1024.0 : unit == "M" || unit == "MB" ? 1048576.0
               : unit == "G" || unit == "GB" ? 1073741824.0 : -1;
    if (mul < 0) die(where + ": неизвестная единица \"" + unit + "\" (B, KB, MB, GB)");
    return uint64_t(v * mul);
}

struct SplitConfig {
    bool enabled = false;
    aiverse::pack::SplitOptions opt;
    std::vector<std::string> sources;
    std::string key() const {
        if (!enabled) return "";
        std::string k = std::to_string(opt.chunkSize) + "/" + std::to_string(opt.baseSize) + "/" + std::to_string(opt.totalBudget) + "/" + (opt.fillBase ? "f" : "-");
        for (auto& g : opt.base) k += "|b:" + g;
        for (auto& g : opt.priority) k += "|o:" + g;
        char buf[24];
        std::snprintf(buf, sizeof buf, "split-%08llx", static_cast<unsigned long long>(aiverse::pack::hashBytes(k.data(), k.size()) & 0xffffffffu));
        return buf;
    }
};

SplitConfig splitConfig(const Options& o) {
    SplitConfig c;
    const Json& p = o.gameJson["packaging"];
    const Json& t = p["targets"][o.profile];
    auto pick = [&](const char* key) -> const Json& { return t.has(key) ? t[key] : p[key]; };
    c.enabled = pick("split").boolean(false);
    if (o.split >= 0) c.enabled = o.split == 1;
    if (!c.enabled) return c;
    if (pick("chunkSize").isNull() && o.chunkSize.empty()) c.opt.chunkSize = 8u << 20;
    else c.opt.chunkSize = o.chunkSize.empty() ? parseSize(pick("chunkSize"), "packaging.chunkSize") : parseSize(Json::string(o.chunkSize), "--chunk-size");
    c.opt.baseSize = o.baseSize.empty() ? parseSize(pick("baseSize"), "packaging.baseSize") : parseSize(Json::string(o.baseSize), "--base-size");
    c.opt.totalBudget = o.totalSize.empty() ? parseSize(pick("totalSize"), "packaging.totalSize") : parseSize(Json::string(o.totalSize), "--total-size");
    c.opt.fillBase = o.fillBase >= 0 ? o.fillBase == 1 : pick("fillBase").boolean(false);
    // What a game needs to start always ships: manifest, rules, languages, UI, engine assets,
    // sounds table, atlas manifest, the first map with its tileset and the icon.
    c.opt.base = {"game.json", "audio.json", "lang/*", "ui/*", "engine/*", "_atlas/*"};   // atlas pages hold the sprites
    c.opt.base.push_back(o.gameJson.getStr("rules", "rules.json"));
    if (std::string icon = o.gameJson.getStr("icon"); !icon.empty()) c.opt.base.push_back(icon);
    for (auto& f : aiverse::build::splashBaseFiles(o.gameJson)) c.opt.base.push_back(f);   // the loading screen draws before any download
    const Json& maps = o.gameJson["maps"];
    if (maps.size() > 0) {
        std::string first = maps[size_t(0)].getStr("file");
        c.opt.base.push_back(first);
        try {   // its tileset and atlas image
            Json m = Json::parseFile((o.project / first).string());
            if (std::string ts = m["tiles"].getStr("tileset"); !ts.empty()) {
                c.opt.base.push_back(ts);
                Json tj = Json::parseFile((o.project / ts).string());
                if (std::string at = tj.getStr("atlas"); !at.empty()) c.opt.base.push_back(at);
            }
        } catch (const std::exception&) {}
    }
    // Sprite sheets of all types: any unit may appear on screen at any time.
    try {
        Json rules = aiverse::readComposedJson((o.project / o.gameJson.getStr("rules", "rules.json")).string(), aiverse::fileReader());
        for (auto& [id, t] : rules["types"].members())
            if (std::string sheet = t["sprite"].getStr("sheet"); !sheet.empty()) c.opt.base.push_back(sheet);
    } catch (const std::exception&) {}
    for (auto& g : p["base"].items()) c.opt.base.push_back(g.str());
    for (auto& g : t["base"].items()) c.opt.base.push_back(g.str());
    // Download order: user's order first, then small data files, then the rest.
    for (auto& g : pick("order").items()) c.opt.priority.push_back(g.str());
    c.opt.priority.push_back("*.json");
    for (auto& s : pick("sources").items()) c.sources.push_back(s.str());
    return c;
}

// ------------------------------------------------------------------ audio
std::string audioProfile(const Options& o) {
    if (o.audio == "off") return "off";
    return o.audio == "auto" ? aiverse::audiopack::profileForTarget(o.profile) : o.audio;
}

// The game folder as it ships for the current target: a copy with sounds and music re-encoded
// for its audio profile (once per profile), or the project itself with --audio off.
fs::path gameContent(Options& o) {
    const std::string profile = audioProfile(o);
    if (profile == "off") return o.project;
    if (auto it = o.staged.find(profile); it != o.staged.end()) return it->second;
    step("Звук: сжатие для профиля " + profile);
    const fs::path dir = tempDir(o) / "audio" / profile;
    aiverse::audiopack::Report report;
    std::string err;
    if (!aiverse::audiopack::stageGame(o.project.string(), dir.string(), profile, report, &err)) die(err);
    std::stringstream ss(report.items.empty() ? std::string("без изменений\n") : report.text());
    for (std::string line; std::getline(ss, line);) info(line);
    writeText(tempDir(o) / "audio" / (profile + "-report.txt"), report.text());
    o.staged[profile] = dir;
    return dir;
}

// Builds <out>/.temp/pack[/<atlas key>][/audio-<profile>][/<split key>]/content.rpak (+ chunks/) from the
// game folder and engine assets, once per distinct atlas + audio + split setting (targets that agree
// share one pack).
// Per-file rules (packaging.files) of the current target, as a short key for the pack cache.
std::string fileRulesKey(const Options& o) {
    const Json& p = o.gameJson["packaging"];
    std::string k = p["files"].dump(-1) + "|" + p["targets"][o.profile]["files"].dump(-1);
    if (k == "null|null") return "";
    char buf[24];
    std::snprintf(buf, sizeof buf, "files-%08llx", static_cast<unsigned long long>(aiverse::pack::hashBytes(k.data(), k.size()) & 0xffffffffu));
    return buf;
}

fs::path packDir(const Options& o) {
    std::string key = atlasConfig(o).key(), audio = audioProfile(o), split = splitConfig(o).key();
    fs::path dir = key == "off" ? tempDir(o) / "pack" : tempDir(o) / "pack" / key;
    if (std::string fk = fileRulesKey(o); !fk.empty()) dir /= fk;
    if (!(audio == "desktop" || audio == "off")) dir /= "audio-" + audio;
    return split.empty() ? dir : dir / split;
}

bool protectionOn(const Options& o);
std::string keySourceOf(const Options& o);
const aiverse::pack::Key& protectedKey(Options& o);

fs::path contentPack(Options& o) {
    aiverse::atlas::AtlasConfig ac = atlasConfig(o);
    SplitConfig sc = splitConfig(o);
    const std::string audio = audioProfile(o), key = ac.key() + "|" + audio + "|" + sc.key() + "|" + fileRulesKey(o);
    if (auto it = o.packFiles.find(key); it != o.packFiles.end()) return it->second;
    const fs::path game = gameContent(o);
    step("Контент: сборка ресурс-пака" + (ac.key() == "off" ? std::string() : " (атласы: " + o.profile + ", страница до " + std::to_string(ac.pack.maxPage) + ")") +
         (audio == "off" ? std::string() : " (звук: " + audio + ")"));
    aiverse::pack::PackWriter w;
    aiverse::pack::IgnoreRules rules;
    rules.add("models/source/*"); // editor authoring source/history; games consume exported GLB
    rules.add("native/*"); // compiled game modules are source code, not runtime data (root only: "native/" would match any folder named native, e.g. models/native)
    rules.add("unpackers/"); // the game's own unpacker plugins are build tools, not content
    rules.add(aiverse::build::kWebGpuPackPath); // WGSL pack: web builds ship it next to index.html, fetched only on WebGPU (root only)
    rules.add("mods/*"); // player mods the author tests with (docs/mods.md): installed by players into their user data folder, never shipped
    for (const char* d : {"Builds/", "Logs/", "logs/", "dist/", ".aiverse/", ".aiverse/"}) rules.add(d);   // project outputs and editor state
    rules.add("asset-licenses.json");
    rules.add("*.aiverse");   // the editor's project file (double-click target), not game content
    rules.add("*.rtsproj");   // its name before the AIVERSE rename
    std::vector<std::string> notes;
    addImports(o, w, rules, notes);
    // Game folders produced by importers (tools/importers) carry converted third-party data.
    try {
        if (Json::parseFile((o.project / "game.json").string()).getBool("external")) w.markExternal();
    } catch (const std::exception&) {}
    std::string err;
    // Engine assets only some games need: the road paint atlas (RoadView draws a generated one without it).
    aiverse::pack::IgnoreRules engineRules;
    if (!projectUsesRoads(o)) engineRules.add("roads/markings.png");
    if (!projectUsesEngineMaterials(o)) {
        engineRules.add("materials/");
        info("engine/materials не нужен проекту (материалы копируются в проект): не входит в пак");
    }
    if (!projectUsesPhysisFx(o)) {
        engineRules.add("fx/physis/");
        info("engine/fx/physis (огонь и дым PHYSIS) не нужен проекту — в данных нет блока physis: не входит в пак");
    }
    if (w.addDirectory(game.string(), "", rules, &err) < 0 ||
        (!sceneClient(o) && w.addDirectory((o.engine / "engine" / "assets").string(), "engine", engineRules, &err) < 0))
        die(err);
    // models in formats the runtime doesn't read (.blend, .lwo, .x, ...) ship as glTF sidecars
    // (tools/models/ModelConvert.h); their sources stay out of the pack
    {
        aiverse::models::ConvertReport mr;
        if (!aiverse::models::applyModelConversion(w, mr, &err)) die(err);
        for (auto& it : mr.items) info(std::string(it.ok ? "модель " : "предупреждение: модель ") + it.path + ": " + it.result);
        for (auto& m : mr.warnings) info("предупреждение: " + m);
    }
    // per-file settings from the Build window (exclude, zstd level, image size) before atlases
    std::string ruleErr;
    std::vector<aiverse::build::FileRule> fileRules = aiverse::build::readFileRules(o.gameJson, o.profile, &ruleErr);
    if (!ruleErr.empty()) die(ruleErr);
    aiverse::build::FileRulesReport fr;
    std::vector<std::pair<std::string, int>> levelRules;
    std::vector<std::string> fixedImages;   // frames addressed in pixels: sprite sheets, tile atlases
    try {
        Json rules = aiverse::readComposedJson((o.project / o.gameJson.getStr("rules", "rules.json")).string(), aiverse::fileReader());
        for (auto& [id, t] : rules["types"].members())
            if (std::string sheet = t["sprite"].getStr("sheet"); !sheet.empty()) fixedImages.push_back(sheet);
        std::error_code e3;
        for (auto it = fs::directory_iterator(o.project / "tilesets", e3); !e3 && it != fs::directory_iterator(); it.increment(e3))
            if (std::string at = Json::parseFile(it->path().string()).getStr("atlas"); !at.empty()) fixedImages.push_back(at);
    } catch (const std::exception&) {}
    for (const auto& path : w.paths()) {
        if (fs::path(path).extension() != ".rcss") continue;
        std::string css;
        if (!w.readInput(path, css)) continue;
        for (const auto& image : aiverse::build::uiSpriteSheetImages(css, path)) {
            fixedImages.push_back(image);
            // Engine styles can resolve a game override via the UI file interface.
            if (image.rfind("engine/ui/", 0) == 0) fixedImages.push_back("ui/" + image.substr(10));
        }
    }
    aiverse::build::TextureCompressContext tcx;   // ASTC for "compress" rules (mobile targets)
    tcx.encoder = aiverse::build::findAstcenc();
    tcx.cacheDir = (tempDir(o) / "astc-cache").string();
    tcx.tmpDir = (tempDir(o) / "astc-tmp").string();
    if (!aiverse::build::applyFileRules(w, fileRules, levelRules, fr, &err, fixedImages, &tcx)) die(err);
    for (auto& m : fr.warnings) info("предупреждение: " + m);
    for (auto& it : fr.items) info("файл " + it.path + ": " + it.what + (it.after ? " (" + aiverse::pack::formatBytes(it.before) + " → " + aiverse::pack::formatBytes(it.after) + ")" : ""));
    aiverse::atlas::AtlasStats as;
    if (!aiverse::atlas::applyAtlas(w, ac, as, &err)) die(err);
    for (const auto& path : fixedImages) as.resizeFixes.erase(path);
    for (auto& m : as.warnings) info("предупреждение: " + m);
    aiverse::pack::WriteOptions wo;
    wo.level = o.packLevel ? o.packLevel : (o.config == "Debug" ? 3 : 19);
    wo.threads = o.jobs;
    wo.levelRules = levelRules;
    if (protectionOn(o)) { wo.encrypt = true; wo.key = protectedKey(o); info("защищённая сборка: ресурсы шифруются (keySource: " + keySourceOf(o) + ")"); }
    aiverse::pack::WriteStats st;
    fs::path dir = packDir(o), out = dir / "content.rpak";
    aiverse::pack::SplitResult sr;
    std::error_code ec;
    fs::remove_all(dir / "chunks", ec);
    if (sc.enabled) {
        if (!w.writeSplitFiles(out.string(), (dir / "chunks").string(), wo, sc.opt, &st, &sr, &err)) die(err);
    } else if (!w.write(out.string(), wo, &st, &err)) {
        die(err);
    }
    aiverse::atlas::finishStats(as, st);
    for (auto& m : st.warnings) info("предупреждение: " + m);
    std::string report = aiverse::pack::sizeReport(st, 15) + as.report();
    if (sc.enabled) {
        report += "разбиение: в сборке " + aiverse::pack::formatBytes(sr.baseBytes) + ", докачка " + std::to_string(sr.chunks.size()) +
                  " част. (до " + aiverse::pack::formatBytes(sc.opt.chunkSize) + "), всего " + aiverse::pack::formatBytes(sr.totalBytes) + "\n";
        for (auto& c : sr.chunks) report += "  " + c.file + "  " + aiverse::pack::formatBytes(c.size) + ", файлов " + std::to_string(c.files) + "\n";
        if (sr.chunks.empty()) report += "  всё поместилось в сборку — докачивать нечего\n";
        else if (sc.sources.empty())
            report += "ВНИМАНИЕ: в game.json нет packaging.sources — игре неоткуда скачивать части (если игра не задаёт источник сама)\n";
        else {
            report += "выложите папку chunks/ по адресу:";
            for (auto& s : sc.sources) report += " " + s;
            report += "  ({hash} = " + [&] { char b[17]; std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(st.contentHash)); return std::string(b); }() + ")\n";
        }
    }
    for (auto& n : notes) report += n + "\n";
    if (w.external())
        report += "ВНИМАНИЕ: сборка содержит внешний контент (импорт из сторонних архивов) — только для личного использования, не распространять.\n";
    std::stringstream ss(report);
    for (std::string line; std::getline(ss, line);) info(line);
    writeText(dir / "size-report.txt", report);
    {
        Json rep = packReportJson(st, as);
        {   // every entry (the editor's Build window lists and sorts them) + what the file rules did
            Json files = Json::array();
            for (auto& it : st.items) {
                Json e = Json::object();
                e.set("path", Json::string(it.path));
                e.set("rawBytes", Json::number(int64_t(it.rawSize)));
                e.set("storedBytes", Json::number(int64_t(it.storedSize)));
                e.set("codec", Json::string(it.codec == aiverse::pack::Codec::Zstd ? "zstd" : "store"));
                if (it.duplicate) e.set("duplicate", Json::fromBool(true));
                files.push(std::move(e));
            }
            rep.set("files", std::move(files));
            Json rules = Json::array();
            for (auto& it : fr.items) {
                Json e = Json::object();
                e.set("path", Json::string(it.path)); e.set("what", Json::string(it.what));
                e.set("before", Json::number(int64_t(it.before))); e.set("after", Json::number(int64_t(it.after)));
                rules.push(std::move(e));
            }
            rep.set("fileRules", std::move(rules));
            rep.set("target", Json::string(o.profile));
            rep.set("level", Json::number(int64_t(wo.level)));
        }
        if (sc.enabled) {
            Json s = Json::object();
            s.set("baseBytes", Json::number(int64_t(sr.baseBytes)));
            s.set("totalBytes", Json::number(int64_t(sr.totalBytes)));
            s.set("chunkSize", Json::number(int64_t(sc.opt.chunkSize)));
            Json arr = Json::array();
            for (auto& c : sr.chunks) {
                Json e = Json::object();
                e.set("file", Json::string(c.file));
                e.set("bytes", Json::number(int64_t(c.size)));
                e.set("files", Json::number(int64_t(c.files)));
                e.set("sha256", Json::string(c.sha256));
                arr.push(std::move(e));
            }
            s.set("chunks", std::move(arr));
            Json src = Json::array();
            for (auto& u : sc.sources) src.push(Json::string(u));
            s.set("sources", std::move(src));
            rep.set("split", std::move(s));
        }
        writeText(dir / "size-report.json", rep.dump(2) + "\n");
    }
    o.packFiles[key] = out;
    return out;
}

// Places the content next to a packaged game: content.rpak, or the loose folders with --no-pack.
void placeContent(Options& o, const fs::path& contentDir) {
    if (o.pack) {
        fs::create_directories(contentDir);
        copyFile(contentPack(o), contentDir / "content.rpak");
    } else {
        copyDir(gameContent(o), contentDir);
        std::error_code ec;
        fs::remove(contentDir / aiverse::build::kWebGpuPackPath, ec);   // as in the pack
        if (!sceneClient(o)) {
            copyDir(o.engine / "engine" / "assets", contentDir / "engine");
            if (!projectUsesEngineMaterials(o)) fs::remove_all(contentDir / "engine" / "materials", ec);   // as in the pack
            if (!projectUsesPhysisFx(o)) fs::remove_all(contentDir / "engine" / "fx" / "physis", ec);              // as in the pack
        }
    }
}

// Size of a built artifact (file or folder), for the report at the end of each target.
uint64_t treeSize(const fs::path& p) {
    std::error_code ec;
    if (fs::is_regular_file(p, ec)) return fs::file_size(p, ec);
    uint64_t n = 0;
    for (auto it = fs::recursive_directory_iterator(p, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->is_regular_file(ec)) n += it->file_size(ec);
    return n;
}
bool releaseSizeOn(const Options& o);   // shipped build size, defined with the CMake variables below
void reportSize(const Options& o, const std::string& target, const fs::path& artifact) {
    std::error_code ec;
    if (!fs::exists(artifact, ec)) return;
    std::string line = target + ": " + artifact.filename().string() + " — " + aiverse::pack::formatBytes(treeSize(artifact));
    info("размер: " + line);
    // Split build: the chunks to upload go next to the artifact, not inside it.
    if (o.pack && fs::is_directory(packDir(o) / "chunks", ec)) {
        fs::remove_all(o.out / target / "chunks", ec);
        copyDir(packDir(o) / "chunks", o.out / target / "chunks");
        line += ", докачка: " + aiverse::pack::formatBytes(treeSize(o.out / target / "chunks")) + " в " + (o.out / target / "chunks").string();
        info("части для докачки: " + (o.out / target / "chunks").string());
    }
    std::string report = line + "\n";
    if (!releaseSizeOn(o) && o.config == "Release") report += "оптимизация размера выключена (packaging.optimizeSize: false)\n";
    if (o.pack && fs::exists(packDir(o) / "size-report.txt", ec)) report += "\nконтент (content.rpak):\n" + readText(packDir(o) / "size-report.txt");
    if (const std::string p = audioProfile(o); p != "off" && fs::exists(tempDir(o) / "audio" / (p + "-report.txt"), ec))
        report += "\nзвук (профиль " + p + "):\n" + readText(tempDir(o) / "audio" / (p + "-report.txt"));
    writeText(o.out / target / "size-report.txt", report);
    Json j = Json::object();
    j.set("target", Json::string(target));
    j.set("artifact", Json::string(artifact.filename().string()));
    j.set("artifactBytes", Json::number(int64_t(treeSize(artifact))));
    if (o.pack && fs::exists(packDir(o) / "size-report.json", ec)) {
        try {
            Json c = Json::parse(readText(packDir(o) / "size-report.json"));
            j.set("pack", c["pack"]);
            j.set("atlas", c["atlas"]);
            if (c.has("split")) j.set("split", c["split"]);
        } catch (const std::exception&) {}
    }
    writeText(o.out / target / "size-report.json", j.dump(2) + "\n");
}

std::string byteList(const uint8_t* data, size_t size);
// The content pack of the target, plus (protected build, Stage 5) AIVERSE_PROTECT_CONTENT: the pack's TOC digest,
// so the binary accepts only its own pack. Empty clears a cached value on reconfigure.
std::string packVar(Options& o) {
    if (!o.pack) return " -DAIVERSE_CONTENT_PACK= -DAIVERSE_PROTECT_CONTENT=";
    const fs::path pack = contentPack(o);
    std::string out = " -DAIVERSE_CONTENT_PACK=" + quote(pack), digest;
    if (protectionOn(o) && o.keyReady) {
        std::string err;
        auto p = aiverse::pack::Pack::openFile(pack.string(), &o.protectKey, &err);   // the TOC is sealed too
        if (!p) die("защищённая сборка: не открыть ресурс-пак для привязки: " + err);
        if (!p->encrypted()) die("защищённая сборка: ресурс-пак не зашифрован");
        digest = byteList(p->tocDigest().data(), p->tocDigest().size());
    }
    return out + " -DAIVERSE_PROTECT_CONTENT=" + digest;
}

// Protected build (docs/protected-build.md). On when --protect or game.json "protection.encryptAssets".
bool protectionOn(const Options& o) {
    if (o.protectSkip) return false;
    return o.protect || o.gameJson["protection"].getBool("encryptAssets", false);
}
// Symbol stripping (Stage 3) follows protection unless game.json "protection.stripSymbols" is false.
bool stripOn(const Options& o) {
    return protectionOn(o) && o.gameJson["protection"].getBool("stripSymbols", true);
}
// Offline "derived" key source for now; "server" (online activation) is a later stage.
std::string keySourceOf(const Options& o) {
    std::string ks = o.gameJson["protection"].getStr("keySource", "derived");
    return ks.empty() ? "derived" : ks;
}
// The build's resource key, generated once from OS entropy and reused for the pack seal and the
// scrambled copy compiled into the binary.
const aiverse::pack::Key& protectedKey(Options& o) {
    if (!o.keyReady) { o.protectKey = aiverse::pack::randomKey(); o.keyReady = true; }
    return o.protectKey;
}
bool serverKeyOn(const Options& o) { return protectionOn(o) && keySourceOf(o) == "server"; }
std::string keyServerOf(const Options& o) { return o.gameJson["protection"].getStr("keyServer", ""); }
bool validKeyServer(const std::string& url) { return aiverse::pack::validKeyServerUrl(url); }
std::string byteList(const uint8_t* data, size_t size) {
    std::string bytes;
    for (size_t i = 0; i < size; ++i) { char b[8]; std::snprintf(b, sizeof b, "%s0x%02x", i ? "," : "", data[i]); bytes += b; }
    return bytes;
}
// Native-build variables of the protected build (empty / OFF clears a cached value, so a cached CMake
// tree returns to an ordinary build on reconfigure):
//   AIVERSE_PROTECT_STRIP        hidden symbol visibility + symbol-table strip (Stage 3)
//   AIVERSE_PROTECTED_KEY        scrambled resource key ("derived") or scrambled build secret ("server")
//   AIVERSE_PROTECT_SERVER_URL / _BUILD_ID / _KCV / _CACHE   online key source (Stage 4)
//   AIVERSE_PROTECT_SHARE / _PERM   the build's own key layout (Stage 5): KEY is wrapped with it
//   AIVERSE_PROTECT_ANTIDEBUG      refuse to unlock the content under a debugger (game.json protection.antiDebug)
//   AIVERSE_PROTECT_OBF_SEED       per-build obfuscation seed (game.json protection.obfuscateCode, default on)
// AIVERSE_PROTECT_CONTENT (the pack's TOC digest) comes with packVar, since it is per target.
// The key material is generated eagerly in main() before any configure, so this reads it const.
std::string protectVar(const Options& o) {
    std::string out = std::string(" -DAIVERSE_PROTECT_STRIP=") + (stripOn(o) ? "ON" : "OFF");
    std::string key, url, build, kcv, cache, share, perm, antiDebug;
    if (protectionOn(o) && o.keyReady) {
        share = byteList(o.keyLayout.share.data(), o.keyLayout.share.size());
        perm = byteList(o.keyLayout.perm.data(), o.keyLayout.perm.size());
        antiDebug = o.gameJson["protection"].getBool("antiDebug", false) ? "1" : "0";
        if (serverKeyOn(o)) {
            const aiverse::pack::Key s = aiverse::pack::wrapBuildKey(o.buildSecret, o.keyLayout);
            key = byteList(s.data(), s.size());
            std::string u = keyServerOf(o);
            aiverse::pack::maskWithLayout(reinterpret_cast<uint8_t*>(u.data()), u.size(), o.keyLayout);   // not in `strings`
            url = byteList(reinterpret_cast<const uint8_t*>(u.data()), u.size());
            build = byteList(o.buildId.data(), o.buildId.size());
            const aiverse::pack::KeyCheck c = aiverse::pack::keyCheck(o.protectKey);
            kcv = byteList(c.data(), c.size());
            cache = o.gameJson["protection"].getBool("offlineAfterActivation", true) ? "1" : "0";
        } else {
            const aiverse::pack::Key s = aiverse::pack::wrapBuildKey(o.protectKey, o.keyLayout);
            key = byteList(s.data(), s.size());
        }
    }
    out += " -DAIVERSE_PROTECTED_KEY=" + key + " -DAIVERSE_PROTECT_SERVER_URL=" + url + " -DAIVERSE_PROTECT_BUILD_ID=" + build +
           " -DAIVERSE_PROTECT_KCV=" + kcv + " -DAIVERSE_PROTECT_CACHE=" + cache + " -DAIVERSE_PROTECT_SHARE=" + share +
           " -DAIVERSE_PROTECT_PERM=" + perm + " -DAIVERSE_PROTECT_ANTIDEBUG=" + antiDebug;
    std::string seed;
    if (protectionOn(o) && o.keyReady && o.gameJson["protection"].getBool("obfuscateCode", true)) {
        char b[24];
        std::snprintf(b, sizeof b, "0x%016llx", static_cast<unsigned long long>(o.obfSeed));
        seed = b;
    }
    out += " -DAIVERSE_PROTECT_OBF_SEED=" + seed;
    return out;
}
// Online key: the grant for the developer's key server, written next to the builds — never inside a
// target folder, so it is not uploaded with the game. Holds the wrapped key, not the key itself.
void writeKeyServerGrant(const Game& g, const Options& o);

struct AutoModuleEvidence {
    bool fx = false, fbx = false, legacyModels = false, obj = false, blp = false;
};

bool hasGlbSidecar(const fs::path& source) {
    const fs::path sidecar = source.string() + ".glb";
    std::error_code ec;
    const uintmax_t size = fs::file_size(sidecar, ec);
    if (ec || size < 20 || size > UINT32_MAX) return false;
    std::ifstream in(sidecar, std::ios::binary);
    unsigned char header[12]{};
    if (!in.read(reinterpret_cast<char*>(header), sizeof header)) return false;
    auto word = [&](int offset) { return uint32_t(header[offset]) | (uint32_t(header[offset + 1]) << 8) |
                                     (uint32_t(header[offset + 2]) << 16) | (uint32_t(header[offset + 3]) << 24); };
    return word(0) == 0x46546c67 && word(4) == 2 && word(8) == size;
}

bool hasFxKey(const Json& value) {
    if (value.isArray()) {
        for (const auto& item : value.items()) if (hasFxKey(item)) return true;
    } else if (value.isObject()) {
        for (const auto& [key, item] : value.members()) {
            if (key == "fx" && !item.isNull() && (item.isString() || item.size() != 0)) return true;
            if (hasFxKey(item)) return true;
        }
    }
    return false;
}

AutoModuleEvidence detectAutoModules(const Options& o) {
    AutoModuleEvidence found;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(o.project, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        const auto& path = it->path();
        if (it->is_directory(ec)) {
            const std::string name = path.filename().string();
            if (name == "Builds" || name == "logs" || name == "node_modules" || name == ".git" || name == ".aiverse")
                it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        std::string ext = path.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        const bool legacy = ext == ".bsp" || ext == ".vox" || ext == ".vxl" || ext == ".ply" || ext == ".stl" ||
                            ext == ".3ds" || ext == ".dae" || ext == ".mdx" || ext == ".mdl" ||
                            ext == ".3do" || ext == ".w3d";
        if ((ext == ".fbx" || ext == ".obj" || legacy) && !hasGlbSidecar(path)) {
            if (ext == ".fbx") found.fbx = true;
            else if (ext == ".obj") found.obj = true;
            else found.legacyModels = true;
        }
        if (ext == ".blp") found.blp = true;
        if (ext == ".json") {
            try { if (hasFxKey(Json::parseFile(path.string()))) found.fx = true; }
            catch (const std::exception&) {} // unrelated or generated JSON need not be valid game data
        }
    }
    if (fs::exists(o.project / "fx" / "fx.json") || fs::exists(o.project / "fx" / "gpu" / "routes.json") ||
        fs::exists(o.project / "fx" / "graphs")) found.fx = true;
    return found;
}

// Optional simulation and presentation systems (CMake aiverse_game_module): each runs only when its rules
// or map block is present, so its use is decided by the composed rules, per-map "rules" overrides and map blocks.
struct SimModule {
    const char* name;      // packaging.engineModules name
    const char* var;       // CMake option
    bool (*inRules)(const Json& rules);
    bool (*inMap)(const Json& map);
};
bool objectBlock(const Json& r, const char* key) { return r[key].isObject() && r[key].getBool("enabled", true); }
const SimModule kSimModules[] = {
    {"traffic", "AIVERSE_GAME_WITH_TRAFFIC", [](const Json& r) { return objectBlock(r, "traffic"); }, nullptr},
    {"encounters", "AIVERSE_GAME_WITH_ENCOUNTERS", [](const Json& r) { return r["encounters"].isObject(); }, nullptr},
    {"commerce", "AIVERSE_GAME_WITH_COMMERCE", [](const Json& r) { return r["commerce"].isObject(); }, nullptr},
    {"careers", "AIVERSE_GAME_WITH_CAREERS", [](const Json& r) { return r["careers"].isObject(); }, nullptr},
    {"arsenal", "AIVERSE_GAME_WITH_ARSENAL", [](const Json& r) { return r["arsenal"].isObject(); }, nullptr},
    {"progression", "AIVERSE_GAME_WITH_PROGRESSION", aiverse::build::progressionModuleUsed, nullptr},
    {"direct-control", "AIVERSE_GAME_WITH_DIRECT_CONTROL", aiverse::build::directControlModuleUsed, nullptr},
    {"raid", "AIVERSE_GAME_WITH_RAID", aiverse::build::raidModuleUsed, aiverse::build::raidMapModuleUsed},
    {"driving", "AIVERSE_GAME_WITH_DRIVING", aiverse::build::drivingModuleUsed, aiverse::build::drivingMapModuleUsed},
    {"user-scripts", "AIVERSE_GAME_WITH_USER_SCRIPTS", aiverse::game::userScriptsModuleUsed, aiverse::game::userScriptsModuleUsed},
    {"computer-player", "AIVERSE_GAME_WITH_COMPUTER_PLAYER", nullptr, aiverse::build::builtinComputerModuleUsed},
    {"actor-systems", "AIVERSE_GAME_WITH_ACTOR_SYSTEMS", nullptr, aiverse::build::actorSystemsModuleUsed},
    {"voxel-systems", "AIVERSE_GAME_WITH_VOXEL_SYSTEMS", aiverse::build::voxelSystemsModuleUsed, nullptr},
    {"mapgen", "AIVERSE_GAME_WITH_MAPGEN", nullptr, [](const Json& m) {
        if (m["generate"].isObject()) return true;
        for (const auto& b : m["world"]["bodies"].items()) if (b["generate"].isObject()) return true;
        return false;
    }},
    {"roads", "AIVERSE_GAME_WITH_ROADS", nullptr, aiverse::build::roadsMapModuleUsed},
    {"2d-view", "AIVERSE_GAME_WITH_2D_VIEW", aiverse::build::view2DModuleUsed, aiverse::build::view2DMapModuleUsed},
};
constexpr size_t kSimModuleCount = sizeof(kSimModules) / sizeof(kSimModules[0]);

// Which optional simulation systems the project's data needs: the composed rules, every map JSON under
// maps/ and the maps game.json lists (their "rules" overrides and map-level blocks). Unreadable files
// are skipped: they fail later with their own error.
std::array<bool, kSimModuleCount> simModulesUsed(const Options& o) {
    std::array<bool, kSimModuleCount> used{};
    auto keep = [&](const char* name) {
        for(size_t i=0;i<kSimModuleCount;++i)
            if(std::string(kSimModules[i].name)==name)used[i]=true;
    };
    // Incomplete data and native code cannot prove newly gated hosts or
    // policies unused. Never prune those modules on missing evidence.
    auto keepUnknown = [&] {
        keep("computer-player");keep("actor-systems");
        keep("voxel-systems");keep("progression");keep("direct-control");keep("user-scripts");keep("raid");keep("driving");
        keep("roads");keep("2d-view");
    };
    auto checkRules = [&](const Json& r) {
        if(!r.isObject()){keepUnknown();return;}
        for (size_t i = 0; i < kSimModuleCount; ++i) if (kSimModules[i].inRules && kSimModules[i].inRules(r)) used[i] = true;
    };
    try {
        checkRules(aiverse::readComposedJson((o.project / o.gameJson.getStr("rules", "rules.json")).string(), aiverse::fileReader()));
    } catch (const std::exception&) {keepUnknown();}
    std::vector<fs::path> maps;
    for (const auto& m : o.gameJson["maps"].items()) if (!m.getStr("file").empty()) maps.push_back(o.project / m.getStr("file"));
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(o.project / "maps", ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->is_regular_file(ec) && it->path().extension() == ".json") maps.push_back(it->path());
    if(maps.empty()|| (ec&&fs::exists(o.project / "maps")))keepUnknown();
    if(o.gameJson.getStr("module")=="actor")keep("actor-systems");
    if(o.gameJson.getStr("module")=="voxel")keep("voxel-systems");
    if(fs::exists(o.project / "native" / "CMakeLists.txt"))keepUnknown();
    if(aiverse::game::userScriptsModuleUsed(o.gameJson)||fs::exists(o.project / "scripts"))keep("user-scripts");
    for (const auto& path : maps) {
        try {
            const Json m = Json::parseFile(path.string());
            if(!m.isObject())keepUnknown();
            if (m["rules"].isObject()) checkRules(m["rules"]);
            else if (!m["rules"].isNull()) keepUnknown();
            for (size_t i = 0; i < kSimModuleCount; ++i) if (kSimModules[i].inMap && kSimModules[i].inMap(m)) used[i] = true;
        } catch (const std::exception&) {keepUnknown();}
    }
    return used;
}

// game.json "voice": true or {"enabled": true, ...} (same reading as Plugins.cpp and the client).
static bool voiceEnabled(const Json& game) {
    const Json& v = game["voice"];
    return v.isObject() ? v["enabled"].boolean(true) : v.boolean(false);
}

// Explicit optional engine modules for packaged clients. Without a declaration
// preserve the historical CMake defaults; an empty array selects none.
static std::string engineModuleSelection(const Options& o);
// Simulation numeric mode of the whole build (docs/numeric-mode.md) plus the module selection. Always explicit, so a
// reused CMake cache follows the project: --numeric-mode, else game.json simulation.numericMode, else float.
std::string engineModuleVars(const Options& o) {
    const bool meshPhysics=!sceneClient(o)&&projectTextContains(o,{"\"box3dMesh\""});
    return " -DAIVERSE_NUMERIC_MODE=" + (o.numericMode.empty() ? std::string("float") : o.numericMode) +
           engineModuleSelection(o) + (meshPhysics?" -DAIVERSE_ENABLE_PHYSICS=ON":" -DAIVERSE_ENABLE_PHYSICS=OFF");
}

static std::string engineModuleSelection(const Options& o) {
    if (sceneClient(o)) {   // no game module: nothing optional can be used
        info("модули движка: клиент сцены (без игрового модуля)");
        std::string flags = " -DAIVERSE_SCENE_CLIENT=ON -DAIVERSE_BUILD_STRATA=OFF -DAIVERSE_RUNTIME_AUTOLOD=OFF -DAIVERSE_VULKAN=OFF"
               " -DAIVERSE_CLIENT_WITH_SPINE=OFF -DAIVERSE_CLIENT_WITH_GAMEPAD=OFF -DAIVERSE_CLIENT_WITH_FX=OFF -DAIVERSE_FBX=OFF"
               " -DAIVERSE_LEGACY_MODELS=OFF -DAIVERSE_OBJ=OFF -DAIVERSE_BLP=OFF -DAIVERSE_CLIENT_WITH_CITY=OFF -DAIVERSE_CLIENT_WITH_VOICE=OFF";
        for (const auto& m : kSimModules) flags += std::string(" -D") + m.var + "=OFF";
        return flags;
    }
    const Json& packaging = o.gameJson["packaging"];
    const Json& perTarget = packaging["targets"][o.profile];
    const Json& modules = perTarget.has("engineModules") ? perTarget["engineModules"] : packaging["engineModules"];
    // A build folder reused after "module" changed must not keep the scene client.
    // Since 4.1.0 (user decision 2026-12-12, docs/build-size.md) a project without packaging.engineModules is
    // built as ["auto"]: only the optional modules its data needs. ["all"] keeps the earlier default, every
    // optional module the CMake defaults link.
    const bool everyModule = modules.isArray() && modules.size() == 1 && modules[size_t(0)].isString() && modules[size_t(0)].str() == "all";
    if (everyModule) {
        info("модули движка: все (packaging.engineModules: [\"all\"])");
        // A reused CMake cache must not retain an explicit previous module selection.
        std::string flags = " -DAIVERSE_SCENE_CLIENT=OFF";
        for (const auto& m : kSimModules) flags += std::string(" -D") + m.var + "=ON";
        return flags;
    }
    static const Json kAutoModules = Json::parse("[\"auto\"]");
    if (modules.isNull()) info("модули движка: автоотбор (в game.json нет packaging.engineModules; [\"all\"] собирает все)");
    const Json& list = modules.isNull() ? kAutoModules : modules;
    if (!list.isArray()) die("packaging.engineModules: ожидается массив имён модулей");
    bool strata = false, autolod = false, vulkan = false, spine = false, gamepad = false, fx = false, fbx = false, legacyModels = false, obj = false, blp = false, city = false;
    std::array<bool, kSimModuleCount> sim{};
    bool automatic = false;
    for (const auto& item : list.items()) {
        if (!item.isString()) die("packaging.engineModules: каждое имя должно быть строкой");
        const std::string name = item.str();
        if (name == "auto") automatic = true;
        else if (name == "all") die("packaging.engineModules: \"all\" пишется один, без других имён");
        else if (name == "strata") strata = true;
        else if (name == "runtime-autolod") autolod = true;
        else if (name == "vulkan") vulkan = true;
        else if (name == "spine") spine = true;
        else if (name == "gamepad") gamepad = true;
        else if (name == "fx") fx = true;
        else if (name == "fbx") fbx = true;
        else if (name == "legacy-models") legacyModels = true;
        else if (name == "obj") obj = true;
        else if (name == "blp") blp = true;
        else if (name == "city-client") city = true;
        else {
            size_t i = 0;
            while (i < kSimModuleCount && name != kSimModules[i].name) ++i;
            if (i == kSimModuleCount) die("packaging.engineModules: неизвестный модуль " + name);
            sim[i] = true;
        }
    }
    if (automatic) {
        const AutoModuleEvidence found = detectAutoModules(o);
        spine |= o.gameJson["spine"].size() != 0;
        gamepad |= o.gameJson["gamepad"].size() != 0;
        fx |= found.fx;
        fbx |= found.fbx;
        legacyModels |= found.legacyModels;
        obj |= found.obj;
        blp |= found.blp;
        vulkan |= aiverse::build::projectRequestsVulkan(o.gameJson, o.profile);   // game.json "graphics"
    }
    if (!vulkan && aiverse::build::projectRequestsVulkan(o.gameJson, o.profile))
        info("предупреждение: game.json graphics просит Vulkan, но модуль vulkan не выбран — игра запустится на OpenGL; добавьте \"vulkan\" в packaging.engineModules");
    const std::array<bool, kSimModuleCount> simUsed = simModulesUsed(o);
    for (size_t i = 0; i < kSimModuleCount; ++i) {
        if (automatic) sim[i] = sim[i] || simUsed[i];
        // Preserve older explicit module lists: maps that may require
        // newly selectable host/AI policies keep those policies.
        const std::string name=kSimModules[i].name;
        if((name=="computer-player"||name=="actor-systems"||name=="progression"||name=="voxel-systems"||name=="direct-control"||name=="user-scripts"||name=="raid"||name=="driving"||name=="roads"||name=="2d-view")&&simUsed[i])sim[i]=true;
        if (!sim[i] && simUsed[i])
            die(std::string("packaging.engineModules: данные игры используют ") + kSimModules[i].name + "; добавьте модуль " + kSimModules[i].name);
    }
    if (vulkan && o.profile != "windows" && o.profile != "linux" && o.profile != "android")
        die("packaging.engineModules: vulkan недоступен для " + o.profile);
    if (!spine && o.gameJson["spine"].size() != 0)
        die("packaging.engineModules: game.json использует spine; добавьте модуль spine");
    if (!gamepad && o.gameJson["gamepad"].size() != 0)
        die("packaging.engineModules: game.json использует gamepad; добавьте модуль gamepad");
    if (!fx && (fs::exists(o.project / "fx" / "fx.json") || fs::exists(o.project / "fx" / "gpu" / "routes.json") ||
                fs::exists(o.project / "fx" / "graphs")))
        die("packaging.engineModules: проект содержит FX-ресурсы; добавьте модуль fx");
    std::string selected = std::string(strata ? "strata " : "") + (autolod ? "runtime-autolod " : "") +
         (vulkan ? "vulkan " : "") + (spine ? "spine " : "") + (gamepad ? "gamepad " : "") + (fx ? "fx " : "") + (fbx ? "fbx " : "") + (legacyModels ? "legacy-models " : "") + (obj ? "obj " : "") + (blp ? "blp " : "") + (city ? "city-client " : "");
    for (size_t i = 0; i < kSimModuleCount; ++i) if (sim[i]) selected += std::string(kSimModules[i].name) + " ";
    if (selected.empty()) selected = "нет дополнительных";
    if (!selected.empty() && selected.back() == ' ') selected.pop_back();
    info("модули движка: " + selected);
    return std::string(" -DAIVERSE_SCENE_CLIENT=OFF -DAIVERSE_BUILD_STRATA=") + (strata ? "ON" : "OFF") +
           " -DAIVERSE_RUNTIME_AUTOLOD=" + (autolod ? "ON" : "OFF") +
           " -DAIVERSE_VULKAN=" + (vulkan ? "ON" : "OFF") +
           " -DAIVERSE_CLIENT_WITH_SPINE=" + (spine ? "ON" : "OFF") +
           " -DAIVERSE_CLIENT_WITH_GAMEPAD=" + (gamepad ? "ON" : "OFF") +
           " -DAIVERSE_CLIENT_WITH_FX=" + (fx ? "ON" : "OFF") +
           " -DAIVERSE_FBX=" + (fbx ? "ON" : "OFF") +
           " -DAIVERSE_LEGACY_MODELS=" + (legacyModels ? "ON" : "OFF") +
           " -DAIVERSE_OBJ=" + (obj ? "ON" : "OFF") +
           " -DAIVERSE_BLP=" + (blp ? "ON" : "OFF") +
           " -DAIVERSE_CLIENT_WITH_CITY=" + (city ? "ON" : "OFF") +
           // Voice chat (Opus + microphone) only for games that declare game.json "voice" (docs/voice-chat.md).
           " -DAIVERSE_CLIENT_WITH_VOICE=" + (voiceEnabled(o.gameJson) ? "ON" : "OFF") + [&] {
               std::string f;
               for (size_t i = 0; i < kSimModuleCount; ++i) f += std::string(" -D") + kSimModules[i].var + (sim[i] ? "=ON" : "=OFF");
               return f;
           }();
}

// Shipped build size (docs/build-size.md, tools/aiversebuild/BuildSize.h).
bool releaseSizeOn(const Options& o) {
    try { return aiverse::build::releaseSizeOn(o.gameJson, o.profile, o.config); }
    catch (const std::exception& e) { die(e.what()); }
}
std::string releaseSizeVar(const Options& o) { return std::string(" -DAIVERSE_RELEASE_SIZE=") + (releaseSizeOn(o) ? "ON" : "OFF"); }
std::string androidAbiFilters(const Options& o) {
    try { return aiverse::build::androidAbiFilters(o.gameJson, o.config); }
    catch (const std::exception& e) { die(e.what()); }
}
// ARCore Maven version for --ar on Android (google-ar/arcore-android-sdk hello_ar_c uses the same one).
constexpr const char* kArCoreVersion = "1.58.0";

bool markupReleaseOn(const Options& o) { return o.config == "Release" && o.markupRelease; }

std::string bridgeVars(const Options& o) {
    // Always clear previously cached development identities when not enabled.
    return std::string(" -DAIVERSE_MARKUP_RELEASE=") + (markupReleaseOn(o) ? "ON" : "OFF") +
           " -DAIVERSE_BRIDGE_ORIGIN="+o.bridgeOrigin+
           " -DAIVERSE_BRIDGE_BUILD="+o.bridgeBuild+
           " -DAIVERSE_BRIDGE_PROJECT="+o.bridgeProject;
}

std::string cmakeVars(const Game& g, const Options& o, const fs::path& content, const fs::path& gen) {
    std::string s;
    s += " -DCMAKE_BUILD_TYPE=" + o.config;
    s += " -DAIVERSE_CONTENT_DIR=" + quote(content);
    s += " -DAIVERSE_PROJECT_NOTICES=" + quote(tempDir(o) / "project-notices.txt");
    // Each project selects its own native/ directory, including when reusing a CMake cache.
    s += " -DAIVERSE_NATIVE_DIR=";
    s += " -DAIVERSE_GAME_NAME=" + quote(g.name);
    s += " -DAIVERSE_GAME_ID=" + g.id;
    s += " -DAIVERSE_GAME_VERSION=" + g.version;
    s += " -DAIVERSE_GAME_BUILD=" + std::to_string(g.build);
    s += " -DAIVERSE_GAME_EXECUTABLE=" + g.exe;
    s += " -DAIVERSE_BUILD_EDITOR=OFF -DAIVERSE_BUILD_STUDIO_HTML5=OFF -DAIVERSE_BUILD_TOOLS=OFF -DAIVERSE_BUILD_TESTS=OFF -DAIVERSE_BUILD_HEADLESS=OFF -DAIVERSE_BUILD_SERVER=OFF -DAIVERSE_BUILD_FPS_CLIENT=OFF";
    s += engineModuleVars(o) + bridgeVars(o) + protectVar(o) + releaseSizeVar(o);
    // Release packages built on a developer's machine (tools/release, release.yml) carry no source, build or
    // home paths (platform/cmake/PortablePaths.cmake). Always explicit, so a reused CMake cache follows the flag.
    s += std::string(" -DAIVERSE_PORTABLE_PATHS=") + (o.portablePaths ? "ON" : "OFF");
    if (!gen.empty()) s += " -DAIVERSE_GEN_DIR=" + quote(gen);
    s += " -DAIVERSE_SPLASH_BACKGROUND=" + aiverse::build::splashBackgroundHex(o.gameJson);   // window colour before the first frame
    return s;
}

void writeKeyServerGrant(const Game& g, const Options& o) {
    namespace pk = aiverse::pack;
    const pk::ServerGrant grant{o.grantNonce, pk::wrapServerKey(o.buildSecret, o.buildId, o.grantNonce, o.protectKey)};
    const std::string build = pk::toHex(o.buildId.data(), o.buildId.size());
    Json j = Json::object();
    j.set("schema", Json::number(int64_t(1)));
    j.set("game", Json::string(g.id));
    j.set("version", Json::string(g.version));
    j.set("buildNumber", Json::number(int64_t(g.build)));
    j.set("build", Json::string(build));
    j.set("nonce", Json::string(pk::toHex(grant.nonce.data(), grant.nonce.size())));
    j.set("wrapped", Json::string(pk::toHex(grant.wrapped.data(), grant.wrapped.size())));
    j.set("keyServer", Json::string(keyServerOf(o)));
    j.set("note", Json::string("Upload to your key server (docs/protected-build.md). Do not ship this file with the game."));
    const fs::path dir = o.out / "protected-keys";
    fs::create_directories(dir);
    const fs::path file = dir / (g.id + "-" + g.version + "-" + std::to_string(g.build) + "-" + build.substr(0, 8) + ".json");
    writeText(file, j.dump(2) + "\n");
    info("онлайн-ключ: выдача для сервера ключей — " + file.string() + " (загрузите на свой сервер; не публикуйте вместе с игрой)");
}

// ------------------------------------------------------------------ icons + launch screens
// game.json "icons" / "splash" -> per-platform files (tools/aiversebuild/Branding.cpp, tools/branding).
aiverse::build::BrandingContext branding(const Game& g, const Options& o) {
    return {o.project, o.gameJson, g.name, g.exe, g.id, g.orientation};
}

// ------------------------------------------------------------------ source export
// Copies everything the runtime needs into `dst` so the generated project is self-contained.
// Keep the folder list a literal in this loop: tests/tests_services_build.inc and tests/libraries/*.py read it.
void exportSources(const Options& o, const fs::path& dst) {
    for (const char* d : {"engine", "third_party", "platform", "libraries"}) copyDir(o.engine / d, dst / d);
    copyDir(o.engine / "apps" / "client", dst / "apps" / "client");
    // Desktop actor projects compile apps/actor/client.cpp into the game client (engine/actor/CMakeLists.txt).
    if (fs::exists(o.engine / "apps" / "actor")) copyDir(o.engine / "apps" / "actor", dst / "apps" / "actor");
    if(fs::exists(o.engine / "tools" / "metal")) copyDir(o.engine / "tools" / "metal", dst / "tools" / "metal"); // optional post-link shader compilation
    // The root CMakeLists always adds aiverse_project_migrate (project format migrations, docs/api-versioning.md).
    if (fs::exists(o.engine / "tools" / "migrate")) copyDir(o.engine / "tools" / "migrate", dst / "tools" / "migrate");
    // Desktop exports also get aiverse_speech_say (root CMakeLists, editor-time voice line provider).
    if (fs::exists(o.engine / "tools" / "speech" / "say.cpp")) copyFile(o.engine / "tools" / "speech" / "say.cpp", dst / "tools" / "speech" / "say.cpp");
    // Every exported aiverse_engine runs the same strict check, even with tests disabled.
    const fs::path ecsCheck = "tools/ecs/check_ecs.py";
    copyFile(o.engine / ecsCheck, dst / ecsCheck);
    copyFile(o.engine / "CMakeLists.txt", dst / "CMakeLists.txt");
    copyFile(o.engine / "LICENSE", dst / "LICENSE");
    copyFile(tempDir(o) / "project-notices.txt", dst / "project-notices.txt");
    // Source exports must retain compiled modules even when runtime data is packed.
    if (fs::exists(o.project / "native" / "CMakeLists.txt"))
        copyDir(o.project / "native", dst / "native");
}

// Native plugins for a target: report what goes in and write plugins.cmake into `dir`.
aiverse::build::PluginSet pluginsFor(const Options& o, const std::string& platform) {
    aiverse::build::PluginSet set = aiverse::build::loadPlugins(o.engine, o.project, readText(o.project / "game.json"), platform, o.plugins);
    for (auto& n : set.notes) info("плагин: " + n);
    return set;
}
std::string pluginsVar(const Options& o, const std::string& platform, const fs::path& dir) {
    return " -DAIVERSE_PLUGINS_FILE=" + quote(aiverse::build::writePluginsCMake(pluginsFor(o, platform), dir));
}

// Shared libraries of desktop SDK plugins (steam_api64.dll, libsteam_api.so) next to the executable.
void copyPluginRuntime(const Options& o, const std::string& platform, const fs::path& dir) {
    aiverse::build::PluginSet set = aiverse::build::loadPlugins(o.engine, o.project, readText(o.project / "game.json"), platform, o.plugins);
    for (const fs::path& f : aiverse::build::runtimeFiles(set))
        fs::copy_file(f, dir / f.filename(), fs::copy_options::overwrite_existing);
}

// ------------------------------------------------------------------ targets
void buildMac(const Game& g, Options& o) {
    if (std::string(kHost) != "macos") {
        step("macOS: иконка (приложение собирается только на Mac)");
        aiverse::build::brandMac(branding(g, o), tempDir(o) / "build" / "macos" / "gen", info);
        info("macOS-сборка возможна только на Mac — пропускаю");
        return;
    }
    fs::path out = o.out / "macos", bdir = tempDir(o) / "build" / "macos", gen = bdir / "gen";
    fs::create_directories(gen);
    step("macOS: иконка");
    aiverse::build::brandMac(branding(g, o), gen, info);

    step("macOS: конфигурация CMake");
    std::string gen_ = findTool("ninja").empty() ? "" : " -G Ninja";
    // --precompile-metal: tools/metal/precompile.py runs the linked client on loose bundled
    // content (captures the startup shader variants, compiles them offline, records the
    // pipeline archive), so the first launch does not compile Metal shaders from source.
    // It needs the Xcode Metal Toolchain and a GUI session, and loose content (no content.rpak).
    std::string metalVars = " -DAIVERSE_PRECOMPILE_METAL=OFF";
    std::string pack = packVar(o);
    if (o.precompileMetal) {
        if (o.pack) info("macOS: --precompile-metal собирает с распакованным контентом (без content.rpak)");
        pack = " -DAIVERSE_CONTENT_PACK= -DAIVERSE_PROTECT_CONTENT=";
        metalVars = " -DAIVERSE_PRECOMPILE_METAL=ON";
    }
    mustRun("cmake -S " + quote(o.engine) + " -B " + quote(bdir) + gen_ + cmakeVars(g, o, gameContent(o), gen) + pack + metalVars + pluginsVar(o, "macos", gen) + " -DCMAKE_OSX_ARCHITECTURES=\"arm64;x86_64\" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0");
    step("macOS: сборка");
    mustRun("cmake --build " + quote(bdir) + " --target aiverse_client --config " + o.config + " -j " + std::to_string(o.jobs));
    fs::path app = bdir / (g.exe + ".app");
    if (!fs::exists(app)) app = bdir / o.config / (g.exe + ".app");
    if (!fs::exists(app)) die("не найден " + app.string());
    fs::remove_all(out / (g.exe + ".app"));
    fs::create_directories(out);
    mustRun("ditto " + quote(app) + " " + quote(out / (g.exe + ".app")));
    step("macOS: подпись (ad-hoc)");
    run("codesign --force --deep --sign - " + quote(out / (g.exe + ".app")));
    info("Готово: " + (out / (g.exe + ".app")).string());
    reportSize(o, "macos", out / (g.exe + ".app"));
}

void buildIOS(const Game& g, Options& o) {
    if (std::string(kHost) != "macos") {
        step("iOS: иконки и экран запуска (Xcode-проект генерируется только на Mac)");
        aiverse::build::brandIOS(branding(g, o), tempDir(o) / "build" / "ios" / "gen", info);
        info("Xcode-проект для iOS генерируется только на Mac — пропускаю");
        return;
    }
    fs::path out = o.out / "ios", src = out / "src", xc = out / "xcode", gen = out / "gen";
    step("iOS: экспорт исходников и контента");
    fs::remove_all(src);
    exportSources(o, src);
    placeContent(o, src / "content");
    aiverse::build::PluginSet plugins = pluginsFor(o, "ios");
    aiverse::build::writePluginsCMake(plugins, src); // src/plugins.cmake travels with the exported project
    step("iOS: иконки (asset catalog) и экран запуска");
    fs::remove_all(gen);
    aiverse::build::brandIOS(branding(g, o), gen, info);

    step("iOS: генерация Xcode-проекта");
    std::string vars = cmakeVars(g, o, src / "content", gen);
    vars += " -DAIVERSE_PROJECT_NOTICES=" + quote(src / "project-notices.txt");
    vars += o.pack ? " -DAIVERSE_CONTENT_PACK=" + quote(src / "content" / "content.rpak") : std::string(" -DAIVERSE_CONTENT_PACK=");
    if (!o.team.empty()) vars += " -DAIVERSE_APPLE_TEAM_ID=" + o.team;
    // Always explicit, so a reused CMake cache follows the flags.
    vars += std::string(" -DAIVERSE_ARKIT=") + (o.ar ? "ON" : "OFF") + " -DAIVERSE_AR_PROBE=" + (o.arProbe ? "ON" : "OFF");
    mustRun("cmake -S " + quote(src) + " -B " + quote(xc) + " -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0" + vars);
    fs::path proj = xc / "AIVERSE.xcodeproj";
    std::string xcodeTarget = "-project " + quote(proj);
    if (std::string pods = aiverse::build::podfile(plugins, "15.0"); !pods.empty()) {
        writeText(xc / "Podfile", pods);
        if (!findTool("pod").empty()) {
            step("iOS: CocoaPods (SDK плагинов)");
            // CocoaPods (Ruby) aborts with Encoding::CompatibilityError when no UTF-8 locale is set, which is the
            // case when the build is started from the editor or Finder rather than a terminal.
            // Up to three tries. The system libcurl's HTTP/2 (SecureTransport) breaks when pod install fetches many specs
            // at once ("Error in the HTTP2 framing layer"); tries 2 and 3 force HTTP/1.1 for CocoaPods' Typhoeus.
            writeText(xc / ".pod-http11.rb",
                      "begin\n  require 'typhoeus'\n  module AiversePodHttp11\n"
                      "    def initialize(base_url, options = {})\n      super(base_url, options.merge(http_version: :httpv1_1))\n    end\n"
                      "  end\n  Typhoeus::Request.prepend(AiversePodHttp11)\nrescue LoadError\nend\n");
            mustRun("cd " + quote(xc) + " && for i in 1 2 3; do"
                    " if [ $i -gt 1 ]; then echo \"pod install: retry $i of 3 over HTTP/1.1\"; sleep $((i * 10));"
                    " export RUBYOPT=\"-r./.pod-http11.rb\"; fi;"
                    " LANG=en_US.UTF-8 LC_ALL=en_US.UTF-8 pod install --repo-update && exit 0; done; exit 1");
            xcodeTarget = "-workspace " + quote(xc / "AIVERSE.xcworkspace");
            info("Открывайте AIVERSE.xcworkspace (не .xcodeproj): в нём SDK плагинов.");
        } else {
            info("Нужен CocoaPods для SDK плагинов: brew install cocoapods, затем pod install в " + xc.string());
            if (!o.generateOnly) { info("Проверочная сборка пропущена (нет pod)"); return; }
        }
    }
    info("Проект: " + proj.string());
    if (o.generateOnly) return;
    step("iOS: проверочная сборка для симулятора (без подписи)");
    const std::string simArgs = " -configuration " + o.config +
        " -sdk iphonesimulator -destination 'generic/platform=iOS Simulator' -derivedDataPath " + quote(tempDir(o) / "build" / "ios-derived") +
        " CODE_SIGNING_ALLOWED=NO -quiet build";
    // The CMake-generated aiverse_client scheme does not build the CocoaPods aggregate target, so the link
    // step could not find Pods_aiverse_client.framework. Build the pods first into the same derived data.
    if (xcodeTarget.rfind("-workspace", 0) == 0 && run("xcodebuild " + xcodeTarget + " -scheme Pods-aiverse_client" + simArgs) != 0)
        die("сборка CocoaPods для симулятора не прошла");
    int rc = run("xcodebuild " + xcodeTarget + " -scheme aiverse_client" + simArgs);
    if (rc != 0) die("сборка для симулятора не прошла");
    // The game's content must be inside the .app (platform/ios/BundleContent.cmake); it once landed in a sibling
    // folder named <config>${EFFECTIVE_PLATFORM_NAME} and the game started with "game.json not found".
    {
        const fs::path products = xc / (o.config + "-iphonesimulator");
        const char* need = o.pack ? "content/content.rpak" : "content/game.json";
        bool found = false;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(products, ec))
            if (e.path().extension() == ".app" && fs::exists(e.path() / need)) found = true;
        if (!fs::is_directory(products)) info("не нашёл " + products.filename().string() + ": содержимое .app не проверено");
        else if (!found) die(std::string("в .app для симулятора нет ") + need + " (" + products.filename().string() + ")");
    }
    // The device build runs only with --install: CI (game-build.yml, game-release.yml) passes --team without an
    // Apple ID signed in to Xcode, where -allowProvisioningUpdates cannot fetch a profile.
    if (o.team.empty() || !o.install) {
        info("Симулятор: OK. На iPhone: aiversebuild ... --team <Apple Team ID> --install, или откройте проект в Xcode, выберите Team в Signing & Capabilities и запустите.");
        return;
    }
    info("Симулятор: OK");
    // Device build: automatic signing with the given team; Xcode fetches or creates the development profile
    // (-allowProvisioningUpdates needs an Apple ID signed in under Xcode > Settings > Accounts once).
    step("iOS: сборка для устройства (подпись, команда " + o.team + ")");
    const fs::path devData = tempDir(o) / "build" / "ios-device-derived";
    const std::string devArgs = " -configuration " + o.config + " -sdk iphoneos -destination 'generic/platform=iOS'"
        " -derivedDataPath " + quote(devData) + " -allowProvisioningUpdates DEVELOPMENT_TEAM=" + o.team + " -quiet build";
    if (xcodeTarget.rfind("-workspace", 0) == 0 && run("xcodebuild " + xcodeTarget + " -scheme Pods-aiverse_client" + devArgs) != 0)
        die("сборка CocoaPods для устройства не прошла");
    if (run("xcodebuild " + xcodeTarget + " -scheme aiverse_client" + devArgs) != 0)
        die("сборка для устройства не прошла (в Xcode > Settings > Accounts нужен Apple ID этой команды)");
    fs::path app;
    {
        std::error_code ec;
        for (const fs::path& dir : {xc / (o.config + "-iphoneos"), devData / "Build" / "Products" / (o.config + "-iphoneos")})
            for (const auto& e : fs::directory_iterator(dir, ec))
                if (e.path().extension() == ".app") app = e.path();
    }
    if (app.empty()) die("не нашёл .app для устройства (" + o.config + "-iphoneos)");
    info("Устройство: " + app.filename().string());
    // devicectl (Xcode 15+): the first paired iOS device that is reachable now, by USB or the local network.
    step("iOS: установка на подключённый iPhone");
    const fs::path listFile = tempDir(o) / "build" / "ios-devices.json";
    aiverse::build::tc::capture("xcrun devicectl list devices --json-output " + quote(listFile));
    std::string device;
    try {
        const Json list = Json::parseFile(listFile.string());
        for (auto& d : list["result"]["devices"].items()) {
            if (d["hardwareProperties"].getStr("platform", "") != "iOS") continue;
            const std::string tunnel = d["connectionProperties"].getStr("tunnelState", "");
            const std::string pairing = d["connectionProperties"].getStr("pairingState", "");
            if (pairing == "paired" && tunnel != "unavailable") { device = d.getStr("identifier", ""); break; }
        }
    } catch (const std::exception&) {}
    if (device.empty()) die("нет доступного iPhone: подключите его кабелем (или сопрягите в Xcode > Devices) и включите режим разработчика");
    mustRun("xcrun devicectl device install app --device " + device + " " + quote(app));
    // Without --console devicectl returns at once; the AR probe log needs it (it streams until the app exits),
    // so print the command instead of blocking the build.
    if (run("xcrun devicectl device process launch --device " + device + " " + g.id) != 0)
        info("Установлено, но не запущено: разблокируйте телефон и откройте " + g.name + " вручную");
    else if (o.arProbe)
        info("Лог AR-пробы (строки \"AR probe:\"): xcrun devicectl device process launch --console --terminate-existing --device " +
             device + " " + g.id);
}

fs::path androidSdk() {
    for (const char* v : {"ANDROID_HOME", "ANDROID_SDK_ROOT"}) if (const char* e = std::getenv(v)) if (fs::exists(e)) return e;
    if (const char* home = std::getenv("HOME")) {
        for (const char* rel : {"Library/Android/sdk", "Android/Sdk", "Android/sdk"}) {
            fs::path p = fs::path(home) / rel;
            if (fs::exists(p)) return p;
        }
    }
    if (const char* la = std::getenv("LOCALAPPDATA")) { fs::path p = fs::path(la) / "Android" / "Sdk"; if (fs::exists(p)) return p; }
    return {};
}
std::string newestSubdir(const fs::path& dir) {
    std::vector<std::string> v;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(dir, ec)) if (e.is_directory()) v.push_back(e.path().filename().string());
    if (v.empty()) return {};
    std::sort(v.begin(), v.end(), [](const std::string& a, const std::string& b) {
        auto parts = [](const std::string& s) { std::vector<long> r; std::stringstream ss(s); std::string t; while (std::getline(ss, t, '.')) r.push_back(std::atol(t.c_str())); return r; };
        return parts(a) < parts(b);
    });
    return v.back();
}

void buildAndroid(const Game& g, Options& o) {
    // the Gradle project is the result with --generate-only (open it in Android Studio); otherwise an
    // intermediate (hidden), and Builds/android gets only the APK
    fs::path out = o.out / "android", proj = o.generateOnly ? out / g.exe : tempDir(o) / "build" / "android" / g.exe;
    step("Android: генерация Gradle-проекта");
    removeTree(proj);
    fs::path tpl = o.engine / "platform" / "android" / "template";
    fs::path sdk = androidSdk();
    std::string ndkLine, cmakeLine;
    if (!sdk.empty()) {
        std::string ndk = newestSubdir(sdk / "ndk");
        if (!ndk.empty()) ndkLine = "    ndkVersion '" + ndk + "'";
        std::string cm = newestSubdir(sdk / "cmake");
        if (!cm.empty()) cmakeLine = "            version '" + cm + "'";
        info("Android SDK: " + sdk.string() + (ndk.empty() ? "  (NDK не найден)" : "  NDK " + ndk));
    } else {
        info("Android SDK не найден (ANDROID_HOME) — будет только проект");
    }
    std::string orientation = g.orientation == "portrait" ? "sensorPortrait" : g.orientation == "any" ? "fullUser" : "sensorLandscape";
    aiverse::build::PluginSet plugins = pluginsFor(o, "android");
    const auto pluginText = aiverse::build::androidPlaceholders(plugins);
    const std::string moduleArgs = engineModuleVars(o) + bridgeVars(o) + releaseSizeVar(o);
    std::string gradleModules;
    for (size_t start = 0; start < moduleArgs.size();) {
        while (start < moduleArgs.size() && moduleArgs[start] == ' ') ++start;
        if (start == moduleArgs.size()) break;
        size_t end = moduleArgs.find(' ', start);
        if (end == std::string::npos) end = moduleArgs.size();
        gradleModules += ", '" + moduleArgs.substr(start, end - start) + "'";
        start = end;
    }
    // Phone AR (--ar / game.json "xr.ar", docs/agents/xr.md X8): ARCore from Maven (com.google.ar:core), its native
    // library extracted from the AAR by Gradle, the C header from a clone of arcore-android-sdk (ARCORE_SDK_DIR), so
    // the header's own licence stays with the developer's download. "optional": phones without ARCore still install.
    std::map<std::string, std::string> arText = {{"@AR_CMAKE_ARGS@", ""}, {"@AR_DEPENDENCIES@", ""}, {"@AR_GRADLE@", ""}, {"@AR_GRADLE_HEAD@", ""},
                                                 {"@AR_MANIFEST_ROOT@", ""}, {"@AR_MANIFEST_APPLICATION@", ""}};
    fs::path arcoreHeader;
    if (o.ar) {
        const char* sdkEnv = std::getenv("ARCORE_SDK_DIR");
        const fs::path sdkDir = sdkEnv ? fs::path(sdkEnv) : fs::path();
        for (const char* rel : {"libraries/include/arcore_c_api.h", "include/arcore_c_api.h"})
            if (!sdkDir.empty() && fs::exists(sdkDir / rel)) { arcoreHeader = sdkDir / rel; break; }
        if (arcoreHeader.empty())
            die("--ar для Android: нужен заголовок ARCore. Склонируйте https://github.com/google-ar/arcore-android-sdk "
                "и задайте ARCORE_SDK_DIR (папка клона)");
        const std::string ver = kArCoreVersion;
        arText["@AR_CMAKE_ARGS@"] = ", '-DAIVERSE_ARCORE=ON', '-DARCORE_INCLUDE_DIR=' + file('src/main/cpp/arcore/include').absolutePath"
                                    ", '-DARCORE_LIB_DIR=' + file('build/arcore-native/jni').absolutePath";
        arText["@AR_DEPENDENCIES@"] = "    // phone AR: ARCore (Google Play Services for AR)\n    implementation 'com.google.ar:core:" + ver +
                                      "'\n    arcoreNatives 'com.google.ar:core:" + ver + "'\n";
        arText["@AR_GRADLE@"] =
            "\n// Phone AR: libarcore_sdk_c.so from the ARCore AAR for the native build (aiversebuild --ar).\n"
            "tasks.register('extractArCoreNatives') {\n"
            "    outputs.upToDateWhen { false }\n"
            "    doFirst {\n"
            "        configurations.arcoreNatives.files.each { f ->\n"
            "            copy { from zipTree(f); into file('build/arcore-native'); include 'jni/**/*' }\n"
            "        }\n"
            "    }\n"
            "}\n"
            "tasks.configureEach { t ->\n"
            "    if ((t.name.contains('external') || t.name.contains('CMake')) && !t.name.contains('Clean')) t.dependsOn('extractArCoreNatives')\n"
            "}\n";
        arText["@AR_GRADLE_HEAD@"] = "// Phone AR: the ARCore AAR whose native library is extracted below (aiversebuild --ar).\nconfigurations { arcoreNatives }\n";
        // REEL's "camera" plugin set may already ask for CAMERA: list the permission once.
        arText["@AR_MANIFEST_ROOT@"] =
            std::string(plugins.camera ? "" : "    <uses-permission android:name=\"android.permission.CAMERA\" />\n") +
            "    <uses-feature android:name=\"android.hardware.camera.ar\" android:required=\"false\" />\n";
        arText["@AR_MANIFEST_APPLICATION@"] = "        <meta-data android:name=\"com.google.ar.core\" android:value=\"optional\" />\n";
        info("Android: AR (ARCore " + ver + ", optional)" + (o.arProbe ? " + AR-проба в логе (logcat aiverse-ar)" : ""));
        if (o.arProbe) arText["@AR_CMAKE_ARGS@"] += ", '-DAIVERSE_AR_PROBE=ON'";
    }
    const std::string abiFilters = androidAbiFilters(o);
    info("Android ABI: " + replaceAll(abiFilters, "'", "") + (releaseSizeOn(o) ? "  (размер: неиспользуемый код вырезается, символы срезаются)" : ""));
    const unsigned androidJobs = androidCompileJobs(o);
    gradleModules += ", '-DCMAKE_JOB_POOLS=compile=" + std::to_string(androidJobs) + ";link=1'"
                     ", '-DCMAKE_JOB_POOL_COMPILE=compile', '-DCMAKE_JOB_POOL_LINK=link'";
    info("Android: заданий компиляции " + std::to_string(androidJobs) + " (без --jobs: по объёму памяти)");
    for (auto& e : fs::recursive_directory_iterator(tpl)) {
        if (!e.is_regular_file()) continue;
        fs::path rel = fs::relative(e.path(), tpl);
        std::string t = readText(e.path());
        t = replaceAll(t, "@PROJECT_NAME@", g.exe);
        t = replaceAll(t, "@APP_ID@", g.id);
        t = replaceAll(t, "@APP_NAME@", g.name);
        t = replaceAll(t, "@VERSION@", g.version);
        t = replaceAll(t, "@VERSION_CODE@", std::to_string(g.build));
        t = replaceAll(t, "@ORIENTATION@", orientation);
        t = replaceAll(t, "@AGP_VERSION@", "8.7.3");
        t = replaceAll(t, "@NDK_VERSION_LINE@", ndkLine);
        t = replaceAll(t, "@CMAKE_VERSION_LINE@", cmakeLine);
        t = replaceAll(t, "@ENGINE_MODULE_ARGS@", gradleModules);
        t = replaceAll(t, "@ABI_FILTERS@", abiFilters);
        for (auto& [key, value] : pluginText) t = replaceAll(t, key, value);
        for (auto& [key, value] : arText) t = replaceAll(t, key, value);
        writeText(proj / rel, t);
    }
    exportSources(o, proj / "app" / "src" / "main" / "cpp");
    if (!arcoreHeader.empty()) copyFile(arcoreHeader, proj / "app" / "src" / "main" / "cpp" / "arcore" / "include" / "arcore_c_api.h");
    aiverse::build::writePluginsCMake(plugins, proj / "app" / "src" / "main" / "cpp");
    aiverse::build::copyAndroidJava(plugins, proj / "app" / "src" / "main" / "java");
    placeContent(o, proj / "app" / "src" / "main" / "assets" / "content");
    copyFile(out / "THIRD_PARTY_NOTICES.txt", proj / "THIRD_PARTY_NOTICES.txt");
    step("Android: иконки и экран запуска");
    aiverse::build::brandAndroid(branding(g, o), proj, info);
    if (!sdk.empty()) {
        std::string sdkPath = sdk.generic_string();
        writeText(proj / "local.properties", "sdk.dir=" + sdkPath + "\n");
    }
    if (!o.bridgeCa.empty() && markupReleaseOn(o)) {
        // MARKUP in Release: the release variant trusts the developer's local bridge CA as well (base-config,
        // not debug-overrides: a release APK is not debuggable). This is the risk the Studio warning names.
        const fs::path rel = proj / "app" / "src" / "release";
        copyFile(o.bridgeCa, rel / "res" / "raw" / "aiverse_bridge_ca.pem");
        writeText(rel / "res" / "xml" / "aiverse_bridge_network.xml", aiverse::build::bridgeNetworkSecurityXml(true));
        writeText(rel / "AndroidManifest.xml",
                  "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
                  "<manifest xmlns:android=\"http://schemas.android.com/apk/res/android\">\n"
                  "    <application android:networkSecurityConfig=\"@xml/aiverse_bridge_network\" />\n"
                  "</manifest>\n");
        info("MARKUP в Release: локальный CA моста доверен и в release APK (не публикуйте эту сборку)");
    } else if (!o.bridgeCa.empty()) {
        // Agent Bridge on a LAN computer: trust its local CA in the Debug variant only (src/debug is not
        // part of release). debug-overrides apply only to debuggable builds; system CAs stay trusted.
        const fs::path dbg = proj / "app" / "src" / "debug";
        copyFile(o.bridgeCa, dbg / "res" / "raw" / "aiverse_bridge_ca.pem");
        writeText(dbg / "res" / "xml" / "aiverse_bridge_network.xml", aiverse::build::bridgeNetworkSecurityXml(false));
        const fs::path manifest = dbg / "AndroidManifest.xml";
        std::string m = readText(manifest);
        const std::string tag = "<application>";
        if (m.find(tag) == std::string::npos) die("Android debug manifest: <application> not found for --bridge-ca");
        writeText(manifest, replaceAll(m, tag, "<application android:networkSecurityConfig=\"@xml/aiverse_bridge_network\">"));
        info("Agent Bridge: local CA trusted by the Debug APK only (network security config debug-overrides)");
    }
    writeText(proj / ".gitignore", ".gradle/\nbuild/\napp/build/\napp/.cxx/\nlocal.properties\n");
    info("Проект: " + proj.string() + "  (можно открыть в Android Studio)");
    if (o.generateOnly) return;

    fs::path gradle = findTool("gradle");
    // no APK possible here: the Gradle project is then the result, so it moves into Builds/android
    auto keepProject = [&] {
        std::error_code ec;
        removeTree(out / g.exe, ec);
        fs::create_directories(out, ec);
        fs::rename(proj, out / g.exe, ec);
        if (ec) { copyDir(proj, out / g.exe); removeTree(proj, ec); }
        info("Проект: " + (out / g.exe).string() + "  (можно открыть в Android Studio)");
    };
    if (sdk.empty()) { info("APK не собран: нет Android SDK"); keepProject(); return; }
    if (gradle.empty()) {
        info("APK не собран: нет gradle в PATH. Откройте проект в Android Studio или установите gradle (brew install gradle).");
        keepProject();
        return;
    }
    step("Android: gradle wrapper");
#if defined(_WIN32)
    mustRun("cd /d " + quote(proj) + " && " + quote(gradle) + " wrapper --gradle-version 8.10.2 -q");
#else
    mustRun("cd " + quote(proj) + " && " + quote(gradle) + " wrapper --gradle-version 8.10.2 -q");
#endif
    step("Android: сборка APK");
    std::string task = o.config == "Debug" ? "assembleDebug" : "assembleRelease";
#if defined(_WIN32)
    mustRun("cd /d " + quote(proj) + " && gradlew.bat " + task);
#else
    mustRun("cd " + quote(proj) + " && ./gradlew " + task + " --console=plain");
#endif
    std::string variant = o.config == "Debug" ? "debug" : "release";
    fs::path apk = proj / "app" / "build" / "outputs" / "apk" / variant / ("app-" + variant + ".apk");
    if (fs::exists(apk)) {
        copyFile(apk, out / (g.exe + "-" + variant + ".apk"));
        info("APK: " + (out / (g.exe + "-" + variant + ".apk")).string());
        const fs::path built = out / (g.exe + "-" + variant + ".apk");
        fs::path adb = sdk / "platform-tools" / "adb";
#if defined(_WIN32)
        adb += ".exe";
#endif
        if (!fs::exists(adb)) adb = "adb";
        if (o.install) {
            step("Android: установка на подключённый телефон");
            mustRun(quote(adb) + " install -r " + quote(built));
            if (o.markup) {
                // MARKUP pairs by itself (docs/agent-bridge.md "Pairing without typing a code"): a single-use
                // code goes into the app's private files through adb run-as, then the app starts.
#if defined(_WIN32)
                const char* py = std::getenv("AIVERSE_PYTHON") ? std::getenv("AIVERSE_PYTHON") : "python";
#else
                const char* py = std::getenv("AIVERSE_PYTHON") ? std::getenv("AIVERSE_PYTHON") : "python3";
#endif
                std::string cmd = quote(py) + " " + quote(o.engine / "tools" / "agent_bridge" / "run_bridge.py");
                if (!o.bridgeHome.empty()) cmd += " --home " + quote(o.bridgeHome);
                // --usb: adb reverse of the bridge port, the app uses https://127.0.0.1 (works over USB and adb
                // over Wi-Fi, also when the phone is not on the computer's LAN; falls back to the LAN address).
                cmd += " pair --android " + g.id + " --usb --launch";
                if (run(cmd) != 0) info("MARKUP: код сопряжения не передан (мост запущен? телефон подключён?); введите код вручную в MARKUP → Pair");
            } else run(quote(adb) + " shell monkey -p " + g.id + " -c android.intent.category.LAUNCHER 1");
        } else {
            info("Установка: adb install -r " + quote(built));
            if (o.markup)   // MARKUP pairs with the bridge by itself: a single-use code goes into the app's private files
                info("MARKUP без ввода кода: aiversebuild ... --install, или python3 tools/agent_bridge/run_bridge.py pair --android " + g.id + " --launch");
        }
        reportSize(o, "android", out / (g.exe + "-" + variant + ".apk"));
    }
}

fs::path findEmcmake() {
    fs::path p = findTool("emcmake");
    if (!p.empty()) return p;
    if (const char* e = std::getenv("EMSDK")) { fs::path c = fs::path(e) / "upstream" / "emscripten" / "emcmake"; if (fs::exists(c)) return c; }
    if (const char* home = std::getenv("HOME")) { fs::path c = fs::path(home) / "emsdk" / "upstream" / "emscripten" / "emcmake"; if (fs::exists(c)) return c; }
    return {};
}

// Web + online key: platform/web/protect-activate.js with this build's config, linked with --pre-js. The page
// activates with the key server before main() (the URL and build id are public anyway: the request shows them).
std::string webProtectVar(const Game& g, const Options& o, const fs::path& bdir) {
    if (!serverKeyOn(o) || !o.keyReady) return " -DAIVERSE_WEB_PRE_JS=";
    Json cfg = Json::object();
    cfg.set("url", Json::string(keyServerOf(o)));
    cfg.set("build", Json::string(aiverse::pack::toHex(o.buildId.data(), o.buildId.size())));
    cfg.set("game", Json::string(g.id));
    cfg.set("cache", Json::fromBool(o.gameJson["protection"].getBool("offlineAfterActivation", true)));
    std::string js = readText(o.engine / "platform" / "web" / "protect-activate.js");
    const std::string marker = "/*AIVERSE_PROTECT_CONFIG*/null";
    if (js.find(marker) == std::string::npos) die("platform/web/protect-activate.js: нет метки конфигурации");
    js = replaceAll(js, marker, cfg.dump());
    const fs::path out = bdir / "gen" / "protect-activate.js";
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    writeText(out, js);
    info("Web: онлайн-ключ — страница активируется на " + keyServerOf(o) + " до старта игры (серверу нужен CORS для домена игры)");
    return " -DAIVERSE_WEB_PRE_JS=" + quote(out);
}

void buildWeb(const Game& g, Options& o) {
    // Resolve before touching generated output; always reset the cached mode.
    std::string exceptionVars;
    try { exceptionVars=aiverse::build::webExceptionCmakeVars(o.gameJson); }
    catch (const std::exception& e) { die(e.what()); }
    info("Web C++ exceptions: "+exceptionVars.substr(exceptionVars.find('=')+1));
    std::string warmupVars;
    try { warmupVars=aiverse::build::webShaderWarmupCmakeVars(o.gameJson,o.shaderWarmup); }
    catch (const std::exception& e) { die(e.what()); }
    info("Web shader warmup: "+warmupVars.substr(warmupVars.find('=')+1));
    // WebGPU with WebGL2 fallback when the project ships a WGSL pack (tools/aiversebuild/WebGraphics.h).
    const aiverse::build::WebGraphicsPlan webGraphics = aiverse::build::webGraphicsPlan(o.gameJson, o.project);
    info("Web graphics: " + webGraphics.note);
    fs::path emcmake = findEmcmake();
    fs::path out = o.out / "web", bdir = tempDir(o) / "build" / "web";
    step("Web: иконки, PWA manifest, заставка");
    aiverse::build::brandWeb(branding(g, o), out, info);
    if (emcmake.empty()) die("Emscripten (emcmake) не найден, хотя проверка инструментов прошла — выполните aiversebuild --check-toolchain web");
    step("Web: конфигурация (Emscripten)");
    std::string gen_ = findTool("ninja").empty() ? "" : " -G Ninja";
    aiverse::build::PluginSet plugins = pluginsFor(o, "web");
    std::string pvar = " -DAIVERSE_PLUGINS_FILE=" + quote(aiverse::build::writePluginsCMake(plugins, bdir / "gen"));
    mustRun(quote(emcmake) + " cmake -S " + quote(o.engine) + " -B " + quote(bdir) + gen_ + cmakeVars(g, o, gameContent(o), {}) + exceptionVars + warmupVars + packVar(o) + pvar + webProtectVar(g, o, bdir) + webGraphics.cmakeVars());
    step("Web: сборка");
    mustRun("cmake --build " + quote(bdir) + " --target aiverse_client -j " + std::to_string(o.jobs));
    fs::create_directories(out);
    // shaders.wgslpack: WebGPU programs (docs/webgpu.md), fetched by the page only when it runs on WebGPU.
    for (const char* f : {"index.html", "index.js", "index.wasm", "index.data", "shaders.wgslpack"}) {
        if (fs::exists(bdir / f)) copyFile(bdir / f, out / f);
    }
    std::string html = readText(out / "index.html");
    writeText(out / "index.html", replaceAll(html, "<title>AIVERSE</title>", "<title>" + g.name + "</title>"));
    aiverse::build::brandWeb(branding(g, o), out, info);   // favicon / manifest links + splash colours into the fresh index.html
    aiverse::build::installWebPlugins(plugins, out);
    info("Готово: " + out.string() + "  (проверка: python3 -m http.server -d " + quote(out) + ")");
    reportSize(o, "web", out);
}

void buildWindows(const Game& g, Options& o) {
    fs::path out = o.out / "windows";
    if (std::string(kHost) == "windows") {
        fs::path bdir = tempDir(o) / "build" / "windows";
        step("Windows: иконка");
        aiverse::build::brandWindows(branding(g, o), bdir / "gen", info);
        step("Windows: конфигурация (Visual Studio)");
        // MultiToolTask compiles the files of a project in parallel; without it MSBuild runs one cl.exe at a time.
        mustRun("cmake -S " + quote(o.engine) + " -B " + quote(bdir) + " -A x64" + cmakeVars(g, o, gameContent(o), bdir / "gen") + packVar(o) + pluginsVar(o, "windows", bdir / "gen") +
                " \"-DCMAKE_VS_GLOBALS=UseMultiToolTask=true;EnforceProcessCountAcrossBuilds=true\"");
        step("Windows: сборка");
        // -j leaves MSBuild worker nodes running after the build; "-- /nodeReuse:false" does not stop that, this variable does.
        aiverse::build::tc::setEnvVar("MSBUILDDISABLENODEREUSE", "1");
        // Debug (/Zi) starts the PDB server mspdbsrv.exe, which by default stays 10 minutes after the last compile.
        if (!std::getenv("_MSPDBSRV_")) aiverse::build::tc::setEnvVar("_MSPDBSRV_", "-shutdowntime 30");
        mustRun("cmake --build " + quote(bdir) + " --target aiverse_client --config " + o.config + " -j " + std::to_string(o.jobs) +
                " -- /p:CL_MPCount=" + std::to_string(msvcCompileJobs(o)));
        // Only what the game runs with, as in the MinGW and Linux paths: build/<Config> also holds every engine .lib
        // (about 260 MB) and the exes of earlier game names built in the same tree.
        fs::path dir = bdir / o.config;
        fs::remove_all(out / g.exe);
        fs::create_directories(out / g.exe);
        copyFile(dir / (g.exe + ".exe"), out / g.exe / (g.exe + ".exe"));
        copyPluginRuntime(o, "windows", out / g.exe);
        copyFile(out / "THIRD_PARTY_NOTICES.txt", out / g.exe / "THIRD_PARTY_NOTICES.txt");
        placeContent(o, out / g.exe / "content");
        info("Готово: " + (out / g.exe / (g.exe + ".exe")).string());
        reportSize(o, "windows", out / g.exe);
        return;
    }
    // Cross-compile with MinGW-w64 if present (brew install mingw-w64 / apt install mingw-w64).
    std::string cxx;
    for (const char* c : {"x86_64-w64-mingw32-g++", "x86_64-w64-mingw32-clang++"}) if (!findTool(c).empty()) { cxx = c; break; }
    if (!cxx.empty()) {
        fs::path bdir = tempDir(o) / "build" / "windows-mingw";
        std::string cc = replaceAll(replaceAll(cxx, "g++", "gcc"), "clang++", "clang");
        fs::path tc = bdir / "mingw-toolchain.cmake";
        writeText(tc, "set(CMAKE_SYSTEM_NAME Windows)\nset(CMAKE_SYSTEM_PROCESSOR x86_64)\nset(CMAKE_C_COMPILER " + cc + ")\nset(CMAKE_CXX_COMPILER " + cxx +
                      ")\nset(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)\nset(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)\n"
                      "set(CMAKE_EXE_LINKER_FLAGS_INIT \"-static -static-libgcc -static-libstdc++\")\n");
        step("Windows: иконка");
        aiverse::build::brandWindows(branding(g, o), bdir / "gen", info);
        step("Windows: кросс-компиляция (" + cxx + ")");
        std::string gen_ = findTool("ninja").empty() ? "" : " -G Ninja";
        mustRun("cmake -S " + quote(o.engine) + " -B " + quote(bdir) + gen_ + " -DCMAKE_TOOLCHAIN_FILE=" + quote(tc) + cmakeVars(g, o, gameContent(o), bdir / "gen") + packVar(o) + pluginsVar(o, "windows", bdir / "gen"));
        mustRun("cmake --build " + quote(bdir) + " --target aiverse_client -j " + std::to_string(o.jobs));
        fs::remove_all(out / g.exe);
        fs::create_directories(out / g.exe);
        copyFile(bdir / (g.exe + ".exe"), out / g.exe / (g.exe + ".exe"));
        copyPluginRuntime(o, "windows", out / g.exe);
        copyFile(out / "THIRD_PARTY_NOTICES.txt", out / g.exe / "THIRD_PARTY_NOTICES.txt");
        placeContent(o, out / g.exe / "content");
        info("Готово: " + (out / g.exe / (g.exe + ".exe")).string());
        reportSize(o, "windows", out / g.exe);
        return;
    }
    step("Windows: экспорт исходников (компилятор для Windows не найден)");
    fs::path src = out / (g.exe + "-src");
    fs::remove_all(src);
    exportSources(o, src);
    aiverse::build::writePluginsCMake(pluginsFor(o, "windows"), src);
    placeContent(o, src / "content");
    aiverse::build::brandWindows(branding(g, o), src / "gen", info);
    std::string splashBg = aiverse::build::splashBackgroundHex(o.gameJson);
    std::string packArg = o.pack ? " -DAIVERSE_CONTENT_PACK=%~dp0content\\content.rpak" : "";
    writeText(src / "build.bat",
              "@echo off\r\nsetlocal\r\nrem Requires Visual Studio 2022 (Desktop C++) and CMake.\r\n"
              "cmake -S . -B build -A x64 \"-DCMAKE_VS_GLOBALS=UseMultiToolTask=true;EnforceProcessCountAcrossBuilds=true\" -DAIVERSE_CONTENT_DIR=%~dp0content -DAIVERSE_GAME_NAME=\"" + g.name + "\" -DAIVERSE_GAME_ID=" + g.id +
              " -DAIVERSE_GAME_EXECUTABLE=" + g.exe + packArg + " -DAIVERSE_GEN_DIR=%~dp0gen" +
              (splashBg.empty() ? std::string() : " -DAIVERSE_SPLASH_BACKGROUND=" + splashBg) + " -DAIVERSE_BUILD_EDITOR=OFF -DAIVERSE_BUILD_STUDIO_HTML5=OFF -DAIVERSE_BUILD_TOOLS=OFF -DAIVERSE_BUILD_TESTS=OFF -DAIVERSE_BUILD_HEADLESS=OFF -DAIVERSE_BUILD_SERVER=OFF -DAIVERSE_BUILD_FPS_CLIENT=OFF" + engineModuleVars(o) + bridgeVars(o) + " || exit /b 1\r\n"
              // The target machine is unknown here: cap parallel cl.exe at half its logical processors.
              "set MSBUILDDISABLENODEREUSE=1\r\n"
              "if not defined _MSPDBSRV_ set _MSPDBSRV_=-shutdowntime 30\r\n"
              "set /a CL_JOBS=%NUMBER_OF_PROCESSORS%/2\r\n"
              "if %CL_JOBS% LSS 1 set CL_JOBS=1\r\n"
              "cmake --build build --target aiverse_client --config " + o.config + " -j %NUMBER_OF_PROCESSORS% -- /p:CL_MPCount=%CL_JOBS% || exit /b 1\r\n"
              "echo Done: build\\" + o.config + "\\" + g.exe + ".exe\r\n");
    info("Исходники: " + src.string() + " — на Windows запустите build.bat.");
    info("Или установите кросс-компилятор: brew install mingw-w64");
}

void buildLinux(const Game& g, Options& o) {
    if (std::string(kHost) != "linux") { info("Linux-сборка выполняется на Linux — пропускаю"); return; }
    fs::path out = o.out / "linux", bdir = tempDir(o) / "build" / "linux";
    step("Linux: сборка");
    std::string gen_ = findTool("ninja").empty() ? "" : " -G Ninja";
    mustRun("cmake -S " + quote(o.engine) + " -B " + quote(bdir) + gen_ + cmakeVars(g, o, gameContent(o), {}) + packVar(o) + pluginsVar(o, "linux", bdir / "gen"));
    mustRun("cmake --build " + quote(bdir) + " --target aiverse_client -j " + std::to_string(o.jobs));
    fs::remove_all(out / g.exe);
    fs::create_directories(out / g.exe);
    copyFile(bdir / g.exe, out / g.exe / g.exe);
    copyPluginRuntime(o, "linux", out / g.exe);
    copyFile(out / "THIRD_PARTY_NOTICES.txt", out / g.exe / "THIRD_PARTY_NOTICES.txt");
    placeContent(o, out / g.exe / "content");
    aiverse::build::brandLinux(branding(g, o), out / g.exe, info);   // share/icons/hicolor + share/applications/<exe>.desktop
    info("Готово: " + (out / g.exe / g.exe).string());
    reportSize(o, "linux", out / g.exe);
}

void usage() {
    std::cout << "usage: aiversebuild --project <project dir or .aiverse> --target <macos|ios|android|web|windows|linux|all>\n"
                 "                [--engine <dir>] [--out <dir>] [--config Debug|Release] [--generate-only] [--team <AppleTeamID>] [--jobs N]\n"
                 "                [--bridge-origin HTTPS_ORIGIN --bridge-build SHA --bridge-project HASH [--bridge-ca CA.pem]] (Debug only)\n"
                 "                [--markup]  (Debug build with MARKUP Send to Agent: the bridge profile of tools/agent_bridge/run_bridge.py)\n"
                 "                [--bridge-home DIR]  (the bridge home of run_bridge.py --home; default $AIVERSE_BRIDGE_HOME or ~/.aiverse/agent-bridge)\n"
                 "                [--markup-release]  (MARKUP, LivePatch and the bridge client also in Release: testers only, never with protection; game.json markup.release)\n"
                 "                [--ar] [--ar-probe]  (phone AR, game.json xr.ar: iOS ARKit; Android ARCore, needs ARCORE_SDK_DIR = arcore-android-sdk clone;\n"
                 "                                      --ar-probe logs AR tracking/planes to the console / logcat aiverse-ar)\n"
                 "                [--no-pack] [--pack-level 1..22] [--no-atlas] [--audio auto|off|desktop|mobile|web]\n"
                 "                [--shader-warmup all|visible|after-first-frame]  (web: shader links before the first map frame)\n"
              "                [--plugins name,name]   (native plugins; default: game.json \"plugins\")\n"
                 "                [--split | --no-split] [--chunk-size 8MB] [--base-size 40MB] [--total-size 1GB] [--fill-base]\n"
                 "                [--portable-paths]  (no source/build/home paths in binaries: release packages; env AIVERSE_PORTABLE_PATHS=ON)\n"
                 "                [--numeric-mode deterministic|float]  (simulation numbers; default game.json simulation.numericMode, else float)\n"
                 "                [--estimate]  (content pack + size-report.json per target only, for the editor)\n"
                 "                [--check-engine-modules]  (show selected optional client modules without building)\n"
                 "                [--install]  (android: adb install -r on the connected phone and start it; with --markup it pairs with the Agent Bridge by itself;\n"
                 "                              ios with --team: signed device build, devicectl install and start; without --install ios builds only the simulator)\n"
                 "                [--install-missing]  (install missing toolchains into ~/.aiverse/toolchains first)\n"
                 "                [--precompile-metal]  (macOS: offline Metal libraries + pipeline archive; Metal Toolchain, GUI)\n"
                 "       aiversebuild --project <dir> --migrate [--dry-run] [--json]  (bring a 4.x project to format 5, docs/api-versioning.md)\n"
                 "       aiversebuild --version [--json]  (engine version and API version)\n"
                 "       aiversebuild --check-toolchain <target> [--json]\n"
                 "       aiversebuild --install-toolchain <target|emsdk|cmake|jdk|android-sdk|android-ndk|android-cmake|gradle|xcode-clt>\n";
}

// What the target needs; installs it with --install-missing. false: missing (already reported).
bool ensureToolchain(const std::string& target, const Options& o) {
    if (o.generateOnly && target == "android") return true;   // a Gradle project needs no SDK
    const aiverse::build::ToolEnv env = aiverse::build::ToolEnv::current();
    aiverse::build::ToolchainStatus st = aiverse::build::checkToolchain(target, env);
    aiverse::build::applyToolchainEnv(st);
    if (!st.hostSupported || st.ok()) return true;
    if (o.installMissing) {
        step("Установка недостающих инструментов для " + target);
        std::string err = aiverse::build::installToolchain(target, env, info);
        st = aiverse::build::checkToolchain(target, env);
        aiverse::build::applyToolchainEnv(st);
        if (st.ok()) return true;
        if (!err.empty()) { std::stringstream ss(err); for (std::string l; std::getline(ss, l);) info("ОШИБКА: " + l); }
    }
    step("Не хватает инструментов для " + target);
    std::stringstream ss(st.table());
    for (std::string l; std::getline(ss, l);) info(l);
    std::string names;
    for (auto& id : st.missing()) names += (names.empty() ? "" : ", ") + st.find(id)->name;
    std::cout << "ОШИБКА: для сборки " << target << " не хватает: " << names << ".\n"
              << "  Установить автоматически (в " << aiverse::build::toolchainsDir(env).string() << "): aiversebuild --install-toolchain " << target
              << "  или сборка с --install-missing\n"
              << aiverse::build::machineLine(st) << std::endl;
    return false;
}

} // namespace

int main(int argc, char** argv) {
    Options o;
    o.engine = aiverse::platform::resolveEngineDir(AIVERSE_SOURCE_DIR, argc > 0 ? argv[0] : nullptr);
    std::string checkTarget, installWhat;
    bool json = false, migrate = false, dryRun = false, version = false;
    if (const char* e = std::getenv("AIVERSE_PORTABLE_PATHS")) {
        const std::string v = e;
        o.portablePaths = v == "1" || v == "ON" || v == "on" || v == "true" || v == "TRUE" || v == "YES" || v == "yes";
    }
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { if (i + 1 >= argc) { usage(); std::exit(2); } return argv[++i]; };
        if (a == "--project") o.project = next();
        else if (a == "--engine") o.engine = next();
        else if (a == "--out") o.out = next();
        else if (a == "--target") o.target = next();
        else if (a == "--config") o.config = next();
        else if (a == "--shader-warmup") o.shaderWarmup = next();
        else if (a == "--bridge-origin") o.bridgeOrigin = next();
        else if (a == "--bridge-build") o.bridgeBuild = next();
        else if (a == "--bridge-project") o.bridgeProject = next();
        else if (a == "--bridge-ca") o.bridgeCa = next();
        else if (a == "--markup") o.markup = true;
        else if (a == "--markup-release") o.markupRelease = true;
        else if (a == "--ar") o.ar = true;
        else if (a == "--ar-probe") o.ar = o.arProbe = true;
        else if (a == "--bridge-home") o.bridgeHome = next();
        else if (a == "--team") o.team = next();
        else if (a == "--jobs") { o.jobs = unsigned(std::atoi(next().c_str())); o.jobsGiven = true; }
        else if (a == "--generate-only") o.generateOnly = true;
        else if (a == "--estimate") o.estimate = true;
        else if (a == "--check-engine-modules") o.checkEngineModules = true;
        else if (a == "--no-pack") o.pack = false;
        else if (a == "--pack-level") o.packLevel = std::atoi(next().c_str());
        else if (a == "--no-atlas") o.atlas = false;
        else if (a == "--plugins") o.plugins = next();
        else if (a == "--split") o.split = 1;
        else if (a == "--no-split") o.split = 0;
        else if (a == "--chunk-size") o.chunkSize = next();
        else if (a == "--base-size") o.baseSize = next();
        else if (a == "--total-size") o.totalSize = next();
        else if (a == "--fill-base") o.fillBase = 1;
        else if (a == "--audio") o.audio = next();
        else if (a == "--install-missing") o.installMissing = true;
        else if (a == "--install") o.install = true;
        else if (a == "--precompile-metal") o.precompileMetal = true;
        else if (a == "--protect") o.protect = true;
        else if (a == "--portable-paths") o.portablePaths = true;
        else if (a == "--numeric-mode") {
            o.numericMode = next();
            if (o.numericMode != "deterministic" && o.numericMode != "float") die("--numeric-mode must be deterministic or float");
        }
        else if (a == "--check-toolchain") checkTarget = next();
        else if (a == "--install-toolchain") installWhat = next();
        else if (a == "--json") json = true;
        else if (a == "--migrate") migrate = true;
        else if (a == "--dry-run") dryRun = true;
        else if (a == "--version") version = true;
        else if (a == "-h" || a == "--help") { usage(); return 0; }
        else { usage(); return 2; }
    }
    if (version) {   // build/api-version-policy: one API version for native ABI, Lua, MCP, plugins and projects
        if (json) {
            Json j = Json::object();
            j.set("engine", Json::string(AIVERSE_ENGINE_VERSION));
            j.set("apiVersion", Json::string(aiverse::kApiVersionString));
            j.set("projectFormat", Json::number(int64_t(aiverse::migrate::currentProjectFormat())));
            std::cout << j.dump(2) << std::endl;
        } else {
            std::cout << "AIVERSE " << AIVERSE_ENGINE_VERSION << " (API " << aiverse::kApiVersionString << ", project format "
                      << aiverse::migrate::currentProjectFormat() << ")" << std::endl;
        }
        return 0;
    }
    if (migrate) {   // build/project-migrate-5: same library as the MCP operation project_migrate
        if (o.project.empty()) { usage(); return 2; }
        const aiverse::migrate::MigrationReport rep = aiverse::migrate::migrateProject(o.project, dryRun, AIVERSE_ENGINE_VERSION);
        if (json) std::cout << rep.toJson().dump(2) << std::endl;
        else std::cout << rep.text();
        return rep.errors.empty() ? 0 : 1;
    }
    if (!checkTarget.empty()) {
        const aiverse::build::ToolEnv env = aiverse::build::ToolEnv::current();
        aiverse::build::ToolchainStatus st = aiverse::build::checkToolchain(checkTarget, env);
        if (json) {
            Json j = st.toJson();
            j.set("toolchainsDir", Json::string(aiverse::build::toolchainsDir(env).string()));
            std::cout << j.dump(2) << std::endl;
            return 0;
        }
        std::cout << st.table() << "каталог установки: " << aiverse::build::toolchainsDir(env).string() << std::endl;
        if (!st.ok()) std::cout << aiverse::build::machineLine(st) << std::endl;
        return st.ok() ? 0 : aiverse::build::kExitMissingToolchain;
    }
    if (!installWhat.empty()) {
        std::string err = aiverse::build::installToolchain(installWhat, aiverse::build::ToolEnv::current(), info);
        if (err.empty()) { std::cout << "\nУстановка завершена." << std::endl; return 0; }
        std::stringstream ss(err);
        for (std::string l; std::getline(ss, l);) std::cout << "ОШИБКА: " << l << std::endl;
        return 1;
    }
    if (o.project.empty() || o.target.empty()) { usage(); return 2; }
    std::error_code ec;
    // --project takes the folder, its game.json or its .aiverse / legacy .rtsproj (the file the editor opens)
    if (fs::is_regular_file(o.project, ec) && (o.project.extension() == ".aiverse" || o.project.extension() == ".rtsproj" || o.project.filename() == "game.json"))
        o.project = fs::absolute(o.project, ec).parent_path();
    o.project = fs::canonical(o.project, ec);
    if (ec) die("папка проекта не найдена");
    o.engine = fs::canonical(o.engine, ec);
    if (ec || !fs::exists(o.engine / "engine" / "core" / "Fixed.h")) die("папка движка не найдена: " + o.engine.string());
    if (o.out.empty()) o.out = o.project / "Builds";   // inside the project (like Unity); never packed
    try {   // Studio's "MARKUP in Release" checkbox (game.json "markup.release"); read before the bridge checks
        if (Json::parseFile((o.project / "game.json").string())["markup"].getBool("release", false)) o.markupRelease = true;
        if (Json::parseFile((o.project / "game.json").string())["xr"].getBool("ar", false)) o.ar = true;
    } catch (const std::exception&) {}   // game.json errors are reported below
    if (o.markupRelease && o.config == "Release") {
        std::cout << "\033[1;31m  ВНИМАНИЕ: MARKUP в Release-сборке. В игре есть MARKUP, LivePatch (живые правки идущей игры)"
                     " и клиент Agent Bridge. Только для тестеров: не публикуйте эту сборку в магазинах и не"
                     " совмещайте с защищённой сборкой.\033[0m" << std::endl;
    }
    o.out = fs::absolute(o.out);
    if (o.markup) {
        // MARKUP is a Debug-only development tool: never compiled into Release.
        if (o.config != "Debug" && !o.markupRelease)
            die("--markup builds Debug only (MARKUP and the Agent Bridge stay out of Release): add --config Debug, or turn on \"MARKUP in Release\" (--markup-release / game.json markup.release)");
        fs::path home;
        if (!o.bridgeHome.empty()) home = o.bridgeHome;
        else if (const char* h = std::getenv("AIVERSE_BRIDGE_HOME"); h && *h) home = h;
#if defined(_WIN32)
        else if (const char* u = std::getenv("USERPROFILE")) home = fs::path(u) / ".aiverse" / "agent-bridge";
#else
        else if (const char* u = std::getenv("HOME")) home = fs::path(u) / ".aiverse" / "agent-bridge";
#endif
        o.bridgeHome = home;   // --install hands the pairing code over with the same bridge home
        Json prof;
        try { prof = Json::parseFile((home / "build.json").string()); }
        catch (const std::exception&) { die("--markup: no Agent Bridge profile in the bridge home; start the bridge first (tools/agent_bridge/run_bridge.py start --project <game>). A bridge started with run_bridge.py --home DIR: pass --bridge-home DIR or set AIVERSE_BRIDGE_HOME=DIR"); }
        if (o.bridgeOrigin.empty()) o.bridgeOrigin = prof.getStr("origin");
        if (o.bridgeBuild.empty()) o.bridgeBuild = prof.getStr("build");
        if (o.bridgeProject.empty()) o.bridgeProject = prof.getStr("project");
        if (o.bridgeCa.empty() && !prof.getStr("ca").empty()) o.bridgeCa = prof.getStr("ca");
        std::cout << "  MARKUP: Debug build with Send to Agent via " << o.bridgeOrigin << std::endl;
    }
    if (!o.bridgeCa.empty()) {
        std::error_code cec;
        const auto size = fs::file_size(o.bridgeCa, cec);
        if (cec || size == 0 || size > 16384 || o.bridgeOrigin.empty() ||
            readText(o.bridgeCa).rfind("-----BEGIN CERTIFICATE-----", 0) != 0)
            die("--bridge-ca: a PEM CA certificate (<=16 KiB) together with --bridge-origin is required");
    }
    if(!o.bridgeOrigin.empty()||!o.bridgeBuild.empty()||!o.bridgeProject.empty()) {
        if((o.config!="Debug"&&!o.markupRelease)||
           o.bridgeOrigin.size()>253||
           !std::regex_match(o.bridgeOrigin,std::regex("https://[A-Za-z0-9][A-Za-z0-9.-]*(:[0-9]{1,5})?"))||
           !std::regex_match(o.bridgeBuild,std::regex("[0-9a-f]{40}"))||
           !std::regex_match(o.bridgeProject,std::regex("[0-9a-f]{64}")))
            die("Agent Bridge requires Debug (or MARKUP in Release), HTTPS origin, build SHA and project hash");
    }
    if (o.config != "Debug" && o.config != "Release") die("--config должен быть Debug или Release");
    {   // intermediates moved to <out>/.temp: drop the old visible ones (caches written by earlier aiversebuild)
        std::error_code ec;
        for (const char* old : {"_build", "_pack", "_audio", "_estimate"})
            if (fs::is_directory(o.out / old, ec)) { removeTree(o.out / old, ec); std::cout << "  убран старый промежуточный каталог " << (o.out / old).string() << std::endl; }
        fs::create_directories(tempDir(o), ec);
#if defined(_WIN32)
        SetFileAttributesW(tempDir(o).wstring().c_str(), GetFileAttributesW(tempDir(o).wstring().c_str()) | FILE_ATTRIBUTE_HIDDEN);   // dot folders aren't hidden by Explorer
#endif
    }

    Game g;
    try {
        Json m = Json::parseFile((o.project / "game.json").string());
        o.gameJson = m;
        g.name = m.getStr("name", g.name);
        g.id = m.getStr("id", g.id);
        g.version = m.getStr("version", g.version);
        g.build = int(m.getInt("build", 1));
        g.orientation = m.getStr("orientation", g.orientation);
        g.icon = m.getStr("icon", "icon.png");
        if (o.team.empty()) o.team = m.getStr("appleTeamId", "");
        if (!o.packLevel) o.packLevel = int(m["packaging"]["level"].integer(0));   // Build window setting
    } catch (const std::exception& e) {
        die(std::string("game.json: ") + e.what());
    }
    // Lockstep multiplayer needs the deterministic numeric mode, named explicitly (engine/net/lockstep/Lockstep.h).
    if (o.config == "Release") {
        const auto report = aiverse::licenses::audit(o.project, true);
        if (report.getBool("blocked")) die("asset-licenses.json " + report["issues"].dump(-1));
        if (!report.getBool("ok")) info("asset-licenses.json " + report["issues"].dump(-1));
    }
    if (const auto mp = aiverse::net::lockstep::checkProjectMultiplayer(o.gameJson); !mp.ok()) die("game.json: " + mp.error);
    else if (o.numericMode.empty()) o.numericMode = aiverse::numericModeName(mp.numericMode);
    else if (mp.mode == aiverse::net::lockstep::MultiplayerMode::Lockstep && o.numericMode != "deterministic")
        die("--numeric-mode float: game.json multiplayer.mode \"lockstep\" needs the deterministic numeric mode");

    // Protected build: generate the key material up front so the pack seal and the native build
    // (protectVar / cmakeVars) use the same one. Release only.
    if (protectionOn(o)) {
        if (o.config == "Debug") {
            if (o.protect) die("--protect: защищённая сборка только для Release (Debug — LivePatch / Agent Bridge / MARKUP); соберите с --config Release");
            o.protectSkip = true;
            info("защита из game.json не применяется: Debug-сборки не защищаются (только Release)");
        } else {
            if (markupReleaseOn(o))
                die("защищённая сборка несовместима с \"MARKUP в Release\": MARKUP, LivePatch и Agent Bridge открывают живые правки игры. Выключите одно из двух (game.json markup.release или protection.encryptAssets)");
            const std::string ks = keySourceOf(o);
            if (ks != "derived" && ks != "server") die("protection.keySource: ожидается \"derived\" (офлайн) или \"server\" (онлайн), получено \"" + ks + "\"");
            // A protected game reads only its own encrypted pack (no loose files), so it needs content.rpak.
            if (!o.pack) die("защищённая сборка: --no-pack несовместим с защитой (игра читает только свой зашифрованный content.rpak)");
            if (o.precompileMetal) die("защищённая сборка: --precompile-metal собирает с распакованным контентом и несовместим с защитой");
            protectedKey(o);   // eager: fills o.protectKey / keyReady
            o.keyLayout = aiverse::pack::randomKeyLayout();
            {
                const aiverse::pack::Key r = aiverse::pack::randomKey();
                std::memcpy(&o.obfSeed, r.data(), sizeof o.obfSeed);
                o.obfSeed &= 0x7fffffffffffffffull;
                if (!o.obfSeed) o.obfSeed = 1;
            }
            if (ks == "server") {
                const std::string url = keyServerOf(o);
                if (!validKeyServer(url))
                    die("protection.keyServer: нужен адрес https://… сервера ключей (http допустим только для localhost / 127.0.0.1), получено \"" + url + "\"");
                const aiverse::pack::Key a = aiverse::pack::randomKey(), b = aiverse::pack::randomKey();
                o.buildSecret = aiverse::pack::randomKey();
                std::memcpy(o.buildId.data(), a.data(), o.buildId.size());
                std::memcpy(o.grantNonce.data(), b.data(), o.grantNonce.size());
            }
            info("защищённая сборка включена (keySource: " + ks + (stripOn(o) ? ", символы срезаются" : ", символы не срезаются") + ")");
        }
    }
    g.exe = sanitize(g.name);
    for (char c : g.id) if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_')) die("id в game.json может содержать только латиницу, цифры, точки и _");
    if (serverKeyOn(o) && !o.estimate) writeKeyServerGrant(g, o);

    std::cout << "aiversebuild: " << g.name << " " << g.version << " (" << g.id << ")\n"
              << "  проект: " << o.project.string() << "\n  движок: " << o.engine.string() << "\n  вывод:  " << o.out.string()
              << "\n  хост:   " << kHost << ", конфигурация " << o.config << std::endl;
    if (o.checkEngineModules) {
        const auto targets = o.target == "all" ? std::vector<std::string>{"macos", "ios", "android", "web", "windows", "linux"}
                                                : std::vector<std::string>{o.target};
        for (const auto& target : targets) {
            o.profile = target;
            const std::string flags = engineModuleVars(o);
            std::cout << target << ": " << (flags.find("AIVERSE_BUILD_STRATA") == std::string::npos ? "legacy defaults" : flags) << '\n';
        }
        return 0;
    }
    if (o.estimate) { // editor Build window: only the content as it would ship, per target
        std::vector<std::string> ts = o.target == "all" ? std::vector<std::string>{"macos", "ios", "android", "web", "windows", "linux"} : std::vector<std::string>{o.target};
        for (auto& t : ts) {
            o.profile = t;
            fs::path pack = contentPack(o);
            std::error_code e2;
            fs::create_directories(o.out / t, e2);
            aiverse::pack::copyFileReplace(pack.parent_path() / "size-report.json", o.out / t / "size-report.json", e2);
            std::cout << "оценка " << t << ": " << (o.out / t / "size-report.json").string() << std::endl;
        }
        return 0;
    }
    try {
    aiverse::build::collectProjectNotices(o.project, o.out, tempDir(o) / "project-notices.txt");
    std::vector<std::string> targets;
    if (o.target == "all") targets = {"macos", "ios", "android", "web", "windows", "linux"};
    else targets = {o.target};
    std::vector<std::string> missing;
    for (auto& t : targets) {
        o.profile = t;
        if (!ensureToolchain(t, o)) { missing.push_back(t); continue; }
        const auto noticePlugins = pluginsFor(o, t);
        const auto pluginNotices = aiverse::build::writePluginNotices(noticePlugins, tempDir(o) / "notices" / t);
        std::string toolchainNotices;
        if (t == "android") {
            const fs::path ndk = androidSdk() / "ndk" / newestSubdir(androidSdk() / "ndk");
            for (const char* name : {"NOTICE", "NOTICE.toolchain"}) if (fs::exists(ndk / name)) {
                if (!toolchainNotices.empty()) toolchainNotices += ";";
                toolchainNotices += (ndk / name).string();
            }
        }
        mustRun("cmake -DAIVERSE_NOTICE_ROOT=" + quote(o.engine) +
                " -DAIVERSE_NOTICE_OUTPUT=" + quote(o.out / t / "THIRD_PARTY_NOTICES.txt") +
                " -DAIVERSE_PROJECT_NOTICES=" + quote(tempDir(o) / "project-notices.txt") +
                " -DAIVERSE_PLUGIN_NOTICES=" + quote(pluginNotices) +
                " -DAIVERSE_TOOLCHAIN_NOTICES=" + quote(toolchainNotices) +
                " -P " + quote(o.engine / "platform" / "cmake" / "GenerateNotices.cmake"));
        if (t == "macos") buildMac(g, o);
        else if (t == "ios") buildIOS(g, o);
        else if (t == "android") buildAndroid(g, o);
        else if (t == "web") buildWeb(g, o);
        else if (t == "windows") buildWindows(g, o);
        else if (t == "linux") buildLinux(g, o);
        else die("неизвестная платформа: " + t);
    }
    if (!missing.empty()) {
        std::string list;
        for (auto& t : missing) list += " " + t;
        std::cout << "\nСборка НЕ завершена: не хватает инструментов для" << list << std::endl;
        return aiverse::build::kExitMissingToolchain;
    }
    std::cout << "\nСборка завершена." << std::endl;
    } catch (const std::exception& e) { die(e.what()); }
    return 0;
}
