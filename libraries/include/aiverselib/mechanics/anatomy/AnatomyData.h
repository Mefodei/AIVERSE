#pragma once
// anatomy-damage: strict JSON profile loader with path-qualified JsonError diagnostics.
// Rejects unknown keys, out-of-range integers, bad enums, and invalid hierarchy trees.

#include "AnatomyBuilder.h"
#include "engine/data/Json.h"
#include <initializer_list>
#include <string>

namespace aiverse::lib::mechanics {

class AnatomyJsonReader final {
public:
    static AnatomyProfileDef parse(const Json& root, const std::string& path = "anatomy") {
        if (!root.isObject()) {
            throw JsonError(path + ": expected object");
        }
        checkAllowedKeys(root, path, {
            "id", "version", "maxActiveFragments", "maxGibsPerSever",
            "maxPersistentWounds", "damageConfig", "rules", "zones"
        });

        AnatomyProfileDef profile;
        profile.id = readInt(root, "id", path, 1, 1, 1000000000, true);
        profile.version = static_cast<uint32_t>(
            readInt(root, "version", path, 1, 1, 1000000, false));
        profile.maxActiveFragments = static_cast<uint32_t>(
            readInt(root, "maxActiveFragments", path, 32, 1,
                    static_cast<int64_t>(kAnatomyMaxActiveFragments), false));
        profile.maxGibsPerSever = static_cast<uint32_t>(
            readInt(root, "maxGibsPerSever", path, 4, 1,
                    static_cast<int64_t>(kAnatomyMaxGibsPerSever), false));
        profile.maxPersistentWounds = static_cast<uint32_t>(
            readInt(root, "maxPersistentWounds", path, 0, 0,
                    static_cast<int64_t>(kAnatomyMaxPersistentWounds), false));
        if (root.has("damageConfig")) {
            profile.damageConfig = parseDamageConfig(root["damageConfig"], path + ".damageConfig");
        }

        if (root.has("rules")) {
            profile.rules = parseRules(root["rules"], path + ".rules");
        }

        if (!root.has("zones") || !root["zones"].isArray()) {
            throw JsonError(path + ".zones: expected non-empty array");
        }
        const auto& zonesJson = root["zones"].items();
        if (zonesJson.empty() || zonesJson.size() > kAnatomyMaxZones) {
            throw JsonError(path + ".zones: must contain 1..64 zones");
        }
        for (std::size_t i = 0; i < zonesJson.size(); ++i) {
            const std::string zPath = path + ".zones[" + std::to_string(i) + "]";
            AnatomyZoneDef zone = parseZone(zonesJson[i], zPath);
            if (!profile.zones.emplace(zone.id, std::move(zone)).second) {
                throw JsonError(zPath + ".id: duplicate zone id");
            }
        }

        std::string validationError;
        if (!AnatomyProfileValidator::validate(profile, &validationError)) {
            throw JsonError(path + ": " + validationError);
        }
        return profile;
    }

    static AnatomyProfileDef parseText(const std::string& jsonText,
                                       const std::string& path = "anatomy") {
        return parse(Json::parse(jsonText), path);
    }

    static AnatomyProfileDef parseFile(const std::string& filePath,
                                       const std::string& path = "anatomy") {
        return parse(Json::parseFile(filePath), path);
    }

private:
    static void checkAllowedKeys(const Json& obj,
                                 const std::string& path,
                                 std::initializer_list<const char*> allowed) {
        for (const auto& [key, val] : obj.members()) {
            (void)val;
            bool known = false;
            for (const char* ok : allowed) {
                if (key == ok) {
                    known = true;
                    break;
                }
            }
            if (!known) {
                throw JsonError(path + "." + key + ": unknown key");
            }
        }
    }

    static int64_t readStrictIntNode(const Json& node,
                                     const std::string& path,
                                     int64_t minVal,
                                     int64_t maxVal) {
        if (!node.isNumber()) {
            throw JsonError(path + ": expected integer");
        }
        const std::string& lit = node.numberLiteral();
        if (lit.find('.') != std::string::npos || lit.find('e') != std::string::npos ||
            lit.find('E') != std::string::npos) {
            throw JsonError(path + ": fractional or exponent value not allowed");
        }
        const int64_t v = node.integer(minVal - 1);
        if (v < minVal || v > maxVal) {
            throw JsonError(path + ": value out of range [" +
                            std::to_string(minVal) + ".." + std::to_string(maxVal) + "]");
        }
        return v;
    }

    static int64_t readInt(const Json& obj,
                           const std::string& key,
                           const std::string& path,
                           int64_t defValue,
                           int64_t minVal,
                           int64_t maxVal,
                           bool required) {
        if (!obj.has(key)) {
            if (required) {
                throw JsonError(path + "." + key + ": required integer");
            }
            return defValue;
        }
        return readStrictIntNode(obj[key], path + "." + key, minVal, maxVal);
    }

    static bool readBool(const Json& obj,
                         const std::string& key,
                         const std::string& path,
                         bool defValue) {
        if (!obj.has(key)) {
            return defValue;
        }
        const Json& node = obj[key];
        if (node.type() != Json::Type::Bool) {
            throw JsonError(path + "." + key + ": expected boolean");
        }
        return node.boolean(defValue);
    }

    static std::string readString(const Json& obj,
                                  const std::string& key,
                                  const std::string& path,
                                  const std::string& defValue,
                                  bool required) {
        if (!obj.has(key)) {
            if (required) {
                throw JsonError(path + "." + key + ": required string");
            }
            return defValue;
        }
        if (!obj[key].isString()) {
            throw JsonError(path + "." + key + ": expected string");
        }
        return obj[key].str();
    }

    static Vec3 readMilliVec3(const Json& node, const std::string& path) {
        if (!node.isArray() || node.items().size() != 3) {
            throw JsonError(path + ": expected 3-element milli-unit integer array");
        }
        Fixed coords[3];
        for (std::size_t i = 0; i < 3; ++i) {
            const int64_t milli = readStrictIntNode(
                node[i], path + "[" + std::to_string(i) + "]", -100000000, 100000000);
            coords[i] = policyMilli(milli);
        }
        return Vec3{coords[0], coords[1], coords[2]};
    }

    static AnatomyDamageType parseDamageType(const std::string& name, const std::string& path) {
        if (name == "slash") return AnatomyDamageType::Slash;
        if (name == "blunt") return AnatomyDamageType::Blunt;
        if (name == "pierce") return AnatomyDamageType::Pierce;
        if (name == "ballistic") return AnatomyDamageType::Ballistic;
        if (name == "explosive") return AnatomyDamageType::Explosive;
        if (name == "thermal") return AnatomyDamageType::Thermal;
        if (name == "acid") return AnatomyDamageType::Acid;
        if (name == "custom0") return AnatomyDamageType::Custom0;
        if (name == "custom1") return AnatomyDamageType::Custom1;
        if (name == "custom2") return AnatomyDamageType::Custom2;
        if (name == "custom3") return AnatomyDamageType::Custom3;
        throw JsonError(path + ": unknown damage type '" + name + "'");
    }

    static AnatomyLayerKind parseLayerKind(const std::string& name, const std::string& path) {
        if (name == "armor") return AnatomyLayerKind::Armor;
        if (name == "skin") return AnatomyLayerKind::Skin;
        if (name == "flesh") return AnatomyLayerKind::Flesh;
        if (name == "bone") return AnatomyLayerKind::Bone;
        if (name == "internal") return AnatomyLayerKind::Internal;
        if (name == "shell") return AnatomyLayerKind::Shell;
        if (name == "mechanical") return AnatomyLayerKind::Mechanical;
        throw JsonError(path + ": unknown layer kind '" + name + "'");
    }

    static AnatomySupportRole parseSupportRole(const std::string& name, const std::string& path) {
        if (name == "none") return AnatomySupportRole::None;
        if (name == "leg") return AnatomySupportRole::Leg;
        if (name == "wheel") return AnatomySupportRole::Wheel;
        if (name == "wing") return AnatomySupportRole::Wing;
        if (name == "thruster") return AnatomySupportRole::Thruster;
        if (name == "arm") return AnatomySupportRole::Arm;
        throw JsonError(path + ": unknown support role '" + name + "'");
    }

    static AnatomyFractureStyle parseFractureStyle(const std::string& name, const std::string& path) {
        if (name == "none") return AnatomyFractureStyle::None;
        if (name == "plane_cut") return AnatomyFractureStyle::PlaneCut;
        if (name == "voronoi_3d") return AnatomyFractureStyle::Voronoi3D;
        if (name == "radial_glass") return AnatomyFractureStyle::RadialGlass;
        throw JsonError(path + ": unknown fracture style '" + name + "'");
    }

    static AnatomyDamageConfig parseDamageConfig(const Json& node, const std::string& path) {
        if (!node.isObject()) {
            throw JsonError(path + ": expected object");
        }
        checkAllowedKeys(node, path, {
            "allowDismemberment", "allowGibbing", "allowExitWounds", "allowCavityWounds",
            "severThresholdScaleMilli", "gibThresholdScaleMilli",
            "woundRadiusScaleMilli", "maxGibChunksPerZone"
        });
        AnatomyDamageConfig cfg;
        cfg.allowDismemberment = readBool(node, "allowDismemberment", path, true);
        cfg.allowGibbing = readBool(node, "allowGibbing", path, true);
        cfg.allowExitWounds = readBool(node, "allowExitWounds", path, true);
        cfg.allowCavityWounds = readBool(node, "allowCavityWounds", path, true);
        cfg.severThresholdScaleMilli = static_cast<int32_t>(
            readInt(node, "severThresholdScaleMilli", path, kAnatomyMilliScale, 0,
                    kAnatomyMaxMultiplierMilli, false));
        cfg.gibThresholdScaleMilli = static_cast<int32_t>(
            readInt(node, "gibThresholdScaleMilli", path, kAnatomyMilliScale, 0,
                    kAnatomyMaxMultiplierMilli, false));
        cfg.woundRadiusScaleMilli = static_cast<int32_t>(
            readInt(node, "woundRadiusScaleMilli", path, kAnatomyMilliScale, 100, 5000, false));
        cfg.maxGibChunksPerZone = static_cast<uint32_t>(
            readInt(node, "maxGibChunksPerZone", path, 0, 0,
                    static_cast<int64_t>(kAnatomyMaxGibsPerSever), false));
        return cfg;
    }

    static AnatomyCapabilityRules parseRules(const Json& node, const std::string& path) {
        if (!node.isObject()) {
            throw JsonError(path + ": expected object");
        }
        checkAllowedKeys(node, path, {
            "crawlSlotId", "crawlThresholdMilli", "knockdownSlotId", "knockdownDropMilli",
            "disarmSlotIds", "disarmThresholdMilli", "staggerTraumaThresholdMilli"
        });
        AnatomyCapabilityRules rules;
        rules.crawlSlotId = static_cast<int32_t>(
            readInt(node, "crawlSlotId", path, 0, 0, 1000000, false));
        rules.crawlThresholdMilli = static_cast<int32_t>(
            readInt(node, "crawlThresholdMilli", path, 450, 0, kAnatomyMilliScale, false));
        rules.knockdownSlotId = static_cast<int32_t>(
            readInt(node, "knockdownSlotId", path, 0, 0, 1000000, false));
        rules.knockdownDropMilli = static_cast<int32_t>(
            readInt(node, "knockdownDropMilli", path, 300, 0, kAnatomyMilliScale, false));
        rules.disarmThresholdMilli = static_cast<int32_t>(
            readInt(node, "disarmThresholdMilli", path, 250, 0, kAnatomyMilliScale, false));
        rules.staggerTraumaThresholdMilli = static_cast<int32_t>(
            readInt(node, "staggerTraumaThresholdMilli", path, 400, 0,
                    kAnatomyMaxLayerIntegrity, false));
        if (node.has("disarmSlotIds")) {
            const Json& arr = node["disarmSlotIds"];
            if (!arr.isArray() || arr.items().size() > kAnatomyMaxCapabilitySlots) {
                throw JsonError(path + ".disarmSlotIds: expected bounded integer array");
            }
            for (std::size_t i = 0; i < arr.items().size(); ++i) {
                const int64_t slot = readStrictIntNode(
                    arr[i], path + ".disarmSlotIds[" + std::to_string(i) + "]", 1, 1000000);
                rules.disarmSlotIds.push_back(static_cast<int32_t>(slot));
            }
        }
        return rules;
    }

    static AnatomyLayerDef parseLayer(const Json& node, const std::string& path) {
        if (!node.isObject()) {
            throw JsonError(path + ": expected object");
        }
        checkAllowedKeys(node, path, {
            "id", "kind", "maxIntegrity", "surfaceCueTag", "repairable",
            "damageMultMilli", "passThroughMilli"
        });
        AnatomyLayerDef layer;
        layer.id = static_cast<int32_t>(readInt(node, "id", path, 1, 1, 1000000, true));
        layer.kind = parseLayerKind(readString(node, "kind", path, "", true), path + ".kind");
        layer.maxIntegrity = static_cast<int32_t>(
            readInt(node, "maxIntegrity", path, 1000, 1, kAnatomyMaxLayerIntegrity, true));
        layer.surfaceCueTag = static_cast<int32_t>(
            readInt(node, "surfaceCueTag", path, 0, 0, 1000000, false));
        layer.repairable = readBool(node, "repairable", path, true);

        if (node.has("damageMultMilli")) {
            const Json& mapNode = node["damageMultMilli"];
            if (!mapNode.isObject()) {
                throw JsonError(path + ".damageMultMilli: expected object");
            }
            for (const auto& [k, v] : mapNode.members()) {
                const auto dtype = parseDamageType(k, path + ".damageMultMilli." + k);
                const int64_t mult = readStrictIntNode(
                    v, path + ".damageMultMilli." + k, 0, kAnatomyMaxMultiplierMilli);
                layer.damageMultMilli[anatomyDamageTypeIndex(dtype)] = static_cast<int32_t>(mult);
            }
        }

        if (node.has("passThroughMilli")) {
            const Json& mapNode = node["passThroughMilli"];
            if (!mapNode.isObject()) {
                throw JsonError(path + ".passThroughMilli: expected object");
            }
            for (const auto& [k, v] : mapNode.members()) {
                const auto dtype = parseDamageType(k, path + ".passThroughMilli." + k);
                const int64_t pass = readStrictIntNode(
                    v, path + ".passThroughMilli." + k, 0, kAnatomyMilliScale);
                layer.passThroughMilli[anatomyDamageTypeIndex(dtype)] = static_cast<int32_t>(pass);
            }
        }
        return layer;
    }

    static CombatShape parseShape(const Json& node, const std::string& path) {
        if (!node.isObject()) {
            throw JsonError(path + ": expected object");
        }
        const std::string kindStr = readString(node, "kind", path, "", true);
        CombatShape shape;
        if (kindStr == "sphere") {
            checkAllowedKeys(node, path, {"kind", "aMilli", "radiusMilli"});
            shape.kind = ShapeKind::Sphere;
            shape.a = readMilliVec3(node["aMilli"], path + ".aMilli");
            shape.radius = policyMilli(readInt(node, "radiusMilli", path, 0, 1, 1000000, true));
        } else if (kindStr == "capsule") {
            checkAllowedKeys(node, path, {"kind", "aMilli", "bMilli", "radiusMilli"});
            shape.kind = ShapeKind::Capsule;
            shape.a = readMilliVec3(node["aMilli"], path + ".aMilli");
            shape.b = readMilliVec3(node["bMilli"], path + ".bMilli");
            shape.radius = policyMilli(readInt(node, "radiusMilli", path, 0, 1, 1000000, true));
        } else if (kindStr == "box") {
            checkAllowedKeys(node, path, {"kind", "aMilli", "halfMilli", "yawMilliTurns"});
            shape.kind = ShapeKind::Box;
            shape.a = readMilliVec3(node["aMilli"], path + ".aMilli");
            shape.half = readMilliVec3(node["halfMilli"], path + ".halfMilli");
            shape.yaw = policyMilli(readInt(node, "yawMilliTurns", path, 0, -1000, 1000, false));
        } else {
            throw JsonError(path + ".kind: expected sphere, capsule or box");
        }
        if (!valid(shape)) {
            throw JsonError(path + ": invalid CombatShape geometry");
        }
        return shape;
    }

    static void parseZoneScalars(const Json& node, const std::string& path, AnatomyZoneDef& zone) {
        zone.id = readInt(node, "id", path, 0, 1, 1000000000, true);
        zone.parentId = readInt(node, "parentId", path, 0, 0, 1000000000, false);
        zone.name = readString(node, "name", path, "", false);
        zone.visualBoneId = static_cast<int32_t>(readInt(node, "visualBoneId", path, 0, 0, 1000000, false));
        zone.stumpCapId = static_cast<int32_t>(readInt(node, "stumpCapId", path, 0, 0, 1000000, false));
        zone.massMilli = static_cast<int32_t>(readInt(node, "massMilli", path, 1000, 1, 100000000, false));
        zone.vital = readBool(node, "vital", path, false);
        zone.severable = readBool(node, "severable", path, true);
        zone.gibable = readBool(node, "gibable", path, true);
        zone.regrowable = readBool(node, "regrowable", path, false);
        zone.bodyDamageScaleMilli = static_cast<int32_t>(
            readInt(node, "bodyDamageScaleMilli", path, 1000, 0, kAnatomyMaxMultiplierMilli, false));
        zone.fractureBoneRatioMilli = static_cast<int32_t>(
            readInt(node, "fractureBoneRatioMilli", path, 350, 0, kAnatomyMilliScale, false));
        zone.severIntegrityThresholdMilli = static_cast<int32_t>(
            readInt(node, "severIntegrityThresholdMilli", path, 0, 0, kAnatomyMilliScale, false));
        zone.gibOverkillMultiplierMilli = static_cast<int32_t>(
            readInt(node, "gibOverkillMultiplierMilli", path, 2000, 0, kAnatomyMaxMultiplierMilli, false));
        if (node.has("localBoneAxisMilli")) {
            zone.localBoneAxis = readMilliVec3(node["localBoneAxisMilli"], path + ".localBoneAxisMilli");
        }
        zone.cutAngleCosMaxMilli = static_cast<int32_t>(
            readInt(node, "cutAngleCosMaxMilli", path, 450, 0, kAnatomyMilliScale, false));
        zone.severAngleBonusMilli = static_cast<int32_t>(
            readInt(node, "severAngleBonusMilli", path, 500, 0, kAnatomyMaxMultiplierMilli, false));
    }

    static void parseZoneLayers(const Json& node, const std::string& path, AnatomyZoneDef& zone) {
        if (!node.has("layers") || !node["layers"].isArray()) {
            throw JsonError(path + ".layers: expected non-empty array");
        }
        const auto& layersArr = node["layers"].items();
        if (layersArr.empty() || layersArr.size() > kAnatomyMaxLayersPerZone) {
            throw JsonError(path + ".layers: must contain 1..8 layers");
        }
        for (std::size_t i = 0; i < layersArr.size(); ++i) {
            zone.layers.push_back(
                parseLayer(layersArr[i], path + ".layers[" + std::to_string(i) + "]"));
        }
    }

    static void parseZoneCapabilities(const Json& node, const std::string& path, AnatomyZoneDef& zone) {
        if (!node.has("capabilities")) return;
        const Json& capsNode = node["capabilities"];
        if (!capsNode.isArray() || capsNode.items().size() > kAnatomyMaxCapabilitySlots) {
            throw JsonError(path + ".capabilities: expected bounded array");
        }
        for (std::size_t i = 0; i < capsNode.items().size(); ++i) {
            const std::string cPath = path + ".capabilities[" + std::to_string(i) + "]";
            const Json& cn = capsNode[i];
            if (!cn.isObject()) {
                throw JsonError(cPath + ": expected object");
            }
            checkAllowedKeys(cn, cPath, {"slotId", "intactMilli", "fracturedMilli", "severedMilli"});
            AnatomyCapabilityContribution cap;
            cap.slotId = static_cast<int32_t>(readInt(cn, "slotId", cPath, 0, 1, 1000000, true));
            cap.intactMilli = static_cast<int32_t>(
                readInt(cn, "intactMilli", cPath, 0, 0, kAnatomyMilliScale, true));
            cap.fracturedMilli = static_cast<int32_t>(
                readInt(cn, "fracturedMilli", cPath, 0, 0, kAnatomyMilliScale, false));
            cap.severedMilli = static_cast<int32_t>(
                readInt(cn, "severedMilli", cPath, 0, 0, kAnatomyMilliScale, false));
            zone.capabilities.push_back(cap);
        }
    }

    static void parseZoneMetadata(const Json& node, const std::string& path, AnatomyZoneDef& zone) {
        zone.cutWoundType = readInt(node, "cutWoundType", path, 0, 0, 1000000, false);
        zone.fractureWoundType = readInt(node, "fractureWoundType", path, 0, 0, 1000000, false);
        zone.severWoundType = readInt(node, "severWoundType", path, 0, 0, 1000000, false);
        if (node.has("supportRole")) {
            zone.supportRole = parseSupportRole(
                readString(node, "supportRole", path, "none", true), path + ".supportRole");
        }
        if (node.has("fractureStyle")) {
            zone.fractureStyle = parseFractureStyle(
                readString(node, "fractureStyle", path, "none", true), path + ".fractureStyle");
        }
        zone.capSurfaceTag = static_cast<int32_t>(readInt(node, "capSurfaceTag", path, 0, 0, 1000000, false));
    }

    static AnatomyZoneDef parseZone(const Json& node, const std::string& path) {
        if (!node.isObject()) {
            throw JsonError(path + ": expected object");
        }
        checkAllowedKeys(node, path, {
            "id", "parentId", "name", "visualBoneId", "stumpCapId", "massMilli",
            "vital", "severable", "gibable", "regrowable",
            "bodyDamageScaleMilli", "fractureBoneRatioMilli",
            "severIntegrityThresholdMilli", "gibOverkillMultiplierMilli",
            "localBoneAxisMilli", "cutAngleCosMaxMilli", "severAngleBonusMilli",
            "shape", "layers", "capabilities",
            "cutWoundType", "fractureWoundType", "severWoundType",
            "supportRole", "fractureStyle", "capSurfaceTag"
        });

        AnatomyZoneDef zone;
        parseZoneScalars(node, path, zone);
        if (node.has("shape")) {
            zone.hasLocalShape = true;
            zone.localShape = parseShape(node["shape"], path + ".shape");
        }
        parseZoneLayers(node, path, zone);
        parseZoneCapabilities(node, path, zone);
        parseZoneMetadata(node, path, zone);
        return zone;
    }
};

inline AnatomyProfileDef readAnatomyProfile(const Json& root) {
    return AnatomyJsonReader::parse(root);
}

inline AnatomyProfileDef readAnatomyProfileText(const std::string& jsonText) {
    return AnatomyJsonReader::parseText(jsonText);
}

} // namespace aiverse::lib::mechanics
