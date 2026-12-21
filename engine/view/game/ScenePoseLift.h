#pragma once
#include "GameView.h"

namespace aiverse::game {
// Stable objects keep their initial offset as the ground moves. A transient
// row can become a different rail or marker on the next frame, even when
// the model is unchanged. Its authored height belongs to this frame only.
inline float scenePoseLift(const SceneObject& object, float ground, bool cached, float lift) {
    return cached && (object.entity.valid() || object.persistentKey)
        ? lift : object.poseY - ground;
}
} // namespace aiverse::game
