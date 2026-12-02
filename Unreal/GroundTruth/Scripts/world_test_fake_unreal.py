"""A small FAKE `unreal` module for exercising the Python control flow of the world scripts without an editor (WS4 gt-world).

It proves only that the scripts' own logic runs (names, arguments, branching, the data they compute and the guards they apply). It proves
NOTHING about whether the real Unreal API accepts these calls: every property name, enum and method here is whatever the scripts used.
Unknown attributes fall back to a MagicMock so the scripts get past calls this fake does not model.
"""
import os
import sys
import types
from unittest import mock


class Vector:
    def __init__(self, x=0.0, y=0.0, z=0.0):
        self.x, self.y, self.z = x, y, z

    def __repr__(self):
        return "Vector(%r, %r, %r)" % (self.x, self.y, self.z)


class Rotator:
    def __init__(self, roll=0.0, pitch=0.0, yaw=0.0):
        self.roll, self.pitch, self.yaw = roll, pitch, yaw


class LinearColor:
    def __init__(self, r=0.0, g=0.0, b=0.0, a=1.0):
        self.r, self.g, self.b, self.a = r, g, b, a


class Object:
    """Property bag with the editor-property API."""

    reject = ()

    def __init__(self, cls=None):
        self.cls = cls
        self.props = {}
        self.calls = []

    def set_editor_property(self, key, value):
        if key in self.reject:
            raise Exception("property %s rejected" % key)
        self.props[key] = value

    def get_editor_property(self, key):
        if key in self.props:
            return self.props[key]
        if key in ("root_component", "static_mesh_component", "component", "settings", "nanite_settings"):
            self.props[key] = Component(None)
            return self.props[key]
        raise Exception("no property %s" % key)

    def __getattr__(self, name):
        if name.startswith("__"):
            raise AttributeError(name)
        method = mock.MagicMock(name=name)
        self.__dict__[name] = method
        return method


class Component(Object):
    pass


class Actor(Object):
    def __init__(self, cls, world=None):
        super().__init__(cls)
        self.tags, self.label, self.folder, self.parent = [], None, None, None
        self.rel_location, self.rel_rotation, self.hidden_in_game = None, None, False
        self.components = []
        self.collision = None

    def set_actor_label(self, name):
        self.label = name

    def get_actor_label(self):
        return self.label

    def set_folder_path(self, folder):
        self.folder = folder

    def attach_to_actor(self, parent, *args):
        self.parent = parent

    def set_actor_relative_location(self, loc, *args):
        self.rel_location = loc

    def set_actor_relative_rotation(self, rot, *args):
        self.rel_rotation = rot

    def set_actor_hidden_in_game(self, value):
        self.hidden_in_game = value

    def get_load_progress(self):
        return 100.0


class World:
    def __init__(self):
        self.actors = []
        self.settings = Object()

    def get_world_settings(self):
        return self.settings


class StaticMesh(Object):
    def __init__(self, bounds=None):
        super().__init__("StaticMesh")
        self.bounds = bounds

    def get_bounding_box(self):
        lo, hi = self.bounds
        return types.SimpleNamespace(min=Vector(*lo), max=Vector(*hi))


def _make_class(name):
    return type(name, (), {})


# Enums whose Python entry names are known. STRICT: an unknown entry raises AttributeError, as the real editor did for
# unreal.CollisionResponse.ECR_BLOCK (2026-11-09). Sources: "run" = the name was executed without error in an orchestrator editor run
# (gt_world_build_petrel.log or gt_world_align_petrel2.log); "hdr" = derived from the 5.8.3 engine headers with the PythonScriptPlugin
# naming rules (PyGenUtil.cpp: entry short name, upper snake case; enum class name without the E prefix unless meta ScriptName).
ENUMS = {
    "ComponentMobility": ("STATIC", "STATIONARY", "MOVABLE"),                                           # run
    "BlendMode": ("BLEND_OPAQUE", "BLEND_MASKED", "BLEND_TRANSLUCENT", "BLEND_ADDITIVE"),              # run
    "MaterialShadingModel": ("MSM_UNLIT", "MSM_DEFAULT_LIT"),                                          # run
    "MaterialProperty": ("MP_EMISSIVE_COLOR", "MP_OPACITY", "MP_BASE_COLOR"),                          # run
    "AttachmentRule": ("KEEP_RELATIVE", "KEEP_WORLD", "SNAP_TO_TARGET"),                               # run
    "TilesetSource": ("FROM_CESIUM_ION", "FROM_URL", "FROM_ELLIPSOID"),                                # run
    "InterchangeVertexColorImportOption": ("IVCIO_REPLACE", "IVCIO_IGNORE", "IVCIO_OVERRIDE"),         # run (no warning logged)
    "CollisionEnabled": ("NO_COLLISION", "QUERY_ONLY", "PHYSICS_ONLY", "QUERY_AND_PHYSICS"),           # run (QUERY_ONLY executed) + hdr
    "CollisionChannel": ("ECC_WORLD_STATIC", "ECC_WORLD_DYNAMIC", "ECC_PAWN", "ECC_VISIBILITY", "ECC_CAMERA", "ECC_PHYSICS_BODY",
                         "ECC_VEHICLE", "ECC_DESTRUCTIBLE"),                                         # run (ECC_VISIBILITY) + hdr
    "CollisionResponseType": ("ECR_IGNORE", "ECR_OVERLAP", "ECR_BLOCK"),                               # hdr: UENUM meta ScriptName="CollisionResponseType"
    "TraceTypeQuery": ("ECC_VISIBILITY", "TRACE_TYPE_QUERY1"),                                         # run: ECC_VISIBILITY is the non-deprecated name
    "DrawDebugTrace": ("NONE", "FOR_ONE_FRAME", "FOR_DURATION", "PERSISTENT"),                         # run (NONE executed) + hdr
}


def strict_enum(name, entries):
    return type(name, (), {entry: "%s.%s" % (name, entry) for entry in entries})


def build(project_dir, mesh_bounds_for):
    """Returns (module, state). `mesh_bounds_for(path)` -> ((minx, miny, minz), (maxx, maxy, maxz)) in cm, or None for a plain object."""
    m = mock.MagicMock(name="unreal")
    state = {"world": World(), "existing_assets": set(), "saved_maps": [], "new_levels": [], "loaded_levels": [], "imports": [],
             "map_bytes": b"UMAP-FAKE", "dirty": False, "deleted_assets": [], "tick_callbacks": [], "components": []}
    world = state["world"]

    for cls in ("CesiumGeoreference", "CesiumSunSky", "Cesium3DTileset", "CesiumIonRasterOverlay", "CesiumGlobeAnchorComponent",
                "PlayerStart", "DirectionalLight", "SkyAtmosphere", "SkyLight", "ExponentialHeightFog", "PostProcessVolume", "Material",
                "MaterialInstanceConstant", "AddNewSubobjectParams"):
        setattr(m, cls, _make_class(cls))
    m.StaticMesh = StaticMesh
    for enum_name, entries in ENUMS.items():
        setattr(m, enum_name, strict_enum(enum_name, entries))
    m.CollisionResponse = _make_class("CollisionResponse")      # a struct in the real API: it has NO ECR_* entries (that was the bug)
    m.InterchangeGenericAssetsPipeline = type("InterchangeGenericAssetsPipeline", (Object,), {})
    m.Vector, m.Rotator, m.LinearColor = Vector, Rotator, LinearColor

    m.Paths.convert_relative_path_to_full = lambda p: project_dir + "/"
    m.Paths.project_dir = lambda: project_dir + "/"

    class AddParams:
        def __init__(self, parent_handle=None, new_class=None, blueprint_context=None):
            self.new_class = new_class

    m.AddNewSubobjectParams = AddParams

    class Subobjects:
        def k2_gather_subobject_data_for_instance(self, actor):
            return [("root", actor)]

        def add_new_subobject(self, params):
            return (types.SimpleNamespace(new_class=params.new_class), None)

    m.SubobjectDataBlueprintFunctionLibrary.get_data = lambda handle: handle

    def get_object(data):
        component = Component(data.new_class)
        state["components"].append(component)
        return component
    m.SubobjectDataBlueprintFunctionLibrary.get_object = get_object

    class UnrealEditor:
        def get_game_world(self):
            return None

        def get_editor_world(self):
            return world

        def set_level_viewport_camera_info(self, location, rotation):
            state.setdefault("camera", []).append((location, rotation))

    class LevelEditor:
        def new_level(self, path, partitioned):
            state["new_levels"].append(path)
            world.actors.clear()
            return True

        def load_level(self, path):
            state["loaded_levels"].append(path)
            return True

    class ActorSubsystem:
        def _spawn(self, cls, loc=None, rot=None):
            actor = Actor(cls)
            world.actors.append(actor)
            return actor

        def spawn_actor_from_class(self, cls, loc=None, rot=None):
            return self._spawn(cls, loc, rot)

        def spawn_actor_from_object(self, obj, loc=None, rot=None):
            actor = self._spawn(type(obj), loc, rot)
            actor.props["static_mesh_component"] = Component("StaticMeshComponent")
            actor.props["static_mesh"] = obj
            return actor

    class MeshEditor:
        def set_lod_from_static_mesh(self, *args):
            return 1

    subsystems = {id(m.UnrealEditorSubsystem): UnrealEditor(), id(m.LevelEditorSubsystem): LevelEditor(),
                  id(m.EditorActorSubsystem): ActorSubsystem(), id(m.StaticMeshEditorSubsystem): MeshEditor()}
    m.get_editor_subsystem = lambda cls: subsystems[id(cls)]
    m.get_engine_subsystem = lambda cls: Subobjects()

    class Saving:
        @staticmethod
        def get_dirty_content_packages():
            return ["dirty"] if state["dirty"] else []

        @staticmethod
        def get_dirty_map_packages():
            return []

        @staticmethod
        def save_map(w, path):
            target = os.path.join(project_dir, "Content", path[len("/Game/"):] + ".umap")
            os.makedirs(os.path.dirname(target), exist_ok=True)
            with open(target, "wb") as handle:
                handle.write(state["map_bytes"])
            state["saved_maps"].append(path)
            return True
    m.EditorLoadingAndSavingUtils = Saving

    class EditorAssets:
        @staticmethod
        def does_asset_exist(path):
            return path in state["existing_assets"]

        @staticmethod
        def make_directory(path):
            return True

        @staticmethod
        def save_loaded_asset(asset, *a):
            return True

        @staticmethod
        def rename_asset(src, dst):
            state["existing_assets"].discard(src)
            state["existing_assets"].add(dst)
            return True

        @staticmethod
        def delete_asset(path):
            state["deleted_assets"].append(path)
            state["existing_assets"].discard(path)
            return True
    m.EditorAssetLibrary = EditorAssets
    m.MaterialEditingLibrary.recompile_material = lambda mat: []

    class Task(Object):
        def __init__(self):
            super().__init__("task")
            self.props["imported_object_paths"] = []

    m.AssetImportTask = Task

    class Tools:
        def create_asset(self, name, folder, cls, factory):
            state["existing_assets"].add("%s/%s" % (folder, name))
            return Object(cls)

        def import_asset_tasks(self, tasks):
            for task in tasks:
                dest = task.props["destination_path"]
                name = task.props["destination_name"]
                path = "%s/StaticMeshes/%s" % (dest, name)
                state["existing_assets"].add(path)
                task.props["imported_object_paths"] = ["%s.%s" % (path, name)]
                state["imports"].append((task.props["filename"], path))
    m.AssetToolsHelpers.get_asset_tools = lambda: Tools()

    def load_asset(path):
        bounds = mesh_bounds_for(path)
        return StaticMesh(bounds) if bounds else Object("asset:" + path)
    m.load_asset = load_asset

    m.GameplayStatics.get_all_actors_with_tag = lambda w, tag: [a for a in w.actors if tag in [str(t) for t in a.tags]]
    m.GameplayStatics.get_all_actors_of_class = lambda w, cls: [a for a in w.actors if a.cls is cls]
    m.load_class = lambda *a: mock.MagicMock(name="game_mode_class")
    m.register_slate_post_tick_callback = lambda fn: state["tick_callbacks"].append(fn) or len(state["tick_callbacks"])
    m.unregister_slate_post_tick_callback = lambda handle: None
    return m, state


def install(project_dir, mesh_bounds_for):
    module, state = build(project_dir, mesh_bounds_for)
    sys.modules["unreal"] = module
    return module, state


def uninstall():
    sys.modules.pop("unreal", None)
    for name in ("world_common", "world_build_map", "world_check_alignment"):
        sys.modules.pop(name, None)
