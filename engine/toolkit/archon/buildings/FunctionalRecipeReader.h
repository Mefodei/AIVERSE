#pragma once
// ARCHON functional building recipe JSON parser.
// Reads a portable JSON recipe (independent of visual style) and validates it.

#include "../../BuildingStructureGraph.h"
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::lib::systems::archon {

class FunctionalRecipeReader final {
public:
    static FunctionalBuildingRecipe read(const Json& json,
                                         const std::string& path = "building.features") {
        if (!json.isObject()) {
            throw JsonError(path + ": expected object");
        }
        FunctionalBuildingRecipe recipe;
        parseDimensionsAndRoof(json, path, recipe);
        parseInteriorSettings(json, path, recipe);
        parseDamageZones(json, path, recipe);
        parseRoomUses(json, path, recipe);
        parseFootprints(json, path, recipe);
        parseExteriorOptions(json, path, recipe);
        parseFeatures(json, path, recipe);

        const std::string error = validateFunctionalRecipe(recipe);
        if (!error.empty()) {
            throw JsonError(path + ": " + error);
        }
        return recipe;
    }

private:
    static float parseNumber(const Json& value, const std::string& fieldPath) {
        if (!value.isNumber()) {
            throw JsonError(fieldPath + ": expected number");
        }
        const double number = value.toDouble();
        if (!std::isfinite(number) || std::abs(number) > 1000000.0) {
            throw JsonError(fieldPath + ": invalid finite number");
        }
        return static_cast<float>(number);
    }

    static void parseDimensionsAndRoof(const Json& json, const std::string& path,
                                       FunctionalBuildingRecipe& recipe) {
        if (json.has("width")) recipe.width = parseNumber(json["width"], path + ".width");
        if (json.has("height")) recipe.height = parseNumber(json["height"], path + ".height");
        if (json.has("depth")) recipe.depth = parseNumber(json["depth"], path + ".depth");
        if (json.has("roofRise")) recipe.roofRise = parseNumber(json["roofRise"], path + ".roofRise");

        if (json.has("roofProfile")) {
            if (!json["roofProfile"].isString()) {
                throw JsonError(path + ".roofProfile: expected string");
            }
            bool found = false;
            for (int i = 0; i <= static_cast<int>(FunctionalRoofProfile::Pagoda); ++i) {
                const auto profile = static_cast<FunctionalRoofProfile>(i);
                if (json["roofProfile"].str() == functionalRoofProfileName(profile)) {
                    recipe.roofProfile = profile;
                    found = true;
                    break;
                }
            }
            if (!found) {
                throw JsonError(path + ".roofProfile: unknown profile");
            }
        }

        if (json.has("seed")) {
            const auto& value = json["seed"];
            if (!value.isNumber()) {
                throw JsonError(path + ".seed: expected integer");
            }
            const double num = value.toDouble(-1);
            if (!std::isfinite(num) || num < 0.0 || std::floor(num) != num || num > 2147483647.0) {
                throw JsonError(path + ".seed: expected integer from 0 to 2147483647");
            }
            recipe.seed = static_cast<uint64_t>(num);
        }

        if (json.has("floors")) {
            const double num = json["floors"].toDouble(-1);
            if (!json["floors"].isNumber() || num < 1 || num > 8 || std::floor(num) != num) {
                throw JsonError(path + ".floors: expected integer 1..8");
            }
            recipe.floors = static_cast<uint32_t>(num);
        }

        for (const char* key : {"roomsX", "roomsZ"}) {
            if (!json.has(key)) continue;
            const double num = json[key].toDouble(-1);
            if (!json[key].isNumber() || num < 1 || num > 6 || std::floor(num) != num) {
                throw JsonError(path + "." + key + ": expected integer 1..6");
            }
            if (std::string(key) == "roomsX") recipe.roomsX = static_cast<uint32_t>(num);
            else recipe.roomsZ = static_cast<uint32_t>(num);
        }
    }

    static void parseInteriorSettings(const Json& json, const std::string& path,
                                      FunctionalBuildingRecipe& recipe) {
        for (const char* key : {"interiorLighting", "interiorDecor"}) {
            if (!json.has(key)) continue;
            if (json[key].type() != Json::Type::Bool) {
                throw JsonError(path + "." + key + ": expected boolean");
            }
            if (std::string(key) == "interiorLighting") recipe.interiorLighting = json.getBool(key);
            else recipe.interiorDecor = json.getBool(key);
        }

        if (json.has("interiorProfile")) {
            bool found = false;
            for (int i = 0; i <= static_cast<int>(BuildingInteriorProfile::Mixed); ++i) {
                const auto profile = static_cast<BuildingInteriorProfile>(i);
                if (json.getStr("interiorProfile") == buildingInteriorProfileName(profile)) {
                    recipe.interiorProfile = profile;
                    found = true;
                    break;
                }
            }
            if (!found) {
                throw JsonError(path + ".interiorProfile: unknown profile");
            }
        }

        if (json.has("furnitureDensity")) {
            const auto& value = json["furnitureDensity"];
            const double num = value.toDouble(-1);
            if (!value.isNumber() || num < 0 || num > 4 || std::floor(num) != num) {
                throw JsonError(path + ".furnitureDensity: expected integer 0..4");
            }
            recipe.furnitureDensity = static_cast<uint32_t>(num);
        }
    }

    static void parseDamageZones(const Json& json, const std::string& path,
                                 FunctionalBuildingRecipe& recipe) {
        if (!json.has("damageZones")) return;
        const auto& list = json["damageZones"];
        if (!list.isArray() || list.size() > 16) {
            throw JsonError(path + ".damageZones: expected up to sixteen zones");
        }
        for (const auto& item : list.items()) {
            if (!item.isObject()) {
                throw JsonError(path + ".damageZones: expected object");
            }
            BuildingDamageZone zone;
            const std::string kind = item.getStr("kind");
            if (kind == "wall") zone.kind = BuildingDamageKind::Wall;
            else if (kind == "window") zone.kind = BuildingDamageKind::Window;
            else if (kind == "roof") zone.kind = BuildingDamageKind::Roof;
            else throw JsonError(path + ".damageZones: unknown target");

            for (const char* key : {"minimum", "maximum"}) {
                const auto& bounds = item[key];
                if (!bounds.isArray() || bounds.size() != 3) {
                    throw JsonError(path + ".damageZones: expected XYZ bounds");
                }
                auto& dst = (std::string(key) == "minimum") ? zone.minimum : zone.maximum;
                for (size_t i = 0; i < 3; ++i) {
                    dst[i] = parseNumber(bounds[i], path + ".damageZones." + key);
                }
            }
            recipe.damageZones.push_back(zone);
        }
    }

    static void parseRoomUses(const Json& json, const std::string& path,
                              FunctionalBuildingRecipe& recipe) {
        if (!json.has("roomUses")) return;
        const auto& list = json["roomUses"];
        if (!list.isArray() || list.size() > 128) {
            throw JsonError(path + ".roomUses: expected bounded array");
        }
        for (const auto& item : list.items()) {
            if (!item.isObject()) {
                throw JsonError(path + ".roomUses: expected object");
            }
            BuildingRoomUseOverride edit;
            auto parseCellIndex = [&](const char* key) {
                const auto& value = item[key];
                const double num = value.toDouble(-1);
                if (!value.isNumber() || num < 0 || num > 7 || std::floor(num) != num) {
                    throw JsonError(path + ".roomUses: invalid cell index");
                }
                return static_cast<uint32_t>(num);
            };
            edit.floor = parseCellIndex("floor");
            edit.x = parseCellIndex("x");
            edit.z = parseCellIndex("z");
            edit.overrideUse = item.has("use") && item.getStr("use") != "auto";
            if (item.has("use") && !item["use"].isString()) {
                throw JsonError(path + ".roomUses: use must be a string");
            }
            if (edit.overrideUse) {
                bool found = false;
                for (int i = 0; i <= static_cast<int>(BuildingRoomUse::Empty); ++i) {
                    const auto use = static_cast<BuildingRoomUse>(i);
                    if (item.getStr("use") == buildingRoomUseName(use)) {
                        edit.use = use;
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    throw JsonError(path + ".roomUses: unknown room use");
                }
            }
            if (item.has("furnitureDensity")) {
                const auto& value = item["furnitureDensity"];
                const double num = value.toDouble(-1);
                if (!value.isNumber() || num < 0 || num > 4 || std::floor(num) != num) {
                    throw JsonError(path + ".roomUses: invalid furniture density");
                }
                edit.furnitureDensity = static_cast<int8_t>(num);
            }
            for (const char* key : {"lighting", "decor"}) {
                if (!item.has(key)) continue;
                if (item[key].type() != Json::Type::Bool) {
                    throw JsonError(path + ".roomUses: expected boolean");
                }
                (std::string(key) == "lighting" ? edit.lighting : edit.decor) =
                    item.getBool(key) ? 1 : 0;
            }
            recipe.roomUses.push_back(edit);
        }
    }

    static void parseFootprints(const Json& json, const std::string& path,
                                FunctionalBuildingRecipe& recipe) {
        if (json.has("cornerChamfers")) {
            const auto& cuts = json["cornerChamfers"];
            if (!cuts.isArray() || cuts.size() != 4) {
                throw JsonError(path + ".cornerChamfers: expected four cut distances");
            }
            for (size_t i = 0; i < 4; ++i) {
                recipe.cornerChamfers[i] = parseNumber(cuts[i], path + ".cornerChamfers");
            }
        }
        if (json.has("walkableSetbacks")) {
            if (json["walkableSetbacks"].type() != Json::Type::Bool) {
                throw JsonError(path + ".walkableSetbacks: expected boolean");
            }
            recipe.walkableSetbacks = json.getBool("walkableSetbacks");
        }
        if (json.has("floorFootprints")) {
            const auto& masks = json["floorFootprints"];
            if (!masks.isArray() || masks.size() > 8) {
                throw JsonError(path + ".floorFootprints: expected up to eight masks");
            }
            for (const auto& mask : masks.items()) {
                if (!mask.isArray() || mask.size() > 6) {
                    throw JsonError(path + ".floorFootprints: invalid mask");
                }
                std::vector<std::string> rows;
                for (const auto& row : mask.items()) {
                    if (!row.isString() || row.str().size() > 6) {
                        throw JsonError(path + ".floorFootprints: invalid row");
                    }
                    rows.push_back(row.str());
                }
                recipe.floorFootprints.push_back(std::move(rows));
            }
        }
        if (json.has("footprint")) {
            const auto& rows = json["footprint"];
            if (!rows.isArray() || rows.size() > 6) {
                throw JsonError(path + ".footprint: expected up to six binary rows");
            }
            for (const auto& row : rows.items()) {
                if (!row.isString() || row.str().size() > 6) {
                    throw JsonError(path + ".footprint: invalid row");
                }
                recipe.footprint.push_back(row.str());
            }
        }
    }

    static void parseExteriorOptions(const Json& json, const std::string& path,
                                     FunctionalBuildingRecipe& recipe) {
        if (json.has("pgsExterior")) {
            if (json["pgsExterior"].type() != Json::Type::Bool) {
                throw JsonError(path + ".pgsExterior: expected boolean");
            }
            recipe.pgsExterior = json.getBool("pgsExterior");
        }
        if (json.has("footingDepth")) {
            recipe.footingDepth = parseNumber(json["footingDepth"], path + ".footingDepth");
            if (recipe.footingDepth < 0.f || recipe.footingDepth > 8.f) {
                throw JsonError(path + ".footingDepth: expected 0..8");
            }
        }
        if (json.has("detailMode")) {
            const std::string mode = json.getStr("detailMode");
            if (mode == "standard") recipe.detailMode = 0;
            else if (mode == "strata") recipe.detailMode = 1;
            else throw JsonError(path + ".detailMode: expected standard or strata");
        }
        if (json.has("targetTriangles")) {
            const double count = json["targetTriangles"].toDouble(-1);
            if (!json["targetTriangles"].isNumber() || !std::isfinite(count) ||
                count < 0 || count > 2000000.0 || std::floor(count) != count) {
                throw JsonError(path + ".targetTriangles: expected integer 0..2000000");
            }
            recipe.targetTriangles = static_cast<uint32_t>(count);
        }
        if (json.has("facadeSign")) {
            if (!json["facadeSign"].isString()) {
                throw JsonError(path + ".facadeSign: expected string");
            }
            recipe.facadeSign = json.getStr("facadeSign");
        }
        if (json.has("roofParapet")) {
            if (json["roofParapet"].type() != Json::Type::Bool) {
                throw JsonError(path + ".roofParapet: expected boolean");
            }
            recipe.roofParapet = json.getBool("roofParapet");
        }
    }

    static void applyFeatureDefaults(BuildingFeature& feature) {
        switch (feature.kind) {
            case BuildingFeatureKind::LargeGate:   feature.width = 5.f;   feature.height = 4.5f; break;
            case BuildingFeatureKind::SmallGate:   feature.width = 2.6f;  feature.height = 2.8f; break;
            case BuildingFeatureKind::SlidingRoof: feature.width = 4.f;   feature.depth = 4.f;   break;
            case BuildingFeatureKind::Window:      feature.width = 1.6f;  feature.height = 1.1f; feature.sill = 0.9f; break;
            case BuildingFeatureKind::Stairs:      feature.width = 2.6f;  feature.depth = 6.6f;  feature.height = 0.f; break;
            case BuildingFeatureKind::Elevator:    feature.width = 2.f;   feature.depth = 2.f;   feature.height = 0.f; break;
            case BuildingFeatureKind::FireEscape:  feature.width = 4.2f;  feature.depth = 1.35f; feature.height = 0.f; break;
            case BuildingFeatureKind::Ladder:      feature.width = 0.52f; feature.depth = 0.35f; feature.height = 0.f; break;
            case BuildingFeatureKind::PersonnelDoor: break;
        }
    }

    static BuildingFeature parseFeature(const Json& item, const std::string& label) {
        if (!item.isObject() || !item["kind"].isString()) {
            throw JsonError(label + ".kind: expected feature kind");
        }
        BuildingFeature feature;
        const std::string kind = item["kind"].str();
        if (kind == "large-gate") feature.kind = BuildingFeatureKind::LargeGate;
        else if (kind == "small-gate") feature.kind = BuildingFeatureKind::SmallGate;
        else if (kind == "personnel-door") feature.kind = BuildingFeatureKind::PersonnelDoor;
        else if (kind == "sliding-roof") feature.kind = BuildingFeatureKind::SlidingRoof;
        else if (kind == "window") feature.kind = BuildingFeatureKind::Window;
        else if (kind == "stairs") feature.kind = BuildingFeatureKind::Stairs;
        else if (kind == "elevator") feature.kind = BuildingFeatureKind::Elevator;
        else if (kind == "fire-escape") feature.kind = BuildingFeatureKind::FireEscape;
        else if (kind == "ladder") feature.kind = BuildingFeatureKind::Ladder;
        else throw JsonError(label + ".kind: unknown building property '" + kind + "'");

        applyFeatureDefaults(feature);

        if (item.has("stairKind")) {
            const std::string sk = item.getStr("stairKind");
            if (sk == "switchback") feature.stairKind = BuildingStairKind::Switchback;
            else if (sk == "public-u") feature.stairKind = BuildingStairKind::PublicU;
            else if (sk == "straight") feature.stairKind = BuildingStairKind::Straight;
            else if (sk == "spiral") feature.stairKind = BuildingStairKind::Spiral;
            else throw JsonError(label + ".stairKind: expected switchback, public-u, straight or spiral");
        }
        if (item.has("stairMaterial")) {
            const std::string sm = item.getStr("stairMaterial");
            if (sm == "rc" || sm == "concrete") feature.stairMaterial = BuildingStairMaterial::Concrete;
            else if (sm == "steel") feature.stairMaterial = BuildingStairMaterial::Steel;
            else if (sm == "timber" || sm == "wood") feature.stairMaterial = BuildingStairMaterial::Timber;
            else if (sm == "stone") feature.stairMaterial = BuildingStairMaterial::Stone;
            else throw JsonError(label + ".stairMaterial: expected rc, steel, timber or stone");
        }
        if (item.has("shaftKind")) {
            const std::string sh = item.getStr("shaftKind");
            if (sh == "open") feature.shaftKind = BuildingElevatorShaftKind::Open;
            else if (sh == "concrete") feature.shaftKind = BuildingElevatorShaftKind::Concrete;
            else if (sh == "steel-frame") feature.shaftKind = BuildingElevatorShaftKind::SteelFrame;
            else if (sh == "glass") feature.shaftKind = BuildingElevatorShaftKind::Glass;
            else throw JsonError(label + ".shaftKind: expected open, concrete, steel-frame or glass");
        }
        if (item.has("safetyCage")) {
            if (item["safetyCage"].type() != Json::Type::Bool) {
                throw JsonError(label + ".safetyCage: expected boolean");
            }
            feature.safetyCage = item.getBool("safetyCage");
        }
        if (item.has("roofAccess")) {
            if (item["roofAccess"].type() != Json::Type::Bool) {
                throw JsonError(label + ".roofAccess: expected boolean");
            }
            feature.roofAccess = item.getBool("roofAccess");
        }
        if (item.has("landingDepth")) {
            feature.landingDepth = parseNumber(item["landingDepth"], label + ".landingDepth");
        }
        if (item.has("side")) {
            if (!item["side"].isString()) {
                throw JsonError(label + ".side: expected string");
            }
            const std::string side = item["side"].str();
            if (side == "front") feature.side = BuildingFeatureSide::Front;
            else if (side == "back") feature.side = BuildingFeatureSide::Back;
            else if (side == "left") feature.side = BuildingFeatureSide::Left;
            else if (side == "right") feature.side = BuildingFeatureSide::Right;
            else throw JsonError(label + ".side: expected front, back, left or right");
        }
        if (item.has("balconyDepth")) {
            feature.balconyDepth = parseNumber(item["balconyDepth"], label + ".balconyDepth");
        }
        if (item.has("balconySupport")) {
            const std::string support = item.getStr("balconySupport");
            if (support == "cantilever") feature.balconySupport = BuildingBalconySupport::Cantilever;
            else if (support == "columns") feature.balconySupport = BuildingBalconySupport::Columns;
            else throw JsonError(label + ".balconySupport: expected cantilever or columns");
        }
        if (item.has("wallLine")) {
            const auto& value = item["wallLine"];
            const double num = value.toDouble(-2);
            if (!value.isNumber() || num < -1 || num > 6 || std::floor(num) != num) {
                throw JsonError(label + ".wallLine: expected integer -1..6");
            }
            feature.wallLine = static_cast<int>(num);
        }
        if (item.has("count")) {
            const float count = parseNumber(item["count"], label + ".count");
            if (count < 1 || count > 8 || std::floor(count) != count) {
                throw JsonError(label + ".count: expected integer 1..8");
            }
            feature.count = static_cast<uint32_t>(count);
        }
        if (item.has("width")) feature.width = parseNumber(item["width"], label + ".width");
        if (item.has("height")) feature.height = parseNumber(item["height"], label + ".height");
        if (item.has("depth")) feature.depth = parseNumber(item["depth"], label + ".depth");
        if (item.has("open")) feature.open = parseNumber(item["open"], label + ".open");
        if (item.has("position")) feature.position = parseNumber(item["position"], label + ".position");
        if (item.has("positionZ")) feature.positionZ = parseNumber(item["positionZ"], label + ".positionZ");
        if (item.has("spacing")) feature.spacing = parseNumber(item["spacing"], label + ".spacing");
        if (item.has("sill")) feature.sill = parseNumber(item["sill"], label + ".sill");
        if (item.has("operable")) {
            if (item["operable"].type() != Json::Type::Bool) throw JsonError(label + ".operable: expected boolean");
            feature.operable = item.getBool("operable");
        }
        if (item.has("floor")) {
            const double num = item["floor"].toDouble(-1);
            if (!item["floor"].isNumber() || num < 0 || num > 7 || std::floor(num) != num) {
                throw JsonError(label + ".floor: expected integer 0..7");
            }
            feature.floor = static_cast<uint32_t>(num);
        }
        return feature;
    }

    static void parseFeatures(const Json& json, const std::string& path,
                              FunctionalBuildingRecipe& recipe) {
        if (!json.has("features")) return;
        const auto& list = json["features"];
        if (!list.isArray()) {
            throw JsonError(path + ".features: expected array");
        }
        for (size_t i = 0; i < list.size(); ++i) {
            const std::string label = path + ".features[" + std::to_string(i) + "]";
            recipe.features.push_back(parseFeature(list[i], label));
        }
    }
};

} // namespace aiverse::lib::systems::archon
