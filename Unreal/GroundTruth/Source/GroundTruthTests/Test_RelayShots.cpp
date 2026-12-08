// WS5 (gt-flow): the placeholder relay compound and the cinematic shots. Plain C++, header-only.
#include <cmath>

#include "Cameras/GTCinematicShots.h"
#include "Greybox/GTRelayCompound.h"
#include "GTTestHarness.h"

namespace
{
	struct FSlopeGround final : IGTGroundQuery
	{
		bool GetGroundHeightM(double E, double N, double& Out) const override { Out = 100.0 + 0.1 * E + 0.05 * N; return true; }
	};
	/** Floor 120 m above the ground base plane everywhere except a low window (floor 100 m) for east beyond 5 m, so the parts split. */
	struct FStepFloor final : IGTFloorQuery
	{
		bool GetFloorHeightM(double E, double, double& Out) const override { Out = E > 5.0 ? 100.0 : 160.0; return true; }
	};
	struct FNoFloor final : IGTFloorQuery
	{
		bool GetFloorHeightM(double, double, double&) const override { return false; }
	};
}

GT_TEST(relay_compound_has_four_structures_with_metadata_and_grounded_parts)
{
	FSlopeGround Ground;
	const FGTRelayCompound C = GTBuildRelayCompound(0.0, 0.0, 0.0, &Ground);
	GT_CHECK_EQ(C.Parts.size(), 4);
	GT_CHECK(C.MastIndex == 3 && C.Parts[3].Shape == EGTPartShape::Mast && C.Parts[3].Name == "Relay mast" && C.Parts[3].Category == EGTStructureCategory::Comms);
	GT_CHECK_NEAR(C.MastTopM(), 26.0, 0.0);
	for (const FGTRelayPart& P : C.Parts)
	{
		GT_CHECK(P.bGroundKnown && !P.Name.empty() && P.HeightM > 0.0 && !P.Note.empty());
		GT_CHECK_NEAR(P.GroundM, 100.0 + 0.1 * P.EastM + 0.05 * P.NorthM, 1e-9);   // each part sits on the ground under it
	}
	// Turning the compound moves parts about the centre and keeps their distances.
	const FGTRelayCompound R = GTBuildRelayCompound(0.0, 0.0, GT::DegToRad(90.0), &Ground);
	for (size_t I = 0; I < 4; ++I) { GT_CHECK_NEAR(std::hypot(C.Parts[I].EastM, C.Parts[I].NorthM), std::hypot(R.Parts[I].EastM, R.Parts[I].NorthM), 1e-9); }
	GT_CHECK_NEAR(R.Parts[2].EastM, -10.0, 1e-9);   // generator local (6, -10): at heading 90 deg local y points east, so it lies 10 m west and 6 m south
	GT_CHECK_NEAR(R.Parts[2].NorthM, -6.0, 1e-9);
}

GT_TEST(relay_compound_exposure_uses_the_floor_query_with_hidden_positive)
{
	FSlopeGround Ground;
	FStepFloor Floor;
	const FGTRelayCompound C = GTBuildRelayCompound(0.0, 0.0, 0.0, &Ground);
	const auto Info = GTClassifyRelayCompound(C, &Floor);
	GT_CHECK_EQ(Info.size(), 4);
	for (size_t I = 0; I < Info.size(); ++I)
	{
		const FGTRelayPart& P = C.Parts[I];
		const double FloorH = P.EastM > 5.0 ? 100.0 : 160.0;
		const double Roof = P.GroundM + P.HeightM;
		GT_CHECK(Info[I].bFloorKnown);
		GT_CHECK_NEAR(Info[I].HiddenMarginM, FloorH - Roof, 1e-9);
		GT_CHECK(Info[I].bSeen == (Roof > FloorH));
		GT_INFO("%s: roof %.1f m, floor %.0f m, hidden margin %+.1f m (%s)", P.Name.c_str(), Roof, FloorH, Info[I].HiddenMarginM, Info[I].bSeen ? "SEEN" : "hidden");
	}
	// The window (east beyond 5 m) puts the store and generator above the 100 m floor (ground is about 101 to 111 m there): seen.
	GT_CHECK(Info[1].bSeen && Info[2].bSeen);
	GT_CHECK(!Info[0].bSeen);                          // the shed, west, sits under the 160 m floor
	// Colours: cyan hidden, red seen, grey with no floor; the Category lens ignores exposure.
	GT_CHECK(GTStructureColor(EGTLens::Exposure, Info[0]).G > 0.9f && GTStructureColor(EGTLens::Exposure, Info[0]).R < 0.3f);
	GT_CHECK(GTStructureColor(EGTLens::Exposure, Info[1]).R > 0.9f && GTStructureColor(EGTLens::Exposure, Info[1]).G < 0.3f);
	FNoFloor NoFloor;
	const auto Unknown = GTClassifyRelayCompound(C, &NoFloor);
	GT_CHECK(!Unknown[0].bFloorKnown && !Unknown[0].bSeen);
	const FGTColor3 Grey = GTStructureColor(EGTLens::Exposure, Unknown[0]);
	GT_CHECK(Grey.R == Grey.G * 0.55f / 0.58f || (Grey.R < 0.6f && Grey.G < 0.6f));
	GT_CHECK(GTStructureColor(EGTLens::Category, Info[3]).R == 1.0f && GTStructureColor(EGTLens::Category, Info[3]).G < 0.8f);   // Comms is amber
	GT_CHECK(GTStructureColor(EGTLens::Category, Info[0]).B > 0.9f);                                                                // Shelter is violet
	GT_CHECK(GTStructureColor(EGTLens::Off, Info[0]).R < 0.6f);
}

GT_TEST(cinematic_shots_are_finite_orbit_scan_drop_and_top_down_behave)
{
	const FGTVec3 Center(100.0, 200.0, 50.0);
	// Orbit: constant radius and height, looking at the centre.
	for (double T : {0.0, 3.0, 17.5})
	{
		const FGTChaseCameraPose P = GTShots::Orbit(Center, 300.0, 120.0, 10.0, 0.5, 0.1, T);
		GT_CHECK_NEAR(std::hypot(P.PositionM.X - Center.X, P.PositionM.Y - Center.Y), 300.0, 1e-9);
		GT_CHECK_NEAR(P.PositionM.Z, Center.Z + 120.0, 1e-9);
		const FGTVec3 To = (FGTVec3(Center.X, Center.Y, Center.Z + 10.0) - P.PositionM).GetSafeNormal();
		GT_CHECK(To.Dot(P.ForwardDir) > 0.999);
	}
	// Scan: radius 122 -> 64 -> 30 (storyboard stages), always finite, above the compound's ground, looking at the mast.
	GT_CHECK_NEAR(GTShots::ScanRadiusM(0.0), 122.0, 1e-9);
	GT_CHECK_NEAR(GTShots::ScanRadiusM(0.4), 64.0, 1e-9);
	GT_CHECK_NEAR(GTShots::ScanRadiusM(1.0), 30.0, 1e-9);
	double Prev = 1e9;
	double ArcSweep = 0.0, LastAngle = 0.0;
	for (int I = 0; I <= 100; ++I)
	{
		const double T = I / 100.0;
		const FGTChaseCameraPose P = GTShots::Scan(Center, 26.0, 0.3, T);
		GT_CHECK(!P.PositionM.ContainsNaN() && !P.ForwardDir.ContainsNaN() && P.ForwardDir.IsNormalized());
		GT_CHECK(P.PositionM.Z > Center.Z + 12.0);
		const double Radius = std::hypot(P.PositionM.X - Center.X, P.PositionM.Y - Center.Y);
		GT_CHECK(Radius <= Prev + 1e-9);                     // never backs away
		Prev = Radius;
		const double Angle = std::atan2(P.PositionM.Y - Center.Y, P.PositionM.X - Center.X);
		if (I > 0) { ArcSweep += std::fabs(GT::UnwindRadians(Angle - LastAngle)); }
		LastAngle = Angle;
	}
	GT_CHECK_NEAR(GT::RadToDeg(ArcSweep), 200.0, 3.0);       // a 200 degree arc
	// Drop: altitude falls monotonically from the start altitude to the arrival altitude; looks down first, forward at the end.
	const FGTVec3 Start(0.0, 0.0, 10.0);
	double LastAlt = 1e12;
	for (int I = 0; I <= 100; ++I)
	{
		const FGTChaseCameraPose P = GTShots::Drop(Start, GT::DegToRad(90.0), 2500000.0, 600.0, 300.0, I / 100.0);
		GT_CHECK(!P.PositionM.ContainsNaN() && !P.ForwardDir.ContainsNaN() && P.PositionM.Z <= LastAlt + 1e-6);
		LastAlt = P.PositionM.Z;
	}
	const FGTChaseCameraPose D0 = GTShots::Drop(Start, GT::DegToRad(90.0), 2500000.0, 600.0, 300.0, 0.0);
	const FGTChaseCameraPose D1 = GTShots::Drop(Start, GT::DegToRad(90.0), 2500000.0, 600.0, 300.0, 1.0);
	GT_CHECK(D0.ForwardDir.Z < -0.999 && D1.ForwardDir.Z > -0.7 && D1.ForwardDir.X > 0.5);      // down, then ahead (heading east)
	GT_CHECK_NEAR(D0.PositionM.Z - Start.Z, 2500000.0, 1.0);
	GT_CHECK_NEAR(D1.PositionM.Z - Start.Z, 600.0, 1.0);
	GT_CHECK(std::string(GTShots::DropStage(2500000.0)) == "Orbit" && std::string(GTShots::DropStage(50000.0)) == "Region" && std::string(GTShots::DropStage(600.0)) == "Arrival");
	// Top-down: straight down, north up, and the whole extent is inside the view.
	const FGTChaseCameraPose Top = GTShots::TopDown(Center, 2400.0);
	GT_CHECK(Top.ForwardDir.Z == -1.0 && Top.UpDir.Y == 1.0);
	const double HalfWidthSeen = (Top.PositionM.Z - Center.Z) * std::tan(GT::DegToRad(0.5 * Top.FovDegrees));
	GT_CHECK(HalfWidthSeen >= 1200.0);
	// Brief and blend are finite; a blend starts and ends on its poses.
	const FGTChaseCameraPose Brief = GTShots::Brief(Center, 2400.0, 3.0);
	GT_CHECK(!Brief.PositionM.ContainsNaN() && (FGTVec3(Center.X, Center.Y, Center.Z) - Brief.PositionM).GetSafeNormal().Dot(Brief.ForwardDir) > 0.999);
	const FGTChaseCameraPose B0 = GTShots::Blend(D0, Brief, 0.0), B1 = GTShots::Blend(D0, Brief, 1.0);
	GT_CHECK(GTDistance(B0.PositionM, D0.PositionM) < 1e-6 && GTDistance(B1.PositionM, Brief.PositionM) < 1e-6);
}

#include "Flow/GTDebriefBuilder.h"

GT_TEST(debrief_builder_downsamples_the_track_finds_seen_segments_and_counts_facilities)
{
	FGTTrack T;
	for (int I = 0; I < 1000; ++I)
	{
		FGTTrackSample S;
		S.TimeSeconds = I * 0.1;
		S.EastM = I;
		S.NorthM = 2.0 * I;
		S.AltitudeM = 100.0;
		const bool bSeen = (I >= 100 && I < 150) || (I >= 700 && I < 720) || I == 999;
		S.Flags = bSeen ? GTTrackFlags::Seen : 0;
		T.Samples.push_back(S);
	}
	FGTRunSummary Sum;
	Sum.Outcome = EGTRunOutcome::Complete;
	Sum.FlightSeconds = 99.9;
	Sum.ExposureSeconds = 7.1;
	Sum.SeenSegments = 3;
	Sum.bHasClosestCall = true;
	Sum.ClosestCallM = 4.5;
	FGTStructureInfo Hidden, Seen, Unknown;
	Hidden.bFloorKnown = true;
	Seen.bFloorKnown = true; Seen.bSeen = true;
	FGTDebriefData D;
	D.Initials[0] = 'J'; D.Initials[1] = 'R'; D.Initials[2] = 'S';
	GTBuildDebrief(Sum, T, {Hidden, Hidden, Seen, Unknown}, D);
	GT_CHECK(D.bValid && D.Outcome == EGTRunOutcome::Complete && !D.bRankKnown);
	GT_CHECK(D.Track.size() <= 401 && D.Track.size() >= 300);
	GT_CHECK(D.Track.front().TimeSeconds == 0.0 && D.Track.back().TimeSeconds > 99.8);   // the last sample is always kept
	GT_CHECK_EQ(D.SeenSegments.size(), 3);
	GT_CHECK_NEAR(D.SeenSegments[0].StartSeconds, 10.0, 1e-9);
	GT_CHECK_NEAR(D.SeenSegments[0].EndSeconds, 15.0, 1e-9);
	GT_CHECK_NEAR(D.SeenSegments[2].EndSeconds, 99.9, 1e-9);                                // closed at the last sample
	GT_CHECK(D.FacilitiesHidden == 2 && D.FacilitiesSeen == 1);                                // unknown floor counts as neither
	GT_CHECK(std::string(D.Initials) == "JRS");                                                // the state machine's initials survive a rebuild
}

GT_TEST(relay_mast_components_carry_metadata_and_the_scan_steps_through_them)
{
	FSlopeGround Ground;
	const FGTRelayCompound C = GTBuildRelayCompound(0.0, 0.0, 0.0, &Ground);
	GT_CHECK_EQ(C.MastComponents.size(), 4);
	for (const FGTRelayComponent& K : C.MastComponents)
	{
		GT_CHECK(!K.Info.Name.empty() && !K.Info.Role.empty() && !K.Info.Spec.empty());
		GT_CHECK(K.UpM > 0.0 && K.UpM < C.MastTopM());   // every component sits on the mast, below its top
	}
	// None before the pick at 0.5, then four equal slices of the rest, never past the last.
	GT_CHECK_EQ(GTScanComponentIndex(0.49, 4), -1);
	GT_CHECK_EQ(GTScanComponentIndex(0.5, 4), 0);
	GT_CHECK_EQ(GTScanComponentIndex(0.63, 4), 1);
	GT_CHECK_EQ(GTScanComponentIndex(0.88, 4), 3);
	GT_CHECK_EQ(GTScanComponentIndex(1.0, 4), 3);
	GT_CHECK_EQ(GTScanComponentIndex(0.9, 0), -1);
}

// 2026-12-08: the Drop comes down from space NORTH UP and EAST RIGHT (the Choose globe's orientation), whatever the launch heading, and only turns to the heading in the last stretch.
GT_TEST(drop_from_space_is_north_up_east_right_and_turns_to_the_heading_only_at_the_end)
{
	const FGTVec3 Start(0.0, 0.0, 10.0);
	const double Headings[] = {0.0, 41.0, 90.0, 180.0, 270.0, 285.0, 359.0};
	for (const double HeadingDeg : Headings)
	{
		const double H = GT::DegToRad(HeadingDeg);
		for (int I = 0; I <= 100; ++I)
		{
			const double T = I / 100.0;
			const FGTChaseCameraPose P = GTShots::Drop(Start, H, 2500000.0, 600.0, 300.0, T);
			GT_CHECK(!P.UpDir.ContainsNaN());
			if (T <= 0.6)
			{
				// Still high above the region: straight down, up = north, so screen-right (forward x up, the right-handed ENU) = east.
				GT_CHECK_NEAR(P.UpDir.X, 0.0, 1e-9);
				GT_CHECK_NEAR(P.UpDir.Y, 1.0, 1e-9);
				if (T < 0.3)
				{
					GT_CHECK(P.ForwardDir.Z < -0.99);
					const FGTVec3 Right = P.ForwardDir.Cross(P.UpDir);
					GT_CHECK(Right.X > 0.99);   // east on the right
				}
			}
		}
		const FGTChaseCameraPose End = GTShots::Drop(Start, H, 2500000.0, 600.0, 300.0, 1.0);
		GT_CHECK_NEAR(End.UpDir.X, std::sin(H), 1e-6);   // heading up at the very end (the camera looks along it)
		GT_CHECK_NEAR(End.UpDir.Y, std::cos(H), 1e-6);
	}
	// The turn takes the short way: a launch heading of 285 degrees turns 75 degrees to the west, never 285 to the east, and never passes through a flip.
	double Last = 0.0;
	for (int I = 60; I <= 100; ++I)
	{
		const double Az = GTShots::DropUpAzimuthRadians(GT::DegToRad(285.0), I / 100.0);
		GT_CHECK(Az <= Last + 1e-12 && Az >= GT::DegToRad(-75.0) - 1e-9);
		Last = Az;
	}
	GT_CHECK_NEAR(GTShots::DropUpAzimuthRadians(GT::DegToRad(285.0), 1.0), GT::DegToRad(-75.0), 1e-9);
	GT_CHECK_NEAR(GTShots::DropUpAzimuthRadians(GT::DegToRad(41.0), 0.5), 0.0, 1e-12);
}
