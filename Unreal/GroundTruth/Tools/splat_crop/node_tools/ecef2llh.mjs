// WGS84 ECEF -> geodetic (Bowring iteration) and the ENU axes at that point.
const a = 6378137.0, f = 1 / 298.257223563, b = a * (1 - f), e2 = f * (2 - f), ep2 = (a * a - b * b) / (b * b);
function toLlh([x, y, z]) {
  const p = Math.hypot(x, y); const lon = Math.atan2(y, x);
  let th = Math.atan2(z * a, p * b);
  let lat = Math.atan2(z + ep2 * b * Math.sin(th) ** 3, p - e2 * a * Math.cos(th) ** 3);
  for (let i = 0; i < 6; i++) { const N = a / Math.sqrt(1 - e2 * Math.sin(lat) ** 2); const h = p / Math.cos(lat) - N; lat = Math.atan2(z, p * (1 - e2 * N / (N + h))); }
  const N = a / Math.sqrt(1 - e2 * Math.sin(lat) ** 2); const h = p / Math.cos(lat) - N;
  return { lon: lon * 180 / Math.PI, lat: lat * 180 / Math.PI, h };
}
const pts = {
  LOD0: [3488134.0603351234, 3396901.4286555196, 4108870.737527971],
  LOD1: [3488132.831512413, 3396902.9162468025, 4108870.871348033],
  LOD2: [3488132.8315106956, 3396902.91624852, 4108870.871348071],
};
for (const [k, v] of Object.entries(pts)) { const r = toLlh(v); console.log(k, r.lon.toFixed(9), r.lat.toFixed(9), r.h.toFixed(3)); }
