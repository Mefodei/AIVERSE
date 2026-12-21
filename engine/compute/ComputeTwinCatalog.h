// AIVERSE compute twins: one constant table of every engine/library compute algorithm that has a GPU twin, plus
// the algorithms that are explicitly exempt (`GPU-TWIN: exempt`). The compute profiler, the CPU/GPU execution
// policy, Studio, MCP and docs/compute-gpu.md read this table; tools/compute/check_twin_catalog.py keeps it in step
// with the headers (CTest compute_twin_catalog).
//
// Constant data only: no registration at static-init time, no global mutable state, no allocation.
//
// Columns of AIVERSE_COMPUTE_TWINS(X): X(id, area, cpu, gpu, check)
//   id     stable dotted id, `<area>.<algorithm>`; used in profiles, saved policies and MCP. Never rename.
//   area   owning area (spatial, nav, noise, grid, texture, gen, bake, vision, caverns, cloth, fluid, fx, vivid, animation, modeling,
//          world, video, xr, audio, collab, neural, destruction, net, voice, gameplay).
//   cpu    repository-relative header of the CPU reference.
//   gpu    repository-relative header of the GPU twin; "" when exempt.
//   check  how the twin is verified against the CPU:
//          BitExact      same bits for every input (integer / fixed point); safe to switch CPU<->GPU at any tick;
//          Tolerance     within a stated max error / PSNR (float, presentation or baked output); switch only at a
//                        safe point (new request, rebuild, load), never mid-sequence;
//          Conservative  GPU result is a documented superset of the CPU result (culling); switch at a safe point;
//          Exempt        no twin, reason in the area doc (and next to the CPU entry point).
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace aiverse::compute {

enum class TwinCheck : uint8_t { BitExact, Tolerance, Conservative, Exempt };

// Keep one entry per line: the catalog guard parses this list.
#define AIVERSE_COMPUTE_TWINS(X) \
    X("spatial.bvh_rotations", "spatial", "engine/spatial/BvhRotations.h", "engine/spatial/GpuBvhRotations.h", BitExact) \
    X("spatial.candidate_mask", "spatial", "engine/spatial/GpuCandidateMaskTypes.h", "engine/spatial/GpuCandidateMask.h", BitExact) \
    X("spatial.cascaded_shadow_cull", "spatial", "engine/spatial/CascadedShadowCulling.h", "engine/spatial/GpuCascadedShadowCull.h", Conservative) \
    X("spatial.clustered_lights", "spatial", "engine/spatial/ClusteredLightGrid.h", "engine/spatial/GpuClusteredLights.h", Conservative) \
    X("spatial.convex_hull", "spatial", "engine/spatial/ConvexHull3.h", "engine/spatial/GpuConvexHull.h", BitExact) \
    X("spatial.convex_query", "spatial", "libraries/include/aiverselib/algorithms/GpuConvexReference.h", "engine/spatial/GpuConvexQuery.h", Tolerance) \
    X("spatial.cube_sphere", "spatial", "engine/spatial/CubeSphere.h", "engine/spatial/GpuCubeSphere.h", BitExact) \
    X("spatial.delaunay2", "spatial", "engine/spatial/Delaunay2.h", "engine/spatial/GpuDelaunay2.h", BitExact) \
    X("spatial.geodesic_sphere", "spatial", "engine/spatial/SphereTopology.h", "engine/spatial/GpuGeodesicSphere.h", BitExact) \
    X("spatial.grid_query", "spatial", "engine/spatial/GpuGridTypes.h", "engine/spatial/GpuGridQuery.h", Conservative) \
    X("spatial.hierarchical_grid", "spatial", "engine/spatial/HierarchicalSpatial.h", "engine/spatial/GpuHierarchicalGrid.h", BitExact) \
    X("spatial.hzb_occlusion", "spatial", "engine/spatial/HzbOcclusion.h", "engine/spatial/GpuHzbOcclusion.h", Conservative) \
    X("spatial.jump_flood", "spatial", "engine/spatial/JumpFlood.h", "engine/spatial/GpuJumpFlood.h", BitExact) \
    X("spatial.kd_tree_knn", "spatial", "engine/spatial/KdTree.h", "engine/spatial/GpuKdTreeKnn.h", BitExact) \
    X("spatial.loose_octree", "spatial", "engine/spatial/SpatialTree.h", "engine/spatial/GpuLooseOctree.h", BitExact) \
    X("spatial.mesh_sdf", "spatial", "engine/spatial/MeshSdf.h", "engine/spatial/GpuMeshSdf.h", Tolerance) \
    X("spatial.mesh_voxelizer", "spatial", "engine/spatial/ConvexDecomposition.h", "engine/spatial/GpuMeshVoxelizer.h", BitExact) \
    X("spatial.morton_bvh_build", "spatial", "engine/spatial/GpuMortonBvhTypes.h", "engine/spatial/GpuMortonBvhBuild.h", BitExact) \
    X("spatial.morton_maintenance", "spatial", "engine/spatial/GpuMortonMaintenanceTypes.h", "engine/spatial/GpuMortonMaintenance.h", BitExact) \
    X("spatial.neighbor_grid", "spatial", "engine/spatial/GpuNeighborGrid.h", "engine/spatial/GpuNeighborGrid.h", BitExact) \
    X("spatial.occlusion_raster", "spatial", "engine/spatial/CpuOcclusionRaster.h", "engine/spatial/GpuOcclusionRaster.h", Conservative) \
    X("spatial.ploc_build", "spatial", "engine/spatial/GpuPlocTypes.h", "engine/spatial/GpuPlocBuild.h", BitExact) \
    X("spatial.portal_visibility", "spatial", "engine/spatial/PortalVisibility.h", "engine/spatial/GpuPortalVisibility.h", Conservative) \
    X("spatial.box_query", "spatial", "engine/spatial/GpuQueryTypes.h", "engine/spatial/GpuQuery.h", Tolerance) \
    X("spatial.radix_sort", "spatial", "engine/spatial/GpuMortonBvhTypes.h", "engine/spatial/GpuRadixSort.h", BitExact) \
    X("spatial.ray_query", "spatial", "engine/spatial/GpuRayQuery.h", "engine/spatial/GpuRayQuery.h", Tolerance) \
    X("spatial.rtree", "spatial", "engine/spatial/RTree.h", "engine/spatial/GpuRTree.h", BitExact) \
    X("spatial.sdf_primitive_bvh", "spatial", "engine/spatial/SdfPrimitiveBvh.h", "engine/spatial/GpuSdfPrimitiveBvh.h", Tolerance) \
    X("spatial.shape_cast", "spatial", "engine/spatial/ShapeCast.h", "engine/spatial/GpuShapeCast.h", Tolerance) \
    X("spatial.sparse_voxel_octree", "spatial", "engine/spatial/SparseVoxelOctree.h", "engine/spatial/GpuSparseVoxelOctree.h", BitExact) \
    X("spatial.sphere_index", "spatial", "engine/spatial/SphereIndex.h", "engine/spatial/GpuSphereIndex.h", BitExact) \
    X("spatial.swept_contacts", "spatial", "engine/spatial/SweptBroadphase.h", "engine/spatial/GpuSweptContacts.h", BitExact) \
    X("spatial.temporal_visibility", "spatial", "engine/spatial/TemporalVisibilityTypes.h", "engine/spatial/GpuTemporalVisibility.h", BitExact) \
    X("spatial.wide_bvh_query", "spatial", "engine/spatial/CompressedWideBvh.h", "engine/spatial/GpuWideBvhQuery.h", Tolerance) \
    X("nav.static_mesh_scene", "nav", "engine/nav/StaticMeshScene.h", "", Exempt) \
    X("nav.cell_search", "nav", "engine/nav/CellGridSearch.h", "engine/nav/GpuCellSearch.h", BitExact) \
    X("nav.circle_navigation", "nav", "engine/nav/CircleNavigation.h", "engine/nav/GpuCircleNavigation.h", BitExact) \
    X("nav.graph_search", "nav", "engine/nav/GraphSearch.h", "engine/nav/GpuGraphSearch.h", BitExact) \
    X("nav.grid_pathfinding", "nav", "engine/nav/GridPathfinding.h", "engine/nav/GpuGridNavigation.h", BitExact) \
    X("nav.grid_path_queries", "nav", "engine/nav/GridJumpPoint.h", "engine/nav/GpuGridPathQueries.h", BitExact) \
    X("nav.corridor", "nav", "engine/nav/PathCorridor.h", "engine/nav/GpuNavCorridor.h", BitExact) \
    X("nav.funnel", "nav", "engine/nav/NavMesh.h", "engine/nav/GpuNavFunnel.h", BitExact) \
    X("nav.mesh_generation", "nav", "engine/nav/NavMeshGeneration.h", "engine/nav/GpuNavGeneration.h", BitExact) \
    X("nav.groups", "nav", "engine/nav/MultiAgentPaths.h", "engine/nav/GpuNavGroups.h", BitExact) \
    X("nav.orca", "nav", "engine/nav/Orca.h", "engine/nav/GpuOrca.h", BitExact) \
    X("nav.sparse_volume_any_angle", "nav", "engine/nav/SparseVolumeAnyAngle.h", "engine/nav/GpuSparseVolumeAnyAngle.h", BitExact) \
    X("nav.sparse_volume_flow_field", "nav", "engine/nav/SparseVolumeFlowField.h", "engine/nav/GpuSparseVolumeFlowField.h", BitExact) \
    X("nav.sparse_volume_hierarchy", "nav", "engine/nav/SparseVolumeHierarchy.h", "engine/nav/GpuSparseVolumeHierarchy.h", BitExact) \
    X("nav.sphere_navigation", "nav", "engine/nav/SphereNavigation.h", "engine/nav/GpuSphereNavigation.h", BitExact) \
    X("nav.sphere_navigation_lod", "nav", "engine/nav/SphereNavigationLod.h", "engine/nav/GpuSphereNavigationLod.h", BitExact) \
    X("nav.sphere_route", "nav", "engine/nav/SphereRoute.h", "engine/nav/GpuSphereRoute.h", BitExact) \
    X("nav.volume_navigation", "nav", "engine/nav/VolumeNavigation.h", "engine/nav/GpuVolumeNavigation.h", BitExact) \
    X("noise.integer_noise", "noise", "libraries/include/aiverselib/algorithms/Noise.h", "libraries/include/aiverselib/algorithms/GpuNoise.h", BitExact) \
    X("grid.fields", "grid", "libraries/include/aiverselib/algorithms/GridFields.h", "libraries/include/aiverselib/algorithms/GpuGridFields.h", BitExact) \
    X("grid.watershed", "grid", "libraries/include/aiverselib/algorithms/GridWatershed.h", "", Exempt) \
    X("geometry.voronoi", "geometry", "libraries/include/aiverselib/algorithms/Voronoi.h", "", Exempt) \
    X("texture.bc_encode", "texture", "engine/render/TextureBcEncode.h", "engine/render/TextureBcGpu.h", BitExact) \
    X("texture.mip_downsample", "texture", "engine/render/TextureBcEncode.h", "engine/render/TextureBcGpu.h", Tolerance) \
    X("gen.map_noise", "gen", "engine/game/gen/GenNoise.h", "engine/game/gen/GpuGen.h", BitExact) \
    X("gen.water_distance", "gen", "engine/game/gen/GenDistance.h", "engine/game/gen/GpuGen.h", BitExact) \
    X("bake.mesh_distance_grid", "bake", "engine/bake/MeshDistanceGrid.h", "engine/bake/GpuMeshDistanceGrid.h", Tolerance) \
    X("bake.lightmap", "bake", "engine/bake/BakeScene.h", "engine/bake/GpuBaker.h", Tolerance) \
    X("video.yuv_to_rgb", "video", "engine/video/VideoColor.h", "engine/video/GpuVideoColor.h", BitExact) \
    X("video.rgb_to_nv12", "video", "engine/video/VideoColor.h", "engine/video/GpuVideoColor.h", BitExact) \
    X("video.rgba_halve", "video", "engine/video/VideoColor.h", "engine/video/GpuVideoColor.h", BitExact) \
    X("video.container", "video", "engine/video/Mp4.h", "", Exempt) \
    X("mods.signature", "mods", "engine/mods/Ed25519.h", "", Exempt) \
    X("mods.resolve", "mods", "engine/mods/Mods.h", "", Exempt) \
    X("game.vehicle_dispatch", "game", "engine/vehicles/VehicleSystems.h", "", Exempt) \
    X("audio.emitter_lifetime", "audio", "engine/audio/AudioEmitter.h", "", Exempt) \
    X("audio.speech_queue", "audio", "engine/audio/SpeechPlayer.cpp", "", Exempt) \
    X("game.seat_dispatch", "game", "engine/game/AIControllers.h", "", Exempt) \
    X("game.cast_lifetime", "game", "engine/game/Encounters.h", "", Exempt) \
    X("game.trigger_registration", "game", "engine/game/Triggers.h", "", Exempt) \
    X("game.map_light_import", "game", "engine/view/game/GameLightsData.cpp", "", Exempt) \
    X("game.flash_lifetime", "game", "engine/view/game/GameFlashLights.h", "", Exempt) \
    X("game.native_archive", "game", "engine/game/NativeSystem.h", "", Exempt) \
    X("render.sun_shadow_fit", "render", "engine/render/SunShadowFit.h", "", Exempt) \
    X("render.motion_frame", "render", "engine/render/MotionFrame.h", "", Exempt) \
    X("render.model_submission", "render", "engine/render/Renderer3DSubmission.cpp", "", Exempt) \
    X("render.strata_archive_name", "render", "engine/render/StrataDiskPages.cpp", "", Exempt) \
    X("game.attachment_order", "game", "engine/view/game/EntityHierarchy.h", "", Exempt) \
    X("game.sprite_lifetime", "game", "engine/view/game/Game2DView.h", "", Exempt) \
    X("game.script_archive_hash", "game", "engine/game/ScriptEngine.cpp", "", Exempt) \
    X("game.archive_io", "game", "engine/game/Save.cpp", "", Exempt) \
    X("game.transmute_map", "game", "engine/game/TransmuteMap.cpp", "", Exempt) \
    X("game.transmute_command", "game", "engine/mechanics/EcsTransmute.h", "", Exempt) \
    X("game.transmute_lease", "game", "engine/mechanics/EcsTransmuteLease.h", "", Exempt) \
    X("game.transmute_document", "game", "engine/mechanics/TransmuteDocument.h", "", Exempt) \
    X("game.map_decode", "game", "engine/game/GameCore.cpp", "", Exempt) \
    X("game.fog_memory", "game", "engine/game/FogMemory.cpp", "", Exempt) \
    X("game.deformation_collision", "game", "engine/game/DeformationCollision.h", "", Exempt) \
    X("game.deformation_mesh", "game", "engine/view/game/DeformationMesh.cpp", "", Exempt) \
    X("game.view_follow_target", "game", "engine/view/game/GameView.h", "", Exempt) \
    X("game.collider_gap", "game", "engine/game/ColliderShape.h", "", Exempt) \
    X("diagnostics.pulse_model_tier", "diagnostics", "engine/view/game/ModelLodOverride.h", "", Exempt) \
    X("diagnostics.pulse_recorder", "diagnostics", "engine/pulse/Recorder.h", "", Exempt) \
    X("diagnostics.pulse_observations", "diagnostics", "engine/pulse/Observations.h", "", Exempt) \
    X("diagnostics.pulse_identity", "diagnostics", "engine/pulse/Identity.h", "", Exempt) \
    X("diagnostics.pulse_platform_timing", "diagnostics", "engine/pulse/PlatformTiming.h", "", Exempt) \
    X("diagnostics.pulse_source_scopes", "diagnostics", "engine/pulse/SourceScopes.h", "", Exempt) \
    X("diagnostics.thread_cpu_clock", "diagnostics", "engine/platform/ThreadCpuClock.h", "", Exempt) \
    X("collab.document", "collab", "engine/collab/Document.h", "", Exempt) \
    X("collab.session", "collab", "engine/collab/Session.h", "", Exempt) \
    X("collab.link", "collab", "engine/collab/Link.h", "", Exempt) \
    X("collab.relay", "collab", "engine/collab/Relay.h", "", Exempt) \
    X("video.builtin_codec", "video", "engine/video/VideoCodec.h", "", Exempt) \
    X("video.media_clock", "video", "engine/video/VideoClock.h", "", Exempt) \
    X("video.codec_config", "video", "engine/video/CodecConfig.h", "", Exempt) \
    X("video.platform_codecs", "video", "engine/video/VideoCodecPlatform.h", "", Exempt) \
    X("video.camera_capture", "video", "engine/video/CameraCapture.h", "", Exempt) \
    X("video.clip_recorder", "video", "engine/video/ClipRecorder.h", "", Exempt) \
    X("animation.capture_hand_rows", "animation", "engine/animation/capture/CaptureSkeleton.h", "", Exempt) \
    X("animation.landmark_json", "animation", "engine/animation/capture/LandmarkJson.h", "", Exempt) \
    X("animation.face_json", "animation", "engine/animation/capture/FaceJson.h", "", Exempt) \
    X("animation.capture_loess", "animation", "engine/animation/capture/TrackCleanup.h", "engine/animation/capture/GpuCapture.h", Tolerance) \
    X("animation.capture_bone_normalize", "animation", "engine/animation/capture/TrackCleanup.h", "engine/animation/capture/GpuCapture.h", Tolerance) \
    X("animation.capture_lift_scale", "animation", "engine/animation/capture/Lifting.h", "engine/animation/capture/GpuCapture.h", Tolerance) \
    X("animation.capture_pose_solve", "animation", "engine/animation/capture/PoseSolver.h", "engine/animation/capture/GpuCapture.h", Tolerance) \
    X("animation.capture_fingers", "animation", "engine/animation/capture/FingerSolver.h", "engine/animation/capture/GpuCapture.h", Tolerance) \
    X("animation.capture_face_channels", "animation", "engine/animation/capture/FaceCapture.h", "engine/animation/capture/GpuCapture.h", Tolerance) \
    X("animation.capture_face_smooth", "animation", "engine/animation/capture/FaceCapture.h", "engine/animation/capture/GpuCapture.h", Tolerance) \
    X("animation.capture_foot_lock", "animation", "engine/animation/capture/FootContacts.h", "engine/animation/capture/GpuCapture.h", Tolerance) \
    X("animation.capture_one_euro", "animation", "engine/animation/capture/TrackCleanup.h", "", Exempt) \
    X("animation.capture_lift_search", "animation", "engine/animation/capture/Lifting.h", "", Exempt) \
    X("animation.capture_contacts", "animation", "engine/animation/capture/FootContacts.h", "", Exempt) \
    X("animation.capture_live", "animation", "engine/animation/capture/LiveCapture.h", "", Exempt) \
    X("animation.capture_crop_tensor", "animation", "engine/animation/capture/PoseImage.h", "engine/animation/capture/GpuPoseImage.h", Tolerance) \
    X("animation.capture_heatmap_decode", "animation", "engine/animation/capture/PoseImage.h", "engine/animation/capture/GpuPoseImage.h", Tolerance) \
    X("animation.capture_simcc_decode", "animation", "engine/animation/capture/PoseImage.h", "engine/animation/capture/GpuPoseImage.h", Tolerance) \
    X("vision.flat_line_of_sight", "vision", "engine/game/VisionLos.h", "engine/game/GpuVision.h", BitExact) \
    X("caverns.density", "caverns", "engine/world/TerraWeaveCavernsMesh.h", "engine/render/TerraWeaveCavernsGpuMesh.h", BitExact) \
    X("caverns.mesh", "caverns", "engine/world/TerraWeaveCavernsMesh.h", "engine/render/TerraWeaveCavernsGpuMesh.h", BitExact) \
    X("cloth.solver", "cloth", "engine/cloth/Cloth.h", "engine/cloth/ClothGpu.h", Tolerance) \
    X("fluid.liqua_substep", "fluid", "engine/fluid/Liqua.h", "engine/fluid/GpuLiqua.h", BitExact) \
    X("fluid.liqua_lattice", "fluid", "engine/fluid/LiquaLattice.h", "engine/fluid/GpuLiquaLattice.h", BitExact) \
    X("fluid.liqua_smoke", "fluid", "engine/fluid/LiquaLattice.h", "engine/fluid/GpuLiquaLattice.h", BitExact) \
    X("fluid.liqua_flip", "fluid", "engine/fluid/LiquaFlip.h", "engine/fluid/GpuLiquaFlip.h", BitExact) \
    X("fluid.liqua_apic", "fluid", "engine/fluid/LiquaFlip.h", "engine/fluid/GpuLiquaFlip.h", BitExact) \
    X("fluid.liqua_flood", "fluid", "engine/fluid/LiquaFlood.h", "engine/fluid/GpuLiquaFlood.h", BitExact) \
    X("fluid.liqua_mesh", "fluid", "engine/fluid/LiquaMesh.h", "engine/fluid/GpuLiquaMesh.h", Tolerance) \
    X("fx.particles", "fx", "engine/fx/ParticleSystem.h", "engine/fx/SpectraGpuParticles.h", Tolerance) \
    X("fx.particle_evolution", "fx", "engine/fx/SpectraFxEvolutionKernel.h", "engine/fx/SpectraFxGpuEvolution.h", Tolerance) \
    X("vivid.body_measurements", "vivid", "engine/character/vivid/HumanMaterials.cpp", "", Exempt) \
    X("vivid.sparse_morph", "vivid", "engine/character/vivid/SparseMorph.h", "engine/character/vivid/GpuMorph.h", Tolerance) \
    X("modeling.sdf_field", "modeling", "libraries/include/aiverselib/modeling/SdfField.h", "libraries/include/aiverselib/modeling/GpuSdfField.h", Tolerance) \
    X("modeling.volume_mesh", "modeling", "libraries/modeling/VolumeCsg.cpp", "libraries/include/aiverselib/modeling/GpuVolumeMesh.h", Tolerance) \
    X("modeling.mesh_smooth", "modeling", "libraries/include/aiverselib/modeling/MeshOps.h", "libraries/include/aiverselib/modeling/GpuMeshOps.h", Tolerance) \
    X("modeling.mesh_displace", "modeling", "libraries/include/aiverselib/modeling/MeshOps.h", "libraries/include/aiverselib/modeling/GpuMeshOps.h", Tolerance) \
    X("modeling.mesh_decimate", "modeling", "libraries/modeling/MeshOps.cpp", "", Exempt) \
    X("modeling.texture_bake_trace", "modeling", "libraries/include/aiverselib/modeling/TextureBake.h", "libraries/include/aiverselib/modeling/GpuTextureBake.h", Tolerance) \
    X("modeling.texture_bake_wear", "modeling", "libraries/include/aiverselib/modeling/TextureBake.h", "libraries/include/aiverselib/modeling/GpuTextureBake.h", Tolerance) \
    X("modeling.texture_bake_setup", "modeling", "libraries/modeling/TextureBake.cpp", "", Exempt) \
    X("modeling.view_raster", "modeling", "libraries/include/aiverselib/modeling/ImageMatch.h", "libraries/include/aiverselib/modeling/GpuImageMatch.h", Tolerance) \
    X("modeling.silhouette_match", "modeling", "libraries/include/aiverselib/modeling/ImageMatch.h", "libraries/include/aiverselib/modeling/GpuImageMatch.h", BitExact) \
    X("modeling.image_contour", "modeling", "libraries/modeling/ImageMatch.cpp", "", Exempt) \
    X("modeling.outline_extrude", "modeling", "libraries/include/aiverselib/modeling/Outline.h", "libraries/include/aiverselib/modeling/GpuOutline.h", Tolerance) \
    X("modeling.outline_triangulate", "modeling", "libraries/modeling/Outline.cpp", "", Exempt) \
    X("modeling.curves", "modeling", "libraries/modeling/Curves.cpp", "", Exempt) \
    X("modeling.edges", "modeling", "libraries/modeling/Edges.cpp", "", Exempt) \
    X("modeling.fur", "modeling", "libraries/include/aiverselib/modeling/Fur.h", "libraries/include/aiverselib/modeling/GpuFur.h", Tolerance) \
    X("modeling.generator_layout", "modeling", "libraries/modeling/Generators.cpp", "", Exempt) \
    X("modeling.generator_mesh", "modeling", "libraries/include/aiverselib/modeling/Generators.h", "libraries/include/aiverselib/modeling/GpuGenerators.h", Tolerance) \
    X("world.terrain_sculpt", "world", "engine/world/TerrainBrush.h", "engine/world/GpuTerrainBrush.h", Tolerance) \
    X("world.terrain_splat", "world", "engine/world/TerrainBrush.h", "engine/world/GpuTerrainBrush.h", Tolerance) \
    X("world.terrain_scatter", "world", "engine/world/TerrainScatter.h", "", Exempt) \
    X("world.forest_ecology", "world", "engine/world/TerraWeaveForestEcology.h", "", Exempt) \
    X("world.planet_forest_ecology", "world", "libraries/include/aiverselib/world/EvolvePlanetForestEcology.h", "", Exempt) \
    X("audio.note_render", "audio", "engine/audio/gen/NoteRender.h", "engine/audio/gen/GpuNoteRender.h", Tolerance) \
    X("audio.effect_describe", "audio", "engine/audio/gen/SoundDescribe.h", "", Exempt) \
    X("audio.effect_synth", "audio", "engine/audio/Synth.h", "", Exempt) \
    X("audio.spatial_mix", "audio", "engine/audio/AudioMixer.h", "", Exempt) \
    X("neural.gemm", "neural", "engine/neural/NeuralOps.h", "engine/neural/GpuNeural.h", Tolerance) \
    X("neural.conv", "neural", "engine/neural/NeuralOps.h", "engine/neural/GpuNeural.h", Tolerance) \
    X("neural.pointwise", "neural", "engine/neural/NeuralOps.h", "engine/neural/GpuNeural.h", Tolerance) \
    X("neural.reduce", "neural", "engine/neural/NeuralOps.h", "engine/neural/GpuNeural.h", Tolerance) \
    X("neural.layout", "neural", "engine/neural/NeuralOps.h", "engine/neural/GpuNeural.h", Tolerance) \
    X("neural.recurrent", "neural", "engine/neural/NeuralOps.h", "engine/neural/GpuNeural.h", Tolerance) \
    X("neural.int_gemm", "neural", "engine/neural/NeuralQuant.h", "engine/neural/GpuNeural.h", BitExact) \
    X("neural.quantize", "neural", "engine/neural/NeuralQuant.h", "engine/neural/GpuNeural.h", BitExact) \
    X("modeling.sculpt", "modeling", "libraries/include/aiverselib/modeling/Sculpt.h", "libraries/include/aiverselib/modeling/GpuSculpt.h", Tolerance) \
    X("modeling.joint_sweep", "modeling", "libraries/include/aiverselib/modeling/JointSweep.h", "libraries/include/aiverselib/modeling/GpuJointSweep.h", Tolerance) \
    X("modeling.joints", "modeling", "libraries/modeling/Joints.cpp", "", Exempt) \
    X("animation.motion_path", "animation", "engine/animation/director/MotionPath.h", "", Exempt) \
    X("animation.motion_registry", "animation", "engine/animation/director/MotionProvider.h", "", Exempt) \
    X("animation.pose_registry", "animation", "engine/animation/capture/PoseEstimator.h", "", Exempt) \
    X("animation.director_frame_eval", "animation", "engine/animation/director/StubMotionProvider.h", "engine/animation/director/GpuMotionEval.h", Tolerance) \
    X("net.desync_report", "net", "engine/net/lockstep/Desync.h", "", Exempt) \
    X("net.time_travel", "net", "engine/net/lockstep/TimeTravel.h", "", Exempt) \
    X("net.authority_session", "net", "engine/net/authority/Session.cpp", "", Exempt) \
    X("net.region_ping", "net", "engine/net/online/Online.cpp", "", Exempt) \
    X("net.match_lease", "net", "engine/net/server/BattleControl.cpp", "", Exempt) \
    X("net.server_hosted_log", "net", "engine/net/server/ServerHosted.cpp", "", Exempt) \
    X("net.replica_wire", "net", "engine/net/replica/ReplicaWire.h", "", Exempt) \
    X("net.ecs_replica", "net", "engine/net/replica/EcsReplica.h", "", Exempt) \
    X("net.ecs_entities", "net", "engine/net/replica/EcsEntities.h", "", Exempt) \
    X("net.ecs_fields", "net", "engine/net/replica/EcsFields.h", "", Exempt) \
    X("net.ecs_mirrors", "net", "engine/net/replica/EcsMirrors.h", "", Exempt) \
    X("net.ecs_rpc", "net", "engine/net/replica/EcsRpc.h", "", Exempt) \
    X("net.damage_replica", "net", "engine/net/replica/DamageReplica.h", "", Exempt) \
    X("net.plant_replica", "net", "engine/net/replica/PlantReplica.h", "", Exempt) \
    X("net.replica_prefab", "net", "engine/net/replica/ReplicaPrefab.h", "", Exempt) \
    X("net.world_replica", "net", "engine/net/replica/WorldReplica.h", "", Exempt) \
    X("playtest.observer", "playtest", "engine/playtest/Playtest.cpp", "", Exempt) \
    X("i18n.text_direction", "i18n", "engine/i18n/TextDirection.h", "", Exempt) \
    X("i18n.font_set", "i18n", "engine/i18n/FontSet.h", "", Exempt) \
    X("i18n.project_tables", "i18n", "engine/i18n/ProjectLocalization.h", "", Exempt) \
    X("i18n.source_strings", "i18n", "engine/i18n/SourceStrings.cpp", "", Exempt) \
    X("ui.patch_layout", "ui", "engine/ui/UiPatch.h", "", Exempt) \
    X("ui.text_fit", "ui", "engine/ui/UiTextFit.cpp", "", Exempt) \
    X("ui.touch_scroll", "ui", "engine/ui/UiTouchScroll.h", "", Exempt) \
    X("voice.denoise", "voice", "engine/voice/VoiceDsp.h", "engine/voice/GpuDenoise.h", Tolerance) \
    X("voice.opus_codec", "voice", "engine/voice/VoiceCodec.h", "", Exempt) \
    X("markup.repro_export", "markup", "engine/markup/MarkupRepro.h", "", Exempt) \
    X("sim.execution_trace", "sim", "engine/sim/ExecutionTrace.h", "", Exempt) \
    X("sim.replay_keyframes", "sim", "engine/sim/ReplayKeyframes.h", "", Exempt) \
    X("render.splat_project", "render", "engine/render/splat/SplatProject.h", "engine/render/splat/GpuSplatProject.h", Tolerance) \
    X("render.splat_chunk_order", "render", "engine/render/splat/SplatChunks.h", "", Exempt) \
    X("render.sprite_deformation_bake", "render", "engine/render/SpriteDeformation.h", "", Exempt) \
    X("render.grass_clump", "render", "engine/render/TerraWeaveGrassClump.h", "", Exempt) \
    X("physics.box3d_scene", "physics", "engine/physics/Scene.cpp", "", Exempt) \
    X("render.ground_cover_chunks", "render", "engine/view/game/GameGroundCover.h", "", Exempt) \
    X("render.scene_history", "render", "engine/view/SceneHistory.h", "", Exempt) \
    X("game.lanes", "game", "engine/game/Lanes.cpp", "", Exempt) \
    X("game.routes", "game", "engine/game/Routes.cpp", "", Exempt) \
    X("game.script_api", "game", "engine/game/ScriptApi.cpp", "", Exempt) \
    X("nav.grid_step_masks", "nav", "engine/nav/GridStepMasks.h", "", Exempt) \
    X("render.mobile_glsl_policy", "render", "engine/render/MobileGlslPolicy.h", "", Exempt) \
    X("render.splat_convert", "render", "engine/render/splat/SplatConvert.h", "", Exempt) \
    X("render.splat_gltf", "render", "engine/render/splat/SplatGltf.cpp", "", Exempt) \
    X("render.splat_placement", "render", "engine/render/splat/SplatComponents.h", "", Exempt) \
    X("render.splat_proxy_scene", "render", "engine/render/splat/SplatProxyScene.h", "", Exempt) \
    X("render.splat_proxy", "render", "engine/render/splat/SplatProxy.h", "engine/render/splat/GpuSplatProxy.h", Tolerance) \
    X("render.splat_light_bake", "render", "engine/render/splat/SplatLightBake.h", "", Exempt) \
    X("render.splat_light", "render", "engine/render/splat/SplatLight.h", "engine/render/splat/GpuSplatLight.h", Tolerance) \
    X("render.strata_triangle_budget", "render", "engine/render/StrataTriangleBudget.h", "", Exempt) \
    X("render.texture_budget", "render", "engine/render/ModelTextureBudget.h", "", Exempt) \
    X("modeling.asset_licenses", "modeling", "engine/data/AssetLicenses.h", "", Exempt) \
    X("modeling.asset_pack", "modeling", "libraries/modeling/AssetPack.cpp", "", Exempt) \
    X("destruction.area_damage", "destruction", "engine/destruction/Load.h", "engine/destruction/GpuDestructionLoad.h", BitExact) \
    X("destruction.load_paths", "destruction", "engine/destruction/Load.h", "engine/destruction/GpuDestructionLoad.h", BitExact) \
    X("destruction.debris", "destruction", "engine/destruction/Debris.h", "engine/destruction/GpuDestructionDebris.h", BitExact) \
    X("destruction.runtime_split", "destruction", "engine/destruction/Split.h", "engine/destruction/GpuDestructionSplit.h", BitExact) \
    X("destruction.core", "destruction", "engine/destruction/Destruction.h", "", Exempt) \
    X("destruction.asset", "destruction", "engine/destruction/Asset.h", "", Exempt) \
    X("destruction.asset_export", "destruction", "libraries/modeling/Destruction.cpp", "", Exempt) \
    X("destruction.debris_box3d", "destruction", "engine/destruction/DestructionDebris.h", "", Exempt) \
    X("destruction.adapters", "destruction", "engine/destruction/Adapters.h", "", Exempt) \
    X("destruction.shards", "destruction", "engine/destruction/Shards.h", "", Exempt) \
    X("destruction.breakables_adapter", "destruction", "libraries/include/aiverselib/mechanics/BreakablesShatter.h", "", Exempt) \
    X("destruction.preview", "destruction", "engine/destruction/Preview.h", "", Exempt) \
    X("destruction.net", "destruction", "engine/destruction/Net.h", "", Exempt) \
    X("xr.hand_gestures", "xr", "engine/platform/input/XrInput.h", "", Exempt) \
    X("xr.simulator", "xr", "engine/platform/XrSimulator.h", "", Exempt) \
    X("xr.openxr_bindings", "xr", "engine/xr/OpenXrBindings.h", "", Exempt) \
    X("xr.openxr_input", "xr", "engine/xr/OpenXrInput.h", "", Exempt) \
    X("xr.rig", "xr", "engine/xr/XrRig.h", "", Exempt) \
    X("xr.grab", "xr", "engine/xr/XrGrab.h", "", Exempt) \
    X("xr.teleport", "xr", "engine/xr/XrTeleport.h", "", Exempt) \
    X("xr.world_ui", "xr", "engine/xr/XrWorldUi.h", "", Exempt) \
    X("xr.panel_view", "xr", "engine/xr/XrPanelView.h", "", Exempt) \
    X("xr.haptics", "xr", "engine/xr/XrHaptics.h", "", Exempt) \
    X("xr.ar_session", "xr", "engine/xr/ArSession.h", "", Exempt) \
    X("xr.ar_native_mapping", "xr", "engine/xr/ArNativeMapping.h", "", Exempt) \
    X("xr.ar_native_backend", "xr", "engine/xr/ArNativeBackend.h", "", Exempt) \
    X("xr.ar_native_none", "xr", "engine/xr/ArNativeNone.cpp", "", Exempt) \
    X("xr.arcore_backend", "xr", "engine/xr/ArCoreBackend.cpp", "", Exempt) \
    X("xr.arkit_backend", "xr", "engine/xr/ArKitBackend.mm", "", Exempt) \
    X("xr.ar_probe", "xr", "engine/xr/ArProbe.h", "", Exempt) \
    X("xr.ar_camera_background", "xr", "engine/xr/ArCameraBackground.h", "", Exempt) \
    X("xr.webxr_protocol", "xr", "engine/xr/WebXrProtocol.h", "", Exempt) \
    X("xr.tools", "xr", "engine/xr/XrTools.h", "", Exempt) \
    X("audio.speech_render", "audio", "engine/audio/speech/Speech.h", "engine/audio/speech/GpuSpeechRender.h", Tolerance) \
    X("audio.speech_text", "audio", "engine/audio/speech/SpeechText.cpp", "", Exempt) \
    X("audio.speech_controls", "audio", "engine/audio/speech/SpeechRender.cpp", "", Exempt) \
    X("audio.speech_neural", "audio", "engine/audio/speech/NeuralVoice.h", "", Exempt) \
    X("fracture.plane_slicer", "fracture", "engine/geometry/fracture/MeshPlaneSlicer.h", "", Exempt) \
    X("fracture.cap_triangulator", "fracture", "engine/geometry/fracture/MeshCapTriangulator.h", "", Exempt) \
    X("fracture.connectivity", "fracture", "engine/geometry/fracture/MeshConnectivity.h", "", Exempt) \
    X("fracture.shard_properties", "fracture", "engine/geometry/fracture/ShardProperties.h", "", Exempt) \
    X("fracture.voronoi", "fracture", "engine/geometry/fracture/VoronoiFracture.h", "", Exempt) \
    X("gameplay.polaris_pairs", "gameplay", "engine/mechanics/Polaris.h", "engine/mechanics/GpuPolaris.h", Tolerance) \
    X("gameplay.resonance_response", "gameplay", "engine/mechanics/Resonance.h", "engine/mechanics/GpuResonance.h", Tolerance) \
    X("gameplay.resonance_transfer", "gameplay", "engine/mechanics/Resonance.h", "engine/mechanics/GpuResonance.h", Tolerance) \
    X("gameplay.umbra_projection", "gameplay", "engine/mechanics/Umbra.h", "engine/mechanics/GpuUmbra.h", Tolerance) \
    X("gameplay.umbra_support", "gameplay", "engine/mechanics/UmbraSupport.h", "engine/mechanics/GpuUmbra.h", Tolerance) \
    X("gameplay.project_document", "gameplay", "engine/mechanics/MechanicDocument.h", "", Exempt) \
    X("gameplay.actions_project", "gameplay", "libraries/include/aiverselib/mechanics/project/ProjectActions.h", "", Exempt) \
    X("gameplay.actions_rules", "gameplay", "libraries/include/aiverselib/mechanics/project/RulesActions.h", "", Exempt) \
    X("gameplay.actions_time", "gameplay", "libraries/include/aiverselib/mechanics/project/TimeActions.h", "", Exempt) \
    X("gameplay.actions_physics", "gameplay", "libraries/include/aiverselib/mechanics/project/PhysicsActions.h", "", Exempt) \
    X("gameplay.view_time", "gameplay", "libraries/include/aiverselib/mechanics/project/TimeView.h", "", Exempt) \
    X("gameplay.view_project", "gameplay", "libraries/include/aiverselib/mechanics/project/ProjectView.h", "", Exempt) \
    X("gameplay.project_map", "gameplay", "libraries/include/aiverselib/mechanics/project/ProjectMechanics.h", "", Exempt) \
    X("gameplay.project_time", "gameplay", "libraries/include/aiverselib/mechanics/project/TimeBindings.h", "", Exempt) \
    X("gameplay.project_rules", "gameplay", "libraries/include/aiverselib/mechanics/project/RulesBindings.h", "", Exempt) \
    X("gameplay.project_physics", "gameplay", "libraries/include/aiverselib/mechanics/project/PhysicsBindings.h", "", Exempt) \
    X("gameplay.chronos_clip", "gameplay", "libraries/include/aiverselib/mechanics/portals-rewind/Chronos.h", "", Exempt) \
    X("gameplay.chronos_lifetime", "gameplay", "libraries/include/aiverselib/mechanics/portals-rewind/ChronosEcs.h", "", Exempt) \
    X("gameplay.fold_crossing", "gameplay", "libraries/include/aiverselib/mechanics/portals-rewind/Fold.h", "", Exempt) \
    X("gameplay.forensics_disclosure", "gameplay", "libraries/include/aiverselib/world/SocietyForensics.h", "", Exempt) \
    X("gameplay.glyph_commands", "gameplay", "libraries/include/aiverselib/systems/Glyph.h", "", Exempt) \
    X("gameplay.glyph_gate", "gameplay", "engine/game/GateLock.h", "", Exempt) \
    X("gameplay.nexus_damage", "gameplay", "engine/mechanics/EcsDamageSystems.h", "", Exempt) \
    X("gameplay.nexus_heat", "gameplay", "libraries/include/aiverselib/mechanics/NexusHeat.h", "", Exempt) \
    X("gameplay.nexus_impulse", "gameplay", "engine/physics/NexusImpulse.h", "", Exempt) \
    X("gameplay.nexus_movement", "gameplay", "engine/mechanics/EcsLocomotionSystems.h", "", Exempt) \
    X("gameplay.oath_lifecycle", "gameplay", "libraries/include/aiverselib/systems/Oath.h", "", Exempt) \
    X("gameplay.oath_inventory", "gameplay", "libraries/include/aiverselib/systems/OathInventory.h", "", Exempt) \
    X("gameplay.palimpsest_history", "gameplay", "libraries/include/aiverselib/mechanics/portals-rewind/Palimpsest.h", "", Exempt) \
    X("gameplay.parallax_placement", "gameplay", "libraries/include/aiverselib/mechanics/Parallax.h", "", Exempt) \
    X("gameplay.polaris_host", "gameplay", "libraries/include/aiverselib/world/PolarisHost.h", "", Exempt) \
    X("gameplay.polaris_scene", "gameplay", "engine/physics/PolarisBox3D.h", "", Exempt) \
    X("gameplay.resonance_host", "gameplay", "libraries/include/aiverselib/world/ResonanceHost.h", "", Exempt) \
    X("gameplay.resonance_links", "gameplay", "engine/world/ResonanceLinks.h", "", Exempt) \
    X("gameplay.umbra_arbitration", "gameplay", "engine/mechanics/UmbraSupport.h", "", Exempt) \
    X("anatomy.damage_policy", "anatomy", "libraries/include/aiverselib/mechanics/anatomy/AnatomyDamagePolicy.h", "", Exempt) \
    X("anatomy.spatial_index", "anatomy", "libraries/include/aiverselib/mechanics/anatomy/AnatomySpatialIndex.h", "", Exempt)

struct TwinInfo {
    std::string_view id, area, cpu, gpu;
    TwinCheck check = TwinCheck::Exempt;
    bool hasGpu() const { return !gpu.empty(); }
    // A bit-exact twin returns the CPU's bits, so the path may change between any two calls, also in the
    // deterministic numeric mode. Every other twin changes path only at a safe point chosen by its owner.
    bool switchableLive() const { return check == TwinCheck::BitExact && hasGpu(); }
};

namespace detail {
#define AIVERSE_COMPUTE_TWIN_ROW(id, area, cpu, gpu, check) TwinInfo{id, area, cpu, gpu, TwinCheck::check},
inline constexpr TwinInfo kTwins[] = {AIVERSE_COMPUTE_TWINS(AIVERSE_COMPUTE_TWIN_ROW)};
#undef AIVERSE_COMPUTE_TWIN_ROW
}  // namespace detail

inline constexpr std::span<const TwinInfo> computeTwins() { return detail::kTwins; }

// Index of `id` in computeTwins(), or -1. Indices are stable within one build only; persist ids, never indices.
inline constexpr int computeTwinIndex(std::string_view id) {
    for (size_t i = 0; i < std::size(detail::kTwins); ++i)
        if (detail::kTwins[i].id == id) return int(i);
    return -1;
}

inline constexpr const TwinInfo* findComputeTwin(std::string_view id) {
    const int i = computeTwinIndex(id);
    return i < 0 ? nullptr : &detail::kTwins[size_t(i)];
}

inline constexpr std::string_view twinCheckName(TwinCheck c) {
    switch (c) {
        case TwinCheck::BitExact: return "bit-exact";
        case TwinCheck::Tolerance: return "tolerance";
        case TwinCheck::Conservative: return "conservative";
        case TwinCheck::Exempt: return "exempt";
    }
    return "exempt";
}

namespace detail {
inline constexpr bool catalogIdsUnique() {
    for (size_t i = 0; i < std::size(kTwins); ++i)
        for (size_t j = i + 1; j < std::size(kTwins); ++j)
            if (kTwins[i].id == kTwins[j].id) return false;
    return true;
}
inline constexpr bool catalogRowsConsistent() {
    for (const auto& t : kTwins)
        if ((t.check == TwinCheck::Exempt) != t.gpu.empty() || t.cpu.empty() || t.area.empty() ||
            t.id.substr(0, t.area.size()) != t.area || t.id.size() <= t.area.size() || t.id[t.area.size()] != '.')
            return false;
    return true;
}
static_assert(catalogIdsUnique(), "compute twin ids must be unique");
static_assert(catalogRowsConsistent(), "exempt rows have no GPU header, others have one; id starts with `<area>.`");
}  // namespace detail

}  // namespace aiverse::compute
