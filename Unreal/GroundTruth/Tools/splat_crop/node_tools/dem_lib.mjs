// Small helpers for the FOBHGT1 ground rasters and ENU geometry (no dependencies besides node).
import fs from 'node:fs';
import zlib from 'node:zlib';

const A = 6378137.0, F = 1 / 298.257223563, E2 = F * (2 - F);

export function readFobhgt(file) {
  const raw = fs.readFileSync(file);
  if (raw.toString('latin1', 0, 7) !== 'FOBHGT1') throw new Error('bad magic');
  const cols = raw.readUInt32LE(8), rows = raw.readUInt32LE(12);
  const west = raw.readDoubleLE(16), south = raw.readDoubleLE(24), east = raw.readDoubleLE(32), north = raw.readDoubleLE(40);
  const data = new Float32Array(cols * rows);
  for (let i = 0; i < cols * rows; i++) data[i] = raw.readFloatLE(48 + 4 * i);
  return { cols, rows, west, south, east, north, data };
}

// local tangent-plane metres about (lon0, lat0)
export function makeFrame(lon0, lat0) {
  const lat = lat0 * Math.PI / 180;
  const s = Math.sin(lat), N = A / Math.sqrt(1 - E2 * s * s), M = A * (1 - E2) / Math.pow(1 - E2 * s * s, 1.5);
  const mPerDegLon = N * Math.cos(lat) * Math.PI / 180, mPerDegLat = M * Math.PI / 180;
  return {
    toEnu: (lon, lat2) => [(lon - lon0) * mPerDegLon, (lat2 - lat0) * mPerDegLat],
    toLonLat: (e, n) => [lon0 + e / mPerDegLon, lat0 + n / mPerDegLat],
    mPerDegLon, mPerDegLat,
  };
}

// bilinear ground sample at ENU (e, n) about the frame origin; NaN outside
export function makeSampler(dem, frame) {
  const { cols, rows, west, south, east, north, data } = dem;
  return (e, n) => {
    const [lon, lat] = frame.toLonLat(e, n);
    if (lon < west || lon > east || lat < south || lat > north) return NaN;
    const x = (lon - west) / (east - west) * (cols - 1);
    const y = (north - lat) / (north - south) * (rows - 1);
    const x0 = Math.floor(x), y0 = Math.floor(y);
    const x1 = Math.min(x0 + 1, cols - 1), y1 = Math.min(y0 + 1, rows - 1);
    const tx = x - x0, ty = y - y0;
    const h00 = data[y0 * cols + x0], h10 = data[y0 * cols + x1], h01 = data[y1 * cols + x0], h11 = data[y1 * cols + x1];
    return (h00 * (1 - tx) + h10 * tx) * (1 - ty) + (h01 * (1 - tx) + h11 * tx) * ty;
  };
}

// ---- PNG writer (RGB, 8 bit) ----
const crcTable = (() => { const t = new Uint32Array(256); for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; t[n] = c >>> 0; } return t; })();
const crc32 = (buf) => { let c = 0xffffffff; for (let i = 0; i < buf.length; i++) c = crcTable[(c ^ buf[i]) & 0xff] ^ (c >>> 8); return (c ^ 0xffffffff) >>> 0; };
function chunk(type, data) {
  const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
  const td = Buffer.concat([Buffer.from(type, 'latin1'), data]);
  const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32(td));
  return Buffer.concat([len, td, crc]);
}
export function writePng(file, w, h, rgb) {
  const raw = Buffer.alloc((w * 3 + 1) * h);
  for (let y = 0; y < h; y++) { raw[y * (w * 3 + 1)] = 0; rgb.copy(raw, y * (w * 3 + 1) + 1, y * w * 3, (y + 1) * w * 3); }
  const ihdr = Buffer.alloc(13); ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4); ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
  fs.writeFileSync(file, Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', ihdr), chunk('IDAT', zlib.deflateSync(raw, { level: 6 })), chunk('IEND', Buffer.alloc(0))]));
}

// ---- tiny raster canvas ----
export class Canvas {
  constructor(w, h) { this.w = w; this.h = h; this.buf = Buffer.alloc(w * h * 3); }
  set(x, y, r, g, b, a = 1) {
    x = Math.round(x); y = Math.round(y);
    if (x < 0 || y < 0 || x >= this.w || y >= this.h) return;
    const i = (y * this.w + x) * 3;
    this.buf[i] = this.buf[i] * (1 - a) + r * a; this.buf[i + 1] = this.buf[i + 1] * (1 - a) + g * a; this.buf[i + 2] = this.buf[i + 2] * (1 - a) + b * a;
  }
  disc(cx, cy, rad, r, g, b, a = 1) { for (let y = -rad; y <= rad; y++) for (let x = -rad; x <= rad; x++) if (x * x + y * y <= rad * rad) this.set(cx + x, cy + y, r, g, b, a); }
  ring(cx, cy, rad, r, g, b, a = 1) { const n = Math.max(24, Math.round(rad * 8)); for (let k = 0; k < n; k++) { const t = 2 * Math.PI * k / n; this.set(cx + rad * Math.cos(t), cy + rad * Math.sin(t), r, g, b, a); } }
  line(x0, y0, x1, y1, r, g, b, a = 1) { const n = Math.ceil(Math.hypot(x1 - x0, y1 - y0)); for (let k = 0; k <= n; k++) { const t = n ? k / n : 0; this.set(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, r, g, b, a); } }
}
