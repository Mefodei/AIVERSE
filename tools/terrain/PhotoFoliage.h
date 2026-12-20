#pragma once

#include <filesystem>
#include <string>

namespace aiverse::terrain_export {

// Host-only bake. No project, device or network access. The caller owns publication.
struct PhotoFoliageSettings {
    int heightCm = 70;
    int threshold = 48; // RGB distance for an opaque photo
    int textureSize = 2048;
    std::string maskMode = "auto";
    int bloomPercent = 0; // top of trimmed silhouette, zero keeps the full cutout
    int leanDegrees = 0;
};

struct PhotoFoliagePack {
    std::string glb;
    std::string wind;
    std::string catalog;
};

std::string previewPhotoFoliage(const std::string& encodedImage, PhotoFoliageSettings settings = {}, int maxSide = 2048, bool trimmed = false);
PhotoFoliagePack bakePhotoFoliage(const std::string& encodedImage, PhotoFoliageSettings settings = {});
void publishPhotoFoliage(const PhotoFoliagePack& pack, const std::filesystem::path& output);
void exportPhotoFoliage(const std::filesystem::path& source, const std::filesystem::path& output,
                        PhotoFoliageSettings settings = {}, bool previewOnly = false);

} // namespace aiverse::terrain_export
