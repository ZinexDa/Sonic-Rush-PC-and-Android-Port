"""Stage local GitHub release files. No network access and no signing credentials."""
from argparse import ArgumentParser
from hashlib import sha256
from io import BytesIO
from pathlib import Path
from stat import S_ISLNK
from zipfile import ZipFile, ZIP_DEFLATED
import os
import re
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
PLATFORM = ROOT / 'platform'
ROUTES = PLATFORM / 'android/app/src/main/assets/vs'
WEB = PLATFORM / 'launcher/web/launcher'
WIN = 'SonicRush-Windows-x64.zip'
APK = 'SonicRush-Android.apk'
ROUTE_FILES = [f'z{zone}{act}_{slot}.rte'
               for zone in range(1, 8) for act in (1, 2) for slot in (0, 1)]
MENU_ART = {
    'back.png', 'button.png', 'button_active.png', 'focus.png', 'font8.ttf', 'menu.png',
    'mnu_titl_bg01_a.png', 'mnu_titl_bg01_b.png', 'mnu_titl_bg03_a.png',
    'plaque.png', 'title_logo_base.png', 'title_logo_eng.png',
}
# SHA-256 over the individual file digests in filename order. Review the
# reference export if prepare-art.mjs or its PNG compressor changes.
MENU_DIGEST = '2dbbe0c02c170631250470eb7344a013a6da223609ab9ece5458ec98c5d11c9c'


def require(ok, message):
    if not ok:
        raise SystemExit(message)


def check_paths(data, name):
    # Release binaries should not contain the builder's profile or work tree.
    for path in (Path.home(), ROOT):
        for text in (str(path), path.as_posix()):
            if len(text) < 5:
                continue
            for encoded in ('utf-8', 'utf-16le'):
                require(text.lower().encode(encoded) not in data.lower(), f'Local build path in {name}')


def launcher_assets(args):
    names = {'OFL.txt', 'pixel.ttf'}
    if args.launcher_art:
        names.update(MENU_ART)
    require(not WEB.is_symlink() and {f.name for f in WEB.iterdir()} == names,
            'Expected a clean launcher directory or the full export with --launcher-art.')
    assets = {}
    for name in names:
        file = WEB / name
        require(file.is_file() and not file.is_symlink(), f'Invalid launcher asset: {name}')
        assets[name] = file.read_bytes()
    if args.launcher_art:
        digest = sha256(b''.join(sha256(assets[n]).digest() for n in sorted(MENU_ART)))
        require(digest.hexdigest() == MENU_DIGEST, 'Expected the ASCP revision 0 launcher_art export.')

    # Tauri embeds these paths in the asset map. Reject a stale executable
    # built before the export, or one with local artwork in a clean release.
    launcher = args.launcher.read_bytes()
    embedded = {n for n in MENU_ART if ('/launcher/' + n).encode('ascii') in launcher}
    require(embedded == (names & MENU_ART), 'Rebuild the Windows launcher with the selected art.')
    return {'assets/launcher/' + n: data for n, data in assets.items()}


def windows(args):
    from dependency_notices import windows_notices

    files = {name: args.pc / name for name in (
        'sonicrush.exe', 'srdc_import_cli.exe', 'srdc_mod_cli.exe', 'SDL2.dll')}
    files.update({
        'sonicrush-launcher.exe': args.launcher,
        'README.md': PLATFORM / 'launcher/README.md',
        'gamecontrollerdb.txt': PLATFORM / 'controllerdb/gamecontrollerdb.txt',
        'Controllers.md': PLATFORM / 'controllerdb/README.md',
        'licenses/SDL_GameControllerDB.txt': PLATFORM / 'controllerdb/LICENSE',
        'licenses/Press-Start-2P.txt': WEB / 'OFL.txt',
        'licenses/SDL2.txt': args.licenses / 'SDL2/LICENSE.txt',
        'licenses/zlib.txt': args.licenses / 'zlib/LICENSE',
    })
    for name in ROUTE_FILES:
        files['vs/' + name] = ROUTES / name
    sample = BytesIO()
    with ZipFile(sample, 'w', ZIP_DEFLATED) as z:
        for name in ('mod.ini', 'disc/debug/start.txt'):
            z.write(PLATFORM / 'mods/example' / name, name)
    dest = args.output / WIN
    tmp = dest.with_suffix('.next.zip')
    notices = windows_notices(PLATFORM / 'launcher/src-tauri/Cargo.toml')
    check_paths(notices, 'ThirdPartyNotices.txt')
    with ZipFile(tmp, 'w', ZIP_DEFLATED, compresslevel=7) as z:
        for name, path in files.items():
            require(path.is_file() and not path.is_symlink(), f'Missing {name}')
            data = path.read_bytes()
            check_paths(data, name)
            z.writestr(name, data)
        z.writestr('licenses/ThirdPartyNotices.txt', notices)
        z.writestr('examples/Leaf-Storm.zip', sample.getvalue())
    with ZipFile(tmp) as z:
        require(z.testzip() is None and len(z.namelist()) == len(files)+2, 'Damaged Windows ZIP')
    tmp.replace(dest)
    return dest


def android(args, launcher):
    # Validate each completed binary before copying it to the release directory.
    tools = args.android_tools
    def run(program, *options):
        return subprocess.check_output([str(tools / program), *options, str(args.apk)],
                                       encoding='utf-8', errors='replace')

    cert = run('apksigner.bat', 'verify', '--print-certs')
    require('Android Debug' not in cert, 'Debug certificate in APK')
    run('zipalign.exe', '-c', '-P', '16', '4')
    info = run('aapt.exe', 'dump', 'badging')
    require("package: name='com.sonicrush.port'" in info and 'application-debuggable' not in info,
            'Wrong application ID or debuggable APK')
    gradle = (PLATFORM / 'android/app/build.gradle').read_text(encoding='utf-8')
    version = re.search(r"(?m)^\s*versionName\s+'([^']+)'", gradle)[1]
    code = re.search(r"(?m)^\s*versionCode\s+(\d+)", gradle)[1]
    require(f"versionName='{version}'" in info and f"versionCode='{code}'" in info,
            'APK version does not match build.gradle')
    require("sdkVersion:'21'" in info, 'Unexpected Android minimum API')
    allowed_assets = {'assets/gamecontrollerdb.txt', 'assets/licenses/SDL_GameControllerDB.txt',
                      'assets/licenses/SDL2.txt', 'assets/licenses/Android.txt', *launcher}
    allowed_assets.update('assets/vs/' + name for name in ROUTE_FILES)
    # AndroidX ProfileInstaller supplies the compiled baseline profile.
    allowed_assets.update(('assets/dexopt/baseline.prof', 'assets/dexopt/baseline.profm'))
    libs = {f'lib/{abi}/lib{name}.so' for abi in ('arm64-v8a', 'armeabi-v7a')
            for name in ('SDL2', 'sonicrush', 'srdc_importer_jni')}
    with ZipFile(args.apk) as z:
        for file in z.infolist():
            name = file.filename
            require('\\' not in name and ':' not in name and not S_ISLNK(file.external_attr >> 16)
                    and not {'', '.', '..'}.intersection(name.split('/')), f'Unsafe APK path: {name}')
        require(not z.testzip() and len(z.namelist()) == len(set(z.namelist())), 'Corrupt APK')
        for stem in ('cool', 'cursor', 'hot', 'mark', 'paper', 'ring', 'speed', 'star', 'title'):
            name = 'assets/intro/' + stem + '.png'
            allowed_assets.add(name)
            require(z.read(name) == (WEB.parent / 'intro' / (stem + '.png')).read_bytes(),
                    f'Unexpected first-launch image: {name}')
        if 'assets/intro/banner.png' in z.namelist():
            allowed_assets.add('assets/intro/banner.png')
            require(b'\x00\x00\x00\x20' * 2 == z.read('assets/intro/banner.png')[16:24],
                    'Expected the 32x32 DS banner icon')
        require({n for n in z.namelist() if n.startswith('assets/')} == allowed_assets,
                'Unexpected APK asset list')
        for name, expected in launcher.items():
            require(z.read(name) == expected, f'Unexpected APK launcher asset: {name}')
        require({n for n in z.namelist() if n.startswith('lib/')} == libs, 'Unexpected ABI or library')
        for n in z.namelist():
            require(not re.search(r'\.(nds|srl|pak|dcm|sav|mp4|mov|wav|zip|jks|keystore|log)$', n, re.I),
                    f'Unexpected file in APK: {n}')
            check_paths(z.read(n), n)
        require(b'APK Sig Block 42' in args.apk.read_bytes(), 'Use an APK signed with v2 or later')
    dest = args.output / APK
    if args.apk.resolve() != dest.resolve():
        shutil.copyfile(args.apk, dest)
    return dest


def main():
    p = ArgumentParser(description=__doc__)
    p.add_argument('--pc', type=Path, default=ROOT / 'build/pc')
    p.add_argument('--launcher', type=Path, default=ROOT / 'build/pc/sonicrush-launcher.exe')
    p.add_argument('--licenses', type=Path, default=Path('C:/msys64/ucrt64/share/licenses'))
    p.add_argument('--apk', type=Path, required=True, help='Already signed release APK')
    p.add_argument('--launcher-art', action='store_true',
                   help='Require the complete reference launcher_art export in both builds')
    p.add_argument('--android-tools', type=Path,
                   default=Path(os.environ.get('ANDROID_HOME', '')) / 'build-tools/35.0.0')
    p.add_argument('--output', type=Path, default=ROOT / 'build/release')
    args = p.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    require(not any(x.name not in (WIN, APK, 'SHA256SUMS.txt') for x in args.output.iterdir()),
            'Choose a dedicated release directory, separate from development artifacts.')
    launcher = launcher_assets(args)
    releases = [android(args, launcher), windows(args)]
    sums = ''.join(f'{sha256(file.read_bytes()).hexdigest()}  {file.name}\n' for file in releases)
    (args.output / 'SHA256SUMS.txt').write_bytes(sums.encode('ascii'))
    print(sums, end='')


if __name__ == '__main__':
    main()

