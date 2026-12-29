// node prepare-art.mjs <imported-disc> <launcher-art-dir> (Node 22.2+, no npm dependencies)
// Uses only the local user's converted menu assets. See platform/importer/conv_menus.c,
// conv_sprites.c and mkpak.c for the corresponding writers.
import { closeSync, mkdirSync, openSync, readFileSync, readSync, writeFileSync } from 'node:fs'
import { join } from 'node:path'
import { crc32, deflateSync } from 'node:zlib'
import { convertFont } from './rfnt.mjs'

const [disc, dest] = process.argv.slice(2)
if (!disc || !dest) throw Error('Usage: node prepare-art.mjs <imported-disc> <launcher-art-dir>')
const output = new Map()
const uint = n => {
  const b = Buffer.alloc(4)
  b.writeUInt32BE(n)
  return b
}
function chunk(type, bytes) {
  const body = Buffer.concat([Buffer.from(type), bytes])
  return Buffer.concat([uint(bytes.length), body, uint(crc32(body))])
}
function png(name, width, height, pixel) {
  const rows = Buffer.alloc((1 + 4 * width) * height)
  let offset = 0
  for (let y = 0; y < height; y++) {
    offset++ // PNG filter type 0
    for (let x = 0; x < width; x++) {
      rows.writeUInt32BE(pixel(x, y) >>> 0, offset)
      offset += 4
    }
  }
  const header = Buffer.concat([uint(width), uint(height), Buffer.from([8, 6, 0, 0, 0])])
  output.set(name + '.png', Buffer.concat([
    Buffer.from('89504e470d0a1a0a', 'hex'), chunk('IHDR', header),
    chunk('IDAT', deflateSync(rows, { level: 9 })), chunk('IEND', Buffer.alloc(0))
  ]))
}
const color = channel => Math.round((channel & 31) * 255 / 31)
const rgba = (r, g, b) => color(r) << 24 | color(g) << 16 | color(b) << 8 | 255

// MNBG: 16-byte header, 256 BGR555 colours and one palette index per pixel.
for (const name of ['mnu_titl_bg01_a', 'mnu_titl_bg01_b', 'mnu_titl_bg03_a',
                    'title_logo_base', 'title_logo_eng']) {
  const bg = readFileSync(join(disc, 'menus/bg', name + '.mnbg'))
  if (bg.toString('ascii', 0, 4) !== 'MNBG' || bg.readUInt16LE(4) !== 256 ||
      bg.readUInt16LE(6) !== 192 || bg.length !== 528 + 256 * 192)
    throw Error('Invalid menu background ' + name)
  png(name, 256, 192, (x, y) => {
    const index = bg[528 + y * 256 + x]
    const c = bg.readUInt16LE(16 + 2 * index)
    return index ? rgba(c, c >> 5, c >> 10) : 0
  })
}

// Read the SPAK index and just the two menu sprite sets, never the whole disc.
function menuReader(fd) {
  function read(offset, size) {
    if (size > 4 * 1024 * 1024) throw Error('Invalid menu data size')
    const bytes = Buffer.alloc(size)
    if (readSync(fd, bytes, 0, size, offset) !== size) throw Error('Incomplete data.pak')
    return bytes
  }
  const header = read(0, 16)
  if (header.toString('ascii', 0, 4) !== 'SPAK' || header.readUInt32LE(4) !== 1)
    throw Error('Expected SPAK v1 data.pak')
  const count = header.readUInt32LE(8)
  const index = read(16 + 64 * header.readUInt32LE(12), 12 * count)
  return path => {
    let hash = 0x811c9dc5
    for (const byte of Buffer.from(path)) hash = Math.imul(hash ^ byte, 0x01000193) >>> 0
    let low = 0, high = count
    while (low < high) {
      const mid = (low + high) >> 1
      const value = index.readUInt32LE(12 * mid)
      if (value === hash) return read(index.readUInt32LE(12 * mid + 4), index.readUInt32LE(12 * mid + 8))
      if (value < hash) low = mid + 1
      else high = mid
    }
    throw Error('Missing menu resource ' + path)
  }
}

// A rectangular PVR atlas consists of square blocks in Morton order.
function texel(x, y, w, h) {
  const side = Math.min(w, h)
  let index = Math.floor((w > h ? x : y) / side) * side * side
  for (let b = 0; 1 << b < side; b++)
    index |= (x >> b & 1) << (2 * b + 1) | (y >> b & 1) << (2 * b)
  return index
}
function sprites(read, set) {
  const file = name => read('sprites/act__' + set + '/' + name)
  const frames = file('frames.bin'), palettes = file('palettes.bin')
  if (frames.toString('ascii', 0, 4) !== 'DSPR' || palettes.toString('ascii', 0, 4) !== 'DCPL')
    throw Error('Invalid menu sprites ' + set)
  const pages = frames.readUInt16LE(6)
  const paletteBase = 16 + ((pages + 3) & ~3)
  const paletteIds = paletteBase + 34 * palettes.readUInt16LE(12)
  const atlases = new Map()
  return (name, image, w, h, plate = false) => {
    const rect = 16 + 4 * pages + 16 * image
    const page = frames[rect]
    const pw = frames.readUInt16LE(16 + page * 4), ph = frames.readUInt16LE(18 + page * 4)
    const x0 = frames.readUInt16LE(rect + 2), y0 = frames.readUInt16LE(rect + 4)
    const bank = palettes.readUInt16LE(paletteIds + 2 * image)
    if (frames.readUInt16LE(rect + 6) !== w || frames.readUInt16LE(rect + 8) !== h ||
        page >= pages || palettes[16 + page] !== 1 || bank >= palettes.readUInt16LE(12) ||
        x0 + w > pw || y0 + h > ph) throw Error('Unexpected menu sprite format ' + name)
    if (!atlases.has(page)) atlases.set(page, file('atlas' + page + '.pt4'))
    const atlas = atlases.get(page)
    if (atlas.length !== pw * ph / 2) throw Error('Invalid menu atlas ' + name)
    png(name, w, h, (x, y) => {
      // Sample the original left cap, repeat the first plain 8px tile for
      // launcher captions, then sample the original right cap.
      if (plate && x >= 8 && x < w - 8) x = 8 + x % 8
      const m = texel(x0 + x, y0 + y, pw, ph)
      const index = atlas[m >> 1] >> ((m & 1) * 4) & 15
      const c = palettes.readUInt16LE(paletteBase + 32 * bank + 2 * index)
      return index ? rgba(c >> 10, c >> 5, c) : 0
    })
  }
}
const fd = openSync(join(disc, 'data.pak'), 'r')
try {
  const read = menuReader(fd)
  const controls = sprites(read, 'mnu_titl')
  controls('back', 0, 32, 32)
  controls('focus', 3, 140, 36)
  const title = sprites(read, 'mnu_titl_eng')
  title('menu', 0, 144, 24)
  title('plaque', 0, 144, 24, true)
  title('button', 7, 128, 24, true)
  title('button_active', 8, 128, 24, true)
} finally {
  closeSync(fd)
}
output.set('font8.ttf', convertFont(readFileSync(join(disc, 'menus/font8.bin'))))
mkdirSync(dest, { recursive: true })
for (const [name, bytes] of output) writeFileSync(join(dest, name), bytes)
console.log('Prepared ' + output.size + ' launcher assets in ' + dest)
