#pragma once

// TERRAIN RUN ARCADE: ANTIPODE, the fifth aircraft: the supersonic high-altitude jet behind the session unlock (Flight/GTAircraft.cpp MakeNightjar; the lock is
// Arcade/GTArcadeUnlocks.h). The few rules that are its own and not the registry's. Plain C++ and header-only, tested in GroundTruthTests/Test_Nightjar.cpp.

#include "Flight/GTAircraft.h"
#include "Flight/GTRoutePilot.h"

// ITS SPEED AND THE TERRAIN (the brief: "choose the highest speed that streams cleanly"). Measured in the packaged build, 2026-12-07, with -GTTileLog (once a second of a
// whole flight of the mission: ACesium3DTileset::GetLoadProgress, the share of the view's tiles that are loaded, the lowest over the visible tilesets):
//   400 m/s, cruise, Mach 1.18:                          mean 99.8 %, lowest 97.5 %, 5 of 132 samples under 99 %
//   560 m/s, the boost speed, Mach 1.65 (-GTTileLogSpeed=1.4): mean 99.8 %, lowest 98.4 %, 3 of 106 samples under 99 %
//   for scale, PETREL at 31 m/s low in Waimea Canyon:    mean 99.4 %, lowest 89.9 %, 22 of 248 samples under 99 %
// One to two kilometres above the ground the view needs coarse tiles, so the terrain keeps up at every speed the aircraft has: streaming does not set its speeds. Handling
// does (a level turn about 2.3 km across at cruise) and so does the length of a run (53 km in a little over two minutes). Where it shows: low over the glacier at the end of
// the route the ground under the aircraft is soft in the stills; that is the place to look first if the speeds are ever raised.

namespace GTArcade
{
	/** ANTIPODE's mission (Config/missions.json; laid by Tools/radar_floor/arcade_nightjar_route.py, entered by Scripts/arcade_gen_nightjar_mission.py): 53 km over the
	 *  Jungfrau region, flown at a designed height (3,000 to 3,850 m), not a terrain hug. The id carries "lauterbrunnen" so the look subsystem picks its alpine site profile
	 *  (the snow's exposure, the fog) for it. */
	inline constexpr const char* kNightjarMissionId = "real_nightjar_lauterbrunnen";

	/** The scripted route pilot's settings for an aircraft (the unattended autopilot and the attract flight). Every other aircraft keeps the caller's: the booth's pilot hugs
	 *  the ground 20 m up, under the radar floor, at 1.5 x cruise. ANTIPODE's route is laid at flight height with the gates on it, so its pilot holds the gates' heights (no hug),
	 *  ignores the radar ceiling (it would push a 400 m/s aircraft down at the valley floor) and flies at cruise at most (1.5 x would be the 600 m/s limit: the route's 3.4 km
	 *  arcs need the turn the aircraft has at 400). Flight lab, 2026-12-07: with these the pilot completes the route through all 17 gates in 131.6 s (par 139.7 s); with the
	 *  booth's own settings it hit the ground. */
	inline void TuneRoutePilotFor(EGTAircraftId Aircraft, FGTRoutePilotConfig& Config)
	{
		if (Aircraft != EGTAircraftId::Nightjar) { return; }
		Config.PreferredAglM = 0.0;
		Config.Ceiling = nullptr;
		if (Config.SpeedFraction > 1.0) { Config.SpeedFraction = 1.0; }
	}

	/** The flow's own Fly cap for a mission (FGTFlowConfig::FlyHardCapSeconds): a safety net a little above the mission's own clock. The booth's missions end by 150 s and the
	 *  net sits at 160. A mission with a longer clock moves the net up with it (ANTIPODE's is 300 s: its 53 km take 133 s at cruise and 177 s at its slow speed), or the flow would
	 *  abort the flight at 160 s with the mission's clock still running. Never below the flow's own figure; a flight without a clock (Free Fly, 0) keeps it. */
	inline constexpr double kFlyCapMarginSeconds = 10.0;
	inline double FlyHardCapFor(double FlowCapSeconds, double RunLimitSeconds)
	{
		const double Wanted = RunLimitSeconds > 0.0 ? RunLimitSeconds + kFlyCapMarginSeconds : 0.0;
		return Wanted > FlowCapSeconds ? Wanted : FlowCapSeconds;
	}
}
