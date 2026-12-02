#!/usr/bin/env python3
"""Ground Truth (gt-assets): bring the authored FOB flight aircraft models' SOURCE files into Unreal/GroundTruth/ArtSource/Aircraft.

Copies (never moves, never deletes, never writes outside Unreal/GroundTruth/ArtSource/Aircraft and Docs/GroundTruth) from the OLD
project's export folders. The old Unreal project (Unreal/DroneProtectFOB) is not read at all by this script: the glb exports live in
the repository's top-level Export/meshes, the textures in Blender/textures/gen, the per-model metadata in Export/flight and
Export/protos.json, the material parameters in Export/materials.json.

Writes:
  ArtSource/Aircraft/glb/*.glb                       the 11 mesh exports (SHA-256 checked against the source after the copy)
  ArtSource/Aircraft/textures/T_Carbon_{D,N,ORM}.png  the only textures the aircraft materials use
  ArtSource/Aircraft/aircraft_meshes.json            per mesh: material slot order, triangle count, bounds (m), sockets
  ArtSource/Aircraft/aircraft_materials.json         per material slot name: the parameters the old master used (subset of Export/materials.json)
  Docs/GroundTruth/AIRCRAFT_ASSETS_MANIFEST.json     source path, size and SHA-256 of every file, plus the provenance statement

Usage:   python3 -B Scripts/aircraft_prepare_source.py            (idempotent; identical files are skipped)
         python3 -B Scripts/aircraft_prepare_source.py --check    (verify only; exit 1 on any mismatch, writes nothing)
"""
import hashlib
import json
import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
GT_ROOT = os.path.dirname(HERE)
REPO = os.path.dirname(os.path.dirname(GT_ROOT))
DEST = os.path.join(GT_ROOT, "ArtSource", "Aircraft")
MANIFEST = os.path.join(REPO, "Docs", "GroundTruth", "AIRCRAFT_ASSETS_MANIFEST.json")

# model name -> where its metadata comes from ("flight": Export/flight/<name>.json, "protos": Export/protos.json)
MESHES = {
    "SM_Drone_FlightWing": "flight",
    "SM_Drone_FlightWing_Skids": "flight",
    "SM_Drone_FlightWing_Cut": "flight",
    "SM_Drone_FlightWing_AileronL": "flight",
    "SM_Drone_FlightWing_AileronR": "flight",
    "SM_Drone_FlightWing_RuddervatorL": "flight",
    "SM_Drone_FlightWing_RuddervatorR": "flight",
    "SM_Prop_FlightPusher": "flight",
    "SM_Drone_FlightQuad": "flight",
    "SM_Prop_FlightMini_CW": "flight",
    "SM_Prop_FlightMini_CCW": "flight",
    "SM_Drone_FlightJet": "flight",
    "SM_Drone_FlightJet_Gear": "flight",
    "SM_Drone_FlightJet_Cut": "flight",
    "SM_Drone_FlightJet_ElevonIL": "flight",
    "SM_Drone_FlightJet_ElevonIR": "flight",
    "SM_Drone_FlightJet_ElevonOL": "flight",
    "SM_Drone_FlightJet_ElevonOR": "flight",
    "SM_Drone_FlightJet_RudderL": "flight",
    "SM_Drone_FlightJet_RudderR": "flight",
    "SM_Drone_FriendlyISR": "protos",
    "SM_Prop_Hex_CW": "protos",
    "SM_Prop_Hex_CCW": "protos",
}
BLEND_SOURCES = {
    "SM_Drone_FlightWing": "Blender/FOB_Flight_wing.blend (script Blender/scripts/build_flight_wing.py)",
    "SM_Prop_FlightPusher": "Blender/FOB_Flight_wing.blend (script Blender/scripts/build_flight_wing.py)",
    "SM_Drone_FlightWing_Skids": "Blender/FOB_Flight_wing_skids.blend (script Blender/scripts/build_flight_wing_skids.py)",
    "SM_Drone_FlightWing_Cut": "script Blender/scripts/build_flight_wing.py --gt-surfaces (ailerons and ruddervators split for deflection, 2026-11-28)",
    "SM_Drone_FlightWing_AileronL": "script Blender/scripts/build_flight_wing.py --gt-surfaces (ailerons and ruddervators split for deflection, 2026-11-28)",
    "SM_Drone_FlightWing_AileronR": "script Blender/scripts/build_flight_wing.py --gt-surfaces (ailerons and ruddervators split for deflection, 2026-11-28)",
    "SM_Drone_FlightWing_RuddervatorL": "script Blender/scripts/build_flight_wing.py --gt-surfaces (ailerons and ruddervators split for deflection, 2026-11-28)",
    "SM_Drone_FlightWing_RuddervatorR": "script Blender/scripts/build_flight_wing.py --gt-surfaces (ailerons and ruddervators split for deflection, 2026-11-28)",
    "SM_Drone_FlightQuad": "Blender/FOB_Flight_quad.blend (script Blender/scripts/build_flight_quad.py)",
    "SM_Prop_FlightMini_CW": "Blender/FOB_Flight_quad.blend (script Blender/scripts/build_flight_quad.py)",
    "SM_Prop_FlightMini_CCW": "Blender/FOB_Flight_quad.blend (script Blender/scripts/build_flight_quad.py)",
    "SM_Drone_FlightJet": "Blender/FOB_Flight_jet.blend (script Blender/scripts/build_flight_jet.py)",
    "SM_Drone_FlightJet_Gear": "Blender/FOB_Flight_jet_gear.blend (script Blender/scripts/build_flight_jet_gear.py)",
    "SM_Drone_FlightJet_Cut": "script Blender/scripts/build_flight_jet.py --gt-surfaces (control surfaces split for deflection, 2026-11-28)",
    "SM_Drone_FlightJet_ElevonIL": "script Blender/scripts/build_flight_jet.py --gt-surfaces (control surfaces split for deflection, 2026-11-28)",
    "SM_Drone_FlightJet_ElevonIR": "script Blender/scripts/build_flight_jet.py --gt-surfaces (control surfaces split for deflection, 2026-11-28)",
    "SM_Drone_FlightJet_ElevonOL": "script Blender/scripts/build_flight_jet.py --gt-surfaces (control surfaces split for deflection, 2026-11-28)",
    "SM_Drone_FlightJet_ElevonOR": "script Blender/scripts/build_flight_jet.py --gt-surfaces (control surfaces split for deflection, 2026-11-28)",
    "SM_Drone_FlightJet_RudderL": "script Blender/scripts/build_flight_jet.py --gt-surfaces (control surfaces split for deflection, 2026-11-28)",
    "SM_Drone_FlightJet_RudderR": "script Blender/scripts/build_flight_jet.py --gt-surfaces (control surfaces split for deflection, 2026-11-28)",
    "SM_Drone_FriendlyISR": "built by Blender/scripts/build_drones.py (build_isr), into the master scene's prototype library; the .blend itself was not opened",
    "SM_Prop_Hex_CW": "built by Blender/scripts/build_drones.py (build_props), into the master scene's prototype library; the .blend itself was not opened",
    "SM_Prop_Hex_CCW": "built by Blender/scripts/build_drones.py (build_props), into the master scene's prototype library; the .blend itself was not opened",
}
TEXTURES = ["T_Carbon_D.png", "T_Carbon_N.png", "T_Carbon_ORM.png"]
PROVENANCE = (
    "Original, fictional, non-combat airframes built procedurally in Blender by this project's own scripts "
    "(Blender/scripts/build_flight_*.py and build_drones.py) for the FOB Overwatch demo. No third-party model, "
    "scan or purchased asset is used. They do not replicate any manufacturer's aircraft and carry no weapons, markings or text. "
    "The three carbon texture maps (colour, normal, ORM) are generated by the project's own texture scripts (Blender/textures/gen). "
    "Illustrative only: the aircraft are not real products."
)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def same(a, b):
    return os.path.exists(b) and os.path.getsize(a) == os.path.getsize(b) and sha256(a) == sha256(b)


def rel(path):
    return os.path.relpath(path, REPO)


def main(argv):
    check = "--check" in argv
    exp = os.path.join(REPO, "Export")
    problems = []
    entries = []
    metas = {}
    protos = json.load(open(os.path.join(exp, "protos.json")))
    materials = json.load(open(os.path.join(exp, "materials.json")))

    def copy(src, dst, kind, name, extra=None):
        if not os.path.exists(src):
            problems.append("missing source " + rel(src))
            return
        ok = same(src, dst)
        if not ok:
            if check:
                problems.append("not copied or different: " + rel(dst))
            else:
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                tmp = dst + ".part"
                shutil.copyfile(src, tmp)
                os.replace(tmp, dst)
                if not same(src, dst):
                    problems.append("copy verify failed: " + rel(dst))
        entry = {
            "kind": kind, "name": name, "source": rel(src), "source_bytes": os.path.getsize(src), "source_sha256": sha256(src),
            "copy": rel(dst) if os.path.exists(dst) else None,
            "copy_sha256": sha256(dst) if os.path.exists(dst) else None,
        }
        if extra:
            entry.update(extra)
        entries.append(entry)

    for name, origin in MESHES.items():
        if origin == "flight":
            meta = json.load(open(os.path.join(exp, "flight", name + ".json")))
        else:
            meta = protos[name]
        metas[name] = {k: meta.get(k) for k in ("slots", "tris", "bmin", "bmax", "glass", "masked", "sockets", "dims") if k in meta}
        extra = {"tris": meta.get("tris"), "bounds_m": [meta.get("bmin"), meta.get("bmax")], "authored_in": BLEND_SOURCES[name]}
        copy(os.path.join(exp, "meshes", name + ".glb"), os.path.join(DEST, "glb", name + ".glb"), "mesh", name, extra)

    slots = sorted({s for m in metas.values() for s in m["slots"] if s})
    used = {}
    for s in slots:
        spec = materials.get(s)
        if spec is None:
            problems.append("material slot without parameters in Export/materials.json: " + s)
            continue
        spec = json.loads(json.dumps(spec))
        for k, p in (spec.get("tex") or {}).items():
            spec["tex"][k] = "textures/" + os.path.basename(p)
        used[s] = spec
    for t in TEXTURES:
        copy(os.path.join(REPO, "Blender", "textures", "gen", t), os.path.join(DEST, "textures", t), "texture", t)

    if not check:
        os.makedirs(DEST, exist_ok=True)
        with open(os.path.join(DEST, "aircraft_meshes.json"), "w") as f:
            json.dump({"schema": "groundtruth.aircraft_meshes/1", "meshes": metas}, f, indent=1, sort_keys=True)
        with open(os.path.join(DEST, "aircraft_materials.json"), "w") as f:
            json.dump({"schema": "groundtruth.aircraft_materials/1", "materials": used}, f, indent=1, sort_keys=True)
        with open(MANIFEST, "w") as f:
            json.dump({"schema": "groundtruth.aircraft_assets_manifest/1", "tool": "Unreal/GroundTruth/Scripts/aircraft_prepare_source.py",
                       "provenance": PROVENANCE, "old_unreal_project_read": False, "files": entries}, f, indent=1)
    print("meshes %d, textures %d, material slots %d, entries %d" % (len(MESHES), len(TEXTURES), len(used), len(entries)))
    for p in problems:
        print("PROBLEM:", p)
    print("RESULT", "FAIL" if problems else "OK")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
