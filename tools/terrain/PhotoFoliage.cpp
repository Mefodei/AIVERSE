#include "PhotoFoliage.h"
#include "tools/atlas/AtlasMesh.h"
#include "tools/branding/BrandImage.h"
#include <aiverselib/modeling/ImageMatch.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace aiverse::terrain_export {
namespace {
namespace fs = std::filesystem;
constexpr size_t kMaxBytes = 16 * 1024 * 1024;
constexpr int kMaxTexture = 2048;

atlas::Image cutout(const atlas::Image& source, const modeling::Silhouette& mask) {
    if (!mask.pixels || mask.maxX <= mask.minX || mask.maxY <= mask.minY)
        throw std::invalid_argument("No usable plant silhouette. Use a contrasting backdrop or transparent PNG.");
    atlas::Image crop{mask.maxX - mask.minX + 1, mask.maxY - mask.minY + 1, {}};
    crop.rgba.resize(size_t(crop.width) * crop.height * 4);
    for (int y = 0; y < crop.height; ++y) {
        for (int x = 0; x < crop.width; ++x) {
            const int sx = mask.minX + x, sy = mask.minY + y;
            if (mask.mask[size_t(sy) * source.width + sx])
                std::copy_n(source.px(sx, sy), 4, crop.px(x, y));
        }
    }
    return crop;
}

// Extend pigment one texel beyond the cutout to keep bilinear samples off the backdrop.
// Approximate fine relief from pigment gradients, ignoring the discontinuity at the edge.
render::Image detailNormals(atlas::Image& color) {
    render::Image normal;
    normal.name = "Plant normal";
    normal.width = color.width;
    normal.height = color.height;
    normal.repeat = false;
    normal.rgba.resize(color.rgba.size());
    const auto luma = [](const uint8_t* p) { return (p[0] + 2 * p[1] + p[2]) / 1020.f; };
    for (int y = 0; y < color.height; ++y) {
        for (int x = 0; x < color.width; ++x) {
            auto* p = color.px(x, y);
            auto sample = [&](int dx, int dy) {
                const auto* q = color.px(std::clamp(x + dx, 0, color.width - 1),
                                         std::clamp(y + dy, 0, color.height - 1));
                if (!p[3] && q[3]) std::copy_n(q, 3, p);
                return q[3] ? luma(q) : luma(p);
            };
            const float left = sample(-1, 0), right = sample(1, 0);
            const float up = sample(0, -1), down = sample(0, 1);
            const auto n = render::normalize(render::float3{p[3] ? left - right : 0.f,
                                                          p[3] ? up - down : 0.f, 1.f});
            auto* dst = normal.rgba.data() + (size_t(y) * color.width + x) * 4;
            int c = 0;
            for (float v : {n.x, n.y, n.z}) dst[c++] = uint8_t(std::lround((v + 1.f) * 127.5f));
            dst[3] = 255;
        }
    }
    return normal;
}

// Pixel edges map to UV edges. Reverse the image-space fan winding because Y points up in a model.
// A centre vertex lets the WindRig interpolate a bend between the root and tip on the two near tiers.
void appendTier(render::Model& model, const atlas::Image& image, const std::vector<float>& outline,
                float rootX, float height, int planes, bool fan) {
    render::Primitive part;
    part.firstVertex = uint32_t(model.vertices.size());
    part.firstIndex = uint32_t(model.indices.size());
    const uint32_t count = uint32_t(outline.size() / 2);
    float cx = 0, cy = 0;
    for (uint32_t i = 0; i < count; ++i) {
        cx += outline[2 * i] / count;
        cy += outline[2 * i + 1] / count;
    }
    for (int plane = 0; plane < planes; ++plane) {
        const float angle = std::numbers::pi_v<float> * plane / planes;
        const float c = std::cos(angle), s = std::sin(angle);
        const uint32_t base = uint32_t(model.vertices.size());
        auto vertex = [&](float x, float y) {
            render::ModelVertex v;
            const float horizontal = (x - rootX) * height / image.height;
            v.pos = {horizontal * c, (image.height - y) * height / image.height, horizontal * s};
            v.nrm = {-s, 0, c};
            v.uv = {x / image.width, y / image.height};
            model.vertices.push_back(v);
        };
        for (uint32_t i = 0; i < count; ++i) vertex(outline[2 * i], outline[2 * i + 1]);
        if (fan) vertex(cx, cy);
        for (uint32_t i = fan ? 0 : 1; i < (fan ? count : count - 1); ++i) {
            model.indices.push_back(fan ? base + count : base);
            model.indices.push_back(base + (i + 1) % count);
            model.indices.push_back(base + i);
        }
    }
    part.vertexCount = uint32_t(model.vertices.size()) - part.firstVertex;
    part.indexCount = uint32_t(model.indices.size()) - part.firstIndex;
    auto& mesh = model.meshes.emplace_back();
    mesh.name = "Plant LOD" + std::to_string(model.meshes.size() - 1);
    mesh.primitives.push_back(part);
}

// GPU-TWIN: exempt — offline texture preparation. The closed flower and the masked
// lower cards share a texture. Keep alpha intact, but extend the nearest pigment
// across gaps that an opaque triangle may sample along a serrated petal edge.
void extendBloomColor(atlas::Image& color, int rows) {
    for (int y = 0; y < rows; ++y) {
        int previous = -1;
        for (int x = 0; x <= color.width; ++x) {
            if (x != color.width && !color.px(x, y)[3]) continue;
            if (x == color.width && previous < 0) break;
            for (int i = previous + 1; i < x; ++i) {
                const int nearest = previous < 0 || (x != color.width && x - i < i - previous) ? x : previous;
                std::copy_n(color.px(nearest, y), 3, color.px(i, y));
            }
            previous = x;
        }
    }
}

// GPU-TWIN: exempt — bounded offline authoring of at most 13 rings per tier.
// Revolve the upper silhouette around each row centre. The rear repeats front pigment.
void appendBloom(render::Model& model, const atlas::Image& image, float rootX, float height,
                 int split, int rows, int sides) {
    auto& part = model.meshes.back().primitives.emplace_back();
    part.material = 1;
    part.firstVertex = uint32_t(model.vertices.size());
    part.firstIndex = uint32_t(model.indices.size());
    const float unit = height / image.height;
    for (int row = 0; row <= rows; ++row) {
        const float y = float(row * split) / rows;
        const int iy = std::min(int(y), split - 1);
        int left = 0, right = image.width - 1;
        while (left < image.width && !image.px(left, iy)[3]) ++left;
        while (right >= 0 && !image.px(right, iy)[3]) --right;
        if (right < left) throw std::invalid_argument("Flower head has a gap. Adjust bloom height or mask.");
        // Smooth jagged outer petal tips over the local ring interval.
        float centre = (left + right + 1) * .5f;
        float radius = (right - left + 1) * .5f;
        const int half = split / (2 * rows);
        for (const int offset : {-half, half}) {
            const int sample = std::clamp(iy + offset, 0, split - 1);
            int l = 0, r = image.width - 1;
            while (l < image.width && !image.px(l, sample)[3]) ++l;
            while (r >= 0 && !image.px(r, sample)[3]) --r;
            if (l <= r) {
                centre += (l + r - left - right) * .125f;
                radius += (r - l - right + left) * .125f;
            }
        }
        const bool pole = row == 0 || row == rows;
        // A single pole closes each end without zero-area triangles.
        for (int i = 0; i < (pole ? 1 : sides); ++i) {
            const float angle = 2 * std::numbers::pi_v<float> * i / sides;
            const float c = std::cos(angle), s = std::sin(angle);
            const float x = centre + (pole ? 0.f : radius * c);
            render::ModelVertex v;
            v.pos = {(x - rootX) * unit, (image.height - y) * unit, pole ? 0.f : radius * s * unit * .65f};
            v.nrm = pole ? render::float3{0, row ? -1.f : 1.f, 0} :
                render::normalize(render::float3{c, 1.f - 2.f * row / rows, s / .65f});
            v.uv = {std::clamp(x, left + .5f, right + .5f) / image.width, (iy + .5f) / image.height};
            model.vertices.push_back(v);
        }
    }
    const auto top = part.firstVertex;
    const auto bottom = uint32_t(model.vertices.size() - 1);
    auto tri = [&](uint32_t a, uint32_t b, uint32_t c) {
        model.indices.insert(model.indices.end(), {a,b,c});
    };
    for (int i = 0; i < sides; ++i) {
        const auto j = (i + 1) % sides;
        tri(top, top + 1 + j, top + 1 + i);
        for (int row = 0; row < rows - 2; ++row) {
            const auto base = top + 1 + row * sides;
            tri(base + i, base + j, base + i + sides);
            tri(base + j, base + j + sides, base + i + sides);
        }
        tri(bottom, bottom - sides + i, bottom - sides + j);
    }
    part.vertexCount = bottom + 1 - top;
    part.indexCount = uint32_t(model.indices.size()) - part.firstIndex;
}

std::string windSidecar(float height, float joint, float lean) {
    auto spec = Json::parse(R"({"skeleton":[{"name":"stem","mask":"branch","pivot":[0,0,0],"tip":[0,1,0]}]})");
    auto point = [lean](float y) {
        auto p = Json::array();
        p.push(Json::number(double(y * lean), 6));
        p.push(Json::number(double(y), 6));
        p.push(Json::number(int64_t(0)));
        return p;
    };
    spec.member("skeleton").at(0).set("tip", point(joint));
    if (joint < height) {
        auto bloom = Json::parse(R"({"name":"bloom","parent":"stem","mask":"leaf","flex":0.55})");
        bloom.set("pivot", point(joint));
        bloom.set("tip", point(height));
        spec.member("skeleton").push(bloom);
    }
    return spec.dump();
}
struct Selection {
    atlas::Image image;
    modeling::Silhouette mask;
};

// GPU-TWIN: exempt — bounded one-off authoring bake, no per-frame work.
// Foreground classification reuses modeling.silhouette_match and its existing GPU twin.
Selection selectPlant(const std::string& encodedImage, PhotoFoliageSettings settings) {
    if (settings.heightCm < 1 || settings.heightCm > 1000)
        throw std::invalid_argument("Plant height must be 1..1000 cm.");
    if (settings.threshold < 1 || settings.threshold > 255)
        throw std::invalid_argument("Background threshold must be 1..255.");
    if (settings.textureSize != 256 && settings.textureSize != 512 &&
        settings.textureSize != 1024 && settings.textureSize != kMaxTexture)
        throw std::invalid_argument("Texture size must be 256, 512, 1024 or 2048.");
    if (settings.maskMode != "auto" && settings.maskMode != "color" && settings.maskMode != "alpha")
        throw std::invalid_argument("Mask must be auto, color or alpha.");
    if (settings.bloomPercent < 0 || settings.bloomPercent > 90 || std::abs(double(settings.leanDegrees)) > 30)
        throw std::invalid_argument("Bloom height must be 0..90% and lean must be within 30 degrees.");
    render::Image decoded;
    if (!render::decodeTextureGraphRaster(encodedImage, 4096u * 4096u, decoded))
        throw std::invalid_argument("Expected a PNG or JPEG up to 4096 pixels per side and 16 MiB.");
    atlas::Image image{decoded.width, decoded.height, std::move(decoded.rgba)};
    const int extent = std::max(image.width, image.height);
    if (extent > kMaxTexture) {
        image = branding::resize(image, std::max(1, image.width * kMaxTexture / extent),
                                 std::max(1, image.height * kMaxTexture / extent));
    }
    auto options = Json::object();
    options.set("threshold", Json::number(int64_t(settings.threshold)));
    options.set("mode", Json::string(settings.maskMode));
    auto mask = modeling::extractSilhouette(image.rgba, image.width, image.height, options);
    return {std::move(image), std::move(mask)};
}
} // namespace

std::string previewPhotoFoliage(const std::string& encodedImage, PhotoFoliageSettings settings, int maxSide, bool trimmed) {
    auto [image, mask] = selectPlant(encodedImage, settings);
    if (!mask.pixels || mask.maxX <= mask.minX || mask.maxY <= mask.minY)
        throw std::invalid_argument("No usable plant silhouette. Adjust the mask.");
    // Keep source RGB under the transparent pixels so the artist can restore missed leaves.
    for (size_t i = 0; i < mask.mask.size(); ++i)
        if (!mask.mask[i]) image.rgba[4 * i + 3] = 0;
    if (trimmed) image = cutout(image, mask);
    if (maxSide < 1) throw std::invalid_argument("Invalid preview size.");
    if (std::max(image.width, image.height) > maxSide)
        image = branding::fitContain(image, maxSide, maxSide);
    return modeling::encodeRgbaPng(image.rgba, image.width, image.height);
}

PhotoFoliagePack bakePhotoFoliage(const std::string& encodedImage, PhotoFoliageSettings settings) {
    auto [image, mask] = selectPlant(encodedImage, settings);
    auto color = cutout(image, mask);
    // Centre on the stem at the soil line, even when the crown leans to one side.
    float rootX = 0;
    int roots = 0;
    for (int x = 0; x < color.width; ++x) {
        if (color.px(x, color.height - 1)[3]) {
            rootX += x + .5f;
            ++roots;
        }
    }
    if (!roots) throw std::invalid_argument("Plant silhouette has no visible base.");
    rootX /= roots;
    const float height = settings.heightCm * .01f;
    const std::vector<float> quad{0, 0, float(color.width), 0, float(color.width), float(color.height),
                                  0, float(color.height)};
    auto outline = atlas::buildMesh(color, 12);
    if (outline.empty()) outline = quad;

    render::Model model;
    auto& material = model.materials.emplace_back();
    material.name = "Photo foliage";
    material.alpha = render::AlphaMode::Mask;
    material.doubleSided = true;
    material.vertexColors = false;
    material.thinTransmission = .35f;
    material.baseTex = 0;
    material.normalTex = 1;
    const int split = color.height * settings.bloomPercent / 100;
    if (settings.bloomPercent) {
        if (split < 3 || color.height - split < 2)
            throw std::invalid_argument("Select at least three pixels for the flower head and two for the stem.");
        auto petals = material;
        petals.name = "Bloom";
        petals.alpha = render::AlphaMode::Opaque;
        petals.thinTransmission = .55f;
        model.materials.push_back(petals);
        auto lower = quad;
        lower[1] = lower[3] = float(split);
        for (int tier = 0; tier < 3; ++tier) {
            appendTier(model, color, lower, rootX, height, tier == 0 ? 3 : 2, false);
            appendBloom(model, color, rootX, height, split, 12 >> tier, 16 >> tier);
        }
    } else {
        appendTier(model, color, outline, rootX, height, 3, true);
        appendTier(model, color, outline, rootX, height, 2, true);
        appendTier(model, color, quad, rootX, height, 2, false);
    }
    const float lean = std::tan(settings.leanDegrees * std::numbers::pi_v<float> / 180.f);
    if (lean != 0) for (auto& vertex : model.vertices) {
        vertex.pos.x += vertex.pos.y * lean;
        vertex.nrm.y -= vertex.nrm.x * lean;
        vertex.nrm = render::normalize(vertex.nrm);
    }
    model.meshes[0].lods = {{1, 128.f}, {2, 32.f}};
    auto& node = model.nodes.emplace_back();
    node.name = "Plant";
    node.mesh = 0;
    render::generateTangents(model.vertices, model.indices, 0, uint32_t(model.indices.size()));
    const int originalHeight = color.height;
    // Keep the pivot, mesh and wind weights independent of texture resolution.
    if (std::max(color.width, color.height) > settings.textureSize)
        color = branding::fitContain(color, settings.textureSize, settings.textureSize);
    auto normal = detailNormals(color);
    if (split) extendBloomColor(color, (color.height * split + originalHeight - 1) / originalHeight);
    auto& albedo = model.images.emplace_back();
    albedo.name = "Plant cutout";
    albedo.repeat = false;
    albedo.width = color.width;
    albedo.height = color.height;
    albedo.rgba = std::move(color.rgba);
    model.images.push_back(std::move(normal));
    model.finalize();

    auto catalog = Json::parse(R"({"version":1,"plants":[{"file":"plant.glb","kind":"photo","wind":"plant.glb.wind.json"}]})");
    auto& plant = catalog.member("plants").at(0);
    plant.set("heightCm", Json::number(int64_t(settings.heightCm)));
    plant.set("mask", Json::string(mask.classify.alphaMode ? "alpha" : "color"));
    plant.set("threshold", Json::number(int64_t(settings.threshold)));
    plant.set("textureWidth", Json::number(int64_t(color.width)));
    plant.set("textureHeight", Json::number(int64_t(color.height)));
    auto triangles = Json::array(), notes = Json::array();
    plant.set("bloomPercent", Json::number(int64_t(settings.bloomPercent)));
    plant.set("leanDegrees", Json::number(int64_t(settings.leanDegrees)));
    for (const auto& mesh : model.meshes) {
        int64_t count = 0;
        for (const auto& part : mesh.primitives) count += part.indexCount / 3;
        triangles.push(Json::number(count));
    }
    for (const auto& note : mask.notes) notes.push(Json::string(note));
    plant.set("triangles", triangles);
    plant.set("notes", notes);
    return {modeling::exportGlb(model), windSidecar(height, height * (1.f - float(split) / color.height), lean), catalog.dump()};
}

static void writePhotoOutput(const fs::path&, const PhotoFoliagePack&, const std::string&, bool);

void exportPhotoFoliage(const fs::path& source, const fs::path& output, PhotoFoliageSettings settings, bool previewOnly) {
    std::error_code error;
    if (output.empty() || fs::exists(output, error) || error)
        throw std::invalid_argument("Expected a new, accessible output directory.");
    std::ifstream input(source, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size <= 0 || size > std::streamoff(kMaxBytes)) throw std::invalid_argument("Cannot read photo or exceeds 16 MiB.");
    std::string bytes(size_t(size), '\0');
    input.seekg(0);
    if (!input.read(bytes.data(), std::streamsize(bytes.size()))) throw std::runtime_error("Cannot read photo.");
    PhotoFoliagePack pack;
    std::string preview;
    if (previewOnly) preview = previewPhotoFoliage(bytes, settings);
    else pack = bakePhotoFoliage(bytes, settings);
    writePhotoOutput(output, pack, preview, previewOnly);
}

void publishPhotoFoliage(const PhotoFoliagePack& pack, const fs::path& output) {
    writePhotoOutput(output, pack, {}, false);
}

static void writePhotoOutput(const fs::path& output, const PhotoFoliagePack& pack,
                             const std::string& preview, bool previewOnly) {
    std::error_code error;
    if (!fs::create_directories(output, error) || error) throw std::runtime_error("Expected a new output directory.");
    auto write = [&](const char* name, const std::string& data) {
        std::ofstream file(output / name, std::ios::binary);
        file.write(data.data(), std::streamsize(data.size()));
        file.close();
        if (!file) throw std::runtime_error("Cannot write plant pack.");
    };
    try {
        if (previewOnly) {
            write("preview.png", preview);
            return;
        }
        write("plant.glb", pack.glb);
        write("plant.glb.wind.json", pack.wind);
        write("catalog.json", pack.catalog);
    } catch (...) {
        std::error_code ignored;
        for (auto name : {"plant.glb", "plant.glb.wind.json", "catalog.json", "preview.png"}) fs::remove(output / name, ignored);
        fs::remove(output, ignored);
        throw;
    }
}

} // namespace aiverse::terrain_export
