#pragma once

// TERRAIN RUN ARCADE, Free Fly: the list of preset places on the globe (Jake, 2026-12-07: "Free Fly > whole Cesium globe, user spins trackball to choose from a list of pre-set
// locations"). Plain C++ and header-only like GTArcadeModes.h, no Unreal types; tested in GroundTruthTests/Test_ArcadeFreeFly.cpp.
//
// DATA: add, remove or move a place here and the globe list, the pins, the trackball's nearest-place rule and the flight's start all follow (keep kLocationCount in step).
// THE ORDER IS A LAP OF THE WORLD: the list starts at the Grand Canyon and every step down it is the next place to the EAST, so the stick turns the globe a little at a time, the way
// the ball does, and the last place (Yosemite) is next door to the first.
//
// Every place is one where Cesium World Terrain (the game's only terrain, ion asset 1) has real relief to fly. Heights are metres above the WGS84 ELLIPSOID, the height Cesium uses
// (sea level is not 0 there: about -34 m at New York, +45 m in the Norwegian fjords). They were MEASURED on 2026-12-07 with the game's own height probe (World/GTHeightProbeActor,
// -GTHeightProbe=, Cesium World Terrain as the packaged build renders it): the ground under each start, a line of samples 6 km ahead of it and a 4 km grid around it; every start
// below stands in clear air over the lowest ground there. Machu Picchu's gorge is coarse in the terrain (30 m class data: the citadel's saddle reads about 2230 m, 240 m low), and
// the inner basin of Milford Sound has flat patches near 237 m where water should be, so that start is in the clean outer reach.
//
// A Free Fly flight starts at (LatDeg, LonDeg) facing HeadingDeg (clockwise from north), at one of three heights by the kind of aircraft (StartHeightM below): a multirotor low enough
// to see the ground move at 15 m/s, a wing higher, a jet above the summits around the start. FloorM is today's flat safety floor (the lowest ground or the water near the start); the
// terrain-following floor from Cesium World Terrain is the Free Flight gameplay task, not this table.
// bOsmBuildings: a city, where the Cesium OSM Buildings layer has most of the skyline (picture only, like every building layer: never flight, collision or the radar floor).

#include <cmath>

namespace GTArcade
{
	struct FLocation
	{
		const char* Id;          // lower case, stable: logs and the flight's mission id ("freefly_<Id>")
		const char* Name;        // the one name shown: the list row, the pin and the loading screen. A real place name, short enough for one line
		double LatDeg;
		double LonDeg;
		double HeadingDeg;       // the aircraft faces this way at the start (toward the view the place is known for)
		double LowStartM;        // start height of a multirotor, ellipsoidal metres
		double MidStartM;        // start height of a propeller wing, ellipsoidal metres
		double HighStartM;       // start height of a jet, ellipsoidal metres
		double FloorM;           // today's flat safety floor, ellipsoidal metres (the lowest ground or the water near the start)
		bool bOsmBuildings;
	};

	inline constexpr int kLocationCount = 16;

	inline const FLocation& Location(int Index)
	{
		static const FLocation Table[kLocationCount] = {
			// Id                Name               lat        lon         hdg    low     mid     high    floor   buildings
			{"grand_canyon",     "GRAND CANYON",     36.0990, -112.0975,  285.0, 1250.0, 1600.0, 2450.0,  710.0, false},   // over the Colorado by Phantom Ranch (river 722 m), down-canyon; the rims stand near 2100 m
			{"new_york",         "NEW YORK",         40.6780,  -74.0560,   41.0,   80.0,  300.0,  800.0,  -34.0, true},    // the Upper Bay (water -34.5 m): the Statue of Liberty 1.6 km ahead, Lower Manhattan behind it
			{"machu_picchu",     "MACHU PICCHU",    -13.1631,  -72.5335,  270.0, 2650.0, 3000.0, 4200.0, 2010.0, false},   // 1.2 km east of the citadel (ground 2400 m here, the river 2014 m beyond it), facing it; Huayna Picchu to the right
			{"fitz_roy",         "FITZ ROY",        -49.2850,  -72.9500,  282.0, 1300.0, 1800.0, 3800.0,  730.0, false},   // the Rio Blanco valley (ground 739 m), the summit 6.7 km ahead
			{"rio",              "RIO DE JANEIRO",  -22.9300,  -43.1450,  240.0,  110.0,  450.0, 1300.0,   -5.1, true},    // the mouth of Guanabara Bay (water -5.6 m), Sugarloaf left and Corcovado ahead
			{"iceland",          "ICELAND",          63.5100,  -19.5114,    0.0,  230.0,  600.0, 2000.0,   70.0, false},   // the coastal plain at Skogar (72 m): the falls and the escarpment 3 km ahead, the ice caps above
			{"aurlandsfjord",    "AURLANDSFJORD",    60.9150,    7.1700,  208.0,  190.0,  700.0, 2000.0,   46.0, false},   // Norway: mid-fjord off Aurland (water 45.5 m), up the fjord to Flam between 1300 m walls
			{"matterhorn",       "MATTERHORN",       46.0030,    7.7310,  242.0, 2700.0, 3250.0, 4800.0, 1785.0, false},   // above Furi, Zermatt (ground 1892 m), facing the north-east ridge
			{"table_mountain",   "TABLE MOUNTAIN",  -33.9300,   18.4150,  200.0,  420.0, 1300.0, 1600.0,   55.0, true},    // Cape Town's City Bowl (ground 61 m), the mountain's face 3.2 km ahead, its top near 1116 m
			{"dubai",            "DUBAI",            25.2082,   55.2528,  120.0,  100.0,  300.0, 1100.0,  -33.0, true},    // 2.5 km from the Burj Khalifa (ground -32 m), facing Downtown
			{"everest",          "MOUNT EVEREST",    27.9810,   86.8290,   85.0, 5700.0, 6600.0, 7600.0, 5050.0, false},   // over Gorak Shep and the Khumbu glacier (ground 5133 m), facing the summit 9 km east
			{"hong_kong",        "HONG KONG",        22.2920,  114.1850,  265.0,  110.0,  350.0, 1200.0,   -1.6, true},    // Victoria Harbour (water -2.1 m), Central left and Kowloon right
			{"fuji",             "MOUNT FUJI",       35.5165,  138.7520,  187.0, 1030.0, 1500.0, 4200.0,  870.0, false},   // over Lake Kawaguchi (lake 871 m), the summit 17 km south
			{"milford_sound",    "MILFORD SOUND",   -44.6290,  167.8870,  305.0,  170.0,  600.0, 2300.0,   14.0, false},   // New Zealand: the outer reach (water 14 m), down the fiord to the sea; Mitre Peak 3 km left
			{"waimea",           "WAIMEA CANYON",    22.0700, -159.6400,   20.0,  700.0, 1300.0, 1900.0,  240.0, false},   // Kauai: over the main gorge (ground 456 m, the river 243 m), up-canyon
			{"yosemite",         "YOSEMITE",         37.7220, -119.6500,   75.0, 1400.0, 1900.0, 2900.0, 1165.0, false},   // the west end of the valley (floor 1172 m), El Capitan left, Half Dome ahead
		};
		return Table[Index < 0 ? 0 : (Index >= kLocationCount ? kLocationCount - 1 : Index)];
	}

	/** A wing whose top speed is at least this is a jet for the start height (PETREL tops out near 38 m/s, HALCYON near 255). */
	inline constexpr double kJetStartSpeedMps = 90.0;

	/** The height a flight starts at, ellipsoidal metres: a multirotor low, a propeller wing higher, a jet above the summits. */
	inline double StartHeightM(const FLocation& Place, bool bFixedWing, double MaxSpeedMps)
	{
		if (!bFixedWing) { return Place.LowStartM; }
		return MaxSpeedMps >= kJetStartSpeedMps ? Place.HighStartM : Place.MidStartM;
	}

	/** The next place in the list (Delta +1) or the one before (-1); the list wraps both ways. An index out of range counts from the first place. */
	inline int StepLocation(int Current, int Delta)
	{
		const int Base = (Current < 0 || Current >= kLocationCount) ? 0 : Current;
		if (Delta == 0) { return Base; }
		return (Base + (Delta > 0 ? 1 : kLocationCount - 1)) % kLocationCount;
	}

	/** The angle between two points on the globe, degrees (great circle). */
	inline double GlobeAngleDeg(double LatA, double LonA, double LatB, double LonB)
	{
		const double D = 0.017453292519943295;
		const double Ax = std::cos(LatA * D) * std::cos(LonA * D), Ay = std::cos(LatA * D) * std::sin(LonA * D), Az = std::sin(LatA * D);
		const double Bx = std::cos(LatB * D) * std::cos(LonB * D), By = std::cos(LatB * D) * std::sin(LonB * D), Bz = std::sin(LatB * D);
		double Dot = Ax * Bx + Ay * By + Az * Bz;
		Dot = Dot < -1.0 ? -1.0 : (Dot > 1.0 ? 1.0 : Dot);
		return std::acos(Dot) / D;
	}

	/** The preset place nearest to a point on the globe: what the trackball highlights as the globe turns under it. */
	inline int NearestLocation(double LatDeg, double LonDeg)
	{
		int Best = 0;
		double BestAngle = 1.0e9;
		for (int I = 0; I < kLocationCount; ++I)
		{
			const double Angle = GlobeAngleDeg(LatDeg, LonDeg, Location(I).LatDeg, Location(I).LonDeg);
			if (Angle < BestAngle) { BestAngle = Angle; Best = I; }
		}
		return Best;
	}
}
