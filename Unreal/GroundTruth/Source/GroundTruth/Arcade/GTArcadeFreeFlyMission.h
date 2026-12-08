#pragma once

// TERRAIN RUN ARCADE, Free Fly: the mission a free flight flies. Plain C++ and header-only, no Unreal types; tested in GroundTruthTests/Test_ArcadeFreeFly.cpp.
//
// The flight core flies a FGTGreyboxMission (Greybox/GTGreyboxMission.h): a frame on the globe, a ground raster, a start and the run's rules. The missions of the mission list are read
// from Config/missions.json with their baked rasters; a free flight has neither, so BuildFreeFlyMission makes one in memory from a preset place (Arcade/GTArcadeLocations.h) and the
// aircraft chosen on the aircraft select, and the pawn adopts it (AGTGreyboxPawn::LoadBuiltMission). From there on it is the normal path: Drop (the tiles load), Launch, Fly.
//
// WHAT A FREE FLIGHT IS TODAY, honestly:
//   - No goal, no par, no clock, no gates, no radar (no radar floor, so the aircraft is never seen or locked), no crash: FGTMissionSpec::bFreeFly rides with the mission into the run.
//   - THE GROUND IS A FLAT SAFETY FLOOR at the place's FloorM (the lowest ground or the water near the start). The aircraft bounces off it and never falls through the world, but
//     it does NOT collide with the terrain on screen: a mountain between the floor and the aircraft is flown through. Real terrain from Cesium World Terrain (the height probe's
//     SampleHeightMostDetailed on a streamed grid, or line traces on the tiles' physics meshes) is the Free Flight gameplay task. Google Photorealistic 3D Tiles must never feed it.
//   - The frame is the tangent plane at the place with absolute ellipsoidal heights (FGTEnuFrame), so a level flight stays level over the curved Earth however far it goes.

#include <cmath>
#include <string>

#include "Arcade/GTArcadeLocations.h"
#include "Greybox/GTGreyboxMission.h"

namespace GTArcade
{
	/** A free flight's mission id is this plus the place's id ("freefly_grand_canyon"). */
	inline constexpr const char* kFreeFlyMissionPrefix = "freefly_";

	/** Half the side of the flat safety floor, metres. Far beyond what any aircraft covers before the flight's limits end it (a jet at 255 m/s for 15 minutes flies 230 km). */
	inline constexpr double kFreeFlyFloorHalfExtentM = 1.0e6;

	/** The map box the mini-map and the loading screen are framed on, metres either side of the start (the floor raster above is far too large to frame). */
	inline constexpr double kFreeFlyMapHalfExtentM = 6000.0;

	inline bool IsFreeFlyMissionId(const std::string& MissionId) { return MissionId.rfind(kFreeFlyMissionPrefix, 0) == 0; }

	inline std::string FreeFlyMissionId(const FLocation& Place) { return std::string(kFreeFlyMissionPrefix) + Place.Id; }

	/** The sun for a place: mid-morning when the start faces west, mid-afternoon when it faces east, so the view ahead is lit from behind the aircraft rather than against the light.
	 *  Local SOLAR time (the time zone below is the place's own meridian, so 12 is the sun at its highest). */
	inline double FreeFlySolarTime(const FLocation& Place)
	{
		return std::sin(Place.HeadingDeg * 0.017453292519943295) < -0.2 ? 9.5 : 15.5;
	}

	/** High summer on the place's own side of the equator (the sun is up at 63 N in Iceland and the fjords are not in the dark): July in the north, January in the south. */
	inline int FreeFlyMonth(const FLocation& Place) { return Place.LatDeg >= 0.0 ? 7 : 1; }

	/** Builds the mission of a free flight at Place with Aircraft. Out is replaced. */
	inline void BuildFreeFlyMission(const FLocation& PlaceIn, EGTAircraftId Aircraft, FGTGreyboxMission& Out)
	{
		const FGTAircraftSpec& Plane = GTGetAircraftSpec(Aircraft);
		const FLocation Place = PlaceFor(PlaceIn, StartClassOf(Plane.IsFixedWing(), Plane.CruiseSpeedMps));   // a slow aircraft starts at the place's land point where it has one
		Out = FGTGreyboxMission();
		Out.MissionId = FreeFlyMissionId(Place);
		Out.Name = Place.Name;
		Out.DisplayName = Place.Name;
		Out.Label = "Free flight. Picture: Google Photorealistic 3D Tiles, terrain: Cesium World Terrain. No collision with the terrain yet: a flat safety floor.";
		Out.LeaderboardId.clear();   // nothing is scored
		Out.bSynthetic = false;
		Out.TerrainText = "Free flight";
		Out.Status = "free_fly";
		Out.Attribution = "Google, Cesium World Terrain";   // the picture is Google Photorealistic 3D Tiles (its data attribution is also on screen through the Cesium credit system)

		// The frame: the place itself, at the floor's height. Rasters and world share it (there is no baked raster to offset).
		Out.DataFrame.SetOrigin(Place.LatDeg, Place.LonDeg, Place.FloorM);
		Out.WorldFrame = Out.DataFrame;
		Out.WorldHeightOffsetM = 0.0;
		Out.bHasMapOrigin = true;
		Out.MapOriginLatDeg = Place.LatDeg;
		Out.MapOriginLonDeg = Place.LonDeg;
		Out.MapOriginHeightM = Place.FloorM;

		// The ground: one flat cell at the floor's height (see the top of the file). No radar floor at all: an empty raster is "no data", so the radar never sees the aircraft.
		Out.Ground.OriginEastM = -kFreeFlyFloorHalfExtentM;
		Out.Ground.OriginNorthM = -kFreeFlyFloorHalfExtentM;
		Out.Ground.CellSizeM = 2.0 * kFreeFlyFloorHalfExtentM;
		Out.Ground.Columns = 2;
		Out.Ground.Rows = 2;
		Out.Ground.Heights.assign(4, static_cast<float>(Place.FloorM));
		Out.Floor = FGTHeightGrid();

		Out.Lighting.bPresent = true;
		Out.Lighting.TimeZone = Place.LonDeg / 15.0;
		if (Out.Lighting.TimeZone < -12.0) { Out.Lighting.TimeZone = -12.0; }
		if (Out.Lighting.TimeZone > 14.0) { Out.Lighting.TimeZone = 14.0; }
		Out.Lighting.SolarTime = FreeFlySolarTime(Place);
		Out.Lighting.Day = 15;
		Out.Lighting.Month = FreeFlyMonth(Place);
		Out.Lighting.Year = 2026;

		const double Heading = Place.HeadingDeg * 0.017453292519943295;
		FGTMissionSpec& Spec = Out.Spec;
		Spec = FGTMissionSpec();
		Spec.MissionId = Out.MissionId;
		Spec.Aircraft = Aircraft;
		Spec.StartEastM = 0.0;
		Spec.StartNorthM = 0.0;
		Spec.StartAglM = StartHeightM(Place, Plane.IsFixedWing(), Plane.CruiseSpeedMps) - Place.FloorM;   // above the flat floor, so the absolute start height is the table's
		Spec.StartHeadingRadians = Heading;
		Spec.StartSpeedMps = Plane.IsFixedWing() ? Plane.CruiseSpeedMps : 0.0;   // a wing starts at its own cruise speed (ANTIPODE 400 m/s), a multirotor in a hover
		// No goal: the radius 0 turns the goal test off. The point itself is one map box ahead, only so that anything that draws "the way on" has a direction.
		Spec.GoalEastM = std::sin(Heading) * kFreeFlyMapHalfExtentM;
		Spec.GoalNorthM = std::cos(Heading) * kFreeFlyMapHalfExtentM;
		Spec.GoalRadiusM = 0.0;
		Spec.Route.clear();
		Spec.Route.push_back(FGTRoutePoint{0.0, 0.0});
		Spec.Route.push_back(FGTRoutePoint{Spec.GoalEastM, Spec.GoalNorthM});
		Spec.ParSeconds = 0.0;
		Spec.RunLimitSeconds = 0.0;      // no clock: the flow's own rules end a flight nobody is flying (FGTFlowController::TickFreeFlight)
		Spec.bCrashOnImpact = false;
		Spec.Gates.clear();
		Spec.bFreeFly = true;
		Out.RouteLengthM = kFreeFlyMapHalfExtentM;

		Out.bHasRadar = false;
		Out.bHasRelay = false;
		Out.bHasCorridor = false;
	}
}
