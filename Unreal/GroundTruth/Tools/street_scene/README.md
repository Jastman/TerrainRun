# street_scene: street-level ground for TR-01 GLASS CANYON

Builds the low-altitude ground for `real_lantern_manhattan` (DUMBO, under the Manhattan Bridge, to Two Bridges): a de-lumped ground mesh,
a painted OSM ground texture, the Cesium clip outline and placements for 3D street props. **Picture only**: nothing here is for flight,
collision or the radar floor.

```
# Git Bash, UE's bundled Python (numpy + Pillow on PYTHONPATH)
"/c/Program Files/Epic Games/UE_5.8/Engine/Binaries/ThirdParty/Python3/Win64/python.exe" -B Tools/street_scene/build_street_scene.py --offline
```

The first run without `--offline` downloads OSM once from Overpass (neutral User-Agent `terrainrun-osm-tool/1.0`) and caches it as
`osm_overpass.json.gz` (with the ODbL attribution and the Overpass timestamp). The run takes about 2 minutes. Output is deterministic (`--seed`).

Options: `--px` texture metres per pixel (0.25), `--ss` supersampling (3), `--out` output folder, `--mission`.

## Inputs
- `Content/GroundTruthData/RadarFloor/real/nyc_midtown_cwt_4800m_5m.fobhgt`: Cesium World Terrain heights (ellipsoidal m).
- `Content/GroundTruthData/RadarFloor/real/nyc_midtown_buildings.json.gz`: OSM building footprints.
- `Config/missions.json`: `origin` (must equal the frame below) and `route_enu_m`.
- OSM via Overpass (cached): roads, crossings, parks, plazas, piers, parking, trees, street lamps, signals, bus stops.

## Outputs (`Content/GroundTruthData/StreetScene/real_lantern_manhattan/`)
| file | what |
|---|---|
| `ground.glb` | land-only ground mesh, 4 m grid, normals, UV0, white COLOR_0, 2 m skirts on the outline |
| `ground_albedo.png` | sRGB top-down texture of the whole extent, 4000 x 5600 px at 0.25 m/px |
| `ground_rough.png` | linear 8-bit roughness, same mapping |
| `ground_preview.png` | 1 m/px preview; `props_debug.png` the same with the props and the route corridor |
| `clip.json` | lon/lat rings to cut Cesium World Terrain under the mesh |
| `props.json` | prop instances (cars, trees, lamps, signals) |
| `manifest.json` | extent, sizes, counts, input hashes, Overpass timestamp, attribution |

## Frame and axes
- ENU tangent frame at lat 40.722, lon -73.9905, height -22.896 m (WGS84 ellipsoidal) = the mission origin / floor anchor / `mesh_origin`.
- Extent: east -550..450 m, north -2400..-1000 m.
- `z` / up is the exact ENU up of the ground point (`EnuFrame.llh_to_enu`, so earth curvature is included), plus a 0.15 m lift.
- glTF axes are those of `Tools/osm_landmarks/gen_landmarks.write_glb` (used by `gen_hero.py`): ENU (e, n, u) -> glTF (e, u, -n), metres, one node at the origin.
- UV0: u = (east + 550) / 1000, v = (-1000 - north) / 1400 (v = 0 at the north edge). The PNG has row 0 north, column 0 west.

## Heights (de-lump)
The DEM partly follows buildings and elevated decks. Nodes within 6 m of a building footprint, or within half width + 4 m of a bridge /
viaduct / layer > 0 way, are unreliable. They are filled by a harmonic (Laplace) fill from the reliable street nodes, then everything
is smoothed (about 4 m) and reliable nodes are held within 0.5 m of the DEM. Land = DEM >= -33.9 m (the river is flat at about -34.36);
land components under 1500 m2 are dropped and enclosed holes are filled.

## Unreal import (same path as the hero mesh in `Scripts/look_osm.py`)
- Import with `world_common._import_glb(src, wc.GAME_ROOT + "/Meshes/StreetScene", "SM_StreetGround_real_lantern_manhattan", True)`
  (Interchange, materials off, `recompute_normals` off: the GLB carries normals).
- Spawn it like `look_osm.place_landmarks`: actor at (0,0,0), movable, **collision off**, a `CesiumGlobeAnchorComponent` with
  `move_to_longitude_latitude_height(-73.9905, 40.722, -22.896)` then `snap_to_east_south_up()`.
- Material: albedo sRGB on UV0, roughness linear (Masks/Grayscale) on UV0. The textures are 4000 x 5600 (not a power of two): set the
  Power Of Two Mode to *Stretch to power of two* (or resize) so they get mips, or expect shimmer at a distance.
- Clip: a `CesiumPolygonRasterOverlay` on the Cesium World Terrain tileset, one `CesiumCartographicPolygon` per `clip.json` ring
  (`ring_lonlat`, [lon, lat] degrees, CCW, not closed). Rings are eroded 2.5 m from the mesh top edge before a 1.5 m Douglas-Peucker,
  so they stay at least 1 m inside the mesh (checked by rasterising the GLB). The overlay clips per raster texel, so the edge is only as
  sharp as the overlay resolution; the skirts and the 0.15 m lift hide small gaps.
- Props: positions are in the same anchored frame. Unreal east-south-up cm = (e * 100, -n * 100, z * 100). `yaw_deg` is a compass
  heading of the prop's front (0 = north, clockwise). For a mesh whose front is +X: Unreal yaw = yaw_deg - 90
  (`Scripts/world_geo.ue_yaw_deg_from_heading`). Lamps: yaw points the arm at the road. Signals: yaw is the direction the heads face.

## Props rules
- Parked cars along both curbs of residential / tertiary / secondary / primary / unclassified ways at grade (not bridges, tunnels,
  links, service, motorway, or where `parking:*=no`), 6.1 to 7 m pitch with random gaps, none within the crossing street's half width +
  7.5 m of a junction, 6 m of a crossing, or 14 m of a bus stop. Dual carriageways: no parking on the median side.
- Queues of 1 to 4 cars in a travel lane behind the stop bar at about half of the signalised approaches (oneway respected); 2 buses at bus stops on wide roads.
- Mix: about 12% taxis, 10% vans, 3 to 5% box trucks, the rest SUVs and sedans.
- Trees: every OSM `natural=tree` on the mesh, off roads and buildings (`tree_locust` for genus Gleditsia, else `tree_plane`; scale from
  height or circumference, else 0.8 to 1.2), plus `tree_park` fill on an 11 m jittered grid in parks / lawns / NYCHA campuses where OSM has none.
- Lamps from OSM `highway=street_lamp` (moved to the curb when mapped on the carriageway); signals on the near-right corner of each
  signalised approach.
- Corridor: no tree, lamp or signal within 10 m (4 m canopy + 6 m) of `route_enu_m`. Cars may be under the route.

## Attribution
Map data (c) OpenStreetMap contributors (ODbL 1.0). Heights: Cesium World Terrain.
