"""MIMIC regression: only distal WholeBody points change. Each call reopens a temporary project."""
import json
import math
from pathlib import Path
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools' / 'mcp'))
from workspace_stdio import run

FINGERS = ('thumb', 'index', 'middle', 'ring', 'pinky')


def rig():
    nodes = [{'id': 'hips', 'translation': [0, .93, 0]}]
    roles = {'Hips': 'hips'}

    def add(name, parent, x, y, z):
        nodes.append({'id': name, 'parent': parent, 'translation': [x, y, z]})

    for side, sign in [('Left', 1), ('Right', -1)]:
        for role in ['UpperLeg', 'LowerLeg', 'Foot', 'UpperArm', 'LowerArm', 'Hand']:
            roles[side + role] = side + role
        add(side + 'UpperLeg', 'hips', sign * .1, -.02, 0)
        add(side + 'LowerLeg', side + 'UpperLeg', 0, -.42, 0)
        add(side + 'Foot', side + 'LowerLeg', 0, -.42, 0)
        add(side + 'UpperArm', 'hips', sign * .2, .5, 0)
        add(side + 'LowerArm', side + 'UpperArm', 0, -.28, 0)
        add(side + 'Hand', side + 'LowerArm', 0, -.25, 0)
        for f, name in enumerate(FINGERS):
            prefix = side + name
            add(prefix + '0', side + 'Hand', sign * (f - 2) * .018, -.08, 0)
            add(prefix + '1', prefix + '0', 0, -.025, 0)
            add(prefix + '2', prefix + '1', 0, -.025, 0)
    return dict(version=1, parameters={}, nodes=nodes, materials=[], clips=[], skins=[], graph=None), roles


def capture(curl, image=False, missing=False):
    frames = []
    for i in range(5):
        points = [[0, 0, 0, 0] for _ in range(133)]

        def put(index, x, y, z):
            points[index] = [320 + 200*x, 460 - 200*y, 0, 1] if image else [x, -y, -z, 1]

        put(0, 0, 1.65, .08)
        for side, sign in enumerate([1, -1]):
            put(1 + side, .03*sign, 1.68, .07)
            put(3 + side, .07*sign, 1.65, 0)
            put(5 + side, .2*sign, 1.43, 0)
            put(7 + side, .24*sign, 1.19, .12)
            put(9 + side, .21*sign, 1, .31)
            put(11 + side, .1*sign, .93, 0)
            put(13 + side, .1*sign, .5, .04)
            put(15 + side, .1*sign, .08, 0)
            base = 91 + 21*side
            put(base, .21*sign, 1, .31)
            for f in range(5):
                x, y, z = (.21 + (f - 2)*.018)*sign, .92, .31
                put(base + 1 + 4*f, x, y, z)
                for k in range(3):
                    a = curl * (k + 1) * math.sin(i*math.pi/4)
                    y -= .025 * math.cos(a)
                    if image:
                        x += .025 * math.sin(a)
                    else:
                        z += .025 * math.sin(a)
                    put(base + 2 + 4*f + k, x, y, z)
        if missing:
            points[112+8][3] = .05
        frames.append(dict(t=i/30, points=points))
    return dict(format='landmarks', set='wholebody133', image=[640, 480], fps=30,
                space='image' if image else 'world', frames=frames)


def test(binary, project):
    def call(op, **args):
        reply, = run(binary, project, [(op, args)])
        assert 'failure' not in reply and 'error' not in reply, (op, str(reply)[:500])
        return reply

    model, roles = rig()
    call('modeling_create', name='hero', document=model)
    solve = dict(model='hero', roles=roles, clip='take', dryRun=True)
    for name, doc in [('open', capture(0)), ('curl', capture(.65)), ('left', capture(.65, missing=True)),
                      ('screen', capture(.35, image=True))]:
        call('mocap_import', name=name, document=doc)

    def channels(name, **options):
        clip = call('mocap_solve', name=name, **solve, **options)['value']
        return {(c['node'], c['path']): c['values'] for c in clip['channels']}

    opened, curled = channels('open'), channels('curl')
    expected = {(side + name + str(k), 'rotation')
                for side in ('Left', 'Right') for name in FINGERS for k in range(3)}
    changed = {key for key in opened.keys() | curled.keys() if opened.get(key) != curled.get(key)}
    assert changed == expected, ('only the 30 finger rotations should differ', changed ^ expected)
    body = channels('curl', fingers=False)
    assert channels('open', fingers=False) == body
    simple = dict(model, nodes=[n for n in model['nodes'] if not n['id'].endswith(('0', '1', '2'))])
    call('modeling_create', name='simple', document=simple)
    simple_clip = call('mocap_solve', name='curl', **dict(solve, model='simple'))['value']
    assert {(c['node'], c['path']): c['values'] for c in simple_clip['channels']} == body
    assert expected.intersection(channels('left')) == {key for key in expected if key[0].startswith('Left')}

    collapsed = capture(.65)
    for frame in collapsed['frames']:
        frame['points'][99] = frame['points'][98]
    call('mocap_import', name='collapsed', document=collapsed)
    assert expected.intersection(channels('collapsed')) == {key for key in expected if key[0].startswith('Right')}

    def page(name):
        return call('mocap_get', name=name, count=1, includeHands=True, **{'from': 2})

    raw = page('curl')
    assert raw['handSpace'] == 'world' and len(raw['joints']) == 26
    hands = raw['frameData'][0]['hands']
    assert [len(side) for side in hands] == [84, 84] and abs(hands[0][1] - 1) < 1e-5
    assert 'hands' not in call('mocap_get', name='curl', count=1)['frameData'][0]
    call('mocap_process', name='curl', out='clean', skipFeet=True)
    assert page('clean')['frameData'][0]['hands'] == hands
    assert expected.issubset(channels('clean'))
    call('mocap_process', name='screen', out='lifted', skipFeet=True)
    lifted = page('lifted')
    assert lifted['space'] == 'world' and lifted['handSpace'] == 'image'
    assert lifted['frameData'][0]['hands'] == page('screen')['frameData'][0]['hands']
    assert expected.issubset(channels('lifted'))

    def invalid(doc):
        reply, = run(binary, project, [('mocap_import', dict(name='bad', document=doc))])
        assert 'failure' in reply or 'error' in reply
        assert not (project / 'mocap' / 'bad.landmarks.json').exists()

    native = json.loads((project / 'mocap' / 'curl.landmarks.json').read_text(encoding='utf-8'))
    invalid(dict(native, hands=native['hands'][:-1]))
    invalid(dict(native, handSpace='unknown'))
    native['hands'][0][0][3] = 2
    invalid(native)
    del native['hands'], native['handSpace']
    call('mocap_import', name='legacy', document=native)
    assert 'handSpace' not in page('legacy') and channels('legacy') == body
    bad = capture(.65)
    bad['frames'][0]['points'][91][3] = -1
    invalid(bad)
    assert call('modeling_get', name='hero')['revision'] == 1
    written = call('mocap_solve', name='curl', model='hero', roles=roles, clip='take', expectedModelRevision=1)
    assert written['modelRevision'] == 2
    saved = call('animation_get', name='hero')['document']['clips'][0]
    assert {(c['node'], c['path']): c['values'] for c in saved['channels']} == curled
    call('modeling_undo', name='hero', expectedRevision=2)
    assert not call('animation_get', name='hero')['document']['clips']
    call('modeling_redo', name='hero', expectedRevision=3)
    assert call('animation_get', name='hero')['document']['clips'][0] == saved
    print('PASS 30 finger rotations, unchanged body, opt-out, one hand, persistence, lifting, validation, undo/redo')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        (folder / 'game.json').write_text('{"name":"Hands","id":"hands","maps":[]}', encoding='utf-8')
        (folder / 'rules.json').write_text('{"types":{"object":{}}}', encoding='utf-8')
        test(str(Path(sys.argv[1]).resolve()), folder)
