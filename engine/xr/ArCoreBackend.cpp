// AIVERSE XR · ARCore backend for Android (roadmap xr-ar, stage X8). Built only with CMake AIVERSE_ARCORE=ON
// (Android), which needs ARCORE_SDK_DIR: include/arcore_c_api.h and jni/<abi>/libarcore_sdk_c.so (the native part of
// the com.google.ar:core AAR). The APK also needs that AAR as a Gradle dependency and the manifest entries listed in
// docs/agents/xr.md (camera permission, com.google.ar.core "optional"), so phones without ARCore still install.
//
// Poses, plane outlines and light go through engine/xr/ArNativeMapping.h (tested on Linux); here only the SDK calls.
// ARCore needs a GL context on the calling thread: the camera feed is bound to an external OES texture the backend
// creates (the background draw that samples it is render-stage work). Vulkan games get no Android AR for now.
//
// GPU-TWIN: exempt — SDK glue: a handful of planes and anchors per frame, no bulk computation.
#include "engine/xr/ArNativeBackend.h"
#include "engine/xr/ArNativeMapping.h"

#include <arcore_c_api.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>   // GL_TEXTURE_EXTERNAL_OES (after gl3.h)
#include <android/log.h>
#include <jni.h>

#include <map>
#include <vector>

namespace aiverse::platform::detail {
JNIEnv* androidGameThreadEnv();   // engine/platform/android/PlatformAndroid.cpp
jobject androidActivity();
} // namespace aiverse::platform::detail

namespace aiverse::xr {
namespace {

#define AIVERSE_ARCORE_LOG(...) __android_log_print(ANDROID_LOG_INFO, "aiverse-ar", __VA_ARGS__)

ArTracking trackingOf(ArTrackingState s) {
    switch (s) {
    case AR_TRACKING_STATE_TRACKING: return ArTracking::Tracking;
    case AR_TRACKING_STATE_PAUSED: return ArTracking::Limited;
    default: return ArTracking::NotTracking;
    }
}

} // namespace

struct ArNativeState {
public:
    ~ArNativeState() { stop(); }
    const char* name() const { return "arcore"; }

    bool start(const ArSessionConfig& config) {
        stop();
        JNIEnv* env = platform::detail::androidGameThreadEnv();
        jobject activity = platform::detail::androidActivity();
        if (!env || !activity) return fail("no Android activity");
        if (eglGetCurrentContext() == EGL_NO_CONTEXT) return fail("ARCore needs the GL renderer (no current EGL context)");
        // Camera is a runtime permission: ask once, then start() fails until the player answers (callers retry).
        switch (cameraPermission(env, activity)) {
        case 2: break;
        case 3: return fail("camera permission denied");
        default: requestCamera(env, activity); error = "waiting for camera permission"; return false;
        }
        if (ArSession_create(env, activity, &session_) != AR_SUCCESS || !session_) return fail("ArSession_create failed");

        ::ArConfig* cfg = nullptr;
        ArConfig_create(session_, &cfg);
        ArPlaneFindingMode planes = AR_PLANE_FINDING_MODE_DISABLED;
        if (config.planesHorizontal && config.planesVertical) planes = AR_PLANE_FINDING_MODE_HORIZONTAL_AND_VERTICAL;
        else if (config.planesHorizontal) planes = AR_PLANE_FINDING_MODE_HORIZONTAL;
        else if (config.planesVertical) planes = AR_PLANE_FINDING_MODE_VERTICAL;
        ArConfig_setPlaneFindingMode(session_, cfg, planes);
        ArConfig_setLightEstimationMode(session_, cfg, config.lightEstimate ? AR_LIGHT_ESTIMATION_MODE_AMBIENT_INTENSITY
                                                                           : AR_LIGHT_ESTIMATION_MODE_DISABLED);
        ArConfig_setFocusMode(session_, cfg, AR_FOCUS_MODE_AUTO);
        if (config.depth) {
            int32_t supported = 0;
            ArSession_isDepthModeSupported(session_, AR_DEPTH_MODE_AUTOMATIC, &supported);
            if (supported) ArConfig_setDepthMode(session_, cfg, AR_DEPTH_MODE_AUTOMATIC);
        }
        const ArStatus configured = ArSession_configure(session_, cfg);
        ArConfig_destroy(cfg);
        if (configured != AR_SUCCESS) return fail("ArSession_configure refused the configuration");

        glGenTextures(1, &cameraTexture_);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, cameraTexture_);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, 0);
        ArSession_setCameraTextureName(session_, cameraTexture_);
        if (displayWidth_ > 0) ArSession_setDisplayGeometry(session_, displayRotation_, displayWidth_, displayHeight_);

        if (ArSession_resume(session_) != AR_SUCCESS) return fail("ArSession_resume failed (camera permission?)");
        ArFrame_create(session_, &frame_);
        ArPose_create(session_, nullptr, &pose_);
        ArLightEstimate_create(session_, &light_);
        ArTrackableList_create(session_, &list_);
        return true;
    }

    void stop() {
        if (!session_) return;
        for (auto& [ptr, id] : planeIds_) ArTrackable_release(ptr);
        planeIds_.clear();
        for (auto& [id, anchor] : anchors_) { ArAnchor_detach(session_, anchor); ArAnchor_release(anchor); }
        anchors_.clear();
        if (list_) ArTrackableList_destroy(list_);
        if (light_) ArLightEstimate_destroy(light_);
        if (pose_) ArPose_destroy(pose_);
        if (frame_) ArFrame_destroy(frame_);
        ArSession_pause(session_);
        ArSession_destroy(session_);
        if (cameraTexture_ && eglGetCurrentContext() != EGL_NO_CONTEXT) glDeleteTextures(1, &cameraTexture_);
        session_ = nullptr; frame_ = nullptr; pose_ = nullptr; light_ = nullptr; list_ = nullptr; cameraTexture_ = 0;
        lastTimestamp_ = -1;
    }

    bool poll(double time, ArFrame& out) {
        if (!session_ || ArSession_update(session_, frame_) != AR_SUCCESS) return false;
        int64_t stamp = 0;
        ArFrame_getTimestamp(session_, frame_, &stamp);
        if (stamp == lastTimestamp_) return false;   // no new camera frame
        lastTimestamp_ = stamp;

        out = {};
        out.time = time;
        ::ArCamera* camera = nullptr;
        ArFrame_acquireCamera(session_, frame_, &camera);
        ArTrackingState camState = AR_TRACKING_STATE_STOPPED;
        ArCamera_getTrackingState(session_, camera, &camState);
        out.tracking = trackingOf(camState);
        ArCamera_getDisplayOrientedPose(session_, camera, pose_);
        out.camera = rawPose(pose_);
        out.camera.valid = camState == AR_TRACKING_STATE_TRACKING;
        {
            // Display-oriented projection (follows setDisplay); the clip planes do not change the frustum slopes.
            float m[16];
            ArCamera_getProjectionMatrix(session_, camera, 0.1f, 100.0f, m);
            out.fov = arFovFromProjection(m);
        }
        ArCamera_release(camera);

        collectPlanes(out);
        for (auto& [id, anchor] : anchors_) {
            ArAnchorState a;
            a.id = id;
            ArTrackingState s = AR_TRACKING_STATE_STOPPED;
            ArAnchor_getTrackingState(session_, anchor, &s);
            a.tracking = trackingOf(s);
            ArAnchor_getPose(session_, anchor, pose_);
            a.pose = rawPose(pose_);
            out.anchors.push_back(a);
        }

        ArFrame_getLightEstimate(session_, frame_, light_);
        ArLightEstimateState ls = AR_LIGHT_ESTIMATE_STATE_NOT_VALID;
        ArLightEstimate_getState(session_, light_, &ls);
        if (ls == AR_LIGHT_ESTIMATE_STATE_VALID) {
            float intensity = 1, colour[4] = {1, 1, 1, 1};
            ArLightEstimate_getPixelIntensity(session_, light_, &intensity);
            ArLightEstimate_getColorCorrection(session_, light_, colour);
            out.light = arLightFromArCore(intensity, colour);
        }
        return true;
    }

    std::uint64_t createAnchor(const XrPose& pose, std::uint64_t plane) {
        if (!session_) return 0;
        float raw[7];
        arPoseToArCoreRaw(pose, raw);
        ::ArPose* p = nullptr;
        ArPose_create(session_, raw, &p);
        ::ArAnchor* anchor = nullptr;
        ArStatus st = AR_ERROR_NOT_TRACKING;
        if (::ArTrackable* t = planeTrackable(plane)) st = ArTrackable_acquireNewAnchor(session_, t, p, &anchor);
        if (st != AR_SUCCESS) st = ArSession_acquireNewAnchor(session_, p, &anchor);
        ArPose_destroy(p);
        if (st != AR_SUCCESS || !anchor) return 0;
        const std::uint64_t id = nextAnchorId_++;
        anchors_[id] = anchor;
        return id;
    }

    void destroyAnchor(std::uint64_t id) {
        auto it = anchors_.find(id);
        if (it == anchors_.end()) return;
        ArAnchor_detach(session_, it->second);
        ArAnchor_release(it->second);
        anchors_.erase(it);
    }

    // The CPU camera image of the last polled frame (YUV_420_888) and the view -> image map for the display set by
    // setDisplay (ArFrame_transformCoordinates2d of three view corners).
    bool images(ArCameraImage* camera, ArDepthImage* depth) {
        if (!camera && !depth) return false;
        return (!camera || cameraImage(*camera)) && (!depth || depthImage(*depth));
    }

    bool cameraImage(ArCameraImage& out) {
        if (!session_ || !frame_ || lastTimestamp_ < 0) return false;
        ::ArImage* image = nullptr;
        if (ArFrame_acquireCameraImage(session_, frame_, &image) != AR_SUCCESS || !image) return false;
        bool ok = false;
        ArImageFormat format = AR_IMAGE_FORMAT_INVALID;
        ArImage_getFormat(session_, image, &format);
        int32_t planes = 0;
        ArImage_getNumberOfPlanes(session_, image, &planes);
        if (format == AR_IMAGE_FORMAT_YUV_420_888 && planes == 3) {
            int32_t w = 0, h = 0, yStride = 0, cStride = 0, cPixel = 0, len = 0;
            ArImage_getWidth(session_, image, &w);
            ArImage_getHeight(session_, image, &h);
            const uint8_t *y = nullptr, *cb = nullptr, *cr = nullptr;
            ArImage_getPlaneData(session_, image, 0, &y, &len);
            ArImage_getPlaneData(session_, image, 1, &cb, &len);
            ArImage_getPlaneData(session_, image, 2, &cr, &len);
            ArImage_getPlaneRowStride(session_, image, 0, &yStride);
            ArImage_getPlaneRowStride(session_, image, 1, &cStride);
            ArImage_getPlanePixelStride(session_, image, 1, &cPixel);
            ok = arPackYuv420(out, w, h, y, yStride, cb, cr, cStride, cPixel);
        }
        ArImage_release(image);
        if (!ok) return false;
        const float view[6] = {0, 0, 1, 0, 0, 1};
        float img[6];
        ArFrame_transformCoordinates2d(session_, frame_, AR_COORDINATES_2D_VIEW_NORMALIZED, 3, view,
                                       AR_COORDINATES_2D_IMAGE_NORMALIZED, img);
        out.viewToImage = arUvTransformFromCorners(img);
        out.time = double(lastTimestamp_) * 1e-9;
        return true;
    }

    // Depth API (X8f): DEPTH16 millimetres along the principal axis. The depth image is aligned with the camera
    // texture, so view -> depth goes through TEXTURE_NORMALIZED (Depth API developer guide).
    bool depthImage(ArDepthImage& out) {
        if (!session_ || !frame_ || lastTimestamp_ < 0) return false;
        ::ArImage* image = nullptr;
        if (ArFrame_acquireDepthImage16Bits(session_, frame_, &image) != AR_SUCCESS || !image) return false;
        bool ok = false;
        ArImageFormat format = AR_IMAGE_FORMAT_INVALID;
        ArImage_getFormat(session_, image, &format);
        if (format == AR_IMAGE_FORMAT_D_16) {
            int32_t w = 0, h = 0, stride = 0, len = 0;
            const uint8_t* data = nullptr;
            ArImage_getWidth(session_, image, &w);
            ArImage_getHeight(session_, image, &h);
            ArImage_getPlaneData(session_, image, 0, &data, &len);
            ArImage_getPlaneRowStride(session_, image, 0, &stride);
            if (data && len >= stride * (h - 1) + w * 2)
                ok = arDepthFromMillimetres(out, w, h, reinterpret_cast<const std::uint16_t*>(data), stride);
        }
        ArImage_release(image);
        if (!ok) return false;
        const float view[6] = {0, 0, 1, 0, 0, 1};
        float tex[6];
        ArFrame_transformCoordinates2d(session_, frame_, AR_COORDINATES_2D_VIEW_NORMALIZED, 3, view,
                                       AR_COORDINATES_2D_TEXTURE_NORMALIZED, tex);
        out.viewToDepth = arUvTransformFromCorners(tex);
        out.time = double(lastTimestamp_) * 1e-9;
        return true;
    }

    void setDisplay(int rotation, int width, int height) {
        displayRotation_ = rotation; displayWidth_ = width; displayHeight_ = height;
        if (session_ && width > 0) ArSession_setDisplayGeometry(session_, rotation, width, height);
    }

    std::string lastError() const { return error; }
    std::string error;

private:
    bool fail(const char* why) {
        error = why;
        AIVERSE_ARCORE_LOG("ARCore not started: %s", why);
        stop();
        return false;
    }

    // AiverseActivity.cameraPermission(): 0 never asked, 1 asking, 2 granted, 3 denied (platform/android/template).
    static int cameraPermission(JNIEnv* env, jobject activity) {
        jclass cls = env->GetObjectClass(activity);
        jmethodID m = env->GetMethodID(cls, "cameraPermission", "()I");
        int state = 3;
        if (m) state = env->CallIntMethod(activity, m);
        if (env->ExceptionCheck()) { env->ExceptionClear(); state = 3; }
        env->DeleteLocalRef(cls);
        return state;
    }
    static void requestCamera(JNIEnv* env, jobject activity) {
        jclass cls = env->GetObjectClass(activity);
        if (jmethodID m = env->GetMethodID(cls, "requestCamera", "()V")) env->CallVoidMethod(activity, m);
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(cls);
    }

    XrPose rawPose(const ::ArPose* p) const {
        float raw[7];
        ArPose_getPoseRaw(session_, p, raw);
        return arPoseFromArCoreRaw(raw);
    }

    // Stable ids: ARCore keeps one ::ArTrackable object per plane, so its pointer identifies it while we hold a
    // reference (released when the plane stops being tracked for good).
    std::uint64_t planeId(::ArTrackable* t) {
        auto it = planeIds_.find(t);
        if (it != planeIds_.end()) { ArTrackable_release(t); return it->second; }   // drop the extra reference
        const std::uint64_t id = nextPlaneId_++;
        planeIds_[t] = id;
        return id;
    }
    ::ArTrackable* planeTrackable(std::uint64_t id) const {
        for (const auto& [ptr, pid] : planeIds_) if (pid == id) return ptr;
        return nullptr;
    }

    void collectPlanes(ArFrame& out) {
        ArSession_getAllTrackables(session_, AR_TRACKABLE_PLANE, list_);
        int32_t n = 0;
        ArTrackableList_getSize(session_, list_, &n);
        std::vector<::ArTrackable*> stopped;
        for (int32_t i = 0; i < n; ++i) {
            ::ArTrackable* t = nullptr;
            ArTrackableList_acquireItem(session_, list_, i, &t);
            ArTrackingState s = AR_TRACKING_STATE_STOPPED;
            ArTrackable_getTrackingState(session_, t, &s);
            const std::uint64_t id = planeId(t);
            if (s == AR_TRACKING_STATE_STOPPED) { stopped.push_back(t); continue; }
            ::ArPlane* plane = ArAsPlane(t);
            ArPlaneType type = AR_PLANE_HORIZONTAL_UPWARD_FACING;
            ArPlane_getType(session_, plane, &type);
            const ArPlaneKind kind = type == AR_PLANE_VERTICAL ? ArPlaneKind::Vertical
                                     : type == AR_PLANE_HORIZONTAL_DOWNWARD_FACING ? ArPlaneKind::HorizontalDown
                                                                                   : ArPlaneKind::HorizontalUp;
            ArPlane_getCenterPose(session_, plane, pose_);
            float ex = 0, ez = 0;
            ArPlane_getExtentX(session_, plane, &ex);
            ArPlane_getExtentZ(session_, plane, &ez);
            int32_t floats = 0;
            ArPlane_getPolygonSize(session_, plane, &floats);
            polygon_.resize(std::size_t(std::max(floats, 0)));
            if (floats > 0) ArPlane_getPolygon(session_, plane, polygon_.data());
            const int points = std::min(floats / 2, 64);
            ArPlaneState p = arPlaneFromNative(id, kind, rawPose(pose_), polygon_.data(), points, ex, ez, {}, trackingOf(s));
            ::ArPlane* subsumer = nullptr;
            ArPlane_acquireSubsumedBy(session_, plane, &subsumer);
            if (subsumer) {
                ::ArTrackable* st = ArAsTrackable(subsumer);
                p.subsumedBy = planeId(st);   // takes over (or drops) the reference acquireSubsumedBy gave us
            }
            out.planes.push_back(std::move(p));
        }
        for (::ArTrackable* t : stopped) {   // gone for good: forget its id
            planeIds_.erase(t);
            ArTrackable_release(t);
        }
    }

    ::ArSession* session_ = nullptr;
    ::ArFrame* frame_ = nullptr;
    ::ArPose* pose_ = nullptr;
    ::ArLightEstimate* light_ = nullptr;
    ::ArTrackableList* list_ = nullptr;
    GLuint cameraTexture_ = 0;
    int64_t lastTimestamp_ = -1;
    int displayRotation_ = 0, displayWidth_ = 0, displayHeight_ = 0;
    std::map<::ArTrackable*, std::uint64_t> planeIds_;
    std::map<std::uint64_t, ::ArAnchor*> anchors_;
    std::vector<float> polygon_;
    std::uint64_t nextPlaneId_ = 1, nextAnchorId_ = 1;
};

bool startNativeAr(ArNativeState& sdk, const ArSessionConfig& config, std::string& error) {
    const bool started = sdk.start(config);
    error = started ? std::string{} : sdk.lastError();
    return started;
}
void stopNativeAr(ArNativeState& sdk) { sdk.stop(); }
bool pollNativeAr(ArNativeState& sdk, double time, ArFrame& frame) { return sdk.poll(time, frame); }
bool nativeArImages(ArNativeState& sdk, ArCameraImage* camera, ArDepthImage* depth) { return sdk.images(camera, depth); }
std::uint64_t createNativeAnchor(ArNativeState& sdk, const XrPose& pose, std::uint64_t plane) {
    return sdk.createAnchor(pose, plane);
}
void destroyNativeAnchor(ArNativeState& sdk, std::uint64_t id) { sdk.destroyAnchor(id); }

std::unique_ptr<ArBackend> makeNativeArBackend(std::string* why) {
    JNIEnv* env = platform::detail::androidGameThreadEnv();
    jobject activity = platform::detail::androidActivity();
    if (!env || !activity) {
        if (why) *why = "no Android activity";
        return nullptr;
    }
    ArAvailability availability = AR_AVAILABILITY_UNKNOWN_ERROR;
    ArCoreApk_checkAvailability(env, activity, &availability);
    if (availability != AR_AVAILABILITY_SUPPORTED_INSTALLED) {
        if (why) {
            *why = availability == AR_AVAILABILITY_UNKNOWN_CHECKING ? "ARCore availability is still being checked: try again"
                   : availability == AR_AVAILABILITY_SUPPORTED_NOT_INSTALLED ||
                           availability == AR_AVAILABILITY_SUPPORTED_APK_TOO_OLD
                       ? "Google Play Services for AR is not installed or too old"
                       : "this device does not support ARCore";
        }
        AIVERSE_ARCORE_LOG("ARCore unavailable (%d)", int(availability));
        return nullptr;
    }
    auto source = std::make_unique<ArBackend>();
    source->native = std::make_shared<ArNativeState>();
    source->label = source->native->name();
    return source;
}

void nativeArSetDisplay(ArBackend& backend, int rotation, int width, int height) {
    if (backend.native) backend.native->setDisplay(rotation, width, height);
}

} // namespace aiverse::xr
