"""Stage verified Web demo assets for the static site."""
import hashlib
import re
from pathlib import Path
import subprocess

# Old verified bundles created a throwaway WebGL context before the real canvas.
# Retain the immutable raw bytes; replace only this known HTML preflight expression.
_LEGACY_WEBGL_PROBE = 'document.createElement("canvas").getContext("webgl2")'
_WEBGL_INTERFACE_PROBE = '(typeof WebGL2RenderingContext!=="undefined"/*aiv-webgl-interface*/)'


def versioned_index(html, files):
    """Pin the page to its own runtime files and say what failed.

    The file names stay index.js / index.wasm / index.data on every publish, and browsers (Safari
    above all) may keep an older copy for a while: a new page with an old runtime cannot start.
    The query is the digest of the verified files, so a republish always loads a matching set.
    """
    version = hashlib.sha256(''.join(files[k] for k in sorted(files)).encode()).hexdigest()[:12]
    text = html.decode('utf-8')
    text = text.replace(_LEGACY_WEBGL_PROBE, _WEBGL_INTERFACE_PROBE, 1)
    text = re.sub(r'(<script[^>]*\ssrc=)(["\']?)index\.js\2', rf'\1\2index.js?v={version}\2', text, count=1)
    text = text.replace('var Module={', f'var Module={{locateFile:function(p){{return p+"?v={version}"}},', 1)
    # Show the error itself instead of a pointer to the console.
    text = text.replace('window.onerror=function(){Module.setStatus("Error: see the browser console")}',
                        'window.onerror=function(m){Module.setStatus("Error: "+(m||"see the browser console"))}', 1)
    return text.encode('utf-8')


def unversioned_index(html):
    """Inverse of versioned_index for a page that is already published on gh-pages."""
    text = html.decode('utf-8')
    text = text.replace(_WEBGL_INTERFACE_PROBE, _LEGACY_WEBGL_PROBE, 1)
    text = re.sub(r'(index\.js)\?v=[0-9a-f]{12}', r'\1', text, count=1)
    text = re.sub(r'var Module=\{locateFile:function\(p\)\{return p\+"\?v=[0-9a-f]{12}"\},', 'var Module={', text, count=1)
    text = text.replace('window.onerror=function(m){Module.setStatus("Error: "+(m||"see the browser console"))}',
                        'window.onerror=function(){Module.setStatus("Error: see the browser console")}', 1)
    return text.encode('utf-8')


# Emscripten passes its output path through PACKAGE_NAME and dependency IDs.
# Keep the virtual filename identical in both places, independent of the build root.
def portable_loader(data):
    package = re.search(rb'\bPACKAGE_NAME\s*=\s*"([^"]+)"', data)
    if not package or package[1] == b'index.data':
        return data
    if not package[1].endswith(b'/index.data'):
        raise ValueError('unexpected preload filename')
    return data.replace(b'"' + package[1] + b'"', b'"index.data"').replace(
        b'"datafile_' + package[1] + b'"', b'"datafile_index.data"')


def check_portable(data, relative):
    # Scan raw binary strings too. Do not include the offending filename in errors.
    # The JS runtime creates /home/web_user in MEMFS on every platform.
    if re.search(rb'/(?:Volumes|Users|private/var/folders|private/tmp)/|/home/(?!web_user\b)|[A-Za-z]:[\\/]+Users[\\/]+', data):
        raise ValueError(f'local build path in {relative}')


def copy_web_demos(entries, out, demo_root, repo):
    """Copy only declared assets. The checked-in digests pin the tested browser build."""
    for slug, files in entries.items():
        if not re.fullmatch(r'[a-z0-9]+(?:-[a-z0-9]+)*', slug) or 'index.html' not in files:
            raise ValueError(f'invalid demo or missing index.html: {slug}')
        source = demo_root / slug if demo_root else None
        for name, digest in files.items():
            parts = name.split('/')
            if (not all(re.fullmatch(r'[a-zA-Z0-9][a-zA-Z0-9._-]*', part) for part in parts)
                    or not re.fullmatch(r'[a-f0-9]{64}', digest)):
                raise ValueError(f'invalid demo asset: {slug}/{name}')
            relative = f'demos/{slug}/{name}'
            data = None
            if source and source.exists():
                data = (source / name).read_bytes()
            elif name == 'index.html' and (repo / relative).is_file():
                # A checked-in page can change independently of its published WASM.
                # Other demos have source templates that differ from their built pages.
                page = (repo / relative).read_bytes()
                if hashlib.sha256(page).hexdigest() == digest:
                    data = page
            if data is None:
                previous = subprocess.run(['git', 'cat-file', 'blob', f'origin/gh-pages:{relative}'],
                                          cwd=repo, capture_output=True)
                if previous.returncode:
                    raise ValueError(f'{relative} is missing. Supply its verified build with --demo-root.')
                data = previous.stdout
                if name == 'index.html':
                    data = unversioned_index(data)
            if hashlib.sha256(data).hexdigest() != digest:
                raise ValueError(f'checksum mismatch for {relative}. Supply its verified build with --demo-root.')
            if name == 'index.html':
                data = versioned_index(data, files)
            check_portable(data, relative)
            target = out / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
    if entries:
        # Git must preserve the exact bytes when the publisher stages the Pages tree.
        (out / 'demos/.gitattributes').write_text('* -text\n', encoding='ascii')


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser(description='Normalize the Emscripten preload package name')
    parser.add_argument('--loader', type=Path, required=True)
    loader = parser.parse_args().loader
    data = portable_loader(loader.read_bytes())
    check_portable(data, loader.name)
    loader.write_bytes(data)
