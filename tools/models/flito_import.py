"""Import an independently authorized FLiTo export. Never fetch or run model weights."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import tempfile


def sha(path):
    with path.open('rb') as stream:
        digest = hashlib.sha256()
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
        return digest.hexdigest()


def validate_export(path):
    """Check container identity. The normal engine importer owns full decoding."""
    with path.open('rb') as stream:
        header = stream.read(20)
        if path.suffix == '.glb' and len(header) == 20:
            magic, version, size, length, kind = struct.unpack('<4sIII4s', header)
            if (magic == b'glTF' and version == 2 and size == path.stat().st_size
                    and kind == b'JSON' and 0 < length <= min(16 << 20, size-20)):
                doc = json.loads(stream.read(length))
                if (doc.get('meshes') and all('uri' not in row for key in ('buffers', 'images')
                                              for row in doc.get(key, []))):
                    return
        if path.suffix == '.spz' and header.startswith((b'\x1f\x8b', b'NGSP')):
            import gzip
            stream.seek(0)
            if header.startswith(b'\x1f\x8b'):
                with gzip.GzipFile(fileobj=stream) as f:
                    header = f.read(16)
            if len(header) >= 16 and header[:4] == b'NGSP' and int.from_bytes(header[8:12], 'little'):
                return
        if path.suffix == '.ply':
            stream.seek(0)
            h, sep, payload = stream.read(65536).partition(b'end_header')
            if (h.startswith(b'ply') and sep and payload.strip() and b'element vertex ' in h
                    and all(prop in h.split() for prop in (b'opacity', b'scale_0', b'rot_0', b'f_dc_0'))):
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
            validate_export(staged)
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
    parser.add_argument('--approve-commercial', action='store_true')
    try:
        print(ingest(parser.parse_args()))
    except (ValueError, OSError, TypeError, AttributeError, EOFError, RecursionError) as error:
        parser.exit(1, 'Import refused. Check file formats, rights, metadata and destination ('+
                    type(error).__name__+').\n')
