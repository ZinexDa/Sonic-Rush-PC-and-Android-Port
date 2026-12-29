// Convert menus/font8.bin into a fixed-pitch TrueType font for WebView and Android.
// The glyph shapes and Unicode ranges both come from the imported RFNT data.
const cat = buffers => Buffer.concat(buffers)
const zeros = n => Buffer.alloc(n)
const pad = b => cat([b, zeros((-b.length) & 3)])
function words(...values) {
  const b = zeros(2 * values.length)
  values.forEach((v, i) => b.writeUInt16BE(v & 0xffff, 2 * i))
  return b
}
const uint = n => words(n >>> 16, n)
const version = uint(0x10000)
const unit = 128, em = 8 * unit, ascent = 7 * unit

// Each horizontal run becomes a clockwise rectangle. Every point is on the
// outline. Coordinates are relative to the previous point, including across runs.
function outline(tile) {
  const xs = [], ys = [], ends = []
  let xMin = em, yMin = em, xMax = 0, yMax = -unit
  for (let row = 0; row < 8; row++) {
    for (let x = 0; x < 8; x++) {
      if (!tile[row * 8 + x]) continue
      const left = x * unit, top = ascent - row * unit
      while (x < 8 && tile[row * 8 + x]) x++
      const right = x * unit, bottom = top - unit
      xs.push(left, left, right, right)
      ys.push(bottom, top, top, bottom)
      ends.push(xs.length - 1)
      xMin = Math.min(xMin, left)
      yMin = Math.min(yMin, bottom)
      xMax = Math.max(xMax, right)
      yMax = Math.max(yMax, top)
    }
  }
  if (!ends.length) return { bearing: 0, contours: 0, data: zeros(0) }
  const deltas = a => words(...a.map((v, i) => v - (i ? a[i - 1] : 0)))
  return {
    bearing: xMin,
    contours: ends.length,
    data: pad(cat([words(ends.length, xMin, yMin, xMax, yMax, ...ends, 0),
      Buffer.alloc(xs.length, 1), deltas(xs), deltas(ys)]))
  }
}

// Binary-search fields used in both the cmap format 4 and SFNT headers.
function search(count, stride) {
  const power = Math.floor(Math.log2(count))
  const size = stride * 2 ** power
  return words(size, power, stride * count - size)
}
function cmap(ranges) {
  const segments = [...ranges, { start: 0xffff, end: 0xffff, glyph: 0 }]
  const n = segments.length
  return cat([
    words(0, 1, 3, 1), uint(12), // Unicode BMP
    words(4, 16 + 8 * n, 0, 2 * n), search(n, 2),
    words(...segments.map(s => s.end), 0),
    words(...segments.map(s => s.start)),
    words(...segments.map(s => s.glyph - s.start)), zeros(2 * n)
  ])
}
function names() {
  const records = [[1, 'Rush RFNT'], [2, 'Regular'], [3, 'RushRFNT-Regular-1'],
    [4, 'Rush RFNT Regular'], [5, 'Version 1.0'], [6, 'RushRFNT-Regular']]
  const strings = []
  let offset = 0
  const header = records.map(([id, text]) => {
    const data = Buffer.from(text, 'utf16le').swap16()
    strings.push(data)
    const record = words(3, 1, 0x409, id, data.length, offset)
    offset += data.length
    return record
  })
  return cat([words(0, records.length, 6 + 12 * records.length), ...header, ...strings])
}
function checksum(b) {
  let sum = 0
  for (let i = 0; i < b.length; i += 4) sum = (sum + b.readUInt32BE(i)) >>> 0
  return sum
}
function sfnt(tables) {
  const tags = Object.keys(tables).sort()
  const dir = [version, words(tags.length), search(tags.length, 16)]
  const bodies = []
  let offset = 12 + 16 * tags.length, head
  for (const tag of tags) {
    const bytes = pad(tables[tag])
    if (tag === 'head') head = offset
    dir.push(Buffer.from(tag), uint(checksum(bytes)), uint(offset), uint(tables[tag].length))
    bodies.push(bytes)
    offset += bytes.length
  }
  const result = cat([...dir, ...bodies])
  result.writeUInt32BE((0xb1b0afba - checksum(result)) >>> 0, head + 8)
  return result
}

export function convertFont(font) {
  const n = font.readUInt16LE(6), count = font.readUInt16LE(8)
  const tiles = 12 + 10 * n
  if (font.toString('ascii', 0, 4) !== 'RFNT' || font.readUInt16LE(4) !== 1 ||
      !n || n > 1024 || count > 4096 || font.length !== tiles + 64 * count)
    throw Error('Expected RFNT v1 menu font')
  const ranges = []
  for (let i = 0; i < n; i++) {
    const start = font.readUInt16LE(12 + 2 * i)
    const glyph = 1 + font.readUInt32LE(12 + 2 * n + 4 * i) // reserve glyph 0
    const length = font.readUInt32LE(12 + 6 * n + 4 * i)
    const end = start + length - 1
    if (!length || glyph + length - 1 > count || end >= 0xffff || (i && start <= ranges[i - 1].end))
      throw Error('Invalid RFNT glyph range')
    ranges.push({ start, end, glyph })
  }
  const glyphs = [outline(zeros(64))]
  for (let i = tiles; i < font.length; i += 64) glyphs.push(outline(font.subarray(i, i + 64)))
  const max = Math.max(...glyphs.map(g => g.contours))
  const locations = [uint(0)]
  let offset = 0
  for (const g of glyphs) locations.push(uint(offset += g.data.length))
  const date = cat([uint(0), uint(2082844800)]) // fixed epoch for reproducible builds
  return sfnt({
    head: cat([version, version, uint(0), uint(0x5f0f3cf5), words(3, em), date, date,
      words(0, -unit, em, ascent, 0, 8, 2, 1, 0)]),
    hhea: cat([version, words(ascent, -unit, 0, em, 0, 0, em, 1, 0, 0), zeros(10), words(glyphs.length)]),
    hmtx: cat(glyphs.map(g => words(em, g.bearing))),
    maxp: cat([version, words(glyphs.length, max * 4, max, 0, 0, 1), zeros(16)]),
    loca: cat(locations),
    glyf: cat(glyphs.map(g => g.data)),
    cmap: cmap(ranges),
    name: names(),
    post: cat([uint(0x30000), uint(0), words(-64, 64), uint(1), zeros(16)]),
    'OS/2': cat([
      words(4, em, 400, 5, 0, 640, 640, 0, 128, 640, 640, 0, 384, unit, 384, 0),
      zeros(10), uint(7), uint(0x00060000), zeros(8), Buffer.from('NONE'),
      words(0xc0, ranges[0].start, ranges.at(-1).end, ascent, -unit, 0, ascent, unit),
      uint(1), uint(0), words(5 * unit, ascent, 0, 32, 1)
    ])
  })
}
