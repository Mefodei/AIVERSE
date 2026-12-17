// REEL in the game client (docs/video.md, stage V2): every entity with VideoSource + VideoPlayback (map
// components.VideoSource, a script, a mod) plays through one shared VideoSystem: pictures decode on worker
// threads (on the web: in the frame), sound is a mixer voice that is the master clock (game time in capture runs), positional sound follows
// the entity, and VideoSource.screenMaterial shows the picture on that material of the entity's model (only this
// entity's copy of the materials; other entities of the same type keep their own).
#include "GameClient.h"
#include "ClientCutscene.h"
#include "engine/platform/Platform.h"
#include "engine/view/game/GameView.h"
#include "engine/video/VideoSystem.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>

namespace aiverse::client {

// Content path -> bytes: a loose file under the content root streams from disk (large clips stay out of memory);
// packaged / overlaid / downloaded content goes through readContentFile.
std::unique_ptr<video::ByteSource> openContentVideo(const std::string& path) {
    std::error_code ec;
    const std::filesystem::path loose = std::filesystem::path(platform::contentRoot()) / path;
    if (std::filesystem::is_regular_file(loose, ec)) {
        auto file = std::make_unique<video::FileSource>();
        if (file->open(loose.string())) return file;
    }
    std::string bytes;
    if (!platform::readContentFile(path, bytes)) return nullptr;
    return std::make_unique<video::BufferSource>(std::move(bytes));
}

void GameClient::videoUpdate(float dt) {
    if (!sim_) return;
    World& world = sim_->world();
    if (!video_->size() && !world.countExisting<video::VideoSource>()) return;
    Pool<render::float3> positions;
    for (const auto& o : scene_->objects)
        if (o.entity.valid() && world.tryGetConst<video::VideoSource>(o.entity)) positions.emplace(o.entity,o.pos);
    video::VideoSystem::Host host;
    host.open = openContentVideo;
    host.position = [&](Entity e, float& x, float& y, float& z) {
        if (!positions.hasEntity(e)) return false;
        const auto& position = positions.get(e.index);
        x = position.x; y = position.y; z = position.z;
        return true;
    };
    host.audio = &audio_;
    host.device = dev_;
#if defined(__EMSCRIPTEN__)
    host.threaded = false;   // no worker threads in the web build
#endif
    // Capture runs step frames by a fixed 1/60 s (desktop) but the audio device plays in real time: picture by game
    // time and decoded in the frame, so frame N picks the same picture on every machine.
    if (std::getenv("AIVERSE_EXIT_AFTER_FRAMES")) { host.audioClock = false; host.threaded = false; }
    const auto dtUs = int64_t(std::llround(double(std::max(0.0f, dt)) * 1e6));
    video_->update(world, dtUs, host);

    // Screens: bind each playing entity's texture; drop bindings of entities that lost their video or left.
    std::vector<uint64_t> bound;
    world.each<video::VideoSource, video::VideoPlayback>([&](Entity e, video::VideoSource& src, video::VideoPlayback&) {
        if (src.screenMaterial < 0) return;
        const auto* in = video_->instance(e);
        if (!in || !in->texture.texture().valid()) return;
        view_->setEntityScreen(e.packed(), src.screenMaterial, in->texture.texture(), in->texture.width(),
                               in->texture.height(), float(src.glowPermille) / 1000.0f);
        bound.push_back(e.packed());
    });
    std::sort(bound.begin(), bound.end());
    for (const uint64_t old : videoScreens_)
        if (!std::binary_search(bound.begin(), bound.end(), old)) view_->clearEntityScreen(old);
    videoScreens_ = std::move(bound);
}

ClientClip::Notice GameClient::clipNotice() {
    return [this](const std::string& key, const std::string& arg) {
        notice(tr("clip." + key, i18n::Args().str("name", arg).str("reason", arg)), key == "recording" ? 1.5 : 4.0);
    };
}

void GameClient::videoShutdown() {
    view_->clearEntityScreens();
    videoScreens_.clear();
    video::VideoSystem::Host host;
    host.audio = &audio_;
    host.device = dev_;
    video_->clear(host);
}

} // namespace aiverse::client
