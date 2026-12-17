#include "GameGroundCover.h"
#include "../../render/FailedModelUpload.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace aiverse::game {
using render::float3;
using render::mat4;
using namespace ground_cover_detail;
namespace {
int64_t chunkKey(int ix, int iz) { return (int64_t(ix) << 32) ^ int64_t(uint32_t(iz)); }
} // namespace
void GameGroundCover::init(gfx::Device& dev, const GroundCoverConfig& cfg, render::FileReader reader) {
    cfg_ = cfg;
    dev_ = &dev;
    read_ = std::move(reader);
    chunks_.clear();
    kindModels_.assign(cfg_.kinds.size(), {});
    for (size_t k = 0; k < cfg_.kinds.size(); ++k)
        for (const auto& path : cfg_.kinds[k].models) {
            const int m = modelIndex(path, cfg_.kinds[k].castShadow);
            if (m >= 0) kindModels_[k].push_back(m);
        }
    perLayer_.assign(cfg_.kinds.size(), {});
}

int GameGroundCover::modelIndex(const std::string& path, bool shadow) {
    for (size_t i = 0; i < models_.size(); ++i)
        if (models_[i].path == path && models_[i].shadow == shadow) return models_[i].model ? int(i) : -1;
    models_.reserve(models_.size() + 1);
    LoadedModel lm; lm.path = path; lm.shadow = shadow;
    bool uploadStarted = false;
    try {
        lm.model = render::loadModel(path, read_);
        if (!lm.model) throw std::runtime_error("model import returned no data");
        uploadStarted = true;
        if (!render::uploadModel(*dev_, *lm.model)) throw std::runtime_error("GPU model upload returned false");
    } catch (const std::exception& e) {
        if (uploadStarted) (void)render::abortFailedModelUpload(*dev_, lm.model);
        else lm.model.reset();
        warnings_.push_back("ground cover model " + path + ": " + e.what());
    }
    models_.push_back(std::move(lm));
    return models_.back().model ? int(models_.size() - 1) : -1;
}

void GameGroundCover::setLayers(const std::vector<std::string>& layerIds) {
    perLayer_.assign(cfg_.kinds.size(), std::vector<float>(layerIds.size(), 0.f));
    for (size_t k = 0; k < cfg_.kinds.size(); ++k)
        for (size_t i = 0; i < cfg_.kinds[k].layerIds.size(); ++i) {
            const auto it = std::find(layerIds.begin(), layerIds.end(), cfg_.kinds[k].layerIds[i]);
            if (it == layerIds.end()) { warnings_.push_back("terrain.groundCover: kind '" + cfg_.kinds[k].id + "': no terrain layer '" + cfg_.kinds[k].layerIds[i] + "'"); continue; }
            perLayer_[k][size_t(it - layerIds.begin())] = cfg_.kinds[k].perCell[i];
        }
    chunks_.clear();
}

void GameGroundCover::setMap(int w, int h) { w_ = w; h_ = h; chunks_.clear(); }

void GameGroundCover::shutdown(gfx::Device& dev) {
    chunks_.clear();
    for (auto& m : models_) if (m.model) retirement_.retireModel(dev, m.model);
    models_.clear();
    kindModels_.clear();
    dev_ = nullptr;
}

void GameGroundCover::build(Chunk& c, int ix, int iz, const CellQuery& cell, const HeightQuery& height) {
    c.items.clear();
    std::vector<GroundCoverPlacement> places;
    const int x0 = ix * cfg_.chunk, z0 = iz * cfg_.chunk;
    for (int cz = z0; cz < std::min(z0 + cfg_.chunk, h_); ++cz)
        for (int cx = x0; cx < std::min(x0 + cfg_.chunk, w_); ++cx) {
            const Cell q = cell(cx, cz);
            if (q.water || q.layer < 0) continue;
            for (size_t k = 0; k < cfg_.kinds.size(); ++k) {
                if (kindModels_[k].empty() || size_t(q.layer) >= perLayer_[k].size()) continue;
                if (q.slope > cfg_.kinds[k].maxSlope) continue;
                places.clear();
                groundCoverCell(cfg_, int(k), perLayer_[k][size_t(q.layer)], cx, cz, places);
                for (const auto& p : places) {
                    const float x = float(cx) + p.x, z = float(cz) + p.z;
                    const float y = height(x, z) - cfg_.kinds[k].sink * p.scale;
                    Instance in;
                    in.model = kindModels_[k][size_t(p.model) % kindModels_[k].size()];
                    in.xf = mat4::translate({x, y, z}) * mat4::rotateY(p.yaw) * mat4::scale({p.scale, p.scale, p.scale});
                    c.items.push_back(in);
                }
            }
        }
}

void GameGroundCover::draw(render::Renderer3D& r, float fx, float fz, const CellQuery& cell, const HeightQuery& height) {
    drawn_ = 0;
    if (!active() || w_ <= 0 || h_ <= 0 || perLayer_.empty()) return;
    ++frame_;
    // The draw radius follows the material tier that the QualityGovernor steps down on slow devices,
    // so ground cover shrinks before the frame rate drops (High = authored radius).
    const render::MaterialQuality mq = r.materialQuality();
    const float tierScale = mq == render::MaterialQuality::High ? 1.0f : mq == render::MaterialQuality::Medium ? 0.7f : 0.45f;
    const float R = cfg_.radius * tierScale, span = float(cfg_.chunk);
    const int ix0 = std::max(0, int(std::floor((fx - R) / span))), ix1 = std::min((w_ - 1) / cfg_.chunk, int(std::floor((fx + R) / span)));
    const int iz0 = std::max(0, int(std::floor((fz - R) / span))), iz1 = std::min((h_ - 1) / cfg_.chunk, int(std::floor((fz + R) / span)));
    int built = 0;
    for (int iz = iz0; iz <= iz1; ++iz)
        for (int ix = ix0; ix <= ix1; ++ix) {
            // nearest point of the chunk to the focus
            const float nx = std::clamp(fx, ix * span, (ix + 1) * span), nz = std::clamp(fz, iz * span, (iz + 1) * span);
            if ((nx - fx) * (nx - fx) + (nz - fz) * (nz - fz) > R * R) continue;
            const int64_t key = chunkKey(ix, iz);
            auto it = chunks_.find(key);
            if (it == chunks_.end()) {
                if (built >= kMaxChunksPerFrame) continue;
                it = chunks_.emplace(key, Chunk{}).first;
                build(it->second, ix, iz, cell, height);
                ++built;
            }
            it->second.lastUsed = frame_;
            for (const auto& in : it->second.items) {
                const float dx = in.xf.at(0, 3) - fx, dz = in.xf.at(2, 3) - fz;
                if (dx * dx + dz * dz > R * R) continue;
                render::ModelDraw d;
                d.model = models_[size_t(in.model)].model.get();
                d.world = in.xf;
                d.flags = render::kDrawStatic | (models_[size_t(in.model)].shadow ? 0u : uint32_t(render::kDrawNoCastShadow));
                r.drawModel(d);
                ++drawn_;
            }
        }
    // forget chunks that left the radius a while ago (they rebuild identically when they come back)
    if ((frame_ & 63u) == 0)
        for (auto it = chunks_.begin(); it != chunks_.end();)
            it = frame_ - it->second.lastUsed > 120 ? chunks_.erase(it) : std::next(it);
}

size_t GameGroundCover::instances() const { return drawn_; }

} // namespace aiverse::game
