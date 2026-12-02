# street_props

Procedural low-poly street props for the NYC mission (DUMBO / Two Bridges), drawn with hierarchical instancing.

```
PYTHONPATH=<numpy+Pillow dir> "<UE_5.8>/Engine/Binaries/ThirdParty/Python3/Win64/python.exe" -B Tools/street_props/gen_props.py [--out DIR] [--no-preview]
```

Writes to `Content/GroundTruthData/StreetProps/`: `<name>.glb` (LOD0), `<name>_lod1.glb` (LOD1, about 25-30 % of the LOD0 triangles),
`props_index.json` and `preview.png` (a software-rendered contact sheet). Deterministic, no third-party content. It exits 1 if a LOD0 mesh goes over its budget.

## Placement type to files
| placement type | LOD0 files (pick one at random) |
|---|---|
| car_sedan | car_sedan_{white,black,silver,darkblue,red,darkgrey}.glb |
| car_suv | car_suv_{black,white,grey,darkgreen}.glb |
| taxi | taxi.glb |
| van | van_{white,silver}.glb |
| box_truck | box_truck.glb |
| bus | bus.glb (generic white and blue livery, no lettering) |
| tree_plane, tree_locust, tree_park, street_lamp, traffic_signal | `<type>.glb` |

`props_index.json` -> `types` gives the same mapping, and `files` gives triangles, bounds and size for each file.

## Conventions
* glTF layout and axes are the same as `Tools/osm_landmarks/gen_landmarks.py` `write_glb` (used by `gen_hero.py`; imported by
  `Scripts/look_osm.py` through `world_common._import_glb`). Meshes are authored in ENU metres (+x east, +y north, +z up) and written as glTF (e, u, -n).
  Accessors: POSITION f32, NORMAL f32, COLOR_0 u8 normalized VEC4, TEXCOORD_0 f32 (zeros), u32 indices, one primitive.
* Origin: ground level (z = 0) at the centre of the footprint. Forward = ENU +y (north): vehicle noses, the lamp arm and the signal mast arm.
  Signal heads face ENU -x (west). Doors on the bus and the van's sliding-door rail are on the +x (east) side, which is the right-hand curb side when facing forward.
  To face a prop along heading h (clockwise from north), apply a yaw of h, using the same sign convention the main session uses for other ENU headings.
* Material: one material per mesh. COLOR_0.rgb = LINEAR albedo (sRGB design colours converted), COLOR_0.a = roughness.
  Reference roughness values: paint 0.35, glass 0.05, tyres 0.9, trim and chrome 0.2-0.6, bark 0.95, leaves 0.75, lamp lens 0.1.
* Normals: flat on hard surfaces (vertices not shared), smooth on the tree canopies. Import with recompute normals OFF (as `_import_pipeline` already does).

## Unreal import caveats
* The material must read `VertexColor.RGB` as base colour without any extra sRGB-to-linear conversion. Unreal stores vertex colours
  as sRGB FColor and the VertexColor node returns linear, so the round trip is correct as long as the importer treats glTF COLOR_0 as linear
  (the glTF spec says it is). Check one dark car in the editor. If it looks washed out, the import treated the colours as sRGB.
* Alpha is linear data (roughness), so it is unaffected by the sRGB question.
* Vertex colour import must be "Replace" (`_import_pipeline` sets IVCIO_REPLACE, whose enum name is unverified in 5.8).
* 8-bit linear colours band in very dark tones: black paint is about 2/255 and glass about 7/255. That is fine for these props.
* Thin decals (window bands, light lenses, stripes, arch shadows) sit 4-15 mm in front of the surface below them. Watch for z-fighting at long range, which is LOD1's job anyway.
* Hollow parts are open (car tyres have no inner cap, tree pits have no bottom), so use single-sided material and not two-sided.
