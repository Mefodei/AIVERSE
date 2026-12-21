"""Only used by Windows distribution acceptance. Never install a system driver."""
from contextlib import contextmanager
from hashlib import sha256
import os
from pathlib import Path
import argparse
import json
import shutil
import zipfile


LOADER = 'vulkan-1.dll'
DRIVER = 'vulkan_lvp.dll'
ICD = 'lvp_icd.x86_64.json'
RUNTIME = 'VulkanRT-1.4.309.0-Components'
HASHES = {
    LOADER: '6f6b53f86d2be29c77fdcd69e8aa2034bb90fd116b0b9dc403cf091835a88d70',
    DRIVER: 'ed801c8c08f085ddc4b006fbd7f5e5470cfb9a371575b5595aa2d21941687b2f',
    ICD: '88e3d37e12ed0947950ee39416f3395bd17cd86d3e18f69d4f834bb0716b082b',
}


def clean_package(package):
    blocked = {*HASHES, 'opengl32.dll', 'libgallium_wgl.dll'}
    if not (package / 'AiverseStudio.exe').is_file():
        raise ValueError('Missing staged Studio executable')
    if any(entry.name.lower() in blocked for entry in package.rglob('*')):
        raise ValueError('Test driver found in packaged Studio')


def verify(name, data):
    if sha256(data).hexdigest() != HASHES[name]:
        raise ValueError('Unexpected SHA-256 for ' + name)


def stage(package, dependencies, target):
    package, dependencies, target = (path.resolve() for path in (package, dependencies, target))
    clean_package(package)
    if target.exists() or package in target.parents or dependencies in target.parents:
        raise ValueError('Expected an unused isolated test directory')
    files = {name: (dependencies / name).read_bytes() for name in (DRIVER, ICD)}
    archive = dependencies / 'runtime.zip'
    # Published Windows runtime components digest in LunarG's sdk/files.json.
    if sha256(archive.read_bytes()).hexdigest() != '7d969f4d7b44e387667d3148f61559497c22d50cbe3d50adc9e5409afbce2df1':
        raise ValueError('Unexpected VulkanRT archive digest')
    with zipfile.ZipFile(archive) as source:
        files[LOADER] = source.read(RUNTIME + '/x64/' + LOADER)
    for name, data in files.items():
        verify(name, data)
    spec = json.loads(files[ICD])['ICD']
    if spec['library_path'] != '.\\' + DRIVER or spec['library_arch'] != '64':
        raise ValueError('Driver manifest must use the adjacent x64 library')
    shutil.copytree(package, target)
    for name, data in files.items():
        with (target / name).open('xb') as output:
            output.write(data)
        verify(name, (target / name).read_bytes())
    clean_package(package)
    print('PASS local x64 loader, Lavapipe and relative manifest. Distribution unchanged.')


@contextmanager
def hosted_driver(directory):
    """Expose the verified ICD only during one hosted Windows acceptance case."""
    if not (os.name == 'nt' and os.environ.get('GITHUB_ACTIONS') == 'true'
            and os.environ.get('RUNNER_ENVIRONMENT') == 'github-hosted'
            and os.environ.get('RUNNER_OS') == 'Windows'):
        yield
        return
    import ctypes
    if not ctypes.windll.shell32.IsUserAnAdmin():
        yield  # Non-elevated loaders use the process-local VK_DRIVER_FILES.
        return
    import winreg
    directory = directory.resolve(strict=True)
    root = Path(os.environ['RUNNER_TEMP']).resolve(strict=True)
    if directory.parent != root or directory.name != 'Studio isolated Vulkan':
        raise ValueError('Expected the disposable staged Vulkan folder')
    for name in HASHES:
        f = directory / name
        if f.resolve(strict=True) != f:
            raise ValueError('Unexpected redirected dependency')
        verify(name, f.read_bytes())
    # Elevated Windows loaders ignore VK_DRIVER_FILES. Never replace a value
    # or delete a registry key shared with the runner's other graphics drivers.
    manifest = str(directory / ICD)
    access = winreg.KEY_QUERY_VALUE | winreg.KEY_SET_VALUE | winreg.KEY_WOW64_64KEY
    with winreg.CreateKeyEx(winreg.HKEY_LOCAL_MACHINE, r'SOFTWARE\Khronos\Vulkan\Drivers', 0, access) as key:
        try:
            winreg.QueryValueEx(key, manifest)
        except FileNotFoundError:
            pass
        else:
            raise RuntimeError('Unexpected pre-existing staged Vulkan entry')
        winreg.SetValueEx(key, manifest, 0, winreg.REG_DWORD, 0)
        try:
            yield
        finally:
            winreg.DeleteValue(key, manifest)
            try:
                winreg.QueryValueEx(key, manifest)
            except FileNotFoundError:
                print('PASS temporary Lavapipe entry removed', flush=True)
            else:
                raise RuntimeError('Temporary Vulkan entry still present')


def check_host(log, playing):
    surface = 'Game' if playing else 'Fx'
    if (surface + ' Vulkan staged').encode() not in log.splitlines() or b'unavailable' in log:
        raise RuntimeError('Missing surface Vulkan receipt, non-staged driver or unexpected WGL fallback')
    print('PASS local Vulkan loader and Lavapipe on', surface)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('package', type=Path)
    parser.add_argument('dependencies', type=Path)
    parser.add_argument('target', type=Path)
    args = parser.parse_args()
    stage(args.package, args.dependencies, args.target)
