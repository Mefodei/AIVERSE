"""Opt-in MIMIC acceptance on the TensorFlow.js ASL hand clip. See docs/video-mocap.md."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import subprocess
import tempfile

from video_mocap_hands import FINGERS, capture, rig, run


def verified(folder, filename, digest):
    path = folder / filename
    if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
        raise ValueError(f'Unexpected fixture content for {filename}')
    return path


def detect(folder, reference):
    import mediapipe as mp
    import numpy as np
    from mediapipe.tasks.python import BaseOptions, vision

    video = verified(folder, 'asl_hand.25fps.mp4', '57c10fb1eb76639edf43e9675213dcc495c51851e32a3592cacaa9437be4f37e')
    model = verified(folder, 'hand_landmarker.task', 'fbc2a30080c3c557093b5ddfc334698132eb341044ccee322ccf8bcf3607cde1')
    options = vision.HandLandmarkerOptions(base_options=BaseOptions(model_asset_path=str(model)),
                                           running_mode=vision.RunningMode.VIDEO, num_hands=1)
    command = ['ffmpeg', '-nostdin', '-loglevel', 'error', '-i', str(video), '-pix_fmt', 'rgb24', '-f', 'rawvideo', '-']
    observations = []
    with vision.HandLandmarker.create_from_options(options) as reader:
        with subprocess.Popen(command, stdout=subprocess.PIPE) as decoder:
            try:
                for i in range(len(reference)):
                    pixels = decoder.stdout.read(620 * 1080 * 3)
                    frame = np.frombuffer(pixels, dtype=np.uint8).reshape((1080, 620, 3)).copy()
                    result = reader.detect_for_video(mp.Image(image_format=mp.ImageFormat.SRGB, data=frame), 40 * i)
                    assert len(result.hand_world_landmarks) == 1, i
                    assert result.handedness[0][0].category_name == 'Right', i
                    observations.append([[p.x, p.y, p.z] for p in result.hand_world_landmarks[0]])
                assert not decoder.stdout.read(1) and decoder.wait() == 0
            finally:
                if decoder.poll() is None:
                    decoder.kill()
    error = np.linalg.norm(np.asarray(observations) - np.asarray(reference), axis=2)
    print(f'MediaPipe {mp.__version__}, median difference from reference {np.median(error)*1000:.3f} mm')
    return observations


def replay(binary, project, observations):
    def call(op, **args):
        reply, = run(binary, project, [(op, args)])
        assert 'failure' not in reply and 'error' not in reply, op
        return reply

    (project / 'game.json').write_text('{"name":"Hands","id":"hands","maps":[]}', encoding='utf-8')
    (project / 'rules.json').write_text('{"types":{"object":{}}}', encoding='utf-8')
    model, roles = rig()
    call('modeling_create', name='hero', document=model)
    source = capture(0)
    # Anchor the recording to a stationary test wrist. Only right-hand
    # directions vary. The absent left hand must not add any animation.
    template = source['frames'][0]['points']
    wrist = template[112]
    source.update(fps=25, frames=[])
    for i, hand in enumerate(observations):
        assert len(hand) == 21
        points = template[:91] + [[0, 0, 0, 0] for _ in range(21)]
        for point in hand:
            points.append([wrist[k] + point[k] - hand[0][k] for k in range(3)] + [1])
        source['frames'].append(dict(points=points, t=i/25))
    (project / 'whole.json').write_text(json.dumps(source), encoding='utf-8')
    call('mocap_import', name='asl', file='whole.json')
    solve = dict(name='asl', model='hero', roles=roles, clip='take')

    def channels(clip):
        return {(c['node'], c['path']): c['values'] for c in clip['channels']}

    body = channels(call('mocap_solve', **solve, fingers=False, dryRun=True)['value'])
    baked = channels(call('mocap_solve', **solve, dryRun=True)['value'])
    fingers = {(f'Right{f}{i}', 'rotation') for f in FINGERS for i in range(3)}
    changed = {k for k in set(body) | set(baked) if body.get(k) != baked.get(k)}
    assert changed == fingers, changed ^ fingers
    for key in sorted(fingers):
        values = baked[key]
        if isinstance(values[0], (float, int)):
            values = [values[i:i+4] for i in range(0, len(values), 4)]
        assert len(values) == len(observations), key
        assert all(len(q) == 4 and abs(math.hypot(*q) - 1) < 1e-4 for q in values), key
        # q and -q represent the same rotation.
        assert any(abs(sum(x*y for x, y in zip(values[0], q))) < .999 for q in values[1:]), key
    assert call('mocap_solve', **solve, expectedModelRevision=1)['modelRevision'] == 2
    saved = call('animation_get', name='hero')['document']['clips'][0]
    assert channels(saved) == baked
    call('modeling_undo', name='hero', expectedRevision=2)
    assert not call('animation_get', name='hero')['document']['clips']
    call('modeling_redo', name='hero', expectedRevision=3)
    assert call('animation_get', name='hero')['document']['clips'][0] == saved
    print('PASS 325 frames, 15 right finger rotations, unchanged body, persistence and undo/redo')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--detect', action='store_true', help='also run MediaPipe on the original video')
    args = parser.parse_args()
    if not __debug__:
        parser.error('Assertions must be enabled')
    path = verified(args.folder, 'asl_hand_3d.full.json', 'e28ab500ca6c2babb3c6dabc0a34627e56d5851fe9936d79a34f3a2fd4c0c6d6')
    reference = json.loads(path.read_text(encoding='utf-8'))
    assert len(reference) == 325
    with tempfile.TemporaryDirectory() as temp:
        replay(str(args.binary.resolve()), Path(temp), reference)
    if args.detect:
        with tempfile.TemporaryDirectory() as temp:
            replay(str(args.binary.resolve()), Path(temp), detect(args.folder, reference))
