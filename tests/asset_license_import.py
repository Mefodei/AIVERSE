"""Run with the asset_license_audit executable as the only argument."""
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

        doc = b'{"meshes":[{}]} '
        output.write_bytes(struct.pack('<4sIII4s', b'glTF', 2, 20+len(doc), len(doc), b'JSON')+doc)
        run(1)
        args.append('--approve-commercial')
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
        for ext, payload in [('ply', b'ply\nformat binary_little_endian 1.0\nelement vertex 1\n'
                             b'property float opacity\nproperty float scale_0\nproperty float rot_0\n'
                             b'property float f_dc_0\nend_header\n'+bytes(16)),
                             ('spz', gzip.compress(struct.pack('<4sIII', b'NGSP', 2, 1, 0)))]:
            file = output.with_suffix('.'+ext)
            args[args.index('--export')+1] = str(file)
            file.write_bytes(b'bad')
            run(1)
            file.write_bytes(payload)
            run(0)
            check(True, False)
        ledger.unlink()
        check(True, False)
        print('PASS legacy project, advisory and denied policies, FLiTo grant, digest, GLB/PLY/SPZ headers and collisions')


if __name__ == '__main__':
    main()
