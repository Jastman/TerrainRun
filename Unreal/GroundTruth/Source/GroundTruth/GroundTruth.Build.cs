using UnrealBuildTool;

// Owned by WS1 (gt-skeleton). Other sessions request extra module dependencies through the orchestrator.
public class GroundTruth : ModuleRules
{
	public GroundTruth(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// WINDOWS-FIX (see WINDOWS_FIXES.md): Cesium's public headers pull in nonstd/expected.hpp, which does a raw #include <windows.h> when C++
		// exceptions are off (this module) under MSVC. In the packaged Game target nothing has loaded windows.h yet, so that leaks the min/max and
		// GetEnvironmentVariable macros into our code. SEH=0 skips that include.
		PrivateDefinitions.Add("nsel_CONFIG_NO_EXCEPTIONS_SEH=0");

		// Sources are organised in subfolders (Flight/, Radar/, Scoring/, Audio/, Flow/, Cameras/, UI/, Showcase/, Platform/ ...)
		// and included as "Flight/GTFoo.h" etc.
		PublicIncludePaths.Add(ModuleDirectory);

		// Packaged builds read these at run time via FPaths::ProjectConfigDir() (Flow/GTFlowDirector.cpp, Greybox/GTGreyboxPawn.cpp, Showcase/Splat/GTSplatTargetActor.cpp).
		// Config/*.json is not staged by default, so list it here. Never add Config/Private (it holds the ion token).
		RuntimeDependencies.Add("$(ProjectDir)/Config/missions.json");
		RuntimeDependencies.Add("$(ProjectDir)/Config/splat_targets.json");

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"PhysicsCore",
			"InputCore",
			"EnhancedInput",
			"UMG",
			"Slate",
			"SlateCore",
			"CesiumRuntime",        // ACesium3DTileset, georeference, raster/vector overlays, metadata picking, styling interfaces
			"Niagara",
			"HTTP",
			"Json",
			"JsonUtilities",
			"RenderCore",
			"RHI",
			"DeveloperSettings",    // UDeveloperSettings for per-aircraft/mission data and quality tiers
			"CinematicCamera",      // orbit-drop and scan-pass cameras (ACineCameraActor)
			"ApplicationCore"       // platform queries (display, window mode) for the quality tiers
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AudioExtensions",      // procedural engine/radar audio (USoundWaveProcedural, ISoundGenerator)
			"Projects",             // IPluginManager (locating plugin and project content paths)
			"ImageWrapper",         // screenshots for the spike evidence and QA
			"ImageCore",            // FImage::ChangeFormat, used by the UI logo loader (gt-ui, added by the orchestrator 2026-11-09)
			"VorbisAudioDecoder",   // ARCADE Free Fly place music: the .ogg tracks are decoded once to PCM (Audio/GTAudioSubsystem.cpp)
			"MediaAssets"           // the Wall loop movie (UI/GTWallMovie.cpp: UMediaPlayer, UFileMediaSource, UMediaTexture; WALL_LOOP.md section 4, 2026-11-30)
		});
		// The movie itself is staged with Content/GroundTruthData (DefaultGame.ini DirectoriesToAlwaysStageAsNonUFS): Content/GroundTruthData/Movies/wall_loop.mp4.
		// Windows decodes it with the WmfMedia plugin and the Mac with AvfMedia (both enabled by default in the engine).

		// FSoundQualityInfo (the Vorbis decoder's result struct) is declared in a Developer header; only the header is used, nothing of that module is linked.
		PrivateIncludePaths.Add(System.IO.Path.Combine(EngineDirectory, "Source", "Developer", "TargetPlatform", "Public"));

		// Editor-only modules (UnrealEd, Blutility, ...) are deliberately not listed: no session needs them yet.
		// Request them from WS1 through the orchestrator if a feature does.
	}
}
