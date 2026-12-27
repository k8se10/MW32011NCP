"""Puts together what the level builder needs on a player's PC, out of this one: python make_runtime.py <out folder>

    Linker.exe, Unlinker.exe, raw/iw5   NCP's fork of OpenAssetTools (tools/iw5oat, GPLv3): reads the game's files, writes a level
    gsc-tool.exe                        xensik's GSC Tool (GPLv3): compiles a level's scripts
    python/                             a small Python with NumPy and Pillow, for the recipes that say what a level is made of
    *.dll beside them                   Microsoft's C++ runtime, so that nothing has to be installed

Nothing of the game is in it, and nothing of any one level either: those come with whoever has a recipe (see README.md).
"""
import glob, importlib, os, shutil, subprocess, sys, zipfile
here = os.path.dirname(os.path.abspath(__file__)); repo = os.path.dirname(os.path.dirname(here)); out = os.path.abspath(sys.argv[1])
oat = os.path.join(repo, 'tools', 'iw5oat', 'build', 'bin', 'Release_x64'); py = sys.base_prefix; ver = '%d%d' % sys.version_info[:2]
newest = max(os.path.getmtime(p) for p in glob.glob(os.path.join(repo, 'tools', 'iw5oat', 'src', '**', '*.*'), recursive=True))
for t in ('Linker.exe', 'Unlinker.exe'):
    if os.path.getmtime(os.path.join(oat, t)) < newest: sys.exit(t + ' is older than its source: build tools/iw5oat first')
if os.path.exists(out): shutil.rmtree(out)
os.makedirs(os.path.join(out, 'python'))
def put(src, *to): dst = os.path.join(out, *to); os.makedirs(os.path.dirname(dst), exist_ok=True); shutil.copyfile(src, dst)

for t in ('Linker.exe', 'Unlinker.exe'): put(os.path.join(oat, t), t)
put(os.path.join(oat, 'gsc-tool.exe'), 'gsc-tool.exe') # compiles scripts for Linker.exe
shutil.copytree(os.path.join(repo, 'tools', 'iw5oat', 'raw', 'iw5'), os.path.join(out, 'raw', 'iw5'))
put(os.path.join(repo, 'tools', 'iw5oat', 'LICENSE'), 'licenses', 'OpenAssetTools-GPLv3.txt'); put(os.path.join(here, 'SOURCE.txt'), 'licenses', 'SOURCE.txt')
crt = sorted(glob.glob(r'C:\Program Files\Microsoft Visual Studio\18\Community\VC\Redist\MSVC\14*\x64\Microsoft.VC14*.CRT'))[-1]
for d in ('msvcp140.dll', 'msvcp140_2.dll', 'msvcp140_atomic_wait.dll', 'vcruntime140.dll', 'vcruntime140_1.dll'): put(os.path.join(crt, d), d)

for f in ('python.exe', 'python%s.dll' % ver, 'python3.dll'): put(os.path.join(py, f), 'python', f)
for d in ('vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll'): put(os.path.join(crt, d), 'python', d)
for d in ('_lzma', '_ctypes'): put(os.path.join(py, 'DLLs', d + '.pyd'), 'python', d + '.pyd')
for d in glob.glob(os.path.join(py, 'DLLs', 'libffi*.dll')): put(d, 'python', os.path.basename(d))
put(os.path.join(py, 'LICENSE.txt'), 'licenses', 'Python.txt')
LEAVE = {'test', 'idlelib', 'tkinter', 'turtledemo', 'ensurepip', 'site-packages', '__pycache__', 'lib2to3', 'pydoc_data', 'venv', 'unittest', 'msilib', 'curses', 'dbm', 'sqlite3', 'wsgiref', 'xmlrpc', 'asyncio', 'multiprocessing', 'http', 'email', 'html', 'xml', '_pyrepl'}
KEEP = {'email'} # (importlib.metadata reads a package's version with it)
with zipfile.ZipFile(os.path.join(out, 'python', 'python%s.zip' % ver), 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    lib = os.path.join(py, 'Lib')
    for d, ds, fs in os.walk(lib):
        ds[:] = sorted(x for x in ds if x not in LEAVE - KEEP)
        for f in sorted(fs):
            if f.endswith('.py'): i = zipfile.ZipInfo(os.path.relpath(os.path.join(d, f), lib).replace('\\', '/'), (2026, 1, 1, 0, 0, 0)); i.compress_type = zipfile.ZIP_DEFLATED; z.writestr(i, open(os.path.join(d, f), 'rb').read())
with open(os.path.join(out, 'python', 'python%s._pth' % ver), 'w', newline='\n') as f: f.write('python%s.zip\n.\n' % ver) # only these two places: nothing of another Python on the PC

def home(name): return os.path.dirname(os.path.dirname(importlib.import_module(name).__file__)) # where this PC has it
def package(name, leave, only=None):
    site = home(name)
    for d, ds, fs in os.walk(os.path.join(site, name)):
        ds[:] = [x for x in ds if x not in leave]
        for f in fs:
            p = os.path.join(d, f); r = os.path.relpath(p, site)
            if f.endswith(('.pyi', '.pyc', '.lib', '.h', '.c', '.pxd', '.pyx', '.typed')) or (only and f.endswith('.pyd') and not f.startswith(only)): continue
            put(p, 'python', r)
package('numpy', {'tests', 'npy-pkg-config', 'f2py', '__pycache__', 'include', 'testing', 'distutils', 'doc', 'typing'})
if os.path.isdir(os.path.join(home('numpy'), 'numpy.libs')): shutil.copytree(os.path.join(home('numpy'), 'numpy.libs'), os.path.join(out, 'python', 'numpy.libs'))
package('PIL', {'__pycache__'}, ('_imaging.',))
for n, m in (('numpy', 'numpy'), ('pillow', 'PIL')):
    site = home(m)
    for l in glob.glob(os.path.join(site, n + '-*.dist-info', 'licenses', '**', '*.*'), recursive=True) + glob.glob(os.path.join(site, n + '-*.dist-info', 'licenses', 'LICENSE*')):
        if os.path.isfile(l): put(l, 'licenses', n + '-' + os.path.basename(l) + ('' if l.endswith('.txt') else '.txt'))

ok = subprocess.run([os.path.join(out, 'python', 'python.exe'), '-c', "import json, struct, lzma, zlib, hashlib, subprocess, tempfile, re, shutil, numpy as np, io; from PIL import Image; import PIL.DdsImagePlugin; b = io.BytesIO(); Image.new('RGB', (8, 8), (9, 8, 7)).save(b, 'DDS', pixel_format='DXT1'); print('works:', np.linalg.inv(np.eye(4) * 2)[0, 0], len(b.getvalue()), hashlib.sha256(b'x').hexdigest()[:8], np.__version__, Image.__version__)"], capture_output=True, text=True, cwd=out)
print(ok.stdout.strip() or ok.stderr[-1500:]); total = [(os.path.getsize(os.path.join(d, f))) for d, _, fs in os.walk(out) for f in fs]; print(len(total), 'files,', round(sum(total) / 1e6, 1), 'MB'); sys.exit(ok.returncode)
