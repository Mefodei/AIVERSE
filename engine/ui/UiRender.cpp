#include "engine/gfx/MetalShaderSource.h"
#include "UiInternal.h"

#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/Log.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "UiColor.h"
#include "engine/render/Math3D.h"
#include "stb_image.h"

namespace aiverse::ui {

namespace {

// RmlUi produces premultiplied colours. The shader converts back to straight alpha so the RHI's
// standard alpha blend (src*a + dst*(1-a)) gives exactly the premultiplied result.
// U0: mat4 mvp; vec4 translate (xy)
const char* kVS = R"(
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec4 a_col;
layout(location = 2) in vec2 a_uv;
layout(std140) uniform U0 { mat4 u_mvp; vec4 u_tr; };
out vec2 v_uv;
out vec4 v_col;
void main() { v_uv = vec2(a_uv.x, u_tr.w > 0.5 ? 1.0 - a_uv.y : a_uv.y); v_col = a_col; gl_Position = u_mvp * vec4(a_pos + u_tr.xy, 0.0, 1.0); }
)";
const char* kFS = R"(
uniform sampler2D tex0;
in vec2 v_uv;
in vec4 v_col;
out vec4 o_color;
void main() {
    vec4 c = v_col * texture(tex0, v_uv);
    o_color = c.a > 0.0 ? vec4(c.rgb / c.a, c.a) : vec4(0.0);
}
)";
const char* kMSL = AIVERSE_MSL_SOURCE(R"(
#include <metal_stdlib>
using namespace metal;
struct U0 { float4x4 mvp; float4 tr; };
struct VIn { float2 pos [[attribute(0)]]; float4 col [[attribute(1)]]; float2 uv [[attribute(2)]]; };
struct VOut { float4 pos [[position]]; float2 uv; float4 col; };
vertex VOut vs_main(VIn in [[stage_in]], constant U0& u [[buffer(1)]]) {
    VOut o; o.pos = u.mvp * float4(in.pos + u.tr.xy, 0.0, 1.0); o.uv = float2(in.uv.x, u.tr.w > 0.5 ? 1.0 - in.uv.y : in.uv.y); o.col = in.col; return o;
}
fragment float4 fs_main(VOut in [[stage_in]], texture2d<float> tex0 [[texture(0)]], sampler s0 [[sampler(0)]]) {
    float4 c = in.col * tex0.sample(s0, in.uv);
    return c.a > 0.0 ? float4(c.rgb / c.a, c.a) : float4(0.0);
}
)");

// Linear blending (UiLayer::setLinearBlending): output premultiplied LINEAR colour into an sRGB layer
// (BlendMode::Premultiplied; the GPU blends in linear). Vertex colours are decoded per vertex (as Unity's
// canvas converts them on the CPU), so gradients interpolate in linear. u_tr.z = 1: the texture holds
// sRGB-encoded premultiplied colour (font atlases, generated / dynamic textures) and is decoded here;
// 0: an RGBA8_sRGB image premultiplied in linear (the sampler already decoded it) or white.
const char* kLinVS = R"(
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec4 a_col;
layout(location = 2) in vec2 a_uv;
layout(std140) uniform U0 { mat4 u_mvp; vec4 u_tr; };
out vec2 v_uv;
out vec4 v_col;
vec3 toLinear(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c)); }
void main() {
    v_uv = vec2(a_uv.x, u_tr.w > 0.5 ? 1.0 - a_uv.y : a_uv.y);
    vec3 s = a_col.a > 0.0 ? clamp(a_col.rgb / a_col.a, 0.0, 1.0) : vec3(0.0);
    v_col = vec4(toLinear(s) * a_col.a, a_col.a);
    gl_Position = u_mvp * vec4(a_pos + u_tr.xy, 0.0, 1.0);
}
)";
const char* kLinFS = R"(
uniform sampler2D tex0;
layout(std140) uniform U0 { mat4 u_mvp; vec4 u_tr; };
in vec2 v_uv;
in vec4 v_col;
out vec4 o_color;
vec3 toLinear(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c)); }
void main() {
    vec4 t = texture(tex0, v_uv);
    if (u_tr.z > 0.5) {
        vec3 s = t.a > 0.0 ? clamp(t.rgb / t.a, 0.0, 1.0) : vec3(0.0);
        t.rgb = toLinear(s) * t.a;
    }
    o_color = v_col * t;
}
)";
const char* kLinMSL = AIVERSE_MSL_SOURCE(R"(
#include <metal_stdlib>
using namespace metal;
struct U0 { float4x4 mvp; float4 tr; };
struct VIn { float2 pos [[attribute(0)]]; float4 col [[attribute(1)]]; float2 uv [[attribute(2)]]; };
struct VOut { float4 pos [[position]]; float2 uv; float4 col; };
static float3 toLinear(float3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, float3(2.4)), step(float3(0.04045), c)); }
vertex VOut vs_main(VIn in [[stage_in]], constant U0& u [[buffer(1)]]) {
    VOut o;
    o.pos = u.mvp * float4(in.pos + u.tr.xy, 0.0, 1.0);
    o.uv = float2(in.uv.x, u.tr.w > 0.5 ? 1.0 - in.uv.y : in.uv.y);
    float3 s = in.col.a > 0.0 ? clamp(in.col.rgb / in.col.a, 0.0, 1.0) : float3(0.0);
    o.col = float4(toLinear(s) * in.col.a, in.col.a);
    return o;
}
fragment float4 fs_main(VOut in [[stage_in]], constant U0& u [[buffer(1)]], texture2d<float> tex0 [[texture(0)]], sampler s0 [[sampler(0)]]) {
    float4 t = tex0.sample(s0, in.uv);
    if (u.tr.z > 0.5) {
        float3 s = t.a > 0.0 ? clamp(t.rgb / t.a, 0.0, 1.0) : float3(0.0);
        t.rgb = toLinear(s) * t.a;
    }
    return in.col * t;
}
)");

void mul(const float* ap, const float* bp, float* out) { // column-major a * b
    // local copies: see mat4::operator* (engine/render/Math3D.h) for the GCC -O2 aligned-SSE miscompile on members
    float a[16], b[16];
    std::memcpy(a, ap, sizeof a);
    std::memcpy(b, bp, sizeof b);
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = s;
        }
}

} // namespace

template <class T> uintptr_t UiRenderer::put(std::vector<T>& v, std::vector<uintptr_t>& freeList, T item) {
    if (!freeList.empty()) {
        uintptr_t h = freeList.back();
        freeList.pop_back();
        v[h - 1] = std::move(item);
        return h;
    }
    v.push_back(std::move(item));
    return v.size(); // handles are index + 1 (0 = invalid)
}

bool UiRenderer::init(gfx::Device& dev) {
    dev_ = &dev;
    gfx::ShaderDesc sd;
    sd.glslVertex = kVS; sd.glslFragment = kFS; sd.msl = kMSL;
    sd.textureSlots = 1; sd.label = "rmlui";
    shader_ = dev.createShader(sd);
    if (!shader_.valid()) { Rml::Log::Message(Rml::Log::LT_ERROR, "ui shader: %s", dev.lastError().c_str()); return false; }
    gfx::PipelineDesc pd;
    pd.shader = shader_;
    pd.attrs[0] = {0, gfx::VertexFormat::Float2, offsetof(Rml::Vertex, position)};
    pd.attrs[1] = {1, gfx::VertexFormat::UByte4N, offsetof(Rml::Vertex, colour)};
    pd.attrs[2] = {2, gfx::VertexFormat::Float2, offsetof(Rml::Vertex, tex_coord)};
    pd.attrCount = 3;
    pd.stride = sizeof(Rml::Vertex);
    pd.indexType = gfx::IndexType::UInt32;
    pd.cull = gfx::CullMode::None;
    pd.blend = gfx::BlendMode::Alpha;
    pd.depthTest = false; pd.depthWrite = false;
    pd.label = "rmlui";
    pipeline_ = dev.createPipeline(pd);
    const uint32_t white = 0xffffffffu;
    gfx::TextureDesc td;
    td.width = td.height = 1; td.data = &white; td.label = "ui-white";
    white_ = dev.createTexture(td);
    return pipeline_.valid();
}

bool UiRenderer::setLinear(bool on) {
    if (on && !linPipeline_.valid() && dev_ && dev_->supports(gfx::PixelFormat::RGBA8_sRGB)) {
        gfx::ShaderDesc sd;
        sd.glslVertex = kLinVS; sd.glslFragment = kLinFS; sd.msl = kLinMSL;
        sd.textureSlots = 1; sd.label = "rmlui-linear";
        linShader_ = dev_->createShader(sd);
        if (!linShader_.valid()) Rml::Log::Message(Rml::Log::LT_ERROR, "ui linear shader: %s", dev_->lastError().c_str());
        else {
            gfx::PipelineDesc pd;
            pd.shader = linShader_;
            pd.attrs[0] = {0, gfx::VertexFormat::Float2, offsetof(Rml::Vertex, position)};
            pd.attrs[1] = {1, gfx::VertexFormat::UByte4N, offsetof(Rml::Vertex, colour)};
            pd.attrs[2] = {2, gfx::VertexFormat::Float2, offsetof(Rml::Vertex, tex_coord)};
            pd.attrCount = 3;
            pd.stride = sizeof(Rml::Vertex);
            pd.indexType = gfx::IndexType::UInt32;
            pd.cull = gfx::CullMode::None;
            pd.blend = gfx::BlendMode::Premultiplied;
            pd.depthTest = false; pd.depthWrite = false;
            pd.colorFormat = gfx::PixelFormat::RGBA8_sRGB;
            pd.label = "rmlui-linear";
            linPipeline_ = dev_->createPipeline(pd);
        }
    }
    linear_ = on && linPipeline_.valid();
    return linear_ == on;
}

void UiRenderer::shutdown() {
    if (!dev_) return;
    for (auto& g : geos_) { if (g.vb.valid()) dev_->destroyBuffer(g.vb); if (g.ib.valid()) dev_->destroyBuffer(g.ib); }
    for (SpareBuffers* spare : {&spareVb_, &spareIb_}) for (const gfx::BufferHandle b : spare->drain()) dev_->destroyBuffer(b);
    for (auto& t : texs_) if (t.owned && t.tex.valid()) dev_->destroyTexture(t.tex);
    geos_.clear(); texs_.clear(); freeGeos_.clear(); freeTexs_.clear();
    dev_->destroyTexture(white_);
    dev_->destroyPipeline(pipeline_);
    dev_->destroyShader(shader_);
    if (linPipeline_.valid()) dev_->destroyPipeline(linPipeline_);
    if (linShader_.valid()) dev_->destroyShader(linShader_);
    linPipeline_ = {}; linShader_ = {}; linear_ = false;
    dev_ = nullptr;
}

void UiRenderer::beginFrame(int fbW, int fbH) {
    fbW_ = fbW; fbH_ = fbH;
    render::mat4 p = render::mat4::ortho(0, float(fbW), float(fbH), 0, -1, 1, dev_->info().clipDepthZeroToOne);
    std::memcpy(proj_, p.m, sizeof proj_);
    hasTransform_ = false;
    ++frame_;
    draws_ = 0;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    if(markupCoverage_) {
        markupCoverage_->recorded=fbW>0&&fbH>0&&markupCoverage_->frame.width==std::uint32_t(fbW)&&
            markupCoverage_->frame.height==std::uint32_t(fbH)&&markupCoverage_->frame.serial==dev_->frameSerial();
    }
#endif
    scissorOn_ = false;
    maskOn_ = false;
    dev_->setViewport({0, 0, fbW, fbH});
    dev_->setScissor({});
}

void UiRenderer::setDynamicTexture(const std::string& name, gfx::TextureHandle tex, int w, int h, bool renderTarget) {
    const bool flip = renderTarget && !dev_->info().renderTargetFlipY;
    dynamic_[name] = {tex, w, h, flip};
    for (auto& t : texs_) if (t.dynamicName == name) { t.tex = tex; t.flipY = flip; } // already loaded by a document
}

bool UiRenderer::usesDynamicTexture(const std::string& name) const {
    return std::any_of(texs_.begin(),texs_.end(),[&](const auto& t){ return t.dynamicName == name; });
}

gfx::BufferHandle UiRenderer::acquireBuffer(gfx::BufferType type, const void* data, size_t size, size_t& capacity) {
    gfx::BufferDesc d;
    d.type = type; d.label = type == gfx::BufferType::Index ? "ui-ib" : "ui-vb";
    // Reuse on the GL backends only: there every buffer creation is a checked allocation (a synchronous
    // glGetError in WebGL), and a write after a draw cannot change that draw. The other backends keep one
    // immutable buffer per geometry.
    const gfx::Backend backend = dev_->info().backend;
    if (backend != gfx::Backend::GLES3 && backend != gfx::Backend::GL33) {
        capacity = 0;
        d.size = size; d.data = data;
        return dev_->createBuffer(d);
    }
    capacity = SpareBuffers::capacityFor(size);
    gfx::BufferHandle buffer = (type == gfx::BufferType::Index ? spareIb_ : spareVb_).take(capacity, frame_);
    if (!buffer.valid()) {
        d.usage = gfx::Usage::Dynamic; d.size = capacity;
        buffer = dev_->createBuffer(d);
        if (!buffer.valid()) return {};
    }
    dev_->updateBuffer(buffer, data, size, 0);
    return buffer;
}

void UiRenderer::releaseBuffer(gfx::BufferType type, gfx::BufferHandle buffer, size_t capacity) {
    if (!capacity) { dev_->destroyBuffer(buffer); return; }
    const gfx::BufferHandle evicted = (type == gfx::BufferType::Index ? spareIb_ : spareVb_).put(buffer, capacity, frame_);
    if (evicted.valid()) dev_->destroyBuffer(evicted);
}

Rml::CompiledGeometryHandle UiRenderer::CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) {
    if (vertices.empty() || indices.empty()) return 0;
    Geometry g;
    g.vb = acquireBuffer(gfx::BufferType::Vertex, vertices.data(), vertices.size() * sizeof(Rml::Vertex), g.vbCap);
    g.ib = acquireBuffer(gfx::BufferType::Index, indices.data(), indices.size() * sizeof(int), g.ibCap);
    g.count = uint32_t(indices.size());
    g.lo[0] = g.hi[0] = vertices[0].position.x; g.lo[1] = g.hi[1] = vertices[0].position.y;
    for (const Rml::Vertex& v : vertices) {
        g.lo[0] = std::min(g.lo[0], v.position.x); g.hi[0] = std::max(g.hi[0], v.position.x);
        g.lo[1] = std::min(g.lo[1], v.position.y); g.hi[1] = std::max(g.hi[1], v.position.y);
    }
    return put(geos_, freeGeos_, g);
}

void UiRenderer::RenderGeometry(Rml::CompiledGeometryHandle handle, Rml::Vector2f translation, Rml::TextureHandle texture) {
    if (!handle || handle > geos_.size()) return;
    const Geometry& g = geos_[handle - 1];
    gfx::TextureHandle tex = white_;
    bool decode = false;
    if (texture && texture <= texs_.size() && texs_[texture - 1].tex.valid()) { tex = texs_[texture - 1].tex; decode = !texs_[texture - 1].linear; }
    struct { float mvp[16]; float tr[4]; } u{};
    if (hasTransform_) mul(proj_, transform_, u.mvp);
    else std::memcpy(u.mvp, proj_, sizeof u.mvp);
    u.tr[0] = translation.x; u.tr[1] = translation.y;
    u.tr[2] = linear_ && decode ? 1.0f : 0.0f;
    u.tr[3] = texture && texture <= texs_.size() && texs_[texture-1].flipY ? 1.f : 0.f;
    ++draws_;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    if(markupCoverage_&&markupCoverage_->recorded) {
        // Match shader's float addition before expanding raster bounds.
        markupCoverage_->add(g.lo[0]+translation.x,g.lo[1]+translation.y,
                             g.hi[0]+translation.x,g.hi[1]+translation.y,hasTransform_);
    }
#endif
    dev_->setPipeline(linear_ ? linPipeline_ : pipeline_);
    dev_->setVertexBuffer(g.vb);
    dev_->setIndexBuffer(g.ib);
    dev_->setTexture(0, tex);
    dev_->setUniforms(0, &u, sizeof u);
    dev_->drawIndexed(g.count);
}

void UiRenderer::ReleaseGeometry(Rml::CompiledGeometryHandle handle) {
    if (!handle || handle > geos_.size()) return;
    Geometry& g = geos_[handle - 1];
    if (g.vb.valid()) releaseBuffer(gfx::BufferType::Vertex, g.vb, g.vbCap);
    if (g.ib.valid()) releaseBuffer(gfx::BufferType::Index, g.ib, g.ibCap);
    g = {};
    freeGeos_.push_back(handle);
}

Rml::TextureHandle UiRenderer::LoadTexture(Rml::Vector2i& dims, const Rml::String& source) {
    if (!source.empty() && source[0] == '#') {
        Texture t;
        t.dynamicName = source.substr(1);
        auto it = dynamic_.find(t.dynamicName);
        if (it != dynamic_.end()) { t.tex = it->second.tex; t.flipY = it->second.flipY; dims = {it->second.w, it->second.h}; }
        else dims = {1, 1};
        return put(texs_, freeTexs_, t);
    }
    std::string file;
    if (!Rml::GetFileInterface()->LoadFile(source, file) || file.empty()) {
        // Not a plain file: maybe packed into a texture atlas (same engine/ui <-> ui lookup as files).
        std::vector<unsigned char> rgba;
        int w = 0, h = 0;
        static const std::string kEngine = "engine/ui/", kGame = "ui/";
        bool ok = imageSource_ && ((source.rfind(kEngine, 0) == 0 && imageSource_(kGame + source.substr(kEngine.size()), w, h, rgba)) ||
                                   imageSource_(source, w, h, rgba) ||
                                   (source.rfind(kGame, 0) == 0 && imageSource_(kEngine + source.substr(kGame.size()), w, h, rgba)));
        if (!ok || size_t(w) * size_t(h) * 4 != rgba.size()) return 0;
        dims = {w, h};
        if (linear_) return createLinearImage(rgba.data(), dims);
        for (size_t i = 0; i < rgba.size(); i += 4)
            for (int c = 0; c < 3; ++c) rgba[i + size_t(c)] = static_cast<unsigned char>((rgba[i + size_t(c)] * rgba[i + 3] + 127) / 255);
        return GenerateTexture({reinterpret_cast<const Rml::byte*>(rgba.data()), rgba.size()}, dims);
    }
    int w = 0, h = 0, n = 0;
    unsigned char* px = stbi_load_from_memory(reinterpret_cast<const unsigned char*>(file.data()), int(file.size()), &w, &h, &n, 4);
    if (!px) { Rml::Log::Message(Rml::Log::LT_WARNING, "ui: cannot decode image '%s'", source.c_str()); return 0; }
    if (linear_) {
        dims = {w, h};
        Rml::TextureHandle th = createLinearImage(px, dims);
        stbi_image_free(px);
        return th;
    }
    for (int i = 0; i < w * h; ++i) { // premultiply, like every other RmlUi colour
        unsigned char* p = px + i * 4;
        for (int c = 0; c < 3; ++c) p[c] = static_cast<unsigned char>((p[c] * p[3] + 127) / 255);
    }
    dims = {w, h};
    Rml::TextureHandle th = GenerateTexture({reinterpret_cast<const Rml::byte*>(px), size_t(w) * size_t(h) * 4}, dims);
    stbi_image_free(px);
    return th;
}

Rml::TextureHandle UiRenderer::GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i dims) {
    gfx::TextureDesc td;
    td.width = dims.x; td.height = dims.y; td.data = source.data(); td.label = "ui-tex";
    Texture t;
    t.tex = dev_->createTexture(td);
    t.owned = true;
    if (!t.tex.valid()) return 0;
    return put(texs_, freeTexs_, t);
}

// Straight-alpha sRGB image -> RGBA8_sRGB texture premultiplied in linear light (UiColor.h).
Rml::TextureHandle UiRenderer::createLinearImage(unsigned char* rgba, Rml::Vector2i dims) {
    premultiplyLinearSrgb8(rgba, size_t(dims.x) * size_t(dims.y));
    gfx::TextureDesc td;
    td.width = dims.x; td.height = dims.y; td.data = rgba; td.format = gfx::PixelFormat::RGBA8_sRGB; td.label = "ui-image";
    Texture t;
    t.tex = dev_->createTexture(td);
    t.owned = true;
    t.linear = true;
    if (!t.tex.valid()) return 0;
    return put(texs_, freeTexs_, t);
}

void UiRenderer::ReleaseTexture(Rml::TextureHandle handle) {
    if (!handle || handle > texs_.size()) return;
    Texture& t = texs_[handle - 1];
    if (t.owned && t.tex.valid()) dev_->destroyTexture(t.tex);
    t = {};
    freeTexs_.push_back(handle);
}

void UiRenderer::EnableScissorRegion(bool enable) {
    scissorOn_ = enable;
    applyScissor();
}

void UiRenderer::SetScissorRegion(Rml::Rectanglei r) {
    scissor_ = r;
    if (scissorOn_) applyScissor();
}

void UiRenderer::applyScissor() {
    if (!scissorOn_ && !maskOn_) { dev_->setScissor({}); return; }
    Rml::Rectanglei r = scissorOn_ ? scissor_ : mask_;
    if (scissorOn_ && maskOn_) r = r.Intersect(mask_);
    // the RHI treats w == 0 as "disabled": keep empty regions clipping (at most one pixel shows)
    dev_->setScissor({r.Left(), r.Top(), std::max(r.Width(), 1), std::max(r.Height(), 1)});
}

void UiRenderer::EnableClipMask(bool enable) {
    maskOn_ = enable;
    mask_ = Rml::Rectanglei::FromPositionSize({0, 0}, {fbW_, fbH_});
    applyScissor();
}

void UiRenderer::RenderToClipMask(Rml::ClipMaskOperation op, Rml::CompiledGeometryHandle handle, Rml::Vector2f translation) {
    if (!handle || handle > geos_.size() || op == Rml::ClipMaskOperation::SetInverse) return; // inverse masks: not clipped
    const Geometry& g = geos_[handle - 1];
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (int c = 0; c < 4; ++c) {
        const float x = ((c & 1) ? g.hi[0] : g.lo[0]) + translation.x, y = ((c & 2) ? g.hi[1] : g.lo[1]) + translation.y;
        float px = x, py = y;
        if (hasTransform_) { // column-major: p = T * (x, y, 0, 1)
            const float* t = transform_;
            const float w = t[3] * x + t[7] * y + t[15];
            px = (t[0] * x + t[4] * y + t[12]) / (w != 0 ? w : 1);
            py = (t[1] * x + t[5] * y + t[13]) / (w != 0 ? w : 1);
        }
        x0 = std::min(x0, px); y0 = std::min(y0, py); x1 = std::max(x1, px); y1 = std::max(y1, py);
    }
    const Rml::Rectanglei r = Rml::Rectanglei::FromCorners({int(std::floor(x0 + 0.5f)), int(std::floor(y0 + 0.5f))},
                                                           {int(std::floor(x1 + 0.5f)), int(std::floor(y1 + 0.5f))});
    mask_ = op == Rml::ClipMaskOperation::Intersect ? mask_.Intersect(r) : r;
    applyScissor();
}

void UiRenderer::SetTransform(const Rml::Matrix4f* t) {
    hasTransform_ = t != nullptr;
    if (t) std::memcpy(transform_, t->data(), sizeof transform_); // RmlUi default: column-major, like the RHI
}

} // namespace aiverse::ui
