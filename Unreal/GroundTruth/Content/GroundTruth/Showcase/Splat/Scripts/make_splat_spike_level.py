"""Create the spike S test level (Ground Truth WS14, gt-splat). TEST STAND-IN, NOT FOR BOOTH.

Run headless by the orchestrator (needs the built editor; the token is not needed to create the level):
  "/Users/Shared/Epic Games/UE_5.8/Engine/Binaries/Mac/UnrealEditor-Cmd" \
    /Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/GroundTruth.uproject \
    -ExecutePythonScript="/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Content/GroundTruth/Showcase/Splat/Scripts/make_splat_spike_level.py" \
    -unattended -nop4 -nosplash

Creates /Game/GroundTruth/Showcase/Splat/L_GTSplatSpike containing only an AGTSplatSpikeDirector. At play time the
director spawns the georeference, Cesium World Terrain with imagery, a sun, sky and sky light (if absent), the
camera and the stand-in splat tileset. The level is only needed for a packaged build (add it to MapsToCook); a
standalone -game session can use /Engine/Maps/Entry with -GTSplatSpike instead. Refuses to overwrite an existing level.
"""
import unreal

LEVEL = "/Game/GroundTruth/Showcase/Splat/L_GTSplatSpike"
DIRECTOR_CLASS = "/Script/GroundTruth.GTSplatSpikeDirector"


def main():
    if unreal.EditorAssetLibrary.does_asset_exist(LEVEL):
        unreal.log_warning("GTSPLAT level already exists, not overwriting: " + LEVEL)
        return
    director_class = unreal.load_class(None, DIRECTOR_CLASS)
    if director_class is None:
        unreal.log_error("GTSPLAT class not found (is the GroundTruth module built?): " + DIRECTOR_CLASS)
        return
    level_subsystem = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if not level_subsystem.new_level(LEVEL):
        unreal.log_error("GTSPLAT could not create level " + LEVEL)
        return
    actor_subsystem = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    director = actor_subsystem.spawn_actor_from_class(director_class, unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(0.0, 0.0, 0.0))
    if director is None:
        unreal.log_error("GTSPLAT could not spawn the director")
        return
    director.set_actor_label("GTSplatSpikeDirector_TEST_STAND_IN_not_for_booth")
    if not level_subsystem.save_current_level():
        unreal.log_error("GTSPLAT could not save " + LEVEL)
        return
    unreal.log("GTSPLAT created " + LEVEL + " (TEST STAND-IN, NOT FOR BOOTH)")


main()
