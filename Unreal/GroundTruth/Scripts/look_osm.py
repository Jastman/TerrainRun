"""OSM Buildings look for the Manhattan canyon (TR-01): the authored facade material, its instances, the hero landmark actor and the mask texture.

  Used by world_build_map.py for --variant osm / osm_landmarks (apply()). Standalone, INSIDE the editor, to (re)build only the material
  and its instances without touching any map:

    UnrealEditor GroundTruth.uproject -ExecutePythonScript="<abs>/look_osm.py --rebuild-material --quit"

Material  /Game/GroundTruth/Maps/Materials/M_GT_OSMBuildings   (blend Masked, two-sided, default lit; 1 Custom HLSL node with AdditionalOutputs)
  OUT: BaseColor/AO (return), Roughness/Metallic/Specular/OpacityMask (OutSurface), Emissive through EyeAdaptationInverse (OutEmissive, the extended
  luminance range makes a plain emissive draw black in daylight; same fix as the markers).
  Facade logic (world space, no UVs on the OSM tiles): wall tangent u = dot(P.xy, normalize(cross(N, up))), height h = P.z - GroundZ.
  A module of WindowW (masonry) or 0.6 WindowW (curtain wall) by FloorH; storefront band below 4.6 m; spandrels, mullion framing, a
  coarse-cell building hash picks glass versus masonry (GlassBase + GlassHeightBias * height), a wall hash varies palette and lit windows;
  roofs (normal up) get tar/gravel with plant boxes; streak weathering; ground darkening (AOAmt over ~14 m); lit windows at Dusk.
  Landmark meshes add: parapet coping/shadow line and the crown zone from TEXCOORD_0.x (metres below the roof / 1000).
Instances MI_GT_OSM_Buildings (no clip), MI_GT_OSM_Buildings_Clipped (landmark footprints discarded through the mask texture), MI_GT_Landmark.
Every look value is a parameter: edit the instance, no rebuild.  Tile metadata / feature ids are NOT used (the OSM tiles carry none in schema).
"""
import json
import os
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

OSM_MATERIAL_NAME = "M_GT_OSMBuildings"

# (name, default) scalars, then vector (colour) parameters. Order is the Custom node input order.
# [Gemini GEM-OPS] Default Dusk=0.35 (golden-dusk Manhattan windows) and crisp GlassRough=0.10 (was 0.0 / 0.30).
SCALARS = [
    ("WindowW", 3.0), ("FloorH", 3.9), ("GlassBase", 0.35), ("GlassHeightBias", 0.5), ("WeatherAmt", 0.55), ("AOAmt", 0.55),
    ("GroundZ", 0.0), ("Dusk", 0.35), ("LitFraction", 0.45), ("EmissiveStrength", 1.6), ("Landmark", 0.0), ("ClipOn", 0.0),
    ("MaskHalfM", 750.0), ("GlassRough", 0.10), ("MasonryRough", 0.78), ("WindowFill", 1.0),
    # 2026-11-30 (Jake: "too repetitive"): lot width that splits a long wall into separate-looking buildings, and the close-range brick/stone courses
    ("LotW", 18.0), ("BrickDetail", 1.0),
    # 2026-12-01 (Jake: "nearly identical; need variety and the real NYC look"): per-building style map (Tools/osm_landmarks/gen_facade_style.py), on/off and half size
    ("StyleOn", 0.0), ("StyleHalfM", 2048.0),
    # 2026-12-11: 1 = classify roof/wall/antenna by the geometric normal (walls only get facades); 0 = the old smoothed-normal test (before-shots: -GTOldFacadeNormals)
    ("GeoNormal", 1.0),
]
VECTORS = [
    ("MasonryA", (0.46, 0.36, 0.28)), ("MasonryB", (0.55, 0.52, 0.47)), ("GlassTint", (0.06, 0.09, 0.12)),
    ("SpandrelCol", (0.22, 0.25, 0.27)), ("RoofCol", (0.17, 0.17, 0.16)), ("CopingCol", (0.55, 0.53, 0.50)),
    ("LitCol", (1.0, 0.72, 0.4)),
    # 2026-11-30: painted bridge steel (OSM colour #8eb4d2, toned down), cable, and granite for bridge towers and anchorages (no windows)
    ("SteelCol", (0.26, 0.37, 0.46)), ("CableCol", (0.07, 0.08, 0.09)), ("StoneCol", (0.47, 0.44, 0.38)),
]

# Facade logic. Ordinary OSM buildings (Landmark 0), 2026-11-30: a building type per coarse cell and lot (brick walk-up, pre-war limestone, glass
# curtain wall, ribbon windows, public-housing brick, modern concrete); the lot (wall plane x LotW bins along it) also picks the colour, bay, window
# size and floor height, so a block face reads as several buildings; brick/stone courses at close range. The mask texture (ClipOn) is RGB: R hides
# the OSM geometry (a hero mesh stands there), G turns a footprint into window-less stone (bridge towers). Landmark meshes keep the older look,
# except vertex colour B < 0.5, which marks a structure (bridge): R*255/40 picks steel (0), cable (1), stone (2), roadway (3).
SHARED = r"""
struct F {
  float h11(float2 p){ p = fmod(p, 977.0); return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
  float vn(float2 p){ float2 i = floor(p); float2 f = frac(p); f = f*f*(3.0-2.0*f);
    return lerp(lerp(h11(i), h11(i+float2(1,0)), f.x), lerp(h11(i+float2(0,1)), h11(i+float2(1,1)), f.x), f.y); }
  float3 pick6(float k, float3 a, float3 b, float3 c, float3 d, float3 e, float3 f){
    return k < 1.0 ? a : (k < 2.0 ? b : (k < 3.0 ? c : (k < 4.0 ? d : (k < 5.0 ? e : f)))); }
};
F fx;
// glb vertex colours are linear bytes, which Unreal stores as sRGB and decodes: re-encode to get the authored byte values back (2026-11-30)
float3 vce = lerp(1.055 * pow(saturate(VC.rgb), 1.0 / 2.4) - 0.055, saturate(VC.rgb) * 12.92, step(saturate(VC.rgb), 0.0031308));
float3 n = normalize(N);
bool lm = Landmark > 0.5;
float h = (P.z - GroundZ) / 100.0;
float dTop = lm ? UV.x * 1000.0 : 1.0e4;
float roofness = saturate((n.z - 0.55) * 4.0);
if (!lm && GeoNormal > 0.5) {
  // 2026-12-11 (Jake: facade textures landed on antennas, roofs and slanted faces): classify with the GEOMETRIC normal (screen derivatives of the world
  // position; the tile's smoothed vertex normal tilts across roof edges and round antennas), so only near-vertical faces (|gz| < 0.2) get windows and
  // courses. Roofs (gz > 0.7), slanted and downward faces and thin round features (normal turns faster than ~1 per 2.5 m) all get the plain roof material.
  float3 gn = cross(ddy(P), ddx(P));
  gn = dot(gn, gn) > 1e-12 ? normalize(gn) : n;
  gn = dot(gn, n) < 0.0 ? -gn : gn;
  float curv = (length(ddx(n)) + length(ddy(n))) / (length(ddx(P)) + length(ddy(P)) + 1e-3);
  float thin = smoothstep(0.004, 0.012, curv);
  float slant = smoothstep(0.2, 0.4, abs(gn.z));
  roofness = max(max(smoothstep(0.7, 0.9, gn.z), slant), thin);
}
float wall = 1.0 - roofness;
float2 tdir = normalize(float2(-n.y, n.x) + float2(1e-4, 0.0));
float u = dot(P.xy, tdir) / 100.0;
float plane = dot(P.xy, n.xy) / 100.0;
float2 cid = floor(P.xy / 3500.0);
float wh = fx.h11(float2(round(plane * 2.0), round(atan2(n.y, n.x) * 6.0)) + cid * 1.7);
float4 mk = float4(0.0, 0.0, 0.0, 0.0);
if (ClipOn > 0.5 && !lm) {
  float2 muv = float2((P.x / 100.0 + MaskHalfM) / (2.0 * MaskHalfM), (MaskHalfM + P.y / 100.0) / (2.0 * MaskHalfM));
  mk = MaskTex.SampleLevel(MaskTexSampler, muv, 0);
}
float keep = mk.r > 0.5 ? 0.0 : 1.0;
bool stoneStruct = (!lm) && mk.g > 0.5;
bool structMode = lm && VC.b < 0.5;

float3 albedo = float3(0.5, 0.5, 0.5); float rough = 0.8; float spec = 0.35; float ao = 1.0;
float winMask = 0.0; float2 cellId = float2(0.0, 0.0); float bld = 0.0; float glass = 0.0;
float2 rcell = floor(P.xy / 700.0);
float plant = step(0.78, fx.h11(rcell + 5.0));
float3 roofCol = RoofCol * (0.7 + 0.6 * fx.vn(P.xy / 170.0)) * lerp(1.0, 1.9, plant * step(0.5, fx.vn(P.xy / 520.0)));

if (structMode || stoneStruct) {
  // Bridge structures: painted steel with panel seams, dark cables, granite with block courses. Never windows.
  float kind = stoneStruct ? 2.0 : round(vce.r * 255.0 / 40.0);   // vertex colour R = 40 * kind
  float aaS = max(fwidth(u), fwidth(h)) + 1e-4;
  float3 base = kind < 0.5 ? SteelCol : (kind < 1.5 ? CableCol : (kind < 2.5 ? StoneCol : SteelCol * 0.45));
  float grime = fx.vn(float2(u * 0.35, h * 0.06));
  float3 c = base * (0.86 + 0.22 * fx.vn(P.xy / 900.0 + P.z / 700.0));
  if (kind < 0.5 || kind > 2.5) {
    float seamU = 1.0 - smoothstep(0.0, aaS * 1.5 + 0.02, abs(frac(u / 1.6) - 0.5) * 1.6 - 0.74);
    float seamV = 1.0 - smoothstep(0.0, aaS * 1.5 + 0.02, abs(frac(h / 2.4) - 0.5) * 2.4 - 1.16);
    c *= 1.0 - 0.22 * saturate(max(seamU, seamV)) * saturate(1.0 - aaS * 4.0);
    c *= 1.0 - 0.25 * grime * grime * saturate(1.0 - h / 60.0);
    rough = 0.52 + 0.12 * grime; spec = 0.45;
  } else if (kind < 1.5) {
    rough = 0.45; spec = 0.4;
  } else {
    float course = h / 0.9; float row = floor(course);
    float bu = u / 1.8 + 0.5 * fmod(row, 2.0);
    float joint = max(1.0 - smoothstep(0.0, aaS * 2.0 + 0.015, abs(frac(course) - 0.5) * 0.9 - 0.43),
                      1.0 - smoothstep(0.0, aaS * 2.0 + 0.015, abs(frac(bu) - 0.5) * 1.8 - 0.86));
    c *= (0.9 + 0.2 * fx.h11(float2(floor(bu), row))) * (1.0 - 0.18 * joint * saturate(1.0 - aaS * 3.0));
    c *= 1.0 - 0.3 * grime * grime;
    rough = 0.82; spec = 0.35;
  }
  albedo = c;
  ao = lerp(1.0 - AOAmt * 0.5, 1.0, smoothstep(0.0, 10.0, h));
} else if (lm) {
  // Hand-built landmark meshes: the original look (vertex colour R = building hash, G = glass share, TEXCOORD_0.x = depth below the roof).
  bld = vce.r;
  float gl = vce.g + GlassHeightBias * saturate(h / 180.0);
  glass = (frac(bld * 13.7 + 0.31) < gl) ? 1.0 : 0.0;
  if (wh > 0.86) glass = 1.0 - glass;
  float store = (h < 4.6) ? 1.0 : 0.0;
  float ww = (glass > 0.5 ? WindowW * 0.6 : WindowW);
  float fh = store > 0.5 ? 4.6 : FloorH;
  float2 g = float2(u / ww, store > 0.5 ? h / 4.6 : (h - 4.6) / fh);
  cellId = floor(g);
  float2 fr = frac(g);
  float aa = max(fwidth(g.x), fwidth(g.y));
  float fillU = store > 0.5 ? 0.82 : (glass > 0.5 ? 0.90 : 0.46);
  float fillV = store > 0.5 ? 0.72 : (glass > 0.5 ? 0.66 : 0.52);
  float vOff  = store > 0.5 ? 0.10 : (glass > 0.5 ? 0.18 : 0.26);
  float2 d2 = float2(abs(fr.x - 0.5) - fillU * 0.5, abs(fr.y - (vOff + fillV * 0.5)) - fillV * 0.5);
  float inside = 1.0 - smoothstep(-aa * 0.5, aa * 0.5 + 1e-4, max(d2.x, d2.y));
  inside = lerp(inside, fillU * fillV, saturate((aa - 0.12) / 0.4)) * WindowFill;
  winMask = inside * wall;
  if (h < 0.75) winMask = 0.0;
  float wallBig = fx.vn(P.xy / 3700.0 + P.z / 9000.0);
  float3 masonry = lerp(MasonryA, MasonryB, frac(bld * 3.7 + wh * 0.3)) * (0.82 + 0.36 * wallBig);
  masonry *= 0.93 + 0.14 * fx.vn(float2(u * 9.0, h * 9.0));
  float3 spandrel = glass > 0.5 ? lerp(masonry, SpandrelCol, 0.85) : masonry;
  if (h < 0.75) spandrel = masonry * 0.55;
  float gv = fx.h11(cellId * 1.7 + wh * 41.0);
  float3 glassCol = GlassTint * lerp(0.7, 1.5, gv) * lerp(1.0, 2.2, saturate(h / 220.0));
  float3 wallCol = lerp(spandrel, glassCol, winMask);
  float coping = (dTop < 1.0) ? 1.0 : 0.0;
  float shadowLine = (dTop >= 1.0 && dTop < 1.6) ? 1.0 : 0.0;
  wallCol = lerp(wallCol, CopingCol, coping * wall);
  wallCol *= lerp(1.0, 0.55, shadowLine * wall);
  albedo = lerp(wallCol, roofCol, roofness);
  float streak = fx.vn(float2(u * 0.45, h * 0.11 + bld * 9.0));
  albedo *= 1.0 - 0.45 * WeatherAmt * streak * streak * (1.0 - 0.6 * winMask);
  albedo *= lerp(0.78, 1.0, saturate(h / 6.0));
  ao = lerp(lerp(1.0 - AOAmt, 1.0, smoothstep(0.0, 14.0, h)), 1.0, roofness);
  rough = lerp(lerp(MasonryRough, GlassRough, winMask * (glass > 0.5 ? 1.0 : 0.85)), 0.9, roofness);
  spec = lerp(0.30, 0.45, winMask);
} else {
  // Ordinary OSM buildings: eight NYC facade types. 2026-12-01: with StyleOn, ONE style per OSM building from the baked style map (sampled 1.5 m inside
  // the wall; A = 1 + 32 * type + seed, RGB = wall / glass / metal colour); without it (or outside the map) the old per-cell and per-lot hash.
  float4 st = float4(0.0, 0.0, 0.0, 0.0);
  if (StyleOn > 0.5) {
    float2 q = P.xy / 100.0 - n.xy * 1.5;
    float2 suv = float2((q.x + StyleHalfM) / (2.0 * StyleHalfM), (StyleHalfM + q.y) / (2.0 * StyleHalfM));
    if (suv.x > 0.0 && suv.x < 1.0 && suv.y > 0.0 && suv.y < 1.0) st = StyleTex.SampleLevel(StyleTexSampler, suv, 0);
  }
  float sa = round(st.a * 255.0);
  bool styled = sa > 0.5;
  bld = fx.h11(cid * 1.37 + 3.1);
  float lotI = floor(u / max(LotW, 4.0));
  float lot = fx.h11(float2(round(plane * 2.0) + lotI * 7.31, round(atan2(n.y, n.x) * 6.0)) + cid * 0.73);
  float typ = floor(frac(bld * 7.13 + lot * 0.21) * 6.0);    // 0 brick walk-up, 1 pre-war stone, 2 glass, 3 ribbon, 4 housing brick, 5 concrete, 6 stone piers, 7 metal piers
  if (styled) { float sc = sa - 1.0; typ = floor(sc / 32.0); float sd = fmod(sc, 32.0) / 31.0; bld = sd; lot = frac(sd * 7.77 + 0.37); }
  float v2 = fx.h11(float2(lot * 53.0, bld * 17.0));
  float v3 = fx.h11(float2(lot * 11.0 + 3.0, bld * 29.0));
  glass = ((typ > 1.5 && typ < 3.5) || typ > 6.5) ? 1.0 : 0.0;
  float bay = typ < 1.0 ? lerp(2.4, 3.0, v2) : (typ < 2.0 ? lerp(2.6, 3.4, v2) : (typ < 3.0 ? lerp(1.4, 1.8, v2) : (typ < 4.0 ? lerp(3.0, 4.5, v2) : (typ < 5.0 ? lerp(2.8, 3.4, v2) : (typ < 6.0 ? lerp(2.8, 3.8, v2) : (typ < 7.0 ? lerp(1.5, 2.1, v2) : lerp(1.4, 1.7, v2)))))));
  float fw  = typ < 1.0 ? 0.42 : (typ < 2.0 ? 0.48 : (typ < 3.0 ? 0.92 : (typ < 4.0 ? 0.96 : (typ < 5.0 ? 0.36 : (typ < 6.0 ? 0.62 : (typ < 7.0 ? 0.52 : 0.84))))));
  float fh  = typ < 1.0 ? lerp(3.1, 3.5, v3) : (typ < 2.0 ? lerp(3.5, 4.1, v3) : (typ < 3.0 ? lerp(3.4, 3.9, v3) : (typ < 4.0 ? lerp(3.3, 3.8, v3) : (typ < 5.0 ? lerp(2.7, 2.9, v3) : (typ < 6.0 ? lerp(3.0, 3.4, v3) : (typ < 7.0 ? lerp(3.7, 4.1, v3) : lerp(3.8, 4.2, v3)))))));
  float fv  = typ < 1.0 ? 0.52 : (typ < 2.0 ? 0.58 : (typ < 3.0 ? 0.74 : (typ < 4.0 ? 0.50 : (typ < 5.0 ? 0.42 : (typ < 6.0 ? 0.60 : (typ < 7.0 ? 0.80 : 0.72))))));
  float store = (h < 4.4 && (typ < 3.5 || typ > 4.5)) ? 1.0 : 0.0;
  float2 g = float2(u / bay + v2 * 7.0, store > 0.5 ? h / 4.4 : (h - 4.4) / fh);
  cellId = floor(g);
  float2 fr = frac(g);
  float aa = max(fwidth(g.x), fwidth(g.y)) + 1e-5;
  float fillU = store > 0.5 ? 0.84 : fw;
  float fillV = store > 0.5 ? 0.74 : fv;
  float vOff  = store > 0.5 ? 0.08 : (1.0 - fillV) * 0.55;
  float2 d2 = float2(abs(fr.x - 0.5) - fillU * 0.5, abs(fr.y - (vOff + fillV * 0.5)) - fillV * 0.5);
  float dm = max(d2.x, d2.y);
  float inside = 1.0 - smoothstep(-aa * 0.5, aa * 0.5 + 1e-4, dm);
  float frameW = glass > 0.5 ? 0.025 : 0.06;
  float frame = inside - (1.0 - smoothstep(-aa * 0.5, aa * 0.5 + 1e-4, dm + frameW));
  float lodW = saturate((aa - 0.10) / 0.45);
  inside = lerp(inside, fillU * fillV, lodW) * WindowFill;
  frame *= 1.0 - lodW;
  winMask = inside * wall;
  if (h < 0.6) winMask = 0.0;
  float3 brickC = fx.pick6(floor(v2 * 6.0), float3(0.36, 0.14, 0.09), float3(0.42, 0.20, 0.13), float3(0.30, 0.13, 0.10), float3(0.50, 0.33, 0.22), float3(0.58, 0.46, 0.34), float3(0.33, 0.19, 0.14));
  float3 stoneC = fx.pick6(floor(v2 * 6.0), float3(0.62, 0.56, 0.46), float3(0.55, 0.50, 0.42), float3(0.68, 0.64, 0.56), float3(0.46, 0.40, 0.33), float3(0.60, 0.58, 0.54), float3(0.52, 0.47, 0.40));
  float3 tintC  = fx.pick6(floor(v3 * 6.0), float3(0.05, 0.09, 0.11), float3(0.07, 0.08, 0.09), float3(0.09, 0.08, 0.06), float3(0.04, 0.08, 0.08), float3(0.10, 0.12, 0.14), float3(0.06, 0.07, 0.10));
  float3 panelC = fx.pick6(floor(v3 * 6.0), float3(0.20, 0.22, 0.24), float3(0.55, 0.55, 0.53), float3(0.12, 0.12, 0.13), float3(0.42, 0.40, 0.37), float3(0.30, 0.32, 0.34), float3(0.65, 0.64, 0.60));
  float3 concC  = fx.pick6(floor(v2 * 6.0), float3(0.62, 0.61, 0.58), float3(0.70, 0.69, 0.66), float3(0.52, 0.52, 0.50), float3(0.58, 0.55, 0.50), float3(0.74, 0.73, 0.70), float3(0.46, 0.47, 0.47));
  float3 wallC = typ < 1.0 ? brickC : (typ < 2.0 ? stoneC : (typ < 4.0 ? panelC : (typ < 5.0 ? brickC * 0.95 : (typ < 6.0 ? concC : (typ < 7.0 ? stoneC : panelC * 0.3)))));
  if (styled) {
    if (typ > 1.5 && typ < 2.5) { tintC = st.rgb; panelC = st.rgb * 1.6 + 0.02; wallC = panelC; }
    else if (typ > 2.5 && typ < 3.5) { panelC = st.rgb; wallC = panelC; }
    else if (typ > 6.5) { wallC = st.rgb; panelC = st.rgb * 0.8; }
    else { wallC = st.rgb; }
  }
  float wallBig = fx.vn(P.xy / 2900.0 + P.z / 7000.0 + lot * 13.0);
  wallC *= 0.86 + 0.28 * wallBig;
  bool brickish = (typ < 0.5) || (typ > 3.5 && typ < 4.5);
  bool stoney = (typ > 0.5 && typ < 1.5) || (typ > 5.5 && typ < 6.5);
  float cw = brickish ? 0.215 : 1.2;
  float ch = brickish ? 0.075 : 0.6;
  float rowC = floor(h / ch);
  float bu = u / cw + 0.5 * fmod(rowC, 2.0);
  float aaC = max(fwidth(u / cw), fwidth(h / ch)) + 1e-5;
  float mortar = max(1.0 - smoothstep(0.0, aaC + 0.08, abs(frac(h / ch) - 0.5) - 0.38), 1.0 - smoothstep(0.0, aaC + 0.04, abs(frac(bu) - 0.5) - 0.44));
  float courseFade = saturate(1.0 - aaC * 1.6) * BrickDetail * ((brickish || stoney) ? 1.0 : 0.0);
  float3 unitC = wallC * (0.84 + 0.32 * fx.h11(float2(floor(bu), rowC) + lot * 5.0));
  wallC = lerp(wallC, lerp(unitC, wallC * (brickish ? 1.35 : 0.85) + 0.03, mortar), courseFade);
  bool masonryT = typ < 1.5 || (typ > 3.5 && typ < 5.5);
  float lintel = (masonryT && store < 0.5) ? (1.0 - smoothstep(0.0, aa + 0.01, abs(fr.y - (vOff + fillV + 0.035)) - 0.03)) * step(abs(fr.x - 0.5), fillU * 0.5 + 0.04) : 0.0;
  wallC = lerp(wallC, (typ < 0.5 ? float3(0.62, 0.58, 0.50) : wallC * 1.15), lintel * (1.0 - lodW));
  float3 spandrel = glass > 0.5 ? panelC : wallC;
  if (typ > 5.5) {   // piers: the window column reads as one recessed vertical strip (dark spandrels between the windows), the piers run unbroken to the top
    float colM = 1.0 - smoothstep(-aa * 0.5, aa * 0.5 + 1e-4, abs(fr.x - 0.5) - fillU * 0.5);
    spandrel = lerp(spandrel, typ < 6.5 ? wallC * 0.42 : float3(0.025, 0.025, 0.028), lerp(colM, fillU, lodW));
  }
  if (store > 0.5) spandrel = lerp(fx.pick6(floor(v3 * 6.0), float3(0.08, 0.08, 0.08), float3(0.30, 0.10, 0.08), float3(0.10, 0.16, 0.12), float3(0.55, 0.52, 0.46), float3(0.12, 0.12, 0.18), float3(0.40, 0.38, 0.34)), wallC, 0.35);
  if (h < 0.6) spandrel = wallC * 0.55;
  float gv = fx.h11(cellId * 1.7 + lot * 41.0);
  float blinds = step(0.72, fx.h11(cellId * 2.3 + lot * 3.0)) * (glass > 0.5 ? 0.4 : 1.0);
  float3 paneC = glass > 0.5 ? tintC * lerp(0.8, 1.6, gv) : float3(0.035, 0.037, 0.040) * lerp(0.7, 1.6, gv);
  paneC = lerp(paneC, float3(0.42, 0.40, 0.35) * (0.6 + 0.4 * gv), blinds * saturate(fr.y * 1.4 - 0.1) * 0.55);
  if (store > 0.5) paneC = float3(0.05, 0.05, 0.05) + 0.06 * gv;
  float3 frameC = lot > 0.5 ? float3(0.06, 0.06, 0.06) : float3(0.62, 0.62, 0.60);
  float3 wallCol = lerp(spandrel, paneC, winMask);
  wallCol = lerp(wallCol, frameC, saturate(frame) * wall * (masonryT ? 1.0 : 0.6));
  albedo = lerp(wallCol, roofCol, roofness);
  float streak = fx.vn(float2(u * 0.45, h * 0.11 + bld * 9.0 + lot * 4.0));
  albedo *= 1.0 - 0.45 * WeatherAmt * streak * streak * (1.0 - 0.6 * winMask) * (glass > 0.5 ? 0.35 : 1.0);
  albedo *= lerp(0.80, 1.0, saturate(h / 6.0));
  ao = lerp(lerp(1.0 - AOAmt, 1.0, smoothstep(0.0, 14.0, h)), 1.0, roofness);
  ao *= lerp(1.0, 0.78, winMask * (glass > 0.5 ? 0.0 : 1.0) * saturate(fr.y * 2.0 - 0.9));
  float wallRough = brickish ? 0.86 : (stoney ? 0.74 : (glass > 0.5 ? 0.45 : 0.62));
  rough = lerp(lerp(wallRough, GlassRough * (glass > 0.5 ? 0.8 : 1.4), winMask), 0.9, roofness);
  spec = lerp(0.30, 0.5, winMask);
}
float litHash = fx.h11(cellId * 1.31 + wh * 57.0 + bld * 91.0);
float lit = (structMode || stoneStruct) ? 0.0 : step(litHash, LitFraction) * saturate(Dusk) * winMask;
float3 warm = lerp(LitCol, LitCol * float3(0.78, 0.92, 1.25), step(0.7, fx.h11(cellId + 3.3)));
float3 emissive = warm * EmissiveStrength * lit;
"""
# [Gemini GEM-OPS] Single Custom HLSL node outputs OutSurface and OutEmissive via AdditionalOutputs (eliminates 3x duplicate shader execution).
TAIL = """
OutSurface = float4(rough, 0.0, spec, keep);
OutEmissive = emissive;
return float4(albedo, ao);
"""


def build_graph(wc, unreal, m, mask_texture, style_texture=None):
    MEL = unreal.MaterialEditingLibrary
    inputs = {}   # name -> expression feeding a Custom input

    def pos(i):
        return -1400, -400 + 80 * i

    k = 0
    inputs["P"] = wc._expr(m, unreal.MaterialExpressionWorldPosition, *pos(k)); k += 1
    inputs["N"] = wc._expr(m, unreal.MaterialExpressionPixelNormalWS, *pos(k)); k += 1
    inputs["VC"] = wc._expr(m, unreal.MaterialExpressionVertexColor, *pos(k)); k += 1
    inputs["UV"] = wc._expr(m, unreal.MaterialExpressionTextureCoordinate, *pos(k)); k += 1
    tex = wc._expr(m, unreal.MaterialExpressionTextureObjectParameter, *pos(k)); k += 1
    tex.set_editor_property("parameter_name", "LandmarkMask")
    if mask_texture is not None:
        tex.set_editor_property("texture", mask_texture)
    inputs["MaskTex"] = tex
    stex = wc._expr(m, unreal.MaterialExpressionTextureObjectParameter, *pos(k)); k += 1
    stex.set_editor_property("parameter_name", "FacadeStyle")
    if style_texture is not None:
        stex.set_editor_property("texture", style_texture)
    inputs["StyleTex"] = stex
    for name, value in SCALARS:
        inputs[name] = wc._sparam(m, name, value, *pos(k)); k += 1
    for name, rgb in VECTORS:
        v = wc._vparam(m, name, rgb, *pos(k)); k += 1
        mask = wc._expr(m, unreal.MaterialExpressionComponentMask, pos(k)[0] + 200, pos(k)[1])
        mask.set_editor_property("r", True)
        mask.set_editor_property("g", True)
        mask.set_editor_property("b", True)
        mask.set_editor_property("a", False)
        MEL.connect_material_expressions(v, "", mask, "")
        inputs[name] = mask

    # [Gemini GEM-OPS] Single MaterialExpressionCustom using AdditionalOutputs (OutSurface, OutEmissive) instead of 3 duplicate nodes.
    node = wc._expr(m, unreal.MaterialExpressionCustom, 200, 0)
    node.set_editor_property("description", "GT_OSM_Facade")
    node.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT4)
    node.set_editor_property("code", SHARED + TAIL)
    ins = []
    for name in inputs:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", name)
        ins.append(ci)
    node.set_editor_property("inputs", ins)
    outs = []
    for out_name, out_type in (
        ("OutSurface", unreal.CustomMaterialOutputType.CMOT_FLOAT4),
        ("OutEmissive", unreal.CustomMaterialOutputType.CMOT_FLOAT3),
    ):
        co = unreal.CustomOutput()
        co.set_editor_property("output_name", out_name)
        co.set_editor_property("output_type", out_type)
        outs.append(co)
    node.set_editor_property("additional_outputs", outs)
    for name, src in inputs.items():
        if not MEL.connect_material_expressions(src, "", node, name):
            raise RuntimeError("could not connect Custom input %s" % name)

    def mask_out(src, out_pin, x, y, **chan):
        e = wc._expr(m, unreal.MaterialExpressionComponentMask, x, y)
        for ch in "rgba":
            e.set_editor_property(ch, bool(chan.get(ch, False)))
        if not MEL.connect_material_expressions(src, out_pin, e, ""):
            raise RuntimeError("could not connect Custom output %s" % out_pin)
        return e

    MEL.connect_material_property(mask_out(node, "return", 500, -320, r=True, g=True, b=True), "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(mask_out(node, "return", 500, -240, a=True), "", unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)
    MEL.connect_material_property(mask_out(node, "OutSurface", 500, -40, r=True), "", unreal.MaterialProperty.MP_ROUGHNESS)
    MEL.connect_material_property(mask_out(node, "OutSurface", 500, 40, g=True), "", unreal.MaterialProperty.MP_METALLIC)
    MEL.connect_material_property(mask_out(node, "OutSurface", 500, 120, b=True), "", unreal.MaterialProperty.MP_SPECULAR)
    MEL.connect_material_property(mask_out(node, "OutSurface", 500, 200, a=True), "", unreal.MaterialProperty.MP_OPACITY_MASK)
    adapt = wc._expr(m, unreal.MaterialExpressionEyeAdaptationInverse, 700, 300)
    pins = [str(n) for n in MEL.get_material_expression_input_names(adapt)]
    if not MEL.connect_material_expressions(node, "OutEmissive", adapt, pins[0]):
        raise RuntimeError("could not connect Custom output OutEmissive")
    MEL.connect_material_expressions(wc._expr(m, unreal.MaterialExpressionConstant, 500, 400), "", adapt, pins[1])
    MEL.connect_material_property(adapt, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)


def ensure_mask_texture(wc, unreal, replace=False):
    """Import the landmark mask PNG as /Game/GroundTruth/Maps/Materials/T_GT_LandmarkMask (linear, no mips)."""
    EAL = unreal.EditorAssetLibrary
    dest = wc.MATERIAL_DIR + "/T_GT_LandmarkMask"
    src = os.path.join(wc.project_dir(), "Content", "GroundTruthData", "OsmLandmarks", "real_lantern_manhattan_landmark_mask.png")
    if EAL.does_asset_exist(dest):
        if not replace:
            return unreal.load_asset(dest)
        EAL.delete_asset(dest)
    if not os.path.isfile(src):
        raise RuntimeError("missing %s (run Tools/osm_landmarks/gen_landmarks.py)" % src)
    task = unreal.AssetImportTask()
    for key, value in (("filename", src), ("destination_path", wc.MATERIAL_DIR), ("destination_name", "T_GT_LandmarkMask"), ("automated", True),
                       ("replace_existing", True), ("save", False)):
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    tex = unreal.load_asset(dest)
    if tex is None:
        raise RuntimeError("mask texture import failed")
    wc.set_props(tex, srgb=False, compression_settings=unreal.TextureCompressionSettings.TC_MASKS,
                 mip_gen_settings=unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS, never_stream=True)
    EAL.save_loaded_asset(tex)
    return tex


def ensure_style_texture(wc, unreal, replace=True):
    """Import the per-building facade style map (Tools/osm_landmarks/gen_facade_style.py) as /Game/GroundTruth/StreetScene/T_GT_FacadeStyle:
    linear, uncompressed RGBA8 (the alpha holds the type and seed, so no block compression), no mips, nearest filtering (2026-12-01)."""
    EAL = unreal.EditorAssetLibrary
    folder = "/Game/GroundTruth/StreetScene"
    dest = folder + "/T_GT_FacadeStyle"
    src = os.path.join(wc.project_dir(), "Content", "GroundTruthData", "OsmLandmarks", "real_lantern_manhattan_facade_style.png")
    if not os.path.isfile(src):
        return unreal.load_asset(dest) if EAL.does_asset_exist(dest) else None
    if EAL.does_asset_exist(dest):
        if not replace:
            return unreal.load_asset(dest)
        EAL.delete_asset(dest)
    task = unreal.AssetImportTask()
    for key, value in (("filename", src), ("destination_path", folder), ("destination_name", "T_GT_FacadeStyle"), ("automated", True),
                       ("replace_existing", True), ("save", False)):
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    tex = unreal.load_asset(dest)
    if tex is None:
        raise RuntimeError("facade style texture import failed")
    wc.set_props(tex, srgb=False, compression_settings=unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP,
                 mip_gen_settings=unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS, never_stream=True, filter=unreal.TextureFilter.TF_NEAREST)
    EAL.save_loaded_asset(tex)
    return tex


HERO_ID = "real_lantern_manhattan"
HERO_DIR = ("Content", "GroundTruthData", "OsmLandmarks")
HERO_MESH_NAME = "SM_OsmHero_" + HERO_ID
# [Gemini GEM-33] Look of the Midtown hero assets (Flatiron Building Beaux-Arts limestone & Manhattan Bridge steel).
HERO_SCALARS = {"Landmark": 1.0, "WindowW": 2.4, "FloorH": 3.8, "WeatherAmt": 0.14, "AOAmt": 0.25, "MasonryRough": 0.68, "GlassRough": 0.10,
                "GlassBase": 0.22, "Dusk": 0.10, "LitFraction": 0.35, "EmissiveStrength": 1.2}
HERO_VECTORS = {"GlassTint": (0.06, 0.09, 0.11), "SpandrelCol": (0.26, 0.29, 0.33), "MasonryA": (0.62, 0.57, 0.48), "MasonryB": (0.50, 0.46, 0.39),
                "CopingCol": (0.68, 0.64, 0.56)}


def hero_files(wc):
    base = os.path.join(wc.project_dir(), *HERO_DIR)
    return os.path.join(base, HERO_ID + "_hero.glb"), os.path.join(base, HERO_ID + "_hero_mask.png")


def has_hero(wc):
    glb, mask = hero_files(wc)
    return os.path.isfile(glb) and os.path.isfile(mask)


def ensure_hero_mask_texture(wc, unreal, replace=True):
    """Import the hero clip mask PNG as /Game/GroundTruth/Maps/Materials/T_GT_HeroMask (linear, no mips); the hero instance of the OSM material reads it
    through the LandmarkMask texture parameter, so the landmark variant's own mask is left alone."""
    EAL = unreal.EditorAssetLibrary
    dest = wc.MATERIAL_DIR + "/T_GT_HeroMask"
    src = hero_files(wc)[1]
    if EAL.does_asset_exist(dest):
        if not replace:
            return unreal.load_asset(dest)
        EAL.delete_asset(dest)
    task = unreal.AssetImportTask()
    for key, value in (("filename", src), ("destination_path", wc.MATERIAL_DIR), ("destination_name", "T_GT_HeroMask"), ("automated", True),
                       ("replace_existing", True), ("save", False)):
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    tex = unreal.load_asset(dest)
    if tex is None:
        raise RuntimeError("hero mask texture import failed")
    wc.set_props(tex, srgb=False, compression_settings=unreal.TextureCompressionSettings.TC_MASKS,
                 mip_gen_settings=unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS, never_stream=True)
    EAL.save_loaded_asset(tex)
    return tex


def ensure_material(wc, unreal, rebuild=False):
    EAL = unreal.EditorAssetLibrary
    MEL = unreal.MaterialEditingLibrary
    path = "%s/%s" % (wc.MATERIAL_DIR, OSM_MATERIAL_NAME)
    tex = ensure_mask_texture(wc, unreal, replace=rebuild)
    exists = EAL.does_asset_exist(path)
    if exists and not rebuild:
        return unreal.load_asset(path), tex
    m = unreal.load_asset(path) if exists else wc._new_material(path)
    if m is None:
        raise RuntimeError("could not create " + path)
    if exists:
        MEL.delete_all_material_expressions(m)
    wc.set_props(m, required=("blend_mode", "two_sided"), blend_mode=unreal.BlendMode.BLEND_MASKED, two_sided=True)
    build_graph(wc, unreal, m, tex, ensure_style_texture(wc, unreal, replace=True))
    errors = MEL.recompile_material(m)
    if errors:
        raise RuntimeError("OSM material failed to compile: %s" % "; ".join(str(e) for e in errors))
    if not EAL.save_loaded_asset(m):
        raise RuntimeError("could not save " + path)
    wc.log("created" if not exists else "rebuilt", path)
    return m, tex


def ensure_instances(wc, unreal, parent, ground_z_cm, hero_mask=None):
    EAL = unreal.EditorAssetLibrary
    MEL = unreal.MaterialEditingLibrary
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    out = {}
    specs = [("MI_GT_OSM_Buildings", {"ClipOn": 0.0}, {}, None), ("MI_GT_OSM_Buildings_Clipped", {"ClipOn": 1.0}, {}, None),
             ("MI_GT_Landmark", {"Landmark": 1.0}, {}, None)]
    if hero_mask is not None:
        # [Gemini GEM-33] Hero clip mask covers 4800 m box (MaskHalfM = 2400.0) centred on Midtown Flatiron/Bridge mission.
        specs.append(("MI_GT_OSM_Buildings_Hero", {"ClipOn": 1.0, "MaskHalfM": 2400.0}, {}, hero_mask))
        specs.append(("MI_GT_Hero", dict(HERO_SCALARS), dict(HERO_VECTORS), None))
    for name, overrides, vectors, texture in specs:
        path = "%s/%s" % (wc.MATERIAL_DIR, name)
        mi = unreal.load_asset(path) if EAL.does_asset_exist(path) else \
            tools.create_asset(name, wc.MATERIAL_DIR, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
        MEL.set_material_instance_parent(mi, parent)
        MEL.set_material_instance_scalar_parameter_value(mi, "GroundZ", float(ground_z_cm))
        for key, value in overrides.items():
            MEL.set_material_instance_scalar_parameter_value(mi, key, float(value))
        for key, rgb in vectors.items():
            MEL.set_material_instance_vector_parameter_value(mi, key, unreal.LinearColor(float(rgb[0]), float(rgb[1]), float(rgb[2]), 1.0))
        if texture is not None:
            MEL.set_material_instance_texture_parameter_value(mi, "LandmarkMask", texture)
        EAL.save_loaded_asset(mi)
        out[name] = mi
    return out


def import_landmarks(wc, unreal, replace_assets):
    src = os.path.join(wc.project_dir(), "Content", "GroundTruthData", "OsmLandmarks", "real_lantern_manhattan_landmarks.glb")
    if not os.path.isfile(src):
        raise RuntimeError("missing %s (run Tools/osm_landmarks/gen_landmarks.py)" % src)
    # the landmark mesh is this variant's own script-generated asset: always re-imported (never the shared floor mesh)
    return wc._import_glb(src, wc.GAME_ROOT + "/Meshes/OsmLandmarks", "SM_OsmLandmarks_real_lantern_manhattan", True)


def import_hero(wc, unreal):
    src = hero_files(wc)[0]
    # the hero mesh is this variant's own script-generated asset: always re-imported
    return wc._import_glb(src, wc.GAME_ROOT + "/Meshes/OsmLandmarks", HERO_MESH_NAME, True)


def place_landmarks(wc, unreal, mission, georef, mesh, material, label_prefix="OsmLandmarks_", tags=("gt:landmarks",)):
    eas = wc.eas()
    actor = eas.spawn_actor_from_object(mesh, unreal.Vector(0, 0, 0), unreal.Rotator(0, 0, 0))
    wc.label(actor, label_prefix + mission["mission_id"], "GroundTruth/Landmarks", [wc.T_WORLD] + list(tags) + ["gt:picture-only", "gt:real"])
    comp = actor.get_editor_property("static_mesh_component")
    wc.set_props(comp.get_owner().get_editor_property("root_component"), mobility=unreal.ComponentMobility.MOVABLE)
    comp.set_material(0, material)
    comp.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)   # picture only: the flight reads the baked raster
    anchor_component = wc.add_component(actor, unreal.CesiumGlobeAnchorComponent)
    wc.set_props(anchor_component, georeference=georef)
    anchor = mission["floor"]["anchor"]
    anchor_component.move_to_longitude_latitude_height(unreal.Vector(anchor["lon"], anchor["lat"], anchor["height_m"]))
    anchor_component.snap_to_east_south_up()
    return actor


def apply(wc, unreal, doc, mission, georef, osm_tileset, ground_grid, landmarks, replace_assets):
    """Called by world_build_map for the osm variants. Returns a report dict."""
    origin = mission["origin"]
    ground = ground_grid.sample(origin["lon"], origin["lat"])
    ground_z_cm = (ground - origin["height_m"]) * 100.0 if ground is not None else 0.0
    parent, _tex = ensure_material(wc, unreal, rebuild=bool(os.environ.get("GT_OSM_REBUILD_MATERIAL")))
    # The plain osm variant adds the hand-built hero tower (the scan target) whenever its files exist; the landmarks variant keeps its own towers and mask.
    hero = (not landmarks) and has_hero(wc) and not os.environ.get("GT_NO_HERO")
    hero_mask = ensure_hero_mask_texture(wc, unreal) if hero else None
    mis = ensure_instances(wc, unreal, parent, ground_z_cm, hero_mask)
    tile_mi = mis["MI_GT_OSM_Buildings_Hero" if hero else ("MI_GT_OSM_Buildings_Clipped" if landmarks else "MI_GT_OSM_Buildings")]
    notes = []
    for prop in ("material",):
        try:
            osm_tileset.set_editor_property(prop, tile_mi)
        except Exception as exc:  # noqa: BLE001
            notes.append("tileset.%s not set: %s" % (prop, exc))
            wc.warn(notes[-1])
    for prop, value in (("cast_dynamic_shadow", True),):
        try:
            osm_tileset.set_editor_property(prop, value)
        except Exception as exc:  # noqa: BLE001
            notes.append("tileset.%s not set: %s" % (prop, exc))
    report = {"material": parent.get_path_name(), "ground_z_cm": round(ground_z_cm, 1), "tile_instance": tile_mi.get_path_name(), "notes": notes}
    if hero:
        mesh = import_hero(wc, unreal)
        actor = place_landmarks(wc, unreal, mission, georef, mesh, mis["MI_GT_Hero"], label_prefix="OsmHero_", tags=("gt:hero", "gt:landmarks"))
        report["hero_actor"] = actor.get_actor_label()
        sidecar = os.path.join(wc.project_dir(), *HERO_DIR, HERO_ID + "_hero.json")
        report["hero"] = {k: v for k, v in json.load(open(sidecar)).items() if k in ("building", "triangles", "glb_sha256", "centre_enu_m")}
    if landmarks:
        mesh = import_landmarks(wc, unreal, replace_assets)
        actor = place_landmarks(wc, unreal, mission, georef, mesh, mis["MI_GT_Landmark"])
        report["landmark_actor"] = actor.get_actor_label()
        sidecar = os.path.join(wc.project_dir(), "Content", "GroundTruthData", "OsmLandmarks", "real_lantern_manhattan_landmarks.json")
        report["landmarks"] = {k: v for k, v in json.load(open(sidecar)).items() if k in ("buildings", "triangles", "glb_sha256")}
    return report


def main(argv=None):
    args = list(sys.argv[1:] if argv is None else argv)
    import unreal
    import world_common as wc
    ok = True
    try:
        parent, _tex = ensure_material(wc, unreal, rebuild="--rebuild-material" in args)
        if "--import-hero-only" in args:
            hero_mask = ensure_hero_mask_texture(wc, unreal, replace=True)
            ensure_instances(wc, unreal, parent, 0.0, hero_mask)
            mesh = import_hero(wc, unreal)
            wc.write_result("look_osm_material", {"ok": True, "material": parent.get_path_name(), "hero_mesh": mesh.get_path_name() if mesh else None})
        else:
            ensure_instances(wc, unreal, parent, 0.0)
            wc.write_result("look_osm_material", {"ok": True, "material": parent.get_path_name()})
    except Exception as exc:  # noqa: BLE001
        import traceback
        wc.error(str(exc))
        wc.error(traceback.format_exc())
        wc.write_result("look_osm_material", {"ok": False, "error": str(exc)})
        ok = False
    wc.log("DONE", "ALL OK" if ok else "FAILED")
    if "--quit" in args:
        wc.quit_editor()
    return 0 if ok else 1


if __name__ == "__main__":
    main()
