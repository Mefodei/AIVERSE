// OpenGL ES 3.0 / WebGL2 / OpenGL 3.3 core backend.
#include "../Gfx.h"
#include "../ColorSpace.h"
#include "../GlesShaderPrelude.h"
#include "GLApi.h"
#if defined(_WIN32)
#include "WglWindow.h"
#endif
#include "GlExternalBlit.h"
#if defined(__EMSCRIPTEN__)
#include <emscripten/html5.h>
#include <emscripten.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <limits>
#include "../PendingProgramBind.h"
#include "../VertexPlanes.h"
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <deque>
#include <fstream>
#if defined(__ANDROID__)
#include <sys/stat.h>
#endif
#include <iterator>
#include <map>
#include <string>
#include <vector>

#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
#include <EGL/egl.h>   // eglGetProcAddress: optional GLES 3.2 / EXT base-vertex draws
#endif
#ifndef APIENTRY
#define APIENTRY
#endif
#include "GlesComputeRuntime.h"
#if defined(__ANDROID__)
#include "ProgramBuildPool.h"
#include <thread>
#endif

#if defined(AIVERSE_GL_LOADER)
#define AIVERSE_GL_DEFINE(ret, name, args) thread_local PFN_##name name = nullptr;
AIVERSE_GL_FUNCS(AIVERSE_GL_DEFINE)
#undef AIVERSE_GL_DEFINE
namespace aiverse::gfx {
bool loadGLFunctions() {
    bool ok = true;
#define AIVERSE_GL_LOAD(ret, name, args) name = (PFN_##name)wglGetProcAddress(#name); if (!name) ok = false;
    AIVERSE_GL_FUNCS(AIVERSE_GL_LOAD)
#undef AIVERSE_GL_LOAD
    return ok;
}
} // namespace aiverse::gfx
#endif

namespace aiverse::gfx {
namespace {

// desktop GL only (ES / WebGL always encode into sRGB attachments); GLES headers lack the name
constexpr GLenum kGL_FRAMEBUFFER_SRGB = 0x8DB9;
constexpr GLenum kGL_MAX_ANISOTROPY = 0x84FF;
constexpr GLenum kGL_TEXTURE_ANISOTROPY = 0x84FE;
constexpr GLenum kGL_TEXTURE_MIN_LOD = 0x813A;
constexpr GLenum kGL_TEXTURE_MAX_LOD = 0x813B;
constexpr GLenum kGL_TEXTURE_LOD_BIAS = 0x8501;
constexpr GLenum kGL_CLAMP_TO_BORDER = 0x812D;
constexpr GLenum kGL_MIRRORED_REPEAT = 0x8370;

// compressed formats (may be missing from older headers)
constexpr GLenum kGL_ETC2_RGB8 = 0x9274, kGL_ETC2_RGBA8 = 0x9278, kGL_DXT1_RGBA = 0x83F1, kGL_DXT5 = 0x83F3,
                 kGL_BPTC_UNORM = 0x8E8C, kGL_ASTC_4x4 = 0x93B0, kGL_ASTC_6x6 = 0x93B4;
constexpr GLenum kGL_BC4_RGTC1 = 0x8DBB, kGL_BC5_RGTC2 = 0x8DBD, kGL_EAC_R11 = 0x9270;
constexpr GLenum kGL_BC6H_SIGNED = 0x8E8E, kGL_BC6H_UNSIGNED = 0x8E8F;
constexpr GLenum kGL_BC1_SRGB = 0x8C4D, kGL_BC3_SRGB = 0x8C4F;
constexpr GLenum kGL_BC7_SRGB = 0x8E8D;
constexpr GLenum kGL_ETC2_RGB_SRGB = 0x9275, kGL_ETC2_RGBA_SRGB = 0x9279;
constexpr GLenum kGL_ASTC_4x4_SRGB = 0x93D0, kGL_ASTC_6x6_SRGB = 0x93D4;
GLenum uncompressedInternal(PixelFormat f) {
    switch (f) {
    case PixelFormat::Depth: return GL_DEPTH_COMPONENT24;
    case PixelFormat::R8: return GL_R8;
    case PixelFormat::RG8: return GL_RG8;
    case PixelFormat::R16F: return GL_R16F;
    case PixelFormat::RG16F: return GL_RG16F;
    case PixelFormat::R32F: return GL_R32F;
    case PixelFormat::RG32F: return GL_RG32F;
    case PixelFormat::RGBA16F: return GL_RGBA16F;
    case PixelFormat::RGBA32F: return GL_RGBA32F;
    case PixelFormat::RGBA8_sRGB: return GL_SRGB8_ALPHA8;
    case PixelFormat::RGBA8: return GL_RGBA8;
    default: return 0;
    }
}
GLenum uncompressedExternal(PixelFormat f) {
    if (f == PixelFormat::Depth) return GL_DEPTH_COMPONENT;
    if (f == PixelFormat::R8 || f == PixelFormat::R16F || f == PixelFormat::R32F)
        return GL_RED;
    if (f == PixelFormat::RG8 || f == PixelFormat::RG16F || f == PixelFormat::RG32F)
        return GL_RG;
    return GL_RGBA;
}
GLenum uncompressedType(PixelFormat f) {
    if (f == PixelFormat::Depth) return GL_UNSIGNED_INT;
    if (f == PixelFormat::R16F || f == PixelFormat::RG16F ||
        f == PixelFormat::RGBA16F) return GL_HALF_FLOAT;
    if (f == PixelFormat::R32F || f == PixelFormat::RG32F ||
        f == PixelFormat::RGBA32F) return GL_FLOAT;
    return GL_UNSIGNED_BYTE;
}
bool needsNearestFloatFilter(PixelFormat f) {
    return f == PixelFormat::R32F || f == PixelFormat::RG32F ||
           f == PixelFormat::RGBA32F;
}
GLenum compressedEnum(PixelFormat f) {
    switch (f) {
        case PixelFormat::ETC2_RGB8: return kGL_ETC2_RGB8;
        case PixelFormat::ETC2_RGBA8: return kGL_ETC2_RGBA8;
        case PixelFormat::BC1: return kGL_DXT1_RGBA;
        case PixelFormat::BC3: return kGL_DXT5;
        case PixelFormat::BC4: return kGL_BC4_RGTC1;
        case PixelFormat::BC5: return kGL_BC5_RGTC2;
        case PixelFormat::EAC_R11: return kGL_EAC_R11;
        case PixelFormat::BC7: return kGL_BPTC_UNORM;
        case PixelFormat::BC6H_UFloat: return kGL_BC6H_UNSIGNED;
        case PixelFormat::BC6H_SFloat: return kGL_BC6H_SIGNED;
        case PixelFormat::BC1_sRGB: return kGL_BC1_SRGB;
        case PixelFormat::BC3_sRGB: return kGL_BC3_SRGB;
        case PixelFormat::BC7_sRGB: return kGL_BC7_SRGB;
        case PixelFormat::ETC2_RGB8_sRGB: return kGL_ETC2_RGB_SRGB;
        case PixelFormat::ETC2_RGBA8_sRGB: return kGL_ETC2_RGBA_SRGB;
        case PixelFormat::ASTC_4x4_sRGB: return kGL_ASTC_4x4_SRGB;
        case PixelFormat::ASTC_6x6_sRGB: return kGL_ASTC_6x6_SRGB;
        case PixelFormat::ASTC_4x4: return kGL_ASTC_4x4;
        case PixelFormat::ASTC_6x6: return kGL_ASTC_6x6;
        default: return 0;
    }
}

template <class T> class Pool {
public:
    uint32_t add(T v) {
        if (!free_.empty()) { uint32_t i = free_.back(); free_.pop_back(); items_[i] = std::move(v); alive_[i] = 1; return i + 1; }
        items_.push_back(std::move(v)); alive_.push_back(1); return uint32_t(items_.size());
    }
    T* get(uint32_t id) { return id && id <= items_.size() && alive_[id - 1] ? &items_[id - 1] : nullptr; }
    const T* get(uint32_t id) const { return id && id <= items_.size() && alive_[id - 1] ? &items_[id - 1] : nullptr; }
    void remove(uint32_t id) { if (get(id)) { alive_[id - 1] = 0; free_.push_back(id - 1); } }
    template <class F> void each(F&& fn) {
        for (size_t i = 0; i < items_.size(); ++i)
            if (alive_[i]) fn(uint32_t(i + 1), items_[i]);
    }
    template <class F> void each(F&& fn) const {
        for (size_t i = 0; i < items_.size(); ++i)
            if (alive_[i]) fn(uint32_t(i + 1), items_[i]);
    }
private:
    std::vector<T> items_; std::vector<uint8_t> alive_; std::vector<uint32_t> free_;
};

struct GLBuffer { const VertexPlanes* planes = nullptr; GLuint id = 0; GLenum target = 0; size_t size = 0; Usage usage = Usage::Immutable; };
struct GLTexture {
    GLuint id = 0;
    PixelFormat fmt = PixelFormat::RGBA8;
    TextureDimension dimension = TextureDimension::Texture2D;
    GLenum target = GL_TEXTURE_2D;
    int w = 0, h = 0, depth = 1, layers = 1, levels = 1, samples = 1;
    bool mips = false, compressed = false, renderTarget = false, compare = false, storage = false;
    bool renderbuffer = false; // GL ES3 portability: multisample storage cannot be sampled
};
struct GLTextureView { uint32_t parentId = 0; };
struct GLSampler { GLuint native = 0; };
struct GLFramebuffer { uint32_t color = 0, depth = 0; GLuint fbo = 0; };
// Source: GLSL kept, nothing compiled yet (deferred build). Linking: compile + link submitted, status not
// queried, so a driver with KHR_parallel_shader_compile works on it in the background.
enum class GLShaderState : uint8_t { Source, Linking, Ready, Failed };
struct GLShader {
    GLuint program = 0, vsObj = 0, fsObj = 0;
    std::string vs, fs, prelude, label;
    int textures = 0, uniforms = 0;
    bool linear = false;
    bool requireLinked = false; // ShaderDesc::requireLinkedProgram: a bind never skips it (PendingProgramBind.h)
    GLShaderState state = GLShaderState::Source;
    std::chrono::steady_clock::time_point buildStart; // set by startBuild
    uint32_t skippedBinds = 0;                        // binds refused while the build was pending
    uint64_t cacheKey = 0;                            // program binary cache (Android): 0 when off
    bool fromCache = false;                           // linked from a cached binary, not compiled
#if defined(__ANDROID__)
    std::shared_ptr<detail::ProgramBuildJob> job;     // built on a worker thread (ProgramBuildPool.h)
    bool fromWorker = false;                          // linked from a worker's binary
#endif
};
// The program is looked up through desc.shader when the pipeline is bound: with deferred builds it may not exist yet.
struct GLPipeline { PipelineDesc desc; PipelineHandle hdr; ShaderHandle hdrShader; bool hdrFailed = false; };
struct GLTextureRead {
    GLuint pbo = 0;
    GLsync fence = nullptr;
    int width = 0, height = 0;
    PixelFormat format = PixelFormat::RGBA8;
    Device::TextureReadFn callback;
    // GL stores render targets bottom-up; uploaded textures keep the CPU row
    // order. Only render targets are flipped to the top-left row contract.
    bool flipRows = false;
};

constexpr size_t kUniformRingSize = 1 << 20;
constexpr int kMaxUniformSlots = 8;
// Avoid synchronous WebGL round trips on legacy texture uploads only.
// Buffer allocation and the fallible region API still report errors.
#if defined(__EMSCRIPTEN__)
constexpr bool kCheckFrameUploadErrors = false;
#else
constexpr bool kCheckFrameUploadErrors = true;
#endif

class GLDevice final : public Device {
public:
#if defined(_WIN32)
    explicit GLDevice(std::unique_ptr<WglWindow> window) : GLDevice(Backend::GL33) {
        window_=std::move(window);
    }
#endif
    explicit GLDevice(Backend flavor) {
        info_.backend = flavor;
        info_.clipDepthZeroToOne = false;
        glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &fragmentSamplerLimit_);
        const char* r = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
#if defined(__ANDROID__)
        initProgramCache(r);
#endif
#if defined(__EMSCRIPTEN__)
        // Browsers mask GL_RENDERER ("WebKit WebGL"). The name GpuTier.h matches needs this extension;
        // without it the masked name stays.
        if (emscripten_webgl_enable_extension(emscripten_webgl_get_current_context(), "WEBGL_debug_renderer_info"))
            if (const char* u = reinterpret_cast<const char*>(glGetString(0x9246 /* UNMASKED_RENDERER_WEBGL */))) r = u;
#endif
        const char* v = reinterpret_cast<const char*>(glGetString(GL_VERSION));
        info_.name = std::string(flavor == Backend::GL33 ? "GL33 " : "GLES3 ") + (r ? r : "?") + " / " + (v ? v : "?");
        glGenVertexArrays(1, &vao_);
        glBindVertexArray(vao_);
        GLint align = 256;
        glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &align);
        uboAlign_ = align > 0 ? size_t(align) : 256;
#if defined(__EMSCRIPTEN__) || defined(__APPLE__)
        glGenBuffers(kMaxUniformSlots, slotUbos_);
#else
        glGenBuffers(1, &ubo_);
        glBindBuffer(GL_UNIFORM_BUFFER, ubo_);
        glBufferData(GL_UNIFORM_BUFFER, kUniformRingSize, nullptr, GL_STREAM_DRAW);
        uboPool_ = flavor == Backend::GLES3;
        if (const char* m = std::getenv("AIVERSE_GL_UBO"); m && *m) uboPool_ = std::strcmp(m, "pool") == 0;
#endif
        // compressed formats: ETC2 is core in ES 3.0 (not in desktop GL 3.3, not guaranteed on WebGL2)
        std::string ext;
        if (flavor == Backend::GL33) {
            GLint count = 0; glGetIntegerv(GL_NUM_EXTENSIONS, &count);
            for (GLint i = 0; i < count; ++i) {
                if (const char* e = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, GLuint(i)))) { ext += e; ext += ' '; }
            }
        } else if (const char* e = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS))) ext = e;
        auto has = [&](const char* name) { return ext.find(name) != std::string::npos; };
#if defined(__EMSCRIPTEN__)
        etc2_ = has("compressed_texture_etc");
#else
        etc2_ = flavor != Backend::GL33 || has("ES3_compatibility");
#endif
        s3tc_ = has("texture_compression_s3tc") || has("compressed_texture_s3tc");
        // WebGL2 requires the distinct WEBGL_compressed_texture_s3tc_srgb
        // extension. Base S3TC support alone is not enough on web/mobile.
        s3tcSrgb_ = flavor == Backend::GL33 || has("s3tc_srgb");
        bptc_ = has("texture_compression_bptc");
        rgtc_ = flavor == Backend::GL33 || has("texture_compression_rgtc");
        if (ext.empty() && flavor == Backend::GL33) s3tc_ = true; // core profiles hide the list; every desktop GPU has DXT
        astc_ = has("texture_compression_astc");
        hdr_ = flavor == Backend::GL33 || has("EXT_color_buffer_float") || has("EXT_color_buffer_half_float");
        resolveBaseVertexDraws(flavor, has);
#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
        compute_.initialize(flavor);
#if !defined(_WIN32)
        if(const char* on=std::getenv("AIVERSE_GLES_GPU_TIMING");on&&std::strcmp(on,"1")==0&&
           flavor==Backend::GLES3&&(" "+ext+" ").find(" GL_EXT_disjoint_timer_query ")!=std::string::npos)
            initGlesTimer();
#endif
#endif
        anisotropy_ = has("texture_filter_anisotropic");
        parallelCompile_ = has("parallel_shader_compile");
#if defined(__EMSCRIPTEN__)
        // Restoring a context disables extensions, even when still advertised.
        const auto ctx = emscripten_webgl_get_current_context();
        anisotropy_ = anisotropy_ && emscripten_webgl_enable_extension(ctx, "EXT_texture_filter_anisotropic");
        parallelCompile_ = parallelCompile_ && emscripten_webgl_enable_extension(ctx, "KHR_parallel_shader_compile");
#endif
        blockingBinds_ = std::getenv("AIVERSE_BLOCKING_SHADERS") != nullptr;
        khrParallel_ = parallelCompile_;
#if defined(__ANDROID__)
        // Without KHR_parallel_shader_compile, worker threads stand in for the driver's background
        // compiler: deferred builds are then skipped at bind until their program is ready, as with KHR.
        if (!khrParallel_) initBuildPool();
        parallelCompile_ = khrParallel_ || buildPool_ != nullptr;
#endif
        if (anisotropy_) {
            GLfloat maxAniso = 1.0f;
            glGetFloatv(kGL_MAX_ANISOTROPY, &maxAniso);
            maxAnisotropy_ = std::max(1.0f, maxAniso);
        }
    }
    bool supportsTextureDimension(TextureDimension dim) const override {
        // Common OpenGL ES 3 / desktop GL 3.3 subset. 1D and cube arrays need
        // platform-specific support; never emulate them as ordinary 2D textures.
        return dim == TextureDimension::Texture2D || dim == TextureDimension::Texture2DArray ||
               dim == TextureDimension::Texture3D || dim == TextureDimension::Cube;
    }
    // Core GL 3.3 / GLES 3 has independent sampler objects, but not native
    // arbitrary subresource texture views. Identity views can still be bound.
    bool supportsTextureViews() const override { return false; }
    // Nonblocking GLsync timeline. Fence placed after the current frame's
    // GPU commands, polled with timeout=0 on the GL/context owner thread.
    uint64_t gpuSubmissionFence() const override {
        return frameActive_ && !gpuTimelineFailed_ ? nextGpuToken_ : 0;
    }
    uint64_t gpuCompletedFence() const override {
        return completedGpuToken_;
    }
    bool gpuHealthy() const override {
#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
        return !gpuTimelineFailed_&&compute_.healthy();
#else
        return !gpuTimelineFailed_;
#endif
    }
    bool waitForSubmittedGpuWork() override {
        activateWindow();
#if defined(__EMSCRIPTEN__)
        // WebGL2 cannot promise a portable synchronous GPU-idle barrier.
        // Retain quarantined textures until an explicit host-safe teardown.
        return false;
#else
        // ONLY at the owner's pre-render pressure point; never every frame.
        drainPendingGlErrors();glFinish();
        if(glGetError()!=GL_NO_ERROR)return false;
        // All previously submitted commands are GPU-complete now.
        for (const auto& entry : gpuFences_) {
            completedGpuToken_ = std::max(completedGpuToken_,entry.first);
            glDeleteSync(entry.second);
        }
        gpuFences_.clear();
        return true;
#endif
    }
    void pollCompletedGpuFences() {
        if(gpuTimelineFailed_)return;
        while (!gpuFences_.empty()) {
            auto& front = gpuFences_.front();
            const GLenum status = glClientWaitSync(front.second, 0, 0);
            if(status==GL_WAIT_FAILED){gpuTimelineFailed_=true;break;}
            if (status != GL_ALREADY_SIGNALED &&
                status != GL_CONDITION_SATISFIED)
                break;
            completedGpuToken_ = front.first;
            glDeleteSync(front.second);
            gpuFences_.pop_front();
        }
    }
    bool supports(PixelFormat f) const override {
        switch (f) {
            case PixelFormat::ETC2_RGB8: case PixelFormat::ETC2_RGBA8:
            case PixelFormat::EAC_R11: return etc2_;
            case PixelFormat::ETC2_RGB8_sRGB:
            case PixelFormat::ETC2_RGBA8_sRGB: return etc2_;
            case PixelFormat::BC1: case PixelFormat::BC3: return s3tc_;
            case PixelFormat::BC1_sRGB: case PixelFormat::BC3_sRGB: return s3tc_ && s3tcSrgb_;
            case PixelFormat::BC4: case PixelFormat::BC5: return rgtc_;
            case PixelFormat::BC7:
            case PixelFormat::BC6H_UFloat:
            case PixelFormat::BC6H_SFloat: case PixelFormat::BC7_sRGB: return bptc_;
            case PixelFormat::ASTC_4x4: case PixelFormat::ASTC_6x6:
            case PixelFormat::ASTC_4x4_sRGB: case PixelFormat::ASTC_6x6_sRGB: return astc_;
            case PixelFormat::RGBA16F: return hdr_;
            default: return true;
        }
    }
    ~GLDevice() override {
#if defined(__ANDROID__)
        buildPool_.reset();   // joins the workers and releases their contexts
#endif
#if defined(_WIN32)
        if(window_ && !window_->activate()) return; // never delete names on a sibling context
#endif
#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
        for(auto& read:computeReads_){if(read.sync)glDeleteSync(read.sync);if(read.staging)glDeleteBuffers(1,&read.staging);}
#endif
        for (auto& read : textureReads_) {
            if (read.fence) glDeleteSync(read.fence);
            if (read.pbo) glDeleteBuffers(1, &read.pbo);
        }
        textureReads_.clear();
        for (const auto& pending : gpuFences_) glDeleteSync(pending.second);
        gpuFences_.clear();
#if !defined(AIVERSE_GL_LOADER) && !defined(__EMSCRIPTEN__)
        for(auto& pending:pixelReads_) {
            if(pending.fence)glDeleteSync(pending.fence);
            if(pending.pbo)glDeleteBuffers(1,&pending.pbo);
        }
        pixelReads_.clear();
#endif
        for(const auto& [token,sync]:retirementFences_) {
            (void)token;
            if(sync)glDeleteSync(sync);
        }
        retirementFences_.clear();
        deletePendingPrograms();
#if defined(__APPLE__) || defined(_WIN32)
        if (queryActive_ || scopeActive_) glEndQuery(GL_TIME_ELAPSED);
        for (const auto& t:timedQueries_) glDeleteQueries(1,&t.query);
        for (const auto& t:scopedQueries_) glDeleteQueries(1,&t.query);
#elif !defined(AIVERSE_GL_LOADER) && !defined(__EMSCRIPTEN__)
        if(glesTimerActive_) endGlesTimer();
        for(const auto& t:glesTimed_)glesDelete_(1,&t.query);
#endif
#if defined(__EMSCRIPTEN__) || defined(__APPLE__)
        glDeleteBuffers(kMaxUniformSlots, slotUbos_);
#else
        glDeleteBuffers(1, &ubo_);
        for (auto& P : uboPools_) {
            if (!P.bufs.empty()) glDeleteBuffers(GLsizei(P.bufs.size()), P.bufs.data());
            if (P.fence) glDeleteSync(P.fence);
        }
#endif
        glDeleteVertexArrays(1, &vao_);
    }

    const DeviceInfo& info() const override { return info_; }
    int hardwareFragmentSamplerLimit() const override { return fragmentSamplerLimit_; }
    std::vector<TextureResourceInfo> textureResources() const override {
        std::vector<TextureResourceInfo> result;
        textures_.each([&](uint32_t id, const GLTexture& tex) {
            if (!tex.id) return;
            TextureResourceInfo item;
            item.handle = {id};
            item.dimension = tex.dimension;
            item.format = tex.fmt;
            item.width = tex.w;
            item.height = tex.h;
            item.depth = tex.dimension == TextureDimension::Texture3D ? tex.depth : 1;
            item.arrayLayers = tex.layers;
            item.mipLevels = tex.levels;
            item.sampleCount = tex.samples;
            item.renderTarget = tex.renderTarget;
            item.storage = tex.storage;
            TextureDesc d;
            d.width = item.width; d.height = item.height; d.depth = item.depth;
            d.arrayLayers = item.arrayLayers; d.dimension = item.dimension;
            d.format = item.format; d.mipLevels = item.mipLevels;
            d.sampleCount = item.sampleCount;
            item.estimatedBytes = estimateTextureFootprint(d);
            result.push_back(item);
        });
        return result;
    }
    const std::string& lastError() const override { return error_; }
    // GL errors are sticky context state: a stale error raised by unrelated
    // code (UI, plugins, an earlier frame) would otherwise be attributed to
    // the next guarded section and fail an upload/allocation that succeeded.
    // Drain the queue before each section that checks glGetError() so the
    // check observes only the section's own calls. Bounded because a lost
    // context may report GL_CONTEXT_LOST indefinitely.
    void drainPendingGlErrors() {
        for (int i = 0; i < 32; ++i) {
            const GLenum e = glGetError();
            if (e == GL_NO_ERROR) return;
            if (e == 0x0507) gpuTimelineFailed_=true; // GL_CONTEXT_LOST
            if (!loggedStaleGlError_) {
                loggedStaleGlError_ = true;
                std::fprintf(stderr, "GL: discarded stale error 0x%04X raised outside the RHI\n",
                             static_cast<unsigned>(e));
            }
        }
    }
    bool waitIdle() override {
        activateWindow();
        drainPendingGlErrors();
        glFinish();
        return glGetError()==GL_NO_ERROR;
    }
    uint64_t frameSerial() const override {
#if defined(__EMSCRIPTEN__) || defined(AIVERSE_GL_LOADER)
        return 0; // native readback/fenced frame identity not implemented
#else
        return frameActive_ ? frameSerial_ : 0;
#endif
    }

    // ---------- buffers ----------
    size_t nativeBufferBytes(size_t logical)const{
#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
        // ES link reflection can require a 16-byte minimum SSBO block even
        // for one uint/uint2. Preserve logical extents for producer checks.
        if(compute_.supports())return std::max<size_t>(16,logical);
#endif
        return logical;
    }
    BufferHandle createBuffer(const BufferDesc& d) override {
        activateWindow();
        if(!d.size||d.size>size_t(std::numeric_limits<GLsizeiptr>::max()))return {};
        drainPendingGlErrors();
        GLBuffer b;
        b.target = d.type == BufferType::Index ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER;
        b.size = d.size; b.usage = d.usage;
        glGenBuffers(1, &b.id);
        if(!b.id)return {};
        glBindBuffer(b.target, b.id);
        if (b.target == GL_ELEMENT_ARRAY_BUFFER) { gl_.elementKnown = true; gl_.elementBuffer = b.id; }
        const size_t physical=nativeBufferBytes(d.size);
#if defined(__ANDROID__)
        if (d.vertexPlanes && d.data && d.type == BufferType::Vertex &&
            d.usage == Usage::Immutable && d.vertexPlanes->valid(d.size)) {
            glBufferData(b.target, GLsizeiptr(physical), nullptr, GL_STATIC_DRAW);
            if (glGetError() == GL_NO_ERROR) {
                if (void* dst = glMapBufferRange(b.target, 0, GLsizeiptr(d.size),
                                                 GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT)) {
                    d.vertexPlanes->pack(dst, d.data, d.size);
                    if (glUnmapBuffer(b.target) && glGetError() == GL_NO_ERROR) {
                        b.planes = d.vertexPlanes;
                        attribsDirty_ = true;
                        return {buffers_.add(b)};
                    }
                }
            }
            // Mapping is optional. Recreate conventional storage on failure.
            drainPendingGlErrors();
        }
#endif
        glBufferData(b.target, GLsizeiptr(physical),physical==d.size?d.data:nullptr,
                     d.usage == Usage::Dynamic ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
        if(physical!=d.size&&d.data)glBufferSubData(b.target,0,GLsizeiptr(d.size),d.data);
        attribsDirty_ = true;
        if(glGetError()!=GL_NO_ERROR){glDeleteBuffers(1,&b.id);gl_.elementKnown=false;error_="GL buffer allocation failed";return {};}
        return {buffers_.add(b)};
    }
    void updateBuffer(BufferHandle h, const void* data, size_t size, size_t offset) override {
        activateWindow();
        auto* b = buffers_.get(h.id);
        if (!b||!data||!size||offset>SIZE_MAX-size||offset+size>size_t(std::numeric_limits<GLsizeiptr>::max())/2) return;
#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
        compute_.forgetBuffer(b->id);
#endif
        glBindBuffer(b->target, b->id);
        if (b->target == GL_ELEMENT_ARRAY_BUFFER) { gl_.elementKnown = true; gl_.elementBuffer = b->id; }
        if (offset + size > b->size) {
            b->size = (offset + size) * 3 / 2;
            glBufferData(b->target, GLsizeiptr(nativeBufferBytes(b->size)), nullptr, GL_DYNAMIC_DRAW);
        } else if (offset == 0 && b->usage == Usage::Dynamic) {
            glBufferData(b->target, GLsizeiptr(nativeBufferBytes(b->size)), nullptr, GL_DYNAMIC_DRAW); // orphan
        }
        glBufferSubData(b->target, GLintptr(offset), GLsizeiptr(size), data);
        attribsDirty_ = true;
    }
    bool bufferInfo(BufferHandle h, BufferInfo& out) const override {
        const auto* b = buffers_.get(h.id);
        if (!b) return false;
        out = {b->size,1};
#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
        out.computeStorageBindable=compute_.bindable(nativeBufferBytes(b->size));
#endif
        return true;
    }
    void destroyBuffer(BufferHandle h) override {
        activateWindow();
        if (auto* b = buffers_.get(h.id)) {
#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
            compute_.forgetBuffer(b->id);
#endif
            glDeleteBuffers(1, &b->id); buffers_.remove(h.id);
            gl_.elementKnown = false; attribsDirty_ = true; // GL may reuse the name
        }
    }

#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
    bool supportsCompute()const override{return compute_.supports()&&gpuHealthy();}
    bool supportsStorageTexture(PixelFormat format,TextureDimension dimension)const override{
        return gpuHealthy()&&hdr_&&compute_.imageOutput()&&format==PixelFormat::RGBA16F&&dimension==TextureDimension::Texture2D;
    }
    bool supportsGlesComputeResources(uint32_t b,uint32_t t)const override{return gpuHealthy()&&compute_.resources(b,t);}
    bool supportsStorageUniformCompute(uint32_t slots)const override{
        // Native contiguous StorageUniforms contract, binding 8 reserved.
        return slots==9&&supportsGlesComputeResources(slots-1,0);
    }
    ComputeHandle createCompute(const ComputeDesc& d)override{
        if(!supportsCompute()||inPass_)return {};
        return compute_.create(d,error_);
    }
    void destroyCompute(ComputeHandle h)override{compute_.destroy(h);}
    bool beginCompute(ComputeHandle h)override{
        return frameActive_&&!inPass_&&gpuHealthy()&&compute_.begin(h);
    }
    void setComputeBuffer(int slot,BufferHandle h)override{
        const auto* b=buffers_.get(h.id);compute_.buffer(slot,b?b->id:0,b?nativeBufferBytes(b->size):0);
    }
    void setComputeTexture(int slot,TextureHandle h)override{
        const auto* t=textures_.get(h.id);
        compute_.texture(slot,t&&!t->renderbuffer&&!t->compare&&t->target==GL_TEXTURE_2D?t->id:0);
    }
    bool bindComputeStorageTexture(int slot,TextureHandle h)override{
        const auto* t=textures_.get(h.id);
        return compute_.image(slot,t&&t->storage&&t->fmt==PixelFormat::RGBA16F&&t->target==GL_TEXTURE_2D&&t->levels==1&&t->samples==1?t->id:0);
    }
    void setComputeUniforms(const void* p,size_t bytes)override{compute_.uniforms(p,bytes);}
    bool dispatchChecked(uint32_t x,uint32_t y=1)override{
        if(!frameActive_||inPass_||!gpuHealthy())return false;
        return compute_.run(x,y,error_);
    }
    void dispatch(uint32_t x,uint32_t y=1)override{(void)dispatchChecked(x,y);}
    bool computeDispatchSucceeded()const override{return compute_.succeeded();}
    void endCompute()override{
        if(!compute_.active())return;
        compute_.end();currentProgram_=0;pipelineId_=0;invalidateGlState();
    }
    bool updateStorageBufferChecked(BufferHandle h,const void* p,size_t bytes,size_t offset=0)override{
        const auto* b=buffers_.get(h.id);
        if(!frameActive_||inPass_||compute_.active()||!gpuHealthy()||!b||!p||!bytes||
           !compute_.bindable(b->size)||offset>b->size||bytes>b->size-offset)return false;
        drainPendingGlErrors();
        glBindBuffer(GL_COPY_WRITE_BUFFER,b->id);
        glBufferSubData(GL_COPY_WRITE_BUFFER,GLintptr(offset),GLsizeiptr(bytes),p);
        glBindBuffer(GL_COPY_WRITE_BUFFER,0);
        return glGetError()==GL_NO_ERROR;
    }
    bool supportsStorageBufferCopy()const override{return supportsCompute();}
    bool copyStorageBufferChecked(BufferHandle from,BufferHandle to,size_t bytes,size_t src=0,size_t dst=0)override{
        const auto* a=buffers_.get(from.id);const auto* b=buffers_.get(to.id);
        if(!frameActive_||inPass_||compute_.active()||!supportsCompute()||!a||!b||a->id==b->id||
           !bytes||!compute_.bindable(a->size)||!compute_.bindable(b->size)||
           src>a->size||bytes>a->size-src||dst>b->size||bytes>b->size-dst)return false;
        drainPendingGlErrors();compute_.memoryBarrier();
        glBindBuffer(GL_COPY_READ_BUFFER,a->id);glBindBuffer(GL_COPY_WRITE_BUFFER,b->id);
        glCopyBufferSubData(GL_COPY_READ_BUFFER,GL_COPY_WRITE_BUFFER,GLintptr(src),GLintptr(dst),GLsizeiptr(bytes));
        glBindBuffer(GL_COPY_READ_BUFFER,0);glBindBuffer(GL_COPY_WRITE_BUFFER,0);compute_.memoryBarrier();
        return glGetError()==GL_NO_ERROR;
    }
    // GPU-only Storage buffer -> ordinary RGBA8 / RGBA16F / RGBA32F 2D texture (level 0, no mip generation) through
    // GL_PIXEL_UNPACK_BUFFER. Same contract as the Vulkan / Metal copies: inside a frame, outside passes and compute.
    bool supportsStorageBufferTextureCopy()const override{return supportsCompute();}
    bool copyStorageBufferToTexture2D(BufferHandle from,TextureHandle to,const BufferTextureCopy2D& copy)override{
        const auto* src=buffers_.get(from.id);const auto* t=textures_.get(to.id);
        const size_t bpp=t&&t->fmt==PixelFormat::RGBA16F?8u:t&&t->fmt==PixelFormat::RGBA32F?16u:4u;
        if(!frameActive_||inPass_||compute_.active()||!supportsCompute()||!src||!t||copy.generateMipmaps||
           t->renderbuffer||t->compressed||t->renderTarget||t->storage||t->compare||t->target!=GL_TEXTURE_2D||
           t->dimension!=TextureDimension::Texture2D||t->levels!=1||t->samples!=1||
           (t->fmt!=PixelFormat::RGBA8&&t->fmt!=PixelFormat::RGBA8_sRGB&&t->fmt!=PixelFormat::RGBA16F&&t->fmt!=PixelFormat::RGBA32F)||
           !validBufferTextureCopy2D(copy,src->size,t->w,t->h,bpp)){
            error_="GL: rejected storage buffer to RGBA texture copy";return false;
        }
        constexpr GLenum kUnpackBuffer=0x88EC,kUnpackBufferBinding=0x88EF,kTextureBinding2D=0x8069,kRowLength=0x0CF2;
        constexpr GLenum kHalfFloat=0x140B;
        const GLenum type=bpp==16?GL_FLOAT:bpp==8?kHalfFloat:GL_UNSIGNED_BYTE;
        drainPendingGlErrors();compute_.memoryBarrier();   // shader writes -> pixel unpack
        invalidateTextureUnits();
        GLint previousBinding=0,previousUnpack=0,previousAlignment=4,previousRow=0;
        glGetIntegerv(kTextureBinding2D,&previousBinding);glGetIntegerv(kUnpackBufferBinding,&previousUnpack);
        glGetIntegerv(GL_UNPACK_ALIGNMENT,&previousAlignment);glGetIntegerv(kRowLength,&previousRow);
        glBindBuffer(kUnpackBuffer,src->id);glBindTexture(GL_TEXTURE_2D,t->id);
        glPixelStorei(GL_UNPACK_ALIGNMENT,4);glPixelStorei(kRowLength,GLint(copy.rowPitchBytes/bpp));
        glTexSubImage2D(GL_TEXTURE_2D,0,0,0,copy.width,copy.height,GL_RGBA,type,reinterpret_cast<const void*>(copy.sourceOffset));
        glPixelStorei(kRowLength,previousRow);glPixelStorei(GL_UNPACK_ALIGNMENT,previousAlignment);
        glBindTexture(GL_TEXTURE_2D,GLuint(previousBinding));glBindBuffer(kUnpackBuffer,GLuint(previousUnpack));
        if(glGetError()!=GL_NO_ERROR){error_="GL: storage buffer to texture copy failed";return false;}
        return true;
    }
    // Diagnostic only, outside active frames. Mapping may block; normal
    // quality feedback uses the bounded asynchronous path below.
    bool readBuffer(BufferHandle h,void* out,size_t bytes)override{
        const auto* b=buffers_.get(h.id);
        if(frameActive_||inPass_||compute_.active()||!supportsCompute()||!b||!out||!bytes||bytes>b->size)return false;
        drainPendingGlErrors();compute_.memoryBarrier();
        glBindBuffer(GL_COPY_READ_BUFFER,b->id);
        const auto* data=glMapBufferRange(GL_COPY_READ_BUFFER,0,GLsizeiptr(bytes),GL_MAP_READ_BIT);
        bool ok=false;if(data){std::memcpy(out,data,bytes);ok=glUnmapBuffer(GL_COPY_READ_BUFFER)==GL_TRUE;}
        glBindBuffer(GL_COPY_READ_BUFFER,0);return ok&&glGetError()==GL_NO_ERROR;
    }
    bool readBufferAsync(BufferHandle h,size_t bytes,BufferReadFn callback)override{
        const auto* b=buffers_.get(h.id);
        if(!frameActive_||inPass_||compute_.active()||!supportsCompute()||!b||!callback||
           !bytes||bytes>b->size||bytes>65536||computeReads_.size()>=3)return false;
        auto& budget=transientGpuBudget();if(!budget.reserve(bytes))return false;
        drainPendingGlErrors();
        GLuint staging=0;glGenBuffers(1,&staging);
        if(!staging){budget.retire(bytes,0);return false;}
        glBindBuffer(GL_COPY_WRITE_BUFFER,staging);glBufferData(GL_COPY_WRITE_BUFFER,GLsizeiptr(bytes),nullptr,GL_STREAM_READ);
        glBindBuffer(GL_COPY_READ_BUFFER,b->id);compute_.memoryBarrier();
        glCopyBufferSubData(GL_COPY_READ_BUFFER,GL_COPY_WRITE_BUFFER,0,0,GLsizeiptr(bytes));
        glBindBuffer(GL_COPY_READ_BUFFER,0);glBindBuffer(GL_COPY_WRITE_BUFFER,0);
        const bool ok=glGetError()==GL_NO_ERROR;
        GLsync sync=ok?glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0):nullptr;
        if(!sync){glDeleteBuffers(1,&staging);budget.retire(bytes,gpuSubmissionFence());return false;}
        try{computeReads_.push_back({staging,sync,bytes,std::move(callback)});}
        catch(...){glDeleteSync(sync);glDeleteBuffers(1,&staging);budget.retire(bytes,gpuSubmissionFence());return false;}
        glFlush();return true;
    }
    void deliverComputeReads(){
        for(size_t i=0;i<computeReads_.size();){
            auto& r=computeReads_[i];const GLenum status=glClientWaitSync(r.sync,0,0);
            if(status==GL_TIMEOUT_EXPIRED){++i;continue;}
            if(status!=GL_ALREADY_SIGNALED&&status!=GL_CONDITION_SATISFIED){
                // Failed fence is not completion. Keep staging quarantined.
                compute_.fail();++i;continue;
            }
            std::vector<uint8_t> data;
            try{data.resize(r.bytes);}catch(...){}
            if(!data.empty()){
                drainPendingGlErrors();glBindBuffer(GL_COPY_READ_BUFFER,r.staging);
                const auto* p=glMapBufferRange(GL_COPY_READ_BUFFER,0,GLsizeiptr(r.bytes),GL_MAP_READ_BIT);
                if(p){std::memcpy(data.data(),p,r.bytes);if(glUnmapBuffer(GL_COPY_READ_BUFFER)!=GL_TRUE)data.clear();}
                else data.clear();
                glBindBuffer(GL_COPY_READ_BUFFER,0);if(glGetError()!=GL_NO_ERROR)data.clear();
            }
            auto callback=std::move(r.callback);
            glDeleteSync(r.sync);glDeleteBuffers(1,&r.staging);transientGpuBudget().retire(r.bytes,0);
            computeReads_.erase(computeReads_.begin()+i);
            if(callback)callback(std::move(data));
        }
    }
#endif

    // ---------- textures ----------
    // Native ES3 / GL3.3 dimension support. Keep the existing Texture2D path below
    // unchanged; non-2D targets are sampled through matching GLSL sampler types.
    TextureHandle createDimensionalTexture(const TextureDesc& d) {
        invalidateTextureUnits(); // binds through the active unit
        if (!supportsTextureDimension(d.dimension) || d.storage || d.sampleCount != 1 ||
            (d.dimension == TextureDimension::Texture3D && d.format == PixelFormat::Depth) ||
            (d.format == PixelFormat::Depth && d.data)) {
            error_ = "GL: texture dimension or usage unsupported"; return {};
        }
        if (d.format == PixelFormat::RGBA16F && !hdr_) { error_ = "GL: HDR textures unsupported"; return {}; }
        if (d.renderTarget && isExtendedDataTextureFormat(d.format)) {
            error_ = "GL: typed R/RG render targets are not wired into the pipeline";
            return {};
        }
        if (isCompressedTextureFormat(d.format) && !supports(d.format)) {
            error_ = "GL: compressed texture not supported by this GPU"; return {};
        }
        const GLenum target = d.dimension == TextureDimension::Texture3D ? GL_TEXTURE_3D :
                              d.dimension == TextureDimension::Texture2DArray ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_CUBE_MAP;
        const GLenum compressed = compressedEnum(d.format);
        if (compressed && (!supports(d.format) || !d.levelData || !d.levelSize || d.levelCount < 1 ||
            d.dimension == TextureDimension::Texture3D)) {
            error_ = "GL: compressed arrays/cubes require complete block payloads"; return {};
        }
        const int z = d.dimension == TextureDimension::Texture3D ? d.depth : d.arrayLayers;
        const bool autoMips = d.mipmaps && !compressed &&
                              d.format != PixelFormat::RGBA16F &&
                              !needsNearestFloatFilter(d.format) &&
                              !isExtendedDataTextureFormat(d.format);
        const int levels = compressed ? d.levelCount : d.mipLevels > 0 ? d.mipLevels :
                           autoMips ? maxTextureMipLevels(d.width, d.height, d.depth) : 1;
        const GLenum internal = uncompressedInternal(d.format);
        const GLenum format = uncompressedExternal(d.format);
        const GLenum type = uncompressedType(d.format);
        drainPendingGlErrors();
        const size_t bpp = size_t(uncompressedTexturePixelBytes(d.format));
        // GLES3/WebGL2 share pixel-unpack state across all upload paths.
        // GL_PIXEL_UNPACK_BUFFER changes host pointers into byte offsets;
        // UNPACK_SKIP_* can shift even one-row uploads. Scope every state
        // mutation, including error returns and missing compressed payloads.
        struct ScopedUnpack {
            GLenum target;
            GLenum bindingQuery;
            GLint texture=0,pbo=0,alignment=4,rowLength=0,
                  imageHeight=0,skipPixels=0,skipRows=0,skipImages=0;
            enum : GLenum {
                kPbo=0x88EC,kPboBinding=0x88EF,
                kRowLength=0x0CF2,kImageHeight=0x806E,
                kSkipPixels=0x0CF4,kSkipRows=0x0CF3,kSkipImages=0x806D
            };
            explicit ScopedUnpack(GLenum t):target(t),
              bindingQuery(t==GL_TEXTURE_3D?0x806A:
                           t==GL_TEXTURE_CUBE_MAP?0x8514:0x8C1D) {
                glGetIntegerv(bindingQuery,&texture);
                glGetIntegerv(kPboBinding,&pbo);
                glGetIntegerv(GL_UNPACK_ALIGNMENT,&alignment);
                glGetIntegerv(kRowLength,&rowLength);
                glGetIntegerv(kImageHeight,&imageHeight);
                glGetIntegerv(kSkipPixels,&skipPixels);
                glGetIntegerv(kSkipRows,&skipRows);
                glGetIntegerv(kSkipImages,&skipImages);
                glBindBuffer(kPbo,0);
                glPixelStorei(GL_UNPACK_ALIGNMENT,1);
                glPixelStorei(kRowLength,0);
                glPixelStorei(kImageHeight,0);
                glPixelStorei(kSkipPixels,0);
                glPixelStorei(kSkipRows,0);
                glPixelStorei(kSkipImages,0);
            }
            ~ScopedUnpack() {
                glBindTexture(target,GLuint(texture));
                glBindBuffer(kPbo,GLuint(pbo));
                glPixelStorei(GL_UNPACK_ALIGNMENT,alignment);
                glPixelStorei(kRowLength,rowLength);
                glPixelStorei(kImageHeight,imageHeight);
                glPixelStorei(kSkipPixels,skipPixels);
                glPixelStorei(kSkipRows,skipRows);
                glPixelStorei(kSkipImages,skipImages);
            }
        } scopedUnpack(target);
        GLTexture t;
        t.fmt = d.format; t.dimension = d.dimension; t.target = target;
        t.w = d.width; t.h = d.height; t.depth = d.depth; t.layers = d.arrayLayers;
        t.levels = levels; t.mips = autoMips; t.compressed = compressed != 0;
        t.renderTarget = d.renderTarget || d.format == PixelFormat::Depth;t.compare=d.compare;
        glGenTextures(1, &t.id);
        if (!t.id) { error_ = "GL: texture allocation failed"; return {}; }
        glBindTexture(target, t.id);
        for (int l = 0; l < levels; ++l) {
            const int w = std::max(1, d.width >> l), h = std::max(1, d.height >> l);
            const int slices = d.dimension == TextureDimension::Texture3D ? std::max(1, d.depth >> l) : z;
            const size_t faceBytes = size_t(w) * size_t(h) * bpp;
            if (compressed) {
                if (!d.levelData[l]) { glDeleteTextures(1, &t.id); error_ = "GL: missing mip payload"; return {}; }
                if (d.dimension == TextureDimension::Cube) {
                    if (d.levelSize[l] % 6 != 0) { glDeleteTextures(1, &t.id); error_="GL: bad cube payload"; return {}; }
                    const size_t one = d.levelSize[l] / 6;
                    const auto* src = static_cast<const uint8_t*>(d.levelData[l]);
                    for (int face = 0; face < 6; ++face)
                        glCompressedTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + GLenum(face),
                          l, compressed, w, h, 0, GLsizei(one), src + size_t(face) * one);
                } else {
                    glCompressedTexImage3D(target, l, compressed, w, h, slices, 0,
                                           GLsizei(d.levelSize[l]), d.levelData[l]);
                }
            } else if (d.dimension == TextureDimension::Cube) {
                const auto* src = static_cast<const uint8_t*>(d.data);
                for (int face = 0; face < 6; ++face)
                    glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + GLenum(face), l,
                        GLint(internal), w, h, 0, format, type,
                        l == 0 && src ? src + size_t(face) * faceBytes : nullptr);
            } else {
                glTexImage3D(target, l, GLint(internal), w, h, slices, 0, format, type, l == 0 ? d.data : nullptr);
            }
        }
        glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, levels - 1);
        const bool linear = d.filter == Filter::Linear && !needsNearestFloatFilter(d.format);
        glTexParameteri(target, GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(target, GL_TEXTURE_MIN_FILTER, levels > 1 ?
            (linear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST) :
            (linear ? GL_LINEAR : GL_NEAREST));
        const GLint wrap = d.repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE;
        glTexParameteri(target, GL_TEXTURE_WRAP_S, wrap);
        glTexParameteri(target, GL_TEXTURE_WRAP_T, wrap);
        glTexParameteri(target, GL_TEXTURE_WRAP_R, wrap);
        if (d.format == PixelFormat::Depth && d.compare) {
            glTexParameteri(target, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
            glTexParameteri(target, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
        }
        if (autoMips && d.data && levels > 1) glGenerateMipmap(target);
        if (glGetError() != GL_NO_ERROR) {
            glDeleteTextures(1, &t.id); error_ = "GL: unsupported dimensional texture allocation"; return {};
        }
        return {textures_.add(t)};
    }

    TextureHandle createTexture(const TextureDesc& d) override {
        activateWindow();
        invalidateTextureUnits(); // binds through the active unit
        if (const TextureDescError e = validateTextureDesc(d); e != TextureDescError::None) {
            error_ = textureDescErrorString(e); return {};
        }
        if (d.dimension != TextureDimension::Texture2D)
            return createDimensionalTexture(d);
        if (d.sampleCount > 1) {
            // GLES3/WebGL2 lack a portable multisample sampled texture target.
            // Store MSAA render attachments in renderbuffers; resolve into
            // single-sample TextureHandle resources at endPass().
            if (d.format != PixelFormat::Depth && d.format != PixelFormat::RGBA8 &&
                d.format != PixelFormat::RGBA8_sRGB &&
                (d.format != PixelFormat::RGBA16F || !hdr_)) {
                error_ = "GL: unsupported multisample attachment format";
                return {};
            }
            drainPendingGlErrors();
            GLint maxSamples = 0;
            glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
            if (d.sampleCount > maxSamples) {
                error_ = "GL: requested multisample count exceeds device limit";
                return {};
            }
            GLuint rb = 0;
            glGenRenderbuffers(1, &rb);
            if (!rb) { error_ = "GL: multisample renderbuffer allocation failed"; return {}; }
            glBindRenderbuffer(GL_RENDERBUFFER, rb);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, GLsizei(d.sampleCount),
                                             uncompressedInternal(d.format),
                                             d.width, d.height);
            glBindRenderbuffer(GL_RENDERBUFFER, 0);
            if (glGetError() != GL_NO_ERROR) {
                glDeleteRenderbuffers(1, &rb);
                error_ = "GL: multisample renderbuffer storage failed";
                return {};
            }
            GLTexture t;
            t.id = rb; t.fmt = d.format; t.w = d.width; t.h = d.height;
            t.samples = d.sampleCount; t.renderTarget = true; t.renderbuffer = true;
            return {textures_.add(t)};
        }
        if (d.storage&&(!supportsStorageTexture(d.format,d.dimension)||d.sampleCount!=1||d.compare||
                         d.mipmaps||d.mipLevels>1||d.levelCount||d.data||!d.renderTarget)) {
            error_ = "GL: unsupported storage image descriptor";return {};
        }
        if (d.format == PixelFormat::RGBA16F && !hdr_) { error_ = "RGBA16F rendering unsupported"; return {}; }
        if (d.renderTarget && isExtendedDataTextureFormat(d.format)) {
            error_ = "GL: typed R/RG render targets unsupported by current pipelines";
            return {};
        }
        if (isCompressedTextureFormat(d.format) &&
            (!compressedEnum(d.format) || !supports(d.format))) {
            error_ = "GL: requested compressed pixel format unsupported";
            return {};
        }
        drainPendingGlErrors();
        // Legacy Texture2D and compressed uploads also consume CPU pointers.
        // Inherit no pixel-unpack/PBO state from previous render systems.
        struct Scoped2DUnpack {
            enum : GLenum {
                Pbo=0x88EC,PboBinding=0x88EF,TextureBinding=0x8069,
                RowLength=0x0CF2,ImageHeight=0x806E,SkipPixels=0x0CF4,
                SkipRows=0x0CF3,SkipImages=0x806D
            };
            GLint texture=0,pbo=0,align=4,row=0,image=0,pixels=0,rows=0,images=0;
            Scoped2DUnpack() {
                glGetIntegerv(TextureBinding,&texture);
                glGetIntegerv(PboBinding,&pbo);
                glGetIntegerv(GL_UNPACK_ALIGNMENT,&align);
                glGetIntegerv(RowLength,&row);
                glGetIntegerv(ImageHeight,&image);
                glGetIntegerv(SkipPixels,&pixels);
                glGetIntegerv(SkipRows,&rows);
                glGetIntegerv(SkipImages,&images);
                glBindBuffer(Pbo,0);
                glPixelStorei(GL_UNPACK_ALIGNMENT,1);
                glPixelStorei(RowLength,0);
                glPixelStorei(ImageHeight,0);
                glPixelStorei(SkipPixels,0);
                glPixelStorei(SkipRows,0);
                glPixelStorei(SkipImages,0);
            }
            ~Scoped2DUnpack() {
                glBindTexture(GL_TEXTURE_2D,GLuint(texture));
                glBindBuffer(Pbo,GLuint(pbo));
                glPixelStorei(GL_UNPACK_ALIGNMENT,align);
                glPixelStorei(RowLength,row);
                glPixelStorei(ImageHeight,image);
                glPixelStorei(SkipPixels,pixels);
                glPixelStorei(SkipRows,rows);
                glPixelStorei(SkipImages,images);
            }
        } scopedUnpack;
        GLTexture t; t.fmt = d.format; t.w = d.width; t.h = d.height;t.compare=d.compare;t.storage=d.storage;
        t.renderTarget = d.renderTarget || d.format == PixelFormat::Depth;
        t.mips = d.levelCount==0 && d.mipmaps && d.format != PixelFormat::Depth &&
                 d.format != PixelFormat::RGBA16F &&
                 !needsNearestFloatFilter(d.format) &&
                 !isExtendedDataTextureFormat(d.format) && !d.renderTarget;
        t.compressed = compressedEnum(d.format) != 0;
        t.levels = d.levelCount>0 ? d.levelCount :
                   d.mipLevels > 0 ? d.mipLevels :
                   t.mips ? maxTextureMipLevels(d.width, d.height) : 1;
        // Authored uncompressed levels must actually be uploaded. In
        // particular the ray alpha provenance may refer to this exact chain.
        if(!t.compressed&&d.levelCount>0){
            const int bpp=uncompressedTexturePixelBytes(d.format);
            if(bpp<=0||!d.levelData||!d.levelSize||d.data||d.mipmaps||d.renderTarget||d.format==PixelFormat::Depth){
                error_="GL: invalid explicit uncompressed mip chain";return {};
            }
            for(int i=0;i<d.levelCount;++i){
                const uint64_t bytes=uint64_t(std::max(1,d.width>>i))*std::max(1,d.height>>i)*uint64_t(bpp);
                if(!d.levelData[i]||bytes>d.levelSize[i]){error_="GL: truncated uncompressed mip chain";return {};}
            }
        }
        glGenTextures(1, &t.id);
        if (!t.id) { error_ = "GL: texture allocation returned zero name"; return {}; }
        glBindTexture(GL_TEXTURE_2D, t.id);
        if (const GLenum ce = compressedEnum(d.format)) {
            if (!d.levelData || !d.levelSize || d.levelCount < 1) {
                glDeleteTextures(1,&t.id);
                error_ = "GL: compressed 2D texture needs complete mip payloads";
                return {};
            }
            for (int l = 0; l < d.levelCount; ++l) {
                if (!d.levelData[l] || d.levelSize[l] > size_t(std::numeric_limits<GLsizei>::max())) {
                    glDeleteTextures(1,&t.id);
                    error_ = "GL: compressed 2D mip payload missing or too large";
                    return {};
                }
                glCompressedTexImage2D(GL_TEXTURE_2D, l, ce, std::max(1, d.width >> l), std::max(1, d.height >> l), 0,
                                       GLsizei(d.levelSize[l]), d.levelData[l]);
            }
            t.mips = false;
            const GLint mf = d.levelCount > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR;
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, std::max(0, d.levelCount - 1));
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, d.filter == Filter::Linear ? mf : GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, d.filter == Filter::Linear ? GL_LINEAR : GL_NEAREST);
            GLint wrap = d.repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE;
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
            if (glGetError()!=GL_NO_ERROR) {
                glDeleteTextures(1,&t.id);
                error_="GL: compressed 2D texture upload failed";
                return {};
            }
            return {textures_.add(t)};
        }
        if(d.storage){
#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
            // ES image bindings require immutable storage. The only admitted
            // format is single-level RGBA16F, also validated as a render target.
            glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA16F,d.width,d.height);
#else
            glDeleteTextures(1,&t.id);return {};
#endif
        }else if (d.format == PixelFormat::Depth) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, d.width, d.height, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
            if (d.compare) {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
            }
        } else {
            glTexImage2D(GL_TEXTURE_2D, 0, GLint(uncompressedInternal(d.format)),
                         d.width, d.height, 0, uncompressedExternal(d.format),
                         uncompressedType(d.format), d.levelCount>0?d.levelData[0]:d.data);
        }
        // Explicit mip allocations are independent from automatic mip generation.
        // Every allocated subresource must exist before attaching a nonzero mip to an FBO.
        if (!t.compressed && t.levels > 1) {
            const GLenum internal = uncompressedInternal(d.format);
            const GLenum format = uncompressedExternal(d.format);
            const GLenum type = uncompressedType(d.format);
            for (int mip = 1; mip < t.levels; ++mip)
                glTexImage2D(GL_TEXTURE_2D, mip, GLint(internal),
                             std::max(1,d.width >> mip), std::max(1,d.height >> mip),
                             0, format, type, d.levelCount>0?d.levelData[mip]:nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, t.levels - 1);
        }
        GLint f = d.filter == Filter::Linear && !needsNearestFloatFilter(d.format) ? GL_LINEAR : GL_NEAREST; // float32 textures may not be linearly filterable on ES3
        if (t.mips && d.data) glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, t.levels > 1 ?
                        (f == GL_LINEAR ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST) : f);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
        if (d.format == PixelFormat::RGBA16F && d.renderTarget) {
            GLint oldDraw=0, oldRead=0;
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &oldDraw); glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &oldRead);
            GLuint probe=0; glGenFramebuffers(1,&probe); glBindFramebuffer(GL_FRAMEBUFFER,probe);
            glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,t.id,0);
            const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER,GLuint(oldDraw)); glBindFramebuffer(GL_READ_FRAMEBUFFER,GLuint(oldRead)); glDeleteFramebuffers(1,&probe);
            if (!complete) { glDeleteTextures(1,&t.id); error_="RGBA16F framebuffer allocation failed"; return {}; }
        }
        GLint wrap = d.repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
        if(glGetError()!=GL_NO_ERROR){glDeleteTextures(1,&t.id);error_="GL: uncompressed texture upload failed";return {};}
        return {textures_.add(t)};
    }
    void updateTexture(TextureHandle h, int x, int y, int w, int hh, const void* pixels, int rowPitch) override {
        activateWindow();
        // Route the legacy void API through the validated, state-isolated
        // subresource uploader. Invalid requests become fail-closed and can
        // be diagnosed via lastError(), rather than corrupting shared GL state.
        TextureUploadDesc upload;
        upload.x=x;upload.y=y;upload.width=w;upload.height=hh;
        upload.rowPitchBytes=rowPitch;upload.data=pixels;
        if (!uploadRegion(h,upload,kCheckFrameUploadErrors) && error_.empty())
            error_="GL: legacy Texture2D upload rejected";
    }
    bool updateTextureRegion(TextureHandle h, const TextureUploadDesc& u) override {
        activateWindow();
        return uploadRegion(h,u,true);
    }
    bool uploadRegion(TextureHandle h, const TextureUploadDesc& u, bool checked) {
        invalidateTextureUnits(); // binds through the active unit
        auto* t = textures_.get(h.id);
        if (!t || !u.data || t->renderbuffer || t->compressed || t->fmt == PixelFormat::Depth ||
            u.mipLevel < 0 || u.mipLevel >= t->levels || u.arrayLayer < 0 ||
            u.x < 0 || u.y < 0 || u.z < 0 || u.width < 1 || u.height < 1 || u.depth < 1)
            return false;
        const int mw = std::max(1, t->w >> u.mipLevel), mh = std::max(1, t->h >> u.mipLevel);
        const int md = t->dimension == TextureDimension::Texture3D ?
                       std::max(1, t->depth >> u.mipLevel) : 1;
        if (u.x > mw - u.width || u.y > mh - u.height || u.z > md - u.depth ||
            (t->dimension != TextureDimension::Texture3D && (u.z != 0 || u.depth != 1)) ||
            (t->dimension == TextureDimension::Texture2D && u.arrayLayer != 0) ||
            (t->dimension == TextureDimension::Cube && u.arrayLayer >= 6) ||
            (t->dimension == TextureDimension::Texture2DArray && u.arrayLayer >= t->layers))
            return false;
        const int bpp = uncompressedTexturePixelBytes(t->fmt);
        if (bpp < 1 || u.width > std::numeric_limits<int>::max() / bpp ||
            u.rowPitchBytes < u.width * bpp ||
            u.height > std::numeric_limits<int>::max() / u.rowPitchBytes)
            return false;
        const int minImagePitch = u.rowPitchBytes * u.height;
        const int imagePitch = u.slicePitchBytes > 0 ? u.slicePitchBytes : minImagePitch;
        if (imagePitch < minImagePitch) return false;
        const GLenum format = uncompressedExternal(t->fmt);
        const GLenum type = uncompressedType(t->fmt);
        // GLES3/WebGL2 expose UNPACK_ALIGNMENT as shared context state.
        // Preserve it so this streaming upload cannot corrupt later texture
        // uploads performed by unrelated render/material systems.
        // The active texture unit is caller-owned. Preserve its binding,
        // as well as PBO state: with GL_PIXEL_UNPACK_BUFFER bound, the source
        // argument of glTexSubImage* is an OFFSET, not a CPU pointer.
        constexpr GLenum kUnpackBuffer = 0x88EC;
        constexpr GLenum kUnpackBufferBinding = 0x88EF;
        constexpr GLenum kTextureBinding2D = 0x8069;
        constexpr GLenum kTextureBinding3D = 0x806A;
        constexpr GLenum kTextureBindingCube = 0x8514;
        constexpr GLenum kTextureBindingArray = 0x8C1D;
        const GLenum bindingQuery =
            t->target == GL_TEXTURE_2D ? kTextureBinding2D :
            t->target == GL_TEXTURE_3D ? kTextureBinding3D :
            t->target == GL_TEXTURE_CUBE_MAP ? kTextureBindingCube :
            kTextureBindingArray;
        constexpr GLenum kRowLength=0x0CF2,kImageHeight=0x806E;
        constexpr GLenum kSkipPixels=0x0CF4,kSkipRows=0x0CF3,kSkipImages=0x806D;
        GLint previousBinding = 0, previousUnpackBuffer = 0;
        GLint previousUnpackAlignment = 4, previousRowLength = 0;
        GLint previousImageHeight = 0, previousSkipPixels = 0;
        GLint previousSkipRows = 0, previousSkipImages = 0;
        if (checked) drainPendingGlErrors();
        glGetIntegerv(bindingQuery, &previousBinding);
        glGetIntegerv(kUnpackBufferBinding, &previousUnpackBuffer);
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &previousUnpackAlignment);
        glGetIntegerv(kRowLength,&previousRowLength);
        glGetIntegerv(kImageHeight,&previousImageHeight);
        glGetIntegerv(kSkipPixels,&previousSkipPixels);
        glGetIntegerv(kSkipRows,&previousSkipRows);
        glGetIntegerv(kSkipImages,&previousSkipImages);
        if (checked && glGetError() != GL_NO_ERROR) {
            error_ = "GL texture region: unable to inspect upload state";
            return false;
        }
        glBindBuffer(kUnpackBuffer, 0);
        glBindTexture(t->target, t->id);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glPixelStorei(kRowLength,0);
        glPixelStorei(kImageHeight,0);
        glPixelStorei(kSkipPixels,0);
        glPixelStorei(kSkipRows,0);
        glPixelStorei(kSkipImages,0);
        const auto* src = static_cast<const uint8_t*>(u.data);
        // GL33/GLES3/WebGL2 all support UNPACK_ROW_LENGTH / IMAGE_HEIGHT:
        // one call per region (or per slice) when pitches are whole pixels
        // / whole rows; per-row uploads remain for odd byte pitches.
        // Both values are restored below with the rest of the unpack state.
        const bool wholePixelRows = u.rowPitchBytes % bpp == 0;
        const bool wholeRowSlices = wholePixelRows && imagePitch % u.rowPitchBytes == 0;
        if (wholePixelRows) glPixelStorei(kRowLength, u.rowPitchBytes / bpp);
        if (t->dimension == TextureDimension::Texture2D ||
            t->dimension == TextureDimension::Cube) {
            const GLenum target = t->dimension == TextureDimension::Cube ?
                GL_TEXTURE_CUBE_MAP_POSITIVE_X + GLenum(u.arrayLayer) : GL_TEXTURE_2D;
            if (wholePixelRows)
                glTexSubImage2D(target, u.mipLevel, u.x, u.y, u.width, u.height,
                                format, type, src);
            else
                for (int y = 0; y < u.height; ++y)
                    glTexSubImage2D(target, u.mipLevel, u.x, u.y + y, u.width, 1, format, type,
                                    src + size_t(y) * size_t(u.rowPitchBytes));
        } else {
            const int z = t->dimension == TextureDimension::Texture3D ? u.z : u.arrayLayer;
            if (wholeRowSlices) {
                glPixelStorei(kImageHeight, imagePitch / u.rowPitchBytes);
                glTexSubImage3D(t->target, u.mipLevel, u.x, u.y, z,
                                u.width, u.height, u.depth, format, type, src);
            } else if (wholePixelRows) {
                for (int zz = 0; zz < u.depth; ++zz)
                    glTexSubImage3D(t->target, u.mipLevel, u.x, u.y, z + zz,
                                    u.width, u.height, 1, format, type,
                                    src + size_t(zz) * size_t(imagePitch));
            } else {
                for (int zz = 0; zz < u.depth; ++zz)
                    for (int y = 0; y < u.height; ++y)
                        glTexSubImage3D(t->target, u.mipLevel, u.x, u.y + y, z + zz,
                          u.width, 1, 1, format, type,
                          src + size_t(zz) * size_t(imagePitch) + size_t(y) * size_t(u.rowPitchBytes));
            }
        }
        if (t->mips && u.mipLevel == 0) glGenerateMipmap(t->target);
        // GL error flags are sticky until queried. On Web, checking once
        // after both upload and restoration preserves fail-closed publication
        // while avoiding a synchronous GPU-process round trip in the middle.
        // Keep the earlier state-inspection check and the final check.
#if defined(__EMSCRIPTEN__)
        const GLenum uploadError = GL_NO_ERROR;
#else
        const GLenum uploadError = checked ? glGetError() : GL_NO_ERROR;
#endif
        glPixelStorei(GL_UNPACK_ALIGNMENT, previousUnpackAlignment);
        glPixelStorei(kRowLength,previousRowLength);
        glPixelStorei(kImageHeight,previousImageHeight);
        glPixelStorei(kSkipPixels,previousSkipPixels);
        glPixelStorei(kSkipRows,previousSkipRows);
        glPixelStorei(kSkipImages,previousSkipImages);
        glBindTexture(t->target, static_cast<GLuint>(previousBinding));
        glBindBuffer(kUnpackBuffer, static_cast<GLuint>(previousUnpackBuffer));
        const GLenum restoreError = checked ? glGetError() : GL_NO_ERROR;
        if (uploadError != GL_NO_ERROR || restoreError != GL_NO_ERROR) {
            const GLenum fault = uploadError != GL_NO_ERROR ? uploadError : restoreError;
            error_ = "GL texture region upload or state restore failed (GL error " +
                     std::to_string(static_cast<unsigned>(fault)) + ")";
            return false;
        }
        error_.clear();
        return true;
    }
    TextureViewHandle createTextureView(TextureHandle h, const TextureViewDesc& v) override {
        // Explicitly support only identity views on the GL33/GLES3 portability path.
        // Real aliases of individual mips/faces require GL_ARB_texture_view / GL 4.3
        // and must not be silently reinterpreted as the whole parent.
        const GLTexture* t = textures_.get(h.id);
        if (!t || t->renderbuffer) { error_ = "GL texture view: invalid or multisampled parent"; return {}; }
        TextureDesc parent;
        parent.width = t->w; parent.height = t->h; parent.depth = t->depth;
        parent.arrayLayers = t->layers; parent.dimension = t->dimension;
        parent.format = t->fmt; parent.mipLevels = t->levels;
        if (!validateTextureViewDesc(parent, v) ||
            v.dimension != t->dimension || v.baseMipLevel != 0 ||
            v.mipLevelCount != t->levels || v.baseArrayLayer != 0 ||
            v.arrayLayerCount != t->layers) {
            error_ = "GL texture view: only whole-resource identity views are supported"; return {};
        }
        return {views_.add({h.id})};
    }
    void destroyTextureView(TextureViewHandle h) override { views_.remove(h.id); }

    SamplerHandle createSampler(const SamplerDesc& s) override {
        activateWindow();
        if (!validateSamplerDesc(s) ||
            (s.maxAnisotropy > 1.0f && !anisotropy_) ||
            (s.lodBias != 0.0f && info_.backend != Backend::GL33) ||
            (info_.backend != Backend::GL33 &&
             (s.addressU == SamplerAddressMode::ClampToBorder ||
              s.addressV == SamplerAddressMode::ClampToBorder ||
              s.addressW == SamplerAddressMode::ClampToBorder))) {
            error_ = "GL sampler: unsupported addressing, anisotropy or LOD bias"; return {};
        }
        auto address = [](SamplerAddressMode mode) -> GLint {
            switch (mode) {
            case SamplerAddressMode::ClampToEdge: return GL_CLAMP_TO_EDGE;
            case SamplerAddressMode::Repeat: return GL_REPEAT;
            case SamplerAddressMode::MirrorRepeat: return GLint(kGL_MIRRORED_REPEAT);
            case SamplerAddressMode::ClampToBorder: return GLint(kGL_CLAMP_TO_BORDER);
            }
            return GL_CLAMP_TO_EDGE;
        };
        auto compare = [](CompareFunction mode) -> GLint {
            switch (mode) {
            case CompareFunction::Never: return GL_NEVER;
            case CompareFunction::Less: return GL_LESS;
            case CompareFunction::LessEqual: return GL_LEQUAL;
            case CompareFunction::Equal: return GL_EQUAL;
            case CompareFunction::Greater: return GL_GREATER;
            case CompareFunction::GreaterEqual: return GL_GEQUAL;
            case CompareFunction::NotEqual: return GL_NOTEQUAL;
            case CompareFunction::Always: return GL_ALWAYS;
            }
            return GL_LEQUAL;
        };
        drainPendingGlErrors();
        GLuint sampler = 0;
        glGenSamplers(1, &sampler);
        if (!sampler) { error_ = "GL sampler allocation failed"; return {}; }
        const GLint min = s.minFilter == Filter::Linear ? GL_LINEAR : GL_NEAREST;
        const GLint mag = s.magFilter == Filter::Linear ? GL_LINEAR : GL_NEAREST;
        const GLint minMip = s.mipFilter == SamplerMipFilter::None ? min :
                             s.mipFilter == SamplerMipFilter::Nearest ?
                             (min == GL_LINEAR ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST) :
                             (min == GL_LINEAR ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR);
        glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, minMip);
        glSamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, mag);
        glSamplerParameteri(sampler, GL_TEXTURE_WRAP_S, address(s.addressU));
        glSamplerParameteri(sampler, GL_TEXTURE_WRAP_T, address(s.addressV));
        glSamplerParameteri(sampler, GL_TEXTURE_WRAP_R, address(s.addressW));
        glSamplerParameterf(sampler, kGL_TEXTURE_MIN_LOD, s.minLod);
        glSamplerParameterf(sampler, kGL_TEXTURE_MAX_LOD, s.maxLod);
        if (info_.backend == Backend::GL33 && s.lodBias != 0.0f)
            glSamplerParameterf(sampler, kGL_TEXTURE_LOD_BIAS, s.lodBias);
        if (anisotropy_ && s.maxAnisotropy > 1.0f)
            glSamplerParameterf(sampler, kGL_TEXTURE_ANISOTROPY,
                                std::min(s.maxAnisotropy, maxAnisotropy_));
        glSamplerParameteri(sampler, GL_TEXTURE_COMPARE_MODE, s.compare ? GL_COMPARE_REF_TO_TEXTURE : GL_NONE);
        if (s.compare) glSamplerParameteri(sampler, GL_TEXTURE_COMPARE_FUNC, compare(s.comparison));
        if (glGetError() != GL_NO_ERROR) {
            glDeleteSamplers(1, &sampler); error_ = "GL sampler settings rejected"; return {};
        }
        return {samplers_.add({sampler})};
    }
    void destroySampler(SamplerHandle h) override {
        activateWindow();
        GLSampler* s = samplers_.get(h.id);
        if (!s) return;
        glDeleteSamplers(1, &s->native);
        samplers_.remove(h.id);
    }
    bool bindTextureView(int slot, TextureViewHandle viewHandle, SamplerHandle samplerHandle = {}) override {
        activateWindow();
        if (slot < 0 || slot >= 16) return false;
        const GLTextureView* v = views_.get(viewHandle.id);
        if (!v) return false;
        const GLTexture* t = textures_.get(v->parentId);
        if (!t) return false;
        GLuint sampler = 0;
        if (samplerHandle.valid()) {
            const GLSampler* s = samplers_.get(samplerHandle.id);
            if (!s) return false;
            sampler = s->native;
        }
        drainPendingGlErrors();
        activeUnit(slot);
        glBindTexture(t->target, t->id);
        glBindSampler(GLuint(slot), sampler);
        if (slot >= 0 && slot < 16) gl_.unitKnown[slot] = false; // a view sampler, not the default
        return glGetError() == GL_NO_ERROR;
    }
    bool textureInfo(TextureHandle h, TextureInfo& out) const override {
        const auto* t = textures_.get(h.id);
        if (!t) return false;
        out = {t->w,t->h,t->fmt,t->samples,!t->renderbuffer};
        return true;
    }
    void destroyTexture(TextureHandle h) override {
        activateWindow();
        invalidateTextureUnits(); // GL unbinds the name and may reuse it
        std::vector<uint32_t> children;
        views_.each([&](uint32_t id, GLTextureView& view) {
            if (view.parentId == h.id) children.push_back(id);
        });
        for (uint32_t id : children) views_.remove(id);
        if (auto* t = textures_.get(h.id)) {
#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
            compute_.forgetTexture(t->id);
#endif
            if (t->renderbuffer) glDeleteRenderbuffers(1, &t->id);
            else glDeleteTextures(1, &t->id);
            textures_.remove(h.id);
        }
        for (size_t i = 0; i < fbos_.size();) {
            if (fbos_[i].color == h.id || fbos_[i].depth == h.id) { glDeleteFramebuffers(1, &fbos_[i].fbo); fbos_.erase(fbos_.begin() + long(i)); }
            else ++i;
        }
    }
    GLuint framebufferFor(uint32_t color, uint32_t depth) {
        for (auto& f : fbos_) if (f.color == color && f.depth == depth) return f.fbo;
        GLFramebuffer f; f.color = color; f.depth = depth;
        glGenFramebuffers(1, &f.fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, f.fbo);
        if (auto* c = textures_.get(color)) {
            if (c->renderbuffer)
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, c->id);
            else glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, c->id, 0);
        }
        if (auto* d = textures_.get(depth)) {
            if (d->renderbuffer)
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, d->id);
            else glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, d->id, 0);
        }
        GLenum none = GL_NONE, c0 = GL_COLOR_ATTACHMENT0;
        glDrawBuffers(1, textures_.get(color) ? &c0 : &none);
        glReadBuffer(textures_.get(color) ? GL_COLOR_ATTACHMENT0 : GL_NONE);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) error_ = "framebuffer incomplete";
        fbos_.push_back(f);
        return f.fbo;
    }

    // ---------- shaders ----------
    void setGlslPrelude(const std::string& defines) override { glslPrelude_ = defines; }
    std::string glslPrelude_;
    // Deferred build (opt-in, see Device::setDeferredShaderBuild): createShader keeps the GLSL and returns a
    // handle at once; the program is compiled and linked when a pipeline using it is first bound or warmed.
    // WebGL / GLES link synchronously on the first status query, and a pipeline used only in HDR passes is
    // drawn through its linear variant, so building eagerly paid for a base program that never draws.
    void setDeferredShaderBuild(bool on) override { deferredBuild_ = on; }
    bool deferredShaderBuild() const override { return deferredBuild_; }
    bool deferredBuild_ = false;
    bool parallelCompile_ = false; // the driver (KHR_parallel_shader_compile) or worker threads build in the background
    bool khrParallel_ = false;     // KHR_parallel_shader_compile itself
    bool blockingBinds_ = false; // AIVERSE_BLOCKING_SHADERS: a bind waits for its program as before
    LoadingShaderLinkBudget loadingLinkBudget_;
    bool needsSlicedLoadingShaderWarmup() const override {
#if defined(__EMSCRIPTEN__)
        return ::aiverse::gfx::needsSlicedLoadingShaderWarmup(true,deferredBuild_,parallelCompile_,blockingBinds_);
#else
        return false;
#endif
    }
    void beginLoadingShaderWarmup(unsigned maxBlockingLinks) override {
        if(needsSlicedLoadingShaderWarmup())loadingLinkBudget_.begin(maxBlockingLinks);
    }
    void endLoadingShaderWarmup() override { loadingLinkBudget_.end(); }
    bool passRequiresLinked_ = false; // open pass has requireLinkedPrograms: its binds wait for their programs
    static bool shaderContextAvailable() {
#if defined(__EMSCRIPTEN__)
        const auto context = emscripten_webgl_get_current_context();
        return context > 0 && !emscripten_is_webgl_context_lost(context);
#else
        return true;
#endif
    }
    // Every program delete goes through here. Measured on desktop Chrome: deleting a program while other
    // programs still link is followed by glGetProgramiv errors the engine did not cause, which later fail a
    // guarded upload. So with background builds the name is kept until beginFrame sees no program linking.
    std::vector<GLuint> pendingProgramDeletes_;
    unsigned linkingShaderCount() const {
        unsigned n = 0;
        shaders_.each([&](uint32_t, const GLShader& s) { if (s.state == GLShaderState::Linking) ++n; });
        return n;
    }
    void deleteProgram(GLuint program) {
        if (!shaderContextAvailable()) return;
        if (programDeleteMustWait({deferredBuild_, parallelCompile_, !shaderContextAvailable(), linkingShaderCount()}))
            pendingProgramDeletes_.push_back(program);
        else
            glDeleteProgram(program);
    }
    void deletePendingPrograms() {
        if (shaderContextAvailable())
            for (GLuint p : pendingProgramDeletes_) glDeleteProgram(p);
        pendingProgramDeletes_.clear();
    }
    GLuint compileStart(GLenum type, const std::string& prelude, const std::string& body) {
        if (!shaderContextAvailable()) { error_ = "GL: context unavailable during shader allocation"; return 0; }
        std::string src = info_.backend == Backend::GL33 ? kGlCoreShaderPrelude : kGlesShaderPrelude;
        src += prelude;
        src += body;
        GLuint sh = glCreateShader(type);
        if (!sh) { error_ = "GL: shader allocation failed"; return 0; }
#if defined(__EMSCRIPTEN__)
        // Emscripten releases can allocate a synthetic integer ID even when
        // WebGL createShader returns null. Never pass that ID to shaderSource.
        // Inspect the allocation table before issuing shaderSource. isShader synchronously
        // drains earlier GPU commands in browsers, including unrelated scene work.
        if (!EM_ASM_INT({ return GL.shaders[$0] != null; }, sh)) {
            error_ = "WebGL: browser did not allocate a shader object";
            return 0; // the failed table entry contains no usable shader
        }
#endif
        const char* p = src.c_str();
        glShaderSource(sh, 1, &p, nullptr);
        glCompileShader(sh);
        return sh;
    }
#if defined(__ANDROID__)
    // Program binary cache (GLES 3 core, OES_get_program_binary): a linked program is stored under
    // AIVERSE_GL_PROGRAM_CACHE (the platform points it at the app's files; "0" turns it off) by a hash of
    // its full source and the driver, and later launches link it from that binary instead of compiling
    // GLSL. On an Adreno 610 the first frame of genesis_wild medium compiled model programs for 32-46 s.
    // A binary the driver rejects (driver update) is deleted and the program compiles from source.
    struct ProgramCache {
        std::string dir, driver;
        uint32_t fromSource = 0, fromCache = 0, stored = 0, missing = 0, rejected = 0;
        bool logEach = false;   // AIVERSE_GL_PROGRAM_LOG=1: one line per program
        double sourceMs = 0, cacheMs = 0;
        uint32_t loggedSource = 0, loggedCache = 0, loggedWorker = 0;
    } programCache_;
    static uint64_t fnv1a(uint64_t h, const std::string& s) {
        for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
        return h ^ 0xff;   // separates consecutive strings
    }
    void initProgramCache(const char* renderer) {
        const char* d = std::getenv("AIVERSE_GL_PROGRAM_CACHE");
        if (!d || !*d || std::strcmp(d, "0") == 0) return;
        GLint formats = 0;
        glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formats);
        if (formats <= 0) return;
        const char* v = reinterpret_cast<const char*>(glGetString(GL_VERSION));
        programCache_.dir = d;
        ::mkdir(d, 0700);   // an explicit directory may not exist yet (the platform creates its default)
        if (const char* l = std::getenv("AIVERSE_GL_PROGRAM_LOG")) programCache_.logEach = std::strcmp(l, "1") == 0;
        programCache_.driver = std::string(renderer ? renderer : "") + "|" + (v ? v : "");
    }
    uint64_t programKey(const GLShader& s, const std::string& hdr) const {
        uint64_t k = 1469598103934665603ull;
        for (const std::string* part : std::initializer_list<const std::string*>{&programCache_.driver, &s.prelude, &hdr, &s.vs, &s.fs}) k = fnv1a(k, *part);
        k = fnv1a(k, info_.backend == Backend::GL33 ? kGlCoreShaderPrelude : kGlesShaderPrelude);
        return k ? k : 1;
    }
    // Worker threads that compile programs while the device thread renders (ProgramBuildPool.h). Each has its
    // own GLES 3 context on a 1x1 pbuffer, not shared with the device's: it hands back the program binary.
    // AIVERSE_GL_BUILD_THREADS sets their number (default 1, 0: off): on an Adreno 610 one
    // thread was the fastest - with 3 each program took 3.2 s instead of 1.3 s and the device thread stalled
    // for up to 10 s, the driver serialises them. Only for deferred builds
    // (Device::setDeferredShaderBuild); a host that builds eagerly compiles on its own thread as before.
    std::unique_ptr<detail::ProgramBuildPool> buildPool_;
    struct WorkerStats { uint32_t programs = 0, shared = 0; double ms = 0; } workerStats_;
    // Different pipelines often have the same program source (the renderer keys its model shaders by more
    // than their defines): one worker job serves all of them.
    std::map<uint64_t, std::weak_ptr<detail::ProgramBuildJob>> jobsBySource_;
    std::shared_ptr<detail::ProgramBuildJob> submitBuild(const GLShader& s, const std::string& hdr) {
        const uint64_t key = programKey(s, hdr);
        if (auto it = jobsBySource_.find(key); it != jobsBySource_.end())
            if (auto j = it->second.lock(); j && j->state.load() != detail::ProgramBuildJob::Claimed) { ++workerStats_.shared; return j; }
        auto j = buildPool_->submit(s.prelude + hdr + s.vs, s.prelude + hdr + s.fs);
        jobsBySource_[key] = j;
        if (jobsBySource_.size() > 512)
            for (auto it = jobsBySource_.begin(); it != jobsBySource_.end();) it = it->second.expired() ? jobsBySource_.erase(it) : std::next(it);
        return j;
    }
    void initBuildPool() {
        int threads = 1;
        if (const char* t = std::getenv("AIVERSE_GL_BUILD_THREADS")) threads = std::atoi(t);
        threads = std::max(0, std::min(threads, int(std::thread::hardware_concurrency()) - 1));
        GLint formats = 0;
        glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formats);
        const EGLDisplay dpy = eglGetCurrentDisplay();
        if (threads <= 0 || formats <= 0 || dpy == EGL_NO_DISPLAY) return;
        const EGLint cfgAttrs[] = {EGL_RENDERABLE_TYPE, 0x40 /* EGL_OPENGL_ES3_BIT_KHR */, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE};
        EGLConfig cfg = nullptr; EGLint n = 0;
        if (!eglChooseConfig(dpy, cfgAttrs, &cfg, 1, &n) || n == 0) return;
        auto pool = std::make_unique<detail::ProgramBuildPool>();
        struct Worker { EGLContext ctx = EGL_NO_CONTEXT; EGLSurface surf = EGL_NO_SURFACE; };
        static thread_local Worker worker;
        const std::string prelude = info_.backend == Backend::GL33 ? kGlCoreShaderPrelude : kGlesShaderPrelude;
        const int live = pool->start(threads,
            [dpy, cfg] {
                const EGLint ctxAttrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
                const EGLint surfAttrs[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
                worker.ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctxAttrs);
                if (worker.ctx == EGL_NO_CONTEXT) return false;
                worker.surf = eglCreatePbufferSurface(dpy, cfg, surfAttrs);
                if (worker.surf == EGL_NO_SURFACE || !eglMakeCurrent(dpy, worker.surf, worker.surf, worker.ctx)) {
                    if (worker.surf != EGL_NO_SURFACE) eglDestroySurface(dpy, worker.surf);
                    eglDestroyContext(dpy, worker.ctx);
                    return false;
                }
                return true;
            },
            [prelude](detail::ProgramBuildJob& j) {
                const auto t0 = std::chrono::steady_clock::now();
                auto compile = [&](GLenum type, const std::string& body) {
                    const std::string src = prelude + body;
                    const char* p = src.c_str();
                    GLuint sh = glCreateShader(type);
                    glShaderSource(sh, 1, &p, nullptr);
                    glCompileShader(sh);
                    return sh;
                };
                const GLuint vs = compile(GL_VERTEX_SHADER, j.vs), fs = compile(GL_FRAGMENT_SHADER, j.fs);
                const GLuint prog = glCreateProgram();
                glAttachShader(prog, vs); glAttachShader(prog, fs);
                glProgramParameteri(prog, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
                glLinkProgram(prog);
                GLint ok = 0, len = 0;
                glGetProgramiv(prog, GL_LINK_STATUS, &ok);
                if (ok) glGetProgramiv(prog, GL_PROGRAM_BINARY_LENGTH, &len);
                if (ok && len > 0) {
                    j.binary.resize(size_t(len));
                    GLsizei got = 0; GLenum format = 0;
                    glGetProgramBinary(prog, len, &got, &format, j.binary.data());
                    j.binary.resize(size_t(std::max<GLsizei>(got, 0)));
                    j.format = format;
                    j.ok = got > 0;
                }
                glDeleteShader(vs); glDeleteShader(fs); glDeleteProgram(prog);
                glFinish();
                j.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            },
            [dpy] {
                eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
                eglDestroySurface(dpy, worker.surf);
                eglDestroyContext(dpy, worker.ctx);
            });
        if (live > 0) {
            buildPool_ = std::move(pool);
            std::printf("[gfx] %d program build threads\n", live);
        }
    }
    // Deferred builds start on a worker as soon as the shader exists, unless its binary is cached.
    void prefetchBuild(GLShader& s) {
        if (!buildPool_ || !deferredBuild_ || s.requireLinked || s.job || s.state != GLShaderState::Source) return;
        const std::string hdr = colorShaderPrefix(false, s.linear);
        if (!programCache_.dir.empty()) {
            s.cacheKey = programKey(s, hdr);
            if (std::ifstream(programCachePath(s.cacheKey), std::ios::binary)) return;
        }
        s.job = submitBuild(s, hdr);
    }
    // The program of a finished worker job, or false (failed or rejected: the caller compiles it itself).
    bool adoptWorkerBuild(GLShader& s) {
        auto j = std::move(s.job);
        if (!j) return false;
        if (!j->done()) {
            if (detail::ProgramBuildPool::claim(*j)) return false;   // still queued: faster to build it here
            if (j->state.load() == detail::ProgramBuildJob::Claimed) return false;   // another shader of the same source took it
            buildPool_->wait(*j);
        }
        if (!j->counted) { j->counted = true; ++workerStats_.programs; workerStats_.ms += j->ms; }
        if (!j->ok) return false;
        GLuint p = glCreateProgram();
        if (!p) return false;
        glProgramBinary(p, GLenum(j->format), j->binary.data(), GLsizei(j->binary.size()));
        GLint ok = 0;
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) { glDeleteProgram(p); return false; }
        s.program = p;
        s.fromWorker = true;
        if (s.cacheKey) writeCachedProgram(s.cacheKey, j->format, j->binary.data(), j->binary.size());
        return true;
    }
    std::string programCachePath(uint64_t key) const {
        char name[32];
        std::snprintf(name, sizeof name, "%016llx.glp", static_cast<unsigned long long>(key));
        return programCache_.dir + "/" + name;
    }
    bool loadCachedProgram(GLShader& s) {
        std::ifstream f(programCachePath(s.cacheKey), std::ios::binary);
        if (!f) { ++programCache_.missing; return false; }
        uint32_t format = 0;
        f.read(reinterpret_cast<char*>(&format), sizeof format);
        std::vector<char> bin((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (bin.empty()) return false;
        GLuint p = glCreateProgram();
        if (!p) return false;
        glProgramBinary(p, GLenum(format), bin.data(), GLsizei(bin.size()));
        GLint ok = 0;
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) {
            ++programCache_.rejected;
            glDeleteProgram(p);
            std::remove(programCachePath(s.cacheKey).c_str());
            return false;
        }
        s.program = p;
        s.fromCache = true;
        s.state = GLShaderState::Linking;   // finishBuild binds its blocks and samplers as for a fresh link
        return true;
    }
    void storeCachedProgram(const GLShader& s) {
        GLint len = 0;
        glGetProgramiv(s.program, GL_PROGRAM_BINARY_LENGTH, &len);
        if (len <= 0) return;
        std::vector<char> bin(static_cast<size_t>(len));
        GLsizei got = 0;
        GLenum format = 0;
        glGetProgramBinary(s.program, len, &got, &format, bin.data());
        if (got <= 0) return;
        writeCachedProgram(s.cacheKey, format, bin.data(), size_t(got));
    }
    void writeCachedProgram(uint64_t key, uint32_t format, const char* data, size_t size) {
        if (programCache_.dir.empty() || !size) return;
        const std::string path = programCachePath(key), tmp = path + ".tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            if (!f) return;   // no cache directory: stay silent, compile next time too
            f.write(reinterpret_cast<const char*>(&format), sizeof format);
            f.write(data, std::streamsize(size));
            if (!f) { f.close(); std::remove(tmp.c_str()); return; }
        }
        if (std::rename(tmp.c_str(), path.c_str()) == 0) ++programCache_.stored;
    }
    // One line per frame that built programs: how many came from source and from the cache, and how long.
    void logProgramBuilds() {
        auto& c = programCache_;
        if (c.fromSource == c.loggedSource && c.fromCache == c.loggedCache && workerStats_.programs == c.loggedWorker) return;
        std::printf("[gfx] programs built: %u from source (%.0f ms), %u from the binary cache (%.0f ms), %u stored, %u not cached, %u rejected; %u on build threads (%.0f ms there, %u shaders shared a program)\n",
                    c.fromSource, c.sourceMs, c.fromCache, c.cacheMs, c.stored, c.missing, c.rejected, workerStats_.programs, workerStats_.ms, workerStats_.shared);
        c.loggedSource = c.fromSource; c.loggedCache = c.fromCache; c.loggedWorker = workerStats_.programs;
    }
#endif
    void startBuild(GLShader& s, [[maybe_unused]] bool background = true) {
        auto fail = [&]() {
            releaseShaderObjects(s);
            if (s.program) deleteProgram(s.program);
            s.program = 0;
            s.state = GLShaderState::Failed;
        };
        const std::string hdr = colorShaderPrefix(false, s.linear);
        s.buildStart = std::chrono::steady_clock::now();
#if defined(__ANDROID__)
        if (!programCache_.dir.empty() && shaderContextAvailable()) {
            s.cacheKey = programKey(s, hdr);
            if (!s.job && loadCachedProgram(s)) return;
        }
        // On a worker: the program stays 0 until finishBuild adopts the worker's binary.
        if (background && buildPool_ && deferredBuild_ && !s.requireLinked && !passRequiresLinked_) {
            if (!s.job) s.job = submitBuild(s, hdr);
            s.state = GLShaderState::Linking;
            return;
        }
        s.job.reset();
#endif
        s.vsObj = compileStart(GL_VERTEX_SHADER, s.prelude, hdr + s.vs);
        if (!s.vsObj) { fail(); return; }
        s.fsObj = compileStart(GL_FRAGMENT_SHADER, s.prelude, hdr + s.fs);
        if (!s.fsObj) { fail(); return; }
        if (!shaderContextAvailable()) {
            error_ = "GL: context unavailable before program creation";
            fail(); return;
        }
        s.program = glCreateProgram();
        if (!s.program) { error_ = "GL: program allocation failed"; fail(); return; }
        glAttachShader(s.program, s.vsObj); glAttachShader(s.program, s.fsObj);
#if defined(__ANDROID__)
        if (s.cacheKey) glProgramParameteri(s.program, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
#endif
        glLinkProgram(s.program);
        s.state = GLShaderState::Linking;
    }
    // Deferred mode with KHR_parallel_shader_compile: starts the build if needed and tells whether the driver
    // is still working on it. Never waits. False on every other device, where only finishBuild can tell.
    bool buildPending(GLShader& s) {
        if (!deferredBuild_ || !parallelCompile_) return false;
        if (s.state == GLShaderState::Source) startBuild(s);
        if (s.state != GLShaderState::Linking) return false;
#if defined(__ANDROID__)
        if (s.job) return !s.job->done();
#endif
        if (!khrParallel_) return false;
        GLint done = 0;
        glGetProgramiv(s.program, GL_COMPLETION_STATUS_KHR, &done);
        return !done;
    }
    static std::string shaderLog(GLuint sh) {
        char log[8192]; GLsizei n = 0;
        glGetShaderInfoLog(sh, sizeof log, &n, log);
        return std::string(log, size_t(n));
    }
    void releaseShaderObjects(GLShader& s) {
        // An attached shader is only flagged for deletion and goes with its program.
        if (s.vsObj) { glDeleteShader(s.vsObj); s.vsObj = 0; }
        if (s.fsObj) { glDeleteShader(s.fsObj); s.fsObj = 0; }
    }
    // Every failed program build prints its compile / link info log once (stderr: the browser console on
    // the web). Eager requireLinkedProgram builds (terrain staged pipeline) used to fail silently: the caller
    // only saw an invalid handle, so a WebGL2-only GLSL error left no trace before the owner threw.
    void logBuildFailure(const GLShader& s) {
        std::fprintf(stderr, "[gfx] shader '%s' failed: %s\n", s.label.empty() ? "?" : s.label.c_str(), error_.c_str());
    }
    // Blocks until the program is linked (the first status query waits for the driver). Device thread only.
    bool finishBuild(GLShader& s) {
        if (s.state == GLShaderState::Ready) return true;
        if (s.state == GLShaderState::Failed) return false;
        if (s.state == GLShaderState::Source) startBuild(s);
        if (s.state == GLShaderState::Failed) { logBuildFailure(s); return false; }
        if (s.state != GLShaderState::Linking) return false;
#if defined(__ANDROID__)
        if (s.job && !adoptWorkerBuild(s)) {
            // Failed on the worker, its binary was rejected or it was still queued: build it here, which
            // also prints the info log of a program that does not compile.
            s.state = GLShaderState::Source;
            startBuild(s, false);
            if (s.state == GLShaderState::Failed) { logBuildFailure(s); return false; }
        }
#endif
        GLint ok = 0;
        glGetProgramiv(s.program, GL_LINK_STATUS, &ok);
        if (!ok) {
            GLint vsOk = 0, fsOk = 0;
            glGetShaderiv(s.vsObj, GL_COMPILE_STATUS, &vsOk);
            glGetShaderiv(s.fsObj, GL_COMPILE_STATUS, &fsOk);
            if (!vsOk) error_ = "vertex shader: " + shaderLog(s.vsObj);
            else if (!fsOk) error_ = "fragment shader: " + shaderLog(s.fsObj);
            else {
                char log[8192]; GLsizei n = 0;
                glGetProgramInfoLog(s.program, sizeof log, &n, log);
                error_ = "link: " + std::string(log, size_t(n));
            }
            releaseShaderObjects(s);
            deleteProgram(s.program); s.program = 0;
            s.state = GLShaderState::Failed;
            logBuildFailure(s);
            return false;
        }
        releaseShaderObjects(s);
        const GLuint p = s.program;
        glUseProgram(p);
        gl_.program = p;
        for (int i = 0; i < s.uniforms; ++i) {
            std::string n = "U" + std::to_string(i);
            GLuint bi = glGetUniformBlockIndex(p, n.c_str());
            if (bi != GL_INVALID_INDEX) glUniformBlockBinding(p, bi, GLuint(i));
        }
        for (int i = 0; i < s.textures; ++i) {
            std::string n = "tex" + std::to_string(i);
            GLint loc = glGetUniformLocation(p, n.c_str());
            if (loc >= 0) glUniform1i(loc, i);
        }
        currentProgram_ = p;
        s.state = GLShaderState::Ready;
#if defined(__ANDROID__)
        if (s.cacheKey) {
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s.buildStart).count();
            if (s.fromCache) { ++programCache_.fromCache; programCache_.cacheMs += ms; }
            else if (s.fromWorker) {}   // adoptWorkerBuild stored the binary; workerStats_ counts it
            else { ++programCache_.fromSource; programCache_.sourceMs += ms; storeCachedProgram(s); }
            if (programCache_.logEach)
                std::printf("[gfx] program '%s' %s in %.0f ms (vs %zu, fs %zu bytes)\n", s.label.empty() ? "?" : s.label.c_str(),
                            s.fromCache ? "from the cache" : s.fromWorker ? "from a build thread" : "from source", ms, s.vs.size(), s.fs.size());
        }
#endif
        // One line per program that was slow or had its draws skipped: on the web these builds are the wait
        // before a level looks complete. Eager hosts stay silent.
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - s.buildStart).count();
        if (deferredBuild_ && (seconds >= 0.25 || s.skippedBinds))
            std::printf("[gfx] shader '%s' ready after %.1f s, %u binds skipped\n", // stdout: not an error
                        s.label.empty() ? "?" : s.label.c_str(), seconds, s.skippedBinds);
        return true;
    }
    // Program of a shader, built now if it was deferred; 0 when it does not build (logged once) or is not built yet.
    GLuint programFor(uint32_t shaderId) {
        auto* s = shaders_.get(shaderId);
        if (!s) return 0;
        if (s->state == GLShaderState::Ready) return s->program;
        if (s->state == GLShaderState::Failed) return 0;
        // A bind does not wait for the driver: the draws of this pipeline are skipped until its program is
        // ready, and the programs first used in one frame build at the same time instead of one after another.
        // Never for requireLinkedProgram shaders or inside a requireLinkedPrograms pass (PendingProgramBind.h).
        if (bindMaySkipPendingProgram({deferredBuild_, parallelCompile_, blockingBinds_, s->requireLinked,
                                       passRequiresLinked_}) && buildPending(*s)) { ++s->skippedBinds; return 0; }
        if (!finishBuild(*s)) return 0; // finishBuild printed the info log once
        return s->program;
    }
    ShaderHandle createShader(const ShaderDesc& d) override {
        activateWindow();
        if (!d.glslVertex || !d.glslFragment) { error_ = "shader has no GLSL source"; return {}; }
        GLShader s;
        s.vs = d.glslVertex; s.fs = d.glslFragment; s.prelude = glslPrelude_;
        if (d.label) s.label = d.label;
        s.textures = d.textureSlots; s.uniforms = d.uniformSlots; s.linear = d.linearTarget;
        s.requireLinked = d.requireLinkedProgram;
        if ((!deferredBuild_ || d.requireLinkedProgram) && !finishBuild(s)) return {};
#if defined(__ANDROID__)
        prefetchBuild(s);
#endif
        return {shaders_.add(std::move(s))};
    }
    void destroyShader(ShaderHandle h) override {
        activateWindow();
        if (auto* s = shaders_.get(h.id)) {
            releaseShaderObjects(*s);
            if (s->program) deleteProgram(s->program);
            if (gl_.program == s->program) gl_.program = 0;
            shaders_.remove(h.id); gl_.raster = false;
        }
    }

    PipelineHandle createPipeline(const PipelineDesc& d) override {
        if (d.depthAlwaysWrite) { error_ = "GL: depth atlas overwrite unsupported"; return {}; }
        activateWindow();
        if (d.colorAttachmentCount < 1 || d.colorAttachmentCount > kMaxRenderTargetColors) {
            error_ = "GL: pipeline color output count must be 1..4";
            return {};
        }
        if (d.sampleCount != 1 && d.sampleCount != 2 && d.sampleCount != 4 &&
            d.sampleCount != 8 && d.sampleCount != 16) {
            error_ = "GL: invalid pipeline multisample count";
            return {};
        }
        if (d.sampleCount > 1) {
            GLint maxSamples = 0;
            glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
            if (d.sampleCount > maxSamples) {
                error_ = "GL: multisample pipeline exceeds device limit";
                return {};
            }
        }
        auto* s = shaders_.get(d.shader.id);
        if (!s) { error_ = "pipeline: invalid shader"; return {}; }
        return {pipelines_.add(GLPipeline{d, {}, {}, false})};
    }
    void destroyPipeline(PipelineHandle h) override {
        activateWindow();
        if (auto* p = pipelines_.get(h.id)) {
            const auto variant = p->hdr; const auto shader = p->hdrShader;
            pipelines_.remove(h.id);
            if (variant.valid()) destroyPipeline(variant);
            if (shader.valid()) destroyShader(shader);
        }
    }
    PipelineHandle hdrPipeline(PipelineHandle h) {
        auto* p = pipelines_.get(h.id);
        if (!p) return {};
        if (p->hdr.valid()) return p->hdr;
        if (p->hdrFailed) return {};
        p->hdrFailed = true; // compile at most once; a broken variant must not stall every frame
        PipelineDesc pd = p->desc;
        auto* s = shaders_.get(pd.shader.id);
        if (!s) return {};
        ShaderDesc sd;
        const std::string vs = s->vs, fs = s->fs;
        sd.glslVertex = vs.c_str(); sd.glslFragment = fs.c_str();
        sd.textureSlots = s->textures; sd.uniformSlots = s->uniforms;
        sd.linearTarget = true;
        sd.requireLinkedProgram = s->requireLinked; // the variant is bound where its base is: same rule
        sd.label = s->label.empty() ? nullptr : s->label.c_str();
        const std::string prelude = glslPrelude_;
        glslPrelude_ = s->prelude; // the variant is built with the defines its base was made with
        const auto shader = createShader(sd);
        glslPrelude_ = prelude;
        if (!shader.valid()) { std::fprintf(stderr, "[gfx] HDR shader: %s\n", error_.c_str()); return {}; }
        pd.shader = shader; pd.colorFormat = PixelFormat::RGBA16F;
        for (int i = 1; i < pd.colorAttachmentCount; ++i)
            pd.additionalColorFormats[i - 1] = PixelFormat::RGBA16F;
        const auto variant = createPipeline(pd);
        if (!variant.valid()) { std::fprintf(stderr, "[gfx] HDR pipeline: %s\n", error_.c_str()); destroyShader(shader); return {}; }
        p = pipelines_.get(h.id); // pool may have reallocated
        p->hdr = variant; p->hdrShader = shader; p->hdrFailed = false;
        return variant;
    }
    // Builds what a draw into `format` will bind: the linear variant for RGBA16F targets, else the pipeline
    // itself. In deferred mode with KHR_parallel_shader_compile it only starts the build and reports Pending
    // until the driver is done, so loading screens can warm many programs without blocking on each one.
    PipelineColorWarmStatus warmPipelineColorStatus(PipelineHandle h, PixelFormat format) override {
        activateWindow();
        auto* p = pipelines_.get(h.id);
        if (!p) { error_ = "warmup: invalid pipeline handle"; return PipelineColorWarmStatus::Failed; }
        if (format == PixelFormat::RGBA16F && hdr_ && !p->desc.depthOnly && p->desc.colorFormat != PixelFormat::RGBA16F) {
            const auto variant = hdrPipeline(h);
            if (!variant.valid()) return PipelineColorWarmStatus::Failed;
            p = pipelines_.get(variant.id);
        }
        auto* s = p ? shaders_.get(p->desc.shader.id) : nullptr;
        if (!s) { error_ = "warmup: missing shader"; return PipelineColorWarmStatus::Failed; }
        if (buildPending(*s)) return PipelineColorWarmStatus::Pending;
        const bool unresolved=s->state==GLShaderState::Source||s->state==GLShaderState::Linking;
        if(!loadingLinkBudget_.admit(unresolved,s->requireLinked||passRequiresLinked_))
            return PipelineColorWarmStatus::Pending;
        return finishBuild(*s) ? PipelineColorWarmStatus::Ready : PipelineColorWarmStatus::Failed;
    }
    bool warmPipelineColor(PipelineHandle h, PixelFormat format) override {
        return warmPipelineColorStatus(h, format) != PipelineColorWarmStatus::Pending;
    }

    // ---------- frame ----------
    CaptureFn capture_;
#if defined(__APPLE__) || defined(_WIN32)
    struct TimedQuery { uint64_t tag; GLuint query; };
    std::vector<TimedQuery> timedQueries_;
    std::vector<TimedQuery> scopedQueries_;
    bool queryActive_ = false, scopeActive_ = false;
    bool timeGpuFrame(uint64_t tag) override {
        activateWindow();
        if (info_.backend != Backend::GL33 || queryActive_ || scopeActive_ ||
            timedQueries_.size() >= 64) return false;
        GLuint q=0; glGenQueries(1,&q); glBeginQuery(GL_TIME_ELAPSED,q);
        timedQueries_.push_back({tag,q}); queryActive_=true; return true;
    }
    std::vector<GpuTiming> takeGpuTimings() override {
        activateWindow();
        std::vector<GpuTiming> out;
        for (size_t i=0;i<timedQueries_.size();) {
            auto t=timedQueries_[i]; GLuint ready=0;
            glGetQueryObjectuiv(t.query,GL_QUERY_RESULT_AVAILABLE,&ready);
            if (!ready) {++i;continue;}
            GLuint64 ns=0; glGetQueryObjectui64v(t.query,GL_QUERY_RESULT,&ns);
            out.push_back({t.tag,double(ns)/1000000.0,true}); glDeleteQueries(1,&t.query);
            timedQueries_.erase(timedQueries_.begin()+i);
        }
        return out;
    }
#elif !defined(AIVERSE_GL_LOADER) && !defined(__EMSCRIPTEN__)
    // Native ES opt-in. Extension entry points are resolved on the current
    // EGL context; never assume desktop timer functions exist on mobile.
    static constexpr GLenum kElapsedExt=0x88BF,kDisjointExt=0x8FBB,
        kCounterBitsExt=0x8864,kResultExt=0x8866,kAvailableExt=0x8867;
    using GenTimerFn=void(APIENTRY*)(GLsizei,GLuint*);
    using DeleteTimerFn=void(APIENTRY*)(GLsizei,const GLuint*);
    using BeginTimerFn=void(APIENTRY*)(GLenum,GLuint);
    using EndTimerFn=void(APIENTRY*)(GLenum);
    using GetTimerFn=void(APIENTRY*)(GLenum,GLenum,GLint*);
    using TimerReadyFn=void(APIENTRY*)(GLuint,GLenum,GLuint*);
    using TimerResultFn=void(APIENTRY*)(GLuint,GLenum,GLuint64*);
    GenTimerFn glesGen_=nullptr;
    DeleteTimerFn glesDelete_=nullptr;
    BeginTimerFn glesBegin_=nullptr;
    EndTimerFn glesEnd_=nullptr;
    GetTimerFn glesGet_=nullptr;
    TimerReadyFn glesReady_=nullptr;
    TimerResultFn glesResult_=nullptr;
    struct GlesTimed {uint64_t tag;GLuint query;bool valid=true;bool scope=false;};
    std::vector<GlesTimed> glesTimed_;
    bool glesTimerEnabled_=false,glesTimerActive_=false,glesTimerFault_=false,glesScopeActive_=false;
    void initGlesTimer(){
        glesGen_=reinterpret_cast<GenTimerFn>(eglGetProcAddress("glGenQueriesEXT"));
        glesDelete_=reinterpret_cast<DeleteTimerFn>(eglGetProcAddress("glDeleteQueriesEXT"));
        glesBegin_=reinterpret_cast<BeginTimerFn>(eglGetProcAddress("glBeginQueryEXT"));
        glesEnd_=reinterpret_cast<EndTimerFn>(eglGetProcAddress("glEndQueryEXT"));
        glesGet_=reinterpret_cast<GetTimerFn>(eglGetProcAddress("glGetQueryivEXT"));
        glesReady_=reinterpret_cast<TimerReadyFn>(eglGetProcAddress("glGetQueryObjectuivEXT"));
        glesResult_=reinterpret_cast<TimerResultFn>(eglGetProcAddress("glGetQueryObjectui64vEXT"));
        if(!glesGen_||!glesDelete_||!glesBegin_||!glesEnd_||!glesGet_||!glesReady_||!glesResult_)return;
        drainPendingGlErrors();
        GLint bits=0;glesGet_(kElapsedExt,kCounterBitsExt,&bits);
        glesTimerEnabled_=glesTimerCheck()&&bits>0;
    }
    void invalidateGlesTimers(){for(auto& t:glesTimed_)t.valid=false;}
    bool glesTimerCheck(){
        const auto e=glGetError();
        if(e==GL_NO_ERROR)return true;
        if(e==0x0507)gpuTimelineFailed_=true;
        glesTimerFault_=true;invalidateGlesTimers();return false;
    }
    bool checkGlesDisjoint(){
        GLint disjoint=0;glGetIntegerv(kDisjointExt,&disjoint);
        const bool ok=glesTimerCheck();
        if(!ok||disjoint)invalidateGlesTimers();
        return ok&&!disjoint;
    }
    bool beginGlesTimer(uint64_t tag,bool scope){
        if(!glesTimerEnabled_||glesTimerFault_||!frameActive_||inPass_||
           !gpuHealthy()||glesTimerActive_||glesTimed_.size()>=64)return false;
        drainPendingGlErrors();if(!gpuHealthy())return false;
        // A disjoint before this interval invalidates earlier outstanding
        // samples. Do not start a new interval until a clean request.
        if(!checkGlesDisjoint())return false;
        GLuint q=0;glesGen_(1,&q);
        if(!glesTimerCheck()||!q){if(q)glesDelete_(1,&q);return false;}
        glesBegin_(kElapsedExt,q);
        if(!glesTimerCheck()){glesDelete_(1,&q);return false;}
        glesTimed_.push_back({tag,q,true,scope});glesTimerActive_=true;glesScopeActive_=scope;return true;
    }
    bool timeGpuFrame(uint64_t tag) override{return beginGlesTimer(tag,false);}
    bool beginGpuScope(uint64_t tag) override{return beginGlesTimer(tag,true);}
    void endGpuScope() override{if(glesScopeActive_)endGlesTimer();}
    void endGlesTimer(){
        if(!glesTimerActive_)return;
        glesEnd_(kElapsedExt);glesTimerActive_=false;glesScopeActive_=false;
        (void)glesTimerCheck();
    }
    std::vector<GpuTiming> takeGlesTimings(bool scope){
        std::vector<GpuTiming> out;
        if(!glesTimerEnabled_||glesTimerActive_||glesTimed_.empty())return out;
        // Never block waiting for a query. An invalid interval still returns
        // its original tag so subscribers do not hang on missing evidence.
        if(!glesTimerFault_)(void)checkGlesDisjoint();
        for(size_t i=0;i<glesTimed_.size();){
            auto& t=glesTimed_[i];if(t.scope!=scope){++i;continue;}
            GLuint ready=0;GLuint64 ns=0;
            if(t.valid&&!glesTimerFault_){
                glesReady_(t.query,kAvailableExt,&ready);
                if(glesTimerCheck()&&!ready){++i;continue;}
                if(t.valid&&!glesTimerFault_){
                    glesResult_(t.query,kResultExt,&ns);(void)glesTimerCheck();
                }
            }
            const bool valid=t.valid&&!glesTimerFault_&&ns>0;
            out.push_back({t.tag,valid?double(ns)/1000000.0:0.0,valid});
            glesDelete_(1,&t.query);glesTimed_.erase(glesTimed_.begin()+i);
            (void)glesTimerCheck();
        }
        // Disjoint can occur while results are being collected. Invalidate
        // all values from this poll as well as still-pending intervals.
        if(glesTimerFault_||!checkGlesDisjoint())
            for(auto& t:out){t.valid=false;t.milliseconds=0;}
        return out;
    }
    std::vector<GpuTiming> takeGpuTimings() override{return takeGlesTimings(false);}
    std::vector<GpuTiming> takeGpuScopeTimings() override{return takeGlesTimings(true);}
#endif
#if defined(__APPLE__) || defined(_WIN32)
    // Desktop GL33 can measure one bounded region using the native elapsed
    // GPU query. Do NOT use while a whole-frame GL_TIME_ELAPSED query runs:
    // OpenGL prohibits overlapping queries of the same target.
    bool beginGpuScope(uint64_t tag) override {
        activateWindow();
        if (info_.backend != Backend::GL33 || !frameActive_ ||
            queryActive_ || scopeActive_ || scopedQueries_.size() >= 64)
            return false;
        GLuint q=0;
        glGenQueries(1,&q);
        if (!q) return false;
        glBeginQuery(GL_TIME_ELAPSED,q);
        scopedQueries_.push_back({tag,q});
        scopeActive_=true;
        return true;
    }
    void endGpuScope() override {
        activateWindow();
        if (!scopeActive_) return;
        glEndQuery(GL_TIME_ELAPSED);
        scopeActive_=false;
        glFlush(); // submit query progress without CPU/GPU synchronization
    }
    std::vector<GpuTiming> takeGpuScopeTimings() override {
        activateWindow();
        std::vector<GpuTiming> out;
        for (size_t i=0;i<scopedQueries_.size();) {
            const auto q=scopedQueries_[i];
            if (scopeActive_ && i+1==scopedQueries_.size()) {++i;continue;}
            GLuint ready=0;
            glGetQueryObjectuiv(q.query,GL_QUERY_RESULT_AVAILABLE,&ready);
            if (!ready) {++i;continue;}
            GLuint64 ns=0;
            glGetQueryObjectui64v(q.query,GL_QUERY_RESULT,&ns);
            out.push_back({q.tag,double(ns)/1000000.0,true});
            glDeleteQueries(1,&q.query);
            scopedQueries_.erase(scopedQueries_.begin()+i);
        }
        return out;
    }
#endif
    bool waitForResourceIdle() override {
        activateWindow();
        // Fallback for unsupported/failed async sync objects.
        drainPendingGlErrors();
        glFinish();
        return glGetError()==GL_NO_ERROR;
    }
    uint64_t beginResourceRetirement() override {
        activateWindow();
        // Fence is enqueued behind earlier GL commands on this context.
        // Submission must happen only at a host frame boundary.
        GLsync sync=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
        if(!sync)return 0;
        glFlush(); // allows asynchronous progress without glFinish
        const uint64_t token=nextRetirementToken_++;
        retirementFences_.emplace(token,sync);
        return token;
    }
    bool resourceRetirementComplete(uint64_t token) override {
        return resourceRetirementStatus(token)==ResourceRetirementStatus::Complete;
    }
    ResourceRetirementStatus resourceRetirementStatus(uint64_t token) override {
        activateWindow();
        const auto it=retirementFences_.find(token);
        if(it==retirementFences_.end())return ResourceRetirementStatus::Failed;
        const GLenum status=glClientWaitSync(it->second,0,0);
        if(status==GL_ALREADY_SIGNALED ||
           status==GL_CONDITION_SATISFIED)
            return ResourceRetirementStatus::Complete;
        if(status==GL_TIMEOUT_EXPIRED)
            return ResourceRetirementStatus::Pending;
        return ResourceRetirementStatus::Failed; // GL_WAIT_FAILED
    }
    void endResourceRetirement(uint64_t token) override {
        activateWindow();
        const auto it=retirementFences_.find(token);
        if(it==retirementFences_.end())return;
        const GLenum status=glClientWaitSync(it->second,0,0);
        if(status!=GL_ALREADY_SIGNALED &&
           status!=GL_CONDITION_SATISFIED)return;
        glDeleteSync(it->second);
        retirementFences_.erase(it);
    }
    void abandonRetirementTokenAfterIdle(uint64_t token) override {
        activateWindow();
        // The host first completed glFinish successfully on this context.
        const auto it=retirementFences_.find(token);
        if(it==retirementFences_.end())return;
        glDeleteSync(it->second);
        retirementFences_.erase(it);
    }
    void beginFrame(int w, int h) override {
        activateWindow();
        pollCompletedGpuFences();
#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
        deliverComputeReads();
#endif
        if (!pendingProgramDeletes_.empty() &&
            !programDeleteMustWait({deferredBuild_, parallelCompile_, !shaderContextAvailable(), linkingShaderCount()}))
            deletePendingPrograms();
        frameActive_ = true;
        fbW_ = w; fbH_ = h;
        deliverTextureReads();
#if defined(__EMSCRIPTEN__) && defined(AIVERSE_WEBGL_CONTEXT_ACCEPTANCE)
        // The pixel transfer is synchronous on WebGL2, but callbacks keep
        // the public RHI contract: delivered on the next beginFrame.
        auto completedWeb = std::move(webTextureReads_);
        webTextureReads_.clear();
        for (auto& result : completedWeb)
            if (result.callback) result.callback(std::move(result.value));
#endif
        // Each real native GLES/GL submission has a monotonic owner-frame
        // identity. The async readback's GLsync, not this counter, proves
        // GPU completion before the callback is delivered.
        if(++frameSerial_==0)++frameSerial_;
        deliverPixelReads();
        uboOffset_ = 0;
        for (auto& d : slotData_) d.clear();
        if (uboPool_) poolBeginFrame();
        invalidateGlState();
#if !defined(__EMSCRIPTEN__) && !defined(__APPLE__)
        glBindBuffer(GL_UNIFORM_BUFFER, ubo_);
        glBufferData(GL_UNIFORM_BUFFER, kUniformRingSize, nullptr, GL_STREAM_DRAW); // orphan the ring
#endif
        glBindVertexArray(vao_);
    }
    void endFrame() override {
        activateWindow();
        completeFrame();
#if defined(__ANDROID__)
        logProgramBuilds();
#endif
#if defined(_WIN32)
        if(window_ && !window_->present())gpuTimelineFailed_=true;
#endif
    }
    void completeFrame() { // external EGL/WGL/browser owners still swap themselves
#if defined(__APPLE__) || defined(_WIN32)
        if (scopeActive_) endGpuScope();
        if (queryActive_) {glEndQuery(GL_TIME_ELAPSED);queryActive_=false;glFlush();}
#elif !defined(AIVERSE_GL_LOADER) && !defined(__EMSCRIPTEN__)
        endGlesTimer();
#endif
        if (uboPool_) poolEndFrame();
#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
        if(compute_.active()){endCompute();compute_.fail();}
#endif
        if (frameActive_) {
            GLsync sync = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
            if (sync) {
                gpuFences_.push_back({nextGpuToken_,sync});
                glFlush(); // ensures this fence is submitted, no CPU wait
            } else {
                // No proof of GPU completion. Never advance completed token.
                // Any retired target with this token remains quarantined
                // until a true idle drain by its owner.
                gpuTimelineFailed_=true;
            }
            ++nextGpuToken_;
            frameActive_ = false;
        }
        if (!capture_) return;
        if(fbW_<=0||fbH_<=0){auto fn=std::move(capture_);capture_=nullptr;fn(0,0,{});return;}
        std::vector<uint8_t> px(size_t(fbW_) * size_t(fbH_) * 4);
        drainPendingGlErrors();
        GLint oldFbo=0,oldPack=4;
        glGetIntegerv(GL_FRAMEBUFFER_BINDING,&oldFbo);
        glGetIntegerv(GL_PACK_ALIGNMENT,&oldPack);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, fbW_, fbH_, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        const GLenum captureError=glGetError();
        glPixelStorei(GL_PACK_ALIGNMENT,oldPack);
        glBindFramebuffer(GL_FRAMEBUFFER,GLuint(oldFbo));
        if(captureError!=GL_NO_ERROR){auto fn=std::move(capture_);capture_=nullptr;fn(0,0,{});return;}
        const size_t row = size_t(fbW_) * 4;
        std::vector<uint8_t> tmp(row);
        for (int y = 0; y < fbH_ / 2; ++y) { // GL is bottom-up
            uint8_t* a = px.data() + size_t(y) * row;
            uint8_t* b = px.data() + size_t(fbH_ - 1 - y) * row;
            std::copy(a, a + row, tmp.data()); std::copy(b, b + row, a); std::copy(tmp.data(), tmp.data() + row, b);
        }
        auto fn = std::move(capture_);
        capture_ = nullptr;
        fn(fbW_, fbH_, std::move(px));
    }
    void captureNextFrameTagged(TaggedCaptureFn fn) override {
        // The readback runs in endFrame after frameActive_ is cleared, where frameSerial() is 0 by contract.
        // Tag the image with the serial of the frame it was read from (MARKUP rejected every GL/GLES capture).
        captureNextFrame([this,fn=std::move(fn)](int w,int h,std::vector<uint8_t> pixels){
            if(fn)fn(w>0&&h>0?frameSerial_:0,w,h,std::move(pixels));
        });
    }
    void captureNextFrame(CaptureFn fn) override { capture_ = std::move(fn); }
    bool captureTexture(TextureHandle source,CaptureFn fn) override {
        activateWindow();
        // Explicit debug/export path: GL requires a synchronous glReadPixels.
        // Do not invoke it during ordinary frame rendering or from a worker.
        auto* tex=textures_.get(source.id);
        if(!fn || !tex || (tex->fmt!=PixelFormat::RGBA8 &&
                           tex->fmt!=PixelFormat::RGBA8_sRGB) ||
           tex->w<=0 || tex->h<=0)return false;
        drainPendingGlErrors();
        GLint oldFbo=0,oldPack=4;
        glGetIntegerv(GL_FRAMEBUFFER_BINDING,&oldFbo);
        glGetIntegerv(GL_PACK_ALIGNMENT,&oldPack);
        const GLuint fbo=framebufferFor(source.id,0);
        glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE){
            glBindFramebuffer(GL_FRAMEBUFFER,GLuint(oldFbo));return false;
        }
        glPixelStorei(GL_PACK_ALIGNMENT,1);
        const int w=tex->w,h=tex->h;
        std::vector<uint8_t> pixels(size_t(w)*size_t(h)*4);
        glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
        const GLenum error=glGetError();
        glPixelStorei(GL_PACK_ALIGNMENT,oldPack);
        glBindFramebuffer(GL_FRAMEBUFFER,GLuint(oldFbo));
        if(error!=GL_NO_ERROR)return false;
        const size_t stride=size_t(w)*4;
        std::vector<uint8_t> scratch(stride);
        for(int y=0;y<h/2;++y) {
            auto* a=pixels.data()+size_t(y)*stride;
            auto* b=pixels.data()+size_t(h-1-y)*stride;
            std::copy(a,a+stride,scratch.data());
            std::copy(b,b+stride,a);
            std::copy(scratch.data(),scratch.data()+stride,b);
        }
        fn(w,h,std::move(pixels));
        return true;
    }


    bool readTextureAsync(TextureHandle h, TextureReadbackDesc request,
                          TextureReadFn callback) override {
        activateWindow();
#if defined(__EMSCRIPTEN__) && defined(AIVERSE_WEBGL_CONTEXT_ACCEPTANCE)
        // Opt-in acceptance-only, bounded synchronous WebGL2 GPU readback.
        // Browser WebGL2 does not permit portable mapping of a pack PBO.
        // Defer the callback to next beginFrame, NOT the pixel transfer.
        const GLTexture* t = textures_.get(h.id);
        if (!callback || inPass_ || !t || !t->id || t->renderbuffer ||
            t->compressed || t->samples != 1 ||
            (t->fmt != PixelFormat::RGBA8 && t->fmt != PixelFormat::RGBA8_sRGB) ||
            (t->dimension != TextureDimension::Texture2DArray &&
             t->dimension != TextureDimension::Texture2D) ||
            request.mipLevel < 0 || request.mipLevel >= t->levels ||
            request.arrayLayer < 0 || request.arrayLayer >= t->layers ||
            webTextureReads_.size() >= 16) return false;
        const int width=std::max(1,t->w>>request.mipLevel);
        const int height=std::max(1,t->h>>request.mipLevel);
        const size_t bytes=size_t(width)*size_t(height)*4u;
        if (bytes > (size_t(256)<<10)) return false;
        drainPendingGlErrors();
        GLint oldReadFbo=0,oldPackPbo=0,oldPackAlignment=4,oldReadBuffer=GL_BACK;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&oldReadFbo);
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&oldPackPbo);
        glGetIntegerv(GL_PACK_ALIGNMENT,&oldPackAlignment);
        glGetIntegerv(GL_READ_BUFFER,&oldReadBuffer);
        if(glGetError()!=GL_NO_ERROR) {
            error_="WebGL2 acceptance: could not read framebuffer/pixel-pack state";
            return false;
        }
        GLuint fbo=0;
        glGenFramebuffers(1,&fbo);
        if(!fbo) {
            error_="WebGL2 acceptance: framebuffer allocation failed";
            return false;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER,fbo);
        if(t->dimension==TextureDimension::Texture2DArray)
            glFramebufferTextureLayer(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
                                      t->id,request.mipLevel,request.arrayLayer);
        else
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
                                   GL_TEXTURE_2D,t->id,request.mipLevel);
        const bool complete=glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==
                            GL_FRAMEBUFFER_COMPLETE;
        TextureReadbackResult result;
        result.format=t->fmt;
        if(complete) {
            glReadBuffer(GL_COLOR_ATTACHMENT0);
            glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
            glPixelStorei(GL_PACK_ALIGNMENT,1);
            const size_t row=size_t(width)*4u;
            std::vector<uint8_t> glRows(bytes);
            glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,glRows.data());
            if(glGetError()==GL_NO_ERROR) {
                result.width=width;result.height=height;
                result.pixels.resize(bytes);
                // Render targets are bottom-up; uploaded rows are already
                // in CPU (top-left) order and must not be flipped.
                for(int y=0;y<height;++y)
                    std::memcpy(result.pixels.data()+size_t(y)*row,
                                glRows.data()+size_t(t->renderTarget ? height-1-y : y)*row,row);
            }
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER,GLuint(oldReadFbo));
        glReadBuffer(GLenum(oldReadBuffer));
        glBindBuffer(GL_PIXEL_PACK_BUFFER,GLuint(oldPackPbo));
        glPixelStorei(GL_PACK_ALIGNMENT,oldPackAlignment);
        glDeleteFramebuffers(1,&fbo);
        if(!result.success() || glGetError()!=GL_NO_ERROR) {
            error_="WebGL2 acceptance: array mip/layer GPU readback failed";
            return false;
        }
        webTextureReads_.push_back({std::move(callback),std::move(result)});
        error_.clear();
        return true;
#elif defined(__EMSCRIPTEN__)
        (void)h; (void)request; (void)callback;
        error_="WebGL2: native asynchronous texture readback is unsupported";
        return false;
#else
        const GLTexture* t = textures_.get(h.id);
        if (!callback || inPass_ || !t || !t->id || t->compressed ||
            t->renderbuffer || t->samples != 1 ||
            (t->fmt != PixelFormat::RGBA8 &&
             t->fmt != PixelFormat::RGBA8_sRGB) ||
            request.mipLevel < 0 || request.mipLevel >= t->levels ||
            request.arrayLayer < 0 || textureReads_.size() >= 32)
            return false;
        if (t->dimension != TextureDimension::Texture2D &&
            t->dimension != TextureDimension::Texture2DArray &&
            t->dimension != TextureDimension::Cube &&
            t->dimension != TextureDimension::Texture3D)
            return false;
        const int layers = t->dimension == TextureDimension::Cube ? 6 :
            t->dimension == TextureDimension::Texture3D ?
                std::max(1,t->depth >> request.mipLevel) : t->layers;
        if (request.arrayLayer >= layers) return false;
        const int width = std::max(1, t->w >> request.mipLevel);
        const int height = std::max(1, t->h >> request.mipLevel);
        const size_t bytes = size_t(width) * size_t(height) * 4u;
        if (bytes > (size_t(256) << 20)) return false;
        drainPendingGlErrors();
        GLint oldReadFbo = 0, oldPackPbo = 0, oldPackAlignment = 4;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &oldReadFbo);
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &oldPackPbo);
        glGetIntegerv(GL_PACK_ALIGNMENT, &oldPackAlignment);
        GLuint fbo = 0, pbo = 0;
        glGenFramebuffers(1, &fbo);
        glGenBuffers(1, &pbo);
        if (!fbo || !pbo) {
            if (fbo) glDeleteFramebuffers(1, &fbo);
            if (pbo) glDeleteBuffers(1, &pbo);
            error_ = "GL: texture readback framebuffer/PBO allocation failed";
            return false;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        if (t->dimension == TextureDimension::Texture2DArray ||
            t->dimension == TextureDimension::Texture3D)
            glFramebufferTextureLayer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                      t->id, request.mipLevel, request.arrayLayer);
        else
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                t->dimension == TextureDimension::Cube ?
                  GL_TEXTURE_CUBE_MAP_POSITIVE_X + GLenum(request.arrayLayer) :
                  GL_TEXTURE_2D,
                t->id, request.mipLevel);
        const bool complete = glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) ==
                              GL_FRAMEBUFFER_COMPLETE;
        if (complete) {
            glReadBuffer(GL_COLOR_ATTACHMENT0);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo);
            glBufferData(GL_PIXEL_PACK_BUFFER, GLsizeiptr(bytes), nullptr, GL_STREAM_READ);
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        }
        const GLenum pendingError = glGetError();
        GLsync fence = nullptr;
        if (complete && pendingError == GL_NO_ERROR)
            fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, GLuint(oldPackPbo));
        glPixelStorei(GL_PACK_ALIGNMENT, oldPackAlignment);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(oldReadFbo));
        glDeleteFramebuffers(1, &fbo);
        if (!fence || glGetError() != GL_NO_ERROR) {
            if (fence) glDeleteSync(fence);
            glDeleteBuffers(1, &pbo);
            error_ = "GL: texture readback attachment, transfer or sync failed";
            return false;
        }
        // A fence is not a CPU wait; flushing only submits pending commands.
        glFlush();
        textureReads_.push_back({pbo, fence, width, height, t->fmt, std::move(callback),
                                 t->renderTarget});
        return true;
#endif
    }

    void deliverTextureReads() {
        struct Completed {
            TextureReadFn callback;
            TextureReadbackResult result;
        };
        std::vector<Completed> completed;
        for (size_t i = 0; i < textureReads_.size();) {
            GLTextureRead& read = textureReads_[i];
            const GLenum status = glClientWaitSync(read.fence, 0, 0);
            if (status == GL_TIMEOUT_EXPIRED) { ++i; continue; }
            TextureReadbackResult result;
            result.format = read.format;
            if (status == GL_ALREADY_SIGNALED || status == GL_CONDITION_SATISFIED) {
                const size_t row = size_t(read.width)*4u;
                const size_t bytes = row*size_t(read.height);
                GLint oldPbo = 0;
                glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &oldPbo);
                glBindBuffer(GL_PIXEL_PACK_BUFFER, read.pbo);
#if defined(__EMSCRIPTEN__)
                // WebGL2 has no buffer mapping; getBufferSubData copies the PBO
                // after the fence, which is the browser's non-blocking path.
                std::vector<uint8_t> staging(bytes);
                for (int i = 0; i < 8 && glGetError() != GL_NO_ERROR; ++i) {}   // clear stale flags: only this copy decides
                glGetBufferSubData(GL_PIXEL_PACK_BUFFER, 0, GLsizeiptr(bytes), staging.data());
                const uint8_t* p = glGetError() == GL_NO_ERROR ? staging.data() : nullptr;
                if (p) {
                    result.width = read.width;
                    result.height = read.height;
                    result.pixels.resize(bytes);
                    for (int y=0;y<read.height;++y)
                        std::memcpy(result.pixels.data()+size_t(y)*row,
                                    p+size_t(read.height-1-y)*row, row);
                }
#else
                const uint8_t* p = static_cast<const uint8_t*>(
                    glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, GLsizeiptr(bytes), GL_MAP_READ_BIT));
                if (p) {
                    result.width = read.width;
                    result.height = read.height;
                    result.pixels.resize(bytes);
                    for (int y=0;y<read.height;++y)
                        std::memcpy(result.pixels.data()+size_t(y)*row,
                                    p+size_t(read.flipRows ? read.height-1-y : y)*row, row);
                    if (glUnmapBuffer(GL_PIXEL_PACK_BUFFER) != GL_TRUE) {
                        result = {};
                        result.format = read.format;
                    }
                }
#endif
                glBindBuffer(GL_PIXEL_PACK_BUFFER, GLuint(oldPbo));
            }
            glDeleteSync(read.fence);
            glDeleteBuffers(1, &read.pbo);
            completed.push_back({std::move(read.callback),std::move(result)});
            textureReads_.erase(textureReads_.begin()+ptrdiff_t(i));
        }
        for (auto& item : completed)
            if (item.callback) item.callback(std::move(item.result));
    }

    bool supportsRenderTargetPasses() const override { return true; }

    bool beginRenderTargets(const RenderTargetPassDesc& desc) override {
        activateWindow();
        if (!validateRenderTargetPassDesc(desc) || inPass_) {
            error_ = "GL: invalid or nested render target pass";
            return false;
        }
        GLint maxColors = 0, maxDraws = 0;
        glGetIntegerv(GL_MAX_COLOR_ATTACHMENTS, &maxColors);
        glGetIntegerv(GL_MAX_DRAW_BUFFERS, &maxDraws);
        if (desc.colorCount > maxColors || desc.colorCount > maxDraws) {
            error_ = "GL: MRT attachment count exceeds device limits";
            return false;
        }
        auto validate = [&](const RenderTargetAttachment& a, bool wantDepth, int& w, int& h) {
            const GLTexture* t = textures_.get(a.texture.id);
            if (!t || !t->id || !t->renderTarget || t->compressed ||
                a.mipLevel < 0 || a.mipLevel >= t->levels || a.arrayLayer < 0 ||
                (t->renderbuffer && (a.mipLevel != 0 || a.arrayLayer != 0)) ||
                t->dimension == TextureDimension::Texture1D ||
                (wantDepth ? t->fmt != PixelFormat::Depth :
                             (t->fmt != PixelFormat::RGBA8 && t->fmt != PixelFormat::RGBA8_sRGB &&
                              t->fmt != PixelFormat::RGBA16F))) return false;
            const int slices = t->dimension == TextureDimension::Texture3D ?
                               std::max(1, t->depth >> a.mipLevel) :
                               t->dimension == TextureDimension::Cube ? 6 : t->layers;
            if (a.arrayLayer >= slices) return false;
            w = std::max(1, t->w >> a.mipLevel);
            h = std::max(1, t->h >> a.mipLevel);
            return true;
        };
        int width = 0, height = 0;
        const GLTexture* colors[kMaxRenderTargetColors]{};
        const GLTexture* depth = nullptr;
        int sampleCount = 0;
        bool allHdr = desc.colorCount > 0, anySrgb = false;
        std::array<GLResolve, kMaxRenderTargetColors> resolves{};
        for (int i = 0; i < desc.colorCount; ++i) {
            int w = 0, h = 0;
            const auto& attachment = desc.colors[size_t(i)];
            if (!validate(attachment, false, w, h) ||
                (width && (width != w || height != h))) {
                error_ = "GL: color mip/layer unsupported or attachment sizes differ";
                return false;
            }
            const GLTexture* t = textures_.get(attachment.texture.id);
            // Desktop GL and GLES3 support heterogeneous color attachments.
            // Each slot is checked against its corresponding PipelineDesc
            // format at setPipeline(); do not force attachment 0's format on
            // the other outputs.
            if (sampleCount && sampleCount != t->samples) {
                error_ = "GL: MRT attachments have mismatched sample counts";
                return false;
            }
            sampleCount = t->samples;
            if (attachment.resolveTexture.valid()) {
                const GLTexture* destination = textures_.get(attachment.resolveTexture.id);
                const bool validResolve = t->renderbuffer && t->samples > 1 &&
                    destination && !destination->renderbuffer &&
                    destination->samples == 1 && destination->renderTarget &&
                    !destination->compressed && destination->fmt == t->fmt &&
                    destination->dimension == TextureDimension::Texture2D &&
                    attachment.resolveArrayLayer == 0 &&
                    attachment.resolveMipLevel >= 0 &&
                    attachment.resolveMipLevel < destination->levels &&
                    std::max(1, destination->w >> attachment.resolveMipLevel) == w &&
                    std::max(1, destination->h >> attachment.resolveMipLevel) == h;
                if (!validResolve) {
                    error_ = "GL: resolve requires multisampled source and matching single-sample destination";
                    return false;
                }
                for (int prior = 0; prior < i; ++prior)
                    if (resolves[size_t(prior)].dst == attachment.resolveTexture.id) {
                        error_ = "GL: resolve destination cannot alias another output";
                        return false;
                    }
                resolves[size_t(i)] = {attachment.resolveTexture.id,
                                       attachment.resolveMipLevel, attachment.resolveArrayLayer};
            } else if (t->samples > 1) {
                // A multisample attachment without a resolve is legal for
                // transient outputs, but cannot later be sampled as a texture.
            }
            explicitPassFormats_[size_t(i)] = t->fmt;
            allHdr &= t->fmt == PixelFormat::RGBA16F;
            anySrgb |= t->fmt == PixelFormat::RGBA8_sRGB;
            colors[i] = t;
            width = w; height = h;
        }
        if (desc.depth.texture.valid()) {
            int w = 0, h = 0;
            if (!validate(desc.depth, true, w, h) ||
                (width && (width != w || height != h))) {
                error_ = "GL: depth mip/layer unsupported or extent mismatch";
                return false;
            }
            depth = textures_.get(desc.depth.texture.id);
            if (sampleCount && sampleCount != depth->samples) {
                error_ = "GL: depth and MRT sample counts differ";
                return false;
            }
            sampleCount = depth->samples;
            if (!width) { width = w; height = h; }
        }
        if (!width || !height) return false;
        auto attach = [&](GLenum attachment, const GLTexture* tex,
                          const RenderTargetAttachment& a) {
            if (!tex) return;
            if (tex->renderbuffer) {
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, attachment, GL_RENDERBUFFER, tex->id);
            } else if (tex->dimension == TextureDimension::Texture2D) {
                glFramebufferTexture2D(GL_FRAMEBUFFER, attachment,
                                       GL_TEXTURE_2D, tex->id, a.mipLevel);
            } else if (tex->dimension == TextureDimension::Cube) {
                glFramebufferTexture2D(GL_FRAMEBUFFER, attachment,
                    GL_TEXTURE_CUBE_MAP_POSITIVE_X + GLenum(a.arrayLayer),
                    tex->id, a.mipLevel);
            } else {
                glFramebufferTextureLayer(GL_FRAMEBUFFER, attachment, tex->id,
                                          a.mipLevel, a.arrayLayer);
            }
        };
        GLint previousFbo = 0;
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFbo);
        GLuint framebuffer = 0;
        glGenFramebuffers(1, &framebuffer);
        if (!framebuffer) {
            error_ = "GL: framebuffer creation failed";
            return false;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        GLenum drawBuffers[kMaxRenderTargetColors]{};
        for (int i = 0; i < desc.colorCount; ++i) {
            const GLenum slot = GL_COLOR_ATTACHMENT0 + GLenum(i);
            attach(slot, colors[i], desc.colors[size_t(i)]);
            drawBuffers[i] = slot;
        }
        if (depth) attach(GL_DEPTH_ATTACHMENT, depth, desc.depth);
        const GLenum none = GL_NONE;
        glDrawBuffers(desc.colorCount > 0 ? desc.colorCount : 1,
                      desc.colorCount > 0 ? drawBuffers : &none);
        glReadBuffer(desc.colorCount > 0 ? GL_COLOR_ATTACHMENT0 : GL_NONE);
        const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) ==
                                  GL_FRAMEBUFFER_COMPLETE &&
                              glGetError() == GL_NO_ERROR;
        if (!complete) {
            glBindFramebuffer(GL_FRAMEBUFFER, GLuint(previousFbo));
            glDeleteFramebuffers(1, &framebuffer);
            error_ = "GL: selected MRT mip/layer framebuffer incomplete";
            return false;
        }
        scopedFbo_ = framebuffer;
        scopedResolves_ = resolves;
        inPass_ = true;
        passRequiresLinked_ = desc.requireLinkedPrograms;
        explicitPassSamples_ = sampleCount;
        explicitPassColors_ = desc.colorCount;
        passW_ = width; passH_ = height;
        // Auto-create the old uniform HDR shader variant only for all-HDR MRT.
        // A mixed HDR/UNORM pass must use the caller's explicit per-slot
        // PipelineDesc.colorFormat/additionalColorFormats instead.
        hdrPass_ = allHdr;
        glBindVertexArray(vao_);
        invalidateGlState(); // pass setup changes masks and texture bindings
        glDisable(GL_SCISSOR_TEST);
        if (anySrgb && info_.backend == Backend::GL33 && !srgbWrite_) {
            glEnable(kGL_FRAMEBUFFER_SRGB);
            srgbWrite_ = true;
        }
        glViewport(0, 0, width, height);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        // glClear(GL_COLOR_BUFFER_BIT) would erase *all* attachments with the
        // same value. Per-attachment clears preserve unrelated render outputs.
        for (int i = 0; i < desc.colorCount; ++i) {
            const auto& attachment = desc.colors[size_t(i)];
            if (attachment.clear)
                glClearBufferfv(GL_COLOR, i, attachment.clearColor);
        }
        if (depth && desc.depth.clear) {
            glDepthMask(GL_TRUE);
            glClearBufferfv(GL_DEPTH, 0, &desc.clearDepth);
        }
        pipelineId_ = 0;
        return true;
    }

    // Native GLES3/GL33: one-pixel async PBO readback guarded by GLsync.
    // Emscripten/WebGL2 and WGL loader return unsupported; they retain the
    // CPU BVH picker until a correct platform-specific delivery path exists.
    bool readTexturePixelAsync(TextureHandle h,int x,int y,
                               PixelReadFn callback) override {
        activateWindow();
#if defined(AIVERSE_GL_LOADER) || defined(__EMSCRIPTEN__)
        (void)h;(void)x;(void)y;(void)callback;
        return false;
#else
        auto* texture=textures_.get(h.id);
        if(!frameActive_ || inPass_ || !texture ||
           texture->fmt!=PixelFormat::RGBA8 ||
           !callback || x<0 || y<0 ||
           x>=texture->w || y>=texture->h ||
           pixelReads_.size()>=32u)return false;
        GLint previousRead=0,previousDraw=0,previousPack=0,
              previousAlignment=0;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&previousRead);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&previousDraw);
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&previousPack);
        glGetIntegerv(GL_PACK_ALIGNMENT,&previousAlignment);
        auto restore=[&]() {
            glBindBuffer(GL_PIXEL_PACK_BUFFER,GLuint(previousPack));
            glBindFramebuffer(GL_READ_FRAMEBUFFER,GLuint(previousRead));
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER,GLuint(previousDraw));
            glPixelStorei(GL_PACK_ALIGNMENT,previousAlignment);
        };
        const auto framebuffer=framebufferFor(h.id,0);
        glBindFramebuffer(GL_READ_FRAMEBUFFER,framebuffer);
        if(glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
            restore();
            return false;
        }
        GLuint pbo=0;
        glGenBuffers(1,&pbo);
        if(!pbo){restore();return false;}
        glBindBuffer(GL_PIXEL_PACK_BUFFER,pbo);
        glBufferData(GL_PIXEL_PACK_BUFFER,4,nullptr,GL_STREAM_READ);
        glPixelStorei(GL_PACK_ALIGNMENT,1);
        // Native GLES/GL framebuffers use bottom-left coordinates.
        glReadPixels(x,texture->h-1-y,1,1,
                     GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
        if(glGetError()!=GL_NO_ERROR) {
            restore();
            glDeleteBuffers(1,&pbo);
            return false;
        }
        GLsync fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
        glFlush();
        restore();
        if(!fence) {
            glDeleteBuffers(1,&pbo);
            return false;
        }
        pixelReads_.push_back({pbo,fence,std::move(callback)});
        return true;
#endif
    }
    void deliverPixelReads() {
#if !defined(AIVERSE_GL_LOADER) && !defined(__EMSCRIPTEN__)
        std::vector<std::pair<PixelReadFn,std::vector<std::uint8_t>>> ready;
        for(auto it=pixelReads_.begin();it!=pixelReads_.end();) {
            const GLenum status=glClientWaitSync(it->fence,0,0);
            if(status==GL_TIMEOUT_EXPIRED){++it;continue;}
            std::vector<std::uint8_t> rgba;
            if(status==GL_ALREADY_SIGNALED ||
               status==GL_CONDITION_SATISFIED) {
                GLint previousPack=0;
                glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&previousPack);
                glBindBuffer(GL_PIXEL_PACK_BUFFER,it->pbo);
                auto* bytes=static_cast<const std::uint8_t*>(
                    glMapBufferRange(GL_PIXEL_PACK_BUFFER,0,4,GL_MAP_READ_BIT));
                if(bytes) {
                    rgba.assign(bytes,bytes+4);
                    glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
                }
                glBindBuffer(GL_PIXEL_PACK_BUFFER,GLuint(previousPack));
            }
            glDeleteSync(it->fence);
            glDeleteBuffers(1,&it->pbo);
            ready.emplace_back(std::move(it->callback),std::move(rgba));
            it=pixelReads_.erase(it);
        }
        // Deliver after mutation so callbacks can schedule additional work.
        for(auto& item:ready)if(item.first)item.first(std::move(item.second));
#endif
    }

    void beginPass(const PassDesc& d) override {
        activateWindow();
        explicitPassColors_ = -1;
        explicitPassSamples_ = 0;
        scopedResolves_ = {};
        inPass_ = true;
        passRequiresLinked_ = d.requireLinkedPrograms;
        const auto* color = textures_.get(d.colorTarget.id);
        hdrPass_ = color && color->fmt == PixelFormat::RGBA16F;
        glBindVertexArray(vao_);
        glDisable(GL_SCISSOR_TEST);
        invalidateGlState(); // clears below change masks; framebuffers may bind textures
        passW_ = fbW_; passH_ = fbH_;
        if (d.colorTarget.valid() || d.depthTarget.valid()) {
            glBindFramebuffer(GL_FRAMEBUFFER, framebufferFor(d.colorTarget.id, d.depthTarget.id));
            auto* t = textures_.get(d.colorTarget.valid() ? d.colorTarget.id : d.depthTarget.id);
            if (t) { passW_ = t->w; passH_ = t->h; }
            auto* c = textures_.get(d.colorTarget.id);
            if (c && c->fmt == PixelFormat::RGBA8_sRGB && info_.backend == Backend::GL33 && !srgbWrite_) {
                glEnable(kGL_FRAMEBUFFER_SRGB);   // desktop GL encodes (and blends in linear) only when asked
                srgbWrite_ = true;
            }
        } else {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }
        glViewport(0, 0, passW_, passH_);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        GLbitfield mask = 0;
        if (d.clearColorEnabled) { glClearColor(d.clearColor[0], d.clearColor[1], d.clearColor[2], d.clearColor[3]); mask |= GL_COLOR_BUFFER_BIT; }
        if (d.clearDepthEnabled) {
            glDepthMask(GL_TRUE);
#if defined(AIVERSE_GL_LOADER)
            glClearDepth(d.clearDepth);
#else
            glClearDepthf(d.clearDepth);
#endif
            mask |= GL_DEPTH_BUFFER_BIT;
        }
        if (mask) glClear(mask);
        pipelineId_ = 0;
    }
    void endPass() override {
        activateWindow();
        // Resolve each color output independently. GL blits read from the
        // selected multisample color attachment into a temporary single-
        // sample framebuffer. This works on GL3.3, GLES3 and WebGL2 without
        // sampling multisample textures (which are not portable on GLES3).
        if (scopedFbo_ && explicitPassSamples_ > 1) {
            for (int i = 0; i < explicitPassColors_; ++i) {
                const GLResolve& res = scopedResolves_[size_t(i)];
                if (!res.dst) continue;
                const GLTexture* dst = textures_.get(res.dst);
                if (!dst || dst->renderbuffer) {
                    error_ = "GL: resolve destination was destroyed before endPass";
                    continue;
                }
                GLuint fbo = 0;
                glGenFramebuffers(1, &fbo);
                if (!fbo) { error_ = "GL: resolve framebuffer allocation failed"; continue; }
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
                glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                       GL_TEXTURE_2D, dst->id, res.mip);
                const GLenum draw = GL_COLOR_ATTACHMENT0;
                glDrawBuffers(1, &draw);
                if (glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
                    glBindFramebuffer(GL_READ_FRAMEBUFFER, scopedFbo_);
                    glReadBuffer(GL_COLOR_ATTACHMENT0 + GLenum(i));
                    glBlitFramebuffer(0, 0, passW_, passH_, 0, 0, passW_, passH_,
                                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
                    if (glGetError() != GL_NO_ERROR)
                        error_ = "GL: multisample resolve blit failed";
                } else {
                    error_ = "GL: resolve destination framebuffer incomplete";
                }
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
                glDeleteFramebuffers(1, &fbo);
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (scopedFbo_) { glDeleteFramebuffers(1, &scopedFbo_); scopedFbo_ = 0; }
        scopedResolves_ = {};
        inPass_ = false;
        passRequiresLinked_ = false;
        explicitPassSamples_ = 0;
        explicitPassColors_ = -1;
        glDisable(GL_POLYGON_OFFSET_FILL);
        gl_.raster = false;
        if (srgbWrite_) { glDisable(kGL_FRAMEBUFFER_SRGB); srgbWrite_ = false; }
        passW_ = fbW_; passH_ = fbH_;
    }

    // Copy a finished RGBA8 render target into a framebuffer the device does not own (the WebXR layer framebuffer,
    // roadmap xr-ar X9b), at a destination viewport. Call inside a frame, outside a pass. Borrowed name, not retained.
    bool blitToFramebuffer(TextureHandle source,GLuint destination,int x,int y,int width,int height) {
        const auto* src=textures_.get(source.id);
        if(!gpuHealthy() || !frameActive_ || inPass_ || !src || !src->renderTarget || src->renderbuffer ||
           (src->fmt!=PixelFormat::RGBA8 && src->fmt!=PixelFormat::RGBA8_sRGB) ||
           src->dimension!=TextureDimension::Texture2D || src->samples!=1 || width<=0 || height<=0)return false;
        drainPendingGlErrors();
        const auto read=framebufferFor(source.id,0);
        if(!read)return false;
        glBindFramebuffer(GL_READ_FRAMEBUFFER,read);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,destination);
        glDisable(GL_SCISSOR_TEST);
        if(info_.backend==Backend::GL33)glDisable(kGL_FRAMEBUFFER_SRGB);  // display-encoded bytes: no second encode
        const bool complete=glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE &&
                            glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
        if(complete)glBlitFramebuffer(0,0,src->w,src->h,x,y,x+width,y+height,GL_COLOR_BUFFER_BIT,GL_LINEAR);
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        srgbWrite_=false;
        invalidateGlState();
        return complete && glGetError()==GL_NO_ERROR;
    }

#if defined(_WIN32)
    bool activateWgl() {
        return info_.backend==Backend::GL33 && (window_ ? window_->activate() :
            externalContext_ && externalContext_==wglGetCurrentContext());
    }
    bool blitExternal(TextureHandle source,GLuint destination,int width,int height) {
        const auto* src=textures_.get(source.id);
        if(!activateWgl() || !gpuHealthy() || !frameActive_ || inPass_ || !destination ||
           !src || src->id==destination || !src->renderTarget || src->renderbuffer ||
           src->fmt!=PixelFormat::RGBA8 || src->dimension!=TextureDimension::Texture2D ||
           src->samples!=1 || src->w!=width || src->h!=height)return false;
        drainPendingGlErrors();
        const auto read=framebufferFor(source.id,0);
        GLuint draw=0;
        glGenFramebuffers(1,&draw);
        if(!read || !draw) {
            if(draw)glDeleteFramebuffers(1,&draw);
            glBindFramebuffer(GL_FRAMEBUFFER,0);
            invalidateGlState();
            return false;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER,read);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,draw);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,destination,0);
        glDisable(GL_SCISSOR_TEST);
        // LENS supplies display-encoded LDR bytes. Avoid a second sRGB encode.
        glDisable(kGL_FRAMEBUFFER_SRGB);
        const bool complete=glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE &&
                            glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
        if(complete)glBlitFramebuffer(0,0,width,height,0,0,width,height,GL_COLOR_BUFFER_BIT,GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        glDeleteFramebuffers(1,&draw);
        glFlush();
        invalidateGlState();
        return complete && glGetError()==GL_NO_ERROR;
    }
#endif
    bool copyColor(TextureHandle from, TextureHandle to) override {
        activateWindow();
        auto* dst = textures_.get(to.id);
        if (!dst || dst->renderbuffer || (dst->fmt != PixelFormat::RGBA8&&dst->fmt!=PixelFormat::RGBA16F)) return false;
        const bool hdr=dst->fmt==PixelFormat::RGBA16F;
        if(hdr){
            // No format conversion, feedback alias or default framebuffer
            // for HDR. Both single-sample color attachments must be exact.
            const auto* src=textures_.get(from.id);
            if(!gpuHealthy()||!frameActive_||inPass_||!hdr_||!src||from==to||src->renderbuffer||
               src->fmt!=dst->fmt||!src->renderTarget||!dst->renderTarget||
               src->dimension!=TextureDimension::Texture2D||dst->dimension!=TextureDimension::Texture2D||
               src->samples!=1||dst->samples!=1||src->w!=dst->w||src->h!=dst->h)return false;
#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
            if(compute_.active())return false;
            if(src->storage){
                drainPendingGlErrors();if(!gpuHealthy())return false;
                compute_.memoryBarrier();
                if(glGetError()!=GL_NO_ERROR){compute_.fail();error_="GL: HDR copy visibility barrier failed";return false;}
            }
#endif
        }
        int sw = fbW_, sh = fbH_;
        if (from.valid()) {
            auto* src = textures_.get(from.id);
            if (!src || src->renderbuffer) return false;
            sw = src->w; sh = src->h;
        }
        if (sw != dst->w || sh != dst->h) return false;
        drainPendingGlErrors();if(!gpuHealthy())return false;
        // a blit (not glCopyTexSubImage2D): converts RGB8 / multisampled default framebuffers too
        const GLuint readFbo = from.valid() ? framebufferFor(from.id, 0) : 0, drawFbo = framebufferFor(to.id, 0);  // may bind while creating
        glBindFramebuffer(GL_READ_FRAMEBUFFER, readFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, drawFbo);
        glDisable(GL_SCISSOR_TEST);
        const bool complete=glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE&&
                            glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
        if(complete)glBlitFramebuffer(0, 0, sw, sh, 0, 0, sw, sh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        const auto e=glGetError();if(e==0x0507)gpuTimelineFailed_=true;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        invalidateGlState();
        if(!complete||e!=GL_NO_ERROR){error_="GL color copy failed";return false;}
        return true;
    }

    bool copyColorDepth(TextureHandle srcColor,TextureHandle srcDepth,
                        TextureHandle dstColor,TextureHandle dstDepth) override {
        // GLES offscreen only. No default framebuffer/MSAA, conversion,
        // mip/layer selection, compute visibility or attachment feedback.
        if(info_.backend!=Backend::GLES3||info_.renderTargetFlipY||
           !frameActive_||inPass_||!gpuHealthy()||srgbWrite_)return false;
#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
        if(compute_.active())return false;
#endif
        const TextureHandle handles[]={srcColor,srcDepth,dstColor,dstDepth};
        for(int i=0;i<4;++i){
            if(!handles[i].valid())return false;
            for(int j=0;j<i;++j)if(handles[i]==handles[j])return false;
        }
        const auto* sc=textures_.get(srcColor.id);
        const auto* sd=textures_.get(srcDepth.id);
        const auto* dc=textures_.get(dstColor.id);
        const auto* dd=textures_.get(dstDepth.id);
        if(!sc||!sd||!dc||!dd)return false;
        const auto attachment=[&](const GLTexture* t) {
            return t->renderTarget&&!t->renderbuffer&&!t->storage&&!t->compare&&
                !t->compressed&&!t->mips&&t->levels==1&&t->samples==1&&
                t->dimension==TextureDimension::Texture2D&&t->target==GL_TEXTURE_2D&&
                t->w==sc->w&&t->h==sc->h&&t->w>0&&t->h>0;
        };
        if(!attachment(sc)||!attachment(sd)||!attachment(dc)||!attachment(dd)||
           (sc->fmt!=PixelFormat::RGBA8&&sc->fmt!=PixelFormat::RGBA16F)||
           sc->fmt!=dc->fmt||sd->fmt!=PixelFormat::Depth||dd->fmt!=PixelFormat::Depth)
            return false;
        drainPendingGlErrors();if(!gpuHealthy())return false;
        const GLuint readFbo=framebufferFor(srcColor.id,srcDepth.id);
        const GLuint drawFbo=framebufferFor(dstColor.id,dstDepth.id);
        glBindFramebuffer(GL_READ_FRAMEBUFFER,readFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,drawFbo);
        glDisable(GL_SCISSOR_TEST);
        const bool complete=readFbo&&drawFbo&&
            glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE&&
            glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
        const auto setupError=glGetError();
        if(complete&&setupError==GL_NO_ERROR)
            glBlitFramebuffer(0,0,sc->w,sc->h,0,0,sc->w,sc->h,
                              GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT,GL_NEAREST);
        const auto copyError=glGetError();
        if(setupError==0x0507||copyError==0x0507)gpuTimelineFailed_=true;
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        invalidateGlState();
        if(!complete||setupError!=GL_NO_ERROR||copyError!=GL_NO_ERROR){
            // A failed setup may have cached an incomplete or zero-name FBO.
            // Discard both pair entries before the caller opens its fallback
            // pass; attachments themselves remain owned by their textures.
            for(auto it=fbos_.begin();it!=fbos_.end();){
                const bool source=it->color==srcColor.id&&it->depth==srcDepth.id;
                const bool destination=it->color==dstColor.id&&it->depth==dstDepth.id;
                if(source||destination){
                    if(it->fbo)glDeleteFramebuffers(1,&it->fbo);
                    it=fbos_.erase(it);
                }else ++it;
            }
            error_="GL exact color/depth copy failed";return false;
        }
        return true;
    }

    void setViewport(const Rect& r) override { glViewport(r.x, passH_ - (r.y + r.h), r.w, r.h); }
    void setScissor(const Rect& r) override {
        if (r.w <= 0 || r.h <= 0) { glDisable(GL_SCISSOR_TEST); return; }
        glEnable(GL_SCISSOR_TEST);
        glScissor(r.x, passH_ - (r.y + r.h), r.w, r.h);
    }

    void setPipeline(PipelineHandle h) override {
        auto* p = pipelines_.get(h.id);
        if (p && hdrPass_ && !p->desc.depthOnly && p->desc.colorFormat != PixelFormat::RGBA16F) {
            h = hdrPipeline(h); p = pipelines_.get(h.id);
        }
        pipelineId_ = p ? h.id : 0;
        if (!p) return;
        const auto& d = p->desc;
        if (explicitPassColors_ >= 0) {
            if (d.sampleCount != explicitPassSamples_) {
                error_ = "GL: pipeline and MRT sample counts differ";
                pipelineId_ = 0;
                return;
            }
            const int pipelineColors = d.depthOnly ? 0 : d.colorAttachmentCount;
            if (pipelineColors != explicitPassColors_) {
                error_ = "GL: pipeline color output count differs from active MRT pass";
                pipelineId_ = 0;
                return;
            }
            for (int i = 0; i < explicitPassColors_; ++i) {
                const PixelFormat pipelineFormat = i == 0 ?
                    d.colorFormat : d.additionalColorFormats[i - 1];
                if (pipelineFormat != explicitPassFormats_[size_t(i)]) {
                    error_ = "GL: pipeline color format differs from MRT attachment slot";
                    pipelineId_ = 0;
                    return;
                }
            }
        }
        const bool known = gl_.raster;
        const GLuint program = programFor(d.shader.id);
        if (!program) { pipelineId_ = 0; return; }
        if (!known || gl_.program != program) { glUseProgram(program); gl_.program = program; }
        const int cull = d.cull == CullMode::None ? 0 : d.cull == CullMode::Back ? 1 : 2;
        if (!known || gl_.cull != cull) {
            if (cull == 0) glDisable(GL_CULL_FACE);
            else { glEnable(GL_CULL_FACE); glCullFace(cull == 1 ? GL_BACK : GL_FRONT); glFrontFace(GL_CCW); }
            gl_.cull = cull;
        }
        const int depthTest = d.depthTest ? 1 : 0;
        if (!known || gl_.depthTest != depthTest) {
            if (depthTest) { glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); } else glDisable(GL_DEPTH_TEST);
            gl_.depthTest = depthTest;
        }
        const int depthWrite = d.depthWrite ? 1 : 0;
        if (!known || gl_.depthWrite != depthWrite) { glDepthMask(depthWrite ? GL_TRUE : GL_FALSE); gl_.depthWrite = depthWrite; }
        const int colorWrite = d.colorWrite ? 1 : 0;
        if (!known || gl_.colorWrite != colorWrite) {
            const GLboolean cw = colorWrite ? GL_TRUE : GL_FALSE;
            glColorMask(cw, cw, cw, cw);
            gl_.colorWrite = colorWrite;
        }
        const int polygonOffset = d.depthBiasConstant != 0 || d.depthBiasSlope != 0 ? 1 : 0;
        if (!known || gl_.polygonOffset != polygonOffset ||
            (polygonOffset && (gl_.biasSlope != d.depthBiasSlope || gl_.biasConstant != d.depthBiasConstant))) {
            if (polygonOffset) {
                glEnable(GL_POLYGON_OFFSET_FILL);
                glPolygonOffset(d.depthBiasSlope, d.depthBiasConstant);
            } else glDisable(GL_POLYGON_OFFSET_FILL);
            gl_.polygonOffset = polygonOffset; gl_.biasSlope = d.depthBiasSlope; gl_.biasConstant = d.depthBiasConstant;
        }
        const int blend = int(d.blend);
        if (!known || gl_.blend != blend) {
        switch (d.blend) {
            case BlendMode::Opaque: glDisable(GL_BLEND); break;
            case BlendMode::Alpha:
                glEnable(GL_BLEND); glBlendEquation(GL_FUNC_ADD);
                glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
            case BlendMode::Additive:
                glEnable(GL_BLEND); glBlendEquation(GL_FUNC_ADD);
                glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ONE, GL_ONE); break;
            case BlendMode::AdditiveUnweighted:
                glEnable(GL_BLEND); glBlendEquation(GL_FUNC_ADD);
                glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ONE, GL_ONE); break;
            case BlendMode::Premultiplied:
                glEnable(GL_BLEND); glBlendEquation(GL_FUNC_ADD);
                glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
            case BlendMode::Multiply:
                glEnable(GL_BLEND); glBlendEquation(GL_FUNC_ADD);
                glBlendFuncSeparate(GL_DST_COLOR, GL_ZERO, GL_ZERO, GL_ONE); break;
            case BlendMode::Subtract:
                glEnable(GL_BLEND); glBlendEquationSeparate(GL_FUNC_REVERSE_SUBTRACT, GL_FUNC_ADD);
                glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE); break;
            case BlendMode::Screen:
                glEnable(GL_BLEND); glBlendEquation(GL_FUNC_ADD);
                glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
        }
            gl_.blend = blend;
        }
        gl_.raster = true;
        // The vertex layout is compared in applyAttribs(); no unconditional re-point.
    }
    void setVertexBuffer(BufferHandle b, size_t offset) override { vbId_ = b.id; vbOffset_ = offset; }
    void setIndexBuffer(BufferHandle b, size_t offset) override {
        ibId_ = b.id; ibOffset_ = offset;
        if (auto* ib = buffers_.get(b.id)) {
            if (!gl_.elementKnown || gl_.elementBuffer != ib->id) {
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ib->id);
                gl_.elementKnown = true; gl_.elementBuffer = ib->id;
            }
        }
    }
    void setTexture(int slot, TextureHandle h) override {
        if (slot < 0 || slot >= 16) return;
        auto* t = textures_.get(h.id);
        // Known unit with this texture and the default sampler: nothing to issue.
        if (t && !t->renderbuffer && gl_.unitKnown[slot] &&
            gl_.unitTarget[slot] == t->target && gl_.unitTexture[slot] == t->id) return;
        activeUnit(slot);
        // Default texture-specific filtering must not inherit a previously bound
        // independent sampler from bindTextureView.
        glBindSampler(GLuint(slot), 0);
        if (t && !t->renderbuffer) {
            glBindTexture(t->target, t->id);
            gl_.unitKnown[slot] = true; gl_.unitTarget[slot] = t->target; gl_.unitTexture[slot] = t->id;
        } else {
            gl_.unitKnown[slot] = false;
            if (t && t->renderbuffer)
                error_ = "GL: multisample renderbuffers cannot be bound as sampled textures";
            glBindTexture(GL_TEXTURE_2D, 0);
            glBindTexture(GL_TEXTURE_3D, 0);
            glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
            glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
        }
    }
    void setUniforms(int slot, const void* data, size_t size) override {
        if (slot < 0 || slot >= kMaxUniformSlots || size == 0) return;
        // The same block again (per-pass/per-material uniforms repeated for every
        // draw): the slot still holds exactly these bytes within this frame.
        auto& last = slotData_[slot];
        if (last.size() == size && std::memcmp(last.data(), data, size) == 0) return;
#if defined(__EMSCRIPTEN__) || defined(__APPLE__)
        // Metal-backed GL/ANGLE can copy a busy buffer on subData, even for disjoint ring ranges.
        // Orphan only this slot's small block instead of cloning the 1 MB ring per draw.
        glBindBuffer(GL_UNIFORM_BUFFER, slotUbos_[slot]);
        glBufferData(GL_UNIFORM_BUFFER, GLsizeiptr(size), data, GL_STREAM_DRAW);
        glBindBufferRange(GL_UNIFORM_BUFFER, GLuint(slot), slotUbos_[slot], 0, GLsizeiptr(size));
        last.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
        return;
#endif
        if (uboPool_) {
            poolUniforms(slot, data, size);
            last.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
            return;
        }
        size_t off = (uboOffset_ + uboAlign_ - 1) / uboAlign_ * uboAlign_;
        if (off + size > kUniformRingSize) { // ring exhausted: orphan and restart
            glBindBuffer(GL_UNIFORM_BUFFER, ubo_);
            glBufferData(GL_UNIFORM_BUFFER, kUniformRingSize, nullptr, GL_STREAM_DRAW);
            uboOffset_ = 0;
            // the other slots still point into the orphaned storage: upload their last data again
            for (int s = 0; s < kMaxUniformSlots; ++s)
                if (s != slot && !slotData_[s].empty()) writeUniforms(s, slotData_[s].data(), slotData_[s].size());
            off = (uboOffset_ + uboAlign_ - 1) / uboAlign_ * uboAlign_;
        }
        slotData_[slot].assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
        uboOffset_ = off;
        writeUniforms(slot, data, size);
    }
    // GLES (Android) uniform pool: glBufferSubData into the 1 MB ring that queued draws of the same frame
    // still reference makes Adreno copy the whole ring on every draw (simpleperf, Adreno 610: 65 % of the
    // game thread in kgsl_sharedmem_alloc under setUniforms). Every setUniforms gets its own small buffer
    // instead, from one of three per-frame pools; a pool is reused only after its frame's fence, so the
    // buffer is never busy and SubData neither copies nor allocates. AIVERSE_GL_UBO=ring restores the ring.
    struct UboPool { std::vector<GLuint> bufs; std::vector<size_t> caps; size_t next = 0; GLsync fence = nullptr; };
    static constexpr int kUboPools = 3;
    void poolUniforms(int slot, const void* data, size_t size) {
        UboPool& P = uboPools_[uboPoolIndex_];
        if (P.next == P.bufs.size()) { GLuint b = 0; glGenBuffers(1, &b); P.bufs.push_back(b); P.caps.push_back(0); }
        const GLuint b = P.bufs[P.next];
        size_t& cap = P.caps[P.next];
        ++P.next;
        glBindBuffer(GL_UNIFORM_BUFFER, b);
        if (cap < size) { cap = std::max<size_t>(size, 256); glBufferData(GL_UNIFORM_BUFFER, GLsizeiptr(cap), nullptr, GL_DYNAMIC_DRAW); }
        glBufferSubData(GL_UNIFORM_BUFFER, 0, GLsizeiptr(size), data);
        glBindBufferRange(GL_UNIFORM_BUFFER, GLuint(slot), b, 0, GLsizeiptr(size));
    }
    void poolBeginFrame() {
        uboPoolIndex_ = (uboPoolIndex_ + 1) % kUboPools;
        UboPool& P = uboPools_[uboPoolIndex_];
        if (P.fence) {   // normally long signaled (two frames ago)
            glClientWaitSync(P.fence, GL_SYNC_FLUSH_COMMANDS_BIT, GLuint64(1000000000));
            glDeleteSync(P.fence);
            P.fence = nullptr;
        }
        P.next = 0;
    }
    void poolEndFrame() {
        UboPool& P = uboPools_[uboPoolIndex_];
        if (P.fence) glDeleteSync(P.fence);
        P.fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    }
    void writeUniforms(int slot, const void* data, size_t size) {
        size_t off = (uboOffset_ + uboAlign_ - 1) / uboAlign_ * uboAlign_;
        glBindBuffer(GL_UNIFORM_BUFFER, ubo_);
        // Every write lands in a range no draw of this ring generation has used
        // (the ring is orphaned per frame and when exhausted), so an unsynchronized
        // map is safe. glBufferSubData into a buffer the GPU still reads makes many
        // drivers stall or copy the whole 1 MB ring on every draw.
#if defined(__EMSCRIPTEN__)
        void* mapped = nullptr; // WebGL2 has no buffer mapping (and uses per-slot blocks)
#else
        void* mapped = mapUniformsUnsynchronized_ ? glMapBufferRange(GL_UNIFORM_BUFFER, GLintptr(off), GLsizeiptr(size),
            GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_RANGE_BIT | GL_MAP_UNSYNCHRONIZED_BIT) : nullptr;
#endif
        if (mapped) {
            std::memcpy(mapped, data, size);
            if (!glUnmapBuffer(GL_UNIFORM_BUFFER)) glBufferSubData(GL_UNIFORM_BUFFER, GLintptr(off), GLsizeiptr(size), data);
        } else {
            glBufferSubData(GL_UNIFORM_BUFFER, GLintptr(off), GLsizeiptr(size), data);
        }
        glBindBufferRange(GL_UNIFORM_BUFFER, GLuint(slot), ubo_, GLintptr(off), GLsizeiptr(size));
        uboOffset_ = off + size;
    }

    void applyAttribs(int32_t baseVertex) {
        auto* pl = pipelines_.get(pipelineId_);
        auto* vb = buffers_.get(vbId_);
        if (!pl || !vb) return;
        const auto& d = pl->desc;
        const size_t base = vbOffset_ + size_t(baseVertex) * d.stride;
        bool same = !attribsDirty_ && gl_.attribsKnown && gl_.layoutBuffer == vb->id &&
            gl_.layoutBase == base && gl_.layoutStride == d.stride && gl_.layoutCount == d.attrCount;
        for (int i = 0; same && i < d.attrCount; ++i)
            same = gl_.layout[i].location == d.attrs[i].location && gl_.layout[i].format == d.attrs[i].format &&
                   gl_.layout[i].offset == d.attrs[i].offset;
        if (same) return;
        glBindBuffer(GL_ARRAY_BUFFER, vb->id);
        uint32_t wanted = 0;
        for (int i = 0; i < d.attrCount; ++i) if (d.attrs[i].location < 32) wanted |= 1u << d.attrs[i].location;
        // Unknown state: disable the legacy 0..7 range once, as before.
        const uint32_t enabled = gl_.attribsKnown ? gl_.enabledAttribs : 0xFFu;
        for (GLuint i = 0; i < 32; ++i)
            if ((enabled & ~wanted) & (1u << i)) glDisableVertexAttribArray(i);
        for (int i = 0; i < d.attrCount; ++i) {
            const auto& a = d.attrs[i];
            GLint n = 3; GLenum type = GL_FLOAT; GLboolean norm = GL_FALSE;
            switch (a.format) {
                case VertexFormat::Float2: n = 2; break;
                case VertexFormat::Float3: n = 3; break;
                case VertexFormat::Float4: n = 4; break;
                case VertexFormat::UByte4N: n = 4; type = GL_UNSIGNED_BYTE; norm = GL_TRUE; break;
                case VertexFormat::UByte4: n = 4; type = GL_UNSIGNED_BYTE; break;
            }
            if (a.location >= 32 || !gl_.attribsKnown || !(gl_.enabledAttribs & (1u << a.location)))
                glEnableVertexAttribArray(a.location);
            const size_t width = n * (type == GL_FLOAT ? sizeof(float) : 1u);
            const size_t offset = vb->planes ? vb->planes->address(vb->size, base, a.offset, width)
                                             : base + a.offset;
            glVertexAttribPointer(a.location, n, type, norm, GLsizei(vb->planes ? width : d.stride),
                                  reinterpret_cast<const void*>(offset));
        }
        gl_.attribsKnown = true; gl_.enabledAttribs = wanted;
        gl_.layoutBuffer = vb->id; gl_.layoutBase = base; gl_.layoutStride = d.stride; gl_.layoutCount = d.attrCount;
        for (int i = 0; i < d.attrCount && i < 8; ++i) gl_.layout[i] = d.attrs[i];
        attribsDirty_ = false;
        lastBaseVertex_ = baseVertex;
    }
    GLenum prim() { auto* p = pipelines_.get(pipelineId_); return p && p->desc.primitive == Primitive::Lines ? GL_LINES : GL_TRIANGLES; }

    void draw(uint32_t count, uint32_t first) override {
        if (!pipelines_.get(pipelineId_)) return;
        applyAttribs(0);
        glDrawArrays(prim(), GLint(first), GLsizei(count));
    }
    void drawIndexed(uint32_t count, uint32_t firstIndex, int32_t baseVertex, uint32_t instances) override {
        auto* pl = pipelines_.get(pipelineId_);
        if (!pl || !buffers_.get(ibId_)) return;
        const bool u32 = pl->desc.indexType == IndexType::UInt32;
        const size_t off = ibOffset_ + size_t(firstIndex) * (u32 ? 4 : 2);
        const GLenum indexType = u32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
        const void* indices = reinterpret_cast<const void*>(off);
        if (baseVertex != 0 && drawElementsBaseVertex_) {
            // Native base vertex: the attribute layout stays bound across pooled meshes.
            applyAttribs(0);
            if (instances > 1) drawElementsInstancedBaseVertex_(prim(), GLsizei(count), indexType, indices, GLsizei(instances), baseVertex);
            else drawElementsBaseVertex_(prim(), GLsizei(count), indexType, indices, baseVertex);
            return;
        }
        // ES 3.0 / WebGL2 lack glDrawElementsBaseVertex: emulate by offsetting attribute pointers.
        applyAttribs(baseVertex);
        if (instances > 1) glDrawElementsInstanced(prim(), GLsizei(count), indexType, indices, GLsizei(instances));
        else glDrawElements(prim(), GLsizei(count), indexType, indices);
    }

private:
#if defined(_WIN32)
    HGLRC externalContext_=wglGetCurrentContext();
    std::unique_ptr<WglWindow> window_;
#endif
    void activateWindow() const {
#if defined(_WIN32)
        if(window_ && !window_->activate())throw std::runtime_error("Cannot activate the OpenGL view on this thread");
#endif
    }
    std::deque<std::pair<uint64_t,GLsync>> gpuFences_;
    uint64_t nextGpuToken_ = 1;
    uint64_t completedGpuToken_ = 0;
    bool frameActive_ = false,gpuTimelineFailed_=false;
#if !defined(AIVERSE_GL_LOADER) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
    GlesComputeRuntime compute_;
    struct ComputeRead {GLuint staging{};GLsync sync{};size_t bytes{};BufferReadFn callback;};
    std::vector<ComputeRead> computeReads_;
#endif
    bool hdr_ = false;
    bool hdrPass_ = false;
    DeviceInfo info_;
    GLint fragmentSamplerLimit_ = 0;
    std::string error_;
    bool loggedStaleGlError_ = false;
    GLuint vao_ = 0, ubo_ = 0, currentProgram_ = 0;
#if defined(__EMSCRIPTEN__) || defined(__APPLE__)   // same guard as every use (Android: unused private field)
    GLuint slotUbos_[kMaxUniformSlots] = {};
#endif
    size_t uboAlign_ = 256, uboOffset_ = 0;
    bool etc2_ = false, s3tc_ = false, s3tcSrgb_ = false, bptc_ = false,
         astc_ = false, rgtc_ = false;
    bool anisotropy_ = false;
    float maxAnisotropy_ = 1.0f;
    bool srgbWrite_ = false;   // GL33: GL_FRAMEBUFFER_SRGB enabled for the current pass
    std::vector<uint8_t> slotData_[kMaxUniformSlots]; // last data per slot, re-uploaded when the ring is orphaned
    UboPool uboPools_[kUboPools];
    int uboPoolIndex_ = 0;
    bool uboPool_ = false;   // GLES: per-draw buffers from fenced pools (poolUniforms)
    int passW_ = 0, passH_ = 0;
    uint64_t frameSerial_=0; // native owner-frame identity (inPass_/frameActive_ declared above/below)
    std::vector<GLFramebuffer> fbos_;
    std::vector<GLTextureRead> textureReads_;
#if defined(__EMSCRIPTEN__) && defined(AIVERSE_WEBGL_CONTEXT_ACCEPTANCE)
    struct WebTextureRead {
        TextureReadFn callback;
        TextureReadbackResult value;
    };
    std::vector<WebTextureRead> webTextureReads_;
#endif
    struct GLResolve { uint32_t dst = 0; int mip = 0, layer = 0; };
    GLuint scopedFbo_ = 0;
    std::array<GLResolve, kMaxRenderTargetColors> scopedResolves_{};
    bool inPass_ = false;
    int explicitPassSamples_ = 0;
    int explicitPassColors_ = -1;
    std::array<PixelFormat, kMaxRenderTargetColors> explicitPassFormats_{};
    uint64_t nextRetirementToken_=1;
    std::map<uint64_t,GLsync> retirementFences_;
#if !defined(AIVERSE_GL_LOADER) && !defined(__EMSCRIPTEN__)
    struct PixelRead {
        GLuint pbo=0;
        GLsync fence=nullptr;
        PixelReadFn callback;
    };
    std::vector<PixelRead> pixelReads_;
#endif
    Pool<GLBuffer> buffers_;
    Pool<GLTexture> textures_;
    Pool<GLTextureView> views_;
    Pool<GLSampler> samplers_;
    Pool<GLShader> shaders_;
    Pool<GLPipeline> pipelines_;
    uint32_t pipelineId_ = 0, vbId_ = 0, ibId_ = 0; // ids, not pointers: pools may reallocate
    size_t vbOffset_ = 0, ibOffset_ = 0;
    bool attribsDirty_ = true;
    int32_t lastBaseVertex_ = 0;

    // Redundant-state filter, as in the GL backends of Unity, Unreal and Godot:
    // program, raster state, texture units, index buffer and the vertex layout
    // are issued only when they change. This device is the only GL state owner;
    // every path that changes the same state outside the draw calls invalidates
    // the affected part, and beginFrame()/beginPass() reset everything.
    struct GLStateCache {
        bool raster = false;   // program and raster fields below are known
        GLuint program = 0;
        int cull = -1, depthTest = -1, depthWrite = -1, colorWrite = -1, polygonOffset = -1, blend = -1;
        float biasSlope = 0, biasConstant = 0;
        int activeUnit = -1;
        bool unitKnown[16] = {};
        GLenum unitTarget[16] = {};
        GLuint unitTexture[16] = {};
        bool elementKnown = false;
        GLuint elementBuffer = 0;
        bool attribsKnown = false;
        uint32_t enabledAttribs = 0;
        uint32_t layoutStride = 0; int layoutCount = -1; VertexAttr layout[8] = {};
        GLuint layoutBuffer = 0; size_t layoutBase = 0;
    } gl_;
    void invalidateGlState() { gl_ = GLStateCache{}; attribsDirty_ = true; }
    void invalidateTextureUnits() { gl_.activeUnit = -1; for (bool& known : gl_.unitKnown) known = false; }
    void activeUnit(int slot) {
        if (gl_.activeUnit != slot) { glActiveTexture(GL_TEXTURE0 + GLenum(slot)); gl_.activeUnit = slot; }
    }
    // Native glDrawElements*BaseVertex (desktop GL 3.2+, GLES 3.2, EXT/OES): the
    // pooled geometry offset goes into the draw call and the vertex layout stays
    // bound. Without it (WebGL2, GLES 3.0) attributes are re-pointed per offset.
    using DrawElementsBaseVertexFn = void (APIENTRY*)(GLenum, GLsizei, GLenum, const void*, GLint);
    using DrawElementsInstancedBaseVertexFn = void (APIENTRY*)(GLenum, GLsizei, GLenum, const void*, GLsizei, GLint);
    // Ring path only (desktop GL; GLES uses the fenced pools above): opt-in
    // AIVERSE_GL_UNIFORM_MAP=1 writes through glMapBufferRange(UNSYNCHRONIZED).
    // Off by default: on Adreno 610 the unsynchronized map measured slower than
    // the pools (150 vs 79 ms), and no desktop driver measurement exists yet.
    const bool mapUniformsUnsynchronized_ = [] {
        const char* v = std::getenv("AIVERSE_GL_UNIFORM_MAP");
        return v && std::strcmp(v, "1") == 0;
    }();
    DrawElementsBaseVertexFn drawElementsBaseVertex_ = nullptr;
    DrawElementsInstancedBaseVertexFn drawElementsInstancedBaseVertex_ = nullptr;
    template<class Has>
    void resolveBaseVertexDraws(Backend flavor, const Has& has) {
        if (const char* off = std::getenv("AIVERSE_GL_NATIVE_BASE_VERTEX"); off && std::strcmp(off, "0") == 0) return;
#if defined(__APPLE__)
        (void)flavor; (void)has;
        drawElementsBaseVertex_ = &::glDrawElementsBaseVertex;
        drawElementsInstancedBaseVertex_ = &::glDrawElementsInstancedBaseVertex;
#elif defined(AIVERSE_GL_LOADER)
        (void)has;
        if (flavor != Backend::GL33) return;
        drawElementsBaseVertex_ = reinterpret_cast<DrawElementsBaseVertexFn>(wglGetProcAddress("glDrawElementsBaseVertex"));
        drawElementsInstancedBaseVertex_ = reinterpret_cast<DrawElementsInstancedBaseVertexFn>(wglGetProcAddress("glDrawElementsInstancedBaseVertex"));
#elif !defined(__EMSCRIPTEN__)
        // eglGetProcAddress may return entry points the context does not support:
        // require GLES 3.2 (core names) or the extension (suffixed names).
        GLint major = 0, minor = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        glGetIntegerv(GL_MINOR_VERSION, &minor);
        while (glGetError() != GL_NO_ERROR) {}
        const char* suffix = nullptr;
        if (flavor == Backend::GL33 || major > 3 || (major == 3 && minor >= 2)) suffix = "";
        else if (has("GL_EXT_draw_elements_base_vertex")) suffix = "EXT";
        else if (has("GL_OES_draw_elements_base_vertex")) suffix = "OES";
        if (!suffix) return;
        const std::string a = std::string("glDrawElementsBaseVertex") + suffix;
        const std::string b = std::string("glDrawElementsInstancedBaseVertex") + suffix;
        drawElementsBaseVertex_ = reinterpret_cast<DrawElementsBaseVertexFn>(eglGetProcAddress(a.c_str()));
        drawElementsInstancedBaseVertex_ = reinterpret_cast<DrawElementsInstancedBaseVertexFn>(eglGetProcAddress(b.c_str()));
#else
        (void)flavor; (void)has;
#endif
        if (!drawElementsBaseVertex_ || !drawElementsInstancedBaseVertex_) {
            drawElementsBaseVertex_ = nullptr; drawElementsInstancedBaseVertex_ = nullptr;
        }
    }
public:
    bool nativeBaseVertex() const noexcept { return drawElementsBaseVertex_ != nullptr; }
};

} // namespace

#if defined(_WIN32)
bool activateWglDevice(Device& device) {
    auto* gl=dynamic_cast<GLDevice*>(&device);
    return gl && gl->activateWgl();
}
bool blitWglColor(Device& device,TextureHandle source,GLuint destination,int width,int height) {
    auto* gl=dynamic_cast<GLDevice*>(&device);
    return gl && gl->blitExternal(source,destination,width,height);
}
std::unique_ptr<Device> createWglWindowDevice(HWND window) {
    if(!window)throw std::invalid_argument("OpenGL view requires a child window");
    return std::make_unique<GLDevice>(std::make_unique<WglWindow>(window));
}
#endif
bool blitGlColorToFramebuffer(Device& device,TextureHandle source,unsigned framebuffer,int x,int y,int width,int height) {
    auto* gl=dynamic_cast<GLDevice*>(&device);
    return gl && gl->blitToFramebuffer(source,GLuint(framebuffer),x,y,width,height);
}
std::unique_ptr<Device> createGLDevice(Backend flavor) { return std::make_unique<GLDevice>(flavor); }

} // namespace aiverse::gfx
