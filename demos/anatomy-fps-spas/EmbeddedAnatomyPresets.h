#pragma once
// Self-contained embedded fallback presets for standalone double-click launch of
// aiverse_demo_anatomy_fps_spas.exe without external JSON files.
// Mirrors examples/libraries/mechanics/anatomy/humanoid_sof.json and humanoid_flesh.json
// verbatim and is enforced for 100% field-by-field parity by tests/libraries/anatomy_tests.cpp.

#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <string>

namespace aiverse::demo::anatomy_fps {

inline std::string embeddedHumanoidSofJson() {
    return std::string(R"AIV_JSON(
{
  "id": 1001,
  "version": 1,
  "maxActiveFragments": 32,
  "maxGibsPerSever": 5,
  "rules": {
    "crawlSlotId": 1,
    "crawlThresholdMilli": 500,
    "knockdownSlotId": 1,
    "knockdownDropMilli": 300,
    "disarmSlotIds": [2, 3],
    "disarmThresholdMilli": 400,
    "staggerTraumaThresholdMilli": 350
  },
  "zones": [
    {
      "id": 1, "parentId": 0, "name": "pelvis", "visualBoneId": 1, "stumpCapId": 101, "massMilli": 14000,
      "vital": false, "severable": false, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 1000, "fractureBoneRatioMilli": 300, "gibOverkillMultiplierMilli": 450,
      "localBoneAxisMilli": [0, 1000, 0],
      "shape": {"kind": "box", "aMilli": [0, 970, 0], "halfMilli": [170, 110, 120]},
      "layers": [{"id": 1, "kind": "bone", "maxIntegrity": 1200, "surfaceCueTag": 3}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 2, "parentId": 1, "name": "spine_01", "visualBoneId": 2, "stumpCapId": 102, "massMilli": 12000,
      "vital": true, "severable": false, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 1100, "fractureBoneRatioMilli": 250, "gibOverkillMultiplierMilli": 450,
      "localBoneAxisMilli": [0, 1000, 0],
      "shape": {"kind": "box", "aMilli": [0, 1160, 0], "halfMilli": [165, 110, 115]},
      "layers": [{"id": 1, "kind": "flesh", "maxIntegrity": 1100, "surfaceCueTag": 3}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 3, "parentId": 2, "name": "spine_03", "visualBoneId": 3, "stumpCapId": 103, "massMilli": 16000,
      "vital": true, "severable": false, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 1250, "fractureBoneRatioMilli": 250, "gibOverkillMultiplierMilli": 450,
      "localBoneAxisMilli": [0, 1000, 0],
      "shape": {"kind": "box", "aMilli": [0, 1360, 0], "halfMilli": [190, 125, 125]},
      "layers": [{"id": 1, "kind": "bone", "maxIntegrity": 1300, "surfaceCueTag": 3}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 4, "parentId": 3, "name": "head", "visualBoneId": 4, "stumpCapId": 104, "massMilli": 4800,
      "vital": true, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 2500, "fractureBoneRatioMilli": 350, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1200,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "sphere", "aMilli": [0, 1650, 0], "radiusMilli": 145},
      "layers": [{"id": 1, "kind": "bone", "maxIntegrity": 450, "surfaceCueTag": 4}],
      "capabilities": [{"slotId": 4, "intactMilli": 1000, "fracturedMilli": 400, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 5, "parentId": 3, "name": "upperarm_l", "visualBoneId": 5, "stumpCapId": 105, "massMilli": 2400,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 700, "fractureBoneRatioMilli": 350, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1800,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [250, 1430, 0], "bMilli": [260, 1130, 0], "radiusMilli": 80},
      "layers": [{"id": 1, "kind": "bone", "maxIntegrity": 500, "surfaceCueTag": 3}],
      "capabilities": [{"slotId": 2, "intactMilli": 150, "fracturedMilli": 60, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 6, "parentId": 5, "name": "lowerarm_l", "visualBoneId": 6, "stumpCapId": 106, "massMilli": 1600,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 550, "fractureBoneRatioMilli": 350, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1600,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [260, 1110, 0], "bMilli": [265, 870, 0], "radiusMilli": 68},
      "layers": [{"id": 1, "kind": "bone", "maxIntegrity": 380, "surfaceCueTag": 3}],
      "capabilities": [{"slotId": 2, "intactMilli": 200, "fracturedMilli": 80, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 7, "parentId": 6, "name": "hand_l", "visualBoneId": 7, "stumpCapId": 107, "massMilli": 600,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 400, "fractureBoneRatioMilli": 350, "severIntegrityThresholdMilli": 150,
      "gibOverkillMultiplierMilli": 1500,
      "localBoneAxisMilli": [0, 1000, 0],
      "shape": {"kind": "sphere", "aMilli": [265, 790, 10], "radiusMilli": 70},
      "layers": [{"id": 1, "kind": "bone", "maxIntegrity": 260, "surfaceCueTag": 3}],
      "capabilities": [{"slotId": 2, "intactMilli": 650, "fracturedMilli": 100, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 8, "parentId": 3, "name": "upperarm_r", "visualBoneId": 8, "stumpCapId": 108, "massMilli": 2400,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 700, "fractureBoneRatioMilli": 350, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1800,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [-250, 1430, 0], "bMilli": [-260, 1130, 0], "radiusMilli": 80},
      "layers": [{"id": 1, "kind": "bone", "maxIntegrity": 500, "surfaceCueTag": 3}],
      "capabilities": [{"slotId": 3, "intactMilli": 150, "fracturedMilli": 60, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 9, "parentId": 8, "name": "lowerarm_r", "visualBoneId": 9, "stumpCapId": 109, "massMilli": 1600,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 550, "fractureBoneRatioMilli": 350, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1600,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [-260, 1110, 0], "bMilli": [-265, 870, 0], "radiusMilli": 68},
      "layers": [{"id": 1, "kind": "bone", "maxIntegrity": 380, "surfaceCueTag": 3}],
      "capabilities": [{"slotId": 3, "intactMilli": 200, "fracturedMilli": 80, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 10, "parentId": 9, "name": "hand_r", "visualBoneId": 10, "stumpCapId": 110, "massMilli": 600,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 400, "fractureBoneRatioMilli": 350, "severIntegrityThresholdMilli": 150,
      "gibOverkillMultiplierMilli": 1500,
      "localBoneAxisMilli": [0, 1000, 0],
      "shape": {"kind": "sphere", "aMilli": [-265, 790, 10], "radiusMilli": 70},
      "layers": [{"id": 1, "kind": "bone", "maxIntegrity": 260, "surfaceCueTag": 3}],
      "capabilities": [{"slotId": 3, "intactMilli": 650, "fracturedMilli": 100, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 11, "parentId": 1, "name": "thigh_l", "visualBoneId": 11, "stumpCapId": 111, "massMilli": 7500,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 800, "fractureBoneRatioMilli": 350, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 2000,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [105, 920, 0], "bMilli": [105, 520, 0], "radiusMilli": 105},
      "layers": [{"id": 1, "kind": "bone", "maxIntegrity": 650, "surfaceCueTag": 3}],
      "capabilities": [{"slotId": 1, "intactMilli": 250, "fracturedMilli": 100, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 12, "parentId": 11, "name": "calf_l", "visualBoneId": 12, "stumpCapId": 112, "massMilli": 3800,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 650, "fractureBoneRatioMilli": 350, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1700,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [105, 490, 0], "bMilli": [105, 90, 0], "radiusMilli": 82},
      "layers": [{"id": 1, "kind": "bone", "maxIntegrity": 480, "surfaceCueTag": 3}],
      "capabilities": [{"slotId": 1, "intactMilli": 250, "fracturedMilli": 80, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 13, "parentId": 1, "name": "thigh_r", "visualBoneId": 13, "stumpCapId": 113, "massMilli": 7500,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 800, "fractureBoneRatioMilli": 350, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 2000,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [-105, 920, 0], "bMilli": [-105, 520, 0], "radiusMilli": 105},
      "layers": [{"id": 1, "kind": "bone", "maxIntegrity": 650, "surfaceCueTag": 3}],
      "capabilities": [{"slotId": 1, "intactMilli": 250, "fracturedMilli": 100, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 14, "parentId": 13, "name": "calf_r", "visualBoneId": 14, "stumpCapId": 114, "massMilli": 3800,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 650, "fractureBoneRatioMilli": 350, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1700,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [-105, 490, 0], "bMilli": [-105, 90, 0], "radiusMilli": 82},
      "layers": [{"id": 1, "kind": "bone", "maxIntegrity": 480, "surfaceCueTag": 3}],
      "capabilities": [{"slotId": 1, "intactMilli": 250, "fracturedMilli": 80, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    }
  ]
}
)AIV_JSON");
}

inline std::string embeddedHumanoidFleshJson() {
    return std::string(R"AIV_JSON(
{
  "id": 1002,
  "version": 1,
  "maxActiveFragments": 32,
  "maxGibsPerSever": 6,
  "rules": {
    "crawlSlotId": 1,
    "crawlThresholdMilli": 500,
    "knockdownSlotId": 1,
    "knockdownDropMilli": 300,
    "disarmSlotIds": [2, 3],
    "disarmThresholdMilli": 400,
    "staggerTraumaThresholdMilli": 400
  },
  "zones": [
    {
      "id": 1, "parentId": 0, "name": "pelvis", "visualBoneId": 1, "stumpCapId": 201, "massMilli": 14000,
      "vital": false, "severable": false, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 950, "fractureBoneRatioMilli": 350, "gibOverkillMultiplierMilli": 450,
      "localBoneAxisMilli": [0, 1000, 0],
      "shape": {"kind": "box", "aMilli": [0, 970, 0], "halfMilli": [170, 110, 120]},
      "layers": [
        {"id": 1, "kind": "skin", "maxIntegrity": 260, "surfaceCueTag": 2, "damageMultMilli": {"slash": 1400, "blunt": 250, "acid": 1600}, "passThroughMilli": {"blunt": 800, "ballistic": 650}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 520, "surfaceCueTag": 3, "damageMultMilli": {"slash": 1300, "blunt": 450, "thermal": 1350}, "passThroughMilli": {"blunt": 750, "ballistic": 500}},
        {"id": 3, "kind": "bone", "maxIntegrity": 700, "surfaceCueTag": 4, "damageMultMilli": {"blunt": 1600, "slash": 1100, "explosive": 1500}}
      ],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 2, "parentId": 1, "name": "spine_01", "visualBoneId": 2, "stumpCapId": 202, "massMilli": 12000,
      "vital": true, "severable": false, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 1050, "fractureBoneRatioMilli": 350, "gibOverkillMultiplierMilli": 450,
      "localBoneAxisMilli": [0, 1000, 0],
      "shape": {"kind": "box", "aMilli": [0, 1160, 0], "halfMilli": [165, 110, 115]},
      "layers": [
        {"id": 1, "kind": "skin", "maxIntegrity": 220, "surfaceCueTag": 2, "damageMultMilli": {"slash": 1400, "blunt": 250, "acid": 1600}, "passThroughMilli": {"blunt": 800, "ballistic": 650}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 480, "surfaceCueTag": 3, "damageMultMilli": {"slash": 1350, "blunt": 450, "ballistic": 1200}, "passThroughMilli": {"blunt": 750, "ballistic": 550}},
        {"id": 3, "kind": "bone", "maxIntegrity": 560, "surfaceCueTag": 4, "damageMultMilli": {"blunt": 1600, "explosive": 1500, "ballistic": 1150}}
      ],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 3, "parentId": 2, "name": "spine_03", "visualBoneId": 3, "stumpCapId": 203, "massMilli": 16000,
      "vital": true, "severable": false, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 1200, "fractureBoneRatioMilli": 350, "gibOverkillMultiplierMilli": 450,
      "localBoneAxisMilli": [0, 1000, 0],
      "shape": {"kind": "box", "aMilli": [0, 1360, 0], "halfMilli": [190, 125, 125]},
      "layers": [
        {"id": 1, "kind": "armor", "maxIntegrity": 400, "surfaceCueTag": 1, "damageMultMilli": {"slash": 300, "blunt": 700, "ballistic": 950, "acid": 1400}, "passThroughMilli": {"blunt": 300, "ballistic": 200}},
        {"id": 2, "kind": "skin", "maxIntegrity": 260, "surfaceCueTag": 2, "damageMultMilli": {"slash": 1400, "blunt": 250, "acid": 1600}, "passThroughMilli": {"blunt": 800, "ballistic": 650}},
        {"id": 3, "kind": "flesh", "maxIntegrity": 550, "surfaceCueTag": 3, "damageMultMilli": {"slash": 1350, "blunt": 450, "ballistic": 1200}, "passThroughMilli": {"blunt": 750, "ballistic": 550}},
        {"id": 4, "kind": "bone", "maxIntegrity": 680, "surfaceCueTag": 4, "damageMultMilli": {"blunt": 1600, "explosive": 1500, "ballistic": 1150}}
      ],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 4, "parentId": 3, "name": "head", "visualBoneId": 4, "stumpCapId": 204, "massMilli": 4800,
      "vital": true, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 2400, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1200,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 450, "severAngleBonusMilli": 600,
      "shape": {"kind": "sphere", "aMilli": [0, 1650, 0], "radiusMilli": 145},
      "layers": [
        {"id": 1, "kind": "skin", "maxIntegrity": 120, "surfaceCueTag": 2, "damageMultMilli": {"slash": 1400, "blunt": 250, "thermal": 1500, "acid": 1600}, "passThroughMilli": {"blunt": 850, "ballistic": 750}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 180, "surfaceCueTag": 3, "damageMultMilli": {"slash": 1350, "blunt": 450, "ballistic": 1300}, "passThroughMilli": {"blunt": 800, "ballistic": 650}},
        {"id": 3, "kind": "bone", "maxIntegrity": 280, "surfaceCueTag": 4, "damageMultMilli": {"blunt": 1650, "ballistic": 1300, "explosive": 1600, "slash": 1200}}
      ],
      "capabilities": [{"slotId": 4, "intactMilli": 1000, "fracturedMilli": 350, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 5, "parentId": 3, "name": "upperarm_l", "visualBoneId": 5, "stumpCapId": 205, "massMilli": 2400,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 650, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 80,
      "gibOverkillMultiplierMilli": 1800,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 450, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [250, 1430, 0], "bMilli": [260, 1130, 0], "radiusMilli": 80},
      "layers": [
        {"id": 1, "kind": "skin", "maxIntegrity": 140, "surfaceCueTag": 2, "damageMultMilli": {"slash": 1450, "blunt": 250, "acid": 1600}, "passThroughMilli": {"blunt": 800, "ballistic": 700}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 240, "surfaceCueTag": 3, "damageMultMilli": {"slash": 1400, "blunt": 450, "ballistic": 1250}, "passThroughMilli": {"blunt": 750, "ballistic": 550}},
        {"id": 3, "kind": "bone", "maxIntegrity": 300, "surfaceCueTag": 4, "damageMultMilli": {"blunt": 1650, "slash": 1200, "ballistic": 1200}}
      ],
      "capabilities": [{"slotId": 2, "intactMilli": 150, "fracturedMilli": 60, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 6, "parentId": 5, "name": "lowerarm_l", "visualBoneId": 6, "stumpCapId": 206, "massMilli": 1600,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 500, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1600,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 450, "severAngleBonusMilli": 650,
      "shape": {"kind": "capsule", "aMilli": [260, 1110, 0], "bMilli": [265, 870, 0], "radiusMilli": 68},
      "layers": [
        {"id": 1, "kind": "skin", "maxIntegrity": 100, "surfaceCueTag": 2, "damageMultMilli": {"slash": 1450, "blunt": 250, "acid": 1600}, "passThroughMilli": {"blunt": 800, "ballistic": 700}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 180, "surfaceCueTag": 3, "damageMultMilli": {"slash": 1400, "blunt": 450, "ballistic": 1250}, "passThroughMilli": {"blunt": 750, "ballistic": 550}},
        {"id": 3, "kind": "bone", "maxIntegrity": 230, "surfaceCueTag": 4, "damageMultMilli": {"blunt": 1650, "slash": 1250, "ballistic": 1200}}
      ],
      "capabilities": [{"slotId": 2, "intactMilli": 200, "fracturedMilli": 80, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 7, "parentId": 6, "name": "hand_l", "visualBoneId": 7, "stumpCapId": 207, "massMilli": 600,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 400, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 150,
      "gibOverkillMultiplierMilli": 1500,
      "localBoneAxisMilli": [0, 1000, 0],
      "shape": {"kind": "sphere", "aMilli": [265, 790, 10], "radiusMilli": 70},
      "layers": [
        {"id": 1, "kind": "skin", "maxIntegrity": 75, "surfaceCueTag": 2, "damageMultMilli": {"slash": 1450, "blunt": 250, "acid": 1600}, "passThroughMilli": {"blunt": 800, "ballistic": 700}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 120, "surfaceCueTag": 3, "damageMultMilli": {"slash": 1400, "blunt": 450, "ballistic": 1250}, "passThroughMilli": {"blunt": 750, "ballistic": 550}},
        {"id": 3, "kind": "bone", "maxIntegrity": 150, "surfaceCueTag": 4, "damageMultMilli": {"blunt": 1650, "slash": 1250, "ballistic": 1200}}
)AIV_JSON") + "\n" + std::string(R"AIV_JSON(
      ],
      "capabilities": [{"slotId": 2, "intactMilli": 650, "fracturedMilli": 100, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 8, "parentId": 3, "name": "upperarm_r", "visualBoneId": 8, "stumpCapId": 208, "massMilli": 2400,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 650, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 80,
      "gibOverkillMultiplierMilli": 1800,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 450, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [-250, 1430, 0], "bMilli": [-260, 1130, 0], "radiusMilli": 80},
      "layers": [
        {"id": 1, "kind": "skin", "maxIntegrity": 140, "surfaceCueTag": 2, "damageMultMilli": {"slash": 1450, "blunt": 250, "acid": 1600}, "passThroughMilli": {"blunt": 800, "ballistic": 700}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 240, "surfaceCueTag": 3, "damageMultMilli": {"slash": 1400, "blunt": 450, "ballistic": 1250}, "passThroughMilli": {"blunt": 750, "ballistic": 550}},
        {"id": 3, "kind": "bone", "maxIntegrity": 300, "surfaceCueTag": 4, "damageMultMilli": {"blunt": 1650, "slash": 1200, "ballistic": 1200}}
      ],
      "capabilities": [{"slotId": 3, "intactMilli": 150, "fracturedMilli": 60, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 9, "parentId": 8, "name": "lowerarm_r", "visualBoneId": 9, "stumpCapId": 209, "massMilli": 1600,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 500, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1600,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 450, "severAngleBonusMilli": 650,
      "shape": {"kind": "capsule", "aMilli": [-260, 1110, 0], "bMilli": [-265, 870, 0], "radiusMilli": 68},
      "layers": [
        {"id": 1, "kind": "skin", "maxIntegrity": 100, "surfaceCueTag": 2, "damageMultMilli": {"slash": 1450, "blunt": 250, "acid": 1600}, "passThroughMilli": {"blunt": 800, "ballistic": 700}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 180, "surfaceCueTag": 3, "damageMultMilli": {"slash": 1400, "blunt": 450, "ballistic": 1250}, "passThroughMilli": {"blunt": 750, "ballistic": 550}},
        {"id": 3, "kind": "bone", "maxIntegrity": 230, "surfaceCueTag": 4, "damageMultMilli": {"blunt": 1650, "slash": 1250, "ballistic": 1200}}
      ],
      "capabilities": [{"slotId": 3, "intactMilli": 200, "fracturedMilli": 80, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 10, "parentId": 9, "name": "hand_r", "visualBoneId": 10, "stumpCapId": 210, "massMilli": 600,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 400, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 150,
      "gibOverkillMultiplierMilli": 1500,
      "localBoneAxisMilli": [0, 1000, 0],
      "shape": {"kind": "sphere", "aMilli": [-265, 790, 10], "radiusMilli": 70},
      "layers": [
        {"id": 1, "kind": "skin", "maxIntegrity": 75, "surfaceCueTag": 2, "damageMultMilli": {"slash": 1450, "blunt": 250, "acid": 1600}, "passThroughMilli": {"blunt": 800, "ballistic": 700}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 120, "surfaceCueTag": 3, "damageMultMilli": {"slash": 1400, "blunt": 450, "ballistic": 1250}, "passThroughMilli": {"blunt": 750, "ballistic": 550}},
        {"id": 3, "kind": "bone", "maxIntegrity": 150, "surfaceCueTag": 4, "damageMultMilli": {"blunt": 1650, "slash": 1250, "ballistic": 1200}}
      ],
      "capabilities": [{"slotId": 3, "intactMilli": 650, "fracturedMilli": 100, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 11, "parentId": 1, "name": "thigh_l", "visualBoneId": 11, "stumpCapId": 211, "massMilli": 7500,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 750, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 80,
      "gibOverkillMultiplierMilli": 1900,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 450, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [105, 920, 0], "bMilli": [105, 520, 0], "radiusMilli": 105},
      "layers": [
        {"id": 1, "kind": "skin", "maxIntegrity": 160, "surfaceCueTag": 2, "damageMultMilli": {"slash": 1450, "blunt": 250, "acid": 1600}, "passThroughMilli": {"blunt": 800, "ballistic": 700}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 300, "surfaceCueTag": 3, "damageMultMilli": {"slash": 1400, "blunt": 450, "ballistic": 1250}, "passThroughMilli": {"blunt": 750, "ballistic": 550}},
        {"id": 3, "kind": "bone", "maxIntegrity": 380, "surfaceCueTag": 4, "damageMultMilli": {"blunt": 1650, "slash": 1200, "ballistic": 1200}}
      ],
      "capabilities": [{"slotId": 1, "intactMilli": 250, "fracturedMilli": 100, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 12, "parentId": 11, "name": "calf_l", "visualBoneId": 12, "stumpCapId": 212, "massMilli": 3800,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 600, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1700,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 450, "severAngleBonusMilli": 650,
      "shape": {"kind": "capsule", "aMilli": [105, 490, 0], "bMilli": [105, 90, 0], "radiusMilli": 82},
      "layers": [
        {"id": 1, "kind": "skin", "maxIntegrity": 120, "surfaceCueTag": 2, "damageMultMilli": {"slash": 1450, "blunt": 250, "acid": 1600}, "passThroughMilli": {"blunt": 800, "ballistic": 700}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 220, "surfaceCueTag": 3, "damageMultMilli": {"slash": 1400, "blunt": 450, "ballistic": 1250}, "passThroughMilli": {"blunt": 750, "ballistic": 550}},
        {"id": 3, "kind": "bone", "maxIntegrity": 280, "surfaceCueTag": 4, "damageMultMilli": {"blunt": 1650, "slash": 1250, "ballistic": 1200}}
      ],
      "capabilities": [{"slotId": 1, "intactMilli": 250, "fracturedMilli": 80, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 13, "parentId": 1, "name": "thigh_r", "visualBoneId": 13, "stumpCapId": 213, "massMilli": 7500,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 750, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 80,
      "gibOverkillMultiplierMilli": 1900,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 450, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [-105, 920, 0], "bMilli": [-105, 520, 0], "radiusMilli": 105},
      "layers": [
        {"id": 1, "kind": "skin", "maxIntegrity": 160, "surfaceCueTag": 2, "damageMultMilli": {"slash": 1450, "blunt": 250, "acid": 1600}, "passThroughMilli": {"blunt": 800, "ballistic": 700}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 300, "surfaceCueTag": 3, "damageMultMilli": {"slash": 1400, "blunt": 450, "ballistic": 1250}, "passThroughMilli": {"blunt": 750, "ballistic": 550}},
        {"id": 3, "kind": "bone", "maxIntegrity": 380, "surfaceCueTag": 4, "damageMultMilli": {"blunt": 1650, "slash": 1200, "ballistic": 1200}}
      ],
      "capabilities": [{"slotId": 1, "intactMilli": 250, "fracturedMilli": 100, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    },
    {
      "id": 14, "parentId": 13, "name": "calf_r", "visualBoneId": 14, "stumpCapId": 214, "massMilli": 3800,
      "vital": false, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 600, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1700,
      "localBoneAxisMilli": [0, 1000, 0], "cutAngleCosMaxMilli": 450, "severAngleBonusMilli": 650,
      "shape": {"kind": "capsule", "aMilli": [-105, 490, 0], "bMilli": [-105, 90, 0], "radiusMilli": 82},
      "layers": [
        {"id": 1, "kind": "skin", "maxIntegrity": 120, "surfaceCueTag": 2, "damageMultMilli": {"slash": 1450, "blunt": 250, "acid": 1600}, "passThroughMilli": {"blunt": 800, "ballistic": 700}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 220, "surfaceCueTag": 3, "damageMultMilli": {"slash": 1400, "blunt": 450, "ballistic": 1250}, "passThroughMilli": {"blunt": 750, "ballistic": 550}},
        {"id": 3, "kind": "bone", "maxIntegrity": 280, "surfaceCueTag": 4, "damageMultMilli": {"blunt": 1650, "slash": 1250, "ballistic": 1200}}
      ],
      "capabilities": [{"slotId": 1, "intactMilli": 250, "fracturedMilli": 80, "severedMilli": 0}],
      "cutWoundType": 1, "fractureWoundType": 2, "severWoundType": 3
    }
  ]
}
)AIV_JSON");
}

inline lib::mechanics::AnatomyProfileDef buildEmbeddedHumanoidProfile(bool multiLayerFlesh) {
    return lib::mechanics::AnatomyJsonReader::parseText(
        multiLayerFlesh ? embeddedHumanoidFleshJson() : embeddedHumanoidSofJson());
}

inline std::string embeddedCombatMechJson() {
    return std::string(R"AIV_JSON(
{
  "id": 2001,
  "version": 1,
  "maxActiveFragments": 16,
  "maxGibsPerSever": 4,
  "rules": {
    "crawlSlotId": 1,
    "crawlThresholdMilli": 500,
    "knockdownSlotId": 1,
    "knockdownDropMilli": 400,
    "disarmSlotIds": [10, 11],
    "disarmThresholdMilli": 300,
    "staggerTraumaThresholdMilli": 600
  },
  "zones": [
    {
      "id": 1, "parentId": 0, "name": "chassis", "visualBoneId": 1, "stumpCapId": 301, "massMilli": 800000,
      "vital": false, "severable": false, "gibable": false, "regrowable": false,
      "bodyDamageScaleMilli": 800, "fractureBoneRatioMilli": 300, "gibOverkillMultiplierMilli": 0,
      "localBoneAxisMilli": [0, 1000, 0],
      "shape": {"kind": "box", "aMilli": [0, 1800, 0], "halfMilli": [800, 600, 700]},
      "layers": [
        {"id": 1, "kind": "armor", "maxIntegrity": 2000, "surfaceCueTag": 10, "repairable": true, "damageMultMilli": {"slash": 200, "ballistic": 850, "explosive": 1400, "acid": 1300}, "passThroughMilli": {"explosive": 250}},
        {"id": 2, "kind": "mechanical", "maxIntegrity": 2400, "surfaceCueTag": 11, "repairable": true, "damageMultMilli": {"explosive": 1500, "ballistic": 1000}}
      ]
    },
    {
      "id": 2, "parentId": 1, "name": "reactor_core", "visualBoneId": 2, "stumpCapId": 302, "massMilli": 220000,
      "vital": true, "severable": false, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 3000, "fractureBoneRatioMilli": 300, "gibOverkillMultiplierMilli": 1500,
      "localBoneAxisMilli": [0, 1000, 0],
      "shape": {"kind": "sphere", "aMilli": [0, 1900, -400], "radiusMilli": 350},
      "layers": [
        {"id": 1, "kind": "armor", "maxIntegrity": 900, "surfaceCueTag": 10, "repairable": true},
        {"id": 2, "kind": "mechanical", "maxIntegrity": 1000, "surfaceCueTag": 12, "repairable": true}
      ]
    },
    {
      "id": 3, "parentId": 1, "name": "cannon_arm_l", "visualBoneId": 3, "stumpCapId": 303, "massMilli": 140000,
      "vital": false, "severable": true, "gibable": true, "regrowable": true, "supportRole": "arm",
      "bodyDamageScaleMilli": 500, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 2200,
      "localBoneAxisMilli": [1000, 0, 0],
      "shape": {"kind": "capsule", "aMilli": [900, 1900, 0], "bMilli": [1350, 1900, 400], "radiusMilli": 240},
      "layers": [
        {"id": 1, "kind": "armor", "maxIntegrity": 800, "surfaceCueTag": 10, "repairable": true},
        {"id": 2, "kind": "mechanical", "maxIntegrity": 700, "surfaceCueTag": 11, "repairable": true}
      ],
      "capabilities": [{"slotId": 10, "intactMilli": 1000, "fracturedMilli": 250, "severedMilli": 0}]
    },
    {
      "id": 4, "parentId": 1, "name": "missile_pod_r", "visualBoneId": 4, "stumpCapId": 304, "massMilli": 120000,
      "vital": false, "severable": true, "gibable": true, "regrowable": true, "supportRole": "arm",
      "bodyDamageScaleMilli": 500, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 2000,
      "localBoneAxisMilli": [-1000, 0, 0],
      "shape": {"kind": "box", "aMilli": [-1050, 2000, 100], "halfMilli": [280, 260, 320]},
      "layers": [
        {"id": 1, "kind": "armor", "maxIntegrity": 700, "surfaceCueTag": 10, "repairable": true},
        {"id": 2, "kind": "mechanical", "maxIntegrity": 600, "surfaceCueTag": 11, "repairable": true}
      ],
      "capabilities": [{"slotId": 11, "intactMilli": 1000, "fracturedMilli": 200, "severedMilli": 0}]
    },
    {
      "id": 5, "parentId": 1, "name": "strut_leg_l", "visualBoneId": 5, "stumpCapId": 305, "massMilli": 210000,
      "vital": false, "severable": true, "gibable": false, "regrowable": true, "supportRole": "leg",
      "bodyDamageScaleMilli": 600, "fractureBoneRatioMilli": 350, "severIntegrityThresholdMilli": 50,
      "gibOverkillMultiplierMilli": 0,
      "localBoneAxisMilli": [0, 1000, 0],
      "shape": {"kind": "capsule", "aMilli": [550, 1200, 0], "bMilli": [550, 150, 0], "radiusMilli": 240},
      "layers": [
        {"id": 1, "kind": "armor", "maxIntegrity": 1000, "surfaceCueTag": 10, "repairable": true},
        {"id": 2, "kind": "mechanical", "maxIntegrity": 900, "surfaceCueTag": 11, "repairable": true}
      ],
      "capabilities": [{"slotId": 1, "intactMilli": 500, "fracturedMilli": 200, "severedMilli": 0}]
    },
    {
      "id": 6, "parentId": 1, "name": "strut_leg_r", "visualBoneId": 6, "stumpCapId": 306, "massMilli": 210000,
      "vital": false, "severable": true, "gibable": false, "regrowable": true, "supportRole": "leg",
      "bodyDamageScaleMilli": 600, "fractureBoneRatioMilli": 350, "severIntegrityThresholdMilli": 50,
      "gibOverkillMultiplierMilli": 0,
      "localBoneAxisMilli": [0, 1000, 0],
      "shape": {"kind": "capsule", "aMilli": [-550, 1200, 0], "bMilli": [-550, 150, 0], "radiusMilli": 240},
      "layers": [
        {"id": 1, "kind": "armor", "maxIntegrity": 1000, "surfaceCueTag": 10, "repairable": true},
        {"id": 2, "kind": "mechanical", "maxIntegrity": 900, "surfaceCueTag": 11, "repairable": true}
      ],
      "capabilities": [{"slotId": 1, "intactMilli": 500, "fracturedMilli": 200, "severedMilli": 0}]
    }
  ]
}
)AIV_JSON");
}

inline lib::mechanics::AnatomyProfileDef buildEmbeddedCombatMechProfile() {
    return lib::mechanics::AnatomyJsonReader::parseText(embeddedCombatMechJson());
}

inline std::string embeddedSpiderArachnidJson() {
    return std::string(R"AIV_JSON(
{
  "id": 3001,
  "version": 1,
  "maxActiveFragments": 24,
  "maxGibsPerSever": 4,
  "maxPersistentWounds": 32,
  "rules": {
    "crawlSlotId": 1,
    "crawlThresholdMilli": 500,
    "knockdownSlotId": 1,
    "knockdownDropMilli": 350,
    "disarmSlotIds": [],
    "disarmThresholdMilli": 250,
    "staggerTraumaThresholdMilli": 350
  },
  "zones": [
    {
      "id": 1, "parentId": 0, "name": "cephalothorax", "visualBoneId": 1, "stumpCapId": 401, "massMilli": 18000,
      "vital": true, "severable": false, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 1200, "fractureBoneRatioMilli": 350, "gibOverkillMultiplierMilli": 1800,
      "localBoneAxisMilli": [0, 0, 1000],
      "shape": {"kind": "box", "aMilli": [0, 480, 120], "halfMilli": [240, 150, 260]},
      "layers": [
        {"id": 1, "kind": "shell", "maxIntegrity": 420, "surfaceCueTag": 20, "repairable": true, "damageMultMilli": {"slash": 650, "blunt": 1250, "ballistic": 1000, "explosive": 1400, "acid": 1500}, "passThroughMilli": {"blunt": 350, "ballistic": 300}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 520, "surfaceCueTag": 21, "repairable": true, "damageMultMilli": {"slash": 1350, "ballistic": 1250, "explosive": 1450}, "passThroughMilli": {"ballistic": 450}},
        {"id": 3, "kind": "internal", "maxIntegrity": 360, "surfaceCueTag": 22, "repairable": true, "damageMultMilli": {"pierce": 1400, "ballistic": 1300, "explosive": 1600}}
      ]
    },
    {
      "id": 2, "parentId": 1, "name": "abdomen", "visualBoneId": 2, "stumpCapId": 402, "massMilli": 26000,
      "vital": true, "severable": true, "gibable": true, "regrowable": false,
      "bodyDamageScaleMilli": 1400, "fractureBoneRatioMilli": 350, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1400,
      "localBoneAxisMilli": [0, 0, 1000],
      "shape": {"kind": "sphere", "aMilli": [0, 540, -340], "radiusMilli": 260},
      "layers": [
        {"id": 1, "kind": "shell", "maxIntegrity": 340, "surfaceCueTag": 20, "repairable": true, "damageMultMilli": {"slash": 750, "blunt": 1300, "ballistic": 1050, "explosive": 1450}, "passThroughMilli": {"blunt": 350, "ballistic": 350}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 480, "surfaceCueTag": 21, "repairable": true, "damageMultMilli": {"slash": 1400, "ballistic": 1300, "explosive": 1500}, "passThroughMilli": {"ballistic": 500}},
        {"id": 3, "kind": "internal", "maxIntegrity": 380, "surfaceCueTag": 22, "repairable": true, "damageMultMilli": {"pierce": 1450, "ballistic": 1350, "explosive": 1600}}
      ]
    },
    {
      "id": 3, "parentId": 1, "name": "leg_l1", "visualBoneId": 3, "stumpCapId": 403, "massMilli": 3200,
      "vital": false, "severable": true, "gibable": true, "regrowable": false, "supportRole": "leg",
      "bodyDamageScaleMilli": 350, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1800,
      "localBoneAxisMilli": [1000, 0, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [220, 460, 340], "bMilli": [740, 80, 340], "radiusMilli": 65},
      "layers": [
        {"id": 1, "kind": "shell", "maxIntegrity": 160, "surfaceCueTag": 20, "repairable": true, "damageMultMilli": {"slash": 900, "blunt": 1200, "ballistic": 1050, "explosive": 1400}, "passThroughMilli": {"ballistic": 400}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 140, "surfaceCueTag": 21, "repairable": true, "damageMultMilli": {"slash": 1350, "ballistic": 1250}, "passThroughMilli": {"ballistic": 450}},
        {"id": 3, "kind": "bone", "maxIntegrity": 180, "surfaceCueTag": 22, "repairable": true, "damageMultMilli": {"blunt": 1500, "slash": 1200, "ballistic": 1200, "explosive": 1500}}
      ],
      "capabilities": [{"slotId": 1, "intactMilli": 125, "fracturedMilli": 60, "severedMilli": 0}]
    },
    {
      "id": 4, "parentId": 1, "name": "leg_l2", "visualBoneId": 4, "stumpCapId": 404, "massMilli": 3200,
      "vital": false, "severable": true, "gibable": true, "regrowable": false, "supportRole": "leg",
      "bodyDamageScaleMilli": 350, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1800,
      "localBoneAxisMilli": [1000, 0, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [220, 460, 130], "bMilli": [760, 80, 130], "radiusMilli": 65},
      "layers": [
        {"id": 1, "kind": "shell", "maxIntegrity": 160, "surfaceCueTag": 20, "repairable": true, "damageMultMilli": {"slash": 900, "blunt": 1200, "ballistic": 1050, "explosive": 1400}, "passThroughMilli": {"ballistic": 400}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 140, "surfaceCueTag": 21, "repairable": true, "damageMultMilli": {"slash": 1350, "ballistic": 1250}, "passThroughMilli": {"ballistic": 450}},
        {"id": 3, "kind": "bone", "maxIntegrity": 180, "surfaceCueTag": 22, "repairable": true, "damageMultMilli": {"blunt": 1500, "slash": 1200, "ballistic": 1200, "explosive": 1500}}
      ],
      "capabilities": [{"slotId": 1, "intactMilli": 125, "fracturedMilli": 60, "severedMilli": 0}]
    },
    {
      "id": 5, "parentId": 1, "name": "leg_l3", "visualBoneId": 5, "stumpCapId": 405, "massMilli": 3200,
      "vital": false, "severable": true, "gibable": true, "regrowable": false, "supportRole": "leg",
      "bodyDamageScaleMilli": 350, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1800,
      "localBoneAxisMilli": [1000, 0, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [220, 460, -90], "bMilli": [760, 80, -90], "radiusMilli": 65},
      "layers": [
        {"id": 1, "kind": "shell", "maxIntegrity": 160, "surfaceCueTag": 20, "repairable": true, "damageMultMilli": {"slash": 900, "blunt": 1200, "ballistic": 1050, "explosive": 1400}, "passThroughMilli": {"ballistic": 400}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 140, "surfaceCueTag": 21, "repairable": true, "damageMultMilli": {"slash": 1350, "ballistic": 1250}, "passThroughMilli": {"ballistic": 450}},
        {"id": 3, "kind": "bone", "maxIntegrity": 180, "surfaceCueTag": 22, "repairable": true, "damageMultMilli": {"blunt": 1500, "slash": 1200, "ballistic": 1200, "explosive": 1500}}
      ],
      "capabilities": [{"slotId": 1, "intactMilli": 125, "fracturedMilli": 60, "severedMilli": 0}]
    },
)AIV_JSON") + "\n" + std::string(R"AIV_JSON(
    {
      "id": 6, "parentId": 1, "name": "leg_l4", "visualBoneId": 6, "stumpCapId": 406, "massMilli": 3200,
      "vital": false, "severable": true, "gibable": true, "regrowable": false, "supportRole": "leg",
      "bodyDamageScaleMilli": 350, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1800,
      "localBoneAxisMilli": [1000, 0, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [220, 460, -300], "bMilli": [740, 80, -300], "radiusMilli": 65},
      "layers": [
        {"id": 1, "kind": "shell", "maxIntegrity": 160, "surfaceCueTag": 20, "repairable": true, "damageMultMilli": {"slash": 900, "blunt": 1200, "ballistic": 1050, "explosive": 1400}, "passThroughMilli": {"ballistic": 400}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 140, "surfaceCueTag": 21, "repairable": true, "damageMultMilli": {"slash": 1350, "ballistic": 1250}, "passThroughMilli": {"ballistic": 450}},
        {"id": 3, "kind": "bone", "maxIntegrity": 180, "surfaceCueTag": 22, "repairable": true, "damageMultMilli": {"blunt": 1500, "slash": 1200, "ballistic": 1200, "explosive": 1500}}
      ],
      "capabilities": [{"slotId": 1, "intactMilli": 125, "fracturedMilli": 60, "severedMilli": 0}]
    },
    {
      "id": 7, "parentId": 1, "name": "leg_r1", "visualBoneId": 7, "stumpCapId": 407, "massMilli": 3200,
      "vital": false, "severable": true, "gibable": true, "regrowable": false, "supportRole": "leg",
      "bodyDamageScaleMilli": 350, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1800,
      "localBoneAxisMilli": [-1000, 0, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [-220, 460, 340], "bMilli": [-740, 80, 340], "radiusMilli": 65},
      "layers": [
        {"id": 1, "kind": "shell", "maxIntegrity": 160, "surfaceCueTag": 20, "repairable": true, "damageMultMilli": {"slash": 900, "blunt": 1200, "ballistic": 1050, "explosive": 1400}, "passThroughMilli": {"ballistic": 400}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 140, "surfaceCueTag": 21, "repairable": true, "damageMultMilli": {"slash": 1350, "ballistic": 1250}, "passThroughMilli": {"ballistic": 450}},
        {"id": 3, "kind": "bone", "maxIntegrity": 180, "surfaceCueTag": 22, "repairable": true, "damageMultMilli": {"blunt": 1500, "slash": 1200, "ballistic": 1200, "explosive": 1500}}
      ],
      "capabilities": [{"slotId": 1, "intactMilli": 125, "fracturedMilli": 60, "severedMilli": 0}]
    },
    {
      "id": 8, "parentId": 1, "name": "leg_r2", "visualBoneId": 8, "stumpCapId": 408, "massMilli": 3200,
      "vital": false, "severable": true, "gibable": true, "regrowable": false, "supportRole": "leg",
      "bodyDamageScaleMilli": 350, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1800,
      "localBoneAxisMilli": [-1000, 0, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [-220, 460, 130], "bMilli": [-760, 80, 130], "radiusMilli": 65},
      "layers": [
        {"id": 1, "kind": "shell", "maxIntegrity": 160, "surfaceCueTag": 20, "repairable": true, "damageMultMilli": {"slash": 900, "blunt": 1200, "ballistic": 1050, "explosive": 1400}, "passThroughMilli": {"ballistic": 400}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 140, "surfaceCueTag": 21, "repairable": true, "damageMultMilli": {"slash": 1350, "ballistic": 1250}, "passThroughMilli": {"ballistic": 450}},
        {"id": 3, "kind": "bone", "maxIntegrity": 180, "surfaceCueTag": 22, "repairable": true, "damageMultMilli": {"blunt": 1500, "slash": 1200, "ballistic": 1200, "explosive": 1500}}
      ],
      "capabilities": [{"slotId": 1, "intactMilli": 125, "fracturedMilli": 60, "severedMilli": 0}]
    },
    {
      "id": 9, "parentId": 1, "name": "leg_r3", "visualBoneId": 9, "stumpCapId": 409, "massMilli": 3200,
      "vital": false, "severable": true, "gibable": true, "regrowable": false, "supportRole": "leg",
      "bodyDamageScaleMilli": 350, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1800,
      "localBoneAxisMilli": [-1000, 0, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [-220, 460, -90], "bMilli": [-760, 80, -90], "radiusMilli": 65},
      "layers": [
        {"id": 1, "kind": "shell", "maxIntegrity": 160, "surfaceCueTag": 20, "repairable": true, "damageMultMilli": {"slash": 900, "blunt": 1200, "ballistic": 1050, "explosive": 1400}, "passThroughMilli": {"ballistic": 400}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 140, "surfaceCueTag": 21, "repairable": true, "damageMultMilli": {"slash": 1350, "ballistic": 1250}, "passThroughMilli": {"ballistic": 450}},
        {"id": 3, "kind": "bone", "maxIntegrity": 180, "surfaceCueTag": 22, "repairable": true, "damageMultMilli": {"blunt": 1500, "slash": 1200, "ballistic": 1200, "explosive": 1500}}
      ],
      "capabilities": [{"slotId": 1, "intactMilli": 125, "fracturedMilli": 60, "severedMilli": 0}]
    },
    {
      "id": 10, "parentId": 1, "name": "leg_r4", "visualBoneId": 10, "stumpCapId": 410, "massMilli": 3200,
      "vital": false, "severable": true, "gibable": true, "regrowable": false, "supportRole": "leg",
      "bodyDamageScaleMilli": 350, "fractureBoneRatioMilli": 400, "severIntegrityThresholdMilli": 100,
      "gibOverkillMultiplierMilli": 1800,
      "localBoneAxisMilli": [-1000, 0, 0], "cutAngleCosMaxMilli": 500, "severAngleBonusMilli": 600,
      "shape": {"kind": "capsule", "aMilli": [-220, 460, -300], "bMilli": [-740, 80, -300], "radiusMilli": 65},
      "layers": [
        {"id": 1, "kind": "shell", "maxIntegrity": 160, "surfaceCueTag": 20, "repairable": true, "damageMultMilli": {"slash": 900, "blunt": 1200, "ballistic": 1050, "explosive": 1400}, "passThroughMilli": {"ballistic": 400}},
        {"id": 2, "kind": "flesh", "maxIntegrity": 140, "surfaceCueTag": 21, "repairable": true, "damageMultMilli": {"slash": 1350, "ballistic": 1250}, "passThroughMilli": {"ballistic": 450}},
        {"id": 3, "kind": "bone", "maxIntegrity": 180, "surfaceCueTag": 22, "repairable": true, "damageMultMilli": {"blunt": 1500, "slash": 1200, "ballistic": 1200, "explosive": 1500}}
      ],
      "capabilities": [{"slotId": 1, "intactMilli": 125, "fracturedMilli": 60, "severedMilli": 0}]
    }
  ]
}
)AIV_JSON");
}

inline lib::mechanics::AnatomyProfileDef buildEmbeddedSpiderArachnidProfile() {
    return lib::mechanics::AnatomyJsonReader::parseText(embeddedSpiderArachnidJson());
}

} // namespace aiverse::demo::anatomy_fps