// Full definitions of the GameView parts that GameView.h holds through Indirect<T> and only
// forward-declares (build memory). The GameView implementation units include this; any other unit
// includes only the part headers it uses (GameOverlays.h for view.overlays(), ...).
#pragma once
#include "GameView.h"
#include "engine/render/GeometryScene.h"
#include "engine/world/NereidSeaScene.h"
#include "engine/world/NereidWaterScene.h"
#include "Game2DView.h"
#include "GameGroundFx.h"
#include "GamePaintLayers.h"
#include "GameGroundCanvas.h"
#include "GameLights.h"
#include "GameFog.h"
#include "GameFieldView.h"
#include "GamePlanetGroundFx.h"
#include "GamePlanetRender.h"
#include "GamePlanetFlora.h"
#include "GameOverlays.h"
#include "GameTerrainRender.h"
