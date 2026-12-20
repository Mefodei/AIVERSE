// WebGPU RHI backend (web build, docs/webgpu.md). W1: device, surface, buffers, textures, screen passes.
// W2: programs from the offline WGSL pack, pipelines, uniforms, textures/samplers, offscreen and MRT passes.
// Conventions follow the unflipped Vulkan backend: clip depth [0,1], texel row 0 = bottom of clip space (the
// WGSL vertex stage negates y, tools/webgpu/glsl_webgpu_spv.cpp), frames render into a back buffer that is
// blitted flipped onto the canvas.
#include "engine/gfx/webgpu/WebGPU.h"

#if defined(AIVERSE_WITH_WEBGPU)
#include <webgpu/webgpu_cpp.h>
#include <emscripten/emscripten.h>

#include "engine/gfx/vulkan/VkGlslText.h"
#include "engine/gfx/webgpu/WgslPack.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace aiverse::gfx {
namespace {

wgpu::TextureFormat toWgpu(PixelFormat f) {
    switch (f) {
    case PixelFormat::RGBA8: return wgpu::TextureFormat::RGBA8Unorm;
    case PixelFormat::RGBA8_sRGB: return wgpu::TextureFormat::RGBA8UnormSrgb;
    case PixelFormat::R8: return wgpu::TextureFormat::R8Unorm;
    case PixelFormat::RG8: return wgpu::TextureFormat::RG8Unorm;
    case PixelFormat::Depth: return wgpu::TextureFormat::Depth32Float;   // sampled, compared and read back
    case PixelFormat::RGBA32F: return wgpu::TextureFormat::RGBA32Float;
    case PixelFormat::RGBA16F: return wgpu::TextureFormat::RGBA16Float;
    case PixelFormat::R16F: return wgpu::TextureFormat::R16Float;
    case PixelFormat::RG16F: return wgpu::TextureFormat::RG16Float;
    case PixelFormat::R32F: return wgpu::TextureFormat::R32Float;
    case PixelFormat::RG32F: return wgpu::TextureFormat::RG32Float;
    case PixelFormat::BC1: return wgpu::TextureFormat::BC1RGBAUnorm;
    case PixelFormat::BC1_sRGB: return wgpu::TextureFormat::BC1RGBAUnormSrgb;
    case PixelFormat::BC3: return wgpu::TextureFormat::BC3RGBAUnorm;
    case PixelFormat::BC3_sRGB: return wgpu::TextureFormat::BC3RGBAUnormSrgb;
    case PixelFormat::BC4: return wgpu::TextureFormat::BC4RUnorm;
    case PixelFormat::BC5: return wgpu::TextureFormat::BC5RGUnorm;
    case PixelFormat::BC6H_UFloat: return wgpu::TextureFormat::BC6HRGBUfloat;
    case PixelFormat::BC6H_SFloat: return wgpu::TextureFormat::BC6HRGBFloat;
    case PixelFormat::BC7: return wgpu::TextureFormat::BC7RGBAUnorm;
    case PixelFormat::BC7_sRGB: return wgpu::TextureFormat::BC7RGBAUnormSrgb;
    case PixelFormat::ETC2_RGB8: return wgpu::TextureFormat::ETC2RGB8Unorm;
    case PixelFormat::ETC2_RGB8_sRGB: return wgpu::TextureFormat::ETC2RGB8UnormSrgb;
    case PixelFormat::ETC2_RGBA8: return wgpu::TextureFormat::ETC2RGBA8Unorm;
    case PixelFormat::ETC2_RGBA8_sRGB: return wgpu::TextureFormat::ETC2RGBA8UnormSrgb;
    case PixelFormat::EAC_R11: return wgpu::TextureFormat::EACR11Unorm;
    case PixelFormat::ASTC_4x4: return wgpu::TextureFormat::ASTC4x4Unorm;
    case PixelFormat::ASTC_4x4_sRGB: return wgpu::TextureFormat::ASTC4x4UnormSrgb;
    case PixelFormat::ASTC_6x6: return wgpu::TextureFormat::ASTC6x6Unorm;
    case PixelFormat::ASTC_6x6_sRGB: return wgpu::TextureFormat::ASTC6x6UnormSrgb;
    }
    return wgpu::TextureFormat::Undefined;
}

bool isBc(PixelFormat f) {
    switch (f) {
    case PixelFormat::BC1: case PixelFormat::BC1_sRGB: case PixelFormat::BC3: case PixelFormat::BC3_sRGB:
    case PixelFormat::BC4: case PixelFormat::BC5: case PixelFormat::BC6H_UFloat: case PixelFormat::BC6H_SFloat:
    case PixelFormat::BC7: case PixelFormat::BC7_sRGB: return true;
    default: return false;
    }
}
bool isEtc(PixelFormat f) {
    return f == PixelFormat::ETC2_RGB8 || f == PixelFormat::ETC2_RGB8_sRGB || f == PixelFormat::ETC2_RGBA8 ||
           f == PixelFormat::ETC2_RGBA8_sRGB || f == PixelFormat::EAC_R11;
}
bool isAstc(PixelFormat f) {
    return f == PixelFormat::ASTC_4x4 || f == PixelFormat::ASTC_4x4_sRGB || f == PixelFormat::ASTC_6x6 ||
           f == PixelFormat::ASTC_6x6_sRGB;
}

std::string viewString(wgpu::StringView s) {
    return s.data ? std::string(s.data, s.length == WGPU_STRLEN ? std::strlen(s.data) : s.length) : std::string();
}

struct WBuffer { wgpu::Buffer buffer; BufferType type; Usage usage; size_t size = 0; };
struct WTexture { wgpu::Texture texture; wgpu::TextureView view; TextureDesc desc; wgpu::TextureFormat format{}; int mips = 1;
                  int layers = 1; bool array = false; };   // array: Texture2DArray, view is 2DArray (W6f page tables)

using webgpu::WgslBinding;

// A linked program: both stages' modules and the union of their resource declarations.
struct WProgram {
    wgpu::ShaderModule vertex, fragment;
    std::vector<WgslBinding> bindings;
    std::vector<uint8_t> stages;   // per binding: 1 vertex, 2 fragment (bind group layout visibility)
    std::string error;
    std::string key;               // "<vertex fnv>-<fragment fnv>" for diagnostics
    bool missing = false;          // not in the pack (recorded; draws skipped) vs unusable (creation fails)
};
struct WShader { std::string vs, fs; bool linear = false; };
// One concrete wgpu pipeline of a PipelineDesc: pass formats, HDR variant and which texture slots hold
// unfilterable textures (depth / float32) decide the layout and the program variant.
struct WVariant {
    std::array<wgpu::TextureFormat, kMaxRenderTargetColors> colors{};
    int colorCount = 0, samples = 1;
    wgpu::TextureFormat depth = wgpu::TextureFormat::Undefined;
    bool hdr = false;
    uint32_t unfilterable = 0;
    wgpu::RenderPipeline pipeline;
    wgpu::BindGroupLayout layout0, layout1;
    const WProgram* program = nullptr;
};
struct WPipeline { PipelineDesc desc; std::vector<WVariant> variants; std::string label; };

constexpr size_t kUniformRange = 4096;                 // per slot, as the Vulkan backend (maxUniformBytes)
constexpr size_t kUniformChunk = 1u << 20;             // ring chunk; kUniformRange slack past the last offset
constexpr int kTextureSlots = vk::kMaxTextureSlots;
constexpr const char* kWgslPackPath = "/shaders.wgslpack";
// Screen depth: 24-bit is enough for the GL-range depth the engine writes and is cheaper to keep in tile
// memory on mobile GPUs than Depth32Float (render-target depth formats are unchanged).
constexpr wgpu::TextureFormat kScreenDepth = wgpu::TextureFormat::Depth24Plus;
constexpr double kBlockingWaitMs = 600000.0;   // readBuffer / waitForSubmittedGpuWork (ASYNCIFY tools and tests only)

const char* kBlitWgsl = R"WGSL(
@group(0) @binding(0) var src : texture_2d<f32>;
@vertex fn vs(@builtin(vertex_index) i : u32) -> @builtin(position) vec4f {
    let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u));
    return vec4f(p * 2.0 - 1.0, 0.0, 1.0);
}
@fragment fn fs(@builtin(position) pos : vec4f) -> @location(0) vec4f {
    let size = vec2i(textureDimensions(src));
    return textureLoad(src, vec2i(i32(pos.x), size.y - 1 - i32(pos.y)), 0);
}
)WGSL";

// Box-filtered mip level from the level above (texture rows keep their order; backend-internal shader).
const char* kMipWgsl = R"WGSL(
@group(0) @binding(0) var src : texture_2d<f32>;
@group(0) @binding(1) var smp : sampler;
struct VO { @builtin(position) pos : vec4f, @location(0) uv : vec2f };
@vertex fn vs(@builtin(vertex_index) i : u32) -> VO {
    let p = vec2f(f32((i << 1u) & 2u), f32(i & 2u));
    var o : VO;
    o.pos = vec4f(p * 2.0 - 1.0, 0.0, 1.0);
    o.uv = vec2f(p.x, 1.0 - p.y);
    return o;
}
@fragment fn fs(v : VO) -> @location(0) vec4f { return textureSampleLevel(src, smp, v.uv, 0.0); }
)WGSL";

wgpu::VertexFormat vertexFormat(VertexFormat f) {
    switch (f) {
    case VertexFormat::Float2: return wgpu::VertexFormat::Float32x2;
    case VertexFormat::Float3: return wgpu::VertexFormat::Float32x3;
    case VertexFormat::Float4: return wgpu::VertexFormat::Float32x4;
    case VertexFormat::UByte4N: return wgpu::VertexFormat::Unorm8x4;
    case VertexFormat::UByte4: return wgpu::VertexFormat::Unorm8x4;   // + vertex program rescaled by 255
    }
    return wgpu::VertexFormat::Float32x3;
}

void blendState(BlendMode m, wgpu::BlendState& b) {
    auto set = [&](wgpu::BlendFactor sc, wgpu::BlendFactor dc, wgpu::BlendFactor sa, wgpu::BlendFactor da,
                   wgpu::BlendOperation op = wgpu::BlendOperation::Add) {
        b.color.operation = op; b.color.srcFactor = sc; b.color.dstFactor = dc;
        b.alpha.operation = wgpu::BlendOperation::Add; b.alpha.srcFactor = sa; b.alpha.dstFactor = da;
    };
    using F = wgpu::BlendFactor;
    switch (m) {   // same factors as the Vulkan backend's blendState
    case BlendMode::Opaque: break;
    case BlendMode::Alpha: set(F::SrcAlpha, F::OneMinusSrcAlpha, F::One, F::OneMinusSrcAlpha); break;
    case BlendMode::Additive: set(F::SrcAlpha, F::One, F::One, F::One); break;
    case BlendMode::AdditiveUnweighted: set(F::One, F::One, F::One, F::One); break;
    case BlendMode::Premultiplied: set(F::One, F::OneMinusSrcAlpha, F::One, F::OneMinusSrcAlpha); break;
    case BlendMode::Multiply: set(F::Dst, F::Zero, F::Zero, F::One); break;
    case BlendMode::Subtract: set(F::SrcAlpha, F::One, F::Zero, F::One, wgpu::BlendOperation::ReverseSubtract); break;
    case BlendMode::Screen: set(F::One, F::OneMinusSrc, F::One, F::OneMinusSrcAlpha); break;
    }
}

wgpu::TextureViewDimension viewDim(WgslBinding::Dim d) {
    switch (d) {
    case WgslBinding::Dim::D2: return wgpu::TextureViewDimension::e2D;
    case WgslBinding::Dim::D2Array: return wgpu::TextureViewDimension::e2DArray;
    case WgslBinding::Dim::Cube: return wgpu::TextureViewDimension::Cube;
    case WgslBinding::Dim::CubeArray: return wgpu::TextureViewDimension::CubeArray;
    case WgslBinding::Dim::D3: return wgpu::TextureViewDimension::e3D;
    }
    return wgpu::TextureViewDimension::e2D;
}

bool isDepthFormat(wgpu::TextureFormat f) {
    return f == wgpu::TextureFormat::Depth32Float || f == wgpu::TextureFormat::Depth24Plus ||
           f == wgpu::TextureFormat::Depth16Unorm || f == wgpu::TextureFormat::Depth24PlusStencil8;
}

class WebGPUDevice;
WebGPUDevice* g_live = nullptr;  // for the loss callback; one device per page

class WebGPUDevice final : public Device {
public:
    ~WebGPUDevice() override { if (g_live == this) g_live = nullptr; }
    WebGPUDevice(wgpu::Instance instance, wgpu::Adapter adapter, wgpu::Device device, std::string canvas,
                 const std::string& pack, bool record)
        : instance_(std::move(instance)), adapter_(std::move(adapter)), device_(std::move(device)),
          canvas_(std::move(canvas)) {
        record_ = record;
        computeOptIn_ = EM_ASM_INT({ return new URLSearchParams(location.search).get("webgpucompute") === "1" ? 1 : 0; }) != 0;
        statsOn_ = EM_ASM_INT({ return new URLSearchParams(location.search).get("webgpustats") === "1" ? 1 : 0; }) != 0;
        // A/B switches for device measurements: ?webgpublit=1 restores the back buffer + present blit,
        // ?webgpudepthstore=1 always stores the screen depth.
        blitPresent_ = EM_ASM_INT({ return new URLSearchParams(location.search).get("webgpublit") === "1" ? 1 : 0; }) != 0;
        keepScreenDepth_ = EM_ASM_INT({ return new URLSearchParams(location.search).get("webgpudepthstore") === "1" ? 1 : 0; }) != 0;
        queue_ = device_.GetQueue();
        info_.backend = Backend::WebGPU;
        info_.clipDepthZeroToOne = false;   // GL depth range: translateGlsl remaps clip z, as on Vulkan
        info_.renderTargetFlipY = false;
        wgpu::AdapterInfo ai;
        adapter_.GetInfo(&ai);
        const std::string vendor = viewString(ai.vendor), arch = viewString(ai.architecture),
                          desc = viewString(ai.description);
        info_.name = "WebGPU " + (desc.empty() ? vendor + (arch.empty() ? "" : " " + arch) : desc);
        bc_ = device_.HasFeature(wgpu::FeatureName::TextureCompressionBC);
        etc_ = device_.HasFeature(wgpu::FeatureName::TextureCompressionETC2);
        astc_ = device_.HasFeature(wgpu::FeatureName::TextureCompressionASTC);
        timestamps_ = device_.HasFeature(wgpu::FeatureName::TimestampQuery);
        device_.GetLimits(&limits_);
        {   // texture slot tier (maxFragmentTextureSlots): WebGL2 tier by default, desktop tier on request
            const int desktop = EM_ASM_INT({ return new URLSearchParams(location.search).get("webgputier") === "desktop" ? 1 : 0; });
            const int forced = EM_ASM_INT({ return parseInt(new URLSearchParams(location.search).get("webgpuslots") || "0") || 0; });
            const uint32_t bound = std::min(limits_.maxSampledTexturesPerShaderStage, limits_.maxSamplersPerShaderStage);
            if (forced > 0) textureSlots_ = std::clamp(forced, 1, 32);
            else if (desktop) textureSlots_ = int(std::min<uint32_t>(32, std::max<uint32_t>(16, bound)));
            if (desktop || forced > 0)
                std::printf("[gfx] WebGPU texture slots %d (adapter binds %u per stage)\n", textureSlots_, bound);
        }
        wgpu::EmscriptenSurfaceSourceCanvasHTMLSelector src;
        src.selector = canvas_.c_str();
        wgpu::SurfaceDescriptor sd;
        sd.nextInChain = &src;
        surface_ = instance_.CreateSurface(&sd);
        wgpu::SurfaceCapabilities caps;
        surface_.GetCapabilities(adapter_, &caps);
        surfaceFormat_ = caps.formatCount ? caps.formats[0] : wgpu::TextureFormat::BGRA8Unorm;
        // Screen passes draw straight into the canvas texture in GL row order (vertex stage negates clip y);
        // the compositor shows the canvas flipped (CSS scaleY(-1)), so no full-screen present blit is needed
        // (one screen-sized read + write less per frame: a large share of a tiled mobile GPU's bandwidth).
        // Pointer coordinates use the element's box (getBoundingClientRect), which the transform keeps.
        if (!blitPresent_)
            EM_ASM({ var c = document.querySelector(UTF8ToString($0)); if (c) c.style.transform = "scaleY(-1)"; }, canvas_.c_str());
        float32Filterable_ = device_.HasFeature(wgpu::FeatureName::Float32Filterable);
        indirectFirstInstance_ = device_.HasFeature(wgpu::FeatureName::IndirectFirstInstance);
        loadPack(pack);
        if (blitPresent_) createBlit();
        if (statsOn_) enableGpuPassTimeline(true);
        std::fprintf(stderr, "[gfx] %s (surface %s, bc=%d etc2=%d astc=%d timestamps=%d, present %s)\n", info_.name.c_str(),
                     surfaceFormat_ == wgpu::TextureFormat::BGRA8Unorm ? "bgra8unorm" : "rgba8unorm",
                     int(bc_), int(etc_), int(astc_), int(timestamps_), blitPresent_ ? "blit" : "direct");
    }

    void markLost() { lost_ = true; }
    bool lost() const { return lost_; }

    const DeviceInfo& info() const override { return info_; }
    const std::string& lastError() const override { return error_; }
    bool supports(PixelFormat f) const override {
        if (isBc(f)) return bc_;
        if (isEtc(f)) return etc_;
        if (isAstc(f)) return astc_;
        return toWgpu(f) != wgpu::TextureFormat::Undefined;
    }

    // ---- buffers ----
    BufferHandle createBuffer(const BufferDesc& d) override {
        WBuffer b;
        b.type = d.type;
        b.usage = d.usage;
        b.size = std::max<size_t>(4, (d.size + 3) & ~size_t(3));
        b.buffer = makeBuffer(d.type, b.size, d.label);
        if (!b.buffer) { error_ = "WebGPU: buffer creation failed"; return {}; }
        if (d.data && d.size) write(b.buffer, 0, d.data, d.size);
        const uint32_t id = next_++;
        buffers_.emplace(id, std::move(b));
        return BufferHandle{id};
    }
    void updateBuffer(BufferHandle h, const void* data, size_t size, size_t offset) override {
        auto it = buffers_.find(h.id);
        if (it == buffers_.end() || !data || !size) return;
        WBuffer& b = it->second;
        if (offset + size > b.size) {
            if (b.usage != Usage::Dynamic) return;
            // Grow: a new buffer keeps the old prefix (copied on the GPU, in queue order).
            const size_t grown = std::max(((offset + size) + 3) & ~size_t(3), b.size * 2);
            wgpu::Buffer bigger = makeBuffer(b.type, grown, nullptr);
            wgpu::CommandEncoder enc = device_.CreateCommandEncoder();
            enc.CopyBufferToBuffer(b.buffer, 0, bigger, 0, b.size);
            wgpu::CommandBuffer cmd = enc.Finish();
            queue_.Submit(1, &cmd);
            b.buffer = bigger;
            b.size = grown;
        }
        write(b.buffer, offset, data, size);
    }
    void destroyBuffer(BufferHandle h) override {
        auto it = buffers_.find(h.id);
        if (it == buffers_.end()) return;
        // Release, not Destroy(): the open frame's encoder may still reference it (WebGPU validates destroyed
        // objects at submit). The browser frees it once the last command buffer using it has completed.
        buffers_.erase(it);
        if (vb_ == h.id) vb_ = 0;
        if (ib_ == h.id) ib_ = 0;
    }
    bool bufferInfo(BufferHandle h, BufferInfo& out) const override {
        auto it = buffers_.find(h.id);
        if (it == buffers_.end()) return false;
        out.logicalBytes = it->second.size;
        out.computeStorageBindable = true;
        return true;
    }

    // ---- textures ----
    TextureHandle createTexture(const TextureDesc& d) override {
        const bool array = d.dimension == TextureDimension::Texture2DArray;
        if ((d.dimension != TextureDimension::Texture2D && !array) || d.width <= 0 || d.height <= 0 || !supports(d.format) ||
            (array && (d.arrayLayers < 1 || uint32_t(d.arrayLayers) > limits_.maxTextureArrayLayers || d.sampleCount > 1 ||
                       d.format == PixelFormat::Depth || isCompressedTextureFormat(d.format) || d.storage))) {
            error_ = "WebGPU: unsupported texture";
            return {};
        }
        const int layers = array ? d.arrayLayers : 1;
        const bool depth = d.format == PixelFormat::Depth;
        const bool compressed = isCompressedTextureFormat(d.format);
        // Generated chains as the GL backend: 8-bit colour formats (RGBA8/sRGB, R8, RG8) only.
        const bool autoMips = d.mipmaps && !compressed && !depth && !array &&
            (d.format == PixelFormat::RGBA8 || d.format == PixelFormat::RGBA8_sRGB || d.format == PixelFormat::R8 || d.format == PixelFormat::RG8);
        int mips = 1;
        if (compressed && d.levelCount > 0) mips = d.levelCount;
        else if (d.mipLevels > 0) mips = d.mipLevels;
        else if (autoMips) mips = maxTextureMipLevels(d.width, d.height);
        wgpu::TextureDescriptor td;
        td.size = {uint32_t(d.width), uint32_t(d.height), uint32_t(layers)};
        td.format = toWgpu(d.format);
        td.mipLevelCount = uint32_t(mips);
        td.sampleCount = uint32_t(std::max(1, d.sampleCount));
        td.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst | wgpu::TextureUsage::CopySrc;
        if (d.renderTarget || depth || autoMips) td.usage |= wgpu::TextureUsage::RenderAttachment;
        if (d.storage) td.usage |= wgpu::TextureUsage::StorageBinding;
        if (d.label) td.label = d.label;
        WTexture t;
        t.texture = device_.CreateTexture(&td);
        if (!t.texture) { error_ = "WebGPU: texture creation failed"; return {}; }
        if (array) {
            wgpu::TextureViewDescriptor vd;
            vd.dimension = wgpu::TextureViewDimension::e2DArray;
            t.view = t.texture.CreateView(&vd);
        } else t.view = t.texture.CreateView();
        t.format = td.format;
        t.mips = mips;
        t.layers = layers;
        t.array = array;
        t.desc = d;
        t.desc.data = nullptr; t.desc.levelData = nullptr; t.desc.levelSize = nullptr; t.desc.label = nullptr;
        if (compressed && d.levelData && d.levelSize) {
            for (int level = 0; level < mips; ++level)
                uploadCompressed(t.texture, d.format, level, std::max(1, d.width >> level), std::max(1, d.height >> level),
                                 d.levelData[level], d.levelSize[level]);
        } else if (d.data && !depth) {
            const int px = uncompressedTexturePixelBytes(d.format);
            for (int layer = 0; layer < layers; ++layer)   // array data: tightly packed layers, base level only
                uploadRegion(t.texture, 0, 0, 0, d.width, d.height,
                             static_cast<const uint8_t*>(d.data) + size_t(layer) * size_t(d.width) * d.height * px,
                             d.width * px, px, layer);
            if (autoMips) generateMips(t);
        }
        const uint32_t id = next_++;
        textures_.emplace(id, std::move(t));
        return TextureHandle{id};
    }
    void updateTexture(TextureHandle h, int x, int y, int w, int h2, const void* pixels, int rowPitchBytes) override {
        auto it = textures_.find(h.id);
        if (it == textures_.end() || !pixels || w <= 0 || h2 <= 0) return;
        const PixelFormat f = it->second.desc.format;
        if (isCompressedTextureFormat(f) || f == PixelFormat::Depth) return;
        const int px = uncompressedTexturePixelBytes(f);
        uploadRegion(it->second.texture, 0, x, y, w, h2, pixels, rowPitchBytes > 0 ? rowPitchBytes : w * px, px);
        if (it->second.mips > 1 && it->second.desc.mipmaps) generateMips(it->second);
    }
    // 2D arrays are advertised only in the desktop tier (W6f): the default web tier keeps the WebGL2 shader paths
    // (terrain virtual texturing, clipmaps) its WGSL pack was recorded with.
    bool supportsTextureDimension(TextureDimension dim) const override {
        return dim == TextureDimension::Texture2D || (dim == TextureDimension::Texture2DArray && textureSlots_ > 16);
    }
    // One mip/layer rectangle of an uncompressed colour texture (2D or 2D array).
    bool updateTextureRegion(TextureHandle h, const TextureUploadDesc& u) override {
        auto it = textures_.find(h.id);
        if (it == textures_.end() || !u.data || u.width <= 0 || u.height <= 0 || u.depth != 1 || u.z != 0) return false;
        const WTexture& t = it->second;
        const PixelFormat f = t.desc.format;
        if (isCompressedTextureFormat(f) || f == PixelFormat::Depth || u.mipLevel < 0 || u.mipLevel >= t.mips ||
            u.arrayLayer < 0 || u.arrayLayer >= t.layers || u.x < 0 || u.y < 0 ||
            u.x + u.width > std::max(1, t.desc.width >> u.mipLevel) || u.y + u.height > std::max(1, t.desc.height >> u.mipLevel))
            return false;
        const int px = uncompressedTexturePixelBytes(f);
        uploadRegion(t.texture, u.mipLevel, u.x, u.y, u.width, u.height, u.data,
                     u.rowPitchBytes > 0 ? u.rowPitchBytes : u.width * px, px, u.arrayLayer);
        return true;
    }
    void destroyTexture(TextureHandle h) override {
        auto it = textures_.find(h.id);
        if (it == textures_.end()) return;
        textures_.erase(it);   // released, not Destroy()ed: see destroyBuffer
        bindGroups_.clear();
        for (auto& t : boundTex_) if (t == h.id) t = 0;
    }
    bool textureInfo(TextureHandle h, TextureInfo& out) const override {
        auto it = textures_.find(h.id);
        if (it == textures_.end()) return false;
        out.width = it->second.desc.width;
        out.height = it->second.desc.height;
        out.format = it->second.desc.format;
        out.sampleCount = std::max(1, it->second.desc.sampleCount);
        return true;
    }

    // ---- shaders and pipelines (W2) ----
    // GLSL is never compiled in the browser: the program is looked up in the offline WGSL pack by the hash
    // of the same final Vulkan GLSL the native backend compiles (vk::translateGlsl, docs/webgpu.md).
    void setGlslPrelude(const std::string& defines) override { glslPrelude_ = defines; }
    ShaderHandle createShader(const ShaderDesc& d) override {
        if (!d.glslVertex || !d.glslFragment) { error_ = "WebGPU: shader has no GLSL source"; return {}; }
        WShader sh;
        sh.vs = glslPrelude_ + d.glslVertex;
        sh.fs = glslPrelude_ + d.glslFragment;
        sh.linear = d.linearTarget;
        // A program missing from the pack still gets a handle: its draws are skipped and the miss is recorded
        // (lastError, console, Module.aiverseWgslMisses), so one run lists every missing program and the game
        // keeps running instead of failing at the first one.
        // A program over this device's limits fails like a GL link error, so the renderer takes its fallback tier.
        const WProgram* prog = program(sh.vs, sh.fs, sh.linear);
        if (!prog->error.empty()) error_ = prog->error;
        if (!prog->error.empty() && !prog->missing) return {};
        const uint32_t id = next_++;
        shaders_.emplace(id, std::move(sh));
        return ShaderHandle{id};
    }
    void destroyShader(ShaderHandle h) override { shaders_.erase(h.id); }
    PipelineHandle createPipeline(const PipelineDesc& d) override {
        if (!shaders_.count(d.shader.id)) { error_ = "WebGPU: pipeline without a shader"; return {}; }
        WPipeline p;
        p.desc = d;
        p.label = d.label ? d.label : "";
        p.desc.label = nullptr;
        const uint32_t id = next_++;
        pipelines_.emplace(id, std::move(p));
        return PipelineHandle{id};
    }
    void destroyPipeline(PipelineHandle h) override {
        pipelines_.erase(h.id);
        if (pipe_ == h.id) { pipe_ = 0; variant_ = nullptr; }
        bindGroups_.clear();
    }
    size_t maxUniformBytes() const override { return kUniformRange; }
    int hardwareFragmentSamplerLimit() const override {
        return int(std::min(limits_.maxSampledTexturesPerShaderStage, limits_.maxSamplersPerShaderStage));
    }

    // ---- compute (docs/webgpu.md, W4) ----
    // The Vulkan compute ABI from WGSL translated offline: the final GLSL is built exactly as VkCompute.cpp
    // does, hashed, and looked up in the pack's compute records. Binding numbers stay the Vulkan ones:
    // TextureResources storage images 0..3, sampled 4..11 (18.. beyond 8), buffers 12..15, uniform block 16;
    // BufferPushConstants buffers 0..7 and the push block as a read-only storage buffer at group 3 binding 0;
    // StorageUniforms buffers 0..N-1 with the uniform block at 8. Split samplers sit at group 1, same number.
    // A program missing from the pack makes createCompute fail (recorded for record_misses.mjs); callers keep
    // the CPU reference, so a stale pack never breaks a GPU twin's result.
    // Twins that read results back synchronously need ASYNCIFY: without it (the game build) the page cannot
    // block, so supportsCompute() is false there and those twins keep their CPU reference. Resident compute
    // (results sampled on the GPU, or read with readBufferAsync / readTextureAsync and GPU fences) works in
    // every build (W6).
    bool supportsCompute() const override { return !lost_ && (emscripten_has_asyncify() || computeOptIn_); }
    bool supportsResidentCompute() const override { return !lost_; }
    // Depth render targets are stored between passes; pipelines honour depthAlwaysWrite (VSM depth atlas).
    bool supportsPersistentDepthAtlas() const override { return true; }
    // Fragment texture slot indices the renderer may use. The WebGL2 tier keeps 16; the desktop tier
    // (?webgputier=desktop, docs/webgpu.md W6f) takes up to 32 when the adapter binds that many per stage.
    // ?webgpuslots=N forces N (tests on adapters with lower limits: a pipeline over the real limit fails).
    int maxFragmentTextureSlots() const override { return textureSlots_; }
    bool supportsStorageUniformCompute(uint32_t slots) const override {
        return supportsResidentCompute() && slots >= 9 && slots - 1 <= limits_.maxStorageBuffersPerShaderStage;
    }
    bool supportsBufferPushConstantCompute(uint32_t buffers) const override {
        return supportsResidentCompute() && buffers + 1 <= limits_.maxStorageBuffersPerShaderStage;
    }
    bool supportsStorageTexture(PixelFormat f, TextureDimension dim) const override {
        return dim == TextureDimension::Texture2D &&
               (f == PixelFormat::RGBA8 || f == PixelFormat::RGBA16F || f == PixelFormat::RGBA32F ||
                f == PixelFormat::R32F || f == PixelFormat::RG32F);   // core WebGPU storage formats (Hi-Z pyramid)
    }
    ComputeHandle createCompute(const ComputeDesc& d) override {
        if (!d.glsl) { error_ = "WebGPU: compute needs the Vulkan GLSL body"; return {}; }
        if (d.vulkanLayout == VulkanComputeLayout::TextureResourcesRayQuery || d.textureTableCapacity) {
            error_ = "WebGPU: no ray queries or bindless texture tables";
            return {};
        }
        WCompute c;
        c.layout = d.vulkanLayout;
        c.localX = std::max(1u, d.localSizeX);
        c.localY = std::max(1u, d.localSizeY);
        std::string source = d.glsl;
        if (c.layout == VulkanComputeLayout::TextureResources) {
            // compileComputeBody (VkShaderCompiler.cpp): same prefix, same default local size.
            std::string s = "#version 450\n#define AIVERSE_VULKAN 1\n";
            if (source.find("local_size_x") == std::string::npos)
                s += "layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;\n";
            source = s + source;
        }
        const uint64_t key = vk::glslTextHash(source);
        const std::string* wgsl = pack_.compute(key);
        if (!wgsl) {
            char hex[17];
            std::snprintf(hex, sizeof hex, "%016llx", (unsigned long long)key);
            error_ = std::string("WebGPU: WGSL pack has no compute program ") + hex + (d.label ? std::string(" (") + d.label + ")" : "");
            std::fprintf(stderr, "[gfx] %s\n", error_.c_str());
            EM_ASM({
                Module.aiverseWgslMisses = Module.aiverseWgslMisses || [];
                var miss = ({ c: UTF8ToString($0), cs: UTF8ToString($1) });
                Module.aiverseWgslMisses.push(miss);
                if (typeof globalThis.aiverseRecordWgslMiss === 'function') globalThis.aiverseRecordWgslMiss(miss);
            }, hex, source.c_str());
            return {};
        }
        c.bindings = webgpu::parseWgslBindings(*wgsl);
        for (const WgslBinding& b : c.bindings) {
            const bool sampled = b.kind == WgslBinding::Kind::Texture || b.kind == WgslBinding::Kind::DepthTexture;
            const bool storage = b.kind == WgslBinding::Kind::Storage || b.kind == WgslBinding::Kind::ReadOnlyStorage;
            c.sampled += sampled; c.storage += storage; c.images += b.kind == WgslBinding::Kind::StorageTexture;
        }
        if (c.sampled > limits_.maxSampledTexturesPerShaderStage || c.storage > limits_.maxStorageBuffersPerShaderStage ||
            c.images > limits_.maxStorageTexturesPerShaderStage) {
            error_ = "WebGPU: compute program over this device's per-stage binding limits";
            return {};
        }
        c.module = module(*wgsl, d.label ? d.label : "aiverse compute");
        if (!c.module) { error_ = "WebGPU: compute module creation failed"; return {}; }
        const uint32_t id = next_++;
        computes_.emplace(id, std::move(c));
        return ComputeHandle{id};
    }
    void destroyCompute(ComputeHandle h) override {
        computes_.erase(h.id);
        if (activeCompute_ == h.id) activeCompute_ = 0;
    }
    bool beginCompute(ComputeHandle h) override {
        if (!encoder_ || pass_ || activeCompute_ || !computes_.count(h.id)) {
            error_ = "WebGPU: compute must begin within a frame, outside render passes";
            return false;
        }
        activeCompute_ = h.id;
        computeValid_ = true;
        cBuffers_.fill(0); cTextures_.fill(0); cImages_.fill(0);
        cUniforms_.clear();
        lastDispatchOk_ = false;
        return true;
    }
    void setComputeBuffer(int slot, BufferHandle b) override {
        if (!activeCompute_ || slot < 0 || slot >= int(cBuffers_.size()) || !buffers_.count(b.id)) { computeValid_ = false; return; }
        cBuffers_[size_t(slot)] = b.id;
    }
    bool supportsComputeGeometryRead() const override { return supportsResidentCompute(); }
    bool computeGeometryReadable(BufferHandle h) const override { return buffers_.count(h.id) != 0; }
    bool computeVertexStreamReadable(BufferHandle h) const override {
        auto it = buffers_.find(h.id);
        return it != buffers_.end() && it->second.type == BufferType::Storage;
    }
    bool computeIndexStreamReadable(BufferHandle h) const override {
        auto it = buffers_.find(h.id);
        return it != buffers_.end() && (it->second.type == BufferType::Index || it->second.type == BufferType::Storage);
    }
    bool bindComputeGeometryRead(int slot, BufferHandle h) override {
        setComputeBuffer(slot, h);
        return computeValid_;
    }
    void setComputeTexture(int slot, TextureHandle t) override {
        if (!activeCompute_ || slot < 0 || slot >= int(cTextures_.size()) || !textures_.count(t.id)) { computeValid_ = false; return; }
        cTextures_[size_t(slot)] = t.id;
    }
    bool bindComputeStorageTexture(int slot, TextureHandle t) override {
        auto it = textures_.find(t.id);
        if (!activeCompute_ || slot < 0 || slot >= int(cImages_.size()) || it == textures_.end() || !it->second.desc.storage) {
            computeValid_ = false;
            return false;
        }
        cImages_[size_t(slot)] = t.id;
        return true;
    }
    void setComputeUniforms(const void* data, size_t size) override {
        if (!activeCompute_ || (size && !data) || size > kUniformRange) { computeValid_ = false; return; }
        const auto* p = static_cast<const uint8_t*>(data);
        cUniforms_.assign(p, p + size);
    }
    void dispatch(uint32_t x, uint32_t y) override { (void)dispatchChecked(x, y); }
    bool dispatchChecked(uint32_t x, uint32_t y) override {
        lastDispatchOk_ = false;
        auto it = computes_.find(activeCompute_);
        if (it == computes_.end() || !computeValid_ || !encoder_ || pass_ || !x || !y || lost_) return false;
        WCompute& c = it->second;
        const uint32_t gx = (x + c.localX - 1) / c.localX, gy = (y + c.localY - 1) / c.localY;
        if (gx > limits_.maxComputeWorkgroupsPerDimension || gy > limits_.maxComputeWorkgroupsPerDimension) {
            error_ = "WebGPU: compute dispatch exceeds the workgroup count limit";
            return false;
        }
        // Uniform block / push block bytes go into the frame's uniform ring (flushed before submit).
        UniformRef u;
        if (!cUniforms_.empty()) {
            UniformChunk& ch = chunkFor(cUniforms_.size());
            std::memcpy(ch.staging.data() + ch.used, cUniforms_.data(), cUniforms_.size());
            u = {&ch - chunks_.data(), uint32_t(ch.used)};
            ch.used = (ch.used + cUniforms_.size() + 255) & ~size_t(255);
        }
        WComputeVariant* v = computeVariant(c);
        if (!v) return false;
        std::array<std::vector<wgpu::BindGroupEntry>, 4> entries;
        for (const WgslBinding& b : c.bindings) {
            wgpu::BindGroupEntry e;
            e.binding = b.binding;
            switch (b.kind) {
            case WgslBinding::Kind::Uniform:
            case WgslBinding::Kind::Storage:
            case WgslBinding::Kind::ReadOnlyStorage: {
                const bool block = b.kind == WgslBinding::Kind::Uniform || (b.group == 3 && b.binding == 0);
                if (block) {
                    if (u.chunk < 0) { error_ = "WebGPU: compute uniform bytes missing"; return false; }
                    e.buffer = chunks_[size_t(u.chunk)].buffer;
                    e.offset = u.offset;
                    e.size = kUniformRange;   // the ring keeps kUniformRange of slack past every offset
                } else {
                    const int slot = computeBufferSlot(c, b.binding);
                    auto bi = slot >= 0 ? buffers_.find(cBuffers_[size_t(slot)]) : buffers_.end();
                    if (bi == buffers_.end()) { error_ = "WebGPU: compute storage buffer not bound"; return false; }
                    e.buffer = bi->second.buffer;
                    e.size = bi->second.size;
                }
                break;
            }
            case WgslBinding::Kind::Texture:
            case WgslBinding::Kind::DepthTexture: {
                const WTexture* t = computeTexture(c, b.binding);
                e.textureView = t ? viewFor(*t, b) : wgpu::TextureView();
                if (!e.textureView) e.textureView = dummy(b);
                break;
            }
            case WgslBinding::Kind::StorageTexture: {
                const int slot = int(b.binding);
                auto ti = slot >= 0 && slot < 4 ? textures_.find(cImages_[size_t(slot)]) : textures_.end();
                if (ti == textures_.end()) {
                    // Vulkan leaves an unbound storage image descriptor alone; WebGPU needs every entry, so a
                    // private 1x1 image of the declared format takes the writes.
                    e.textureView = dummyStorage(storageFormat(b.storageFormat));
                    if (!e.textureView) { error_ = "WebGPU: compute storage image not bound"; return false; }
                    break;
                }
                wgpu::TextureViewDescriptor vd;
                vd.dimension = wgpu::TextureViewDimension::e2D;
                vd.baseMipLevel = 0; vd.mipLevelCount = 1;
                e.textureView = ti->second.texture.CreateView(&vd);
                break;
            }
            case WgslBinding::Kind::Sampler:
            case WgslBinding::Kind::ComparisonSampler: {
                const bool cmp = b.kind == WgslBinding::Kind::ComparisonSampler;
                const WTexture* t = computeTexture(c, b.binding);
                const bool unf = t && unfilterable(*t);
                e.sampler = t ? sampler(t->desc.filter, t->desc.repeat, t->mips > 1, cmp, unf && !cmp)
                              : sampler(Filter::Nearest, false, false, cmp, true);
                break;
            }
            }
            if (b.group < 4) entries[b.group].push_back(e);
        }
        wgpu::ComputePassDescriptor cpd;
        cpd.timestampWrites = timelineSlot();
        wgpu::ComputePassEncoder cp = encoder_.BeginComputePass(&cpd);
        cp.SetPipeline(v->pipeline);
        for (uint32_t g = 0; g < v->groups; ++g) {
            wgpu::BindGroupDescriptor bd;
            bd.layout = v->layouts[g];
            bd.entryCount = entries[g].size();
            bd.entries = entries[g].data();
            cp.SetBindGroup(g, device_.CreateBindGroup(&bd));
        }
        cp.DispatchWorkgroups(gx, gy, 1);
        cp.End();
        lastDispatchOk_ = true;
        return true;
    }
    void endCompute() override { activeCompute_ = 0; }
    bool computeDispatchSucceeded() const override { return lastDispatchOk_; }
    bool supportsStorageBufferCopy() const override { return true; }
    bool copyStorageBufferChecked(BufferHandle from, BufferHandle to, size_t bytes, size_t srcOffset, size_t dstOffset) override {
        auto a = buffers_.find(from.id), b = buffers_.find(to.id);
        if (a == buffers_.end() || b == buffers_.end() || !bytes || (bytes & 3) || (srcOffset & 3) || (dstOffset & 3) ||
            srcOffset + bytes > a->second.size || dstOffset + bytes > b->second.size || pass_)
            return false;
        withEncoder([&](wgpu::CommandEncoder& e) { e.CopyBufferToBuffer(a->second.buffer, srcOffset, b->second.buffer, dstOffset, bytes); });
        return true;
    }
    bool updateStorageBufferChecked(BufferHandle h, const void* data, size_t size, size_t offset) override {
        auto it = buffers_.find(h.id);
        if (it == buffers_.end() || !data || !size || offset + size > it->second.size) return false;
        write(it->second.buffer, offset, data, size);
        return true;
    }
    // Blocking readback for tools and tests built with -sASYNCIFY (the browser main thread cannot block
    // otherwise): the map callback is awaited by yielding to the browser.
    bool readBuffer(BufferHandle h, void* out, size_t size) override {
        if (!emscripten_has_asyncify() || !out || !size) return false;
        bool done = false, ok = false;
        if (!readBufferRangeAsync(h, 0, size, [&](std::vector<uint8_t> data) {
                ok = data.size() >= size;
                if (ok) std::memcpy(out, data.data(), size);
                done = true;
            })) return false;
        // Generous limit: software adapters compile big compute pipelines on first use for minutes.
        for (const double end = emscripten_get_now() + kBlockingWaitMs; !done && !lost_ && emscripten_get_now() < end;) {
            emscripten_sleep(1);
            deliverReadbacks();
        }
        return ok;
    }
    bool waitForSubmittedGpuWork() override {
        if (!emscripten_has_asyncify()) return false;
        bool done = false;
        queue_.OnSubmittedWorkDone(wgpu::CallbackMode::AllowSpontaneous, [&](wgpu::QueueWorkDoneStatus, wgpu::StringView) { done = true; });
        for (const double end = emscripten_get_now() + kBlockingWaitMs; !done && !lost_ && emscripten_get_now() < end;) emscripten_sleep(1);
        if (!done || lost_) std::fprintf(stderr, "[gfx] WebGPU: waiting for submitted work failed (%s)\n", lost_ ? "device lost" : "timeout");
        return done && !lost_;
    }
private:
    struct WComputeVariant { uint64_t key = 0; wgpu::ComputePipeline pipeline; std::array<wgpu::BindGroupLayout, 4> layouts; uint32_t groups = 0; };
    struct WCompute {
        VulkanComputeLayout layout = VulkanComputeLayout::TextureResources;
        uint32_t localX = 64, localY = 1, sampled = 0, storage = 0, images = 0;
        wgpu::ShaderModule module;
        std::vector<WgslBinding> bindings;
        std::vector<WComputeVariant> variants;
    };
    // Buffer slot of a storage binding number (see the ABI comment above), -1 when it is not a buffer slot.
    static int computeBufferSlot(const WCompute& c, uint32_t binding) {
        if (c.layout == VulkanComputeLayout::TextureResources) return binding >= 12 && binding < 16 ? int(binding - 12) : -1;
        if (c.layout == VulkanComputeLayout::StorageUniforms && binding == 8) return -1;
        return binding < 16 ? int(binding) : -1;
    }
    const WTexture* computeTexture(const WCompute& c, uint32_t binding) {
        if (c.layout != VulkanComputeLayout::TextureResources) return nullptr;
        const int slot = binding >= 4 && binding < 12 ? int(binding - 4) : binding >= 18 && binding < 22 ? int(binding - 10) : -1;
        if (slot < 0 || !cTextures_[size_t(slot)]) return nullptr;
        return texture(TextureHandle{cTextures_[size_t(slot)]});
    }
    static wgpu::TextureFormat storageFormat(const std::string& f) {
        if (f == "rgba8unorm") return wgpu::TextureFormat::RGBA8Unorm;
        if (f == "rgba16float") return wgpu::TextureFormat::RGBA16Float;
        if (f == "rgba32float") return wgpu::TextureFormat::RGBA32Float;
        if (f == "r32float") return wgpu::TextureFormat::R32Float;
        if (f == "r32uint") return wgpu::TextureFormat::R32Uint;
        if (f == "r32sint") return wgpu::TextureFormat::R32Sint;
        if (f == "rgba32uint") return wgpu::TextureFormat::RGBA32Uint;
        if (f == "rg32float") return wgpu::TextureFormat::RG32Float;
        return wgpu::TextureFormat::Undefined;
    }
    // Layouts depend on which bound textures are unfilterable (32-bit float without float32-filterable,
    // depth read as float): one pipeline per mask, built on first use.
    WComputeVariant* computeVariant(WCompute& c) {
        uint64_t key = 0;
        for (const WgslBinding& b : c.bindings)
            if (b.kind == WgslBinding::Kind::Texture)
                if (const WTexture* t = computeTexture(c, b.binding); t && unfilterable(*t)) key |= 1ull << b.binding;
        for (auto& v : c.variants) if (v.key == key) return &v;
        std::array<std::vector<wgpu::BindGroupLayoutEntry>, 4> le;
        WComputeVariant v;
        v.key = key;
        for (const WgslBinding& b : c.bindings) {
            if (b.group >= 4) { error_ = "WebGPU: compute bind group above 3"; return nullptr; }
            wgpu::BindGroupLayoutEntry e;
            e.binding = b.binding;
            e.visibility = wgpu::ShaderStage::Compute;
            const bool unf = b.binding < 64 && (key >> b.binding & 1u);
            switch (b.kind) {
            case WgslBinding::Kind::Uniform: e.buffer.type = wgpu::BufferBindingType::Uniform; break;
            case WgslBinding::Kind::Storage: e.buffer.type = wgpu::BufferBindingType::Storage; break;
            case WgslBinding::Kind::ReadOnlyStorage: e.buffer.type = wgpu::BufferBindingType::ReadOnlyStorage; break;
            case WgslBinding::Kind::Texture:
                e.texture.sampleType = b.sample == WgslBinding::Sample::Sint ? wgpu::TextureSampleType::Sint :
                                       b.sample == WgslBinding::Sample::Uint ? wgpu::TextureSampleType::Uint :
                                       unf || b.multisampled ? wgpu::TextureSampleType::UnfilterableFloat : wgpu::TextureSampleType::Float;
                e.texture.viewDimension = viewDim(b.dim);
                e.texture.multisampled = b.multisampled;
                break;
            case WgslBinding::Kind::DepthTexture:
                e.texture.sampleType = wgpu::TextureSampleType::Depth;
                e.texture.viewDimension = viewDim(b.dim);
                break;
            case WgslBinding::Kind::StorageTexture:
                e.storageTexture.access = b.access == "read" ? wgpu::StorageTextureAccess::ReadOnly :
                                          b.access == "read_write" ? wgpu::StorageTextureAccess::ReadWrite : wgpu::StorageTextureAccess::WriteOnly;
                e.storageTexture.format = storageFormat(b.storageFormat);
                e.storageTexture.viewDimension = viewDim(b.dim);
                break;
            case WgslBinding::Kind::Sampler: {
                // The sampler's texture shares its binding number in group 0.
                const bool texUnf = b.binding < 64 && (key >> b.binding & 1u);
                e.sampler.type = texUnf ? wgpu::SamplerBindingType::NonFiltering : wgpu::SamplerBindingType::Filtering;
                break;
            }
            case WgslBinding::Kind::ComparisonSampler: e.sampler.type = wgpu::SamplerBindingType::Comparison; break;
            }
            le[b.group].push_back(e);
            v.groups = std::max(v.groups, b.group + 1);
        }
        for (uint32_t g = 0; g < v.groups; ++g) {
            wgpu::BindGroupLayoutDescriptor ld;
            ld.entryCount = le[g].size();
            ld.entries = le[g].data();
            v.layouts[g] = device_.CreateBindGroupLayout(&ld);
        }
        wgpu::PipelineLayoutDescriptor pl;
        pl.bindGroupLayoutCount = v.groups;
        pl.bindGroupLayouts = v.layouts.data();
        wgpu::ComputePipelineDescriptor cd;
        cd.layout = device_.CreatePipelineLayout(&pl);
        cd.compute.module = c.module;
        cd.compute.entryPoint = "main";
        v.pipeline = device_.CreateComputePipeline(&cd);
        if (!v.pipeline) { error_ = "WebGPU: compute pipeline creation failed"; return nullptr; }
        c.variants.push_back(std::move(v));
        return &c.variants.back();
    }
    wgpu::TextureView dummyStorage(wgpu::TextureFormat f) {
        if (f == wgpu::TextureFormat::Undefined) return {};
        auto it = dummyStorage_.find(uint32_t(f));
        if (it != dummyStorage_.end()) return it->second.CreateView();
        wgpu::TextureDescriptor td;
        td.size = {1, 1, 1};
        td.format = f;
        td.usage = wgpu::TextureUsage::StorageBinding;
        td.label = "aiverse dummy storage image";
        wgpu::Texture t = device_.CreateTexture(&td);
        if (!t) return {};
        dummyStorage_.emplace(uint32_t(f), t);
        return t.CreateView();
    }
    std::unordered_map<uint32_t, wgpu::Texture> dummyStorage_;
    std::unordered_map<uint32_t, WCompute> computes_;
    uint32_t activeCompute_ = 0;
    bool computeValid_ = false, lastDispatchOk_ = false;
    std::array<uint32_t, 16> cBuffers_{};
    std::array<uint32_t, 12> cTextures_{};
    std::array<uint32_t, 4> cImages_{};
    std::vector<uint8_t> cUniforms_;
public:
    // ---- frame ----
    void beginFrame(int w, int h) override {
        deliverReadbacks();
        fbW_ = w; fbH_ = h;
        nextChunk_ = 0;
        for (auto& c : chunks_) c.used = 0;
        if (lost_ || w <= 0 || h <= 0) return;
        if (w != configuredW_ || h != configuredH_ || (!blitPresent_ && bool(pendingCapture_) != surfaceCopy_)) configure(w, h);
        encoder_ = device_.CreateCommandEncoder();
        ++frameSerial_;
        frameTried_ = false; frameTex_ = nullptr; frameView_ = nullptr;
        if (statsOn_) {
            for (const GpuPassFrame& f : takeGpuPassTimeline()) {
                ++st_.gpuFrames; st_.gpuMs += f.frameMs;
                for (const GpuPassTime& t : f.passes) {
                    const std::string l = t.label;
                    st_.gpu[l == "screen" ? 0 : l == "target" ? 1 : l == "depth" ? 2 : l == "blit" ? 3 : 4] += t.ms;
                }
            }
        }
        if (statsOn_ && ++st_.frames == 120) {
            if (st_.gpuFrames) {
                const double g = double(st_.gpuFrames);
                std::printf("[gfx] WebGPU GPU ms/frame: %.2f (screen %.2f target %.2f depth %.2f blit %.2f other %.2f; %d frames)\n",
                            st_.gpuMs / g, st_.gpu[0] / g, st_.gpu[1] / g, st_.gpu[2] / g, st_.gpu[3] / g, st_.gpu[4] / g, int(st_.gpuFrames));
            }
            const double f = 120.0;
            std::printf("[gfx] WebGPU stats/frame: passes %.1f (screen %.1f) colorLoad %.1f depthLoad %.1f depthStore %.1f screenDepthLoad %.2f "
                        "draws %.0f pipelines %.0f vb %.0f ib %.0f groups %.0f newGroups %.1f Mpx %.2f\n",
                        st_.passes / f, st_.screenPasses / f, st_.colorLoads / f, st_.depthLoads / f, st_.depthStores / f, st_.screenDepthLoads / f,
                        st_.draws / f, st_.pipelines / f, st_.vbs / f, st_.ibs / f, st_.groups / f, st_.groupsNew / f, st_.pixels / f / 1e6);
            st_ = {};
        }
    }
    bool supportsRenderTargetPasses() const override { return true; }
    void beginPass(const PassDesc& d) override {
        if (!encoder_ || pass_) return;
        resetPassState();
        wgpu::TextureView colorView, depthView;
        int w = 0, h = 0;
        if (d.colorTarget.valid() || d.depthTarget.valid()) {
            WTexture* c = texture(d.colorTarget);
            WTexture* z = texture(d.depthTarget);
            if (c && z && (c->desc.width != z->desc.width || c->desc.height != z->desc.height)) z = nullptr;
            if (c && !isDepthFormat(c->format)) { colorView = c->view; passColors_[0] = c->format; passColorCount_ = 1;
                                                  w = c->desc.width; h = c->desc.height; hdrPass_ = c->desc.format == PixelFormat::RGBA16F; }
            if (z && isDepthFormat(z->format)) { depthView = z->view; passDepth_ = z->format; if (!w) { w = z->desc.width; h = z->desc.height; } }
            if (!colorView && !depthView) { passSkipped_ = true; return; }
        } else {
            if (blitPresent_) { colorView = backView_; passColors_[0] = wgpu::TextureFormat::RGBA8Unorm; }
            else if (acquireFrame()) { colorView = frameView_; passColors_[0] = surfaceFormat_; }
            else { passSkipped_ = true; return; }
            depthView = depthView_;
            passColorCount_ = 1;
            passDepth_ = kScreenDepth;
            w = configuredW_; h = configuredH_;
        }
        const bool screen = !(d.colorTarget.valid() || d.depthTarget.valid());
        wgpu::RenderPassColorAttachment color;
        color.view = colorView;
        color.loadOp = d.clearColorEnabled ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load;
        color.storeOp = wgpu::StoreOp::Store;
        color.clearValue = {d.clearColor[0], d.clearColor[1], d.clearColor[2], d.clearColor[3]};
        wgpu::RenderPassDepthStencilAttachment depth;
        depth.view = depthView;
        depth.depthLoadOp = d.clearDepthEnabled ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load;
        // Screen depth is never sampled or copied: it is written back to memory only once some screen pass
        // has loaded it (a tiled GPU then skips a screen-sized depth write per pass). The first such pass
        // switches the device to storing for good (that one frame may see a cleared depth).
        if (screen && !d.clearDepthEnabled && !keepScreenDepth_) {
            keepScreenDepth_ = true;
            std::fprintf(stderr, "[gfx] WebGPU: a screen pass loads depth; screen depth is stored from now on\n");
        }
        depth.depthStoreOp = screen && !keepScreenDepth_ ? wgpu::StoreOp::Discard : wgpu::StoreOp::Store;
        depth.depthClearValue = d.clearDepth;
        if (statsOn_) timelineLabel_ = screen ? "screen" : colorView ? "target" : "depth";
        wgpu::RenderPassDescriptor rp;
        rp.colorAttachmentCount = colorView ? 1 : 0;
        rp.colorAttachments = colorView ? &color : nullptr;
        rp.depthStencilAttachment = depthView ? &depth : nullptr;
        rp.timestampWrites = timelineSlot();
        pass_ = encoder_.BeginRenderPass(&rp);
        passW_ = w; passH_ = h;
        if (statsOn_) {
            ++st_.passes; st_.screenPasses += screen;
            st_.colorLoads += colorView && color.loadOp == wgpu::LoadOp::Load;
            st_.depthLoads += depthView && depth.depthLoadOp == wgpu::LoadOp::Load;
            st_.screenDepthLoads += !(d.colorTarget.valid() || d.depthTarget.valid()) && depth.depthLoadOp == wgpu::LoadOp::Load;
            st_.depthStores += depthView && depth.depthStoreOp == wgpu::StoreOp::Store; st_.pixels += uint64_t(w) * uint64_t(h);
        }
        setViewport({0, 0, w, h});
        setScissor({});
    }
    bool beginRenderTargets(const RenderTargetPassDesc& desc) override {
        if (!encoder_ || pass_ || !validateRenderTargetPassDesc(desc)) { error_ = "WebGPU: invalid or nested render-target pass"; return false; }
        resetPassState();
        std::array<wgpu::RenderPassColorAttachment, kMaxRenderTargetColors> colors{};
        std::array<wgpu::TextureView, kMaxRenderTargetColors * 2> views{};
        int w = 0, h = 0, samples = 0;
        bool allHdr = desc.colorCount > 0;
        auto view = [&](WTexture& t, int mip, int layer) {
            wgpu::TextureViewDescriptor vd;
            vd.dimension = wgpu::TextureViewDimension::e2D;
            vd.baseMipLevel = uint32_t(mip); vd.mipLevelCount = 1;
            vd.baseArrayLayer = uint32_t(layer); vd.arrayLayerCount = 1;
            return t.texture.CreateView(&vd);
        };
        auto extent = [&](const WTexture& t, int mip) {
            const int tw = std::max(1, t.desc.width >> mip), th = std::max(1, t.desc.height >> mip);
            const int ts = std::max(1, t.desc.sampleCount);
            if (!w) { w = tw; h = th; samples = ts; return true; }
            return tw == w && th == h && ts == samples;
        };
        for (int i = 0; i < desc.colorCount; ++i) {
            const auto& a = desc.colors[size_t(i)];
            WTexture* t = texture(a.texture);
            if (!t || isDepthFormat(t->format) || a.mipLevel >= t->mips || !extent(*t, a.mipLevel)) {
                error_ = "WebGPU: bad colour attachment"; return false;
            }
            views[size_t(i)] = view(*t, a.mipLevel, a.arrayLayer);
            colors[size_t(i)].view = views[size_t(i)];
            colors[size_t(i)].loadOp = a.clear ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load;
            colors[size_t(i)].storeOp = wgpu::StoreOp::Store;
            colors[size_t(i)].clearValue = {a.clearColor[0], a.clearColor[1], a.clearColor[2], a.clearColor[3]};
            if (WTexture* r = texture(a.resolveTexture)) {
                views[size_t(kMaxRenderTargetColors + i)] = view(*r, a.resolveMipLevel, a.resolveArrayLayer);
                colors[size_t(i)].resolveTarget = views[size_t(kMaxRenderTargetColors + i)];
                colors[size_t(i)].storeOp = wgpu::StoreOp::Discard;
            }
            passColors_[size_t(i)] = t->format;
            allHdr = allHdr && t->desc.format == PixelFormat::RGBA16F;
        }
        passColorCount_ = desc.colorCount;
        wgpu::RenderPassDepthStencilAttachment depth;
        wgpu::TextureView depthView;
        if (desc.depth.texture.valid()) {
            WTexture* t = texture(desc.depth.texture);
            if (!t || !isDepthFormat(t->format) || !extent(*t, desc.depth.mipLevel)) { error_ = "WebGPU: bad depth attachment"; return false; }
            depthView = view(*t, desc.depth.mipLevel, desc.depth.arrayLayer);
            depth.view = depthView;
            depth.depthLoadOp = desc.depth.clear ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load;
            depth.depthStoreOp = wgpu::StoreOp::Store;
            depth.depthClearValue = desc.clearDepth;
            passDepth_ = t->format;
        }
        wgpu::RenderPassDescriptor rp;
        rp.colorAttachmentCount = size_t(desc.colorCount);
        rp.colorAttachments = desc.colorCount ? colors.data() : nullptr;
        rp.depthStencilAttachment = depthView ? &depth : nullptr;
        if (statsOn_) timelineLabel_ = desc.colorCount ? "target" : "depth";
        rp.timestampWrites = timelineSlot();
        pass_ = encoder_.BeginRenderPass(&rp);
        passSamples_ = std::max(1, samples);
        hdrPass_ = allHdr;
        passW_ = w; passH_ = h;
        if (statsOn_) {
            ++st_.passes;
            for (int i = 0; i < desc.colorCount; ++i) st_.colorLoads += colors[size_t(i)].loadOp == wgpu::LoadOp::Load;
            st_.depthLoads += depthView && depth.depthLoadOp == wgpu::LoadOp::Load;
            st_.depthStores += bool(depthView); st_.pixels += uint64_t(w) * uint64_t(h);
        }
        setViewport({0, 0, w, h});
        setScissor({});
        return true;
    }
    void endPass() override {
        passSkipped_ = false;
        if (!pass_) return;
        pass_.End();
        pass_ = nullptr;
    }
    void endFrame() override {
        if (pass_) endPass();
        if (!encoder_) return;
        flushUniforms();
        // Present. Direct (default): screen passes already drew into the canvas texture, the browser presents
        // it after this frame. ?webgpublit=1: the back buffer (GL row order) is drawn flipped onto the canvas.
        if (blitPresent_ && acquireFrame()) {
            wgpu::RenderPassColorAttachment color;
            color.view = frameView_;
            color.loadOp = wgpu::LoadOp::Clear;
            color.storeOp = wgpu::StoreOp::Store;
            wgpu::RenderPassDescriptor rp;
            rp.colorAttachmentCount = 1;
            rp.colorAttachments = &color;
            if (statsOn_) timelineLabel_ = "blit";
            rp.timestampWrites = timelineSlot();
            wgpu::RenderPassEncoder blit = encoder_.BeginRenderPass(&rp);
            blit.SetPipeline(blitPipeline_);
            blit.SetBindGroup(0, blitGroup_);
            blit.Draw(3);
            blit.End();
        }
        wgpu::Buffer readback;
        uint32_t rowBytes = 0;
        CaptureFn capture;
        const int cw = configuredW_, ch = configuredH_;
        const wgpu::Texture& shown = blitPresent_ ? back_ : (surfaceCopy_ ? frameTex_ : wgpu::Texture());
        const bool bgra = !blitPresent_ && surfaceFormat_ == wgpu::TextureFormat::BGRA8Unorm;
        if (pendingCapture_ && shown && cw > 0 && ch > 0) {
            capture = std::move(pendingCapture_);
            pendingCapture_ = nullptr;
            rowBytes = (uint32_t(cw) * 4 + 255) & ~255u;
            readback = copyToReadback(shown, uint32_t(cw), uint32_t(ch), rowBytes);
        }
        resolveTimeline();
        wgpu::CommandBuffer cmd = encoder_.Finish();
        queue_.Submit(1, &cmd);
        encoder_ = nullptr;
        completed_ = frameSerial_;
        // GPU fence of this frame: the queue completes in order, so the greatest finished token is contiguous.
        // One-off submits outside a frame (withEncoder) precede the next frame's submit and are covered by it.
        queue_.OnSubmittedWorkDone(wgpu::CallbackMode::AllowSpontaneous,
            [done = gpuDone_, token = frameSerial_](wgpu::QueueWorkDoneStatus status, wgpu::StringView) {
                if (status == wgpu::QueueWorkDoneStatus::Success) *done = std::max(*done, token);
            });
        startMaps();
        frameTex_ = nullptr; frameView_ = nullptr;
        if (readback) mapCapture(readback, rowBytes, cw, ch, true, std::move(capture), bgra);
    }
    // Screen readback of the next frame (screenshots, MARKUP, smoke tests): the back buffer is copied
    // after the frame and mapped asynchronously; the callback gets top-down RGBA8.
    void captureNextFrame(CaptureFn fn) override { pendingCapture_ = std::move(fn); }
    uint64_t frameSerial() const override { return frameSerial_; }
    // completedFrameSerial is the submitted serial: WebGPU orders writeBuffer after earlier submits, so a ring
    // range retired at a submitted frame is safe to rewrite. gpuCompletedFence is real GPU completion
    // (OnSubmittedWorkDone), for resources whose GPU readers must have finished.
    uint64_t completedFrameSerial() const override { return completed_; }
    uint64_t gpuSubmissionFence() const override { return encoder_ && !lost_ ? frameSerial_ : 0; }
    uint64_t gpuCompletedFence() const override { return *gpuDone_; }
    bool gpuHealthy() const override { return !lost_; }

    // Rects come in top-left window coordinates (as on GL). Targets are stored in GL row order (vertex stage
    // negates clip y), so a WebGPU row equals a GL row counted from the bottom: flip y exactly like GfxGL's
    // glViewport / glScissor (passH - (y + h)).
    void setViewport(const Rect& r) override {
        if (pass_ && r.w > 0 && r.h > 0)
            pass_.SetViewport(float(r.x), float(passH_ - (r.y + r.h)), float(r.w), float(r.h), 0.f, 1.f);
    }
    void setScissor(const Rect& r) override {
        if (!pass_) return;
        const int w = std::max(passW_, 1), h = std::max(passH_, 1);
        if (r.w <= 0 || r.h <= 0) { pass_.SetScissorRect(0, 0, uint32_t(w), uint32_t(h)); return; }
        const int gy = h - (r.y + r.h);
        const int x0 = std::clamp(r.x, 0, w), y0 = std::clamp(gy, 0, h);
        const int x1 = std::clamp(r.x + r.w, x0, w), y1 = std::clamp(gy + r.h, y0, h);
        pass_.SetScissorRect(uint32_t(x0), uint32_t(y0), uint32_t(x1 - x0), uint32_t(y1 - y0));
    }

    // ---- readbacks ----
    // Copies are recorded in the frame's encoder (outside passes) or a one-off submit; buffers are mapped
    // after their submit and results are delivered at a later beginFrame, as the Device contract says.
    bool readBufferAsync(BufferHandle b, size_t size, BufferReadFn fn) override { return readBufferRangeAsync(b, 0, size, std::move(fn)); }
    bool readBufferRangeAsync(BufferHandle h, size_t offset, size_t size, BufferReadFn fn) override {
        auto it = buffers_.find(h.id);
        if (it == buffers_.end() || pass_ || !size || (offset & 3) || offset + size > it->second.size) return false;
        const size_t padded = (size + 3) & ~size_t(3);
        wgpu::BufferDescriptor bd;
        bd.size = padded;
        bd.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
        wgpu::Buffer staging = device_.CreateBuffer(&bd);
        withEncoder([&](wgpu::CommandEncoder& e) { e.CopyBufferToBuffer(it->second.buffer, offset, staging, 0, padded); });
        queueMap(staging, [size, fn = std::move(fn)](const uint8_t* data) {
            fn(data ? std::vector<uint8_t>(data, data + size) : std::vector<uint8_t>());
        });
        return true;
    }
    // One 2D mip of an uncompressed color texture (storage results of resident compute, e.g. the GI atlas).
    bool readTextureAsync(TextureHandle h, TextureReadbackDesc request, TextureReadFn fn) override {
        WTexture* t = texture(h);
        if (!t || !fn || lost_ || t->desc.sampleCount > 1 || isDepthFormat(t->format) ||
            isCompressedTextureFormat(t->desc.format) || request.arrayLayer != 0 ||
            request.mipLevel < 0 || request.mipLevel >= t->mips)
            return false;
        const int px = uncompressedTexturePixelBytes(t->desc.format);
        const int w = std::max(1, t->desc.width >> request.mipLevel), ht = std::max(1, t->desc.height >> request.mipLevel);
        if (px <= 0) return false;
        const PixelFormat format = t->desc.format;
        return readTexture(*t, request.mipLevel, 0, 0, 0, w, ht, px, [w, ht, format, fn = std::move(fn)](std::vector<uint8_t> data) {
            TextureReadbackResult r;
            if (!data.empty()) { r.width = w; r.height = ht; r.format = format; r.pixels = std::move(data); }
            fn(std::move(r));
        });
    }
    bool readColorTextureAsync(TextureHandle h, ColorReadFn fn) override {
        WTexture* t = texture(h);
        if (!t || t->format != wgpu::TextureFormat::RGBA8Unorm || t->desc.sampleCount > 1) return false;
        const int w = t->desc.width, ht = t->desc.height;
        return readTexture(*t, 0, 0, 0, 0, w, ht, 4, [w, ht, fn = std::move(fn)](std::vector<uint8_t> px) {
            fn(px.empty() ? 0 : w, px.empty() ? 0 : ht, std::move(px)); });
    }
    bool readDepthTextureAsync(TextureHandle h, DepthReadFn fn) override {
        WTexture* t = texture(h);
        if (!t || t->format != wgpu::TextureFormat::Depth32Float || t->desc.sampleCount > 1) return false;
        const int w = t->desc.width, ht = t->desc.height;
        return readTexture(*t, 0, 0, 0, 0, w, ht, 4, [w, ht, fn = std::move(fn)](std::vector<uint8_t> px) {
            fn(px.empty() ? 0 : w, px.empty() ? 0 : ht, std::move(px)); });
    }
    bool readTexturePixelAsync(TextureHandle h, int x, int y, PixelReadFn fn) override {
        WTexture* t = texture(h);
        if (!t || t->format != wgpu::TextureFormat::RGBA8Unorm || t->desc.sampleCount > 1 ||
            x < 0 || y < 0 || x >= t->desc.width || y >= t->desc.height) return false;
        return readTexture(*t, 0, 0, x, y, 1, 1, 4, std::move(fn));
    }
    bool readTextureDepthPixelAsync(TextureHandle h, int x, int y, DepthPixelReadFn fn) override {
        WTexture* t = texture(h);
        if (!t || t->format != wgpu::TextureFormat::Depth32Float || t->desc.sampleCount > 1 ||
            x < 0 || y < 0 || x >= t->desc.width || y >= t->desc.height) return false;
        return readTexture(*t, 0, 0, x, y, 1, 1, 4, [fn = std::move(fn)](std::vector<uint8_t> px) {
            float v = 0;
            if (px.size() == 4) std::memcpy(&v, px.data(), 4);
            fn(px.size() == 4, v);
        });
    }

    // ---- draws ----
    void setPipeline(PipelineHandle h) override { pipe_ = pipelines_.count(h.id) ? h.id : 0; variant_ = nullptr; }
    bool setPipelineChecked(PipelineHandle h) override { setPipeline(h); return pipe_ != 0; }
    void setVertexBuffer(BufferHandle b, size_t offset) override { vb_ = b.id; vbOffset_ = offset; }
    void setIndexBuffer(BufferHandle b, size_t offset) override { ib_ = b.id; ibOffset_ = offset; }
    void setTexture(int slot, TextureHandle t) override {
        if (slot >= 0 && slot < kTextureSlots) boundTex_[size_t(slot)] = t.id;
    }
    void setUniforms(int slot, const void* data, size_t size) override {
        if (slot < 0 || slot >= vk::kUniformSlots || !data || !size) return;
        size = std::min(size, kUniformRange);
        UniformChunk& c = chunkFor(size);
        std::memcpy(c.staging.data() + c.used, data, size);
        uniform_[size_t(slot)] = {&c - chunks_.data(), uint32_t(c.used)};
        c.used = (c.used + size + 255) & ~size_t(255);   // minUniformBufferOffsetAlignment
    }
    void draw(uint32_t vertexCount, uint32_t firstVertex) override {
        if (vertexCount && prepareDraw(false)) pass_.Draw(vertexCount, 1, firstVertex, 0);
    }
    void drawIndexed(uint32_t indexCount, uint32_t firstIndex, int32_t baseVertex, uint32_t instanceCount) override {
        if (indexCount && instanceCount && prepareDraw(true)) pass_.DrawIndexed(indexCount, instanceCount, firstIndex, baseVertex, 0);
    }
    // Checked indexed draw (W6f: VSM receiver feedback and caster pages refuse a silently dropped draw). WebGPU's
    // baseVertex is added to the fetched index, which is the canonical ABI, so both modes encode the same call.
    bool drawIndexedChecked(uint32_t count, uint32_t firstIndex, int32_t baseVertex, uint32_t instances, bool) override {
        if (!count || !instances || !pass_ || passSkipped_ || !pipe_) return false;
        const WPipeline& p = pipelines_.at(pipe_);
        auto it = buffers_.find(ib_);
        if (it == buffers_.end() || p.desc.indexType == IndexType::None) return false;
        const size_t stride = p.desc.indexType == IndexType::UInt32 ? 4u : 2u;
        if (ibOffset_ > it->second.size || (uint64_t(firstIndex) + count) * stride > it->second.size - ibOffset_) return false;
        if (!prepareDraw(true)) return false;
        pass_.DrawIndexed(count, instances, firstIndex, baseVertex, 0);
        return true;
    }
    // One compute-authored indexed draw (W6: GPU culling writes the arguments). The GPU-written firstInstance
    // needs the indirect-first-instance feature; Indirect and Storage buffers both carry Indirect usage.
    bool supportsGpuAuthoredIndirectDraw() const override { return supportsResidentCompute() && indirectFirstInstance_; }
    bool drawIndexedGpuIndirect(BufferHandle arguments, size_t offset) override {
        if (!supportsGpuAuthoredIndirectDraw() || !pass_ || (offset & 3u)) return false;
        auto it = buffers_.find(arguments.id);
        if (it == buffers_.end() || (it->second.type != BufferType::Indirect && it->second.type != BufferType::Storage) ||
            offset > it->second.size || sizeof(DrawIndexedIndirectCommand) > it->second.size - offset)
            return false;
        if (!prepareDraw(true)) return false;
        pass_.DrawIndexedIndirect(it->second.buffer, offset);
        return true;
    }

private:
    wgpu::Buffer makeBuffer(BufferType type, size_t size, const char* label) {
        wgpu::BufferDescriptor bd;
        bd.size = size;
        bd.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::CopySrc;
        switch (type) {
        case BufferType::Vertex: bd.usage |= wgpu::BufferUsage::Vertex | wgpu::BufferUsage::Storage; break;
        case BufferType::Index: bd.usage |= wgpu::BufferUsage::Index | wgpu::BufferUsage::Storage; break;
        case BufferType::Storage: bd.usage |= wgpu::BufferUsage::Storage | wgpu::BufferUsage::Vertex | wgpu::BufferUsage::Indirect; break;
        case BufferType::Indirect: bd.usage |= wgpu::BufferUsage::Indirect | wgpu::BufferUsage::Storage; break;
        }
        if (label) bd.label = label;
        return device_.CreateBuffer(&bd);
    }
    void write(const wgpu::Buffer& b, size_t offset, const void* data, size_t size) {
        // WriteBuffer needs 4-byte aligned offset and size.
        const size_t start = offset & ~size_t(3), end = (offset + size + 3) & ~size_t(3);
        if (start == offset && end == offset + size) { queue_.WriteBuffer(b, offset, data, size); return; }
        std::vector<uint8_t> tmp(end - start, 0);
        std::memcpy(tmp.data() + (offset - start), data, size);
        queue_.WriteBuffer(b, start, tmp.data(), tmp.size());
    }
    void uploadRegion(const wgpu::Texture& t, int level, int x, int y, int w, int h, const void* data, int rowBytes, int px,
                      int layer = 0) {
        wgpu::TexelCopyTextureInfo dst;
        dst.texture = t;
        dst.mipLevel = uint32_t(level);
        dst.origin = {uint32_t(x), uint32_t(y), uint32_t(layer)};
        wgpu::TexelCopyBufferLayout layout;
        layout.bytesPerRow = uint32_t(rowBytes);
        layout.rowsPerImage = uint32_t(h);
        const wgpu::Extent3D size{uint32_t(w), uint32_t(h), 1};
        queue_.WriteTexture(&dst, data, size_t(rowBytes) * (h - 1) + size_t(w) * px, &layout, &size);
    }
    void uploadCompressed(const wgpu::Texture& t, PixelFormat f, int level, int w, int h, const void* data, size_t bytes) {
        const int block = compressedTextureBlockSize(f), blockBytes = compressedTextureBlockBytes(f);
        const int bw = (w + block - 1) / block, bh = (h + block - 1) / block;
        wgpu::TexelCopyTextureInfo dst;
        dst.texture = t;
        dst.mipLevel = uint32_t(level);
        wgpu::TexelCopyBufferLayout layout;
        layout.bytesPerRow = uint32_t(bw * blockBytes);
        layout.rowsPerImage = uint32_t(bh);
        // Copy extent of a compressed level is rounded up to whole blocks (mip tail).
        const wgpu::Extent3D size{uint32_t(bw * block), uint32_t(bh * block), 1};
        queue_.WriteTexture(&dst, data, bytes, &layout, &size);
    }
    wgpu::Buffer copyToReadback(const wgpu::Texture& t, uint32_t w, uint32_t h, uint32_t rowBytes) {
        wgpu::BufferDescriptor bd;
        bd.size = uint64_t(rowBytes) * h;
        bd.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
        wgpu::Buffer readback = device_.CreateBuffer(&bd);
        wgpu::TexelCopyTextureInfo src;
        src.texture = t;
        wgpu::TexelCopyBufferInfo dst;
        dst.buffer = readback;
        dst.layout.bytesPerRow = rowBytes;
        dst.layout.rowsPerImage = h;
        const wgpu::Extent3D size{w, h, 1};
        encoder_.CopyTextureToBuffer(&src, &dst, &size);
        return readback;
    }
    // bottomUp: rows are in GL order (back buffer, render targets); the callback always gets top-down RGBA.
    void mapCapture(wgpu::Buffer buffer, uint32_t rowBytes, int w, int h, bool bottomUp, CaptureFn fn, bool bgra = false) {
        buffer.MapAsync(wgpu::MapMode::Read, 0, buffer.GetSize(), wgpu::CallbackMode::AllowSpontaneous,
            [buffer, rowBytes, w, h, bottomUp, bgra, fn = std::move(fn)](wgpu::MapAsyncStatus status, wgpu::StringView msg) mutable {
                std::vector<uint8_t> rgba;
                if (status != wgpu::MapAsyncStatus::Success)
                    std::fprintf(stderr, "[gfx] WebGPU frame capture failed (%d): %s\n", int(status), viewString(msg).c_str());
                if (status == wgpu::MapAsyncStatus::Success) {
                    const auto* src = static_cast<const uint8_t*>(buffer.GetConstMappedRange(0, buffer.GetSize()));
                    rgba.resize(size_t(w) * h * 4);
                    for (int y = 0; y < h; ++y)
                        std::memcpy(rgba.data() + size_t(y) * w * 4, src + size_t(bottomUp ? h - 1 - y : y) * rowBytes, size_t(w) * 4);
                    if (bgra) for (size_t i = 0; i < rgba.size(); i += 4) std::swap(rgba[i], rgba[i + 2]);
                    buffer.Unmap();
                }
                buffer.Destroy();
                if (fn) fn(rgba.empty() ? 0 : w, rgba.empty() ? 0 : h, std::move(rgba));
            });
    }
    void configure(int w, int h) {
        wgpu::SurfaceConfiguration cfg;
        cfg.device = device_;
        cfg.format = surfaceFormat_;
        // CopySrc only while a capture waits (captureNextFrame): plain frames keep the leanest canvas texture.
        surfaceCopy_ = pendingCapture_ && !blitPresent_;
        cfg.usage = wgpu::TextureUsage::RenderAttachment | (surfaceCopy_ ? wgpu::TextureUsage::CopySrc : wgpu::TextureUsage::None);
        cfg.width = uint32_t(w);
        cfg.height = uint32_t(h);
        cfg.alphaMode = wgpu::CompositeAlphaMode::Opaque;
        cfg.presentMode = wgpu::PresentMode::Fifo;
        surface_.Configure(&cfg);
        wgpu::TextureDescriptor td;
        td.size = {uint32_t(w), uint32_t(h), 1};
        td.format = kScreenDepth;
        td.usage = wgpu::TextureUsage::RenderAttachment;
        td.label = "aiverse screen depth";
        if (depth_) depth_.Destroy();
        depth_ = device_.CreateTexture(&td);
        depthView_ = depth_.CreateView();
        configuredW_ = w; configuredH_ = h;
        if (!blitPresent_) return;
        // ?webgpublit=1 back buffer: screen passes draw here in GL row order (as the Vulkan backend's back buffer).
        td.format = wgpu::TextureFormat::RGBA8Unorm;
        td.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopySrc;
        td.label = "aiverse back buffer";
        if (back_) back_.Destroy();
        back_ = device_.CreateTexture(&td);
        backView_ = back_.CreateView();
        wgpu::BindGroupEntry e;
        e.binding = 0;
        e.textureView = backView_;
        wgpu::BindGroupDescriptor bg;
        bg.layout = blitPipeline_.GetBindGroupLayout(0);
        bg.entryCount = 1;
        bg.entries = &e;
        blitGroup_ = device_.CreateBindGroup(&bg);
    }
    void createBlit() {
        wgpu::ShaderSourceWGSL src;
        src.code = kBlitWgsl;
        wgpu::ShaderModuleDescriptor md;
        md.nextInChain = &src;
        md.label = "aiverse present blit";
        wgpu::ShaderModule m = device_.CreateShaderModule(&md);
        wgpu::ColorTargetState target;
        target.format = surfaceFormat_;
        wgpu::FragmentState fs;
        fs.module = m;
        fs.entryPoint = "fs";
        fs.targetCount = 1;
        fs.targets = &target;
        wgpu::RenderPipelineDescriptor pd;
        pd.label = "aiverse present blit";
        pd.vertex.module = m;
        pd.vertex.entryPoint = "vs";
        pd.fragment = &fs;
        blitPipeline_ = device_.CreateRenderPipeline(&pd);
    }

    // ---- Opt-in GPU pass timeline (Device::enableGpuPassTimeline) with timestamp queries: every render /
    // compute pass of a frame writes begin/end timestamps into one query set, resolved at endFrame and mapped
    // asynchronously; results arrive a few frames late, never a CPU stall. Browsers quantise timestamps
    // (Chrome: 100 us unless chrome://flags "WebGPU Developer Features"), so short passes may read 0.
    static constexpr uint32_t kTimelinePasses = 192;
    bool timeline_ = false;
    const char* timelineLabel_ = "frame";
    wgpu::QuerySet timelineQueries_;
    std::vector<const char*> timelinePasses_;
    uint32_t timelineDropped_ = 0, timelineInFlight_ = 0;
    std::shared_ptr<std::vector<GpuPassFrame>> timelineOut_ = std::make_shared<std::vector<GpuPassFrame>>();
    wgpu::PassTimestampWrites timelineWrites_;
public:
    bool enableGpuPassTimeline(bool enabled) override {
        timeline_ = false;
        if (!enabled) return true;
        if (!timestamps_ || lost_) return false;
        if (!timelineQueries_) {
            wgpu::QuerySetDescriptor qd;
            qd.type = wgpu::QueryType::Timestamp;
            qd.count = kTimelinePasses * 2;
            timelineQueries_ = device_.CreateQuerySet(&qd);
        }
        timeline_ = bool(timelineQueries_);
        return timeline_;
    }
    void setGpuPassLabel(const char* label) override { timelineLabel_ = label && *label ? label : "frame"; }
    std::vector<GpuPassFrame> takeGpuPassTimeline() override {
        deliverReadbacks();
        std::vector<GpuPassFrame> out;
        out.swap(*timelineOut_);
        return out;
    }
private:
    // Timestamp writes for the next pass of this frame, or null (timeline off, frame full, no frame).
    const wgpu::PassTimestampWrites* timelineSlot() {
        if (!timeline_ || !encoder_ || timelineInFlight_ >= 4) return nullptr;
        if (timelinePasses_.size() >= kTimelinePasses) { ++timelineDropped_; return nullptr; }
        const uint32_t base = uint32_t(timelinePasses_.size()) * 2;
        timelinePasses_.push_back(timelineLabel_);
        timelineWrites_ = {};
        timelineWrites_.querySet = timelineQueries_;
        timelineWrites_.beginningOfPassWriteIndex = base;
        timelineWrites_.endOfPassWriteIndex = base + 1;
        return &timelineWrites_;
    }
    // Called at endFrame before Finish: resolve this frame's queries and map them.
    void resolveTimeline() {
        if (timelinePasses_.empty()) { timelineDropped_ = 0; timelineLabel_ = "frame"; return; }
        const uint32_t n = uint32_t(timelinePasses_.size()) * 2;
        wgpu::BufferDescriptor rd;
        rd.size = uint64_t(n) * 8;
        rd.usage = wgpu::BufferUsage::QueryResolve | wgpu::BufferUsage::CopySrc;
        wgpu::Buffer resolve = device_.CreateBuffer(&rd);
        wgpu::BufferDescriptor md;
        md.size = rd.size;
        md.usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst;
        wgpu::Buffer staging = device_.CreateBuffer(&md);
        encoder_.ResolveQuerySet(timelineQueries_, 0, n, resolve, 0);
        encoder_.CopyBufferToBuffer(resolve, 0, staging, 0, rd.size);
        ++timelineInFlight_;
        std::vector<const char*> labels;
        labels.swap(timelinePasses_);
        const uint32_t dropped = timelineDropped_;
        timelineDropped_ = 0;
        timelineLabel_ = "frame";
        queueMap(staging, [this, labels = std::move(labels), dropped, frame = frameSerial_, out = timelineOut_](const uint8_t* data) {
            if (timelineInFlight_) --timelineInFlight_;
            if (!data || out->size() >= 64) return;
            GpuPassFrame f;
            f.frame = frame;
            f.dropped = dropped;
            f.encoders = uint32_t(labels.size());
            std::vector<uint64_t> ts(labels.size() * 2);
            std::memcpy(ts.data(), data, ts.size() * 8);
            uint64_t first = UINT64_MAX, last = 0;
            for (size_t i = 0; i < labels.size(); ++i)
                if (ts[i * 2 + 1] >= ts[i * 2] && ts[i * 2]) { first = std::min(first, ts[i * 2]); last = std::max(last, ts[i * 2 + 1]); }
            if (first == UINT64_MAX) return;
            f.frameMs = double(last - first) * 1e-6;
            for (size_t i = 0; i < labels.size(); ++i) {
                const uint64_t a = ts[i * 2], b = ts[i * 2 + 1];
                if (!a || b < a) continue;
                f.passes.push_back({labels[i], double(b - a) * 1e-6, double(a - first) * 1e-6});
            }
            out->push_back(std::move(f));
        });
    }
    // ---- readback plumbing ----
    using MapDone = std::function<void(const uint8_t*)>;   // null data on failure
    struct PendingMap { wgpu::Buffer buffer; MapDone done; };
    struct Delivery { std::vector<uint8_t> data; bool ok = false; MapDone done; };
    template <class F> void withEncoder(F&& record) {
        if (encoder_) { record(encoder_); return; }
        wgpu::CommandEncoder e = device_.CreateCommandEncoder();
        record(e);
        wgpu::CommandBuffer cmd = e.Finish();
        queue_.Submit(1, &cmd);
    }
    void queueMap(wgpu::Buffer b, MapDone done) {
        maps_.push_back({std::move(b), std::move(done)});
        if (!encoder_) startMaps();   // already submitted by withEncoder
    }
    void startMaps() {
        for (PendingMap& m : maps_) {
            wgpu::Buffer b = m.buffer;
            std::shared_ptr<std::vector<Delivery>> sink = deliveries_;
            b.MapAsync(wgpu::MapMode::Read, 0, b.GetSize(), wgpu::CallbackMode::AllowSpontaneous,
                [b, sink, done = std::move(m.done)](wgpu::MapAsyncStatus status, wgpu::StringView) mutable {
                    Delivery d;
                    d.done = std::move(done);
                    if (status == wgpu::MapAsyncStatus::Success) {
                        const auto* p = static_cast<const uint8_t*>(b.GetConstMappedRange(0, b.GetSize()));
                        d.data.assign(p, p + b.GetSize());
                        d.ok = true;
                        b.Unmap();
                    }
                    b.Destroy();
                    sink->push_back(std::move(d));
                });
        }
        maps_.clear();
    }
    void deliverReadbacks() {
        std::vector<Delivery> ready;
        ready.swap(*deliveries_);
        for (Delivery& d : ready) d.done(d.ok ? d.data.data() : nullptr);
    }
    // Rect of one mip/layer with top-left (x, y) in image rows; render targets are stored in GL row order
    // (bottom-up), uploaded textures top-down as given. Output: tightly packed top-down rows.
    bool readTexture(WTexture& t, int mip, int layer, int x, int y, int w, int h, int px, std::function<void(std::vector<uint8_t>)> fn) {
        if (pass_) return false;
        const int mh = std::max(1, t.desc.height >> mip);
        const bool bottomUp = t.desc.renderTarget || isDepthFormat(t.format);
        const int srcY = bottomUp ? mh - y - h : y;
        const uint32_t rowBytes = (uint32_t(w * px) + 255) & ~255u;
        wgpu::BufferDescriptor bd;
        bd.size = uint64_t(rowBytes) * uint32_t(h);
        bd.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
        wgpu::Buffer staging = device_.CreateBuffer(&bd);
        withEncoder([&](wgpu::CommandEncoder& e) {
            wgpu::TexelCopyTextureInfo src;
            src.texture = t.texture;
            src.mipLevel = uint32_t(mip);
            src.origin = {uint32_t(x), uint32_t(srcY), uint32_t(layer)};
            if (isDepthFormat(t.format)) src.aspect = wgpu::TextureAspect::DepthOnly;
            wgpu::TexelCopyBufferInfo dst;
            dst.buffer = staging;
            dst.layout.bytesPerRow = rowBytes;
            dst.layout.rowsPerImage = uint32_t(h);
            const wgpu::Extent3D size{uint32_t(w), uint32_t(h), 1};
            e.CopyTextureToBuffer(&src, &dst, &size);
        });
        queueMap(staging, [w, h, px, rowBytes, bottomUp, fn = std::move(fn)](const uint8_t* data) {
            std::vector<uint8_t> out;
            if (data) {
                out.resize(size_t(w) * h * px);
                for (int r = 0; r < h; ++r)
                    std::memcpy(out.data() + size_t(r) * w * px, data + size_t(bottomUp ? h - 1 - r : r) * rowBytes, size_t(w) * px);
            }
            fn(std::move(out));
        });
        return true;
    }

    // ---- mip generation ----
    void generateMips(WTexture& t) {
        wgpu::RenderPipeline& pipe = mipPipelines_[uint32_t(t.format)];
        if (!pipe) {
            wgpu::ShaderSourceWGSL src;
            src.code = kMipWgsl;
            wgpu::ShaderModuleDescriptor md;
            md.nextInChain = &src;
            wgpu::ShaderModule m = device_.CreateShaderModule(&md);
            wgpu::ColorTargetState target;
            target.format = t.format;
            wgpu::FragmentState fs;
            fs.module = m; fs.entryPoint = "fs"; fs.targetCount = 1; fs.targets = &target;
            wgpu::RenderPipelineDescriptor pd;
            pd.label = "aiverse mip generation";
            pd.vertex.module = m; pd.vertex.entryPoint = "vs";
            pd.fragment = &fs;
            pipe = device_.CreateRenderPipeline(&pd);
        }
        const wgpu::Sampler linear = sampler(Filter::Linear, false, false, false, false);
        withEncoder([&](wgpu::CommandEncoder& e) {
            for (int level = 1; level < t.mips; ++level) {
                wgpu::TextureViewDescriptor vd;
                vd.dimension = wgpu::TextureViewDimension::e2D;
                vd.baseMipLevel = uint32_t(level - 1); vd.mipLevelCount = 1;
                wgpu::TextureView srcView = t.texture.CreateView(&vd);
                vd.baseMipLevel = uint32_t(level);
                wgpu::TextureView dstView = t.texture.CreateView(&vd);
                wgpu::BindGroupEntry entries[2];
                entries[0].binding = 0; entries[0].textureView = srcView;
                entries[1].binding = 1; entries[1].sampler = linear;
                wgpu::BindGroupDescriptor bg;
                bg.layout = pipe.GetBindGroupLayout(0);
                bg.entryCount = 2; bg.entries = entries;
                wgpu::RenderPassColorAttachment color;
                color.view = dstView;
                color.loadOp = wgpu::LoadOp::Clear;
                color.storeOp = wgpu::StoreOp::Store;
                wgpu::RenderPassDescriptor rp;
                rp.colorAttachmentCount = 1; rp.colorAttachments = &color;
                wgpu::RenderPassEncoder pass = e.BeginRenderPass(&rp);
                pass.SetPipeline(pipe);
                pass.SetBindGroup(0, device_.CreateBindGroup(&bg));
                pass.Draw(3);
                pass.End();
            }
        });
    }

    // ---- WGSL pack and programs ----
    void loadPack(const std::string& data) {
        if (data.empty()) { std::fprintf(stderr, "[gfx] WebGPU: no WGSL pack (shaders will be missing)\n"); return; }
        if (!pack_.parse(data)) std::fprintf(stderr, "[gfx] WebGPU: malformed WGSL pack\n");
        else std::fprintf(stderr, "[gfx] WebGPU: WGSL pack %zu programs, %zu compute, %zu modules\n",
                          pack_.programCount(), pack_.computeCount(), pack_.moduleCount());
    }
public:
    // Graphics programs plus compute kernels: a compute-only pack (tools, twin test page) is usable too.
    size_t packPrograms() const { return pack_.programCount() + pack_.computeCount(); }
    bool wantsWebGL2() const { return packMissed_ && !record_; }
private:
    wgpu::ShaderModule module(const std::string& wgsl, const char* label) {
        wgpu::ShaderSourceWGSL src;
        src.code = wgsl.c_str();
        wgpu::ShaderModuleDescriptor md;
        md.nextInChain = &src;
        md.label = label;
        return device_.CreateShaderModule(&md);
    }
    // Program for these GLSL bodies (prelude included) at this target; cached, never null.
    const WProgram* program(const std::string& vs, const std::string& fs, bool linear) {
        const std::string vfinal = vk::translateGlsl(vs, true, linear), ffinal = vk::translateGlsl(fs, false, linear);
        const uint64_t vh = vk::glslTextHash(vfinal);
        const uint64_t fh = vk::glslTextHash(ffinal);
        const uint64_t key = vh * 1099511628211ull ^ fh;
        auto it = programs_.find(key);
        if (it != programs_.end()) return &it->second;
        WProgram& p = programs_[key];
        {
            char k[40];
            std::snprintf(k, sizeof k, "%016llx-%016llx", static_cast<unsigned long long>(vh), static_cast<unsigned long long>(fh));
            p.key = k;
        }
        webgpu::WgslProgramSource srcView;
        const webgpu::WgslProgramSource* src = pack_.program(vh, fh, srcView) ? &srcView : nullptr;
        if (!src) {
            char msg[160];
            std::snprintf(msg, sizeof msg, "WebGPU: WGSL pack has no program %016llx-%016llx (record it into the shader corpus)",
                          static_cast<unsigned long long>(vh), static_cast<unsigned long long>(fh));
            p.error = msg;
            p.missing = true;
            packMissed_ = true;
            std::fprintf(stderr, "[gfx] %s%s\n", msg, record_ ? "" : " (switching to WebGL2)");
            // Miss record for tools/webgpu/record_misses.mjs: the exact final GLSL this page needs, written into
            // a corpus and translated on the host (the browser never compiles GLSL itself).
            char vk16[17], fk16[17];
            std::snprintf(vk16, sizeof vk16, "%016llx", static_cast<unsigned long long>(vh));
            std::snprintf(fk16, sizeof fk16, "%016llx", static_cast<unsigned long long>(fh));
            EM_ASM({
                Module.aiverseWgslMisses = Module.aiverseWgslMisses || [];
                var miss = ({ v: UTF8ToString($0), f: UTF8ToString($1), vs: UTF8ToString($2), fs: UTF8ToString($3) });
                Module.aiverseWgslMisses.push(miss);
                if (typeof globalThis.aiverseRecordWgslMiss === 'function') globalThis.aiverseRecordWgslMiss(miss);
            }, vk16, fk16, vfinal.c_str(), ffinal.c_str());
            return &p;
        }
        p.vertex = module(src->vertex(), "aiverse vertex");
        p.fragment = module(src->fragment(), "aiverse fragment");
        // Union of both stages' declarations; each keeps the stages that declare it, so per-stage limits
        // (16 sampled textures / samplers) count only real uses.
        std::vector<std::pair<WgslBinding, uint8_t>> all;
        for (int stage = 0; stage < 2; ++stage)
            for (const WgslBinding& b : webgpu::parseWgslBindings(stage == 0 ? src->vertex() : src->fragment())) {
                auto it = std::find_if(all.begin(), all.end(), [&](const auto& o) {
                    return o.first.group == b.group && o.first.binding == b.binding; });
                if (it == all.end()) all.push_back({b, uint8_t(1u << stage)});
                else it->second |= uint8_t(1u << stage);
            }
        std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) {
            return a.first.group != b.first.group ? a.first.group < b.first.group : a.first.binding < b.first.binding; });
        for (const auto& [b, st] : all) { p.bindings.push_back(b); p.stages.push_back(st); }
        // Per-stage binding limits: a program over them would only make invalid pipelines; its draws are skipped.
        for (int stage = 0; stage < 2 && p.error.empty(); ++stage) {
            uint32_t textures = 0, samplers = 0;
            for (size_t i = 0; i < p.bindings.size(); ++i) {
                if (!(p.stages[i] >> stage & 1u)) continue;
                const auto k = p.bindings[i].kind;
                textures += k == WgslBinding::Kind::Texture || k == WgslBinding::Kind::DepthTexture;
                samplers += k == WgslBinding::Kind::Sampler || k == WgslBinding::Kind::ComparisonSampler;
            }
            if (textures > limits_.maxSampledTexturesPerShaderStage || samplers > limits_.maxSamplersPerShaderStage) {
                p.error = "WebGPU: program " + p.key + " uses " + std::to_string(textures) + " textures / " +
                          std::to_string(samplers) + " samplers in its " + (stage ? "fragment" : "vertex") +
                          " stage, over this device's limit " + std::to_string(limits_.maxSampledTexturesPerShaderStage);
                std::fprintf(stderr, "[gfx] %s\n", p.error.c_str());
            }
        }
        for (const WgslBinding& b : p.bindings)
            if (b.group > 1 || b.kind == WgslBinding::Kind::Storage || b.kind == WgslBinding::Kind::ReadOnlyStorage ||
                b.kind == WgslBinding::Kind::StorageTexture) {
                p.error = "WebGPU: graphics program uses storage resources (not supported yet)";
                break;
            }
        return &p;
    }

    // ---- draw state ----
    WTexture* texture(TextureHandle h) {
        auto it = textures_.find(h.id);
        return it == textures_.end() ? nullptr : &it->second;
    }
    void resetPassState() {
        passColors_.fill(wgpu::TextureFormat::Undefined);
        passColorCount_ = 0;
        passDepth_ = wgpu::TextureFormat::Undefined;
        passSamples_ = 1;
        hdrPass_ = false;
        passSkipped_ = false;
        variant_ = nullptr;
    }
    struct UniformChunk { wgpu::Buffer buffer; std::vector<uint8_t> staging; size_t used = 0; };
    struct UniformRef { ptrdiff_t chunk = -1; uint32_t offset = 0; };
    UniformChunk& chunkFor(size_t size) {
        while (nextChunk_ < chunks_.size() && chunks_[nextChunk_].used + size > kUniformChunk) ++nextChunk_;
        if (nextChunk_ == chunks_.size()) {
            UniformChunk c;
            wgpu::BufferDescriptor bd;
            bd.size = kUniformChunk + kUniformRange;
            bd.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst;   // Storage: compute push blocks
            bd.label = "aiverse uniforms";
            c.buffer = device_.CreateBuffer(&bd);
            c.staging.assign(kUniformChunk + kUniformRange, 0);
            chunks_.push_back(std::move(c));
            bindGroups_.clear();
        }
        return chunks_[nextChunk_];
    }
    // Uniform data of the frame goes to the GPU once, ahead of the frame's commands (queue order).
    void flushUniforms() {
        for (auto& c : chunks_)
            if (c.used) queue_.WriteBuffer(c.buffer, 0, c.staging.data(), (c.used + 3) & ~size_t(3));
    }
    bool unfilterable(const WTexture& t) const {
        if (isDepthFormat(t.format)) return true;
        const bool f32 = t.format == wgpu::TextureFormat::R32Float || t.format == wgpu::TextureFormat::RG32Float ||
                         t.format == wgpu::TextureFormat::RGBA32Float;
        return f32 && !float32Filterable_;
    }
    WVariant* variantFor(WPipeline& p) {
        const bool hdr = hdrPass_ && !p.desc.depthOnly && p.desc.colorFormat != PixelFormat::RGBA16F;
        const int colorCount = p.desc.depthOnly ? 0 : passColorCount_;
        uint32_t mask = 0;
        for (int i = 0; i < kTextureSlots; ++i)
            if (const WTexture* t = boundTex_[size_t(i)] ? texture(TextureHandle{boundTex_[size_t(i)]}) : nullptr)
                if (unfilterable(*t)) mask |= 1u << i;
        for (WVariant& v : p.variants)
            if (v.colorCount == colorCount && v.depth == passDepth_ && v.samples == passSamples_ && v.hdr == hdr &&
                std::equal(v.colors.begin(), v.colors.begin() + colorCount, passColors_.begin()) &&
                v.unfilterable == (mask & usedTextureMask(*v.program)))
                return &v;
        auto shIt = shaders_.find(p.desc.shader.id);
        if (shIt == shaders_.end()) { error_ = "WebGPU: pipeline shader was destroyed"; return nullptr; }
        const WShader& sh = shIt->second;
        uint32_t ub4 = 0;
        for (int i = 0; i < std::min(p.desc.attrCount, 8); ++i)
            if (p.desc.attrs[i].format == VertexFormat::UByte4 && p.desc.attrs[i].location < 32) ub4 |= 1u << p.desc.attrs[i].location;
        const WProgram* prog = program(ub4 ? vk::scaleUByte4Inputs(sh.vs, ub4) : sh.vs, sh.fs, hdr ? true : sh.linear);
        if (!prog->error.empty()) { error_ = prog->error; return nullptr; }
        WVariant v;
        v.colors = passColors_;
        v.colorCount = colorCount;
        v.depth = passDepth_;
        v.samples = passSamples_;
        v.hdr = hdr;
        v.program = prog;
        v.unfilterable = mask & usedTextureMask(*prog);
        // Bind group 0: uniform blocks (dynamic offsets) and textures; group 1: the textures' samplers.
        std::vector<wgpu::BindGroupLayoutEntry> e0, e1;
        for (size_t bi = 0; bi < prog->bindings.size(); ++bi) {
            const WgslBinding& b = prog->bindings[bi];
            wgpu::BindGroupLayoutEntry e;
            e.binding = b.binding;
            e.visibility = wgpu::ShaderStage::None;
            if (prog->stages[bi] & 1u) e.visibility |= wgpu::ShaderStage::Vertex;
            if (prog->stages[bi] & 2u) e.visibility |= wgpu::ShaderStage::Fragment;
            const int slot = int(b.binding) - vk::kTextureBinding0;
            const bool unf = slot >= 0 && slot < 32 && (v.unfilterable >> slot & 1u);
            switch (b.kind) {
            case WgslBinding::Kind::Uniform:
                e.buffer.type = wgpu::BufferBindingType::Uniform;
                e.buffer.hasDynamicOffset = true;
                break;
            case WgslBinding::Kind::Texture:
                e.texture.sampleType = b.sample == WgslBinding::Sample::Sint ? wgpu::TextureSampleType::Sint :
                                       b.sample == WgslBinding::Sample::Uint ? wgpu::TextureSampleType::Uint :
                                       unf || b.multisampled ? wgpu::TextureSampleType::UnfilterableFloat : wgpu::TextureSampleType::Float;
                e.texture.viewDimension = viewDim(b.dim);
                e.texture.multisampled = b.multisampled;
                break;
            case WgslBinding::Kind::DepthTexture:
                e.texture.sampleType = wgpu::TextureSampleType::Depth;
                e.texture.viewDimension = viewDim(b.dim);
                e.texture.multisampled = b.multisampled;
                break;
            case WgslBinding::Kind::Sampler:
                e.sampler.type = unf ? wgpu::SamplerBindingType::NonFiltering : wgpu::SamplerBindingType::Filtering;
                break;
            case WgslBinding::Kind::ComparisonSampler:
                e.sampler.type = wgpu::SamplerBindingType::Comparison;
                break;
            default: continue;
            }
            (b.group == 0 ? e0 : e1).push_back(e);
        }
        wgpu::BindGroupLayoutDescriptor ld;
        ld.entryCount = e0.size(); ld.entries = e0.data();
        v.layout0 = device_.CreateBindGroupLayout(&ld);
        ld.entryCount = e1.size(); ld.entries = e1.data();
        v.layout1 = device_.CreateBindGroupLayout(&ld);
        const wgpu::BindGroupLayout layouts[2] = {v.layout0, v.layout1};
        wgpu::PipelineLayoutDescriptor pl;
        pl.bindGroupLayoutCount = 2;
        pl.bindGroupLayouts = layouts;
        const wgpu::PipelineLayout layout = device_.CreatePipelineLayout(&pl);

        const PipelineDesc& d = p.desc;
        std::array<wgpu::VertexAttribute, 8> attrs{};
        const int ac = std::min(d.attrCount, 8);
        for (int i = 0; i < ac; ++i) {
            attrs[size_t(i)].format = vertexFormat(d.attrs[i].format);
            attrs[size_t(i)].offset = d.attrs[i].offset;
            attrs[size_t(i)].shaderLocation = d.attrs[i].location;
        }
        wgpu::VertexBufferLayout vbl;
        vbl.arrayStride = d.stride;
        vbl.stepMode = d.vertexPerInstance ? wgpu::VertexStepMode::Instance : wgpu::VertexStepMode::Vertex;
        vbl.attributeCount = size_t(ac);
        vbl.attributes = attrs.data();
        std::array<wgpu::ColorTargetState, kMaxRenderTargetColors> targets{};
        std::array<wgpu::BlendState, kMaxRenderTargetColors> blends{};
        for (int i = 0; i < colorCount; ++i) {
            targets[size_t(i)].format = passColors_[size_t(i)];
            targets[size_t(i)].writeMask = d.colorWrite ? wgpu::ColorWriteMask::All : wgpu::ColorWriteMask::None;
            if (d.blend != BlendMode::Opaque) { blendState(d.blend, blends[size_t(i)]); targets[size_t(i)].blend = &blends[size_t(i)]; }
        }
        wgpu::FragmentState fs;
        fs.module = prog->fragment;
        fs.entryPoint = "main";
        fs.targetCount = size_t(colorCount);
        fs.targets = targets.data();
        wgpu::DepthStencilState ds;
        ds.format = passDepth_;
        ds.depthWriteEnabled = d.depthWrite && d.depthTest ? wgpu::OptionalBool::True : wgpu::OptionalBool::False;
        ds.depthCompare = !d.depthTest ? wgpu::CompareFunction::Always :
                          d.depthAlwaysWrite ? wgpu::CompareFunction::Always :
                          d.depthEqualOnly ? wgpu::CompareFunction::Equal : wgpu::CompareFunction::LessEqual;
        ds.depthBias = int32_t(d.depthBiasConstant);
        ds.depthBiasSlopeScale = d.depthBiasSlope;
        wgpu::RenderPipelineDescriptor pd;
        pd.layout = layout;
        pd.vertex.module = prog->vertex;
        pd.vertex.entryPoint = "main";
        pd.vertex.bufferCount = ac > 0 ? 1 : 0;
        pd.vertex.buffers = &vbl;
        pd.primitive.topology = d.primitive == Primitive::Lines ? wgpu::PrimitiveTopology::LineList : wgpu::PrimitiveTopology::TriangleList;
        // The WGSL vertex stage negates y (GL row order), so GL's counter-clockwise front faces read clockwise.
        pd.primitive.frontFace = wgpu::FrontFace::CW;
        pd.primitive.cullMode = d.cull == CullMode::None ? wgpu::CullMode::None : d.cull == CullMode::Back ? wgpu::CullMode::Back : wgpu::CullMode::Front;
        pd.depthStencil = passDepth_ != wgpu::TextureFormat::Undefined ? &ds : nullptr;
        pd.multisample.count = uint32_t(passSamples_);
        pd.fragment = &fs;
        v.pipeline = device_.CreateRenderPipeline(&pd);
        if (!v.pipeline) { error_ = "WebGPU: render pipeline creation failed"; return nullptr; }
        p.variants.push_back(std::move(v));
        return &p.variants.back();
    }
    static uint32_t usedTextureMask(const WProgram& p) {
        uint32_t m = 0;
        for (const WgslBinding& b : p.bindings)
            if (b.group == 0 && b.kind == WgslBinding::Kind::Texture) {
                const int slot = int(b.binding) - vk::kTextureBinding0;
                if (slot >= 0 && slot < 32) m |= 1u << slot;
            }
        return m;
    }
    wgpu::Sampler sampler(Filter filter, bool repeat, bool mipmapped, bool compare, bool nonFiltering) {
        const uint32_t key = uint32_t(filter) | uint32_t(repeat) << 1 | uint32_t(mipmapped) << 2 | uint32_t(compare) << 3 | uint32_t(nonFiltering) << 4;
        auto it = samplers_.find(key);
        if (it != samplers_.end()) return it->second;
        wgpu::SamplerDescriptor sd;
        const auto mode = repeat ? wgpu::AddressMode::Repeat : wgpu::AddressMode::ClampToEdge;
        sd.addressModeU = sd.addressModeV = sd.addressModeW = mode;
        const bool linear = !nonFiltering && (filter == Filter::Linear || compare);
        sd.magFilter = sd.minFilter = linear ? wgpu::FilterMode::Linear : wgpu::FilterMode::Nearest;
        sd.mipmapFilter = linear && mipmapped ? wgpu::MipmapFilterMode::Linear : wgpu::MipmapFilterMode::Nearest;
        if (!mipmapped) sd.lodMaxClamp = 0.f;
        if (compare) sd.compare = wgpu::CompareFunction::LessEqual;
        wgpu::Sampler s = device_.CreateSampler(&sd);
        samplers_.emplace(key, s);
        return s;
    }
    wgpu::TextureView dummy(const WgslBinding& b) {
        const int kind = b.kind == WgslBinding::Kind::DepthTexture ? 1 : b.sample == WgslBinding::Sample::Sint ? 2 :
                         b.sample == WgslBinding::Sample::Uint ? 3 : 0;
        const int key = kind * 8 + int(b.dim) + (b.multisampled ? 64 : 0);
        auto it = dummies_.find(key);
        if (it != dummies_.end()) return it->second.view;
        WTexture t;
        wgpu::TextureDescriptor td;
        const bool cube = b.dim == WgslBinding::Dim::Cube || b.dim == WgslBinding::Dim::CubeArray;
        td.size = {1, 1, uint32_t(cube ? 6 : 1)};
        td.dimension = b.dim == WgslBinding::Dim::D3 ? wgpu::TextureDimension::e3D : wgpu::TextureDimension::e2D;
        td.format = kind == 1 ? wgpu::TextureFormat::Depth32Float : kind == 2 ? wgpu::TextureFormat::RGBA8Sint :
                    kind == 3 ? wgpu::TextureFormat::RGBA8Uint : wgpu::TextureFormat::RGBA8Unorm;
        td.sampleCount = b.multisampled ? 4 : 1;
        td.usage = wgpu::TextureUsage::TextureBinding | (b.multisampled ? wgpu::TextureUsage::RenderAttachment : wgpu::TextureUsage::CopyDst);
        td.label = "aiverse dummy texture";
        t.texture = device_.CreateTexture(&td);
        if (!b.multisampled) {   // GL's unbound sampler reads (0,0,0,1); depth dummies read 1 (far)
            const float far = 1.0f;
            const uint8_t black[4] = {0, 0, 0, kind == 0 ? uint8_t(255) : uint8_t(1)};
            for (uint32_t layer = 0; layer < td.size.depthOrArrayLayers; ++layer) {
                wgpu::TexelCopyTextureInfo dst;
                dst.texture = t.texture;
                dst.origin = {0, 0, layer};
                wgpu::TexelCopyBufferLayout l;
                l.bytesPerRow = 4;
                const wgpu::Extent3D one{1, 1, 1};
                queue_.WriteTexture(&dst, kind == 1 ? static_cast<const void*>(&far) : black, 4, &l, &one);
            }
        }
        wgpu::TextureViewDescriptor vd;
        vd.dimension = viewDim(b.dim);
        t.view = t.texture.CreateView(&vd);
        return dummies_.emplace(key, std::move(t)).first->second.view;
    }
    wgpu::TextureView viewFor(const WTexture& t, const WgslBinding& b) {
        if (b.dim == WgslBinding::Dim::D2 && !t.array) return t.view;
        if (b.dim == WgslBinding::Dim::D2Array && t.array) return t.view;
        return wgpu::TextureView();   // cube / 3D textures, or a 2D texture on an array binding: dummy
    }
    bool prepareDraw(bool indexed) {
        if (!pass_ || passSkipped_ || !pipe_) return false;
        WPipeline& p = pipelines_.at(pipe_);
        if (p.desc.sampleCount != passSamples_) { error_ = "WebGPU: pipeline sample count differs from the pass"; return false; }
        WVariant* v = variant_;
        if (!v || !texturesFit(*v)) v = variantFor(p);
        if (!v) return false;
        if (v != variant_) { pass_.SetPipeline(v->pipeline); variant_ = v; st_.pipelines += statsOn_; }
        if (statsOn_) { ++st_.draws; st_.vbs += p.desc.attrCount > 0; st_.ibs += indexed; st_.groups += 2; }
        if (p.desc.attrCount > 0) {
            auto it = buffers_.find(vb_);
            if (it == buffers_.end()) return false;
            pass_.SetVertexBuffer(0, it->second.buffer, vbOffset_);
        }
        if (indexed) {
            auto it = buffers_.find(ib_);
            if (it == buffers_.end() || p.desc.indexType == IndexType::None) return false;
            pass_.SetIndexBuffer(it->second.buffer, p.desc.indexType == IndexType::UInt32 ? wgpu::IndexFormat::Uint32 : wgpu::IndexFormat::Uint16, ibOffset_);
        }
        // Bind groups: built from the current uniform chunks, textures and samplers; cached by content.
        std::vector<wgpu::BindGroupEntry> e0, e1;
        std::vector<uint32_t> offsets;
        std::string key0, key1;
        auto addKey = [](std::string& k, const void* ptr, uint32_t extra) {
            k.append(reinterpret_cast<const char*>(&ptr), sizeof ptr);
            k.append(reinterpret_cast<const char*>(&extra), sizeof extra);
        };
        if (chunks_.empty()) chunkFor(0);
        for (const WgslBinding& b : v->program->bindings) {
            wgpu::BindGroupEntry e;
            e.binding = b.binding;
            const int slot = int(b.binding) - vk::kTextureBinding0;
            const WTexture* t = slot >= 0 && slot < kTextureSlots && boundTex_[size_t(slot)] ?
                texture(TextureHandle{boundTex_[size_t(slot)]}) : nullptr;
            switch (b.kind) {
            case WgslBinding::Kind::Uniform: {
                const UniformRef u = b.binding < uint32_t(vk::kUniformSlots) ? uniform_[b.binding] : UniformRef{};
                const UniformChunk& c = chunks_[size_t(u.chunk >= 0 ? u.chunk : 0)];
                e.buffer = c.buffer;
                e.offset = 0;
                e.size = kUniformRange;
                offsets.push_back(u.chunk >= 0 ? u.offset : 0);
                break;
            }
            case WgslBinding::Kind::Texture:
            case WgslBinding::Kind::DepthTexture: {
                // A depth texture also binds to a float texture (GL sampler2D on depth): its slot is in the
                // variant's unfilterable mask, so the layout says unfilterable-float.
                const bool fits = t && (b.kind != WgslBinding::Kind::DepthTexture || isDepthFormat(t->format));
                wgpu::TextureView view = fits ? viewFor(*t, b) : wgpu::TextureView();
                e.textureView = view ? view : dummy(b);
                break;
            }
            case WgslBinding::Kind::Sampler:
            case WgslBinding::Kind::ComparisonSampler: {
                const bool cmp = b.kind == WgslBinding::Kind::ComparisonSampler;
                const bool unf = slot >= 0 && slot < 32 && (v->unfilterable >> slot & 1u);
                e.sampler = t ? sampler(t->desc.filter, t->desc.repeat, t->mips > 1, cmp, unf && !cmp)
                              : sampler(Filter::Nearest, false, false, cmp, true);
                break;
            }
            default: continue;
            }
            addKey(b.group == 0 ? key0 : key1, e.buffer ? static_cast<const void*>(e.buffer.Get()) :
                                               e.textureView ? static_cast<const void*>(e.textureView.Get()) :
                                               static_cast<const void*>(e.sampler.Get()), b.binding);
            (b.group == 0 ? e0 : e1).push_back(e);
        }
        pass_.SetBindGroup(0, bindGroup(v->layout0, key0, e0), offsets.size(), offsets.data());
        pass_.SetBindGroup(1, bindGroup(v->layout1, key1, e1));
        return true;
    }
    bool texturesFit(const WVariant& v) {
        const uint32_t used = usedTextureMask(*v.program);
        uint32_t mask = 0;
        for (int i = 0; i < 32; ++i)
            if ((used >> i & 1u) && boundTex_[size_t(i)])
                if (const WTexture* t = texture(TextureHandle{boundTex_[size_t(i)]}); t && unfilterable(*t)) mask |= 1u << i;
        return mask == v.unfilterable;
    }
    wgpu::BindGroup bindGroup(const wgpu::BindGroupLayout& layout, std::string key, const std::vector<wgpu::BindGroupEntry>& entries) {
        const void* l = layout.Get();
        key.append(reinterpret_cast<const char*>(&l), sizeof l);
        auto it = bindGroups_.find(key);
        if (it != bindGroups_.end()) return it->second;
        if (bindGroups_.size() > 4096) bindGroups_.clear();
        st_.groupsNew += statsOn_;
        wgpu::BindGroupDescriptor bd;
        bd.layout = layout;
        bd.entryCount = entries.size();
        bd.entries = entries.data();
        return bindGroups_.emplace(std::move(key), device_.CreateBindGroup(&bd)).first->second;
    }

    wgpu::Instance instance_;
    wgpu::Adapter adapter_;
    wgpu::Device device_;
    wgpu::Queue queue_;
    wgpu::Surface surface_;
    wgpu::TextureFormat surfaceFormat_ = wgpu::TextureFormat::BGRA8Unorm;
    wgpu::Texture depth_, back_;
    wgpu::TextureView depthView_, backView_;
    wgpu::RenderPipeline blitPipeline_;
    wgpu::BindGroup blitGroup_;
    CaptureFn pendingCapture_;
    wgpu::CommandEncoder encoder_;
    wgpu::RenderPassEncoder pass_;
    wgpu::Limits limits_;
    std::string canvas_;
    DeviceInfo info_;
    std::string error_;
    std::string glslPrelude_;
    webgpu::WgslPack pack_;
    uint32_t next_ = 1;
    std::unordered_map<uint32_t, WBuffer> buffers_;
    std::unordered_map<uint32_t, WTexture> textures_;
    std::unordered_map<uint32_t, WShader> shaders_;
    std::unordered_map<uint32_t, WPipeline> pipelines_;
    std::unordered_map<uint64_t, WProgram> programs_;
    std::unordered_map<uint32_t, wgpu::Sampler> samplers_;
    std::unordered_map<int, WTexture> dummies_;
    std::unordered_map<std::string, wgpu::BindGroup> bindGroups_;
    std::unordered_map<uint32_t, wgpu::RenderPipeline> mipPipelines_;
    std::vector<PendingMap> maps_;
    std::shared_ptr<std::vector<Delivery>> deliveries_ = std::make_shared<std::vector<Delivery>>();   // outlives late callbacks
    std::shared_ptr<uint64_t> gpuDone_ = std::make_shared<uint64_t>(0);   // GPU-completed frame serial (fence)
    std::vector<UniformChunk> chunks_;
    size_t nextChunk_ = 0;
    std::array<UniformRef, vk::kUniformSlots> uniform_{};
    std::array<uint32_t, kTextureSlots> boundTex_{};
    uint32_t pipe_ = 0, vb_ = 0, ib_ = 0;
    size_t vbOffset_ = 0, ibOffset_ = 0;
    WVariant* variant_ = nullptr;
    std::array<wgpu::TextureFormat, kMaxRenderTargetColors> passColors_{};
    int passColorCount_ = 0, passSamples_ = 1, passW_ = 0, passH_ = 0;
    wgpu::TextureFormat passDepth_ = wgpu::TextureFormat::Undefined;
    bool hdrPass_ = false, passSkipped_ = false;
    bool record_ = false, packMissed_ = false, computeOptIn_ = false, statsOn_ = false, indirectFirstInstance_ = false;
    // ?webgpustats=1: per-frame command counts, printed every 120 frames (Adreno cost hunt).
    struct Stats { uint64_t frames = 0, passes = 0, screenPasses = 0, colorLoads = 0, depthLoads = 0, depthStores = 0, screenDepthLoads = 0, gpuFrames = 0,
                   draws = 0, pipelines = 0, vbs = 0, ibs = 0, groups = 0, groupsNew = 0, pixels = 0;
                   double gpuMs = 0, gpu[5] = {}; } st_;
    bool blitPresent_ = false, keepScreenDepth_ = false, surfaceCopy_ = false, frameTried_ = false;
    wgpu::Texture frameTex_;
    wgpu::TextureView frameView_;
    // The canvas texture of this frame, acquired by the first screen pass (or null when the surface is lost).
    bool acquireFrame() {
        if (!frameTried_) {
            frameTried_ = true;
            wgpu::SurfaceTexture st;
            surface_.GetCurrentTexture(&st);
            if (st.status == wgpu::SurfaceGetCurrentTextureStatus::SuccessOptimal ||
                st.status == wgpu::SurfaceGetCurrentTextureStatus::SuccessSuboptimal) {
                frameTex_ = st.texture;
                frameView_ = frameTex_.CreateView();
            } else {
                configuredW_ = 0;   // reconfigure next frame
            }
        }
        return bool(frameView_);
    }
    int configuredW_ = 0, configuredH_ = 0;
    uint64_t frameSerial_ = 0, completed_ = 0;
    bool bc_ = false, etc_ = false, astc_ = false, timestamps_ = false, lost_ = false, float32Filterable_ = false;
    int textureSlots_ = 16;
};

// Request state lives until the device callback finishes (browser promises resolve later).
struct Pending {
    wgpu::Instance instance;
    wgpu::Adapter adapter;
    std::string canvas;
    WebGPUDeviceReady ready;
    // The pack arrives in parallel with the device; whichever finishes last calls finish().
    bool record = false, packDone = false, deviceDone = false;
    std::string pack;
    wgpu::Device wdevice;
    // The pack download while it runs (null holder: none): the callbacks' reference to this request.
    std::shared_ptr<Pending>* packHolder = nullptr;
    int packHandle = 0;
};
void finish(const std::shared_ptr<Pending>& p) {
    if (!p->packDone || !p->deviceDone || !p->ready) return;
    auto ready = std::move(p->ready);
    p->ready = nullptr;
    if (p->pack.empty() && !p->record) { ready(nullptr, std::string("no WGSL pack (") + kWebGPUPackUrl + ")"); return; }
    auto dev = std::make_unique<WebGPUDevice>(p->instance, p->adapter, std::move(p->wdevice), p->canvas, p->pack, p->record);
    std::string().swap(p->pack);
    if (dev->packPrograms() == 0 && !p->record) { ready(nullptr, "unusable WGSL pack"); return; }
    g_live = dev.get();
    ready(std::move(dev), {});
}

void packArrived(unsigned, void* arg, void* data, unsigned size) {
    auto* holder = static_cast<std::shared_ptr<Pending>*>(arg);
    std::shared_ptr<Pending> p = *holder;
    p->packHolder = nullptr;
    delete holder;
    if (data && size > 0) p->pack.assign(static_cast<const char*>(data), size_t(size));
    p->packDone = true;
    finish(p);
}
void packFailed(unsigned handle, void* arg, int, const char*) { packArrived(handle, arg, nullptr, 0); }

// The page gives up on WebGPU: stop the pack download so it does not compete with WebGL2 startup. An aborted
// request calls neither callback, so its holder is freed here (the caller still holds p).
void abortPackFetch(const std::shared_ptr<Pending>& p) {
    auto* holder = p->packHolder;
    if (!holder) return;
    p->packHolder = nullptr;
    emscripten_async_wget2_abort(p->packHandle);
    delete holder;
}

void startPackFetch(const std::shared_ptr<Pending>& p) {
    // A pack preloaded into index.data (CMake AIVERSE_WEBGPU_PACK) wins over the separate file.
    std::ifstream f(kWgslPackPath, std::ios::binary);
    if (f) {
        std::stringstream ss;
        ss << f.rdbuf();
        p->pack = ss.str();
        p->packDone = true;
        return;
    }
    p->packHolder = new std::shared_ptr<Pending>(p);
    p->packHandle = emscripten_async_wget2_data(kWebGPUPackUrl, "GET", "", p->packHolder, 1, packArrived, packFailed, nullptr);
}

void requestDevice(std::shared_ptr<Pending> p) {
    wgpu::Limits supported;
    p->adapter.GetLimits(&supported);
    // Ask for the adapter's binding limits (the engine's compute layouts use up to 10 storage buffers).
    wgpu::Limits required;
    required.maxStorageBuffersPerShaderStage = supported.maxStorageBuffersPerShaderStage;
    required.maxStorageTexturesPerShaderStage = supported.maxStorageTexturesPerShaderStage;
    required.maxSampledTexturesPerShaderStage = supported.maxSampledTexturesPerShaderStage;
    required.maxSamplersPerShaderStage = supported.maxSamplersPerShaderStage;
    required.maxBindGroups = supported.maxBindGroups;
    required.maxComputeWorkgroupStorageSize = supported.maxComputeWorkgroupStorageSize;
    required.maxComputeInvocationsPerWorkgroup = supported.maxComputeInvocationsPerWorkgroup;
    required.maxComputeWorkgroupSizeX = supported.maxComputeWorkgroupSizeX;
    required.maxBufferSize = supported.maxBufferSize;
    required.maxStorageBufferBindingSize = supported.maxStorageBufferBindingSize;
    required.maxTextureDimension2D = supported.maxTextureDimension2D;
    std::vector<wgpu::FeatureName> features;
    for (auto f : {wgpu::FeatureName::TextureCompressionBC, wgpu::FeatureName::TextureCompressionETC2,
                   wgpu::FeatureName::TextureCompressionASTC, wgpu::FeatureName::TimestampQuery,
                   wgpu::FeatureName::Float32Filterable, wgpu::FeatureName::RG11B10UfloatRenderable,
                   wgpu::FeatureName::IndirectFirstInstance, wgpu::FeatureName::DepthClipControl})
        if (p->adapter.HasFeature(f)) features.push_back(f);
    wgpu::DeviceDescriptor dd;
    dd.label = "aiverse";
    dd.requiredLimits = &required;
    dd.requiredFeatureCount = features.size();
    dd.requiredFeatures = features.data();
    dd.SetDeviceLostCallback(wgpu::CallbackMode::AllowSpontaneous,
        [](const wgpu::Device&, wgpu::DeviceLostReason reason, wgpu::StringView msg) {
            // Destroyed counts too: the engine never destroys a live device itself (it only drops it, and
            // g_live is cleared first), so a destroy came from outside (browser, extension, test).
            if (!g_live || reason == wgpu::DeviceLostReason::CallbackCancelled) return;
            std::fprintf(stderr, "[gfx] WebGPU device lost: %s\n", viewString(msg).c_str());
            g_live->markLost();
        });
    dd.SetUncapturedErrorCallback([](const wgpu::Device&, wgpu::ErrorType type, wgpu::StringView msg) {
        std::fprintf(stderr, "[gfx] WebGPU error %d: %s\n", int(type), viewString(msg).c_str());
    });
    p->adapter.RequestDevice(&dd, wgpu::CallbackMode::AllowSpontaneous,
        [p](wgpu::RequestDeviceStatus status, wgpu::Device device, wgpu::StringView msg) {
            if (status != wgpu::RequestDeviceStatus::Success || !device) {
                abortPackFetch(p);
                if (auto ready = std::move(p->ready)) { p->ready = nullptr; ready(nullptr, "WebGPU device request failed: " + viewString(msg)); }
                return;
            }
            p->deviceDone = true;
            p->wdevice = std::move(device);
            finish(p);
        });
}

} // namespace

bool requestWebGPUDevice(const char* canvasSelector, WebGPUDeviceReady ready, WebGPUAdapterFilter adapterFilter) {
    if (!EM_ASM_INT({ return (typeof navigator !== "undefined" && navigator.gpu) ? 1 : 0; })) return false;
    auto p = std::make_shared<Pending>();
    wgpu::InstanceDescriptor id;
    // One instance per page for the page's lifetime: emdawnwebgpu cancels pending callbacks
    // (map, device lost) when the instance that issued them goes away.
    static wgpu::Instance instance = wgpu::CreateInstance(&id);
    p->instance = instance;
    if (!p->instance) return false;
    p->canvas = canvasSelector ? canvasSelector : "#canvas";
    p->ready = std::move(ready);
    p->record = EM_ASM_INT({ return new URLSearchParams(location.search).has("wgslrecord") ? 1 : 0; }) != 0;
    startPackFetch(p);
    wgpu::RequestAdapterOptions opts;
    opts.powerPreference = wgpu::PowerPreference::HighPerformance;
    p->instance.RequestAdapter(&opts, wgpu::CallbackMode::AllowSpontaneous,
        [p, filter = std::move(adapterFilter)](wgpu::RequestAdapterStatus status, wgpu::Adapter adapter, wgpu::StringView msg) {
            if (status != wgpu::RequestAdapterStatus::Success || !adapter) {
                abortPackFetch(p);
                if (auto ready = std::move(p->ready)) { p->ready = nullptr; ready(nullptr, "no WebGPU adapter: " + viewString(msg)); }
                return;
            }
            if (filter) {
                wgpu::AdapterInfo ai;
                adapter.GetInfo(&ai);
                const std::string vendor = viewString(ai.vendor), arch = viewString(ai.architecture), desc = viewString(ai.description);
                if (std::string reason = filter(vendor, arch, desc); !reason.empty()) {
                    abortPackFetch(p);
                    if (auto ready = std::move(p->ready)) {
                        p->ready = nullptr;
                        ready(nullptr, "WebGPU adapter " + vendor + " " + arch + (desc.empty() ? "" : " (" + desc + ")") + " declined: " +
                                       reason + " (force WebGPU with ?gfx=webgpu or game.json graphics.web \"webgpu\")");
                    }
                    return;
                }
            }
            p->adapter = std::move(adapter);
            requestDevice(p);
        });
    return true;
}

bool webGPUDeviceLost(const Device& device) {
    if (device.info().backend != Backend::WebGPU) return false;
    return static_cast<const WebGPUDevice&>(device).lost();
}

bool webGPUWantsWebGL2(const Device& device) {
    if (device.info().backend != Backend::WebGPU) return false;
    return static_cast<const WebGPUDevice&>(device).wantsWebGL2();
}

} // namespace aiverse::gfx

#else  // !AIVERSE_WITH_WEBGPU

namespace aiverse::gfx {
bool requestWebGPUDevice(const char*, WebGPUDeviceReady, WebGPUAdapterFilter) { return false; }
bool webGPUDeviceLost(const Device&) { return false; }
bool webGPUWantsWebGL2(const Device&) { return false; }
} // namespace aiverse::gfx

#endif
