// GPU-TWIN: exempt — project metadata and file I/O.
// SIMD: exempt — validation and incremental I/O through the existing digest owner.
#pragma once
#include "Json.h"
#include "Sha256.h"
#include <filesystem>
#include <fstream>
#include <set>

namespace aiverse::licenses {
namespace fs = std::filesystem;

inline std::string digest(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    data::Sha256 hash;
    char buffer[32768];
    while (input) {
        input.read(buffer, sizeof(buffer));
        hash.update(buffer, size_t(input.gcount()));
    }
    if (!input.eof() || input.bad()) return {};
    std::string hex;
    for (auto byte : hash.finish()) {
        constexpr char digits[] = "0123456789abcdef";
        hex += digits[byte >> 4];
        hex += digits[byte & 15];
    }
    return hex;
}

inline bool validText(const std::string& value) {
    return value.size() <= 1024 && value.find_first_not_of(" \t\r\n") != std::string::npos &&
           value.find_first_of("\r\n") == std::string::npos && value.find('\0') == std::string::npos;
}

// Untracked projects remain compatible. Strict ledgers require FLiTo directory coverage.
inline Json audit(const fs::path& root, bool verifyBytes) {
    Json result = Json::object(), issues = Json::array();
    auto fail = [&](const std::string& issue) {
        if (issues.size() < 50) issues.push(Json::string(issue));
    };
    std::set<std::string> paths;
    bool enforce = false, denied = false;
    try {
        const auto ledger = root / "asset-licenses.json";
        if (fs::is_symlink(ledger)) { fail("Ledger cannot be a symbolic link"); denied = true; }
        else if (fs::exists(ledger)) {
            if (!fs::is_regular_file(ledger) || fs::file_size(ledger) > 4 * 1024 * 1024)
                throw std::runtime_error("invalid ledger");
            const auto doc = Json::parseFile(ledger.string());
            enforce = doc.getBool("enforce");
            if (doc.has("enforce") && doc["enforce"].type() != Json::Type::Bool) {
                fail("Invalid ledger enforcement option");
                denied = true;
            }
            if (doc.getInt("schema") != 1 || !doc["assets"].isArray()) fail("Expected schema 1 and assets array");
            for (const auto& entry : doc["assets"].items()) {
                if (entry.getStr("commercial") == "denied" || entry["model"].getStr("commercial") == "denied")
                    denied = true;
                const auto path = entry.getStr("path");
                const fs::path file(std::u8string(path.begin(), path.end()));
                if (!validText(path) || path.find_first_of("\\:") != std::string::npos ||
                    file.has_root_path() || file.lexically_normal() != file || path.find("//") != std::string::npos ||
                    *file.begin() == ".." || !paths.insert(path).second) {
                    fail("Unsafe or duplicate asset path");
                    continue;
                }
                auto current = root;
                bool link = false;
                for (const auto& part : file) {
                    current /= part;
                    if (fs::is_symlink(current)) { link = true; break; }
                }
                if (link || !fs::is_regular_file(current)) {
                    fail(path + " missing or linked file");
                    continue;
                }
                for (const auto* key : {"author", "license", "source", "evidence"})
                    if (!validText(entry.getStr(key))) fail(path + " missing " + key);
                if (entry.getStr("commercial") != "approved") fail(path + " requires commercial review");
                const auto hash = entry.getStr("sha256");
                if (hash.size() != 64 || hash.find_first_not_of("0123456789abcdef") != std::string::npos ||
                    (verifyBytes && digest(current) != hash)) fail(path + " invalid or changed digest");
                const auto& model = entry["model"];
                const bool flito = path.rfind("models/flito/", 0) == 0 || model.getStr("id") == "apple/FLiTo";
                if (flito || entry.has("model")) {
                    for (const auto* key : {"id", "author", "source", "license", "evidence"})
                        if (!validText(model.getStr(key))) fail(path + " missing model " + key);
                    if (model.getStr("commercial") != "approved") fail(path + " model rights pending");
                    if (flito && (model.getStr("id") != "apple/FLiTo" ||
                                  model.getStr("license") != "separate-grant"))
                        fail(path + " FLiTo needs a separate grant for product use");
                }
            }
        }
        const auto models = root / "models", folder = models / "flito";
        if (!enforce) { /* Opt-in directory coverage only. */ }
        else if (fs::is_symlink(models) || fs::is_symlink(folder)) {
            if (fs::is_symlink(folder) || fs::exists(folder)) fail("Linked FLiTo folder");
        } else if (fs::exists(folder)) {
            for (const auto& item : fs::directory_iterator(folder)) {
                if (item.is_symlink() || !item.is_regular_file() ||
                    !paths.count("models/flito/" + item.path().filename().string()))
                    fail("Unregistered FLiTo export or unexpected subfolder");
            }
        }
    } catch (const std::exception&) {
        denied = true;
        fail("Cannot read asset licence metadata or files");
    }
    result.set("blocked", Json::fromBool(denied || (enforce && issues.size() != 0)));
    result.set("count", Json::number(int64_t(paths.size())));
    result.set("ok", Json::fromBool(issues.size() == 0));
    result.set("issues", std::move(issues));
    return result;
}
} // namespace aiverse::licenses
