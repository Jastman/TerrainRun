using UnrealBuildTool;
using System.Collections.Generic;

// TERRAIN RUN ARCADE: the arcade product's own game target, so the cabinet runs its own executable (TerrainRunARCADE.exe) beside the booth's GroundTruth.exe.
// Same code module ("GroundTruth", unchanged so booth fixes merge cleanly); only the target, and so the executable, the build folders and the process name, differ.
// Build and package it with windows\Build-Arcade.ps1. The booth keeps building its own GroundTruth target from main.
public class TerrainRunARCADETarget : TargetRules
{
	public TerrainRunARCADETarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.V7;
		IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_8;
		ExtraModuleNames.Add("GroundTruth");   // the engine's Launch module stays the entry point (a LaunchModuleName here replaced it and the link lost WinMain)
	}
}
