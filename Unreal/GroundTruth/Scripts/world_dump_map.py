"""Dump what a built map contains, with no viewport (Glass Canyon, 2026-11-29). Run INSIDE the editor, for example

  windows\\Run-EditorScript.ps1 -Cmd -NoStylus -Script Unreal\\GroundTruth\\Scripts\\world_dump_map.py -ScriptArgs "--map /Game/GroundTruth/Maps/GT_Lantern_Manhattan_OSM --quit"

(the arguments may also come from GT_WORLD_ARGS). Loads the map and writes Saved/GroundTruth/world/dump_<map>.json: for every actor its label, class, tags, location in
centimetres, bounds, and for static mesh actors the mesh asset and the material in each slot; for tilesets the ion asset id, the tileset material and the overlay count.
Nothing is modified or saved.
"""
import json
import os
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)


def vec(v):
    return [round(float(v.x), 1), round(float(v.y), 1), round(float(v.z), 1)]


def describe(unreal, actor):
    row = {"label": actor.get_actor_label(), "class": actor.get_class().get_name(), "tags": sorted(str(t) for t in actor.tags), "location_cm": vec(actor.get_actor_location())}
    try:
        origin, extent = actor.get_actor_bounds(False)
        row["bounds_origin_cm"] = vec(origin)
        row["bounds_extent_cm"] = vec(extent)
    except Exception:  # noqa: BLE001
        pass
    if isinstance(actor, unreal.StaticMeshActor):
        comp = actor.get_editor_property("static_mesh_component")
        row["mesh"] = comp.static_mesh.get_path_name() if comp and comp.static_mesh else None
        row["materials"] = [m.get_path_name() if m else None for m in comp.get_materials()] if comp else []
        row["visible"] = bool(comp.is_visible()) if comp else None
    if actor.get_class().get_name() == "Cesium3DTileset":
        for prop in ("ion_asset_id", "maximum_screen_space_error", "create_physics_meshes"):
            try:
                row[prop] = actor.get_editor_property(prop)
            except Exception:  # noqa: BLE001
                pass
        try:
            mat = actor.get_editor_property("material")
            row["tileset_material"] = mat.get_path_name() if mat else None
        except Exception:  # noqa: BLE001
            pass
        try:
            row["overlays"] = len(actor.get_components_by_class(unreal.CesiumRasterOverlay))
        except Exception:  # noqa: BLE001
            pass
    return row


def main(argv=None):
    import unreal
    import world_common as wc
    args = list(sys.argv[1:] if argv is None else argv)
    if not args and os.environ.get("GT_WORLD_ARGS"):
        args = os.environ["GT_WORLD_ARGS"].split()
    path = args[args.index("--map") + 1] if "--map" in args else None
    ok = False
    try:
        if not path:
            raise RuntimeError("--map /Game/... is required")
        levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
        if not levels.load_level(path):
            raise RuntimeError("could not load " + path)
        actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
        rows = [describe(unreal, a) for a in actors]
        rows.sort(key=lambda r: (r["class"], r["label"]))
        summary = {}
        for r in rows:
            summary[r["class"]] = summary.get(r["class"], 0) + 1
        wc.write_result("dump_" + path.rsplit("/", 1)[-1], {"ok": True, "map": path, "actor_count": len(rows), "classes": summary, "actors": rows})
        ok = True
    except Exception as exc:  # noqa: BLE001
        import traceback
        wc.error(str(exc))
        wc.error(traceback.format_exc())
        wc.write_result("dump_failed", {"ok": False, "error": str(exc)})
    wc.log("DONE", "ALL OK" if ok else "FAILED")
    if "--quit" in args:
        wc.quit_editor()
    return 0 if ok else 1


if __name__ == "__main__":
    main()
