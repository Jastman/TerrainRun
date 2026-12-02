// Scan layouts (the boxes that stand over a Gaussian-splat target): the layout-to-compound transform, validity, the Scan's focus
// and the wider, higher Scan arc. Plain C++, header-only. The JSON reading lives in the Unreal actor and is not covered here.
#include <cmath>
#include <limits>
#include <string>

#include "Cameras/GTCinematicShots.h"
#include "Greybox/GTRelayCompound.h"
#include "GTTestHarness.h"
#include "GTTestSupport.h"

namespace
{
	FGTRelayLayoutPart LayoutPart(const char* Name, EGTPartShape Shape, double East, double North, double Base, double SizeX, double SizeY, double Height, double HeadingDeg)
	{
		FGTRelayLayoutPart P;
		P.Name = Name;
		P.Shape = Shape;
		P.EastM = East;
		P.NorthM = North;
		P.BaseM = Base;
		P.SizeXM = SizeX;
		P.SizeYM = SizeY;
		P.HeightM = Height;
		P.HeadingDeg = HeadingDeg;
		return P;
	}

	/** A small layout: a box, then the pick (so the pick is not index 0), one pick component. */
	FGTRelayLayout SmallLayout()
	{
		FGTRelayLayout L;
		L.Name = "Small";
		L.Parts.push_back(LayoutPart("Shed", EGTPartShape::Box, 0.0, 20.0, -1.0, 8.0, 12.0, 4.0, 90.0));
		L.Parts.push_back(LayoutPart("Tower", EGTPartShape::Mast, 10.0, 0.0, 2.0, 4.0, 6.0, 10.0, 30.0));
		FGTRelayLayoutComponent C;
		C.Info.Name = "Cap";
		C.Info.Role = "Top of the tower";
		C.Info.Spec = "2 m cap";
		C.SideM = 1.0;
		C.AlongM = -2.0;
		C.ZM = 14.0;
		C.SizeXM = 1.0;
		C.SizeYM = 2.0;
		C.SizeZM = 3.0;
		C.PitchDegrees = 15.0;
		L.Components.push_back(C);
		return L;
	}

	/** The telescope's shape: a round bowl sunk below the anchor ground, a pick cabin over it, a hall off to one side. */
	FGTRelayLayout BowlLayout()
	{
		FGTRelayLayout L;
		L.Name = "Bowl";
		L.Parts.push_back(LayoutPart("Dish", EGTPartShape::Round, -0.6, -1.2, -28.5, 57.0, 999.0, 28.5, 0.0));
		L.Parts.push_back(LayoutPart("Cabin", EGTPartShape::Mast, -0.9, -2.4, 6.0, 4.7, 4.4, 8.7, 52.0));
		L.Parts.push_back(LayoutPart("Hall", EGTPartShape::Box, 33.2, 16.7, 1.0, 19.0, 6.0, 10.3, 60.0));
		FGTRelayLayoutComponent Horn;
		Horn.Info.Name = "Feed horn";
		Horn.ZM = 13.9;
		Horn.SizeXM = 1.0;
		Horn.SizeYM = 1.0;
		Horn.SizeZM = 1.6;
		L.Components.push_back(Horn);
		return L;
	}
}

GT_TEST(scan_layout_turns_scales_and_lifts_the_parts)
{
	GTTest::FFlatGround Ground(100.0);
	const FGTRelayLayout Layout = SmallLayout();
	std::string Why;
	GT_CHECK_MSG(Layout.IsValid(&Why), "%s", Why.c_str());

	FGTLayoutPlacement Place;
	Place.YawRadians = GT::DegToRad(90.0);
	Place.Scale = 2.0;
	Place.VerticalOffsetM = 5.0;
	const FGTRelayCompound C = GTBuildRelayCompoundFromLayout(Layout, 1000.0, 2000.0, Place, &Ground);

	GT_CHECK_EQ(C.Parts.size(), 2);
	GT_CHECK_EQ(C.MastIndex, 1);
	GT_CHECK_NEAR(C.CenterGroundM, 100.0, 1e-9);
	GT_CHECK_NEAR(C.MastTopM(), 20.0, 1e-9);   // 10 m tall, scale 2

	// Clockwise yaw of 90 degrees: a part east of the anchor ends up south of it, a part north of the anchor ends up east, all doubled.
	const FGTRelayPart& Shed = C.Parts[0];
	GT_CHECK_NEAR(Shed.EastM, 1000.0 + 40.0, 1e-9);
	GT_CHECK_NEAR(Shed.NorthM, 2000.0, 1e-9);
	GT_CHECK_NEAR(Shed.GroundM, 100.0 + 5.0 + (-1.0 * 2.0), 1e-9);   // anchor ground + vertical offset + base * scale
	GT_CHECK_NEAR(Shed.SizeXM, 16.0, 1e-9);
	GT_CHECK_NEAR(Shed.SizeYM, 24.0, 1e-9);
	GT_CHECK_NEAR(Shed.HeightM, 8.0, 1e-9);
	GT_CHECK_NEAR(Shed.HeadingRadians, GT::DegToRad(180.0), 1e-9);   // 90 degrees + the yaw
	GT_CHECK(Shed.bGroundKnown && Shed.Shape == EGTPartShape::Box);

	const FGTRelayPart& Tower = C.Parts[1];
	GT_CHECK_NEAR(Tower.EastM, 1000.0, 1e-9);
	GT_CHECK_NEAR(Tower.NorthM, 2000.0 - 20.0, 1e-9);
	GT_CHECK_NEAR(Tower.GroundM, 100.0 + 5.0 + 2.0 * 2.0, 1e-9);
	GT_CHECK_NEAR(Tower.SizeXM, 8.0, 1e-9);
	GT_CHECK_NEAR(Tower.SizeYM, 12.0, 1e-9);
	GT_CHECK_NEAR(Tower.HeadingRadians, GT::DegToRad(120.0), 1e-9);
	GT_CHECK(Tower.bGroundKnown && Tower.Shape == EGTPartShape::Mast && Tower.Name == "Tower");

	// No yaw, no scale, no lift: the numbers are the layout's own.
	const FGTRelayCompound Plain = GTBuildRelayCompoundFromLayout(Layout, 0.0, 0.0, FGTLayoutPlacement(), &Ground);
	GT_CHECK_NEAR(Plain.Parts[0].EastM, 0.0, 1e-9);
	GT_CHECK_NEAR(Plain.Parts[0].NorthM, 20.0, 1e-9);
	GT_CHECK_NEAR(Plain.Parts[1].GroundM, 102.0, 1e-9);
	GT_CHECK_NEAR(Plain.Parts[1].HeadingRadians, GT::DegToRad(30.0), 1e-9);
}

GT_TEST(scan_layout_yaw_keeps_distances_about_the_anchor)
{
	GTTest::FFlatGround Ground(0.0);
	const FGTRelayLayout Layout = BowlLayout();
	FGTLayoutPlacement Place;
	Place.YawRadians = GT::DegToRad(37.0);
	const FGTRelayCompound A = GTBuildRelayCompoundFromLayout(Layout, 10.0, -20.0, FGTLayoutPlacement(), &Ground);
	const FGTRelayCompound B = GTBuildRelayCompoundFromLayout(Layout, 10.0, -20.0, Place, &Ground);
	GT_CHECK_EQ(A.Parts.size(), B.Parts.size());
	for (size_t I = 0; I < A.Parts.size(); ++I)
	{
		GT_CHECK_NEAR(std::hypot(A.Parts[I].EastM - 10.0, A.Parts[I].NorthM + 20.0), std::hypot(B.Parts[I].EastM - 10.0, B.Parts[I].NorthM + 20.0), 1e-9);
		GT_CHECK_NEAR(B.Parts[I].HeadingRadians - A.Parts[I].HeadingRadians, GT::DegToRad(37.0), 1e-9);
	}
}

GT_TEST(scan_layout_component_heights_count_from_the_pick_base)
{
	GTTest::FFlatGround Ground(100.0);
	const FGTRelayLayout Layout = SmallLayout();
	FGTLayoutPlacement Place;
	Place.Scale = 2.0;
	const FGTRelayCompound C = GTBuildRelayCompoundFromLayout(Layout, 0.0, 0.0, Place, &Ground);
	GT_CHECK_EQ(C.MastComponents.size(), 1);
	const FGTRelayComponent& P = C.MastComponents[0];
	// ZM 14 is above the anchor ground; the pick stands on base 2, so the piece is 12 m above the pick's ground, 24 m at scale 2.
	GT_CHECK_NEAR(P.UpM, 24.0, 1e-9);
	GT_CHECK_NEAR(P.Info.HeightM, P.UpM, 1e-9);
	GT_CHECK_NEAR(P.SideM, 2.0, 1e-9);
	GT_CHECK_NEAR(P.AlongM, -4.0, 1e-9);
	GT_CHECK_NEAR(P.SizeXM, 2.0, 1e-9);
	GT_CHECK_NEAR(P.SizeYM, 4.0, 1e-9);
	GT_CHECK_NEAR(P.SizeZM, 6.0, 1e-9);
	GT_CHECK_NEAR(P.PitchDegrees, 15.0, 1e-9);   // an angle, not a length
	GT_CHECK(P.Info.Name == "Cap" && P.Info.Role == "Top of the tower" && P.Info.Spec == "2 m cap");

	// A pick sunk below the anchor ground still measures from its own base: the telescope's feed horn.
	const FGTRelayCompound Bowl = GTBuildRelayCompoundFromLayout(BowlLayout(), 0.0, 0.0, FGTLayoutPlacement(), &Ground);
	GT_CHECK_NEAR(Bowl.MastComponents[0].UpM, 13.9 - 6.0, 1e-9);
}

GT_TEST(scan_layout_round_part_keeps_a_circular_footprint)
{
	GTTest::FFlatGround Ground(50.0);
	FGTLayoutPlacement Place;
	Place.Scale = 1.5;
	Place.VerticalOffsetM = 2.0;
	const FGTRelayCompound C = GTBuildRelayCompoundFromLayout(BowlLayout(), 0.0, 0.0, Place, &Ground);
	const FGTRelayPart& Dish = C.Parts[0];
	GT_CHECK(Dish.Shape == EGTPartShape::Round);
	GT_CHECK_NEAR(Dish.SizeXM, 57.0 * 1.5, 1e-9);
	GT_CHECK_NEAR(Dish.SizeYM, Dish.SizeXM, 1e-9);   // the layout's size_y (999) is ignored for a round part
	// The bowl is sunk: its base is below the anchor ground and its rim (base + height) is level with the anchor ground plus the lift.
	GT_CHECK_NEAR(Dish.GroundM + Dish.HeightM, 50.0 + 2.0, 1e-9);
	GT_CHECK_NEAR(Dish.GroundM, 50.0 + 2.0 - 28.5 * 1.5, 1e-9);
}

GT_TEST(scan_layout_rejects_bad_layouts_and_builds_nothing)
{
	GTTest::FFlatGround Ground(100.0);
	std::string Why;
	GT_CHECK(SmallLayout().IsValid());
	GT_CHECK(SmallLayout().IsValid(&Why) && Why.empty());

	auto ExpectInvalid = [&](const FGTRelayLayout& L, const char* WordInReason)
	{
		std::string Reason;
		GT_CHECK_MSG(!L.IsValid(&Reason), "layout should be invalid (%s)", WordInReason);
		GT_CHECK_MSG(Reason.find(WordInReason) != std::string::npos, "reason '%s' lacks '%s'", Reason.c_str(), WordInReason);
		GT_CHECK(!L.IsValid());   // the reason pointer is optional
		const FGTRelayCompound C = GTBuildRelayCompoundFromLayout(L, 5.0, 6.0, FGTLayoutPlacement(), &Ground);
		GT_CHECK(C.Parts.empty() && C.MastComponents.empty() && C.MastIndex == -1);
		GT_CHECK_NEAR(C.CenterEastM, 5.0, 0.0);
		GT_CHECK_NEAR(C.CenterNorthM, 6.0, 0.0);
		GT_CHECK_NEAR(C.CenterGroundM, 100.0, 1e-9);
		// Nothing to focus on: the Scan keeps orbiting the compound centre.
		GT_CHECK(!C.bFocusOnPick);
		GT_CHECK_NEAR(C.ScanFocus().X, 5.0, 0.0);
		GT_CHECK_NEAR(C.ScanFocus().Y, 6.0, 0.0);
		GT_CHECK_NEAR(C.MastTopM(), 0.0, 0.0);
	};

	{ FGTRelayLayout L; ExpectInvalid(L, "no structures"); }
	{ FGTRelayLayout L = SmallLayout(); L.Parts[1].Shape = EGTPartShape::Box; ExpectInvalid(L, "mast"); }
	{ FGTRelayLayout L = SmallLayout(); L.Parts[0].Shape = EGTPartShape::Mast; ExpectInvalid(L, "mast"); }
	{ FGTRelayLayout L = SmallLayout(); L.Parts[0].SizeXM = 0.0; ExpectInvalid(L, "size"); }
	{ FGTRelayLayout L = SmallLayout(); L.Parts[0].HeightM = -3.0; ExpectInvalid(L, "size"); }
	{ FGTRelayLayout L = SmallLayout(); L.Parts[1].SizeYM = std::numeric_limits<double>::quiet_NaN(); ExpectInvalid(L, "size"); }
	{ FGTRelayLayout L = SmallLayout(); L.Parts[0].EastM = std::numeric_limits<double>::infinity(); ExpectInvalid(L, "non-finite"); }
	{ FGTRelayLayout L = SmallLayout(); L.Parts[0].HeadingDeg = std::numeric_limits<double>::quiet_NaN(); ExpectInvalid(L, "non-finite"); }
	{ FGTRelayLayout L = SmallLayout(); L.Components[0].SizeZM = 0.0; ExpectInvalid(L, "component"); }
	{ FGTRelayLayout L = SmallLayout(); L.Components[0].ZM = std::numeric_limits<double>::quiet_NaN(); ExpectInvalid(L, "component"); }
	{ FGTRelayLayout L = SmallLayout(); L.ScanRadiusScale = 0.1; ExpectInvalid(L, "radius"); }
	{ FGTRelayLayout L = SmallLayout(); L.ScanRadiusScale = 9.0; ExpectInvalid(L, "radius"); }
	{ FGTRelayLayout L = SmallLayout(); L.ScanRadiusScale = std::numeric_limits<double>::quiet_NaN(); ExpectInvalid(L, "radius"); }
	{ FGTRelayLayout L = SmallLayout(); L.ScanHeightAddM = 500.0; ExpectInvalid(L, "height"); }
	{ FGTRelayLayout L = SmallLayout(); L.ScanHeightAddM = -60.0; ExpectInvalid(L, "height"); }
	{ FGTRelayLayout L = SmallLayout(); L.ScanHeightAddM = std::numeric_limits<double>::infinity(); ExpectInvalid(L, "height"); }

	// The limits themselves are allowed (a castle needs a wide, high orbit).
	FGTRelayLayout Edge = SmallLayout();
	Edge.ScanRadiusScale = 8.0;
	Edge.ScanHeightAddM = 400.0;
	GT_CHECK(Edge.IsValid());
	Edge.ScanRadiusScale = 0.25;
	Edge.ScanHeightAddM = -50.0;
	GT_CHECK(Edge.IsValid());
}

GT_TEST(scan_layout_focus_is_the_pick_footprint_at_its_own_ground)
{
	GTTest::FFlatGround Ground(50.0);
	FGTLayoutPlacement Place;
	Place.VerticalOffsetM = 3.0;
	const FGTRelayCompound C = GTBuildRelayCompoundFromLayout(SmallLayout(), 100.0, 200.0, Place, &Ground);
	GT_CHECK(C.bFocusOnPick);
	const FGTVec3 Focus = C.ScanFocus();
	GT_CHECK_NEAR(Focus.X, 110.0, 1e-9);   // the tower at east 10
	GT_CHECK_NEAR(Focus.Y, 200.0, 1e-9);
	GT_CHECK_NEAR(Focus.Z, 50.0 + 3.0 + 2.0, 1e-9);   // anchor ground + lift + the tower's base

	// The default compound has no focus of its own: the Scan orbits its centre, as it always did.
	GTTest::FRollingGround Rolling;
	const FGTRelayCompound D = GTBuildRelayCompound(30.0, -40.0, 0.7, &Rolling);
	GT_CHECK(!D.bFocusOnPick);
	GT_CHECK_NEAR(D.ScanFocus().X, 30.0, 0.0);
	GT_CHECK_NEAR(D.ScanFocus().Y, -40.0, 0.0);
	GT_CHECK_NEAR(D.ScanFocus().Z, D.CenterGroundM, 0.0);
	GT_CHECK_EQ(D.Parts.size(), 4);
	GT_CHECK_EQ(D.MastIndex, 3);
	GT_CHECK_NEAR(D.MastTopM(), 26.0, 0.0);
	GT_CHECK_NEAR(D.ScanRadiusScale, 1.0, 0.0);
	GT_CHECK_NEAR(D.ScanHeightAddM, 0.0, 0.0);
}

GT_TEST(scan_layout_carries_the_scan_knobs)
{
	GTTest::FFlatGround Ground(0.0);
	FGTRelayLayout L = SmallLayout();
	L.ScanRadiusScale = 1.8;
	L.ScanHeightAddM = 40.0;
	const FGTRelayCompound C = GTBuildRelayCompoundFromLayout(L, 0.0, 0.0, FGTLayoutPlacement(), &Ground);
	GT_CHECK_NEAR(C.ScanRadiusScale, 1.8, 0.0);
	GT_CHECK_NEAR(C.ScanHeightAddM, 40.0, 0.0);
	// A layout without knobs leaves the booth arc.
	const FGTRelayCompound Plain = GTBuildRelayCompoundFromLayout(SmallLayout(), 0.0, 0.0, FGTLayoutPlacement(), &Ground);
	GT_CHECK_NEAR(Plain.ScanRadiusScale, 1.0, 0.0);
	GT_CHECK_NEAR(Plain.ScanHeightAddM, 0.0, 0.0);
}

GT_TEST(scan_layout_classification_follows_the_built_ground_and_heights)
{
	GTTest::FFlatGround Ground(100.0);
	GTTest::FFlatFloor Floor(120.0);
	FGTLayoutPlacement Place;
	Place.Scale = 2.0;
	Place.VerticalOffsetM = 5.0;
	const FGTRelayCompound C = GTBuildRelayCompoundFromLayout(SmallLayout(), 0.0, 0.0, Place, &Ground);
	const std::vector<FGTStructureInfo> Info = GTClassifyRelayCompound(C, &Floor);
	GT_CHECK_EQ(Info.size(), 2);
	// Shed: ground 100 + 5 - 2 = 103, 8 m tall -> roof 111 under the 120 m floor: hidden by 9.
	GT_CHECK(Info[0].bFloorKnown && !Info[0].bSeen);
	GT_CHECK_NEAR(Info[0].HiddenMarginM, 120.0 - 111.0, 1e-9);
	// Tower: ground 100 + 5 + 4 = 109, 20 m tall -> roof 129 over the floor: seen, by 9.
	GT_CHECK(Info[1].bFloorKnown && Info[1].bSeen);
	GT_CHECK_NEAR(Info[1].HiddenMarginM, 120.0 - 129.0, 1e-9);
	GT_CHECK_NEAR(Info[1].HeightM, 20.0, 1e-9);
	GT_CHECK(Info[1].Name == "Tower" && Info[1].Category == EGTStructureCategory::Shelter);
}

GT_TEST(scan_arc_widens_and_rises_with_the_layout_knobs)
{
	const FGTVec3 Centre(10.0, -20.0, 300.0);
	const double Start = 0.8;
	for (double T : {0.0, 0.1, 0.25, 0.5, 0.7, 0.85, 1.0})
	{
		const FGTChaseCameraPose Booth = GTShots::Scan(Centre, 34.0, Start, T);
		const FGTChaseCameraPose Same = GTShots::Scan(Centre, 34.0, Start, T, 1.0, 0.0);
		const FGTChaseCameraPose Wide = GTShots::Scan(Centre, 34.0, Start, T, 1.8, 40.0);
		// The defaults ARE the booth arc.
		GT_CHECK_NEAR(Same.PositionM.X, Booth.PositionM.X, 0.0);
		GT_CHECK_NEAR(Same.PositionM.Y, Booth.PositionM.Y, 0.0);
		GT_CHECK_NEAR(Same.PositionM.Z, Booth.PositionM.Z, 0.0);
		// Same angle, radius times the scale, height plus the add.
		const double BoothR = std::hypot(Booth.PositionM.X - Centre.X, Booth.PositionM.Y - Centre.Y);
		const double WideR = std::hypot(Wide.PositionM.X - Centre.X, Wide.PositionM.Y - Centre.Y);
		GT_CHECK_NEAR(BoothR, GTShots::ScanRadiusM(T), 1e-9);
		GT_CHECK_NEAR(WideR, GTShots::ScanRadiusM(T) * 1.8, 1e-9);
		GT_CHECK_NEAR(std::atan2(Wide.PositionM.Y - Centre.Y, Wide.PositionM.X - Centre.X), std::atan2(Booth.PositionM.Y - Centre.Y, Booth.PositionM.X - Centre.X), 1e-9);
		GT_CHECK_NEAR(Wide.PositionM.Z - Booth.PositionM.Z, 40.0, 1e-9);
		// Both still look at the same point, half way up the pick.
		const FGTVec3 Aim = Centre + FGTVec3(0.0, 0.0, 0.5 * 34.0);
		GT_CHECK((Aim - Wide.PositionM).GetSafeNormal().Dot(Wide.ForwardDir) > 0.99999);
		GT_CHECK((Aim - Booth.PositionM).GetSafeNormal().Dot(Booth.ForwardDir) > 0.99999);
	}
}

GT_TEST(scan_shot_orbits_the_scan_centre_only_when_it_is_set)
{
	GTTest::FFlatGround Ground(-1000.0);   // far below the camera: the terrain clearance never lifts, so the heights are exact
	GTShots::FGTShotContext X;
	X.CompoundCenter = FGTVec3(0.0, 0.0, 0.0);
	X.ScanCenter = FGTVec3(300.0, -200.0, 0.0);
	X.MastTopM = 26.0;
	X.ScanStartAngleRadians = 0.4;
	X.Ground = &Ground;
	for (double T : {0.0, 0.3, 0.6, 1.0})
	{
		X.bScanCenter = false;
		const FGTChaseCameraPose AtAnchor = GTShots::ScanShot(X, T);
		GT_CHECK_NEAR(std::hypot(AtAnchor.PositionM.X, AtAnchor.PositionM.Y), GTShots::ScanRadiusM(T), 1e-9);

		X.bScanCenter = true;
		const FGTChaseCameraPose AtScan = GTShots::ScanShot(X, T);
		GT_CHECK_NEAR(std::hypot(AtScan.PositionM.X - 300.0, AtScan.PositionM.Y + 200.0), GTShots::ScanRadiusM(T), 1e-9);

		X.ScanRadiusScale = 1.8;
		X.ScanHeightAddM = 40.0;
		const FGTChaseCameraPose Wide = GTShots::ScanShot(X, T);
		GT_CHECK_NEAR(std::hypot(Wide.PositionM.X - 300.0, Wide.PositionM.Y + 200.0), GTShots::ScanRadiusM(T) * 1.8, 1e-9);
		GT_CHECK_NEAR(Wide.PositionM.Z - AtScan.PositionM.Z, 40.0, 1e-9);
		X.ScanRadiusScale = 1.0;
		X.ScanHeightAddM = 0.0;
	}
}

GT_TEST(scan_shot_over_a_hill_still_clears_the_terrain_with_the_wide_arc)
{
	// A hilltop at the scan centre (a castle on its hill) with the scan centre deliberately set at z 0, well below the summit: the camera
	// has to rise, and the wide, high arc then stays above the ground plus the margin and still looks at the pick.
	struct FHill final : IGTGroundQuery
	{
		bool GetGroundHeightM(double E, double N, double& Out) const override
		{
			const double D = std::hypot(E, N);
			Out = D < 150.0 ? 60.0 * (1.0 - D / 150.0) : 0.0;
			return true;
		}
	};
	FHill Hill;
	GTShots::FGTShotContext X;
	X.CompoundCenter = FGTVec3(0.0, 0.0, 0.0);
	X.ScanCenter = FGTVec3(0.0, 0.0, 0.0);
	X.bScanCenter = true;
	X.MastTopM = 34.0;
	X.ScanRadiusScale = 1.8;
	X.ScanHeightAddM = 40.0;
	X.Ground = &Hill;
	for (int K = 0; K <= 20; ++K)
	{
		const FGTChaseCameraPose P = GTShots::ScanShot(X, K / 20.0);
		double G = 0.0;
		GT_CHECK(Hill.GetGroundHeightM(P.PositionM.X, P.PositionM.Y, G));
		GT_CHECK_MSG(P.PositionM.Z >= G + X.Clearance.MarginM - 1e-9, "t=%.2f camera %.1f m over ground %.1f m", K / 20.0, P.PositionM.Z, G);
		GT_CHECK(!P.PositionM.ContainsNaN() && !P.ForwardDir.ContainsNaN());
		const FGTVec3 Aim = X.ScanCenter + FGTVec3(0.0, 0.0, 0.5 * X.MastTopM);
		GT_CHECK((Aim - P.PositionM).GetSafeNormal().Dot(P.ForwardDir) > 0.99999);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// TR-01 GLASS CANYON (2026-11-29): a scan layout over a real BUILDING (scene target): the radar floor is read on the street in front of it (probe), and the Acquire and Recap
// cameras have knobs of their own, because a skyscraper far above the aircraft and next to the relay is not a castle on a hill.
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(scan_layout_floor_probe_reads_the_street_not_the_building_footprint)
{
	// The surface-raster floor over a building is its own roof (here 400 m inside a 20 m half-width footprint); on the street the radar horizon is 80 m.
	struct FBuildingFloor final : IGTFloorQuery
	{
		bool GetFloorHeightM(double E, double N, double& Out) const override { Out = (std::fabs(E) < 20.0 && std::fabs(N) < 20.0) ? 400.0 : 80.0; return true; }
	};
	GTTest::FFlatGround Ground(0.0);
	FBuildingFloor Floor;
	FGTRelayLayout L;
	L.Name = "Tower";
	FGTRelayLayoutPart Low = LayoutPart("Podium", EGTPartShape::Box, 0.0, 0.0, 0.0, 30.0, 30.0, 50.0, 0.0);
	FGTRelayLayoutPart Tall = LayoutPart("Shaft", EGTPartShape::Mast, 0.0, 0.0, 50.0, 30.0, 30.0, 300.0, 0.0);
	FGTRelayLayoutPart Probed = Tall;
	Probed.Name = "Probed shaft";
	Probed.bHasProbe = true;
	Probed.ProbeEastM = 40.0;
	Probed.ProbeNorthM = 0.0;
	L.Parts = {Low, Probed};
	std::string Why;
	GT_CHECK_MSG(L.IsValid(&Why), "%s", Why.c_str());
	const FGTRelayCompound C = GTBuildRelayCompoundFromLayout(L, 0.0, 0.0, FGTLayoutPlacement(), &Ground);
	const std::vector<FGTStructureInfo> Info = GTClassifyRelayCompound(C, &Floor);
	GT_CHECK_EQ(Info.size(), 2);
	GT_CHECK(Info[0].bFloorKnown && !Info[0].bSeen);                       // no probe: the 400 m roof floor says hidden (the 50 m podium)
	GT_CHECK_NEAR(Info[0].HiddenMarginM, 400.0 - 50.0, 1e-9);
	GT_CHECK(Info[1].bFloorKnown && Info[1].bSeen);                        // probe on the street: the 350 m roof is above the 80 m horizon
	GT_CHECK_NEAR(Info[1].HiddenMarginM, 80.0 - 350.0, 1e-9);
	// Without the probe the same shaft would read hidden (400 m): the reason the probe exists.
	FGTRelayLayout Plain = L;
	Plain.Parts[1].bHasProbe = false;
	const std::vector<FGTStructureInfo> PlainInfo = GTClassifyRelayCompound(GTBuildRelayCompoundFromLayout(Plain, 0.0, 0.0, FGTLayoutPlacement(), &Ground), &Floor);
	GT_CHECK(!PlainInfo[1].bSeen);
}

GT_TEST(scan_layout_floor_probe_turns_and_scales_with_the_placement)
{
	GTTest::FFlatGround Ground(0.0);
	FGTRelayLayout L = SmallLayout();
	L.Parts[1].bHasProbe = true;
	L.Parts[1].ProbeEastM = 10.0;
	L.Parts[1].ProbeNorthM = 0.0;
	FGTLayoutPlacement Place;
	Place.YawRadians = GT::DegToRad(90.0);
	Place.Scale = 2.0;
	const FGTRelayCompound C = GTBuildRelayCompoundFromLayout(L, 100.0, 200.0, Place, &Ground);
	GT_CHECK(C.MastIndex == 1 && C.Parts[1].bHasProbe && !C.Parts[0].bHasProbe);
	// East 10 m under a 90 degree compass turn and a scale of 2 is 20 m south of the anchor, like every other layout position.
	GT_CHECK_NEAR(C.Parts[1].ProbeEastM, 100.0, 1e-9);
	GT_CHECK_NEAR(C.Parts[1].ProbeNorthM, 200.0 - 20.0, 1e-9);
	// A non-finite probe makes the layout invalid.
	FGTRelayLayout Bad = L;
	Bad.Parts[1].ProbeEastM = std::numeric_limits<double>::infinity();
	GT_CHECK(!Bad.IsValid());
}

GT_TEST(scan_layout_acquire_and_recap_knobs_default_to_the_booth_and_are_range_checked)
{
	GTTest::FFlatGround Ground(0.0);
	FGTRelayLayout L = SmallLayout();
	// A layout without the new knobs behaves exactly as before: the Acquire lift follows the Scan lift, nothing else is asked for.
	L.ScanHeightAddM = 40.0;
	FGTRelayCompound C = GTBuildRelayCompoundFromLayout(L, 0.0, 0.0, FGTLayoutPlacement(), &Ground);
	GT_CHECK_NEAR(C.AcquireEyeAddM, 40.0, 0.0);
	GT_CHECK_NEAR(C.AcquireBackM, 0.0, 0.0);
	GT_CHECK_NEAR(C.AcquireStencilM, 0.0, 0.0);
	GT_CHECK_NEAR(C.AcquireMarginM, 0.0, 0.0);
	GT_CHECK_NEAR(C.RecapRadiusM, 0.0, 0.0);
	// The Acquire eye can be set apart from the Scan lift, and the other knobs are carried through.
	L.bHasAcquireEyeAdd = true;
	L.AcquireEyeAddM = 0.0;
	L.AcquireBackM = 160.0;
	L.AcquireStencilM = 10.0;
	L.AcquireMarginM = 12.0;
	L.RecapRadiusM = 200.0;
	L.RecapHeightM = 250.0;
	L.RecapLookM = 150.0;
	std::string Why;
	GT_CHECK_MSG(L.IsValid(&Why), "%s", Why.c_str());
	C = GTBuildRelayCompoundFromLayout(L, 0.0, 0.0, FGTLayoutPlacement(), &Ground);
	GT_CHECK_NEAR(C.AcquireEyeAddM, 0.0, 0.0);
	GT_CHECK_NEAR(C.ScanHeightAddM, 40.0, 0.0);
	GT_CHECK_NEAR(C.AcquireBackM, 160.0, 0.0);
	GT_CHECK_NEAR(C.AcquireStencilM, 10.0, 0.0);
	GT_CHECK_NEAR(C.AcquireMarginM, 12.0, 0.0);
	GT_CHECK_NEAR(C.RecapRadiusM, 200.0, 0.0);
	GT_CHECK_NEAR(C.RecapHeightM, 250.0, 0.0);
	GT_CHECK_NEAR(C.RecapLookM, 150.0, 0.0);
	// Out-of-range knobs are rejected.
	for (int Which = 0; Which < 7; ++Which)
	{
		FGTRelayLayout Bad = L;
		switch (Which)
		{
		case 0: Bad.AcquireEyeAddM = 500.0; break;
		case 1: Bad.AcquireBackM = 700.0; break;
		case 2: Bad.AcquireStencilM = 41.0; break;
		case 3: Bad.AcquireMarginM = -1.0; break;
		case 4: Bad.RecapRadiusM = 2500.0; break;
		case 5: Bad.RecapHeightM = 1500.0; break;
		default: Bad.RecapLookM = std::numeric_limits<double>::quiet_NaN(); break;
		}
		GT_CHECK_MSG(!Bad.IsValid(), "knob %d out of range was accepted", Which);
	}
}

GT_TEST(acquire_shot_back_override_and_recap_orbit_follow_the_layout_knobs)
{
	GTTest::FFlatGround Ground(0.0);
	const FGTVec3 Aircraft(0.0, 0.0, 9.0);
	const FGTVec3 Aim(60.0, 0.0, 250.0);            // a tall target ahead and far above the aircraft
	const FGTVec3 Heading(1.0, 0.0, 0.0);
	// Default: the height rule puts the eye 40 m behind the aircraft (the aim is above it).
	const FGTChaseCameraPose Near0 = GTShots::AcquireShot(Aircraft, Aim, Heading, 0.0, &Ground, GTShots::FGTShotClearance());
	GT_CHECK_NEAR(Near0.PositionM.X, -40.0, 1e-6);
	// The override puts it where the layout says, and the creep still closes in by a fifth.
	const FGTChaseCameraPose Far0 = GTShots::AcquireShot(Aircraft, Aim, Heading, 0.0, &Ground, GTShots::FGTShotClearance(), 0.0, 160.0);
	const FGTChaseCameraPose Far8 = GTShots::AcquireShot(Aircraft, Aim, Heading, 8.0, &Ground, GTShots::FGTShotClearance(), 0.0, 160.0);
	GT_CHECK_NEAR(Far0.PositionM.X, -160.0, 1e-6);
	GT_CHECK_NEAR(Far8.PositionM.X, -128.0, 1e-6);
	GT_CHECK((Aim - Far0.PositionM).GetSafeNormal().Dot(Far0.ForwardDir) > 0.99999);
	// A tall wall beside the eye lifts it with the default stencil and not with a tight one (a street between walls).
	struct FWall final : IGTGroundQuery
	{
		bool GetGroundHeightM(double, double N, double& Out) const override { Out = (std::fabs(N) > 20.0 && std::fabs(N) < 60.0) ? 300.0 : 0.0; return true; }   // a 40 m wide street between 300 m walls
	};
	FWall Wall;
	GTShots::FGTShotClearance Tight;
	Tight.StencilRadiusM = 8.0;
	Tight.MarginM = 8.0;
	const FGTChaseCameraPose Lifted = GTShots::AcquireShot(Aircraft, Aim, Heading, 0.0, &Wall, GTShots::FGTShotClearance(), 0.0, 160.0);
	const FGTChaseCameraPose Street = GTShots::AcquireShot(Aircraft, Aim, Heading, 0.0, &Wall, Tight, 0.0, 160.0);
	GT_CHECK(Lifted.PositionM.Z > 300.0);
	GT_CHECK(Street.PositionM.Z < 30.0);
	// The Recap: the booth orbit round the relay unless the layout asks for its own round the pick.
	GTShots::FGTShotContext X;
	X.CompoundCenter = FGTVec3(0.0, 0.0, 0.0);
	X.ScanCenter = FGTVec3(100.0, 50.0, 10.0);
	X.bScanCenter = true;
	X.Ground = &Ground;
	const FGTChaseCameraPose Booth = GTShots::RecapShot(X, 0.0);
	GT_CHECK_NEAR(std::hypot(Booth.PositionM.X, Booth.PositionM.Y), 70.0, 1e-6);
	X.RecapRadiusM = 200.0;
	X.RecapHeightM = 250.0;
	X.RecapLookM = 150.0;
	const FGTChaseCameraPose Own = GTShots::RecapShot(X, 5.0);
	GT_CHECK_NEAR(std::hypot(Own.PositionM.X - 100.0, Own.PositionM.Y - 50.0), 200.0, 1e-6);
	GT_CHECK_NEAR(Own.PositionM.Z, 260.0, 1e-6);
	GT_CHECK((FGTVec3(100.0, 50.0, 160.0) - Own.PositionM).GetSafeNormal().Dot(Own.ForwardDir) > 0.99999);
}

GT_TEST(scan_layout_component_height_reads_from_the_pick_unless_the_layout_asks_for_the_building_ground)
{
	GTTest::FFlatGround Ground(0.0);
	FGTRelayLayout L = SmallLayout();                    // the lowest base is the shed's -1, the pick's base is 2, the cap stands at z 14
	const FGTRelayCompound Booth = GTBuildRelayCompoundFromLayout(L, 0.0, 0.0, FGTLayoutPlacement(), &Ground);
	GT_CHECK_EQ(Booth.MastComponents.size(), 1);
	GT_CHECK_NEAR(Booth.MastComponents[0].UpM, 12.0, 1e-9);
	GT_CHECK_NEAR(Booth.MastComponents[0].Info.HeightM, 12.0, 1e-9);   // default: above the pick's base, as for every existing target
	L.bComponentHeightFromGround = true;
	FGTLayoutPlacement Place;
	Place.Scale = 2.0;
	const FGTRelayCompound FromGround = GTBuildRelayCompoundFromLayout(L, 0.0, 0.0, Place, &Ground);
	GT_CHECK_NEAR(FromGround.MastComponents[0].UpM, 24.0, 1e-9);        // where the piece stands is unchanged: from the pick's base, scaled
	GT_CHECK_NEAR(FromGround.MastComponents[0].Info.HeightM, 30.0, 1e-9);   // the card reads from the lowest base (-1), scaled
}
