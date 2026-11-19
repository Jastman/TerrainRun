// WS5 (gt-flow): tests for Radar/GTHeightGridIO (the FOBHGT1 reader and the lon/lat to core-ENU resampling), run by the
// same runner as the flight tests (run_tests.sh compiles Radar/*.cpp and every GroundTruthTests/*.cpp).
//
// Golden numbers below come from the radar-floor generator's own Python code (Tools/radar_floor/rfloor: geo.EnuFrame,
// fobhgt.Dem.sample and synthetic.Fjord/Canyon/Valley.height), evaluated on the baked files in
// Content/GroundTruthData/RadarFloor/synthetic/. The "analytic" column is the synthetic terrain formula itself, which does
// not depend on any raster, so it checks the geo-registration independently of this file's resampling method.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "GTTestHarness.h"
#include "Radar/GTHeightGridIO.h"
#include "Radar/GTRadar.h"

namespace
{
	std::string GTHGProjectDir()
	{
		std::string Here = __FILE__;
		const size_t Slash = Here.find_last_of('/');
		return (Slash == std::string::npos ? std::string(".") : Here.substr(0, Slash)) + "/../..";
	}

	bool GTHGReadFile(const std::string& Path, std::vector<uint8_t>& Out)
	{
		std::ifstream In(Path, std::ios::binary);
		if (!In) { return false; }
		Out.assign(std::istreambuf_iterator<char>(In), std::istreambuf_iterator<char>());
		return true;
	}

	std::string GTHGMissionFile(const char* MissionId, const char* Kind)
	{
		return GTHGProjectDir() + "/Content/GroundTruthData/RadarFloor/synthetic/" + MissionId + "/" + MissionId + "_" + Kind + ".fobhgt";
	}

	void GTHGPut32(std::vector<uint8_t>& B, uint32_t V) { for (int I = 0; I < 4; ++I) { B.push_back(static_cast<uint8_t>((V >> (8 * I)) & 0xFF)); } }
	void GTHGPut64(std::vector<uint8_t>& B, double D)
	{
		uint64_t V = 0;
		static_assert(sizeof(V) == sizeof(D), "double size");
		std::memcpy(&V, &D, sizeof(V));
		for (int I = 0; I < 8; ++I) { B.push_back(static_cast<uint8_t>((V >> (8 * I)) & 0xFF)); }
	}
	void GTHGPutFloat(std::vector<uint8_t>& B, float F)
	{
		uint32_t V = 0;
		std::memcpy(&V, &F, sizeof(V));
		GTHGPut32(B, V);
	}

	/** A hand-built FOBHGT1 file: 3 columns by 2 rows, row 0 = north. */
	std::vector<uint8_t> GTHGMakeTinyFile()
	{
		std::vector<uint8_t> B = {'F', 'O', 'B', 'H', 'G', 'T', '1', 0};
		GTHGPut32(B, 3);
		GTHGPut32(B, 2);
		GTHGPut64(B, 10.0);   // west
		GTHGPut64(B, 20.0);   // south
		GTHGPut64(B, 10.2);   // east
		GTHGPut64(B, 20.1);   // north
		const float Row0[3] = {1.0f, 2.0f, 3.0f};     // north row
		const float Row1[3] = {11.0f, 12.0f, 13.0f};  // south row
		for (float F : Row0) { GTHGPutFloat(B, F); }
		for (float F : Row1) { GTHGPutFloat(B, F); }
		return B;
	}

	struct FGoldenPoint { double East, North, Analytic, Ground, Floor; };
}

GT_TEST(fobhgt1_parser_accepts_a_valid_file_and_rejects_corrupt_ones)
{
	std::string Error;
	FGTGeoGrid G;
	const std::vector<uint8_t> Good = GTHGMakeTinyFile();
	GT_CHECK(GTParseFobHgt1(Good.data(), Good.size(), G, Error));
	GT_CHECK_EQ(G.Columns, 3);
	GT_CHECK_EQ(G.Rows, 2);
	GT_CHECK_NEAR(G.WestDeg, 10.0, 0.0);
	GT_CHECK_NEAR(G.NorthDeg, 20.1, 0.0);
	// Row 0 is NORTH: the north-west node is 1, the south-west node is 11.
	GT_CHECK_NEAR(G.At(0, 0), 1.0, 0.0);
	GT_CHECK_NEAR(G.At(0, 1), 11.0, 0.0);
	double H = 0.0;
	GT_CHECK(G.Sample(10.0, 20.1, H)); GT_CHECK_NEAR(H, 1.0, 1e-12);      // north-west corner
	GT_CHECK(G.Sample(10.0, 20.0, H)); GT_CHECK_NEAR(H, 11.0, 1e-12);     // south-west corner
	GT_CHECK(G.Sample(10.2, 20.0, H)); GT_CHECK_NEAR(H, 13.0, 1e-12);     // south-east corner (upper corner clamp)
	GT_CHECK(G.Sample(10.1, 20.05, H)); GT_CHECK_NEAR(H, 7.0, 1e-9);      // centre: mean of 2 and 12
	GT_CHECK(!G.Sample(9.999, 20.05, H));                                   // outside
	GT_CHECK(!G.Sample(10.1, 20.101, H));

	// Corrupt variants must all be refused and leave an empty result.
	auto Rejects = [&](std::vector<uint8_t> Bytes, const char* What)
	{
		FGTGeoGrid X;
		std::string E;
		const bool bOk = GTParseFobHgt1(Bytes.data(), Bytes.size(), X, E);
		GT_CHECK_MSG(!bOk && !E.empty() && !X.IsValid(), "%s was accepted or gave no error", What);
	};
	{ auto B = Good; B[0] = 'X'; Rejects(B, "bad magic"); }
	{ auto B = Good; B.pop_back(); Rejects(B, "truncated"); }
	{ auto B = Good; B.push_back(0); Rejects(B, "trailing byte"); }
	{ auto B = Good; B.resize(20); Rejects(B, "short header"); }
	{ auto B = Good; B[8] = 1; B[9] = 0; B[10] = 0; B[11] = 0; Rejects(B, "one column"); }
	{ auto B = Good; B[11] = 0x7F; Rejects(B, "huge column count"); }
	{ auto B = Good; std::vector<uint8_t> Tail(B.begin() + 48, B.end()); B.resize(16); GTHGPut64(B, 10.5); GTHGPut64(B, 20.0); GTHGPut64(B, 10.2); GTHGPut64(B, 20.1); B.insert(B.end(), Tail.begin(), Tail.end()); Rejects(B, "west east of east"); }
	{ auto B = Good; B[B.size() - 1] = 0x7F; B[B.size() - 2] = 0x80; B[B.size() - 3] = 0; B[B.size() - 4] = 0; Rejects(B, "NaN sample"); }
	{ std::vector<uint8_t> Empty; FGTGeoGrid X; std::string E; GT_CHECK(!GTParseFobHgt1(Empty.data(), 0, X, E)); GT_CHECK(!GTParseFobHgt1(nullptr, 100, X, E)); }
}

GT_TEST(fobhgt1_baked_synthetic_files_parse_and_sample_like_the_generator)
{
	struct FExpect { const char* Id; int Cols; double West, South, East, North; };
	const FExpect Expect[3] = {
		{"synthetic_petrel", 481, 6.984783477114157, 44.9892020083911, 7.015216522885843, 45.0107979916089},
		{"synthetic_lantern", 501, 6.993659087606075, 44.99550083682963, 7.006340912393925, 45.00449916317037},
		{"synthetic_halcyon", 401, 6.936635484107464, 44.95500836829626, 7.063364515892536, 45.04499163170374},
	};
	for (const FExpect& E : Expect)
	{
		for (const char* Kind : {"floor", "ground"})
		{
			std::vector<uint8_t> Bytes;
			GT_CHECK_MSG(GTHGReadFile(GTHGMissionFile(E.Id, Kind), Bytes), "cannot read %s %s", E.Id, Kind);
			FGTGeoGrid G;
			std::string Error;
			GT_CHECK_MSG(GTParseFobHgt1(Bytes.data(), Bytes.size(), G, Error), "%s %s: %s", E.Id, Kind, Error.c_str());
			GT_CHECK_EQ(G.Columns, E.Cols);
			GT_CHECK_EQ(G.Rows, E.Cols);
			GT_CHECK_NEAR(G.WestDeg, E.West, 1e-12);
			GT_CHECK_NEAR(G.SouthDeg, E.South, 1e-12);
			GT_CHECK_NEAR(G.EastDeg, E.East, 1e-12);
			GT_CHECK_NEAR(G.NorthDeg, E.North, 1e-12);
		}
	}
	// Raw bilinear parity with fobhgt.Dem.sample (PETREL), lon, lat, ground, floor.
	const double Raw[6][4] = {
		{6.990000, 44.995000, 198.8381, 198.8381}, {7.000000, 45.000000, 14.1984, 14.1984}, {7.004000, 45.003000, 31.0719, 201.4358},
		{7.012000, 45.009000, 606.2620, 606.2620}, {6.984800, 44.989300, 647.6601, 647.6601}, {7.015100, 45.010700, 652.9112, 674.8211}};
	std::vector<uint8_t> FloorBytes, GroundBytes;
	GT_CHECK(GTHGReadFile(GTHGMissionFile("synthetic_petrel", "floor"), FloorBytes));
	GT_CHECK(GTHGReadFile(GTHGMissionFile("synthetic_petrel", "ground"), GroundBytes));
	FGTGeoGrid Floor, Ground;
	std::string Error;
	GT_CHECK(GTParseFobHgt1(FloorBytes.data(), FloorBytes.size(), Floor, Error));
	GT_CHECK(GTParseFobHgt1(GroundBytes.data(), GroundBytes.size(), Ground, Error));
	for (const auto& R : Raw)
	{
		double G = 0.0, F = 0.0;
		GT_CHECK(Ground.Sample(R[0], R[1], G));
		GT_CHECK(Floor.Sample(R[0], R[1], F));
		GT_CHECK_NEAR(G, R[2], 2e-4);
		GT_CHECK_NEAR(F, R[3], 2e-4);
	}
}

GT_TEST(enu_frame_matches_the_generators_numbers)
{
	const FGTEnuFrame Frame(45.0, 7.0, 14.2);
	double PerLon = 0.0, PerLat = 0.0;
	Frame.MetresPerDegree(PerLon, PerLat);
	GT_CHECK_NEAR(PerLon, 78846.83509397811, 1e-6);
	GT_CHECK_NEAR(PerLat, 111131.77741417561, 1e-6);

	// The PETREL radar site: floor.json says enu_from_mesh_origin_m = [420.033, 720.057] for this lat, lon and antenna height.
	double E = 0.0, N = 0.0, U = 0.0;
	Frame.LlhToEnu(45.006478652546555, 7.005327371764017, 515.923, E, N, U);
	GT_CHECK_NEAR(E, 420.03297942520925, 1e-6);
	GT_CHECK_NEAR(N, 720.0567266558645, 1e-6);
	GT_CHECK_NEAR(U, 501.66848305590884, 1e-6);
	Frame.LlhToEnu(45.01, 7.01, 300.0, E, N, U);
	GT_CHECK_NEAR(E, 788.3682008888848, 1e-6);
	GT_CHECK_NEAR(N, 1111.4197530936972, 1e-6);
	GT_CHECK_NEAR(U, 285.6543669406789, 1e-6);

	double Lat = 0.0, Lon = 0.0, H = 0.0;
	Frame.EnuToLlh(1234.5, -987.6, 100.0, Lat, Lon, H);
	GT_CHECK_NEAR(Lat, 44.991112332557165, 1e-11);
	GT_CHECK_NEAR(Lon, 7.015654237818641, 1e-11);
	GT_CHECK_NEAR(H, 114.39585619978607, 1e-5);
	// Round trips: ENU to geodetic to ENU, and the core convention both ways, across a 10 km box.
	for (double X : {-5000.0, -1.0, 0.0, 3333.0, 5000.0})
	{
		for (double Y : {-4800.0, 0.0, 7.0, 4999.0})
		{
			Frame.EnuToLlh(X, Y, 250.0, Lat, Lon, H);
			Frame.LlhToEnu(Lat, Lon, H, E, N, U);
			GT_CHECK_NEAR(E, X, 1e-6);
			GT_CHECK_NEAR(N, Y, 1e-6);
			GT_CHECK_NEAR(U, 250.0, 1e-6);
			const double Z = 600.0;
			Frame.CoreToLatLon(X, Y, Z, Lat, Lon);
			Frame.LlhToCore(Lat, Lon, Z, E, N);
			GT_CHECK_NEAR(E, X, 0.01);
			GT_CHECK_NEAR(N, Y, 0.01);
		}
	}
	// Core convention: at the origin the ellipsoidal height is the absolute height; 5 km out the tangent plane is 1.96 m
	// above the surface (d^2 / 2R), so a point at the same absolute height has the frame-up of the plane minus that.
	Frame.CoreToLatLon(5000.0, 0.0, 14.2, Lat, Lon);
	Frame.LlhToEnu(Lat, Lon, 14.2, E, N, U);
	GT_CHECK_NEAR(U, -(5000.0 * 5000.0) / (2.0 * 6371000.0), 0.01);
}

GT_TEST(resampled_grids_match_analytic_terrain_and_the_generators_two_pass_samples)
{
	struct FMission { const char* Id; double Lat, Lon, H; std::vector<FGoldenPoint> Points; double AnalyticTol; double GeneratorTol; };
	const std::vector<FMission> Missions = {
		{"synthetic_petrel", 45.0, 7.0, 14.2, {
			{-611.6, 815.6, 646.340, 646.378, 716.370}, {-645.2, 920.9, 643.020, 643.057, 747.386}, {-25.5, 245.8, 114.988, 114.950, 175.675},
			{585.0, 40.5, 138.604, 138.628, 138.628}, {-447.0, -687.0, 492.754, 492.766, 492.766}, {-922.4, 524.6, 599.599, 599.561, 719.376},
			{-129.1, -751.7, 598.907, 598.872, 598.872}, {835.9, -497.0, 595.994, 596.038, 596.038}, {-188.7, -448.6, 485.098, 484.867, 484.867},
			{283.3, 175.6, 53.198, 53.227, 71.121}}, 1.0, 0.2},
		{"synthetic_lantern", 45.0, 7.0, 1304.39, {
			{89.9, -210.8, 1313.608, 1313.600, 1314.483}, {-193.8, -221.8, 1247.282, 1247.269, 1287.564}, {-155.2, -320.3, 1256.688, 1256.743, 1292.361},
			{-300.9, 417.5, 1230.547, 1230.545, 1322.143}, {414.2, -280.4, 1319.565, 1319.540, 1325.201}, {-428.1, -265.9, 1224.705, 1224.726, 1224.928},
			{179.9, 251.6, 1232.438, 1232.448, 1232.448}, {-429.4, 69.9, 1194.245, 1194.255, 1235.944}, {-448.5, 13.9, 1216.523, 1216.549, 1231.244},
			{125.8, 437.1, 1291.878, 1291.896, 1291.896}}, 1.0, 0.2},
		{"synthetic_halcyon", 45.0, 7.0, 1300.62, {
			{-2264.5, 2843.5, 2765.453, 2765.128, 3474.392}, {3482.5, 3973.8, 2755.532, 2754.805, 3445.726}, {-4679.2, -286.8, 1247.205, 1247.198, 2029.570},
			{4525.8, -949.9, 1354.628, 1354.599, 2635.798}, {2949.1, 436.7, 1334.777, 1334.753, 1334.753}, {2546.0, -141.6, 2063.699, 2063.465, 2063.465},
			{-4426.4, -3886.7, 2722.609, 2722.340, 2722.576}, {-3652.3, -2338.3, 2385.607, 2384.986, 2384.986}, {4370.2, 1238.6, 2224.892, 2222.281, 2222.281},
			{2976.6, 621.2, 1335.471, 1335.473, 1335.473}}, 3.0, 0.6},
	};
	for (const FMission& M : Missions)
	{
		std::vector<uint8_t> FloorBytes, GroundBytes;
		GT_CHECK(GTHGReadFile(GTHGMissionFile(M.Id, "floor"), FloorBytes));
		GT_CHECK(GTHGReadFile(GTHGMissionFile(M.Id, "ground"), GroundBytes));
		const FGTEnuFrame Frame(M.Lat, M.Lon, M.H);
		FGTHeightGrid Floor, Ground;
		std::string Error;
		const auto T0 = std::chrono::steady_clock::now();
		const bool bOk = GTBuildFloorAndGroundGrids(FloorBytes.data(), FloorBytes.size(), GroundBytes.data(), GroundBytes.size(), Frame, Floor, Ground, Error);
		const double Ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - T0).count();
		GT_CHECK_MSG(bOk, "%s: %s", M.Id, Error.c_str());
		if (!bOk) { continue; }
		GT_INFO("%s: ENU grid %d x %d, cell %.4f m, east %.1f..%.1f, north %.1f..%.1f, built in %.0f ms", M.Id, Ground.Columns, Ground.Rows, Ground.CellSizeM,
			Ground.OriginEastM, Ground.OriginEastM + (Ground.Columns - 1) * Ground.CellSizeM, Ground.OriginNorthM, Ground.OriginNorthM + (Ground.Rows - 1) * Ground.CellSizeM, Ms);
		GT_CHECK(Ground.IsValid() && Floor.IsValid());
		GT_CHECK_EQ(Ground.Columns, Floor.Columns);
		GT_CHECK_EQ(Ground.Rows, Floor.Rows);
		GT_CHECK_NEAR(Ground.OriginEastM, Floor.OriginEastM, 0.0);
		GT_CHECK_NEAR(Ground.CellSizeM, Floor.CellSizeM, 0.0);

		double MaxAnalytic = 0.0, MaxGround = 0.0, MaxFloor = 0.0;
		for (const FGoldenPoint& P : M.Points)
		{
			double G = 0.0, F = 0.0;
			GT_CHECK_MSG(Ground.Sample(P.East, P.North, G) && Floor.Sample(P.East, P.North, F), "%s: (%.1f, %.1f) is outside the grid", M.Id, P.East, P.North);
			MaxAnalytic = std::max(MaxAnalytic, std::fabs(G - P.Analytic));
			MaxGround = std::max(MaxGround, std::fabs(G - P.Ground));
			MaxFloor = std::max(MaxFloor, std::fabs(F - P.Floor));
		}
		GT_INFO("%s: max |ground - analytic terrain| %.3f m, max |ground - generator| %.3f m, max |floor - generator| %.3f m", M.Id, MaxAnalytic, MaxGround, MaxFloor);
		// The ground follows the analytic terrain to within the baked raster's own error against the formula (set by its cell size:
		// the generator's golden ground differs from the formula by 2.6 m at 25 m cells for HALCYON), and the generator's own
		// two-pass samples to a fraction of a metre (the extra bilinear pass over the ENU nodes). Dropping the second placement
		// pass in the resampler moves the HALCYON figure from 0.41 m to 0.96 m, so the 0.6 m limit catches it.
		GT_CHECK_RANGE(MaxAnalytic, 0.0, M.AnalyticTol);
		GT_CHECK_RANGE(MaxGround, 0.0, M.GeneratorTol);
		GT_CHECK_RANGE(MaxFloor, 0.0, M.GeneratorTol);

		// The floor is never below the ground (the generator clamps it, and the floor is positioned by the ground raster).
		long long Below = 0;
		double WorstGap = 0.0;
		for (size_t I = 0; I < Ground.Heights.size(); ++I)
		{
			const double Gap = static_cast<double>(Floor.Heights[I]) - static_cast<double>(Ground.Heights[I]);
			if (Gap < -1e-3) { ++Below; WorstGap = std::min(WorstGap, Gap); }
		}
		GT_CHECK_MSG(Below == 0, "%s: %lld nodes have the floor below the ground (worst %.4f m)", M.Id, Below, WorstGap);
	}
}

GT_TEST(resampled_grid_rows_run_north_and_the_edge_rules_hold)
{
	std::vector<uint8_t> FloorBytes, GroundBytes;
	GT_CHECK(GTHGReadFile(GTHGMissionFile("synthetic_petrel", "floor"), FloorBytes));
	GT_CHECK(GTHGReadFile(GTHGMissionFile("synthetic_petrel", "ground"), GroundBytes));
	const FGTEnuFrame Frame(45.0, 7.0, 14.2);
	FGTHeightGrid Floor, Ground;
	std::string Error;
	GT_CHECK(GTBuildFloorAndGroundGrids(FloorBytes.data(), FloorBytes.size(), GroundBytes.data(), GroundBytes.size(), Frame, Floor, Ground, Error));
	// FGTHeightGrid row 0 is at OriginNorthM and rows go north: the node values must agree with a sample taken at their ENU position.
	const double LastNorth = Ground.OriginNorthM + (Ground.Rows - 1) * Ground.CellSizeM;
	double V = 0.0;
	GT_CHECK(Ground.Sample(Ground.OriginEastM, Ground.OriginNorthM, V)); GT_CHECK_NEAR(V, Ground.At(0, 0), 1e-4);
	GT_CHECK(Ground.Sample(Ground.OriginEastM, LastNorth, V));            GT_CHECK_NEAR(V, Ground.At(0, Ground.Rows - 1), 1e-4);
	// The fjord's water (12 m) runs through the middle of the box, so the origin of the box is low ground (about 14 m).
	double AtOrigin = 0.0;
	GT_CHECK(Ground.Sample(0.0, 0.0, AtOrigin));
	GT_CHECK_RANGE(AtOrigin, 12.0, 20.0);
	// Inside the box edge inset (1 m) and outside it.
	GT_CHECK(Ground.Sample(Ground.OriginEastM + 0.5, Ground.OriginNorthM + 0.5, V));
	GT_CHECK(!Ground.Sample(Ground.OriginEastM - 0.5, Ground.OriginNorthM + 0.5, V));
	GT_CHECK(!Ground.Sample(Ground.OriginEastM + 0.5, Ground.OriginNorthM - 0.5, V));
	// The grid covers the 2400 m box (a few metres lost to the inscribed rectangle).
	GT_CHECK_RANGE(Ground.OriginEastM, -1201.0, -1190.0);
	GT_CHECK_RANGE(Ground.OriginNorthM, -1201.0, -1190.0);
	GT_CHECK_RANGE(Ground.CellSizeM, 4.99, 5.01);
	// Refuse a frame that the raster does not contain.
	const FGTEnuFrame Far(-44.67, 167.93, 0.0);
	FGTHeightGrid Bad;
	FGTGeoGrid Geo;
	GT_CHECK(GTParseFobHgt1(GroundBytes.data(), GroundBytes.size(), Geo, Error));
	FGTEnuLayout Layout;
	GT_CHECK(!GTComputeEnuLayout(Geo, Far, 0.0, Layout, Error) || !GTResampleGeoGridToEnu(Geo, Far, Layout, Bad, Error));
	GT_CHECK(!Error.empty());
	GT_INFO("a frame on the other side of the earth is refused: %s", Error.c_str());
}

GT_TEST(radar_margin_on_the_resampled_floor_has_the_right_sign)
{
	std::vector<uint8_t> FloorBytes, GroundBytes;
	GT_CHECK(GTHGReadFile(GTHGMissionFile("synthetic_petrel", "floor"), FloorBytes));
	GT_CHECK(GTHGReadFile(GTHGMissionFile("synthetic_petrel", "ground"), GroundBytes));
	FGTHeightGrid Floor, Ground;
	std::string Error;
	GT_CHECK(GTBuildFloorAndGroundGrids(FloorBytes.data(), FloorBytes.size(), GroundBytes.data(), GroundBytes.size(), FGTEnuFrame(45.0, 7.0, 14.2), Floor, Ground, Error));
	FGTGridFloorQuery FloorQuery(&Floor);
	// A point the generator reports with floor 175.675 m (at (-25.5, 245.8), ground 114.95): 200 m is seen, 150 m is hidden.
	const FGTRadarSample Above = GTSampleRadar(&FloorQuery, -25.5, 245.8, 200.0);
	GT_CHECK(Above.bFloorKnown && Above.bSeen);
	GT_CHECK_RANGE(Above.MarginM, 23.0, 26.0);
	GT_CHECK_RANGE(Above.HiddenMarginM, -26.0, -23.0);   // HiddenMarginM is negative while seen
	const FGTRadarSample Below = GTSampleRadar(&FloorQuery, -25.5, 245.8, 150.0);
	GT_CHECK(Below.bFloorKnown && !Below.bSeen);
	GT_CHECK_RANGE(Below.HiddenMarginM, 24.0, 27.0);     // positive means hidden
	// Over the radar's own site the floor is the ground there (503.923 m): the ground raster at the radar's ENU position agrees.
	FGTGridGroundQuery GroundQuery(&Ground);
	double RadarGround = 0.0;
	GT_CHECK(GroundQuery.GetGroundHeightM(420.0329794, 720.0567267, RadarGround));
	GT_CHECK_NEAR(RadarGround, 503.923, 1.0);
	GT_INFO("ground under the radar site from the ENU grid: %.3f m (floor.json says 503.923 m)", RadarGround);
}

GT_TEST(resampled_grid_is_not_mirrored_north_south_on_an_asymmetric_raster)
{
	// FOBHGT1 row 0 is the NORTH edge; FGTHeightGrid::Sample wants rows running north (V = (North - OriginNorth) / cell). Build a 21 x 21
	// file about a 45 N 7 E frame, 2 km square (100 m cells), whose height is 3 m per column eastwards plus 40 m per row northwards, with
	// the 2 x 2 block of nodes at the NORTH-WEST corner raised to 900 m. A mirrored copy puts the block and the northward gradient in the south.
	const FGTEnuFrame Frame(45.0, 7.0, 0.0);
	double PerLon = 0.0, PerLat = 0.0;
	Frame.MetresPerDegree(PerLon, PerLat);
	const int N = 21;
	const double West = 7.0 - 1000.0 / PerLon, East = 7.0 + 1000.0 / PerLon, South = 45.0 - 1000.0 / PerLat, North = 45.0 + 1000.0 / PerLat;
	std::vector<uint8_t> B = {'F', 'O', 'B', 'H', 'G', 'T', '1', 0};
	GTHGPut32(B, N); GTHGPut32(B, N);
	GTHGPut64(B, West); GTHGPut64(B, South); GTHGPut64(B, East); GTHGPut64(B, North);
	for (int Row = 0; Row < N; ++Row)
	{
		for (int Col = 0; Col < N; ++Col)
		{
			float H = 3.0f * static_cast<float>(Col) + 40.0f * static_cast<float>(N - 1 - Row);
			if (Row <= 1 && Col <= 1) { H = 900.0f; }
			GTHGPutFloat(B, H);
		}
	}
	FGTHeightGrid Grid;
	std::string Error;
	GT_CHECK_MSG(GTBuildHeightGridFromFobHgt1(B.data(), B.size(), Frame, nullptr, Grid, Error), "%s", Error.c_str());
	if (!Grid.IsValid()) { return; }
	auto Gradient = [](double East_, double North_) { return 3.0 * (East_ + 1000.0) / 100.0 + 40.0 * (North_ + 1000.0) / 100.0; };
	double NW = 0, NE = 0, SW = 0, SE = 0;
	GT_CHECK(Grid.Sample(-950.0, 880.0, NW));
	GT_CHECK(Grid.Sample(880.0, 880.0, NE));
	GT_CHECK(Grid.Sample(-950.0, -950.0, SW));
	GT_CHECK(Grid.Sample(880.0, -950.0, SE));
	GT_INFO("grid %d x %d, cell %.1f m; NW %.1f  NE %.1f  SW %.1f  SE %.1f (spike block in the NW; heights rise to the north and east)", Grid.Columns, Grid.Rows, Grid.CellSizeM, NW, NE, SW, SE);
	GT_CHECK_RANGE(NW, 800.0, 900.0);   // 862: 20 percent of the way from the 900 m block to the gradient row below
	GT_CHECK_NEAR(NE, Gradient(880.0, 880.0), 10.0);
	GT_CHECK_NEAR(SW, Gradient(-950.0, -950.0), 10.0);
	GT_CHECK_NEAR(SE, Gradient(880.0, -950.0), 10.0);
	GT_CHECK(NE > SE + 500.0 && NE > SW + 500.0);   // north is high
	// In-memory orientation: row 0 is the SOUTH row (lowest), the last row the north row.
	GT_CHECK(Grid.At(0, 0) < 60.0f && Grid.At(0, Grid.Rows - 1) > 600.0f);
}
