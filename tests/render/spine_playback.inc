#include "engine/spine/SpineRender.h"

TEST(spine_portrait_components_preserve_tracks_and_retire_generations) {
    auto data = ckit::mini();
    World world;
    Entity id = world.create();
    world.add<spine::SpinePlayback>(id, spine::SpinePlayback{
        spine::Skeleton(data), spine::AnimationState(data), {}, {"mini.png"}, {}, {1}});
    std::vector<int> events;
    const auto* bones = world.get<spine::SpinePlayback>(id).pose.bones.data();
    {
        spine::SpineFrame frame(world.get<spine::SpinePlayback>(id));
        auto& player = frame.player;
        player.state.listener = [&](const spine::TrackEvent& e) {
            if (e.type == spine::TrackEvent::Event) events.push_back(e.key->intValue);
        };
        CHECK(player.state.setAnimation(0, "wave", false));
        player.state.update(0.5f);
        player.state.apply(player.skeleton);
        player.skeleton.updateWorldTransform();
        player.skeleton.buildDrawList(player.list);
        CHECK(!player.list.vertices.empty());
    }
    const auto& view = world.get<spine::SpinePlayback>(id);
    CHECK(view.pose.bones.data() == bones && view.pose.dataPtr() == data);
    CHECK(view.pagePaths.front() == "mini.png" && view.pma.front() == 1);
    const auto* vertices = view.list.vertices.data();
    CHECK(events == std::vector<int>{3});
    World copy = world;
    {
        spine::SpineFrame frame(world.get<spine::SpinePlayback>(id));
        CHECK(!frame.player.state.listener);
        CHECK(frame.player.list.vertices.data() == vertices);
        CHECK(ckit::near(frame.player.state.trackTime(0), 0.5f));
        frame.player.state.update(0.6f);
        CHECK(frame.player.state.finished(0));
    }
    CHECK(events == std::vector<int>{3});
    {
        spine::SpineFrame frame(copy.get<spine::SpinePlayback>(id));
        CHECK(!frame.player.state.finished(0));
        CHECK(ckit::near(frame.player.state.trackTime(0), 0.5f));
    }
    world.destroy(id);
    Entity replacement = world.create();
    CHECK(world.alive(replacement) && !world.alive(id));
    CHECK(world.tryGetConst<spine::SpinePlayback>(id) == nullptr);
}
