"""Read only the Nintendo DS banner from a verified local ROM. No image packages required."""
import hashlib
from pathlib import Path
import struct
import sys
import zlib

ROOT = Path(__file__).resolve().parents[3]
SHA1 = '52e5024efcf7617a820fa23789b37e5168c3c4fc'


def pixels(path):
    with path.open('rb') as f:
        digest = hashlib.sha1()
        for block in iter(lambda: f.read(1024 * 1024), b''):
            digest.update(block)
        if digest.hexdigest() != SHA1:
            raise ValueError('Expected Sonic Rush ASCP revision 0')
        f.seek(0x68)
        offset, = struct.unpack('<I', f.read(4))
        f.seek(offset + 0x20)
        tiles = f.read(512)
        colors = struct.unpack('<16H', f.read(32))

    def pixel(x, y):
        pos = ((y // 8) * 4 + x // 8) * 64 + (y % 8) * 8 + x % 8
        index = (tiles[pos // 2] >> (4 * (pos % 2))) & 15
        rgb = [(((colors[index] >> shift) & 31) * 255 + 15) // 31 for shift in (0, 5, 10)]
        return bytes(rgb + [255 if index else 0])

    return [[pixel(x, y) for x in range(32)] for y in range(32)]


def chunk(tag, data):
    return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))


def png(icon, side, size):
    def sample(x, y):
        if not (0 <= x < size and 0 <= y < size):
            return bytes(4)
        return icon[(2 * y + 1) * 16 // size][(2 * x + 1) * 16 // size]
    pad = (side - size) // 2
    data = b''.join(b'\0' + b''.join(sample(x-pad, y-pad) for x in range(side)) for y in range(side))
    hdr = struct.pack('>IIBBBBB', side, side, 8, 6, 0, 0, 0)
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', hdr) + chunk(b'IDAT', zlib.compress(data, 9)) + chunk(b'IEND', b'')


def generate(rom):
    icon = pixels(rom)
    (ROOT/'platform/launcher/web/intro/banner.png').write_bytes(png(icon, 32, 32))
    sizes = (32, 16, 24, 48, 64, 96, 128, 256)
    images = bytearray()
    entries = bytearray(struct.pack('<HHH', 0, 1, len(sizes)))
    for n in sizes:
        data = png(icon, n, n)
        entries += struct.pack('<4BHHII', n % 256, n % 256, 0, 0, 1, 32, len(data),
                               6 + len(sizes) * 16 + len(images))
        images += data
    (ROOT/'platform/launcher/src-tauri/icons/launcher.ico').write_bytes(entries + images)
    res = ROOT/'platform/android/app/src/main/res'
    for sub in ('mipmap-xxxhdpi', 'drawable-nodpi', 'mipmap-anydpi-v26'):
        (res/sub).mkdir(exist_ok=True)
    (res/'mipmap-xxxhdpi/ic_rush.png').write_bytes(png(icon, 192, 192))
    # The banner is full bleed. Keep the eye in the central safe area.
    (res/'drawable-nodpi/rush_foreground.png').write_bytes(png(icon, 432, 384))
    (res/'mipmap-anydpi-v26/ic_rush.xml').write_text(
        '<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">\n'
        '    <background android:drawable="@android:color/holo_blue_dark"/>\n'
        '    <foreground android:drawable="@drawable/rush_foreground"/>\n'
        '</adaptive-icon>\n', encoding='utf-8')
    print('Prepared DS banner icons for Windows and Android.')


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit('Usage: python prepare-icon.py <ASCP.nds>')
    generate(Path(sys.argv[1]))
