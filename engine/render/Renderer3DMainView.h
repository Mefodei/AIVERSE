#pragma once
// Private to the Renderer3D implementation files (never included by engine users).
// Per-frame values of the main view that Renderer3D::render() hands to its main-view passes: the target and size
// render() resolved, and the opaque mesh encoder state that renderMainOpaque() builds and renderTransparentMeshes()
// reads again for non-water meshes. Lives on render()'s stack for one frame; holds no GPU resource.
#include "Renderer3D.h"
#include "VirtualShadowSurfaceLights.h"

namespace aiverse::render {

struct Renderer3D::MainViewFrame {
    MainViewFrame(const gfx::PassDesc& pass, int width, int height, bool legacyVirtualDirect)
        : mainPass(pass), sw(width), sh(height), legacyVirtualDirectAllowed(legacyVirtualDirect) {}
    MainViewFrame(const MainViewFrame&) = delete;
    MainViewFrame& operator=(const MainViewFrame&) = delete;
    const gfx::PassDesc& mainPass;               // main scene pass (post hook's scene target or the screen pass)
    int sw = 0, sh = 0;                          // scene size of this view
    bool legacyVirtualDirectAllowed = false;     // legacy local VSM direct light owner allowed this frame
    // Opaque mesh encoder (drawMainMeshItem): receiver pipelines chosen before the colour encoder opens.
    gfx::PipelineHandle virtualLit{};            // sun VSM colour receiver
    LocalVsmSurfacePacket surfaceLights;         // local VSM surface lights packet
    gfx::PipelineHandle surfaceLit{};            // local VSM surface receiver
    bool surfaceLitCombined = false;             // surfaceLit also carries the sun VSM colour receiver
    gfx::PipelineHandle opaqueMeshPipe{};        // pipeline currently bound by the mesh encoder
    // Results of the opaque pass read by the translucent pass.
    bool forwardSsrShade = false;                // forward model SSR shaded the opaque models a second time
    bool gbufferPass = false;                    // the opaque models went through the shared surface G-buffer
};

} // namespace aiverse::render
