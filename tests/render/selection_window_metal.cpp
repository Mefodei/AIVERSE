// Windowed Metal acceptance for Renderer3D's depth-tested model outline.
// Capture the actual drawable, after PRISMA. Keep each pose fixed until readback.
#include "engine/platform/Platform.h"
#include "engine/render/CameraPng.h"
#include "engine/render/Prisma.h"
#include "engine/render/ProceduralHumanoid.h"
#include "engine/render/Renderer3D.h"
#include "tests/AlwaysCheck.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

using namespace aiverse;
using namespace aiverse::render;

namespace {
constexpr int width = 960, height = 640;
using Pixels = std::vector<uint8_t>;

// Exercise the real velocity producer without changing display effects.
// The camera is static. A cut invalidates both rigid and skinned history.
struct MotionProbe final : Prisma {
    mat4 camera{};
    uint64_t epoch = 1;
    MotionTextureInput velocity{};
    bool wantsObjectMotionVectors() const override { return true; }
    bool objectMotionContext(uint64_t& id, mat4& previous) const override {
        id = 17;
        previous = camera;
        return true;
    }
    uint64_t objectMotionEpoch(uint64_t) const override { return epoch; }
    void acceptObjectMotionVectors(MotionTextureInput input) override { velocity = input; }
};

void skinMannequin(Model& model) {
    // The procedural parts are already in joint-local coordinates. Bind each
    // vertex fully to its part's bone so both color and mask use GPU palettes.
    model.skins.emplace_back();
    auto& skin = model.skins.back();
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        auto& node = model.nodes[i];
        if (node.mesh < 0) continue;
        node.skin = 0;
        const auto joint = uint16_t(skin.joints.size());
        skin.joints.push_back(int(i));
        skin.inverseBind.push_back(mat4::identity());
        for (auto& primitive : model.meshes.at(node.mesh).primitives)
            primitive.jointPalette = {joint};
    }
    for (auto& v : model.vertices) {
        v.joints[0] = 0;
        v.weights[0] = 255;
    }
    AIVERSE_TEST_CHECK(skin.joints.size() > 10);
    model.finalize();
}

void verify(const std::array<Pixels, 4>& frames) {
    std::array<int, 2> edges{};
    int moving = 0;
    for (size_t i = 0; i < frames[0].size(); i += 4) {
        bool changed[2]{};
        for (int pose = 0; pose < 2; ++pose) {
            const auto& plain = frames[2 * pose];
            const auto& selected = frames[2 * pose + 1];
            changed[pose] = !std::equal(plain.begin() + i, plain.begin() + i + 3, selected.begin() + i);
            if (changed[pose]) {
                // A cyan contour, never a cleared frame or an exposure change.
                AIVERSE_TEST_CHECK(selected[i + 1] > selected[i] && selected[i + 2] > selected[i]);
                ++edges[pose];
            }
        }
        moving += changed[0] != changed[1];
    }
    std::printf("Metal drawable %dx%d, skinned walk edge pixels %d / %d, moved %d\n",
                width, height, edges[0], edges[1], moving);
    for (int count : edges) AIVERSE_TEST_CHECK(count > 500 && count < width * height / 20);
    AIVERSE_TEST_CHECK(moving > 500);
}
} // namespace

int aiverseMain(int argc, char** argv) {
    const std::string prefix = argc == 3 && std::string(argv[1]) == "--capture" ? argv[2] : "";
    humanoid::HumanoidBones bones;
    auto model = humanoid::makeHumanoid(&bones);
    humanoid::addMannequinMeshes(model, bones);
    skinMannequin(model);
    const auto walk = std::find_if(model.clips.begin(), model.clips.end(),
        [](const AnimClip& clip) { return clip.name == "Walk_IP"; });
    AIVERSE_TEST_CHECK(walk != model.clips.end());

    Renderer3D renderer;
    MotionProbe prisma;
    bool motionRequested = false, motionReceived = false;
    gfx::Device* device = nullptr;
    Mesh floor;
    std::array<Pixels, 4> frames;
    size_t index = 0;
    bool pending = false;
    int ticks = 0;
    Pose pose;
    std::vector<mat4> world;
    platform::AppConfig config;
    config.title = "Selection outline";
    config.width = width;
    config.height = height;
    config.highDpi = config.resizable = false;
    platform::AppCallbacks callbacks;
    callbacks.init = [&](gfx::Device& dev) {
        device = &dev;
        AIVERSE_TEST_CHECK(dev.info().backend == gfx::Backend::Metal);
        AIVERSE_TEST_CHECK(renderer.init(dev) && prisma.init(dev));
        AIVERSE_TEST_CHECK(uploadModel(dev, model));
        renderer.setSceneSelectionOutline(true);
        renderer.setShadowQuality(ShadowQuality::Medium);
        renderer.setTraceEnabled(false);
        renderer.lighting.fogDensity = 0;
        renderer.lighting.sunDir = normalize(float3{.5f, .8f, .4f});
        PrismaSettings settings;
        settings.hdr = HdrMode::On;
        prisma.setQuality(PrismaQuality::High);
        prisma.setSettings(settings);
        prisma.setFixedSamplingSeed(true); // identical display dither for both sides of each pair
        AIVERSE_TEST_CHECK(prisma.active());
        floor = MeshBuilder().box({0, -.05f, 0}, {12, .1f, 12}).upload(dev);
    };
    callbacks.frame = [&](gfx::Device& dev, double) {
        if (index == frames.size() || ++ticks > 120) {
            platform::requestQuit();
            return;
        }
        bindPose(model, pose);
        sampleClip(*walk, index < 2 ? .05f : .31f, pose);
        worldMatrices(model, pose, world);
        Camera camera;
        camera.target = {0, .94f, 0};
        camera.distance = 3.f;
        camera.pitch = .17f;
        camera.yaw = -1.f;
        renderer.setPresentationTime(0);
        renderer.beginScene(camera, width, height);
        AIVERSE_TEST_CHECK(!renderer.modelViewProvenance(model).hasModel);
        AIVERSE_TEST_CHECK(renderer.modelSubmissionProvenance(model).commands.empty());
        renderer.trackModelSubmissions(&model);
        renderer.drawMesh(floor, mat4::identity(), {.07f, .1f, .16f, 1});
        ModelDraw draw;
        draw.model = &model;
        draw.persistentId = (uint64_t(2) << 32) | 7;
        draw.world = mat4::identity();
        draw.nodeWorld = &world;
        if (index % 2) draw.outline = {.02f, .8f, 1, .01f};
        renderer.drawModel(draw);
        const auto staged = renderer.modelViewProvenance(model);
        AIVERSE_TEST_CHECK(staged.hasModel && staged.frameSerial == dev.frameSerial());
        AIVERSE_TEST_CHECK(!staged.primitives.empty());
        AIVERSE_TEST_CHECK(renderer.modelSubmissionProvenance(model).commands.empty());
        renderer.render({}, &prisma);
        const auto encoded = renderer.modelSubmissionProvenance(model);
        AIVERSE_TEST_CHECK(encoded.mainPassEncoded && !encoded.truncated);
        AIVERSE_TEST_CHECK(encoded.frameSerial == staged.frameSerial && !encoded.commands.empty());
        for (const auto& command : encoded.commands) {
            const auto& p = command.source;
            AIVERSE_TEST_CHECK(p.model == &model && p.skinning && p.visible);
            AIVERSE_TEST_CHECK(std::any_of(staged.primitives.begin(), staged.primitives.end(),
                [&](const auto& q) {
                    return p.drawInvocation == q.drawInvocation && p.nodeIndex == q.nodeIndex &&
                           p.meshIndex == q.meshIndex && p.primitiveIndex == q.primitiveIndex &&
                           p.firstIndex == q.firstIndex && p.indexCount == q.indexCount &&
                           p.translucent == q.translucent && p.maskedMaterial == q.maskedMaterial;
                }));
        }
        if (const char* enabled = std::getenv("AIVERSE_PERSISTENT_GPU_SCENE");
            enabled && std::string_view(enabled) == "1") {
            AIVERSE_TEST_CHECK(renderer.persistentSceneStats().live == 1);
        }
        AIVERSE_TEST_CHECK(renderer.modelError().empty() && prisma.linearScene());
        prisma.camera = renderer.viewProj();
        prisma.velocity = {};
        if (ticks == 3) ++prisma.epoch;
        renderer.resolvePrisma();
        dev.endPass();
        const auto& stats = renderer.objectMotionStats();
        AIVERSE_TEST_CHECK(stats.viewId == 17);
        if (ticks == 1 || ticks == 3) {
            AIVERSE_TEST_CHECK(stats.velocitySeedOnly && !stats.submitted && !prisma.velocity.texture.valid());
        } else {
            AIVERSE_TEST_CHECK(stats.submitted && stats.skinnedDraws > 0);
            AIVERSE_TEST_CHECK(prisma.velocity.validFor(width, height, gfx::PixelFormat::RGBA16F));
        }
        if (index == 2 && !motionRequested) {
            motionRequested = true;
            AIVERSE_TEST_CHECK(dev.readTextureAsync(prisma.velocity.texture, {}, [&](gfx::TextureReadbackResult r) {
                AIVERSE_TEST_CHECK(r.success() && r.format == gfx::PixelFormat::RGBA16F &&
                                   r.width == width && r.height == height && r.pixels.size() == width * height * 8);
                size_t moving = 0;
                for (size_t i = 0; i < r.pixels.size(); i += 8) {
                    // Binary16 B == 1 marks valid velocity. Ignore signed zero in RG.
                    if (r.pixels[i+4] == 0 && r.pixels[i+5] == 0x3c &&
                        (r.pixels[i] || (r.pixels[i+1] & 127) || r.pixels[i+2] || (r.pixels[i+3] & 127))) ++moving;
                }
                std::printf("Metal moving skinned pixels %zu\n", moving);
                AIVERSE_TEST_CHECK(moving > 500);
                if (!prefix.empty()) {
                    std::ofstream out(prefix + ".velocity", std::ios::binary);
                    out.write(reinterpret_cast<const char*>(r.pixels.data()), r.pixels.size());
                    AIVERSE_TEST_CHECK(out.good());
                }
                motionReceived = true;
            }));
        }
        if (!pending && ticks >= 4) {
            pending = true;
            dev.captureNextFrame([&](int w, int h, Pixels pixels) {
                AIVERSE_TEST_CHECK(w == width && h == height && pixels.size() == size_t(w * h * 4));
                if (!prefix.empty())
                    AIVERSE_TEST_CHECK(cameraWritePngRgba8(prefix + std::to_string(index) + ".png", w, h, pixels));
                frames[index++] = std::move(pixels);
                pending = false;
            });
        }
    };
    callbacks.shutdown = [&] {
        // AppKit terminates from the event loop. Verify before returning from shutdown.
        AIVERSE_TEST_CHECK(index == frames.size());
        verify(frames);
        AIVERSE_TEST_CHECK(motionRequested && motionReceived);
        AIVERSE_TEST_CHECK(device && device->waitForResourceIdle());
        renderer.shutdown();
        prisma.shutdown();
        releaseModel(*device, model);
        device->destroyBuffer(floor.vb);
        device->destroyBuffer(floor.ib);
    };
    platform::run(config, callbacks);
    return index == frames.size() ? 0 : 1;
}
