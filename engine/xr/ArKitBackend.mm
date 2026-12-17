// AIVERSE XR · ARKit backend for iOS (roadmap xr-ar, stage X8). Built only with CMake AIVERSE_ARKIT=ON (iOS; links
// ARKit.framework). The app's Info.plist needs NSCameraUsageDescription; keep "arkit" out of
// UIRequiredDeviceCapabilities so devices without ARKit still install (makeNativeArBackend then returns nullptr).
//
// Poses, plane outlines and light go through engine/xr/ArNativeMapping.h (tested on Linux); here only the SDK calls.
// The session is polled (ARSession.currentFrame), no delegate. The camera image is render-stage work.
//
// GPU-TWIN: exempt — SDK glue: a handful of planes and anchors per frame, no bulk computation.
#include "engine/xr/ArNativeBackend.h"
#include "engine/xr/ArNativeMapping.h"

#import <ARKit/ARKit.h>
#import <AVFoundation/AVFoundation.h>
#import <CoreVideo/CoreVideo.h>
#import <UIKit/UIKit.h>

#include <cstring>
#include <map>
#include <string>
#include <vector>

#if !__has_feature(objc_arc)
#error "ArKitBackend.mm needs ARC (-fobjc-arc)"
#endif

namespace aiverse::xr {
namespace {

XrPose poseOf(const simd_float4x4& t) {
    float m[16];
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) m[c * 4 + r] = t.columns[c][r];
    return arPoseFromColumnMajor(m);
}
simd_float4x4 transformOf(const XrPose& p) {
    float m[16];
    arPoseToColumnMajor(p, m);
    simd_float4x4 t;
    for (int c = 0; c < 4; ++c) t.columns[c] = simd_make_float4(m[c * 4], m[c * 4 + 1], m[c * 4 + 2], m[c * 4 + 3]);
    return t;
}

// Quarter turns counter-clockwise from ARKit's sensor frame (landscape right) to the interface orientation.
int interfaceQuarterTurns() {
    UIInterfaceOrientation o = UIInterfaceOrientationPortrait;
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes)
        if ([scene isKindOfClass:[UIWindowScene class]]) { o = ((UIWindowScene*)scene).interfaceOrientation; break; }
    switch (o) {
    case UIInterfaceOrientationLandscapeRight: return 0;
    case UIInterfaceOrientationLandscapeLeft: return 2;
    case UIInterfaceOrientationPortraitUpsideDown: return 3;
    default: return 1;
    }
}

ArTracking trackingOf(ARTrackingState s) {
    switch (s) {
    case ARTrackingStateNormal: return ArTracking::Tracking;
    case ARTrackingStateLimited: return ArTracking::Limited;
    default: return ArTracking::NotTracking;
    }
}

} // namespace

struct ArNativeState {
public:
    ~ArNativeState() { stop(); }
    const char* name() const { return "arkit"; }

    bool start(const ArSessionConfig& config) {
        stop();
        if (!ARWorldTrackingConfiguration.isSupported) { error_ = "ARKit world tracking is not supported"; return false; }
        error_.clear();
        ARWorldTrackingConfiguration* cfg = [ARWorldTrackingConfiguration new];
        ARPlaneDetection planes = ARPlaneDetectionNone;
        if (config.planesHorizontal) planes |= ARPlaneDetectionHorizontal;
        if (config.planesVertical) planes |= ARPlaneDetectionVertical;
        cfg.planeDetection = planes;
        cfg.lightEstimationEnabled = config.lightEstimate;
        // LiDAR depth for occlusion (X8f): smoothed (temporally filtered) when available, raw otherwise.
        if (config.depth && [ARWorldTrackingConfiguration supportsFrameSemantics:ARFrameSemanticSmoothedSceneDepth])
            cfg.frameSemantics = ARFrameSemanticSmoothedSceneDepth;
        else if (config.depth && [ARWorldTrackingConfiguration supportsFrameSemantics:ARFrameSemanticSceneDepth])
            cfg.frameSemantics = ARFrameSemanticSceneDepth;
        session_ = [ARSession new];
        [session_ runWithConfiguration:cfg options:ARSessionRunOptionResetTracking | ARSessionRunOptionRemoveExistingAnchors];
        return true;
    }

    void stop() {
        if (!session_) return;
        [session_ pause];
        session_ = nil;
        lastFrame_ = nil;
        planeIds_.clear();
        anchors_.clear();
        lastTimestamp_ = -1;
    }

    bool poll(double time, ArFrame& out) {
        if (!session_) return false;
        ARFrame* frame = session_.currentFrame;
        if (!frame || frame.timestamp == lastTimestamp_) return false;
        lastTimestamp_ = frame.timestamp;
        lastFrame_ = frame;

        out = {};
        out.time = time;
        ARCamera* camera = frame.camera;
        out.tracking = trackingOf(camera.trackingState);
        out.camera = arDisplayOrientedCamera(poseOf(camera.transform), interfaceQuarterTurns());
        out.camera.valid = camera.trackingState == ARTrackingStateNormal;
        {
            // The frustum for the interface orientation and the view's aspect (clip planes do not change the slopes).
            const simd_float4x4 p = [camera projectionMatrixForOrientation:orientation() viewportSize:viewSize() zNear:0.1 zFar:100];
            float m[16];
            for (int c = 0; c < 4; ++c)
                for (int r = 0; r < 4; ++r) m[c * 4 + r] = p.columns[c][r];
            out.fov = arFovFromProjection(m);
        }

        for (ARAnchor* anchor in frame.anchors) {
            if ([anchor isKindOfClass:[ARPlaneAnchor class]]) {
                out.planes.push_back(planeOf((ARPlaneAnchor*)anchor));
                continue;
            }
            for (const auto& [anchorId, ours] : anchors_) {
                if (![ours.identifier isEqual:anchor.identifier]) continue;
                ArAnchorState a;
                a.id = anchorId;
                a.pose = poseOf(anchor.transform);
                a.tracking = out.tracking;
                if ([anchor conformsToProtocol:@protocol(ARTrackable)] && !((id<ARTrackable>)anchor).isTracked)
                    a.tracking = ArTracking::Limited;
                out.anchors.push_back(a);
            }
        }

        if (ARLightEstimate* light = frame.lightEstimate)
            out.light = arLightFromArKit(float(light.ambientIntensity), float(light.ambientColorTemperature));
        return true;
    }

    // capturedImage (420f: full-range Y plane + interleaved CbCr plane) of the last polled frame; view -> image is the
    // inverse of displayTransformForOrientation:viewportSize: for the interface orientation and the view's aspect.
    bool images(ArCameraImage* camera, ArDepthImage* depth) {
        if (!camera && !depth) return false;
        return (!camera || cameraImage(*camera)) && (!depth || depthImage(*depth));
    }

    bool cameraImage(ArCameraImage& out) {
        ARFrame* frame = lastFrame_;
        if (!frame) return false;
        CVPixelBufferRef pb = frame.capturedImage;
        if (!pb || CVPixelBufferGetPlaneCount(pb) < 2) return false;
        if (CVPixelBufferLockBaseAddress(pb, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) return false;
        const int w = int(CVPixelBufferGetWidthOfPlane(pb, 0)), h = int(CVPixelBufferGetHeightOfPlane(pb, 0));
        const auto* y = static_cast<const std::uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(pb, 0));
        const auto* c = static_cast<const std::uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(pb, 1));
        const bool ok = arPackYuv420(out, w, h, y, int(CVPixelBufferGetBytesPerRowOfPlane(pb, 0)), c, c ? c + 1 : nullptr,
                                     int(CVPixelBufferGetBytesPerRowOfPlane(pb, 1)), 2);
        CVPixelBufferUnlockBaseAddress(pb, kCVPixelBufferLock_ReadOnly);
        if (!ok) return false;
        out.viewToImage = viewToImage(frame);
        out.time = frame.timestamp;
        return true;
    }

    // LiDAR depth (Float32 metres, aligned with capturedImage, so the same view -> image map) and its confidence.
    bool depthImage(ArDepthImage& out) {
        ARFrame* frame = lastFrame_;
        if (!frame) return false;
        ARDepthData* depth = frame.smoothedSceneDepth ? frame.smoothedSceneDepth : frame.sceneDepth;
        if (!depth || !depth.depthMap) return false;
        CVPixelBufferRef pb = depth.depthMap;
        if (CVPixelBufferGetPixelFormatType(pb) != kCVPixelFormatType_DepthFloat32) return false;
        if (CVPixelBufferLockBaseAddress(pb, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) return false;
        const int w = int(CVPixelBufferGetWidth(pb)), h = int(CVPixelBufferGetHeight(pb));
        const auto* base = static_cast<const std::uint8_t*>(CVPixelBufferGetBaseAddress(pb));
        const std::size_t stride = CVPixelBufferGetBytesPerRow(pb);
        out.width = w; out.height = h;
        out.metres.resize(std::size_t(w) * h);
        for (int r = 0; r < h; ++r)
            std::memcpy(out.metres.data() + std::size_t(r) * w, base + std::size_t(r) * stride, std::size_t(w) * sizeof(float));
        CVPixelBufferUnlockBaseAddress(pb, kCVPixelBufferLock_ReadOnly);
        out.confidence.clear();
        if (CVPixelBufferRef cb = depth.confidenceMap;
            cb && int(CVPixelBufferGetWidth(cb)) == w && int(CVPixelBufferGetHeight(cb)) == h &&
            CVPixelBufferLockBaseAddress(cb, kCVPixelBufferLock_ReadOnly) == kCVReturnSuccess) {
            const auto* cbase = static_cast<const std::uint8_t*>(CVPixelBufferGetBaseAddress(cb));
            const std::size_t cstride = CVPixelBufferGetBytesPerRow(cb);
            out.confidence.resize(std::size_t(w) * h);
            for (int r = 0; r < h; ++r) std::memcpy(out.confidence.data() + std::size_t(r) * w, cbase + std::size_t(r) * cstride, std::size_t(w));
            CVPixelBufferUnlockBaseAddress(cb, kCVPixelBufferLock_ReadOnly);
        }
        out.viewToDepth = viewToImage(frame);
        out.time = frame.timestamp;
        return out.valid();
    }

    void setDisplay(int width, int height) { viewWidth_ = width; viewHeight_ = height; }

    std::string lastError() const {
        if (!error_.empty()) return error_;
        if ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo] == AVAuthorizationStatusDenied) return "camera permission denied";
        return {};
    }

    std::uint64_t createAnchor(const XrPose& pose, std::uint64_t) {
        if (!session_) return 0;
        ARAnchor* anchor = [[ARAnchor alloc] initWithTransform:transformOf(pose)];
        [session_ addAnchor:anchor];
        const std::uint64_t id = nextAnchorId_++;
        anchors_[id] = anchor;
        return id;
    }

    void destroyAnchor(std::uint64_t id) {
        auto it = anchors_.find(id);
        if (it == anchors_.end()) return;
        if (session_) [session_ removeAnchor:it->second];
        anchors_.erase(it);
    }

private:
    CGSize viewSize() const {
        CGSize view = CGSizeMake(viewWidth_, viewHeight_);
        if (view.width <= 0 || view.height <= 0) view = UIScreen.mainScreen.bounds.size;
        return view;
    }
    static UIInterfaceOrientation orientation() {
        for (UIScene* scene in UIApplication.sharedApplication.connectedScenes)
            if ([scene isKindOfClass:[UIWindowScene class]]) return ((UIWindowScene*)scene).interfaceOrientation;
        return UIInterfaceOrientationPortrait;
    }
    // View (normalized) -> camera image (normalized): the inverse of ARKit's displayTransform.
    ArUvTransform viewToImage(ARFrame* frame) const {
        const CGAffineTransform t = [frame displayTransformForOrientation:orientation() viewportSize:viewSize()];
        ArUvTransform imageToView;
        imageToView.a = float(t.a); imageToView.b = float(t.b); imageToView.c = float(t.c); imageToView.d = float(t.d);
        imageToView.tx = float(t.tx); imageToView.ty = float(t.ty);
        return arUvTransformInverse(imageToView);
    }

    ArPlaneState planeOf(ARPlaneAnchor* plane) {
        std::string key = plane.identifier.UUIDString.UTF8String;
        auto [it, added] = planeIds_.try_emplace(key, nextPlaneId_);
        if (added) ++nextPlaneId_;
        ArPlaneKind kind = plane.alignment == ARPlaneAnchorAlignmentVertical ? ArPlaneKind::Vertical : ArPlaneKind::HorizontalUp;
        if (@available(iOS 12.0, *))
            if (plane.classification == ARPlaneClassificationCeiling) kind = ArPlaneKind::HorizontalDown;
        float ex = 0, ez = 0;
        if (@available(iOS 16.0, *)) { ex = plane.planeExtent.width; ez = plane.planeExtent.height; }
        else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            ex = plane.extent.x; ez = plane.extent.z;
#pragma clang diagnostic pop
        }
        ARPlaneGeometry* g = plane.geometry;
        const int n = std::min<int>(int(g.boundaryVertexCount), 64);
        xz_.resize(std::size_t(n) * 2);
        for (int i = 0; i < n; ++i) { xz_[2 * i] = g.boundaryVertices[i][0]; xz_[2 * i + 1] = g.boundaryVertices[i][2]; }
        const simd_float3 c = plane.center;
        return arPlaneFromNative(it->second, kind, poseOf(plane.transform), xz_.data(), n, ex, ez, {c[0], c[1], c[2]},
                                 ArTracking::Tracking);
    }

    ARSession* session_ = nil;
    ARFrame* lastFrame_ = nil;
    int viewWidth_ = 0, viewHeight_ = 0;
    std::string error_;
    NSTimeInterval lastTimestamp_ = -1;
    std::map<std::string, std::uint64_t> planeIds_;
    std::map<std::uint64_t, ARAnchor*> anchors_;
    std::vector<float> xz_;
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
    if (!ARWorldTrackingConfiguration.isSupported) {
        if (why) *why = "this device does not support ARKit world tracking";
        return nullptr;
    }
    auto source = std::make_unique<ArBackend>();
    source->native = std::make_shared<ArNativeState>();
    source->label = source->native->name();
    return source;
}

// ARKit reads the interface orientation every frame; the size gives the view's aspect for the camera background.
void nativeArSetDisplay(ArBackend& backend, int, int width, int height) {
    if (backend.native) backend.native->setDisplay(width, height);
}

} // namespace aiverse::xr
