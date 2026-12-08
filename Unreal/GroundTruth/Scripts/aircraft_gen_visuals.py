#!/usr/bin/env python3
"""Ground Truth (gt-assets): write Content/GroundTruthData/Aircraft/aircraft_visuals.json.

The rotor placements (location, orientation, spin sign) are READ from the old project's authored assembly files, which are only read,
never written: Unreal/DroneProtectFOB/Content/FOBData/flight_drones.json (MOTH, PETREL, HALCYON) and drone_prototypes.json (LANTERN's
mesh SM_Drone_FriendlyISR). Mesh object paths are mapped to /Game/GroundTruth/Aircraft/Meshes. Body and ground-part sizes come from
ArtSource/Aircraft/aircraft_meshes.json (the Blender export bounds).

  python3 -B Scripts/aircraft_gen_visuals.py            write the file
  python3 -B Scripts/aircraft_gen_visuals.py --check    exit 1 if the file on disk differs from what would be written

The display prop speeds are illustrative screen speeds, not rotor speeds of any real aircraft.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
GT = os.path.dirname(HERE)
REPO = os.path.dirname(os.path.dirname(GT))
OLD = os.path.join(REPO, "Unreal", "DroneProtectFOB", "Content", "FOBData")
OUT = os.path.join(GT, "Content", "GroundTruthData", "Aircraft", "aircraft_visuals.json")
MESH_DIR = "/Game/GroundTruth/Aircraft/Meshes"


def obj(name):
    # Interchange puts each glb in its own folder, the mesh itself under StaticMeshes/ (verified by the import log, 2026-11-09).
    return "%s/%s/StaticMeshes/%s.%s" % (MESH_DIR, name, name, name)


def mesh_size(meshes, name):
    m = meshes[name]
    b0, b1 = m["bmin"], m["bmax"]
    return [round(b1[i] - b0[i], 4) for i in range(3)]


def rotors_from(old, key):
    out = []
    for r in old[key]["rotors"]:
        name = r["mesh"].split("/")[-1].split(".")[0]
        out.append({
            "mesh": obj(name),
            "location_cm": [round(v, 4) for v in r["location_cm"]],
            "rotation_xyzw": [round(v, 9) + 0.0 for v in r["rotation_xyzw"]],
            "spin": int(r["spin"]),
        })
    return out


def surfaces_from(meshes, prefix, specs):
    """Moving control surfaces (2026-11-28): one mesh each, cut by the Blender build script with --gt-surfaces, its hinge line from the mesh's
    hinge_a/hinge_b sockets (Blender metres, +Y left) turned into Unreal cm (Y right). The two points are ordered so that a positive turn about
    A -> B (FQuat(Axis, +Angle)) is trailing edge up for an elevon (axis Y > 0) or trailing edge right for a rudder (axis Z < 0)."""
    out = []
    for suffix, kind, gains in specs:
        name = prefix + suffix
        s = meshes[name]["sockets"]
        a = [round(s["hinge_a"][0] * 100, 2), round(-s["hinge_a"][1] * 100, 2), round(s["hinge_a"][2] * 100, 2)]
        b = [round(s["hinge_b"][0] * 100, 2), round(-s["hinge_b"][1] * 100, 2), round(s["hinge_b"][2] * 100, 2)]
        flip = (b[1] - a[1] < 0) if kind == "elevon" else (b[2] - a[2] > 0)
        if flip:
            a, b = b, a
        e = {"mesh": obj(name), "location_cm": [0, 0, 0], "hinge_a_cm": a, "hinge_b_cm": b}
        e.update(gains)
        out.append(e)
    return out


def build():
    flight = json.load(open(os.path.join(OLD, "flight_drones.json")))
    protos = json.load(open(os.path.join(OLD, "drone_prototypes.json")))
    meshes = json.load(open(os.path.join(GT, "ArtSource", "Aircraft", "aircraft_meshes.json")))["meshes"]

    def entry(src, key, rotors, spin, note, ground=None, source_old=None):
        size = mesh_size(meshes, src)
        e = {
            "source_model": src,
            "note": note,
            "visual_scale": 1.0,
            "length_m": size[0],
            "span_m": size[1],
            "body": {"mesh": obj(src), "location_cm": [0, 0, 0]},
        }
        if rotors:
            e["rotors"] = rotors
            e["prop_spin"] = spin
        if ground:
            e["ground_parts"] = [{"mesh": obj(g), "location_cm": [0, 0, 0]} for g in ground]
        return e

    aircraft = {
        "PETREL": entry(
            "SM_Drone_FlightWing", None, rotors_from(flight, "SM_Drone_FlightWing"),
            {"idle_rpm": 240, "max_rpm": 660, "blades": 2, "spool_seconds": 0.25, "exponent": 1.0},
            "Fixed-wing survey drone, 2.39 m span, pusher prop. The authored FOB flight model, with its two ailerons and two V-tail ruddervators "
            "cut out as moving surfaces (build_flight_wing.py --gt-surfaces); the uncut model is the fallback.",
            ground=["SM_Drone_FlightWing_Skids"]),
        "LANTERN": entry(
            "SM_Drone_FriendlyISR", None, rotors_from(protos, "SM_Drone_FriendlyISR"),
            {"idle_rpm": 150, "max_rpm": 560, "blades": 2, "spool_seconds": 0.4, "exponent": 1.0},
            "Six-rotor survey hexacopter (the FOB prototype SM_Drone_FriendlyISR, six SM_Prop_Hex props). It is a true hex, not a quad. "
            "It is the older prototype model, not one of the later authored flight set; it has no skids or landing gear."),
        "HALCYON": entry(
            "SM_Drone_FlightJet", None, [], None,
            "Single-turbofan jet, about 9.1 m long. No propellers. The authored FOB flight model, with its four elevons and two rudders cut out "
            "as moving surfaces (build_flight_jet.py --gt-surfaces); the uncut model is the fallback.",
            ground=["SM_Drone_FlightJet_Gear"]),
        "MOTH": entry(
            "SM_Drone_FlightQuad", None, rotors_from(flight, "SM_Drone_FlightQuad"),
            {"idle_rpm": 180, "max_rpm": 450, "blades": 3, "spool_seconds": 0.2, "exponent": 1.0},
            "Palm-sized quadcopter, 0.30 m across the body. The spare aircraft. The authored FOB flight model, unchanged."),
    }
    # HALCYON control surfaces. L = port (Unreal Y < 0): roll right raises the starboard elevons and lowers the port ones. Both rudders turn together.
    elevon_r = {"pitch_deg": 14, "roll_deg": 16, "max_deg": 22}
    elevon_l = {"pitch_deg": 14, "roll_deg": -16, "max_deg": 22}
    rudder = {"yaw_deg": 18, "max_deg": 22}
    jet = aircraft["HALCYON"]
    jet["body_without_surfaces"] = dict(jet["body"])
    jet["body"] = {"mesh": obj("SM_Drone_FlightJet_Cut"), "location_cm": [0, 0, 0]}
    jet["surfaces"] = surfaces_from(meshes, "SM_Drone_FlightJet_", [
        ("ElevonIL", "elevon", elevon_l), ("ElevonOL", "elevon", elevon_l), ("ElevonIR", "elevon", elevon_r), ("ElevonOR", "elevon", elevon_r),
        ("RudderL", "rudder", rudder), ("RudderR", "rudder", rudder)])
    jet["surface_seconds"] = 0.08
    # PETREL: ailerons for roll; the V-tail ruddervators mix pitch (both together) and yaw (opposite). Ordered so +angle is trailing edge up;
    # yaw right swings both trailing edges to starboard, which is up on the port panel and down on the starboard one.
    wing = aircraft["PETREL"]
    wing["body_without_surfaces"] = dict(wing["body"])
    wing["body"] = {"mesh": obj("SM_Drone_FlightWing_Cut"), "location_cm": [0, 0, 0]}
    wing["surfaces"] = surfaces_from(meshes, "SM_Drone_FlightWing_", [
        ("AileronL", "elevon", {"roll_deg": -18, "max_deg": 22}), ("AileronR", "elevon", {"roll_deg": 18, "max_deg": 22}),
        ("RuddervatorL", "elevon", {"pitch_deg": 14, "yaw_deg": 12, "max_deg": 22}),
        ("RuddervatorR", "elevon", {"pitch_deg": 14, "yaw_deg": -12, "max_deg": 22})])
    wing["surface_seconds"] = 0.08
    return {
        "schema": "groundtruth.aircraft_visuals/1",
        "note": "Aircraft visuals as data. Fictional and illustrative; the prop speeds are display speeds, not rotor speeds of any real aircraft. "
                "Generated by Scripts/aircraft_gen_visuals.py from the FOB assembly files (read only). Locations are Unreal centimetres in the "
                "aircraft frame (X forward, Y right, Z up). Meshes are imported by Scripts/aircraft_import.py.",
        "aircraft": aircraft,
    }


def keep_hand_added(doc, path=None):
    """TERRAIN RUN ARCADE (2026-12-07): an aircraft that is in the file on disk but is not made here (WREN, the Cesium camera quad: its entry
    comes from Scripts/aircraft_prep_wren.py and its own model, not from the FOB assembly files) is carried over unchanged, after the
    generated ones, so a re-run never drops it and --check still passes."""
    path = path or OUT
    if os.path.exists(path):
        for name, entry in json.load(open(path)).get("aircraft", {}).items():
            doc["aircraft"].setdefault(name, entry)
    return doc


def main(argv):
    text = json.dumps(keep_hand_added(build()), indent=1) + "\n"
    if "--check" in argv:
        same = os.path.exists(OUT) and open(OUT).read() == text
        print("RESULT", "OK" if same else "FAIL (file differs)")
        return 0 if same else 1
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w") as f:
        f.write(text)
    print("wrote", OUT)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
