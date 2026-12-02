"""Schema and checks for Config/missions.json (WS4 gt-world). Standard library only; never imports `unreal`.

  python3 -B world_missions_schema.py                  # validate Config/missions.json (structure, consistency, file hashes)
  python3 -B world_missions_schema.py --no-hash        # skip hashing the baked files (fast)
  python3 -B world_missions_schema.py path/to/other.json
  python3 -B world_missions_schema.py --print-schema   # the JSON Schema (draft 2020-12 subset) as JSON

`SCHEMA` is a plain JSON Schema document. `validate_structure` is a small validator for exactly the keywords the schema uses
(type, required, properties, additionalProperties, items, enum, const, minimum, maximum, minItems, maxItems, pattern), so
the check runs in the editor's Python where `jsonschema` is not installed; the unit tests cross-check it against `jsonschema`
when that package is available. `validate_semantics` adds what a schema cannot say: unique ids, consistency with the baked
floor headers, file hashes, points inside the box, the synthetic labelling, and that no credential-shaped value is present.
"""
import hashlib
import json
import math
import os
import re
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import world_geo as geo  # noqa: E402

PROJECT = os.path.dirname(HERE)
DEFAULT_PATH = os.path.join(PROJECT, "Config", "missions.json")

AIRCRAFT_IDS = ("LANTERN", "PETREL", "HALCYON", "MOTH")
SCHEMA_ID = "groundtruth.missions/1"

_NUM = {"type": "number"}
_POS = {"type": "number", "exclusiveMinimum": 0}
_STR = {"type": "string", "minLength": 1}
_BOOL = {"type": "boolean"}
_PAIR = {"type": "array", "items": _NUM, "minItems": 2, "maxItems": 2}
_LAT = {"type": "number", "minimum": -90, "maximum": 90}
_LON = {"type": "number", "minimum": -180, "maximum": 180}
_SHA = {"type": "string", "pattern": "^[0-9a-f]{64}$"}
_GAME_PATH = {"type": "string", "pattern": "^/Game/GroundTruth/Maps/[A-Za-z0-9_]+$"}


def _obj(props, required=None, extra=False):
    return {"type": "object", "properties": props, "required": list(props if required is None else required),
            "additionalProperties": extra}


_ENU_POINT = _obj({"enu_m": _PAIR, "ground_abs_m": _NUM})

MISSION_SCHEMA = _obj({
    "mission_id": {"type": "string", "pattern": "^[a-z][a-z0-9_]*$"},
    "aircraft_id": {"enum": list(AIRCRAFT_IDS)},
    "name": _STR,
    "synthetic": _BOOL,
    "status": {"enum": ["placeholder", "candidate", "real_first_pass", "chosen"]},
    "label": _STR,
    "map": _GAME_PATH,
    "map_google_variant": _GAME_PATH,
    "terrain_type": _STR,
    "attribution": _STR,
    "revision_note": _STR,
    "display_name": _STR,
    "pin_label": _STR,   # globe pin text (Choose); else display_name
    "hidden": {"const": True},
    "hidden_note": _STR,
    "lock": _obj({"seconds": {"type": "number", "exclusiveMinimum": 0, "maximum": 30}, "decay_per_second": {"type": "number", "minimum": 0, "maximum": 10}}),
    "terrain_source": _obj({"name": _STR, "ion_asset_id": {"const": 1}, "quantized_mesh_level": {"type": "integer", "minimum": 0, "maximum": 30},
                            "raster": _STR, "raster_sha256": _SHA, "vertical_datum": _STR, "verified_against_rendered_terrain": _STR}),
    "origin": _obj({"lat": _LAT, "lon": _LON, "height_m": _NUM, "confirmed": _BOOL, "place_note": _STR, "height_note": _STR}),
    "terrain_box": _obj({"size_m": _POS, "floor_cell_m": _POS, "mesh_cell_m": _POS, "lod1_cell_m": _POS}),
    "floor": _obj({
        "dir": _STR, "header": _STR, "floor_raster": _STR, "ground_raster": _STR, "mesh_lod0": _STR, "mesh_lod1": _STR,
        "content_hash": _SHA, "earth_radius_m": {"type": "number", "minimum": 1000000},
        "header_mesh_origin": _obj({"lat": _LAT, "lon": _LON, "height_m": _NUM}),
        "anchor": _obj({"lat": _LAT, "lon": _LON, "height_m": _NUM, "placement": {"enum": ["native", "rehosted"]}}),
        "floor_abs_min_m": _NUM, "floor_abs_max_m": _NUM,
        "corridor_file": {"type": "string", "pattern": "^[A-Za-z0-9_.-]+\\.json$"},
        "corridor_level_agl_m": _POS,
        "floor_display_cap_agl_m": _POS,   # optional, display only: draw the floor mesh at min(floor, ground + cap); see floor_display_mesh_files
        "gates_file": {"type": "string", "pattern": "^[A-Za-z0-9_.-]+\\.json$"},
        "shape": _obj({"bias_m": _NUM, "min_agl_m": _POS, "gate_clearance_m": _NUM, "gate_reach_m": _POS, "note": _STR,
                       "caps": {"type": "array", "maxItems": 6, "items": _obj({"s0_m": _NUM, "s1_m": _NUM, "agl_m": _POS, "half_width_m": _POS, "ramp_m": _POS},
                                                                           required=["s0_m", "s1_m", "agl_m"])}}, required=[]),
    }),
    "radar": _obj({"enu_m": _PAIR, "antenna_height_m": _POS, "ground_abs_m": _NUM, "antenna_abs_m": _NUM, "max_range_m": _POS}, required=["enu_m", "antenna_height_m", "ground_abs_m", "antenna_abs_m"]),
    "start": _obj({"enu_m": _PAIR, "ground_abs_m": _NUM, "heading_deg": {"type": "number", "minimum": 0, "maximum": 360},
                   "agl_m": _POS, "agl_note": _STR}),
    "goal": _obj({"enu_m": _PAIR, "ground_abs_m": _NUM, "radius_m": _POS, "radius_note": _STR}),
    "route_enu_m": {"type": "array", "items": _PAIR, "minItems": 2},
    "route_length_m": _POS,
    "relay": _obj({"enu_m": _PAIR, "ground_abs_m": _NUM, "site_note": _STR,
                   "prewarm": _obj({"trigger_distance_m": _POS, "measured": _BOOL, "basis": _STR})}),
    "par_seconds": _POS,
    "par_note": _STR,
    "run_limit_s": _POS,
    "leaderboard_id": {"type": "string", "pattern": "^[a-z0-9][a-z0-9-]*$"},
    "picture": _obj({"source": {"enum": ["cesium_world_terrain_imagery", "google_3d_tiles"]},
                     "imagery_source": {"enum": ["bing_aerial", "sentinel2"]}, "google_3d_tiles": _BOOL, "note": _STR}),
    "lighting": _obj({"time_zone": _NUM, "solar_time": {"type": "number", "minimum": 0, "maximum": 24},
                      "day": {"type": "integer", "minimum": 1, "maximum": 31}, "month": {"type": "integer", "minimum": 1, "maximum": 12},
                      "year": {"type": "integer", "minimum": 2000, "maximum": 2100}, "use_daylight_saving_time": _BOOL,
                      # optional per-mission volumetric cloud layer (GTGreyboxMission.h; 2026-11-28, Lauterbrunnen)
                      "clouds_bottom_km": {"type": "number", "minimum": 0, "maximum": 20},
                      "clouds_height_km": {"type": "number", "minimum": 0.2, "maximum": 10},
                      # optional height at which the map's baked exponential height fog has its authored density (GTGreyboxMission.h; WINDOWS-FIX 2026-11-29)
                      "fog_ref_height_m": {"type": "number", "minimum": -500, "maximum": 9000}},
                     required=["time_zone", "solar_time", "day", "month", "year", "use_daylight_saving_time"]),
    "route_facts": _obj({"source": _STR, "crest_m": {"type": "number", "minimum": 0}, "drop_m": {"type": "number", "minimum": 0},
                         "exposed_stretches": {"type": "integer", "minimum": 0}, "exposed_note": _STR, "bends": {"type": "integer", "minimum": 0},
                         "bends_source": _STR}, required=["source", "crest_m", "drop_m", "exposed_stretches"]),
    "alignment_check": _obj({"tolerance_m": _POS, "point_count": {"type": "integer", "minimum": 5, "maximum": 5},
                             "expected_to_match_rendered_terrain": _BOOL, "note": _STR}),
}, required=None)
# revision_note and lock are optional; attribution and terrain_source are required only for real (non-synthetic) missions, which the semantic checks enforce.
MISSION_SCHEMA["required"] = [k for k in MISSION_SCHEMA["required"] if k not in ("attribution", "terrain_source", "revision_note", "lock", "display_name", "pin_label", "hidden", "hidden_note", "route_facts")]
# floor.corridor_file and floor.corridor_level_agl_m are optional (a canyon mission with a gt-radar corridor file has them).
MISSION_SCHEMA["properties"]["floor"]["required"] = [k for k in MISSION_SCHEMA["properties"]["floor"]["required"] if k not in ("corridor_file", "corridor_level_agl_m", "gates_file", "shape", "floor_display_cap_agl_m")]

SCHEMA = {
    "$schema": "https://json-schema.org/draft/2020-12/schema",
    "title": "Ground Truth missions (WS4)",
    **_obj({
        "schema": {"const": SCHEMA_ID},
        "label": _STR,
        "generated_by": _STR,
        "frame": {"type": "object", "additionalProperties": _STR, "required": ["enu", "heights", "frame_up", "placement", "unreal"]},
        "defaults": _obj({
            "map_dir": {"type": "string", "pattern": "^/Game/GroundTruth/Maps$"},
            "game_mode_class": _STR,
            "game_mode_note": _STR,
            "terrain": _obj({"name": _STR, "ion_asset_id": {"const": 1}, "max_screen_space_error": _POS,
                             "create_physics_meshes": _BOOL, "note": _STR}),
            "imagery": _obj({"source": {"enum": ["bing_aerial", "sentinel2"]}, "ion_asset_id": {"type": "integer", "minimum": 1},
                             "alternatives": _obj({"sentinel2": _obj({"ion_asset_id": {"type": "integer", "minimum": 1}})}),
                             "note": _STR}),
            "google_3d_tiles": _obj({"ion_asset_id": {"const": 2275207}, "role": {"const": "picture_only"},
                                     "default_enabled": {"const": False},
                                     "uses_for_floor_flight_altitude_collision": {"const": False}, "note": _STR}),
            "credential_source": _STR,
            "route_claims": _obj({"crest_min_m": _POS, "drop_min_m": _POS, "bends_min": {"type": "integer", "minimum": 1},
                                  "exposed_stretches_min": {"type": "integer", "minimum": 1}, "gates_min": {"type": "integer", "minimum": 1}, "note": _STR}),
        }),
        "missions": {"type": "array", "items": MISSION_SCHEMA, "minItems": 1},
    }),
}


# --------------------------------------------------------------------------- tiny validator for the keywords used above

def _type_ok(value, name):
    if name == "object":
        return isinstance(value, dict)
    if name == "array":
        return isinstance(value, list)
    if name == "string":
        return isinstance(value, str)
    if name == "boolean":
        return isinstance(value, bool)
    if name == "integer":
        return isinstance(value, int) and not isinstance(value, bool)
    if name == "number":
        return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value)
    return False


def validate_structure(value, schema, path="$"):
    """Returns a list of error strings (empty when valid)."""
    errors = []
    if "const" in schema and (value != schema["const"] or type(value) is not type(schema["const"])):
        errors.append("%s: expected %r" % (path, schema["const"]))
        return errors
    if "enum" in schema and value not in schema["enum"]:
        errors.append("%s: %r is not one of %s" % (path, value, schema["enum"]))
        return errors
    if "type" in schema and not _type_ok(value, schema["type"]):
        errors.append("%s: expected %s, got %s" % (path, schema["type"], type(value).__name__))
        return errors
    if isinstance(value, str):
        if len(value) < schema.get("minLength", 0):
            errors.append("%s: empty string" % path)
        if "pattern" in schema and not re.search(schema["pattern"], value):
            errors.append("%s: %r does not match %s" % (path, value, schema["pattern"]))
    if isinstance(value, (int, float)) and not isinstance(value, bool):
        if "minimum" in schema and value < schema["minimum"]:
            errors.append("%s: %s is below %s" % (path, value, schema["minimum"]))
        if "exclusiveMinimum" in schema and value <= schema["exclusiveMinimum"]:
            errors.append("%s: %s must be greater than %s" % (path, value, schema["exclusiveMinimum"]))
        if "maximum" in schema and value > schema["maximum"]:
            errors.append("%s: %s is above %s" % (path, value, schema["maximum"]))
    if isinstance(value, list):
        if len(value) < schema.get("minItems", 0):
            errors.append("%s: needs at least %d items" % (path, schema["minItems"]))
        if "maxItems" in schema and len(value) > schema["maxItems"]:
            errors.append("%s: at most %d items" % (path, schema["maxItems"]))
        if "items" in schema:
            for index, item in enumerate(value):
                errors.extend(validate_structure(item, schema["items"], "%s[%d]" % (path, index)))
    if isinstance(value, dict):
        for key in schema.get("required", []):
            if key not in value:
                errors.append("%s: missing required key %r" % (path, key))
        props = schema.get("properties", {})
        extra = schema.get("additionalProperties", True)
        for key, item in value.items():
            if key in props:
                errors.extend(validate_structure(item, props[key], "%s.%s" % (path, key)))
            elif extra is False:
                errors.append("%s: unexpected key %r" % (path, key))
            elif isinstance(extra, dict):
                errors.extend(validate_structure(item, extra, "%s.%s" % (path, key)))
    return errors


# --------------------------------------------------------------------------- credential hygiene

_JWT = re.compile(r"eyJ[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}")
_BEARER = re.compile(r"\bbearer\s+[A-Za-z0-9._-]{12,}", re.IGNORECASE)
_SECRET_KEY = re.compile(r"(token|secret|passw|api[_-]?key|credential(?!_source))", re.IGNORECASE)


def find_credential_shapes(value, path="$"):
    """Flags JWT-shaped or bearer-shaped strings and any key that names a secret. Never returns the offending value."""
    found = []
    if isinstance(value, dict):
        for key, item in value.items():
            if _SECRET_KEY.search(key):
                found.append("%s.%s: key name looks like a credential field" % (path, key))
            found.extend(find_credential_shapes(item, "%s.%s" % (path, key)))
    elif isinstance(value, list):
        for index, item in enumerate(value):
            found.extend(find_credential_shapes(item, "%s[%d]" % (path, index)))
    elif isinstance(value, str):
        if _JWT.search(value) or _BEARER.search(value):
            found.append("%s: string looks like a credential (value not shown)" % path)
    return found


# --------------------------------------------------------------------------- semantics

def _sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def _close(a, b, tol):
    return abs(a - b) <= tol


def validate_semantics(doc, project=PROJECT, check_files=True, check_hashes=True):
    errors = []
    missions = doc.get("missions", [])
    # One synthetic mission per aircraft. Several real missions per aircraft are allowed (revisions): the greybox flies the FIRST real one in
    # the file, so a revision that replaces another is listed before it.
    seen = {"mission_id": set(), "aircraft_id/synthetic": set(), "leaderboard_id": set(), "map": set()}
    for mission in missions:
        mid = mission.get("mission_id", "?")
        where = "mission %s" % mid
        for key in seen:
            value = (mission.get("aircraft_id"), bool(mission.get("synthetic"))) if key == "aircraft_id/synthetic" else mission.get(key)
            if key == "aircraft_id/synthetic" and value[1] is False:
                continue
            if value in seen[key]:
                errors.append("%s: duplicate %s %r" % (where, key, value))
            seen[key].add(value)
        if mission.get("map") == mission.get("map_google_variant"):
            errors.append("%s: map and map_google_variant are the same asset" % where)

        # Labelling and honesty
        label = mission.get("label", "")
        if mission.get("synthetic") is True:
            for word in ("SYNTHETIC", "ILLUSTRATIVE"):
                if word not in label.upper():
                    errors.append("%s: a synthetic mission's label must say %s" % (where, word))
            if mission.get("origin", {}).get("confirmed") is True:
                errors.append("%s: a synthetic mission cannot have a confirmed origin" % where)
            if mission.get("status") == "chosen":
                errors.append("%s: a synthetic mission cannot have status 'chosen'" % where)
            if mission.get("alignment_check", {}).get("expected_to_match_rendered_terrain") is not False:
                errors.append("%s: synthetic terrain cannot be expected to match the rendered terrain" % where)
        else:
            confirmed = mission.get("origin", {}).get("confirmed") is True
            if mission.get("status") == "placeholder":
                errors.append("%s: a non-synthetic mission cannot have status 'placeholder'" % where)
            if not confirmed and mission.get("status") not in ("real_first_pass", "candidate"):
                errors.append("%s: a real mission needs origin.confirmed = true unless its status is real_first_pass or candidate (location review not finished)" % where)
            if mission.get("status") == "chosen" and not confirmed:
                errors.append("%s: status 'chosen' needs origin.confirmed = true" % where)
            for word in ("FICTIONAL", "ILLUSTRATIVE"):
                if word not in label.upper():
                    errors.append("%s: a real mission's label must still say %s (the radar and mission are fictional)" % (where, word))
            if not mission.get("attribution"):
                errors.append("%s: a real mission needs the terrain credit in `attribution` (it must stay on screen)" % where)
            if "terrain_source" not in mission:
                errors.append("%s: a real mission needs `terrain_source`" % where)
            if mission.get("floor", {}).get("anchor", {}).get("placement") != "native":
                errors.append("%s: a real mission's floor must use native placement" % where)
        if mission.get("hidden") and not mission.get("hidden_note"):
            errors.append("%s: a hidden mission needs a hidden_note that says what superseded it" % where)
        if ("corridor_file" in mission.get("floor", {})) != ("corridor_level_agl_m" in mission.get("floor", {})):
            errors.append("%s: floor.corridor_file and floor.corridor_level_agl_m go together" % where)
        picture = mission.get("picture", {})
        if picture.get("google_3d_tiles") and picture.get("source") != "google_3d_tiles":
            errors.append("%s: picture.google_3d_tiles is on but picture.source is not google_3d_tiles" % where)

        # Geometry
        box = mission.get("terrain_box", {}).get("size_m")
        if box:
            half = box / 2.0
            names = {"radar": mission.get("radar", {}).get("enu_m"), "start": mission.get("start", {}).get("enu_m"),
                     "goal": mission.get("goal", {}).get("enu_m"), "relay": mission.get("relay", {}).get("enu_m")}
            for name, enu in names.items():
                if enu and (abs(enu[0]) > half or abs(enu[1]) > half):
                    errors.append("%s: %s %s is outside the %.0f m terrain box" % (where, name, enu, box))
            for index, enu in enumerate(mission.get("route_enu_m", [])):
                if abs(enu[0]) > half or abs(enu[1]) > half:
                    errors.append("%s: route point %d %s is outside the terrain box" % (where, index, enu))
        route = mission.get("route_enu_m", [])
        if len(route) >= 2:
            length = geo.route_length_m(route)
            if abs(length - mission.get("route_length_m", 0.0)) > max(1.0, 0.005 * length):
                errors.append("%s: route_length_m %.1f does not match the polyline length %.1f" % (where, mission.get("route_length_m", 0.0), length))
            if route[0] != mission.get("start", {}).get("enu_m"):
                errors.append("%s: start.enu_m is not the first route point" % where)
            if route[-1] != mission.get("goal", {}).get("enu_m"):
                errors.append("%s: goal.enu_m is not the last route point" % where)
            heading = geo.heading_deg_from_vector(route[1][0] - route[0][0], route[1][1] - route[0][1])
            diff = abs((heading - mission.get("start", {}).get("heading_deg", heading) + 180.0) % 360.0 - 180.0)
            if diff > 0.2:
                errors.append("%s: start.heading_deg is %.1f degrees off the first route segment" % (where, diff))
        floor = mission.get("floor", {})
        anchor, header_origin = floor.get("anchor", {}), floor.get("header_mesh_origin", {})
        origin = mission.get("origin", {})
        if anchor.get("placement") == "native":
            for key in ("lat", "lon", "height_m"):
                if key in anchor and key in header_origin and not _close(anchor[key], header_origin[key], 1e-9):
                    errors.append("%s: native floor placement needs anchor.%s == header_mesh_origin.%s" % (where, key, key))
        elif anchor.get("placement") == "rehosted":
            if mission.get("synthetic") is not True:
                errors.append("%s: only a synthetic floor may be rehosted" % where)
        if anchor and origin and (not _close(anchor.get("lat", 0), origin.get("lat", 0), 1e-9)
                                  or not _close(anchor.get("lon", 0), origin.get("lon", 0), 1e-9)):
            errors.append("%s: floor.anchor and origin must share latitude and longitude (the georeference origin is the floor anchor)" % where)
        if mission.get("run_limit_s", 150.0) < mission.get("par_seconds", 0.0):
            errors.append("%s: par_seconds exceeds run_limit_s" % where)

        # Files and the header they came from
        if not check_files:
            continue
        folder = os.path.join(project, floor.get("dir", ""))
        header_path = os.path.join(folder, floor.get("header", ""))
        if "floor_display_cap_agl_m" in floor:
            for lod in (0, 1):
                dpath = os.path.join(folder, "%s_floor_display_lod%d.glb" % (mid, lod))
                if not os.path.isfile(dpath):
                    errors.append("%s: floor.floor_display_cap_agl_m is set but the display mesh is missing: %s" % (where, dpath))
        if not os.path.isfile(header_path):
            errors.append("%s: floor header missing: %s" % (where, header_path))
            continue
        with open(header_path, "r") as handle:
            header = json.load(handle)
        if header.get("aircraft_id") != mission.get("aircraft_id"):
            errors.append("%s: floor header is for aircraft %s" % (where, header.get("aircraft_id")))
        if header.get("content_hash") != floor.get("content_hash"):
            errors.append("%s: floor.content_hash differs from the floor header (the floor was re-baked; regenerate missions.json)" % where)
        if header.get("mission_id") != mid:
            errors.append("%s: floor header mission_id is %s" % (where, header.get("mission_id")))
        hm = header.get("mesh_origin", {})
        for key in ("lat", "lon", "height_m"):
            if not _close(hm.get(key, 1e99), header_origin.get(key, -1e99), 1e-6):
                errors.append("%s: floor.header_mesh_origin.%s differs from the floor header" % (where, key))
        if not _close(header.get("grid", {}).get("requested_box_m", -1), mission.get("terrain_box", {}).get("size_m", -2), 1e-6):
            errors.append("%s: terrain_box.size_m differs from the floor header" % where)
        if not _close(header.get("curvature", {}).get("earth_radius_m", -1), floor.get("earth_radius_m", -2), 1e-6):
            errors.append("%s: floor.earth_radius_m differs from the floor header" % where)
        radar = header.get("radar", {})
        renu = radar.get("enu_from_mesh_origin_m", [1e99, 1e99])
        menu = mission.get("radar", {}).get("enu_m", [-1e99, -1e99])
        if not (_close(renu[0], menu[0], 0.06) and _close(renu[1], menu[1], 0.06)):
            errors.append("%s: radar.enu_m %s differs from the floor header %s" % (where, menu, renu))
        stats = header.get("stats", {}).get("floor_abs_m", {})
        if not (_close(stats.get("min", 1e99), floor.get("floor_abs_min_m", -1e99), 1e-6)
                and _close(stats.get("max", 1e99), floor.get("floor_abs_max_m", -1e99), 1e-6)):
            errors.append("%s: floor_abs_min_m/max_m differ from the floor header stats" % where)
        files = {"floor": floor.get("floor_raster"), "ground": floor.get("ground_raster"),
                 "mesh_lod0": floor.get("mesh_lod0"), "mesh_lod1": floor.get("mesh_lod1")}
        for key, name in files.items():
            path = os.path.join(folder, name or "")
            if not os.path.isfile(path):
                errors.append("%s: missing baked file %s" % (where, path))
            elif check_hashes and _sha256(path) != header.get("files_sha256", {}).get(key):
                errors.append("%s: %s does not match the SHA-256 in the floor header" % (where, name))
        if "gates_file" in floor and not os.path.isfile(os.path.join(folder, floor["gates_file"])):
            errors.append("%s: missing gates file %s" % (where, os.path.join(folder, floor["gates_file"])))
        if "corridor_file" in floor:
            corridor_path = os.path.join(folder, floor["corridor_file"])
            if not os.path.isfile(corridor_path):
                errors.append("%s: missing corridor file %s" % (where, corridor_path))
            else:
                if header.get("files", {}).get("corridor") != floor["corridor_file"]:
                    errors.append("%s: floor.corridor_file differs from the floor header's files.corridor" % where)
                if check_hashes and _sha256(corridor_path) != header.get("files_sha256", {}).get("corridor"):
                    errors.append("%s: %s does not match the SHA-256 in the floor header" % (where, floor["corridor_file"]))
                with open(corridor_path, "r") as handle:
                    corridor = json.load(handle)
                if corridor.get("schema") != "groundtruth.corridor/1" or corridor.get("mission_id") != mid:
                    errors.append("%s: the corridor file is not groundtruth.corridor/1 for this mission" % where)
                levels = [level.get("agl_m") for level in corridor.get("levels", [])]
                if floor.get("corridor_level_agl_m") not in levels:
                    errors.append("%s: floor.corridor_level_agl_m %s is not one of the corridor file's levels %s" % (where, floor.get("corridor_level_agl_m"), levels))
        ground_path = os.path.join(folder, files["ground"] or "")
        if os.path.isfile(ground_path):
            grid = geo.HeightGrid.from_file(ground_path)
            frame = geo.EnuFrame(hm.get("lat", 0), hm.get("lon", 0), hm.get("height_m", 0))
            for name in ("radar", "start", "goal", "relay"):
                item = mission.get(name, {})
                if "enu_m" not in item or "ground_abs_m" not in item:
                    continue
                lat, lon, _ = frame.enu_to_llh(item["enu_m"][0], item["enu_m"][1], 0.0)
                value = grid.sample(lon, lat)
                if value is None:
                    errors.append("%s: %s is outside the ground raster" % (where, name))
                elif not _close(value, item["ground_abs_m"], 0.6):
                    errors.append("%s: %s.ground_abs_m %.2f differs from the ground raster %.2f" % (where, name, item["ground_abs_m"], value))
    # Document-level
    if missions and all(m.get("hidden") for m in missions):
        errors.append("every mission is hidden: nothing could be offered")
    defaults = doc.get("defaults", {})
    if defaults.get("google_3d_tiles", {}).get("uses_for_floor_flight_altitude_collision") is not False:
        errors.append("defaults.google_3d_tiles must declare it is never used for floor, flight, altitude or collision")
    errors.extend(find_credential_shapes(doc))
    return errors


def validate_document(doc, project=PROJECT, check_files=True, check_hashes=True):
    errors = validate_structure(doc, SCHEMA)
    if errors:
        return errors            # semantics assume the structure
    return validate_semantics(doc, project, check_files, check_hashes)


def load_missions(path=DEFAULT_PATH):
    with open(path, "r") as handle:
        return json.load(handle)


def main(argv=None):
    argv = list(sys.argv[1:] if argv is None else argv)
    if "--print-schema" in argv:
        print(json.dumps(SCHEMA, indent=1))
        return 0
    check_hashes = "--no-hash" not in argv
    paths = [a for a in argv if not a.startswith("--")] or [DEFAULT_PATH]
    status = 0
    for path in paths:
        try:
            doc = load_missions(path)
        except (OSError, ValueError) as error:
            print("FAIL %s: cannot load: %s" % (path, error))
            status = 1
            continue
        errors = validate_document(doc, check_hashes=check_hashes)
        if errors:
            status = 1
            print("FAIL %s: %d problem(s)" % (path, len(errors)))
            for line in errors:
                print("  - " + line)
        else:
            names = ", ".join("%s (%s)" % (m["aircraft_id"], m["mission_id"]) for m in doc["missions"])
            print("OK %s: %d mission(s): %s; hashes %s" % (path, len(doc["missions"]), names, "checked" if check_hashes else "skipped"))
    return status


if __name__ == "__main__":
    sys.exit(main())
