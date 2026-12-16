"""Real water for TERRAIN RUN ARCADE (2026-12-08). Builds, INSIDE the editor (windows\\Run-EditorScript.ps1 -Cmd -NoStylus -Script Unreal\\GroundTruth\\Scripts\\look_water.py -ScriptArgs "--quit"):

  /Game/GroundTruth/Materials/Water/M_GT_TerrainWater   a COPY of the plugin's M_CesiumBaseMaterial with the same Custom node as M_GT_TerrainDetail PLUS a water block driven by Cesium's
                                                        water mask (MF_CesiumWaterMaskSample, OnlyWater / OnlyLand): wave normals, deep/shallow tint over the imagery, shoreline foam,
                                                        distance-aware roughness (the waves that are too small for a pixel become roughness, so the sun glitter path survives)
  /Game/GroundTruth/Materials/Water/MI_GT_TerrainWater  a COPY of MI_CesiumThreeOverlaysAndClippingAndWater re-parented to it (the tileset's "water material": tiles that touch water)
  /Game/GroundTruth/Materials/Water/M_GT_Sea            opaque sea for the Free Fly sea plane (Look/GTSeaPlane.cpp): same waves, world position offset that bends the plane with the
                                                        Earth's curve, dithered fade at the far edge

Picture only: no geometry, flight, collision or radar-floor change. /Game/GroundTruth/Materials is in DirectoriesToAlwaysCook. --rebuild re-creates the three assets.
"""
import os
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

FOLDER = "/Game/GroundTruth/Materials/Water"
BASE_SRC = "/CesiumForUnreal/Materials/M_CesiumBaseMaterial"
MI_SRC = "/CesiumForUnreal/Materials/Instances/MI_CesiumThreeOverlaysAndClippingAndWater"
MASK_FN = "/CesiumForUnreal/Materials/CesiumWaterMaterialFunctions/MF_CesiumWaterMaskSample"
M_TERRAIN = FOLDER + "/M_GT_TerrainWater"
MI_TERRAIN = FOLDER + "/MI_GT_TerrainWater"
M_SEA = FOLDER + "/M_GT_Sea"

# Scalar and vector parameters shared by both materials (tune the instance / MID, no rebuild).
WATER_SCALARS = [
    ("WaveStrength", 1.0),     # slope scale of the seven waves
    ("WaterRoughNear", 0.05),  # roughness of a calm patch up close
    ("FoamAmount", 0.35),      # whitecaps (steep crests) and the shore line
    ("WindDirDeg", 35.0),
    ("WaterOn", 1.0),          # 0 = the plain land shading everywhere (a switch for A/B and the fast tier)
]
WATER_VECTORS = [
    ("DeepColor", (0.004, 0.026, 0.040)),
    ("ShallowColor", (0.020, 0.085, 0.095)),
]

# Shared block: needs P (world cm), VN, CamP (world cm), Time, WaveStrength, WaterRoughNear, FoamAmount, WindDirDeg, DeepColor, ShallowColor, bcIn (the colour to tint).
# Leaves wN (world normal), wBC, wR, wFoam.
WATER_BLOCK = r"""
float2 wp = P.xy * 0.01;
float wpix = max(length(ddx(wp)), length(ddy(wp))) + 1e-4;
// 2026-12-14: NOT a sum of sines any more (the sines read as a cross-hatch lattice, and the stopgap warp kept a faint regular wave texture). Five octaves of anisotropic gradient noise (stretched
// along the wind, each rotated by its own jitter, wavelengths 140 / 53 / 19 / 7 / 2.6 m: coprime-ish, no shared lattice), their slopes summed analytically, plus three long swells whose phase is warped by
// the first octave. Foam is modulated by the fourth octave so it breaks up into patches. Each octave fades by its pixel footprint (the energy it loses goes to roughness: no shimmer, a cheap far fallback).
float wn0 = 0.0; float whf = 0.0;
float2 wg = float2(0, 0); float wlost = 0.0; float wfar = 0.0;
{
  float a0 = radians(WindDirDeg) + 0.1;
  float2 d0 = float2(cos(a0), sin(a0)); float2 p0 = float2(-d0.y, d0.x);
  float2 q0 = float2((dot(wp, d0) - Time * 5.175) / (140.0 * 2.2), dot(wp, p0) / 140.0) + float2(3.70, 9.10);
  float2 i0 = floor(q0); float2 f0 = q0 - i0;
  float2 u0 = f0 * f0 * f0 * (f0 * (f0 * 6.0 - 15.0) + 10.0); float2 du0 = 30.0 * f0 * f0 * (f0 * (f0 - 2.0) + 1.0);
  float2 c0 = fmod(i0, 509.0), c1 = fmod(i0 + float2(1, 0), 509.0), c2 = fmod(i0 + float2(0, 1), 509.0), c3 = fmod(i0 + float2(1, 1), 509.0);
  float2 ga = float2(frac(sin(dot(c0, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c0, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float2 gb = float2(frac(sin(dot(c1, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c1, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float2 gc = float2(frac(sin(dot(c2, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c2, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float2 gd = float2(frac(sin(dot(c3, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c3, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float va = dot(ga, f0), vb = dot(gb, f0 - float2(1, 0)), vc = dot(gc, f0 - float2(0, 1)), vd = dot(gd, f0 - float2(1, 1));
  float vk = va - vb - vc + vd;
  float nv = va + u0.x * (vb - va) + u0.y * (vc - va) + u0.x * u0.y * vk;
  float2 nd = ga + u0.x * (gb - ga) + u0.y * (gc - ga) + u0.x * u0.y * (ga - gb - gc + gd) + du0 * (u0.yx * vk + float2(vb, vc) - va);
  float aa0 = saturate(1.0 - wpix * 2.0 / 140.0);
  float s0 = 0.05 * WaveStrength;
  float2 gw = (nd.x * d0 / 2.2 + nd.y * p0) * (22.2817 / 140.0) * 2.2;
  wg += gw * (s0 * aa0 * 6.2831853 * 0.5);
  wlost += 0.5 * s0 * s0 * (1.0 - aa0 * aa0);
  wn0 = nv;
  
  wfar += aa0 * (0.5 + 0.5 * nv);
}
{
  float a1 = radians(WindDirDeg) + -0.3;
  float2 d1 = float2(cos(a1), sin(a1)); float2 p1 = float2(-d1.y, d1.x);
  float2 q1 = float2((dot(wp, d1) - Time * 3.184) / (53.0 * 2.0), dot(wp, p1) / 53.0) + float2(15.00, 15.00);
  float2 i1 = floor(q1); float2 f1 = q1 - i1;
  float2 u1 = f1 * f1 * f1 * (f1 * (f1 * 6.0 - 15.0) + 10.0); float2 du1 = 30.0 * f1 * f1 * (f1 * (f1 - 2.0) + 1.0);
  float2 c0 = fmod(i1, 509.0), c1 = fmod(i1 + float2(1, 0), 509.0), c2 = fmod(i1 + float2(0, 1), 509.0), c3 = fmod(i1 + float2(1, 1), 509.0);
  float2 ga = float2(frac(sin(dot(c0, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c0, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float2 gb = float2(frac(sin(dot(c1, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c1, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float2 gc = float2(frac(sin(dot(c2, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c2, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float2 gd = float2(frac(sin(dot(c3, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c3, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float va = dot(ga, f1), vb = dot(gb, f1 - float2(1, 0)), vc = dot(gc, f1 - float2(0, 1)), vd = dot(gd, f1 - float2(1, 1));
  float vk = va - vb - vc + vd;
  float nv = va + u1.x * (vb - va) + u1.y * (vc - va) + u1.x * u1.y * vk;
  float2 nd = ga + u1.x * (gb - ga) + u1.y * (gc - ga) + u1.x * u1.y * (ga - gb - gc + gd) + du1 * (u1.yx * vk + float2(vb, vc) - va);
  float aa1 = saturate(1.0 - wpix * 2.0 / 53.0);
  float s1 = 0.06 * WaveStrength;
  float2 gw = (nd.x * d1 / 2.0 + nd.y * p1) * (8.4352 / 53.0) * 2.2;
  wg += gw * (s1 * aa1 * 6.2831853 * 0.5);
  wlost += 0.5 * s1 * s1 * (1.0 - aa1 * aa1);
  
  
  
}
{
  float a2 = radians(WindDirDeg) + 0.38;
  float2 d2 = float2(cos(a2), sin(a2)); float2 p2 = float2(-d2.y, d2.x);
  float2 q2 = float2((dot(wp, d2) - Time * 1.921) / (19.3 * 1.7), dot(wp, p2) / 19.3) + float2(26.30, 20.90);
  float2 i2 = floor(q2); float2 f2 = q2 - i2;
  float2 u2 = f2 * f2 * f2 * (f2 * (f2 * 6.0 - 15.0) + 10.0); float2 du2 = 30.0 * f2 * f2 * (f2 * (f2 - 2.0) + 1.0);
  float2 c0 = fmod(i2, 509.0), c1 = fmod(i2 + float2(1, 0), 509.0), c2 = fmod(i2 + float2(0, 1), 509.0), c3 = fmod(i2 + float2(1, 1), 509.0);
  float2 ga = float2(frac(sin(dot(c0, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c0, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float2 gb = float2(frac(sin(dot(c1, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c1, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float2 gc = float2(frac(sin(dot(c2, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c2, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float2 gd = float2(frac(sin(dot(c3, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c3, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float va = dot(ga, f2), vb = dot(gb, f2 - float2(1, 0)), vc = dot(gc, f2 - float2(0, 1)), vd = dot(gd, f2 - float2(1, 1));
  float vk = va - vb - vc + vd;
  float nv = va + u2.x * (vb - va) + u2.y * (vc - va) + u2.x * u2.y * vk;
  float2 nd = ga + u2.x * (gb - ga) + u2.y * (gc - ga) + u2.x * u2.y * (ga - gb - gc + gd) + du2 * (u2.yx * vk + float2(vb, vc) - va);
  float aa2 = saturate(1.0 - wpix * 2.0 / 19.3);
  float s2 = 0.07 * WaveStrength;
  float2 gw = (nd.x * d2 / 1.7 + nd.y * p2) * (3.0717 / 19.3) * 2.2;
  wg += gw * (s2 * aa2 * 6.2831853 * 0.5);
  wlost += 0.5 * s2 * s2 * (1.0 - aa2 * aa2);
  
  
  
}
{
  float a3 = radians(WindDirDeg) + -0.52;
  float2 d3 = float2(cos(a3), sin(a3)); float2 p3 = float2(-d3.y, d3.x);
  float2 q3 = float2((dot(wp, d3) - Time * 1.165) / (7.1 * 1.4), dot(wp, p3) / 7.1) + float2(37.60, 26.80);
  float2 i3 = floor(q3); float2 f3 = q3 - i3;
  float2 u3 = f3 * f3 * f3 * (f3 * (f3 * 6.0 - 15.0) + 10.0); float2 du3 = 30.0 * f3 * f3 * (f3 * (f3 - 2.0) + 1.0);
  float2 c0 = fmod(i3, 509.0), c1 = fmod(i3 + float2(1, 0), 509.0), c2 = fmod(i3 + float2(0, 1), 509.0), c3 = fmod(i3 + float2(1, 1), 509.0);
  float2 ga = float2(frac(sin(dot(c0, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c0, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float2 gb = float2(frac(sin(dot(c1, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c1, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float2 gc = float2(frac(sin(dot(c2, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c2, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float2 gd = float2(frac(sin(dot(c3, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c3, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float va = dot(ga, f3), vb = dot(gb, f3 - float2(1, 0)), vc = dot(gc, f3 - float2(0, 1)), vd = dot(gd, f3 - float2(1, 1));
  float vk = va - vb - vc + vd;
  float nv = va + u3.x * (vb - va) + u3.y * (vc - va) + u3.x * u3.y * vk;
  float2 nd = ga + u3.x * (gb - ga) + u3.y * (gc - ga) + u3.x * u3.y * (ga - gb - gc + gd) + du3 * (u3.yx * vk + float2(vb, vc) - va);
  float aa3 = saturate(1.0 - wpix * 2.0 / 7.1);
  float s3 = 0.07 * WaveStrength;
  float2 gw = (nd.x * d3 / 1.4 + nd.y * p3) * (1.1300 / 7.1) * 2.2;
  wg += gw * (s3 * aa3 * 6.2831853 * 0.5);
  wlost += 0.5 * s3 * s3 * (1.0 - aa3 * aa3);
  
  whf = nv;
  
}
{
  float a4 = radians(WindDirDeg) + 0.66;
  float2 d4 = float2(cos(a4), sin(a4)); float2 p4 = float2(-d4.y, d4.x);
  float2 q4 = float2((dot(wp, d4) - Time * 0.705) / (2.6 * 1.2), dot(wp, p4) / 2.6) + float2(48.90, 32.70);
  float2 i4 = floor(q4); float2 f4 = q4 - i4;
  float2 u4 = f4 * f4 * f4 * (f4 * (f4 * 6.0 - 15.0) + 10.0); float2 du4 = 30.0 * f4 * f4 * (f4 * (f4 - 2.0) + 1.0);
  float2 c0 = fmod(i4, 509.0), c1 = fmod(i4 + float2(1, 0), 509.0), c2 = fmod(i4 + float2(0, 1), 509.0), c3 = fmod(i4 + float2(1, 1), 509.0);
  float2 ga = float2(frac(sin(dot(c0, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c0, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float2 gb = float2(frac(sin(dot(c1, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c1, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float2 gc = float2(frac(sin(dot(c2, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c2, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float2 gd = float2(frac(sin(dot(c3, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(c3, float2(269.5, 183.3))) * 43758.5453)) * 2.0 - 1.0;
  float va = dot(ga, f4), vb = dot(gb, f4 - float2(1, 0)), vc = dot(gc, f4 - float2(0, 1)), vd = dot(gd, f4 - float2(1, 1));
  float vk = va - vb - vc + vd;
  float nv = va + u4.x * (vb - va) + u4.y * (vc - va) + u4.x * u4.y * vk;
  float2 nd = ga + u4.x * (gb - ga) + u4.y * (gc - ga) + u4.x * u4.y * (ga - gb - gc + gd) + du4 * (u4.yx * vk + float2(vb, vc) - va);
  float aa4 = saturate(1.0 - wpix * 2.0 / 2.6);
  float s4 = 0.055 * WaveStrength;
  float2 gw = (nd.x * d4 / 1.2 + nd.y * p4) * (0.4138 / 2.6) * 2.2;
  wg += gw * (s4 * aa4 * 6.2831853 * 0.5);
  wlost += 0.5 * s4 * s4 * (1.0 - aa4 * aa4);
  
  
  
}

{
  const float SL3[3] = { 230.0, 118.0, 71.0 };
  const float SA3[3] = { -0.45, 0.32, 0.78 };
  const float SS3[3] = { 0.030, 0.034, 0.036 };
  [unroll] for (int sw = 0; sw < 3; sw++) {
    float k = 6.2831853 / SL3[sw];
    float ang = radians(WindDirDeg) + SA3[sw];
    float2 dir = float2(cos(ang), sin(ang));
    float ph = dot(dir, wp) * k + Time * sqrt(9.81 * k) * 0.5 + float(sw) * 2.3 + wn0 * 4.0;
    float aas = saturate(1.0 - wpix * 2.0 / SL3[sw]);
    float s = SS3[sw] * WaveStrength;
    wg += dir * (s * aas * cos(ph));
    wlost += 0.5 * s * s * (1.0 - aas * aas);
  }
}
float3 wn0v = normalize(VN);
float3 wN = normalize(wn0v + float3(-wg.x, -wg.y, 0.0));
float wr0 = WaterRoughNear;
float wR = clamp(sqrt(sqrt(wr0 * wr0 * wr0 * wr0 + 2.0 * wlost)), 0.02, 0.5);
float wsteep = length(wg);
float wFoam = saturate((wsteep - 0.20 * max(WaveStrength, 0.2)) * 7.0) * smoothstep(-0.15, 0.35, whf) * saturate(1.0 - wlost * 40.0) * FoamAmount;
float3 wV = normalize(CamP - P);
float wfres = pow(saturate(1.0 - dot(wV, wN)), 4.0);
float wmacro = saturate(0.5 + 0.9 * wn0);
float tintMix = saturate(0.30 + 0.35 * wmacro + 0.25 * wfar);
float3 wBC = lerp(DeepColor.rgb, ShallowColor.rgb, tintMix * 0.6);
wBC = lerp(wBC, float3(0.10, 0.20, 0.30), wfres * 0.35);   // the sky in the grazing reflection, on top of the lighting's own
"""

TERRAIN_WATER_TAIL = r"""
float wmask = saturate(OnlyW + (1.0 - OnlyW) * (1.0 - OnlyL) * Mask) * WaterOn;
// 2026-12-11: at globe-picker distance (kilometres per pixel) the water mask is a coarse low-LOD raster that differs tile to tile, so the shading showed as bright blue squares over the ocean.
// The water is faded out by pixel footprint (full under 150 m/pixel, gone by 1500 m/pixel), leaving the plain ocean imagery.
float2 wpf = P.xy * 0.01; float wpixf = max(length(ddx(wpf)), length(ddy(wpf)));
wmask *= 1.0 - smoothstep(150.0, 1500.0, wpixf);
if (wmask > 0.003) {
""" + WATER_BLOCK + r"""
  float shore = 4.0 * wmask * (1.0 - wmask);                    // peaks mid-transition: the line where the mask goes from land to water
  float deep = smoothstep(0.55, 1.0, wmask);
  float3 col = lerp(bc * 0.55 + ShallowColor.rgb * 0.8, lerp(wBC, bc * 0.35 + wBC * 0.65, 0.45), deep);   // keeps a little of the imagery (reefs, shallows) under the tint
  col = lerp(col, float3(0.85, 0.9, 0.92), saturate(wFoam + shore * FoamAmount * 1.4));
  float rr = lerp(0.6, wR, saturate(1.0 - (wFoam + shore * FoamAmount)));
  float wa = smoothstep(0.1, 0.9, wmask);
  bc = lerp(bc, col, wa);
  OutNormal = normalize(lerp(OutNormal, wN, wa));
  OutRough = lerp(OutRough, rr, wa);
  OutAO = lerp(OutAO, 1.0, wa);
}
"""

SEA_CODE = r"""
float3 VN = float3(0.0, 0.0, 1.0);
float3 bcIn = ShallowColor.rgb;
""" + WATER_BLOCK + r"""
float2 dd = (P.xy - CamP.xy) * 0.01;
float fade = 1.0 - smoothstep(FadeStartM, max(FadeEndM, FadeStartM + 1.0), length(dd));
float3 col = lerp(wBC, float3(0.85, 0.9, 0.92), wFoam);
if (DebugTint > 0.5) { col = float3(1.0, 0.0, 1.0); }
OutNormal = wN;
OutRough = lerp(wR, 0.6, wFoam);
OutAlpha = fade;   // not wired: an opaque sea (a masked one drew nothing on the dynamic-mesh plane); kept so the node's pins stay as built
return col;
"""

SEA_WPO_CODE = r"""
float3 d = P - SeaO.xyz;
float zs = SeaO.z - (d.x * d.x + d.y * d.y) / (2.0 * SeaR);
return float3(0.0, 0.0, zs - P.z);
"""


def _norm(s):
    return str(s).replace(" ", "").lower()


def _custom(wc, unreal, m, name, code, inputs, outputs, x, y, out_type=None):
    node = wc._expr(m, unreal.MaterialExpressionCustom, x, y)
    node.set_editor_property("description", name)
    node.set_editor_property("output_type", out_type or unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    node.set_editor_property("code", code)
    cins = []
    for n in inputs:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", n)
        cins.append(ci)
    node.set_editor_property("inputs", cins)
    couts = []
    for out_name, out_type_x in outputs:
        co = unreal.CustomOutput()
        co.set_editor_property("output_name", out_name)
        co.set_editor_property("output_type", out_type_x)
        couts.append(co)
    node.set_editor_property("additional_outputs", couts)
    return node


def _water_params(wc, unreal, m, inputs, pos):
    for name, value in WATER_SCALARS:
        inputs[name] = (wc._sparam(m, name, value, *pos()), "")
        try:
            inputs[name][0].set_editor_property("group", "GT Water")
        except Exception:  # noqa: BLE001
            pass
    for name, rgb in WATER_VECTORS:
        e = wc._vparam(m, name, rgb, *pos())
        try:
            e.set_editor_property("group", "GT Water")
        except Exception:  # noqa: BLE001
            pass
        inputs[name] = (e, "")


def build_terrain_graph(wc, unreal, m):
    import look_terrain_detail as td
    MEL = unreal.MaterialEditingLibrary
    layers = MEL.get_material_property_input_node(m, unreal.MaterialProperty.MP_MATERIAL_ATTRIBUTES)
    if layers is None or layers.get_class().get_name() != "MaterialExpressionMaterialAttributeLayers":
        raise RuntimeError("the copied base material has no MaterialAttributeLayers node on its output (found %r)" % (layers,))
    MEL.disconnect_material_property(m, unreal.MaterialProperty.MP_MATERIAL_ATTRIBUTES)
    brk = wc._expr(m, unreal.MaterialExpressionBreakMaterialAttributes, 300, 0)
    mk = wc._expr(m, unreal.MaterialExpressionMakeMaterialAttributes, 1100, 0)
    if not MEL.connect_material_expressions(layers, "", brk, ""):
        raise RuntimeError("could not connect the layer stack to BreakMaterialAttributes")
    outs = [str(n) for n in MEL.get_material_expression_output_names(brk)]
    ins = [str(n) for n in MEL.get_material_expression_input_names(mk)]
    in_by = {_norm(n): n for n in ins}
    overridden = {"basecolor", "normal", "roughness", "ambientocclusion"}
    pins = {}
    for o in outs:
        k = _norm(o)
        if k in overridden:
            pins[k] = o
            continue
        if k in in_by:
            MEL.connect_material_expressions(brk, o, mk, in_by[k])
    if not overridden <= set(pins) or not all(k in in_by for k in overridden):
        raise RuntimeError("pin names not found: break %s, make %s" % (outs, ins))

    inputs = {}
    k = [0]

    def pos():
        k[0] += 1
        return 300, 500 + 70 * k[0]
    inputs["BC"] = (brk, pins["basecolor"])
    inputs["R"] = (brk, pins["roughness"])
    inputs["AO"] = (brk, pins["ambientocclusion"])
    inputs["P"] = (wc._expr(m, unreal.MaterialExpressionWorldPosition, *pos()), "")
    inputs["VN"] = (wc._expr(m, unreal.MaterialExpressionVertexNormalWS, *pos()), "")
    inputs["D"] = (wc._expr(m, unreal.MaterialExpressionPixelDepth, *pos()), "")
    for name, value in td.SCALARS:
        e = wc._sparam(m, name, value, *pos())
        try:
            e.set_editor_property("group", "GT Terrain Detail")
        except Exception:  # noqa: BLE001
            pass
        inputs[name] = (e, "")
    # water
    inputs["CamP"] = (wc._expr(m, unreal.MaterialExpressionCameraPositionWS, *pos()), "")
    inputs["Time"] = (wc._expr(m, unreal.MaterialExpressionTime, *pos()), "")
    for pname, iname, dflt in (("OnlyWater", "OnlyW", 0.0), ("OnlyLand", "OnlyL", 1.0)):
        inputs[iname] = (wc._sparam(m, pname, dflt, *pos()), "")   # the plugin sets both on every tile (global parameters)
    fn = wc._expr(m, unreal.MaterialExpressionMaterialFunctionCall, *pos())
    fn.set_material_function(unreal.load_asset(MASK_FN))
    inputs["Mask"] = (fn, "Result")
    # the plugin sets the mask texture and its UV transform as GLOBAL parameters named WaterMask / WaterMaskTranslationScale: the function declares them
    _water_params(wc, unreal, m, inputs, pos)

    code = td.CODE
    tail = "return bc;\n"
    if code.count(tail) != 1:
        raise RuntimeError("the terrain detail code no longer ends with a single 'return bc;'")
    code = code.replace(tail, TERRAIN_WATER_TAIL + tail)
    node = _custom(wc, unreal, m, "GT_TerrainWater", code, list(inputs.keys()),
                   (("OutNormal", unreal.CustomMaterialOutputType.CMOT_FLOAT3), ("OutRough", unreal.CustomMaterialOutputType.CMOT_FLOAT1), ("OutAO", unreal.CustomMaterialOutputType.CMOT_FLOAT1)), 750, 300)
    for name, (src, pin) in inputs.items():
        if not MEL.connect_material_expressions(src, pin, node, name):
            raise RuntimeError("could not connect Custom input %s (source %s pin %r)" % (name, src.get_class().get_name(), pin))
    for src_pin, dst in (("", "basecolor"), ("OutNormal", "normal"), ("OutRough", "roughness"), ("OutAO", "ambientocclusion")):
        if not MEL.connect_material_expressions(node, src_pin, mk, in_by[dst]):
            raise RuntimeError("could not connect Custom output %r to %s" % (src_pin, in_by[dst]))
    if not MEL.connect_material_property(mk, "", unreal.MaterialProperty.MP_MATERIAL_ATTRIBUTES):
        raise RuntimeError("could not connect MakeMaterialAttributes to the output")


def build_sea_graph(wc, unreal, m, variant="C"):
    MEL = unreal.MaterialEditingLibrary
    wc.set_props(m, required=("blend_mode",), blend_mode=(unreal.BlendMode.BLEND_OPAQUE if variant == "C" else unreal.BlendMode.BLEND_MASKED), tangent_space_normal=False, two_sided=True)
    code = SEA_CODE.replace("OutAlpha = fade > noise ? 1.0 : 0.0;", "OutAlpha = 1.0;") if variant in ("C", "D") else SEA_CODE
    inputs = {}
    k = [0]

    def pos():
        k[0] += 1
        return -900, 100 + 70 * k[0]
    inputs["P"] = (wc._expr(m, unreal.MaterialExpressionWorldPosition, *pos()), "")
    inputs["CamP"] = (wc._expr(m, unreal.MaterialExpressionCameraPositionWS, *pos()), "")
    inputs["Time"] = (wc._expr(m, unreal.MaterialExpressionTime, *pos()), "")
    _water_params(wc, unreal, m, inputs, pos)
    for name, value in (("FadeStartM", 30000.0), ("FadeEndM", 46000.0), ("DebugTint", 0.0)):
        inputs[name] = (wc._sparam(m, name, value, *pos()), "")
    node = _custom(wc, unreal, m, "GT_Sea", code, list(inputs.keys()),
                   (("OutNormal", unreal.CustomMaterialOutputType.CMOT_FLOAT3), ("OutRough", unreal.CustomMaterialOutputType.CMOT_FLOAT1), ("OutAlpha", unreal.CustomMaterialOutputType.CMOT_FLOAT1)), -300, 100)
    for name, (src, pin) in inputs.items():
        if not MEL.connect_material_expressions(src, pin, node, name):
            raise RuntimeError("could not connect Sea input %s" % name)
    MEL.connect_material_property(node, "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(node, "OutNormal", unreal.MaterialProperty.MP_NORMAL)
    MEL.connect_material_property(node, "OutRough", unreal.MaterialProperty.MP_ROUGHNESS)
    spec = wc._expr(m, unreal.MaterialExpressionConstant, -300, 300)
    spec.set_editor_property("r", 0.5)
    MEL.connect_material_property(spec, "", unreal.MaterialProperty.MP_SPECULAR)
    if variant != "C":
        MEL.connect_material_property(node, "OutAlpha", unreal.MaterialProperty.MP_OPACITY_MASK)
    # world position offset: the plane is flat in its own space; the material bends it with the Earth's curve around the sea tangent point (set by GTSeaPlane.cpp each tick)
    wpo_in = {}
    wpo_in["P"] = (wc._expr(m, unreal.MaterialExpressionWorldPosition, -900, 800), "")
    so = wc._vparam(m, "SeaO", (0.0, 0.0, 0.0), -900, 880)
    wpo_in["SeaO"] = (so, "")
    wpo_in["SeaR"] = (wc._sparam(m, "SeaR", 637813700.0, -900, 960), "")
    wnode = _custom(wc, unreal, m, "GT_SeaWPO", SEA_WPO_CODE, list(wpo_in.keys()), (), -300, 800)
    for name, (src, pin) in wpo_in.items():
        if not MEL.connect_material_expressions(src, pin, wnode, name):
            raise RuntimeError("could not connect Sea WPO input %s" % name)
    MEL.connect_material_property(wnode, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)


def ensure_assets(wc, unreal, rebuild=False):
    EAL = unreal.EditorAssetLibrary
    MEL = unreal.MaterialEditingLibrary
    report = {}
    if rebuild:
        for p in (MI_TERRAIN, M_TERRAIN, M_SEA):
            if EAL.does_asset_exist(p):
                EAL.delete_asset(p)
    if not EAL.does_asset_exist(M_TERRAIN):
        m = EAL.duplicate_asset(BASE_SRC, M_TERRAIN)
        if m is None:
            raise RuntimeError("could not duplicate " + BASE_SRC)
        build_terrain_graph(wc, unreal, m)
        wc.set_props(m, required=("tangent_space_normal",), tangent_space_normal=False)
        errors = MEL.recompile_material(m)
        if errors:
            raise RuntimeError("terrain water material failed to compile: %s" % "; ".join(str(e) for e in errors))
        if not EAL.save_loaded_asset(m):
            raise RuntimeError("could not save " + M_TERRAIN)
        wc.log("created", M_TERRAIN)
    m = unreal.load_asset(M_TERRAIN)
    if not EAL.does_asset_exist(MI_TERRAIN):
        mi = EAL.duplicate_asset(MI_SRC, MI_TERRAIN)
        if mi is None:
            raise RuntimeError("could not duplicate " + MI_SRC)
        MEL.set_material_instance_parent(mi, m)
        try:
            MEL.update_material_instance(mi)
        except Exception as exc:  # noqa: BLE001
            wc.warn("update_material_instance:", exc)
        if not EAL.save_loaded_asset(mi):
            raise RuntimeError("could not save " + MI_TERRAIN)
        wc.log("created", MI_TERRAIN)
    mi = unreal.load_asset(MI_TERRAIN)
    report["mi_parent"] = mi.get_editor_property("parent").get_path_name()
    report["mi_user_data"] = [u.get_class().get_name() for u in (mi.get_editor_property("asset_user_data") or []) if u]
    report["mi_textures"] = [str(n) for n in MEL.get_texture_parameter_names(mi)]
    report["mi_scalars"] = [str(n) for n in MEL.get_scalar_parameter_names(mi)]
    if "CesiumMaterialUserData" not in report["mi_user_data"]:
        raise RuntimeError("MI_GT_TerrainWater has no CesiumMaterialUserData: overlays would not bind")
    if not EAL.does_asset_exist(M_SEA):
        s = wc._new_material(M_SEA)
        build_sea_graph(wc, unreal, s, "C")
        errors = MEL.recompile_material(s)
        if errors:
            raise RuntimeError("sea material failed to compile: %s" % "; ".join(str(e) for e in errors))
        if not EAL.save_loaded_asset(s):
            raise RuntimeError("could not save " + M_SEA)
        wc.log("created", M_SEA)
    return report


def main(argv=None):
    args = list(sys.argv[1:] if argv is None else argv)
    import unreal
    import world_common as wc
    ok = True
    try:
        if "--clean-probes" in args:
            for suffix in "ABCD":
                if unreal.EditorAssetLibrary.does_asset_exist(M_SEA + "Probe" + suffix):
                    unreal.EditorAssetLibrary.delete_asset(M_SEA + "Probe" + suffix)
        if "--rebuild-sea" in args and unreal.EditorAssetLibrary.does_asset_exist(M_SEA):
            unreal.EditorAssetLibrary.delete_asset(M_SEA)
        report = ensure_assets(wc, unreal, rebuild="--rebuild" in args)
        report.update({"ok": True})
        wc.write_result("look_water", report)
    except Exception as exc:  # noqa: BLE001
        import traceback
        wc.error(str(exc))
        wc.error(traceback.format_exc())
        wc.write_result("look_water", {"ok": False, "error": str(exc)})
        ok = False
    wc.log("DONE", "ALL OK" if ok else "FAILED")
    if "--quit" in args:
        wc.quit_editor()
    return 0 if ok else 1


if __name__ == "__main__":
    main()
