"""Exercise the actual standalone MCP, project history and saved scatter data."""
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib


def plant():
    def chunk(tag, data):
        return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))
    pixels = b''.join(b'\0' + b''.join(
        b'\x30\xb0\x48\xff' if (4 <= x < 20 and 3 <= y < 15) or (11 <= x < 13 and 15 <= y < 30)
        else bytes(4) for x in range(24)) for y in range(32))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', 24, 32, 8, 6, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(pixels)) + chunk(b'IEND', b''))


def fixture(root):
    (root / 'maps').mkdir()
    (root / 'content').mkdir()
    (root / 'game.json').write_text('{"module":"game","rules":"rules.json","maps":[{"file":"maps/map.json"}]}')
    (root / 'rules.json').write_text('{"types":{"tree":{"health":{"max":100}}}}')
    (root / 'maps/map.json').write_text('{"size":[16,16],"entities":[]}')
    (root / 'content/leaf.png').write_bytes(plant())


def run(binary, engine, root):
    proc = subprocess.Popen([binary, '--engine', engine, '--no-editor', '--port', '0'],
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    seq = 0

    def request(method, params):
        nonlocal seq
        seq += 1
        proc.stdin.write(json.dumps(dict(jsonrpc='2.0', id=seq, method=method, params=params)) + '\n')
        proc.stdin.flush()
        for line in proc.stdout:
            if line.startswith('{'):
                reply = json.loads(line)
                if reply.get('id') == seq:
                    return reply['result']
        raise RuntimeError('No MCP response')

    def call(name, args=None, reject=False):
        result = request('tools/call', dict(name=name, arguments=args or {}))
        body = json.loads(result['content'][0]['text'])
        assert bool(result.get('isError') or 'error' in body) == reject, name
        return body

    try:
        request('initialize', dict(protocolVersion='2024-11-05', capabilities={}, clientInfo=dict(name='photo', version='1')))
        call('open_game', {'game': str(root)})
        preview, create = 'terraweave_photo_preview', 'terraweave_photo_import'
        opts = dict(source='content/leaf.png', mask='alpha', heightCm=90, textureSize=256, bloomPercent=44, leanDegrees=7)
        before = (root / 'rules.json').read_bytes()
        for bad in ['content/../leaf.png', 'leaf.png', 'content/missing.png']:
            call(preview, dict(source=bad), True)
        if sys.platform != 'win32':
            (root / 'content/link.png').symlink_to(root / 'content/leaf.png')
            call(preview, dict(source='content/link.png'), True)
        r = call(preview, opts)
        assert r['image'].startswith('data:image/png;base64,')
        add = dict(opts, revision=r['revision'], id='poppy')
        call(create, dict(add, id='../bad'), True)
        call(create, dict(add, threshold=64), True)
        call(create, dict(add, id='tree'), True)
        path = root / 'content/leaf.png'
        path.write_bytes(plant() + b'changed')
        call(create, add, True)
        path.write_bytes(plant())
        assert not (root / 'content/foliage').exists() and before == (root / 'rules.json').read_bytes()
        saved = call(create, add)
        model = root / saved['model']
        assert model.read_bytes()[:4] == b'glTF' and saved['plant']['heightCm'] == 90
        assert saved['plant']['leanDegrees'] == 7
        assert saved['plant']['triangles'] == [358, 84, 20]
        assert model.with_suffix('.glb.wind.json').is_file()
        assert saved['plant'] == json.loads((model.parent / 'catalog.json').read_text())['plants'][0]
        call(create, add, True)
        for direction in ('undo', 'redo'):
            version = call('project_history_status')['version']
            call('project_history_step', dict(direction=direction, expectedVersion=version))
            types = call('rules_get', dict(path='types'))['value']
            assert ('poppy' in types) == (direction == 'redo') and model.exists()
        path.unlink()
        call('open_game', {'game': str(root)})
        assert call('rules_get', dict(path='types.poppy.view.model'))['value'] == saved['model']
        mixed = call('terrain_scatter', dict(x=8, z=8, radius=5, density=30, spacing=0.25, types=['tree','poppy']))
        assert {o['type'] for o in mixed['objects']} == {'tree', 'poppy'}
        call('undo')
        call('map_save', {'file':'maps/map.json'})
        assert not json.loads((root / 'maps/map.json').read_text()).get('entities')
        call('redo')
        call('map_save', {'file':'maps/map.json'})
        call('map_open', {'file':'maps/map.json'})
        assert len(json.loads((root / 'maps/map.json').read_text())['entities']) == mixed['placed']
        # Reuse the immutable pack in another project without a source image.
        with tempfile.TemporaryDirectory() as second:
            other = Path(second)
            fixture(other)
            (other / 'content/leaf.png').unlink()
            target = other / 'content/copied'
            shutil.copytree(model.parent, target)
            call('open_game', {'game': str(other)})
            copied = dict(source='content/copied/plant.glb')
            review = call(preview, copied)
            args = dict(copied, revision=review['revision'], id='wildflower')
            sidecar = target / 'plant.glb.wind.json'
            original = sidecar.read_bytes()
            sidecar.write_bytes(original + b' ')
            call(create, args, True)
            sidecar.write_bytes(original)
            assert call(create, args)['model'] == copied['source']
            assert call('rules_get', dict(path='types.wildflower.view.model'))['value'] == copied['source']
            call('open_game', {'game': str(root)})
    finally:
        proc.stdin.close()
        proc.wait(timeout=15)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        project = Path(tmp)
        fixture(project)
        if len(sys.argv) > 3:
            subprocess.run([sys.argv[3], '--photo-foliage', sys.argv[2], str(project)], check=True, timeout=90)
        else:
            run(sys.argv[1], sys.argv[2], project)
    print('Photo foliage PASS')
