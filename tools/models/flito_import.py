"""Import an independently authorized FLiTo export. Never fetch or run model weights."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile


def sha(path):
    with path.open('rb') as stream:
        digest = hashlib.sha256()
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
        return digest.hexdigest()


def check_mesh(doc, stream, size):
    """Bound core POSITION data to the actual BIN chunk before registration."""
    def require(ok):
        if not ok:
            raise ValueError('Missing or invalid embedded geometry')

    def index(rows, i):
        require(isinstance(rows, list) and type(i) is int and 0 <= i < len(rows))
        return rows[i]

    def uint(n):
        require(type(n) is int and n >= 0)
        return n

    require(doc.get('asset', {}).get('version') == '2.0')
    buffers = doc.get('buffers')
    buf = index(buffers, 0)
    require(len(buffers) == 1 and 'uri' not in buf)
    require(all('uri' not in image for image in doc.get('images', [])))
    length = uint(buf.get('byteLength'))
    chunk = stream.read(8)
    require(len(chunk) == 8)
    n, kind = struct.unpack('<I4s', chunk)
    require(kind == b'BIN\0' and n % 4 == 0 and length <= n <= length + 3 and stream.tell() + n <= size)
    require(doc.get('meshes'))
    for mesh in doc['meshes']:
        require(mesh.get('primitives'))
        for primitive in mesh['primitives']:
            position = primitive.get('attributes', {}).get('POSITION')
            accessor = index(doc.get('accessors'), position)
            require(accessor.get('type') == 'VEC3')
            width = {5120: 3, 5121: 3, 5122: 6, 5123: 6, 5126: 12}.get(accessor.get('componentType'))
            count = uint(accessor.get('count'))
            require(width and count)
            view = index(doc.get('bufferViews'), accessor.get('bufferView'))
            require(uint(view.get('buffer')) == 0)
            span = uint(view.get('byteLength'))
            require(uint(view.get('byteOffset', 0)) + span <= length)
            stride = uint(view.get('byteStride', width))
            start = uint(accessor.get('byteOffset', 0))
            require(stride >= width and start + (count - 1) * stride + width <= span)


def validate_export(path, splatconv):
    """Check staged bytes before the project or its ledger can reference them."""
    if path.suffix in ('.ply', '.spz'):
        decoder = splatconv or shutil.which('splatconv')
        if not decoder:
            raise ValueError('Scan import requires --splatconv')
        # Use the same decoder as Studio, including SPZ v4 compressed streams.
        # The converted copy lives only inside the private staging directory.
        result = subprocess.run([decoder, path, path.with_suffix('.aspl'), '--json'],
                                stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        if result.returncode:
            raise ValueError('Engine could not decode scan')
        info = json.loads(result.stdout)
        if (info.get('source') != path.suffix[1:] or not info.get('splats') or info.get('dropped')
                or not path.with_suffix('.aspl').is_file()):
            raise ValueError('Invalid or incomplete scan')
        return
    with path.open('rb') as stream:
        header = stream.read(20)
        if path.suffix == '.glb' and len(header) == 20:
            magic, version, size, length, kind = struct.unpack('<4sIII4s', header)
            if (magic == b'glTF' and version == 2 and size == path.stat().st_size
                    and kind == b'JSON' and 0 < length <= min(16 << 20, size-20)):
                if length % 4:
                    raise ValueError('Misaligned GLB chunk')
                check_mesh(json.loads(stream.read(length)), stream, size)
                return
    raise ValueError('Expected a self-contained GLB mesh or Gaussian PLY/SPZ export')


def checked(value):
    if (not value.strip() or len(value) > 1024 or any(ord(c) < 32 for c in value)
            or value.startswith(('/', '~', '\\')) or re.match(r'^[A-Za-z]:', value) or 'file:' in value.lower()):
        raise ValueError('Use public metadata and grant references without local paths')
    return value


def ingest(args):
    root = args.project.resolve(strict=True)
    if not (root/'game.json').is_file() or not re.fullmatch('[a-z][a-z0-9_-]{0,62}', args.name):
        raise ValueError('Select a project and a lowercase asset slug')
    if not args.approve_commercial:
        raise ValueError('Review separate product-use rights before import')
    source = args.export
    if source.suffix not in ('.glb', '.ply', '.spz') or not source.is_file():
        raise ValueError('Choose a GLB, PLY or SPZ export')
    folder = root/'models'/'flito'
    ledger = root/'asset-licenses.json'
    if any(p.is_symlink() for p in (root/'models', folder, ledger)):
        raise ValueError('Linked project output is forbidden')
    dest = folder/(args.name+source.suffix)
    rel = dest.relative_to(root).as_posix()
    row = dict(path=rel, source=checked(args.source), author=checked(args.author),
               license=checked(args.license), commercial='approved', evidence=checked(args.evidence),
               inputSha256=sha(args.image),
               model=dict(id='apple/FLiTo', author='Apple', source='https://huggingface.co/apple/FLiTo',
                          license='separate-grant', evidence=checked(args.grant), commercial='approved'))
    lock = root/'.flito-import.lock'
    lock.touch(exist_ok=False)
    try:
        if ledger.exists() and ledger.stat().st_size > 4 << 20:
            raise ValueError('Ledger exceeds 4 MiB')
        data = json.loads(ledger.read_text(encoding='utf-8')) if ledger.exists() else dict(schema=1, enforce=True, assets=[])
        if data.get('schema') != 1 or not isinstance(data.get('assets'), list):
            raise ValueError('Invalid licence ledger')
        if any(item.get('path') == rel for item in data['assets']):
            raise ValueError('Asset already registered')
        folder.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=root) as temp:
            staged = Path(temp)/dest.name
            shutil.copyfile(source, staged)
            validate_export(staged, args.splatconv)
            row['sha256'] = sha(staged)
            data['assets'].append(row)
            updated = Path(temp)/ledger.name
            updated.write_text(json.dumps(data, indent=2)+'\n', encoding='utf-8')
            if updated.stat().st_size > 4 << 20:
                raise ValueError('Ledger exceeds 4 MiB')
            with dest.open('xb') as out:
                try:
                    with staged.open('rb') as stream:
                        shutil.copyfileobj(stream, out)
                    out.close()
                    os.replace(updated, ledger)
                except BaseException:
                    out.close()
                    dest.unlink()
                    raise
    finally:
        lock.unlink()
    return rel


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('project', 'export', 'image'):
        parser.add_argument('--'+key, type=Path, required=True)
    for key in ('name', 'source', 'author', 'license', 'evidence', 'grant'):
        parser.add_argument('--'+key, required=True)
    parser.add_argument('--splatconv', type=Path, help='Trusted engine scan converter for PLY and SPZ')
    parser.add_argument('--approve-commercial', action='store_true')
    args = parser.parse_args()
    if args.export.suffix in ('.ply', '.spz') and not (args.splatconv or shutil.which('splatconv')):
        parser.exit(1, 'Scan import requires the engine splatconv tool. Supply --splatconv or set PATH.\n')
    try:
        print(ingest(args))
    except (ValueError, OSError, TypeError, AttributeError, EOFError, RecursionError) as error:
        parser.exit(1, 'Import refused. Check file formats, rights, metadata and destination ('+
                    type(error).__name__+').\n')
