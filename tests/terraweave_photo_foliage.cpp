#include "tests/AlwaysCheck.h"
#include "tools/terrain/PhotoFoliage.h"
#include <aiverselib/modeling/ImageMatch.h>
#include <cmath>
#include <iostream>

using namespace aiverse;
using namespace aiverse::terrain_export;

namespace {
std::string fixture(bool alpha, bool plant = true) {
    constexpr int width = 32, height = 48;
    std::vector<uint8_t> pixels(width * height * 4, 255);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            auto* p = pixels.data() + (y * width + x) * 4;
            if (alpha) p[3] = 0;
            const bool crown = x >= 5 && x < 27 && y >= 4 && y < 21 && !(x == 12 && y == 9);
            const bool stem = x >= 9 && x < 13 && y >= 21 && y < 44;
            if (!plant || !(crown || stem || (x == 1 && y == 47))) continue;
            p[0] = 36;
            p[1] = uint8_t(100 + x * 4);
            p[2] = 28;
            p[3] = 255;
        }
    }
    return modeling::encodeRgbaPng(pixels, width, height);
}

void roundTrip(bool alpha) {
    const auto png = fixture(alpha);
    const auto preview = previewPhotoFoliage(png);
    render::Image review;
    AIVERSE_TEST_CHECK(render::decodeTextureGraphRaster(preview, 32 * 48, review));
    AIVERSE_TEST_CHECK(review.width == 32 && review.height == 48);
    AIVERSE_TEST_CHECK(review.rgba[3] == 0 && review.rgba[(9 * 32 + 12) * 4 + 3] == 0);
    AIVERSE_TEST_CHECK(review.rgba[(43 * 32 + 9) * 4 + 3] == 255);
    const auto pack = bakePhotoFoliage(png, {120, 48});
    AIVERSE_TEST_CHECK(pack.glb == bakePhotoFoliage(preview, {120, 48, 2048, "alpha"}).glb);
    AIVERSE_TEST_CHECK(pack.glb == bakePhotoFoliage(png, {120, 48}).glb);
    const auto catalog = Json::parse(pack.catalog);
    const auto& plant = catalog["plants"][size_t(0)];
    AIVERSE_TEST_CHECK(plant.getStr("mask") == (alpha ? "alpha" : "color"));
    AIVERSE_TEST_CHECK(plant.getInt("heightCm") == 120);
    const auto read = [&](const std::string& path, std::string& out) {
        if (path == plant.getStr("file")) out = pack.glb;
        else if (path == plant.getStr("wind")) out = pack.wind;
        else return false;
        return true;
    };
    std::vector<std::string> warnings;
    auto model = render::loadModel("plant.glb", read, &warnings);
    for (const auto& warning : warnings) std::cerr << warning << '\n';
    AIVERSE_TEST_CHECK(model && warnings.empty());
    AIVERSE_TEST_CHECK(model->meshes.size() == 3 && model->meshes[0].lods.size() == 2);
    AIVERSE_TEST_CHECK(model->meshes[0].lods[0].mesh == 1 && model->meshes[0].lods[1].mesh == 2);
    const auto& mat = model->materials.at(0);
    AIVERSE_TEST_CHECK(mat.alpha == render::AlphaMode::Mask && mat.doubleSided);
    AIVERSE_TEST_CHECK(mat.shaderGraph && mat.thinTransmission > 0);
    const auto& color = model->images.at(size_t(mat.baseTex));
    const auto& normals = model->images.at(size_t(mat.normalTex));
    AIVERSE_TEST_CHECK(color.width == 22 && color.height == 40);
    AIVERSE_TEST_CHECK(color.rgba.at(3) == 255 && color.rgba.at((5 * 22 + 7) * 4 + 3) == 0);
    AIVERSE_TEST_CHECK(color.rgba.at((39 * 22 + 4) * 4 + 3) == 255);
    AIVERSE_TEST_CHECK(normals.rgba.size() == color.rgba.size() && normals.rgba.at(4) < 127);
    uint32_t previous = 1000;
    for (size_t tier = 0; tier < model->meshes.size(); ++tier) {
        const auto& mesh = model->meshes[tier];
        AIVERSE_TEST_CHECK(std::abs(mesh.boundsMin.y) < .0001f && std::abs(mesh.boundsMax.y - 1.2f) < .0001f);
        const auto& p = mesh.primitives.at(0);
        AIVERSE_TEST_CHECK(p.indexCount > 0 && p.indexCount < previous);
        AIVERSE_TEST_CHECK(p.indexCount / 3 == plant["triangles"][tier].integer());
        previous = p.indexCount;
        for (uint32_t i = p.firstIndex; i < p.firstIndex + p.indexCount; i += 3) {
            const auto& a = model->vertices.at(model->indices.at(i));
            const auto& b = model->vertices.at(model->indices.at(i + 1));
            const auto& c = model->vertices.at(model->indices.at(i + 2));
            AIVERSE_TEST_CHECK(dot(cross(b.pos - a.pos, c.pos - a.pos), a.nrm) > 0);
        }
    }
    AIVERSE_TEST_CHECK(previous == 12);
    for (const auto& v : model->vertices) {
        AIVERSE_TEST_CHECK(v.uv.x >= 0 && v.uv.x <= 1 && v.uv.y >= 0 && v.uv.y <= 1);
        AIVERSE_TEST_CHECK(std::abs(v.pos.y - 1.2f * (1 - v.uv.y)) < .0001f);
        if (v.uv.y == 1.f) AIVERSE_TEST_CHECK((v.color >> 24) == 0);
        if (v.uv.y == 0.f) AIVERSE_TEST_CHECK((v.color >> 24) > 0);
        // Root is six pixels into the trimmed picture, away from the crown centre.
        const float radial = std::hypot(v.pos.x, v.pos.z);
        AIVERSE_TEST_CHECK(std::abs(radial - std::abs(v.uv.x * 22 - 6) * .03f) < .0001f);
    }
}

void textureBudget() {
    // A small correction below the automatic 1% alpha threshold.
    std::vector<uint8_t> pixels(512 * 320 * 4, 255);
    pixels[(24 * 512 + 24) * 4 + 3] = 0;
    const auto png = modeling::encodeRgbaPng(pixels, 512, 320);
    const auto full = bakePhotoFoliage(png, {70, 48, 2048, "alpha"});
    const auto small = bakePhotoFoliage(png, {70, 48, 256, "alpha"});
    AIVERSE_TEST_CHECK(full.wind == small.wind);
    const auto load = [](const PhotoFoliagePack& pack) {
        return render::loadModel("plant.glb", [&](const std::string& path, std::string& out) {
            if (path == "plant.glb") out = pack.glb;
            else if (path == "plant.glb.wind.json") out = pack.wind;
            else return false;
            return true;
        });
    };
    const auto a = load(full), b = load(small);
    AIVERSE_TEST_CHECK(a && b && a->indices == b->indices && a->vertices.size() == b->vertices.size());
    AIVERSE_TEST_CHECK(a->images.at(0).width == 512 && a->images.at(0).rgba.at((24 * 512 + 24) * 4 + 3) == 0);
    const auto& material = b->materials.at(0);
    for (int id : {material.baseTex, material.normalTex}) {
        const auto& image = b->images.at(size_t(id));
        if (image.width != 256 || image.height != 160)
            std::cerr << "Unexpected texture " << id << " size " << image.width << "x" << image.height << '\n';
        AIVERSE_TEST_CHECK(image.width == 256 && image.height == 160);
    }
    for (size_t i = 0; i < a->vertices.size(); ++i) {
        const auto& x = a->vertices[i];
        const auto& y = b->vertices[i];
        AIVERSE_TEST_CHECK(x.pos.x == y.pos.x && x.pos.y == y.pos.y && x.pos.z == y.pos.z);
        AIVERSE_TEST_CHECK(x.uv.x == y.uv.x && x.uv.y == y.uv.y && x.color == y.color);
    }
}

void bloom() {
    const auto pack = bakePhotoFoliage(fixture(true), {100, 48, 512, "alpha", 42, 10});
    const auto wind = Json::parse(pack.wind);
    AIVERSE_TEST_CHECK(wind["skeleton"].size() == 2 && wind["skeleton"][1].getStr("parent") == "stem");
    std::vector<std::string> warnings;
    const auto model = render::loadModel("plant.glb", [&](const std::string& path, std::string& out) {
        if (path == "plant.glb") out = pack.glb;
        else if (path == "plant.glb.wind.json") out = pack.wind;
        else return false;
        return true;
    }, &warnings);
    AIVERSE_TEST_CHECK(model && warnings.empty() && model->materials.size() == 2 && model->meshes.size() == 3);
    AIVERSE_TEST_CHECK(model->materials[0].alpha == render::AlphaMode::Mask);
    AIVERSE_TEST_CHECK(model->materials[1].alpha == render::AlphaMode::Opaque);
    const auto& color = model->images.at(size_t(model->materials[1].baseTex));
    const auto hole = size_t((5 * 22 + 7) * 4);
    AIVERSE_TEST_CHECK(color.rgba.at(hole) == 36 && color.rgba.at(hole + 3) == 0);
    AIVERSE_TEST_CHECK(model->materials[1].thinTransmission > model->materials[0].thinTransmission);
    const auto catalog = Json::parse(pack.catalog);
    const int totals[] = {358, 84, 20};
    for (size_t t = 0; t < 3; ++t) {
        const auto& parts = model->meshes[t].primitives;
        AIVERSE_TEST_CHECK(parts.size() == 2 && parts[1].material == 1);
        AIVERSE_TEST_CHECK(int(parts[0].indexCount + parts[1].indexCount) == totals[t] * 3);
        AIVERSE_TEST_CHECK(catalog["plants"][0]["triangles"][t].integer() == totals[t]);
        for (auto i = parts[1].firstIndex; i < parts[1].firstIndex + parts[1].indexCount; i += 3) {
            const auto& a = model->vertices.at(model->indices.at(i));
            const auto& b = model->vertices.at(model->indices.at(i + 1));
            const auto& c = model->vertices.at(model->indices.at(i + 2));
            const auto n = cross(b.pos - a.pos, c.pos - a.pos);
            AIVERSE_TEST_CHECK(dot(n,n) > 0 && dot(n,a.nrm + b.nrm + c.nrm) > 0);
        }
    }
}

void mustReject(const std::string& image, PhotoFoliageSettings settings = {}) {
    try { (void)bakePhotoFoliage(image, settings); }
    catch (const std::invalid_argument&) { return; }
    AIVERSE_TEST_CHECK(false);
}
} // namespace

int main() {
    roundTrip(true);
    roundTrip(false);
    textureBudget();
    bloom();
    mustReject(fixture(true), {70, 48, 512, "auto", 91});
    mustReject(fixture(true), {70, 48, 512, "auto", 0, -31});
    mustReject(fixture(false), {70, 48, 333});
    mustReject(fixture(false), {70, 48, 512, "invalid"});
    mustReject("invalid");
    mustReject(fixture(false, false));
    mustReject(fixture(true, false));
    mustReject(fixture(true), {0, 48});
    mustReject(fixture(false), {70, 256});
    std::cout << "Photo foliage preview, texture budget, PNG alpha and color, cutout, normals, wind, LOD and negative cases passed.\n";
}
