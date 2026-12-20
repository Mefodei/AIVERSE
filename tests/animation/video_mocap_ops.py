"""MIMIC video mocap stage C8: mocap_* operations end to end through the headless Workspace (aiverse_modeling CLI),
with native reopen between calls. A synthetic walker is written as a MediaPipe-style keypoint file (world metres,
jitter, a dropout) and as a projected 2D track; both are imported, cleaned, lifted (2D), grounded, foot-locked and
solved onto an authoring humanoid; the clip lands in the model through modeling_edit and in a Motion Director sequence.

Stage C9 adds the Studio-side operations: mocap_frame (video picture for the overlay, display rotation), picture
estimation errors, inline documents (webcam recordings) and contact flags for the timeline.

With the final --files-only argument, use only generated files and the repository REEL test asset.

Usage: video_mocap_ops.py <aiverse_modeling-binary> <engine-root> [aiverse_video_core_test (writes a test clip)]
       [aiverse_video_mocap_estimate_tests (writes a test SimCC model for mocap_record_camera)]"""
import base64
import json
import math
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

cli, root = sys.argv[1:3]
writer = sys.argv[3] if len(sys.argv) > 3 and sys.argv[3] else None
model_writer = sys.argv[4] if len(sys.argv) > 4 and sys.argv[4] else None
FPS = 30.0
FRAMES = 90


def skeleton():
    def n(name, parent, t):
        node = {'id': name, 'translation': t}
        if parent:
            node['parent'] = parent
        return node
    nodes = [n('root', None, [0, 0, 0]), n('hips', 'root', [0, .93, 0]), n('spine', 'hips', [0, .1, 0]),
             n('chest', 'spine', [0, .14, 0]), n('upperChest', 'chest', [0, .14, 0]), n('neck', 'upperChest', [0, .12, 0]),
             n('head', 'neck', [0, .1, 0])]
    for side, x in (('L', 1), ('R', -1)):
        nodes += [n('thigh' + side, 'hips', [.1 * x, -.06, 0]), n('shin' + side, 'thigh' + side, [0, -.42, 0]),
                  n('foot' + side, 'shin' + side, [0, -.42, 0]), n('toe' + side, 'foot' + side, [0, -.07, .14]),
                  n('shoulder' + side, 'upperChest', [.04 * x, .1, 0]), n('upperArm' + side, 'shoulder' + side, [.14 * x, 0, 0]),
                  n('lowerArm' + side, 'upperArm' + side, [0, -.28, 0]), n('hand' + side, 'lowerArm' + side, [0, -.25, 0])]
    return {'version': 1, 'parameters': {}, 'nodes': nodes, 'materials': [{'id': 'default', 'color': [.6, .6, .6, 1]}],
            'clips': [], 'skins': [], 'graph': None}


def walker(t):
    """BlazePose-33 points of a person walking along +Z (Y up, metres); left is +X (the person faces +Z)."""
    ph = 2 * math.pi * 1.0 * t
    z0 = 0.9 * t
    pts = [[0.0, 0.0, 0.0] for _ in range(33)]
    hipY = 0.93 + 0.02 * math.cos(2 * ph)

    def put(i, x, y, z):
        pts[i] = [x, y, z0 + z]
    put(0, 0, 1.62, 0.08)
    for i, x in ((2, .03), (5, -.03)):
        put(i, x, 1.66, .07)
    for i, x in ((7, .07), (8, -.07)):
        put(i, x, 1.63, 0)
    for side, x, s in ((0, 1, 1), (1, -1, -1)):
        swing = 0.35 * math.sin(ph) * s
        knee = max(0.0, math.sin(ph + (0 if s > 0 else math.pi))) * 0.6
        hx = 0.1 * x
        put(23 + side, hx, hipY, 0)
        kz, ky = 0.42 * math.sin(swing), hipY - 0.42 * math.cos(swing)
        put(25 + side, hx, ky, kz)
        a = swing - knee
        az, ay = kz + 0.42 * math.sin(a), max(0.07, ky - 0.42 * math.cos(a))
        put(27 + side, hx, ay, az)
        put(29 + side, hx, ay - 0.05, az - 0.05)
        put(31 + side, hx, max(0.0, ay - 0.07), az + 0.14)
        arm = -swing * 0.8
        sx = 0.18 * x
        put(11 + side, sx, 1.43, 0)
        ez, ey = 0.28 * math.sin(arm), 1.43 - 0.28 * math.cos(arm)
        put(13 + side, sx + .02 * x, ey, ez)
        wz, wy = ez + 0.25 * math.sin(arm + 0.3), ey - 0.25 * math.cos(arm + 0.3)
        put(15 + side, sx + .03 * x, wy, wz)
        for k in (17, 19, 21):
            put(k + side, sx + .03 * x, wy - 0.07, wz + 0.02)
    return pts


rng = random.Random(7)
world_frames, image_frames = [], []
for i in range(FRAMES):
    t = i / FPS
    pts = walker(t)
    if i == 40:   # one frame where the estimator lost the person
        world_frames.append({'t': t, 'points': []})
    else:
        # MediaPipe world basis: Y down, Z away from the camera (the importer flips both).
        world_frames.append({'t': t, 'points': [[x + rng.gauss(0, .004), -(y + rng.gauss(0, .004)), -(z + rng.gauss(0, .004)), 0.95]
                                                for x, y, z in pts]})
    # Pinhole camera 4 m in front of the walker's start, looking back along -Z; pixels with y down.
    proj = []
    for x, y, z in pts:
        depth = 4.0 - z + 1.0
        proj.append([640 - 900 * x / depth + rng.gauss(0, .6), 560 - 900 * (y - 0.9) / depth + rng.gauss(0, .6), 0, 0.9])
    image_frames.append({'t': t, 'points': proj})

with tempfile.TemporaryDirectory() as tmp:
    project = Path(tmp)
    (project / 'game.json').write_text('{"name":"Mocap","id":"mocap","maps":[]}')
    (project / 'rules.json').write_text('{"types":{"object":{}}}')
    (project / 'capture').mkdir()
    (project / 'capture' / 'walk.json').write_text(json.dumps(
        {'format': 'landmarks', 'set': 'blazepose33', 'space': 'world', 'fps': FPS, 'image': [1280, 720],
         'source': 'mediapipe-pose-landmarker', 'frames': world_frames}))
    (project / 'capture' / 'walk2d.json').write_text(json.dumps(
        {'format': 'landmarks', 'set': 'blazepose33', 'space': 'image', 'fps': FPS, 'image': [1280, 720], 'frames': image_frames}))
    (project / 'capture' / 'face.json').write_text(json.dumps(
        {'frames': [{'t': i / FPS, 'blendshapes': {'jawOpen': 0.5 + 0.3 * math.sin(i * .3), 'eyeBlinkLeft': 0.1}} for i in range(FRAMES)]}))

    def call(op, **kw):
        line = json.dumps({'op': op, 'arguments': kw})
        p = subprocess.run([cli, tmp, root], text=True, input=line + '\n', capture_output=True, check=True, timeout=120)
        return json.loads(p.stdout.splitlines()[-1])

    est = call('mocap_estimators')
    names = [e['name'] for e in est['estimators']]
    assert 'neural' in names, est
    assert {'rtmpose-coco17', 'rtmw-wholebody133'} <= set(est['presets']), est['presets']
    assert 'blazepose33' in {s['id'] for s in est['landmarkSets']}
    assert call('mocap_list')['captures'] == []

    imported = call('mocap_import', name='walk', file='capture/walk.json', face='capture/face.json')
    assert imported['detected'] == 'landmarks' and imported['capture']['frames'] == FRAMES, imported
    assert imported['capture']['space'] == 'world' and imported['capture']['face'], imported
    assert 'already exists' in call('mocap_import', name='walk', file='capture/walk.json')['error']
    assert 'error' in call('mocap_import', name='../escape', file='capture/walk.json')
    assert 'error' in call('mocap_import', name='x', file='../outside.json')
    assert 'error' in call('mocap_import', name='x', file='capture/missing.json')
    assert (project / 'mocap' / 'walk.landmarks.json').exists() and (project / 'mocap' / 'walk.face.json').exists()

    got = call('mocap_get', name='walk', count=5)
    assert len(got['frameData']) == 5 and len(got['joints']) == 26 and got['parents'][0] == -1, got.keys()
    assert len(got['frameData'][0]['p']) == 78 and abs(got['frameData'][0]['p'][1] - 0.93) < 0.03, got['frameData'][0]['p'][:3]   # flat xyz; pelvis height, Y up
    gap = call('mocap_get', name='walk', **{'from': 40, 'count': 1})['frameData'][0]
    assert max(gap['c']) == 0, gap['c']

    # MediaPipe world points are hip-centred, so the default rebuilds the root path; this walker carries its own.
    assert call('mocap_process', name='walk', out='walk_hip', skipClean=True)['feet']['hipCentred'] is True
    done = call('mocap_process', name='walk', out='walk_clean', feet={'hipCentred': False})
    clean, feet = done['clean'], done['feet']
    assert clean['filled'] > 0 and clean['jitterAfter'] < clean['jitterBefore'], clean
    assert feet['groundOk'] and feet['hipCentred'] is False and feet['contactSegments'] >= 2, feet
    assert feet['slideAfter'] < 0.25 * feet['slideBefore'] and feet['penetration'] < 0.01, feet
    assert done['capture']['meta']['steps'] == ['clean', 'feet'], done['capture']['meta']
    assert sorted(call('mocap_list')['captures']) == ['walk', 'walk_clean', 'walk_hip']
    assert 'error' in call('mocap_process', name='walk', clean={'window': 5})

    flat = call('mocap_import', name='walk2d', file='capture/walk2d.json')
    assert flat['capture']['space'] == 'image', flat
    lifted = call('mocap_process', name='walk2d', lift={'subjectHeight': 1.7, 'focalPixels': 900})
    true_depth = sum(5.0 - 0.9 * i / FPS for i in range(FRAMES)) / FRAMES   # pelvis distance from the camera
    assert lifted['capture']['space'] == 'world' and abs(lifted['lift']['meanDepth'] / true_depth - 1) < 0.1, (lifted, true_depth)
    assert 'lift' in lifted['capture']['meta']['steps'] and lifted['feet']['hipCentred'] is False, lifted['feet']   # a lifted track has its own root

    assert call('modeling_create', name='hero', document=skeleton())['revision'] == 1
    assert 'error' in call('mocap_solve', name='walk_clean', model='hero')            # no expectedModelRevision
    assert 'error' in call('mocap_solve', name='walk_clean', model='hero', expectedModelRevision=7)
    dry = call('mocap_solve', name='walk_clean', model='hero', dryRun=True)
    assert dry['ok'] and dry['dryRun'] and dry['frames'] == FRAMES, {k: v for k, v in dry.items() if k != 'value'}
    # Roles the capture has no joint for (or the rig lacks) are reported, never invented.
    assert set(dry['missingRoles']) <= {'Chest', 'LeftToes', 'RightToes'}, dry['missingRoles']
    channels = {(c['node'], c['path']) for c in dry['value']['channels']}
    assert {('hips', 'translation'), ('thighL', 'rotation'), ('shinR', 'rotation'), ('lowerArmL', 'rotation')} <= channels, channels
    solved = call('mocap_solve', name='walk_clean', model='hero', expectedModelRevision=1, clip='walk')
    assert solved['modelRevision'] == 2 and solved['keys'] > 0, solved
    model = call('modeling_get', name='hero')
    clips = {c['id']: c for c in model['document']['clips']}
    assert 'walk' in clips and clips['walk'].get('channels'), list(clips)
    solved2d = call('mocap_solve', name='walk2d', model='hero', expectedModelRevision=2, clip='walk2d', rootMotion='inPlace')
    assert solved2d['modelRevision'] == 3, solved2d

    sequence = call('motion_create', name='scene', skeleton='hero', duration=3, fps=30)
    if '--require-motion-director' in sys.argv or '--studio-takes' in sys.argv:
        assert 'error' not in sequence, 'Motion Director is required for this check'
    if 'error' not in sequence:   # Motion Director is built (AIVERSE_MOTION_DIRECTOR=ON): the clip joins the sequence
        linked = call('mocap_solve', name='walk_clean', model='hero', expectedModelRevision=3, clip='walk_seq',
                      sequence='scene', expectedSequenceRevision=sequence['revision'])
        assert linked['sequenceRevision'] == sequence['revision'] + 1, linked
        doc = call('motion_get', name='scene')['document']
        assert [c['clip'] for c in doc['clips']] == ['walk_seq'], doc['clips']

        print('PASS Motion Director sequence and clip readback')

    # Optional file-only acceptance. Supply two saved three-sample Studio
    # captures, without an estimator, model download or capture device.
    if '--studio-takes' in sys.argv:
        assert '--files-only' in sys.argv
        folder = Path(sys.argv[sys.argv.index('--studio-takes') + 1])
        revision = linked['sequenceRevision']
        expected = ['walk_seq']
        for index, take in enumerate(('cut', 'wide')):
            name = 'review_' + take
            filename = name + '.landmarks.json'
            data = (folder / (take + '.landmarks.json')).read_bytes()
            (project / 'mocap' / filename).write_bytes(data)
            read = call('mocap_get', name=name, count=3)
            assert read['frames'] == 3 and read['space'] == 'image'
            for i, sample in enumerate(read['frameData']):
                assert abs(sample['videoTime'] - (3 + 2*i) / 30) < 2e-6
            assert len(read['frameData']) == 3
            processed = call('mocap_process', name=name, out=name + '_3d')
            assert processed['capture']['space'] == 'world' and processed['capture']['frames'] == 3
            result = call('mocap_solve', name=name + '_3d', model='hero', clip=name,
                          expectedModelRevision=4 + index, sequence='scene', expectedSequenceRevision=revision)
            assert result['modelRevision'] == 5 + index and result['sequenceRevision'] == revision + 1
            assert result['keys'] > 0
            revision = result['sequenceRevision']
            expected.append(name)
            clips = call('motion_get', name='scene')['document']['clips']
            assert sorted(c['clip'] for c in clips) == sorted(expected)
            assert (project / 'mocap' / filename).read_bytes() == data
            print('PASS saved Studio take', name, 'solved keys', result['keys'], 'sequence revision', revision)

    assert 'error' in call('mocap_estimate', name='v', video='capture/none.mp4')
    assert 'error' in call('mocap_estimate', name='v', video='capture/walk.json', estimator='nope')
    assert 'error' in call('mocap_estimate', name='v', video='capture/walk.json', options={'model': 'models/missing.onnx'})
    assert 'error' in call('mocap_get', name='nope')

    # Upper-body footage (no hips): arms and head still drive the rig, but there is no root motion.
    def keep(limit):
        return [{'t': f['t'], 'points': [p[:3] + [0.0 if k >= limit else p[3]] for k, p in enumerate(f['points'])]} for f in world_frames]
    call('mocap_import', name='upper', document={'format': 'landmarks', 'set': 'blazepose33', 'space': 'world', 'fps': FPS, 'frames': keep(23)})
    upper = call('mocap_solve', name='upper', model='hero', dryRun=True)
    upper_channels = {(c['node'], c['path']) for c in upper['value']['channels']}
    assert ('lowerArmL', 'rotation') in upper_channels and ('hips', 'translation') not in upper_channels, upper_channels
    # Head and shoulders only (a face camera): nothing can be driven, refused with a reason instead of an empty clip.
    call('mocap_import', name='face_cam', document={'format': 'landmarks', 'set': 'blazepose33', 'space': 'world', 'fps': FPS, 'frames': keep(13)})
    assert 'nothing to solve' in call('mocap_solve', name='face_cam', model='hero', dryRun=True).get('error', '')

    # Studio timeline: planted flags per frame from the engine's contact detection.
    timeline = call('mocap_get', name='walk_clean', contacts=True)['contacts']
    assert len(timeline['left']) == FRAMES and set(timeline['left'] + timeline['right']) <= {'0', '1'}, timeline
    assert '1' in timeline['left'] and '1' in timeline['right'] and timeline['left'] != timeline['right'], timeline

    # Webcam recording saved as an inline raw-set document.
    recorded = {'format': 'landmarks', 'set': 'blazepose33', 'space': 'image', 'fps': FPS, 'image': [1280, 720],
                'source': 'studio-webcam', 'frames': image_frames[:20]}
    rec = call('mocap_import', name='webcam_take', document=recorded)
    assert rec['capture']['frames'] == 20 and rec['capture']['space'] == 'image' and rec['capture']['meta']['file'] == '(document)', rec
    assert 'error' in call('mocap_import', name='nothing')

    # Picture estimation (webcam preview): input errors are reported, nothing is written.
    assert 'base64' in call('mocap_estimate_picture', image='data:image/png;base64,***')['error']
    assert 'PNG or JPEG' in call('mocap_estimate_picture', image='aGVsbG8=')['error']
    def png_b64(w, h):
        rows = b''.join(b'\x00' + bytes([200, 120, 40, 255]) * w for _ in range(h))
        chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
        data = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b'')
        return base64.b64encode(data).decode()
    png = png_b64(8, 6)
    assert 'error' in call('mocap_estimate_picture', image=png, options={'model': 'models/missing.onnx'})
    assert 'error' in call('mocap_estimate_picture', image=png, estimator='nope')

    if writer:   # a REEL Motion-JPEG clip, 15 pictures 96x64 stored with a 90 degree display rotation
        (project / 'video').mkdir()
        subprocess.run([writer, '--write', str(project / 'video' / 'clip.mov'), '15', '96', '64', '90'], check=True, capture_output=True)
        pic = call('mocap_frame', video='video/clip.mov', time=0.25)
        assert pic['image'].startswith('data:image/png;base64,'), pic.get('error')
        assert (pic['sourceWidth'], pic['sourceHeight']) == (64, 96), pic   # display orientation
        assert (pic['width'], pic['height']) == (64, 96) and pic['time'] <= 0.25 + 1e-6, pic
        small = call('mocap_frame', video='video/clip.mov', time=0, maxSize=32)
        assert (small['width'], small['height']) == (21, 32), small
        assert 'error' in call('mocap_frame', video='../clip.mov')
        assert 'error' in call('mocap_frame', video='capture/walk.json')

        if model_writer:
            (project / 'models').mkdir(exist_ok=True)
            subprocess.run([model_writer, '--write-model', str(project / 'models' / 'simcc17.onnx')], check=True)
            opts = {'model': 'models/simcc17.onnx', 'preset': 'rtmpose-coco17', 'simcc_ratio': '1', 'mean': '0,0,0', 'std': '255,255,255'}

            def estimate(name, path='video/clip.mov', **params):
                return call('mocap_estimate', name=name, video=path, options=opts, **params)

            # Synthetic SimCC has repeated colour peaks: verify routing and Y convention, not pose accuracy.
            subprocess.run([model_writer, '--write-wholebody', str(project / 'models' / 'simcc133.onnx')], check=True)
            whole = dict(opts, model='models/simcc133.onnx', preset='rtmw-wholebody133')
            take = call('mocap_estimate', name='hands', video='video/clip.mov', options=whole, maxFrames=2)
            assert take.get('people') == 2, take
            body = call('mocap_get', name='hands', count=2, includeHands=True)
            assert body['handSpace'] == 'image'
            for sample in body['frameData']:
                for side, joint in enumerate(('leftHand', 'rightHand')):
                    xyzw = sample['hands'][side]
                    offset = 3 * body['joints'].index(joint)
                    assert len(xyzw) == 84 and xyzw[39] > 0
                    assert max(abs(xyzw[36+k] - sample['p'][offset+k]) for k in range(3)) < .001

            cut = estimate('cut', start=.081, end=.30, stride=2, maxFrames=3)
            assert cut.get('pictures') == 3 and cut['capture']['image'] == [64, 96], cut
            reopened = call('mocap_get', name='cut', count=10)
            meta = reopened['meta']
            assert meta['start'] == .081 and meta['end'] == .30 and meta['stride'] == 2 and meta['maxFrames'] == 3, meta
            samples = reopened['frameData']
            assert abs(samples[0]['t'] - .019) < 1e-6 and samples[0]['videoTime'] == .1
            assert 'videoPtsUs' not in meta and 'videoPtsUs' not in reopened
            assert call('mocap_get', name='cut', **{'from': 1}, count=1)['frameData'] == [samples[1]]
            for sample, index in zip(samples, [3, 5, 7]):
                assert abs(sample['videoTime'] - index / 30) < 1e-6
                picture = call('mocap_frame', video='video/clip.mov', time=sample['videoTime'])
                assert picture['time'] == sample['videoTime'], (picture['time'], sample['videoTime'])
                reference = call('mocap_frame', video='video/clip.mov', time=(index + .5) / 30)
                assert picture['image'] == reference['image']
            for params in [dict(start=-1), dict(start=1, end=.2), dict(end=1e20), dict(stride=0),
                           dict(stride=1.5), dict(maxFrames=-1), dict(maxFrames=2**32)]:
                assert 'error' in estimate('bad', **params), params
            assert 'bad' not in call('mocap_list')['captures']
            assert 'error' in call('mocap_frame', video='video/clip.mov', time=-.1)
            assert 'error' in call('mocap_frame', video='video/clip.mov', time=1e20)
            # The shipped test video is a procedural fractal. A synthetic graph verifies the pipeline only.
            shutil.copyfile(Path(root) / 'demos/video-screen/videos/reel-demo.mov', project / 'video/reel-demo.mov')
            demo = estimate('reel', 'video/reel-demo.mov', start=.1, stride=3, maxFrames=5)
            assert demo.get('pictures') == 5, demo
            movie = call('mocap_get', name='reel', count=5)
            pts = [f['videoTime'] for f in movie['frameData']]
            assert pts[0] >= .1 and all(a < b for a, b in zip(pts, pts[1:])), pts
            assert call('mocap_frame', video=movie['meta']['video'], time=pts[-1])['time'] == pts[-1]
            print(f"mocap file: rotated trim {len(samples)} samples, exact pictures, invalid ranges rejected, REEL demo {pts}")

    if writer and '--files-only' not in sys.argv:
        # Live camera: the clip replayed as a REEL file camera, the test SimCC graph as the estimator.
        assert 'error' in call('mocap_record_camera', name='cam', device='file:video/clip.mov', seconds=0)
        assert 'error' in call('mocap_record_camera', name='cam', device='file:video/clip.mov', seconds=1)   # no model
        if model_writer:
            assert 'error' in call('mocap_record_camera', name='cam', device='file:../clip.mov', seconds=0.3, options=opts)
            cam = call('mocap_record_camera', name='cam', device='file:video/clip.mov', seconds=0.3, options=opts)
            assert 'error' not in cam, cam
            c = cam['capture']
            assert cam['pictures'] >= 3 and c['frames'] == cam['pictures'] and c['space'] == 'image', cam
            # A camera delivers stored pictures (the clip's display rotation is not applied); `rotation` turns them.
            assert c['image'] == [96, 64] and c['meta']['origin'] == 'camera' and c['meta']['device'] == 'file:video/clip.mov', c
            turned = call('mocap_record_camera', name='cam90', device='file:video/clip.mov', seconds=0.2, rotation=90, options=opts)
            assert turned['capture']['image'] == [64, 96], turned
            assert 'error' in call('mocap_record_camera', name='cam', device='file:video/clip.mov', seconds=0.3, options=opts)  # exists
            assert call('mocap_get', name='cam')['frames'] == c['frames']
            recorded = call('mocap_record_camera', name='hands_cam', device='file:video/clip.mov', seconds=.3, options=whole)
            assert recorded.get('people', 0) > 0, recorded
            hands_cam = call('mocap_get', name='hands_cam', count=1, includeHands=True)
            assert hands_cam['handSpace'] == 'image' and len(hands_cam['frameData'][0]['hands'][0]) == 84
            print(f"mocap ops: camera recorded {cam['pictures']} pictures ({cam['people']} with a person) of {cam['cameraFrames']} camera frames")

print(f"mocap ops: {FRAMES} frames; clean jitter {clean['jitterBefore']:.4f} -> {clean['jitterAfter']:.4f}, filled {clean['filled']}; "
      f"feet slide {feet['slideBefore']:.4f} -> {feet['slideAfter']:.4f} m/s, {feet['contactSegments']} contacts; "
      f"lift depth {lifted['lift']['meanDepth']:.2f} m; solve scale {dry['scale']:.3f}, missing {dry['missingRoles']}")
