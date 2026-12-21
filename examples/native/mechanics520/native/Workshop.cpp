#include <aiverselib/mechanics/project/ProjectMechanics.h>

std::unique_ptr<aiverse::game::NativeModule> createWorkshopMechanics() {
    return aiverse::lib::mechanics::authoring::createProjectMechanics();
}
