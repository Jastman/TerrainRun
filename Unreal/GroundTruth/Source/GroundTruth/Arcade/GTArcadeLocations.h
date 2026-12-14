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
// A Free Fly flight starts at (LatDeg, LonDeg) facing HeadingDeg (clockwise from north), at a height by the kind of aircraft and the kind of place (kStartAglM below, metres above the ground
// under the start): a multirotor low enough to see the ground move at 15 m/s, a propeller wing higher, HALCYON higher still, ANTIPODE a few km up. FloorM is today's flat safety floor (the lowest ground or the water near the start); the
// terrain-following floor from Cesium World Terrain is the Free Flight gameplay task, not this table.
// bOsmBuildings: a city, where the Cesium OSM Buildings layer has most of the skyline (picture only, like every building layer: never flight, collision or the radar floor).

#include <cmath>

namespace GTArcade
{
	enum class EPlaceKind : int { Canyon, Mountain, City, Coast, Count };

	/** The kind of aircraft, for the start height: a multirotor (LANTERN, WREN, MOTH), a propeller wing (PETREL), a jet (HALCYON) and the high-altitude supersonic jet (ANTIPODE). */
	enum class EStartClass : int { Multirotor, PropWing, Jet, HighJet, Count };

	struct FLocation
	{
		const char* Id;          // lower case, stable: logs and the flight's mission id ("freefly_<Id>")
		const char* Name;        // the one name shown: the list row, the pin and the loading screen. A real place name, short enough for one line
		double LatDeg;
		double LonDeg;
		double HeadingDeg;       // the aircraft faces this way at the start (toward the view the place is known for)
		EPlaceKind Kind;         // canyon / mountain / city / coast: with the aircraft's class it picks the start height (kStartAglM)
		double GroundM;          // the ground (or water) right under the start, ellipsoidal metres, from the 2026-12-07 height-probe measurements
		double TopM;             // the highest thing within a few km of the start (summit, rim or tallest building top), ellipsoidal metres
		double FloorM;           // today's flat safety floor, ellipsoidal metres (the lowest ground or the water near the start)
		bool bOsmBuildings;
		double MultiAglM = 0.0;  // > 0: a multirotor's own height above the ground under ITS start (the slow-start override below), instead of the table's
	};

	inline constexpr int kLocationCount = 17;

	inline const FLocation& Location(int Index)
	{
		static const FLocation Table[kLocationCount] = {
			// Id                Name               lat        lon         hdg    kind               ground    top      floor   buildings
			{"grand_canyon",     "GRAND CANYON",     36.0990, -112.0975,  285.0, EPlaceKind::Canyon,   722.0,  2100.0,  710.0, false},   // over the Colorado by Phantom Ranch (river 722 m), down-canyon; the rims stand near 2100 m
			{"philadelphia",     "PHILADELPHIA",     39.9490,  -75.1420,  283.0, EPlaceKind::City,     -28.0,   325.0,  -34.0, true},   // Penn's Landing on the Delaware (ground about -28 m, ESTIMATED not probed): City Hall and the Liberty Place and Comcast towers 2 to 2.5 km ahead, the Ben Franklin Bridge behind-right; the start for a multirotor or PETREL is the slow-start entry below (300 m up)
			{"new_york",         "NEW YORK",         40.6780,  -74.0560,   41.0, EPlaceKind::City,   -34.0,   510.0,  -34.0, true},    // the Upper Bay (water -34.5 m): the Statue of Liberty 1.6 km ahead, Lower Manhattan behind it
			{"machu_picchu",     "MACHU PICCHU",    -13.1631,  -72.5335,  270.0, EPlaceKind::Mountain,  2400.0,  2800.0, 2010.0, false},   // 1.2 km east of the citadel (ground 2400 m here, the river 2014 m beyond it), facing it; Huayna Picchu to the right
			{"fitz_roy",         "FITZ ROY",        -49.2850,  -72.9500,  282.0, EPlaceKind::Mountain,   739.0,  3450.0,  730.0, false},   // the Rio Blanco valley (ground 739 m), the summit 6.7 km ahead
			{"rio",              "RIO DE JANEIRO",  -22.9300,  -43.1450,  240.0, EPlaceKind::Coast,    -6.0,   710.0,   -5.1, true},    // the mouth of Guanabara Bay (water -5.6 m), Sugarloaf left and Corcovado ahead
			{"iceland",          "ICELAND",          63.5100,  -19.5114,    0.0, EPlaceKind::Coast,    72.0,  1700.0,   70.0, false},   // the coastal plain at Skogar (72 m): the falls and the escarpment 3 km ahead, the ice caps above
			{"aurlandsfjord",    "AURLANDSFJORD",    60.9150,    7.1700,  208.0, EPlaceKind::Canyon,    46.0,  1400.0,   46.0, false},   // Norway: mid-fjord off Aurland (water 45.5 m), up the fjord to Flam between 1300 m walls
			{"matterhorn",       "MATTERHORN",       46.0030,    7.7310,  242.0, EPlaceKind::Mountain,  1892.0,  4530.0, 1785.0, false},   // above Furi, Zermatt (ground 1892 m), facing the north-east ridge
			{"table_mountain",   "TABLE MOUNTAIN",  -33.9300,   18.4150,  200.0, EPlaceKind::Mountain,    61.0,  1170.0,   55.0, true},    // Cape Town's City Bowl (ground 61 m), the mountain's face 3.2 km ahead, its top near 1116 m
			{"dubai",            "DUBAI",            25.2082,   55.2528,  120.0, EPlaceKind::City,   -32.0,   795.0,  -33.0, true},    // 2.5 km from the Burj Khalifa (ground -32 m), facing Downtown
			{"everest",          "MOUNT EVEREST",    27.9810,   86.8290,   85.0, EPlaceKind::Mountain,  5133.0,  8850.0, 5050.0, false},   // over Gorak Shep and the Khumbu glacier (ground 5133 m), facing the summit 9 km east
			{"hong_kong",        "HONG KONG",        22.2920,  114.1850,  265.0, EPlaceKind::City,    -2.0,   490.0,   -1.6, true},    // Victoria Harbour (water -2.1 m), Central left and Kowloon right
			{"fuji",             "MOUNT FUJI",       35.5165,  138.7520,  187.0, EPlaceKind::Mountain,   871.0,  3820.0,  870.0, false},   // over Lake Kawaguchi (lake 871 m), the summit 17 km south
			{"milford_sound",    "MILFORD SOUND",   -44.6290,  167.8870,  305.0, EPlaceKind::Canyon,    14.0,  1710.0,   14.0, false},   // New Zealand: the outer reach (water 14 m), down the fiord to the sea; Mitre Peak 3 km left
			{"waimea",           "WAIMEA CANYON",    22.0700, -159.6400,   20.0, EPlaceKind::Canyon,   456.0,  1250.0,  240.0, false},   // Kauai: over the main gorge (ground 456 m, the river 243 m), up-canyon
			{"yosemite",         "YOSEMITE",         37.7220, -119.6500,   75.0, EPlaceKind::Canyon,  1172.0,  2725.0, 1165.0, false},   // the west end of the valley (floor 1172 m), El Capitan left, Half Dome ahead
		};
		return Table[Index < 0 ? 0 : (Index >= kLocationCount ? kLocationCount - 1 : Index)];
	}

	// The country or state shown under the place name on the Free Fly loading screen (same order as Location()).
	inline const char* Region(int Index)
	{
		static const char* const Table[kLocationCount] = {
			"Arizona, USA", "Pennsylvania", "New York, USA", "Peru", "Argentina", "Brazil", "Iceland", "Norway", "Switzerland",
			"South Africa", "United Arab Emirates", "Nepal", "Hong Kong", "Japan", "New Zealand", "Hawaii, USA", "California, USA",
		};
		return Table[Index < 0 ? 0 : (Index >= kLocationCount ? kLocationCount - 1 : Index)];
	}

	// Region line for a place id ("matterhorn"); empty when the id is not a Free Fly place.
	inline const char* RegionForId(const char* Id)
	{
		for (int I = 0; I < kLocationCount; ++I)
		{
			const char* A = Location(I).Id; const char* B = Id;
			while (*A && *A == *B) { ++A; ++B; }
			if (*A == 0 && *B == 0) { return Region(I); }
		}
		return "";
	}

	/** SLOW STARTS (Jake, 2026-12-08: a quadcopter at New York was over the water and took long to reach the buildings). A multirotor or a propeller wing is slow, so it must START where
	 *  the places are: over land among the structures. The place's own point stays the jets' (a jet covers the distance in seconds, and the coast view is the better one at height).
	 *  Only the places whose point is over water or far from the structures have an entry. Every entry is within kSlowStartRadiusKm of the place's point (a test). */
	struct FSlowStart
	{
		const char* Id;          // the place's id
		double LatDeg;
		double LonDeg;
		double HeadingDeg;       // along a street or avenue, toward the view the place is known for
		double GroundM;          // the ground (street level) under the start, ellipsoidal metres
		double MultiAglM;        // a multirotor's height above that street level, metres
		bool bOverLand;          // the start is on land, not water (asserted by the test: every entry must be)
	};

	inline constexpr int kSlowStartCount = 4;
	inline constexpr double kSlowStartRadiusKm = 15.0;

	inline const FSlowStart& SlowStart(int Index)
	{
		static const FSlowStart Table[kSlowStartCount] = {
			// Id          lat        lon         hdg    ground  agl    land
			{"new_york",   40.7580,  -73.9855,  209.0,  -24.0, 160.0, true},   // Midtown at Times Square, about 50 stories up: down Seventh Avenue/Broadway toward the Empire State Building and Lower Manhattan (the Manhattan grid is turned 29 degrees from north)
			{"rio",       -22.9519,  -43.1845,  250.0,    0.0,  90.0, true},   // Botafogo (land) between the bay and the hills: Corcovado 2.7 km ahead
			{"hong_kong",  22.2975,  114.1722,  175.0,    8.0, 130.0, true},   // Tsim Sha Tsui, Kowloon (land): across the harbour to Central's towers
			{"philadelphia", 39.9490, -75.1420,  283.0,  -28.0, 300.0, true},   // Penn's Landing (land, ground ESTIMATED): 300 m up, City Hall and the Liberty Place and Comcast towers 2 to 2.5 km ahead
		};
		return Table[Index < 0 ? 0 : (Index >= kSlowStartCount ? kSlowStartCount - 1 : Index)];
	}

	inline const FSlowStart* FindSlowStart(const char* Id)
	{
		for (int I = 0; I < kSlowStartCount; ++I)
		{
			const char* A = SlowStart(I).Id; const char* B = Id;
			while (*A && *A == *B) { ++A; ++B; }
			if (*A == *B) { return &SlowStart(I); }
		}
		return nullptr;
	}

	/** A wing whose CRUISE speed is at least this is a jet (PETREL cruises at 28 m/s, HALCYON at 165, ANTIPODE at 400). */
	inline constexpr double kJetStartSpeedMps = 90.0;
	/** ... and at least this is the high-altitude supersonic jet (ANTIPODE). */
	inline constexpr double kHighJetStartSpeedMps = 300.0;

	/** The start class of an aircraft from what the flight core knows of it. */
	inline EStartClass StartClassOf(bool bFixedWing, double CruiseSpeedMps)
	{
		if (!bFixedWing) { return EStartClass::Multirotor; }
		if (CruiseSpeedMps >= kHighJetStartSpeedMps) { return EStartClass::HighJet; }
		return CruiseSpeedMps >= kJetStartSpeedMps ? EStartClass::Jet : EStartClass::PropWing;
	}

	/** THE TABLE: metres ABOVE THE GROUND UNDER THE START, by aircraft class (row) and kind of place (column: canyon, mountain, city, coast).
	 *  Multirotors are slow (14 to 18 m/s): 30 to 50 m, so the ground and whatever stands on it move past. PETREL (28 m/s) 150 to 300 m. HALCYON higher (above every city's tallest tower:
	 *  the guard below enforces it). ANTIPODE (400 m/s) a few km over mountains and canyons, 1.5 to 2.5 km over a city: clear of the skyline, low enough that the 3D buildings still show. */
	inline constexpr double kStartAglM[static_cast<int>(EStartClass::Count)][static_cast<int>(EPlaceKind::Count)] = {
		//                    canyon  mountain  city   coast
		/* Multirotor */  {   40.0,    50.0,   40.0,  30.0},
		/* PropWing   */  {  200.0,   250.0,  200.0, 150.0},
		/* Jet        */  {  600.0,  1500.0,  900.0, 700.0},
		/* HighJet    */  { 3000.0,  3500.0, 2000.0, 2000.0},
	};

	/** The clearance a jet keeps over the highest thing near the start in a city (the skyline), metres. */
	inline constexpr double kJetCityClearanceM = 60.0;
	/** The least height over the ground under the start, whatever the table says: never inside the terrain. */
	inline constexpr double kMinStartAglM = 20.0;

	/** The height a flight starts at, ellipsoidal metres: the table by class and kind, never below the ground under the start, and a jet in a city always above the skyline. */
	inline double StartHeightM(const FLocation& Place, EStartClass Class)
	{
		double H = Place.GroundM + ((Class == EStartClass::Multirotor && Place.MultiAglM > 0.0) ? Place.MultiAglM : kStartAglM[static_cast<int>(Class)][static_cast<int>(Place.Kind)]);
		if (Class == EStartClass::Jet || Class == EStartClass::HighJet)
		{
			if (Place.Kind == EPlaceKind::City && H < Place.TopM + kJetCityClearanceM) { H = Place.TopM + kJetCityClearanceM; }
		}
		if (H < Place.GroundM + kMinStartAglM) { H = Place.GroundM + kMinStartAglM; }
		return H;
	}

	/** The place as THIS aircraft starts in it: for a multirotor or a propeller wing the slow-start override (point, heading, street level, multirotor height) where the place has one,
	 *  otherwise the place itself. Everything downstream (the mission's frame, the start, the heading, the height) is made from this copy. */
	inline FLocation PlaceFor(const FLocation& Place, EStartClass Class)
	{
		FLocation Out = Place;
		if (Class != EStartClass::Multirotor && Class != EStartClass::PropWing) { return Out; }
		if (const FSlowStart* Slow = FindSlowStart(Place.Id))
		{
			Out.LatDeg = Slow->LatDeg; Out.LonDeg = Slow->LonDeg; Out.HeadingDeg = Slow->HeadingDeg; Out.GroundM = Slow->GroundM;
			Out.MultiAglM = Slow->MultiAglM;
		}
		return Out;
	}

	inline double StartHeightM(const FLocation& Place, bool bFixedWing, double CruiseSpeedMps) { return StartHeightM(Place, StartClassOf(bFixedWing, CruiseSpeedMps)); }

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
