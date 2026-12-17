// Standalone ClientSpine test. Link the runtime and renderer with these UI, texture
// and content test doubles only, never with the production platform or UI libraries.
#include "tests/UnitTestsRender.h"
#include "apps/client/ClientSpine.h"
#include "engine/platform/Platform.h"
#include "engine/ui/UiLayer.h"

namespace aiverse::ui {
struct UiLayer::Impl {};
UiLayer::UiLayer() = default;
UiLayer::~UiLayer() = default;
void UiLayer::setDynamicTexture(const std::string&, gfx::TextureHandle, int, int, bool) {}
}

namespace aiverse::platform {
bool readContentFile(const std::string& path, std::string& out) {
    std::ifstream input(path);
    if (!input) return false;
    std::ostringstream data;
    data << input.rdbuf();
    out = data.str();
    return true;
}
}

namespace aiverse::render {
TextureRef TextureCache::resolve(const std::string&, bool, const std::string&, bool) {
    TextureRef ref;
    ref.tex = {1};
    ref.width = ref.height = 64;
    return ref;
}
void TextureCache::shutdown() {}
}

TEST(spine_portrait_script_can_remove_or_replace_during_event_dispatch) {
    struct Device : entityfxtest::RecordingDevice {
        unsigned retired = 0, submissions = 0;
        void drawIndexed(uint32_t count, uint32_t, int32_t, uint32_t) override {
            if (count) ++submissions;
        }
        void destroyTexture(gfx::TextureHandle) override { ++retired; }
    } dev;
    ui::UiLayer ui;
    client::ClientSpine portraits;
    portraits.init(dev, ui, Json::object());
    const Json options = Json::parse(R"({"skeleton":"tests/data/spine/mini.json","animation":"wave","loop":false})");
    std::string error;
    CHECK(portraits.create("b", options, error));
    CHECK(portraits.create("a", options, error));
    CHECK(!portraits.create("a", Json::object(), error));
    CHECK(portraits.animations("a").size() == 2);
    std::vector<std::string> events;
    portraits.onEvent = [&](const Json& event) {
        const auto name = event.getStr("view");
        events.push_back(name);
        if (name == "a") CHECK(portraits.create(name, options, error));
        else CHECK(portraits.remove(name));
    };
    portraits.render(1.1f);
    CHECK(dev.submissions >= 2);
    CHECK(events == std::vector<std::string>({"a", "b"}));
    CHECK(dev.retired == 2 && portraits.count() == 1);
    CHECK(!portraits.play("b", "wave", false, 0, false, 0));
    CHECK(portraits.play("a", "wave", false, 0, false, 0));
    portraits.onEvent = {};
    for (int i = 1; i < 32; ++i) CHECK(portraits.create(std::to_string(i), options, error));
    CHECK(!portraits.create("overflow", options, error));
    CHECK(portraits.create("a", options, error));
    portraits.render(0.5f);
    portraits.shutdown();
    CHECK(dev.retired == 35 && !portraits.count());
}
