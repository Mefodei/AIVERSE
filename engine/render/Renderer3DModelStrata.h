#pragma once

#include "Renderer3D.h"
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
#include "StrataGpuCulling.h"
#include "StrataMetalIcbProbe.h"
#include "StrataPortableRender.h"
#endif
#include "StrataMetalIcbRoster.h"

namespace aiverse::render {
#if defined(AIVERSE_STRATA_STAGING_ENABLED)
namespace strata {
struct StrataMetalRendererRequest {
    StrataMetalIcbProbe* probe=nullptr;
    const GpuClusterCulling* selector=nullptr;
    const GpuMetadataScene* owner=nullptr;
    const Model* model=nullptr;
    const ModelAsset* asset=nullptr;
    std::string key;
    GpuSceneInstance instance{};
    GpuPassConfig view{};
    GpuSelectionSubmission selection{};
    MetalIcbInstanceRow row{};
    uint32_t item=kMetalIcbInvalidItem;
    size_t rosterSize=0;
    bool prepared=false;
};
}
#endif
} // namespace aiverse::render
