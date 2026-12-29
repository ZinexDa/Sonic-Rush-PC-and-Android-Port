// Author the pre-import interface on a DS-sized pixel grid. No ROM or npm packages.
// Run with Node 22.2+ if you change the art. The checked-in PNGs are the defaults.
import { mkdirSync, writeFileSync } from 'node:fs'
import { deflateSync, crc32 } from 'node:zlib'
const dir = new URL('../web/intro/', import.meta.url)
mkdirSync(dir, {recursive:true})
function u32(n) { const b = Buffer.alloc(4); b.writeUInt32BE(n); return b }
function chunk(tag, data) {
  const b = Buffer.concat([Buffer.from(tag), data])
  return Buffer.concat([u32(data.length), b, u32(crc32(b))])
}
function draw(name, w, h, sample) {
  const data = Buffer.alloc(h * (1 + 4*w))
  for (let y=0; y<h; ++y) for (let x=0; x<w; ++x) {
    const c = sample(x,y)
    if (c != null) data.writeUInt32BE(c*256 + 255, y*(1+4*w)+1+4*x)
  }
  const header = Buffer.concat([u32(w),u32(h),Buffer.from([8,6,0,0,0])])
  writeFileSync(new URL(name+'.png',dir), Buffer.concat([Buffer.from('89504e470d0a1a0a','hex'),
    chunk('IHDR',header),chunk('IDAT',deflateSync(data,{level:9})),chunk('IEND',Buffer.alloc(0))]))
}
const navy=0x03184a, white=0xffffff
function bevel(x,y,w,h,r) {
  const a=Math.min(x,w-1-x), b=Math.min(y,h-1-y)
  return Math.min(a,b,Math.floor((a+b-r)*0.75))
}
for (const active of [false,true]) draw(active?'hot':'cool',128,24,(x,y)=>{
  const d=bevel(x,y,128,24,3)
  if (d<0) return null
  if (!d) return active?navy:0x105087
  if (d===1) return y<10?0xacfaff:active?0x003397:0x087ca2
  if(y>19) return active?0x0047b5:0x009bc6
  if(x===2 || y===2) return 0x7cffff
  const dot=y>12 && !(x%2 || y%2)
  if(active) return y<6?0x079dff:dot?0x138aff:0x006cf1
  return y<6?0x58edfc:dot?0x53e6ef:0x16c7df
})
draw('cursor',140,36,(x,y)=>{
  const d=bevel(x,y,140,36,5)
  if(d<0 || (Math.min(y,35-y)<2 && x>14 && x<125) || d>6) return null
  return d===0?0xb95003:d===1?0xff9400:d===2?0xfffa9a:d<5?0xffdc00:0xffa604
})
draw('title',144,24,(x,y)=>{
  const d=bevel(x,y,144,24,3)
  return d<0?null:d===1?white:0x020212
})
draw('paper',224,160,(x,y)=>{
  const d=Math.hypot(x-220,y-165)
  const ring=d<91 || d>97 && d<102
  if(y%3===0) return ring?0xffd4f6:0xe3edf5
  return ring?0xffebff:white
})
// Slanted lines and a screen-tone gradient sit behind the emblem.
draw('speed',224,160,(x,y)=>{
  const a=(x+Math.floor(y*.62))%97
  const b=(y*47+31)%131
  if ((b<5 && x<148-12*b) || (b>127 && x>82+(b-128)*27)) return 0x83f8ff
  if (x===0 || (x%4===0 && y%4===0 && (a<24 || y>123))) return 0x35c5ff
  if (a<7 || a>67 && a<70) return 0x00dffa
  if (a>43 && a<62) return y%3===0?0x0379eb:0x008ff7
  return y%3===0?0x0054ca:0x0068e1
})
draw('ring',120,120,(x,y)=>{
  const a=x-59.5,b=y-59.5,r=Math.hypot(a,b)
  if(r>59) return null
  if(r>57) return white
  if(r>54) return navy
  if(r>53 || r<47 && r>=45) return 0xff8500
  if(r<45) return navy
  if((a+b+80)%63<8 || r>51 && b<-18 || r<49 && b>22) return 0xfffdaf
  return r<49?0xffad00:0xffda00
})
draw('star',32,32,(x,y)=>{
  const a=x-15.5,b=y-15.5,r=Math.hypot(a,b)
  if (r<11+4*Math.cos(5*(Math.atan2(b,a)+Math.PI/2))) return y<14?white:0xffdd00
  return 0x0654d5
})
// Original seven-row display capitals. The two lines share a white keyline.
const glyphs={
 S:[31,16,16,31,1,1,31], O:[14,17,17,17,17,17,14], N:[17,25,25,21,19,19,17],
 I:[31,4,4,4,4,4,31], C:[15,16,16,16,16,16,15], R:[30,17,17,30,20,18,17],
 U:[17,17,17,17,17,17,14], H:[17,17,17,31,17,17,17]
}
const pixels=new Map()
function word(text,left,top,colors) {
  for(let y=0;y<21;y++) for(let x=0;x<text.length*24;x++) {
    const col=Math.floor(x%24/4)
    const bits=glyphs[text[Math.floor(x/24)]][Math.floor(y/3)]
    if(col>=5 || !(bits & (16>>col))) continue
    pixels.set((top+y)*192+left+x+Math.floor((20-y)*.38), colors[Math.floor(y/3)])
  }
}
word('SONIC',15,6,[0xfffeaf,0xffdf1a,0xffd400,0xffc400,0xff9e00,0xffbc00,0xffeb00])
word('RUSH',72,34,[0xffb844,0xff6823,0xff4921,0xff2b00,0xe71900,0xff3c00,0xff7e00])
for (let y=0;y<23;y++) for(let x=0;x<37;x++) {
  if (y%9>4) continue
  const k=x+Math.floor((22-y)*.38)
  pixels.set((y+6)*192+142+k,0x67eaff)
  pixels.set((y+34)*192+26+k,0xff70db)
}
draw('mark',192,64,(x,y)=>{
  const offset=192*y+x
  if (pixels.has(offset)) return pixels.get(offset)
  for(let d=1;d<=6;d++) for(let j=-d;j<=d;j++) for(let i=-d;i<=d;i++) {
    if(i*i+j*j>d*d+1 || !pixels.has(offset+192*j+i)) continue
    if(d<=3) return d===1 && j>0?0x1749a2:navy
    if(d<=5) return white
    return 0x003289
  }
  return null
})
