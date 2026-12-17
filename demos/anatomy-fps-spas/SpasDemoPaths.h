#pragma once
// Runtime asset and preset path resolution for the SPAS-12 anatomy FPS demo.

#include "engine/platform/EngineDir.h"
#include "engine/platform/Platform.h"
#include <filesystem>
#include <string>

namespace aiverse::demo::anatomy_fps {

inline std::string resolveRelativeDir(int argc,
                                      char** argv,
                                      const char* cliFlag,
                                      const char* exeAdjacentSubdir,
                                      const char* repoRelativeSubdir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (cliFlag) {
        for (int i = 1; i + 1 < argc; ++i) {
            if (std::string(argv[i]) == cliFlag && fs::is_directory(argv[i + 1], ec)) {
                return argv[i + 1];
            }
        }
    }
    const fs::path exeDir = platform::hostExecutablePath(argc > 0 ? argv[0] : "").parent_path();
    if (!exeDir.empty() && exeAdjacentSubdir) {
        const fs::path nextToExe = exeDir / exeAdjacentSubdir;
        if (fs::is_directory(nextToExe, ec)) {
            return nextToExe.string();
        }
    }
    const fs::path rel(repoRelativeSubdir);
    if (fs::is_directory(rel, ec)) {
        return rel.string();
    }
    const std::string engineDir = platform::resolveEngineDir("", argc > 0 ? argv[0] : "");
    if (!engineDir.empty()) {
        const fs::path candidate = fs::path(engineDir) / rel;
        if (fs::is_directory(candidate, ec)) {
            return candidate.string();
        }
    }
    return {};
}

inline std::string resolveRelativeFile(int argc,
                                       char** argv,
                                       const char* cliFlag,
                                       const char* exeAdjacentSubpath,
                                       const char* repoRelativeSubpath) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (cliFlag) {
        for (int i = 1; i + 1 < argc; ++i) {
            if (std::string(argv[i]) == cliFlag && fs::is_regular_file(argv[i + 1], ec)) {
                return argv[i + 1];
            }
        }
    }
    const fs::path exeDir = platform::hostExecutablePath(argc > 0 ? argv[0] : "").parent_path();
    if (!exeDir.empty() && exeAdjacentSubpath) {
        const fs::path nextToExe = exeDir / exeAdjacentSubpath;
        if (fs::is_regular_file(nextToExe, ec)) {
            return nextToExe.string();
        }
    }
    const fs::path rel(repoRelativeSubpath);
    if (fs::is_regular_file(rel, ec)) {
        return rel.string();
    }
    const std::string engineDir = platform::resolveEngineDir("", argc > 0 ? argv[0] : "");
    if (!engineDir.empty()) {
        const fs::path candidate = fs::path(engineDir) / rel;
        if (fs::is_regular_file(candidate, ec)) {
            return candidate.string();
        }
    }
    return {};
}

inline std::string resolveUiFont(int argc, char** argv) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path exeDir = platform::hostExecutablePath(argc > 0 ? argv[0] : "").parent_path();
    if (!exeDir.empty() && fs::is_regular_file(exeDir / "ui.ttf", ec)) {
        return (exeDir / "ui.ttf").string();
    }
    const fs::path rel("engine/assets/fonts/ui.ttf");
    if (fs::is_regular_file(rel, ec)) {
        return rel.string();
    }
    const std::string engineDir = platform::resolveEngineDir("", argc > 0 ? argv[0] : "");
    if (!engineDir.empty() && fs::is_regular_file(fs::path(engineDir) / rel, ec)) {
        return (fs::path(engineDir) / rel).string();
    }
    return {};
}

} // namespace aiverse::demo::anatomy_fps
