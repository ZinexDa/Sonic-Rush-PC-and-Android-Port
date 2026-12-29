"""Collect Windows launcher notices from the same locked crates used to build it."""
import json
from pathlib import Path
import re
import subprocess


def _runtime_crates(manifest):
    target = 'x86_64-pc-windows-msvc'
    options = ['--locked', '--offline', '--manifest-path', str(manifest)]
    metadata = json.loads(subprocess.check_output([
        'cargo', 'metadata', *options, '--format-version=1', '--filter-platform', target]))
    # Metadata also resolves features for host tools. Cargo tree can exclude
    # build dependencies and procedural macros before unifying features.
    tree = subprocess.check_output([
        'cargo', 'tree', *options, '--target', target, '--edges', 'normal,no-proc-macro',
        '--prefix', 'none', '--format', '{p}'], encoding='utf-8')
    packages = {(p['name'], 'v' + p['version']): p for p in metadata['packages']}
    keys = {tuple(line.split()[:2]) for line in tree.splitlines()}
    return [packages[key] for key in sorted(keys)
            if packages[key]['id'] != metadata['resolve']['root']]


def _documents(package, roots):
    name = package['name']
    root = Path(package['manifest_path']).parent
    # A few crates omit their workspace's license from their published archive.
    if name == 'alloc-stdlib':
        root = roots['alloc-no-stdlib']  # same Dropbox workspace, BSD-3-Clause
    if name in ('webview2-com', 'webview2-com-sys'):
        # https://github.com/wravery/webview2-rs/blob/edc2caf886175ccaebe86078c9cfe1ae2a187328/LICENSE
        # Use the standard MIT text from the cache with the upstream attribution.
        mit = (roots['tauri'] / 'LICENSE-MIT').read_text('utf-8')
        body = mit[mit.index('Permission is hereby granted'):]
        yield 'MIT License\n\nCopyright (c) 2021 Bill Avery\n\n' + body
        if name == 'webview2-com-sys':
            yield ('Microsoft WebView2 Loader\n'
                   'Copyright Microsoft Corporation. All rights reserved.\n'
                   'https://www.nuget.org/packages/Microsoft.Web.WebView2/1.0.3800.47/License')
        return
    files = [p for p in root.iterdir() if p.is_file() and
             re.match(r'licen[cs]e|copyright|notice|copying|unlicense|third.?party', p.name, re.I)]
    if package['license_file']:
        files.append(root / package['license_file'])
    if name == 'regex-syntax':
        files.append(root / 'src/unicode_tables/LICENSE-UNICODE')
    if not files:
        raise SystemExit(f'No bundled notices for {name}. Review this dependency before packaging.')
    for path in sorted(set(files)):
        yield path.read_text('utf-8-sig')


def windows_notices(manifest):
    """Return one UTF-8 ZIP entry with shared license texts indexed once."""
    crates = _runtime_crates(manifest)
    roots = {p['name']: Path(p['manifest_path']).parent for p in crates}
    lines = ['Sonic Rush PC and Android Port', 'Windows launcher third-party notices', '',
             'Numbers in brackets refer to the license texts and notices below.',
             'Each source link identifies the exact crate version used by Cargo.', '']
    texts = {}
    for package in crates:
        name, version = package['name'], package['version']
        refs = [texts.setdefault(doc.strip(), len(texts) + 1) for doc in _documents(package, roots)]
        numbers = ' '.join(f'[{ref}]' for ref in refs)
        lines.append(f"{name} {version}    {package['license'] or 'See license file'}    {numbers}")
        lines.append(f'  https://crates.io/crates/{name}/{version}')
    for text, number in texts.items():
        lines.extend(['', f'[{number}] ' + '-' * 65, text])
    return ('\n'.join(lines) + '\n').encode('utf-8')
