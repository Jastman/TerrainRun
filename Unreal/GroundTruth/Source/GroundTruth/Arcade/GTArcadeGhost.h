#pragma once

// TERRAIN RUN ARCADE ghost racing (ARCADE.md feature 9, 2026-12-07): the switches, the look and the status a screen may read. Plain C++ and header-only
// (no Unreal types), so the UI, the flow and the tests share it. The logic is in Scoring/GTGhost.h (the slot key, the bests, the playback); the Unreal side
// that draws the translucent aircraft and saves the files is Arcade/GTArcadeGhostSubsystem.*.
//
// In single player the ghost of the best run on that mission and aircraft flies beside the player: the player's OWN best of the sitting when there is one,
// otherwise the CABINET's all-time best. In 2P Versus the option is off (the other player is the opponent); Free Fly has no run to race.

#include <algorithm>
#include <string>

#include "Arcade/GTArcadeModes.h"
#include "Scoring/GTGhost.h"

namespace GTArcade
{
	/** Master switch: false removes ghost racing from the build (nothing is drawn, nothing is recorded). */
	inline constexpr bool kGhostRacing = true;

	/** Difficulty (ARCADE.md feature 7) is not built yet: every ghost slot is keyed with this until it is. */
	inline constexpr const char* kGhostDefaultDifficulty = "normal";

	/** A sitting ends, and the own bests are forgotten, once the Wall has been showing this long with nobody starting (Scoring/GTGhost.h, FGTGhostSitting). */
	inline constexpr double kGhostSittingIdleSeconds = 45.0;

	/** The ghost aircraft: one flat colour (linear 0..1) and its opacity. Cool cyan, well away from the amber and coral of the gates and warnings. The cue
	 *  material it is drawn with scales the opacity by 1 to 2.55 across the model's texture coordinates, so this is its faintest part. */
	inline constexpr float kGhostColorR = 0.45f, kGhostColorG = 0.92f, kGhostColorB = 1.0f;
	inline constexpr float kGhostOpacity = 0.5f;   // 2026-12-07 (Jake: it was faint beyond about 20 m): 0.26 before
	/** The cue material's glow multiplier for the ghost's body, and the floating marker above it (2026-12-07): a small diamond that keeps a constant angular size (kGhostMarkerAngle of the
	 *  distance to the camera) and shows once the ghost is farther than kGhostMarkerMinM from the camera, so a far ghost is still a bright point. */
	inline constexpr float kGhostGlowBoost = 3.0f;
	inline constexpr double kGhostMarkerMinM = 25.0;
	inline constexpr double kGhostMarkerAngle = 0.016;
	/** When the flying ghost is not drawn (FGhostVeil below), in aircraft body lengths with a floor in metres:
	 *  - on top of the player's own aircraft (the start, where both sit on the same spot): closer to it than kGhostHidePlayerBodyLengths;
	 *  - at the camera, where it would fill the screen: closer to the camera than kGhostHideCameraBodyLengths, or than kGhostHideCameraShare of the
	 *    player's own aircraft's distance to the camera (a ghost dropping back between the chase camera and the aircraft).
	 *  It comes back at kGhostShowFactor times those distances, so it never flickers at the edge. A ghost level with the player or ahead is drawn however
	 *  close the race is. */
	inline constexpr double kGhostHidePlayerBodyLengths = 0.6;
	inline constexpr double kGhostHidePlayerMinM = 2.0;
	inline constexpr double kGhostHideCameraBodyLengths = 1.0;
	inline constexpr double kGhostHideCameraMinM = 3.0;
	inline constexpr double kGhostHideCameraShare = 0.75;
	inline constexpr double kGhostShowFactor = 1.3;
	/** After the ghost reaches the goal it stays there this long, then it is hidden. */
	inline constexpr double kGhostLingerSeconds = 2.0;
	/** The split (seconds ahead or behind) is shown only while the player is within this many seconds of flight, at the aircraft's cruise or top speed, of
	 *  the ghost's path (and at least kGhostSplitMinM). */
	inline constexpr double kGhostSplitReachSeconds = 3.0;
	inline constexpr double kGhostSplitMinM = 80.0;

	/** The ghost option per play mode: single player only. Versus has the other player as the opponent; Free Fly has no run. */
	inline bool GhostAllowed(EGTPlayMode Mode) { return kGhostRacing && Mode == EGTPlayMode::SinglePlayer; }

	/** Whether the flying ghost is drawn this frame, from where it is (metres): its distance to the player's aircraft, its distance to the camera, and the
	 *  player's aircraft's own distance to the camera (0 in the cockpit view). Starts hidden: a run starts with the ghost on the player's own spot. */
	struct FGhostVeil
	{
		bool bHidden = true;

		void Reset() { bHidden = true; }
		/** True while the ghost is hidden. */
		bool Update(double GhostToPlayerM, double GhostToCameraM, double PlayerToCameraM, double BodyLengthM)
		{
			const double NearPlayerM = std::max(kGhostHidePlayerMinM, kGhostHidePlayerBodyLengths * BodyLengthM);
			const double NearCameraM = std::max(std::max(kGhostHideCameraMinM, kGhostHideCameraBodyLengths * BodyLengthM), kGhostHideCameraShare * PlayerToCameraM);
			const double Factor = bHidden ? kGhostShowFactor : 1.0;
			bHidden = GhostToPlayerM < NearPlayerM * Factor || GhostToCameraM < NearCameraM * Factor;
			return bHidden;
		}
	};

	/** What the cabinet asks of ghost racing. A later options screen (and ARCADE.md feature 7, difficulty) writes it; UGTArcadeGhostSubsystem reads it when a
	 *  run starts. One value for the process, like GhostStatus: it outlives a mission and a level. Game thread only. */
	struct FGhostOptions
	{
		/** Which ghost to race: Auto (the own best, else the cabinet best), Own, Cabinet or Off. */
		EGTGhostChoice Choice = EGTGhostChoice::Auto;
		/** The difficulty the ghost slots are keyed with; empty means kGhostDefaultDifficulty. */
		std::string Difficulty;
	};
	inline FGhostOptions& GhostOptions()
	{
		static FGhostOptions Options;
		return Options;
	}

	/** The ghost slot of a mission and an aircraft (GTAircraftName) at the cabinet's current difficulty. */
	inline FGTGhostKey GhostKey(const std::string& MissionId, const std::string& AircraftName)
	{
		FGTGhostKey Key;
		Key.MissionId = MissionId;
		Key.AircraftId = AircraftName;
		const std::string& Difficulty = GhostOptions().Difficulty;
		Key.Difficulty = Difficulty.empty() ? std::string(kGhostDefaultDifficulty) : Difficulty;
		return Key;
	}

	/** The ghost race as a screen may show it (which ghost, the split, new bests). Written once a frame by UGTArcadeGhostSubsystem on the game thread; read
	 *  it from the game thread. Without the subsystem (tests, the booth) it stays at its defaults. */
	inline FGTGhostRaceStatus& GhostStatus()
	{
		static FGTGhostRaceStatus Status;
		return Status;
	}
}
