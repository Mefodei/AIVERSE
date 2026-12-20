#include "ModelingOps.h"
#include "BrandingOps.h"
#include "engine/pack/Sha256.h"
#include "tools/terrain/PhotoFoliage.h"
#include "tools/branding/BrandImage.h"
#include <aiverselib/modeling/ImageMatch.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <regex>

namespace aiverse::editor {
namespace {
namespace fs = std::filesystem;
using namespace terrain_export;

void check(bool valid, const char* message) {
    if (!valid) throw std::invalid_argument(message);
}

std::string readAsset(const fs::path& root, const std::string& path, size_t limit) {
    check(path.size() <= 512 && path.starts_with("content/") &&
          path.find_first_of("\\:") == std::string::npos && path.find('\0') == std::string::npos,
          "Choose a PNG or JPEG in content.");
    auto file = root;
    for (const auto& part : fs::path(path)) {
        check(part != ".." && part != "." && !part.empty(), "Invalid image path.");
        file /= part;
        check(!fs::is_symlink(file), "Linked image paths are unsupported.");
    }
    check(fs::is_regular_file(file), "Image unavailable.");
    const auto size = fs::file_size(file);
    check(size > 0 && size <= limit, "Empty or oversized plant asset.");
    std::ifstream input(file, std::ios::binary);
    std::string bytes(size, '\0');
    check(bool(input.read(bytes.data(), std::streamsize(size))) && input.peek() == EOF, "Cannot read photo.");
    return bytes;
}

int option(const Json& p, const char* key, int fallback, int minimum = 1) {
    if (!p.has(key)) return fallback;
    const auto value = p[key].toDouble();
    check(p[key].isNumber() && value >= minimum && value <= 2048 && value == std::floor(value), "Invalid integer setting.");
    return int(value);
}

std::string digest(const std::string& data) {
    const auto hash = pack::sha256(data.data(), data.size());
    return pack::toHex(hash.data(), hash.size());
}

Json addType(Workspace& ws, const std::string& id, const std::string& model, const Json& plant) {
    auto type = Json::parse(R"({"view":{}})");
    type.member("view").set("model", Json::string(model));
    auto args = Json::object();
    args.set("path", Json::string("types." + id));
    args.set("value", type);
    auto result = Json::object();
    result.set("id", Json::string(id));
    result.set("model", Json::string(model));
    result.set("plant", plant);
    result.set("summary", Json::string("Added plant " + id));
    const auto applied = ws.call("rules_set", args);
    return applied.has("error") ? applied : result;
}

// A copied pack stays in place. Resolve only its two fixed siblings, never paths from the catalog.
Json reuse(Workspace& ws, const fs::path& root, const std::string& source, const Json& p, bool preview) {
    const auto folder = source.substr(0, source.size() - std::string("plant.glb").size());
    const auto catalog = readAsset(root, folder + "catalog.json", 65536);
    auto plant = Json::parse(catalog)["plants"][size_t(0)];
    check(plant.getStr("kind") == "photo" && plant.getStr("file") == "plant.glb" &&
          plant.getStr("wind") == "plant.glb.wind.json", "Expected a photo foliage pack.");
    const auto glb = readAsset(root, source, 48 * 1024 * 1024);
    const auto wind = readAsset(root, source + ".wind.json", 65536);
    const auto revision = digest(glb) + digest(wind) + digest(catalog);
    if (!preview) {
        check(p.getStr("revision") == revision, "Plant pack changed. Preview again.");
    }
    std::vector<std::string> warnings;
    const auto model = render::loadModel("plant.glb", [&](const std::string& file, std::string& data) {
        if (file == "plant.glb") data = glb;
        else if (file == "plant.glb.wind.json") data = wind;
        else return false;
        return true;
    }, &warnings);
    check(model && warnings.empty() && model->meshes.size() == 3 && (model->materials.size() == 1 || model->materials.size() == 2) &&
          model->materials.front().shaderGraph, "Invalid plant mesh or wind rig.");
    const auto& mat = model->materials.front();
    check(mat.baseTex >= 0 && size_t(mat.baseTex) < model->images.size(), "Missing plant texture.");
    const auto& color = model->images[size_t(mat.baseTex)];
    check(color.width > 0 && color.width <= 2048 && color.height > 0 && color.height <= 2048 &&
          color.rgba.size() == size_t(color.width * color.height * 4), "Invalid plant texture.");
    auto triangles = Json::array();
    for (const auto& mesh : model->meshes) {
        check(mesh.primitives.size() == model->materials.size(), "Invalid plant LOD.");
        int64_t count = 0;
        for (const auto& part : mesh.primitives) count += part.indexCount / 3;
        triangles.push(Json::number(count));
    }
    plant.set("triangles", triangles);
    plant.set("textureWidth", Json::number(int64_t(color.width)));
    plant.set("textureHeight", Json::number(int64_t(color.height)));
    if (!preview) return addType(ws, p.getStr("id"), source, plant);
    atlas::Image image{color.width, color.height, color.rgba};
    if (std::max(image.width, image.height) > 320) image = branding::fitContain(image, 320, 320);
    auto result = Json::object();
    const auto png = modeling::encodeRgbaPng(image.rgba, image.width, image.height);
    result.set("image", Json::string("data:image/png;base64," + base64Encode(png)));
    result.set("revision", Json::string(revision));
    return result;
}

Json process(Workspace& ws, const Json& p, bool preview) {
    check(!ws.project.dir.empty(), "Open a project first.");
    const auto root = fs::canonical(fs::path(ws.project.dir));
    const auto id = p.getStr("id");
    if (!preview) {
        static const std::regex validId("^[a-zA-Z][a-zA-Z0-9_-]{0,47}$");
        check(std::regex_match(id, validId), "Use a letter followed by letters, digits, hyphens or underscores.");
        check(!ws.project.rulesJson["types"].has(id) && ws.project.rules.findType(id) < 0, "Type already exists.");
        check(!ws.project.rulesDirty, "Save pending rules edits before importing.");
    }
    const auto source = p.getStr("source");
    check(source.size() <= 512, "Plant path too long.");
    if (source.ends_with("/plant.glb")) return reuse(ws, root, source, p, preview);
    static const std::regex image(R"(^content/.+\.(png|jpe?g)$)", std::regex::icase);
    check(source.size() <= 512 && std::regex_match(source, image), "Choose a PNG, JPEG or plant.glb pack.");
    const auto bytes = readAsset(root, source, 16 * 1024 * 1024);
    PhotoFoliageSettings settings{option(p,"heightCm",70), option(p,"threshold",48),
                                  option(p,"textureSize",512), p.getStr("mask","auto"),
                                  option(p,"bloomPercent",0,0), option(p,"leanDegrees",0,-30)};
    const auto revision = digest(bytes) + "-" + settings.maskMode + "-" +
                          std::to_string(settings.threshold);
    auto result = Json::object();
    if (preview) {
        const auto png = previewPhotoFoliage(bytes, settings, 320, true);
        result.set("image", Json::string("data:image/png;base64," + base64Encode(png)));
        result.set("revision", Json::string(revision));
        return result;
    }
    check(p.getStr("revision") == revision, "Photo or mask changed. Preview again.");
    const std::string folder = "content/foliage/plant-" + id;
    const auto output = root / folder;
    check(!fs::is_symlink(output.parent_path()) && !fs::is_symlink(output) && !fs::exists(output),
          "Choose a new plant ID. Existing or linked folders cannot be used.");
    const auto asset = bakePhotoFoliage(bytes, settings);
    const auto model = folder + "/plant.glb";
    const auto plant = Json::parse(asset.catalog)["plants"][size_t(0)];
    publishPhotoFoliage(asset, output);
    // Project history owns the palette. Keep immutable model files available across undo/redo.
    const auto applied = addType(ws, id, model, plant);
    if (applied.has("error")) {
        std::error_code ec;
        for (const char* name : {"plant.glb","plant.glb.wind.json","catalog.json"}) fs::remove(output / name, ec);
        fs::remove(output, ec);
    }
    return applied;
}
} // namespace

void registerPhotoFoliageOps(Workspace& ws) {
    auto schema = Json::parse(R"({"type":"object","additionalProperties":false,"properties":{
        "source":{"type":"string"},"threshold":{"type":"integer","minimum":1,"maximum":255},
        "heightCm":{"type":"integer","minimum":1,"maximum":1000},
        "textureSize":{"type":"integer","enum":[256,512,1024,2048]},
        "bloomPercent":{"type":"integer","minimum":0,"maximum":90},
        "leanDegrees":{"type":"integer","minimum":-30,"maximum":30},
        "mask":{"type":"string","enum":["auto","alpha","color"]}},"required":["source"]})");
    const auto run = [&ws](const Json& p, bool preview) {
        try { return process(ws, p, preview); }
        catch (const fs::filesystem_error&) { throw std::runtime_error("Cannot access plant files in this project."); }
    };
    ws.registerOp({"terraweave_photo_preview", "Preview a content/ photo or copied plant.glb pack and get its revision.",
                   schema, [run](const Json& p) { return run(p, true); }});
    schema.member("properties").set("id", Json::parse(R"({"type":"string"})"));
    schema.member("properties").set("revision", Json::parse(R"({"type":"string"})"));
    schema.set("required", Json::parse(R"(["source","id","revision"])"));
    ws.registerOp({"terraweave_photo_import", "Bake the reviewed image into a new GLB pack and add its type to terrain_scatter. Undo via project history.",
                   schema, [run](const Json& p) { return run(p, false); }});
}
} // namespace aiverse::editor
