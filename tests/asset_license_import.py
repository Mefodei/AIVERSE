"""Run with the asset_license_audit executable and optionally splatconv and aiversemcp."""
import gzip
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def main():
    with tempfile.TemporaryDirectory() as tmp:
        project = Path(tmp)/'game'
        project.mkdir()
        (project/'game.json').write_text('{}')
        ledger = project/'asset-licenses.json'

        def check(ok, blocked):
            result = json.loads(subprocess.check_output([sys.argv[1], str(project)]))
            assert result['ok'] == ok and result['blocked'] == blocked, result

        check(True, False)
        named = project/'модель.glb'
        named.write_bytes(b'fixture')
        asset_row = dict(path=named.name, author='Studio', source='sample', license='original',
                         commercial='approved', evidence='review', sha256=hashlib.sha256(b'fixture').hexdigest())
        ledger.write_text(json.dumps(dict(schema=1, enforce=True, assets=[asset_row])), encoding='utf-8')
        check(True, False)
        ledger.write_text('{"schema":1,"assets":[{"path":"../escaped"}]}')
        check(False, False)
        ledger.write_text('{"schema":1,"assets":[{"path":"missing","commercial":"denied"}]}')
        check(False, True)
        ledger.unlink()
        source = Path(tmp)/'photo.png'
        source.write_bytes(b'input')
        output = Path(tmp)/'demo.glb'
        args = [sys.executable, '-B', str(Path(__file__).resolve().parents[1]/'tools/models/flito_import.py'),
                '--project', str(project), '--image', str(source), '--export', str(output),
                '--name', 'sample', '--source', 'fixture', '--author', 'example', '--license', 'fixture',
                '--grant', 'fixture', '--evidence', 'fixture']

        def run(expected):
            result = subprocess.run(args, capture_output=True)
            assert result.returncode == expected, result.stderr

        def glb(count=3, embedded=True, **changes):
            model = dict(asset=dict(version='2.0'), buffers=[dict(byteLength=36)],
                         bufferViews=[dict(buffer=0, byteLength=36)],
                         accessors=[dict(bufferView=0, componentType=5126, count=count, type='VEC3',
                                         min=[0, 0, 0], max=[1, 1, 0])],
                         nodes=[dict(name='Vase', mesh=0)], scenes=[dict(nodes=[0])], scene=0,
                         meshes=[dict(primitives=[dict(attributes=dict(POSITION=0))])])
            model.update(changes)
            doc = json.dumps(model).encode()
            doc += b' ' * (-len(doc) % 4)
            chunk = struct.pack('<I4s9f', 36, b'BIN\0', 0, 0, 0, 1, 0, 0, 0, 1, 0) if embedded else b''
            return struct.pack('<4sIII4s', b'glTF', 2, 20+len(doc)+len(chunk), len(doc), b'JSON')+doc+chunk

        output.write_bytes(glb())
        run(1)
        args.append('--approve-commercial')
        for bad in (glb(meshes=[{}]), glb(embedded=False), glb(count=4), glb(count=0),
                    glb(images=[dict(uri='external.png')]), glb(bufferViews=[dict(buffer=0, byteLength=37)]),
                    glb(nodes=[dict(name='Vase', mesh=0)], scenes=[dict(nodes=[0])], scene=0,
                         meshes=[dict(primitives=[dict(attributes=dict(POSITION=-1))])])):
            output.write_bytes(bad)
            run(1)
            assert not ledger.exists() and not (project/'models/flito/sample.glb').exists()
            assert not (project/'.flito-import.lock').exists()
        output.write_bytes(glb())
        run(0)
        check(True, False)
        old = ledger.read_bytes()
        run(1)
        assert ledger.read_bytes() == old
        entry = json.loads(old)
        entry['assets'][0]['model']['license'] = 'apple-amlr'
        ledger.write_text(json.dumps(entry))
        check(False, True)
        ledger.write_bytes(old)
        asset = project/'models/flito/sample.glb'
        asset.write_bytes(b'changed')
        check(False, True)
        asset.write_bytes(output.read_bytes())
        if len(sys.argv) > 2:
            args.extend(['--splatconv', sys.argv[2]])
            names = 'x y z f_dc_0 f_dc_1 f_dc_2 opacity scale_0 scale_1 scale_2 rot_0 rot_1 rot_2 rot_3'
            ply = ('ply\nformat binary_little_endian 1.0\nelement vertex 1\n' +
                   ''.join('property float '+k+'\n' for k in names.split()) + 'end_header\n').encode()
            spz = struct.pack('<4sIII', b'NGSP', 2, 1, 0)
            for ext, header, payload in [
                    ('ply', ply, ply+struct.pack('<14f', 0,0,0, 0,0,0, 3,-2,-2,-2, 1,0,0,0)),
                    ('spz', gzip.compress(spz), gzip.compress(spz + bytes(9) + bytes([255]+[128]*9)))]:
                file = output.with_suffix('.'+ext)
                args[args.index('--export')+1] = str(file)
                previous = ledger.read_bytes()
                for bad in (b'bad', header, payload[:-12]):
                    file.write_bytes(bad)
                    run(1)
                    assert ledger.read_bytes() == previous
                    assert not (project/'models/flito'/('sample.'+ext)).exists()
                    assert not (project/'.flito-import.lock').exists()
                file.write_bytes(payload)
                converter = args[-1]
                args[-1] = str(project/'missing-converter')
                run(1)
                assert ledger.read_bytes() == previous
                assert not (project/'models/flito'/('sample.'+ext)).exists()
                args[-1] = converter
                run(0)
                check(True, False)
                assert not list(project.rglob('*.aspl'))
            print('PASS native PLY and SPZ decoding, incomplete scan rollback')
            if len(sys.argv) > 3:
                import shutil
                root = Path(__file__).resolve().parents[1]
                sys.path.insert(0, str(root/'tools/mcp'))
                import workspace_stdio
                shutil.copytree(root/'demos/splat-scene', project, dirs_exist_ok=True)
                rules = json.loads((project/'rules.json').read_text(encoding='utf-8'))
                rules['types']['soldier'].setdefault('view', {})['model'] = 'models/flito/sample.glb'
                (project/'rules.json').write_text(json.dumps(rules), encoding='utf-8')
                report, mesh, *scans = workspace_stdio.run(sys.argv[3], project, [
                    ('asset_license_check', {}), ('model_info', {'type':'soldier'}),
                    ('splat_info', {'path':'models/flito/sample.ply'}),
                    ('splat_info', {'path':'models/flito/sample.spz'})])
                assert report.get('ok') and not report['blocked']
                assert 'Vase' in mesh.get('nodes', [])
                assert [v.get('splats') for v in scans] == [1,1]
                print('PASS Workspace ledger and GLB, PLY, SPZ readback')
        ledger.unlink()
        check(True, False)
        print('PASS legacy project, advisory and denied policies, FLiTo grant, digest, GLB geometry and collisions')


if __name__ == '__main__':
    main()
