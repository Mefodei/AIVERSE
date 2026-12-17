#include "apps/editor/EditorSelection.h"

static void checkMapObjectRows() {
    const auto old = Json::parse(R"({
        "size":[8,8],"entities":[{"id":"a","type":"tower","pos":[1,1]},
            {"id":"b","type":"tower","pos":[2,1]},{"id":"c","type":"tower","pos":[4,1]}],
        "roads":[["a","b"],["b","c"]],"world":{"bodies":[
            {"id":"sun","kind":"star","radius":80},
            {"id":"home","faceSize":4,"orbit":{"around":"sun","period":80}}]}})");
    MapDoc map;
    std::string err;
    require(map.loadJson(old, &err));
    auto& d = map.data;
    const auto first = d.roads.entityAt(0), second = d.roads.entityAt(1);
    const auto home = d.bodies.entityAt(1);
    const auto original = map.toJson().dump(-1);
    const auto stamp = d.objectStamp();
    const auto roadA = selectMapObject(d, Selection::Road, 0);
    const auto roadB = selectMapObject(d, Selection::Road, 1);
    const auto body = selectMapObject(d, Selection::Body, 1);
    require(resolveMapObject(d, roadA) == 0 && resolveMapObject(d, body) == 1);
    require(resolveMapObject(d, Selection{Selection::Road, 0, {}}) == -1);
    require(selectMapObject(d, Selection::Body, 2).kind == Selection::None);
    require(d.roads.indexOf(home) == -1 && d.bodies.indexOf(second) == -1);
    require(d.bodies[1].meta["orbit"].getStr("around") == "sun");
    map.removeEntity(0);
    require(resolveMapObject(d, roadA) == -1 && resolveMapObject(d, roadB) == 0);
    require(roadB == selectMapObject(d, Selection::Road, 0));
    require(resolveMapObject(d, body) == 1);
    require(d.objectStamp() == stamp && d.roads.size() == 1);
    require(d.roads.indexOf(first) == -1 && d.roads.indexOf(second) == 0);
    require(d.roads.front() == std::make_pair(0, 1));
    require(d.bodies.entityAt(1) == home && map.toJson()["roads"][0][0].str() == "b");
    map.undo();
    require(d.objectStamp() != stamp && d.roads.entityAt(0) == first);
    require(resolveMapObject(d, roadA) == -1 && resolveMapObject(d, body) == -1);
    require(map.toJson().dump(-1) == original);
    map.redo();
    require(d.roads.indexOf(second) == 0 && d.roads.indexOf(first) == -1);
    const auto beforeReuse = selectMapObject(d, Selection::Road, 0);
    require(!map.toggleRoad(1, 0) && d.roads.empty());
    require(map.toggleRoad(0, 1) && d.roads.indexOf(second) == -1);
    require(d.roads.entityAt(0).index == second.index && d.roads.entityAt(0).gen != second.gen);
    require(resolveMapObject(d, beforeReuse) == -1);
    const auto afterReuse = selectMapObject(d, Selection::Road, 0);
    MapData copy = d;
    require(resolveMapObject(copy, afterReuse) == -1);
    require(copy.objectStamp() != d.objectStamp());
    copy.bodies[1].corners[0] = 7;
    require(d.bodies[1].corners[0] == 0);
    MapData moved = std::move(copy);
    require(moved.bodies[1].corners[0] == 7 && moved.bodies.entityAt(1) == home);
    copy.bodies.emplace_back().id = "extra";
    copy.bodies.swap(moved.bodies);
    require(copy.bodies[1].corners[0] == 7 && moved.bodies.front().id == "extra");
    copy = d;
    moved = std::move(copy);
    require(moved.roads.entityAt(0) == d.roads.entityAt(0));
    require(moved.bodies.entityAt(1) == home && moved.objectStamp() != d.objectStamp());
    require(map.loadJson(old, &err));
    require(d.objectStamp() != stamp && d.roads.entityAt(0) == first);
    require(resolveMapObject(d, roadA) == -1 && resolveMapObject(d, body) == -1);
    require(map.toJson().dump(-1) == original);
}
