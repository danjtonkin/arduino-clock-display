// Convert a raw big-endian RGB565 frame into a PNG, masked to the round display.
// Usage: node rgb565topng.js <in.bin> <width> <height> <out.png>
const fs = require('fs');
const zlib = require('zlib');

const [inFile, w, h, outFile] = [process.argv[2], +process.argv[3], +process.argv[4], process.argv[5]];
const src = fs.readFileSync(inFile);
if (src.length < w * h * 2) throw new Error(`expected ${w * h * 2} bytes, got ${src.length}`);

// Raw scanlines: filter byte 0 + RGBA per pixel
const raw = Buffer.alloc(h * (1 + w * 4));
const cx = (w - 1) / 2, cy = (h - 1) / 2, rad = w / 2;
for (let y = 0; y < h; y++) {
  const row = y * (1 + w * 4);
  for (let x = 0; x < w; x++) {
    const v = (src[(y * w + x) * 2] << 8) | src[(y * w + x) * 2 + 1];
    const r = (v >> 11) & 0x1f, g = (v >> 5) & 0x3f, b = v & 0x1f;
    const o = row + 1 + x * 4;
    raw[o] = (r << 3) | (r >> 2);
    raw[o + 1] = (g << 2) | (g >> 4);
    raw[o + 2] = (b << 3) | (b >> 2);
    // Transparent outside the circle, like the real round screen
    const d = Math.hypot(x - cx, y - cy);
    raw[o + 3] = d <= rad - 0.5 ? 255 : d >= rad + 0.5 ? 0 : Math.round((rad + 0.5 - d) * 255);
  }
}

const crcTable = Array.from({ length: 256 }, (_, n) => {
  let c = n;
  for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
  return c >>> 0;
});
const crc32 = (buf) => {
  let c = 0xffffffff;
  for (const byte of buf) c = crcTable[(c ^ byte) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
};
const chunk = (type, data) => {
  const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
  const td = Buffer.concat([Buffer.from(type), data]);
  const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32(td));
  return Buffer.concat([len, td, crc]);
};

const ihdr = Buffer.alloc(13);
ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4);
ihdr[8] = 8; ihdr[9] = 6; // 8-bit RGBA
fs.writeFileSync(outFile, Buffer.concat([
  Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
  chunk('IHDR', ihdr),
  chunk('IDAT', zlib.deflateSync(raw)),
  chunk('IEND', Buffer.alloc(0)),
]));
console.log(`wrote ${outFile}`);
