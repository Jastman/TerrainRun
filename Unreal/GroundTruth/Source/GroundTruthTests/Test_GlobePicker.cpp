// Choose-screen location list and spin-to-city (Look/GTGlobePicker.h, Flow/GTFlowController.h browse flags, Flow/GTUIInputAdapter.h ChoosePin). Plain C++.
#include <cmath>
#include <vector>

#include "Cameras/GTCinematicShots.h"
#include "Flow/GTFlowController.h"
#include "Flow/GTInputLayer.h"
#include "Flow/GTUIInputAdapter.h"
#include "GTTestHarness.h"
#include "Look/GTGlobePicker.h"

namespace
{
	using GTGlobePicker::AngleBetween;
	using GTGlobePicker::FSpin;
	constexpr double kRad2Deg = 1.0 / GTGlobe::kDeg;

	/** Runs a spin to the target at 60 Hz; returns seconds to settle (within 0.05 degrees) and checks monotone progress and speed. */
	double SpinTo(FSpin& Spin, double Lat, double Lon, double& OutPeakDegPerS, bool& bOutMonotone, double MaxSeconds = 30.0)
	{
		const double Dt = 1.0 / 60.0;
		OutPeakDegPerS = 0.0;
		bOutMonotone = true;
		double Prev = Spin.RemainingRad(Lat, Lon);
		for (int I = 0; I < static_cast<int>(MaxSeconds / Dt); ++I)
		{
			const double Moved = Spin.Step(Lat, Lon, Dt);
			const double Rem = Spin.RemainingRad(Lat, Lon);
			if (Rem > Prev + 1e-9) { bOutMonotone = false; }
			Prev = Rem;
			OutPeakDegPerS = std::max(OutPeakDegPerS, Moved * kRad2Deg / Dt);
			if (Rem * kRad2Deg < 0.05) { return (I + 1) * Dt; }
		}
		return MaxSeconds;
	}
}

GT_TEST(globepicker_step_cursor_wraps_and_handles_empty)
{
	GT_CHECK_EQ(GTGlobePicker::StepCursor(0, 0, 1), -1);
	GT_CHECK_EQ(GTGlobePicker::StepCursor(4, 0, 1), 1);
	GT_CHECK_EQ(GTGlobePicker::StepCursor(4, 3, 1), 0);
	GT_CHECK_EQ(GTGlobePicker::StepCursor(4, 0, -1), 3);
	GT_CHECK_EQ(GTGlobePicker::StepCursor(4, -1, 1), 1);      // an unset cursor starts from row 0
	GT_CHECK_EQ(GTGlobePicker::StepCursor(1, 0, 1), 0);
	GT_CHECK_EQ(GTGlobePicker::StepCursor(5, 2, 0), 2);
}

GT_TEST(globepicker_strip_window_keeps_the_cursor_visible)
{
	GT_CHECK_EQ(GTGlobePicker::StripFirstRow(4, 3, 6), 0);    // everything fits
	int First = 0;
	for (int Cursor = 0; Cursor < 10; ++Cursor)
	{
		First = GTGlobePicker::StripFirstRow(10, Cursor, 6, First);
		GT_CHECK(Cursor >= First && Cursor < First + 6);
		GT_CHECK(First >= 0 && First <= 4);
	}
	GT_CHECK_EQ(First, 4);
	First = GTGlobePicker::StripFirstRow(10, 0, 6, First);     // wrap back to the top
	GT_CHECK_EQ(First, 0);
	GT_CHECK_EQ(GTGlobePicker::StripFirstRow(10, 4, 6, 2), 2); // inside the window: it does not move
}

GT_TEST(globepicker_spin_is_smooth_capped_and_converges)
{
	FSpin Spin;
	Spin.Snap(21.0, -158.0);                                    // Pacific
	double Peak = 0.0;
	bool bMono = false;
	const double T = SpinTo(Spin, 60.9, 7.2, Peak, bMono);      // Norway: the far side
	GT_CHECK(bMono);
	GT_CHECK_MSG(Peak <= Spin.MaxDegPerS * 1.05, "peak %g deg/s", Peak);
	GT_CHECK_RANGE(T, 3.0, 12.0);                               // slow, but not a crawl
	GT_CHECK_NEAR(Spin.LatDeg(), 60.9, 0.1);
	GT_CHECK_NEAR(Spin.LonDeg(), 7.2, 0.1);
	GT_INFO("Pacific to Norway: %.1f s, peak %.1f deg/s", T, Peak);
}

GT_TEST(globepicker_spin_starts_and_ends_gently)
{
	FSpin Spin;
	Spin.Snap(0.0, 0.0);
	const double Dt = 1.0 / 60.0;
	double Prev = 0.0, MaxAccel = 0.0;
	for (int I = 0; I < 60 * 12; ++I)
	{
		const double Moved = Spin.Step(40.0, 100.0, Dt);
		const double V = Moved * kRad2Deg / Dt;
		if (I == 0) { GT_CHECK_MSG(V < 3.0, "first frame %g deg/s: starts with a jerk", V); }
		MaxAccel = std::max(MaxAccel, std::fabs(V - Prev) / Dt);
		Prev = V;
	}
	GT_CHECK_MSG(MaxAccel < 120.0, "acceleration %g deg/s^2", MaxAccel);
}

GT_TEST(globepicker_spin_turns_east_west_only_and_never_over_a_pole)
{
	// Jake, 2026-11-28: the Earth only turns east-west between cities, never over the poles. Latitude eases between the two cities (it never leaves
	// the band they span) and longitude only ever moves one way, by the short way round.
	struct Leg { double A0, A1, B0, B1; };
	const Leg Legs[] = {{40.7, -74.0, 35.7, 139.7}, {21.0, -158.0, 60.9, 7.2}, {60.0, -120.0, 61.0, 60.0}, {51.5, 0.0, -33.9, 151.2}, {36.0, -112.0, -36.0, 68.0}};
	for (const Leg& L : Legs)
	{
		FSpin Spin;
		Spin.Snap(L.A0, L.A1);
		const double LatLo = std::min(L.A0, L.B0) - 1e-6, LatHi = std::max(L.A0, L.B0) + 1e-6;
		const double Dir = GTGlobePicker::WrapLonDeg(L.B1 - L.A1) >= 0.0 ? 1.0 : -1.0;
		double PrevLon = Spin.LonDeg(), MaxLat = L.A0;
		for (int I = 0; I < 60 * 15; ++I)
		{
			Spin.Step(L.B0, L.B1, 1.0 / 60.0);
			GT_CHECK_MSG(Spin.LatDeg() >= LatLo && Spin.LatDeg() <= LatHi, "lat %g left the band [%g, %g]", Spin.LatDeg(), LatLo, LatHi);
			const double DLon = GTGlobePicker::WrapLonDeg(Spin.LonDeg() - PrevLon);
			GT_CHECK_MSG(DLon * Dir >= -1e-9, "longitude reversed (%g)", DLon);   // one way only
			PrevLon = Spin.LonDeg();
			MaxLat = std::max(MaxLat, std::fabs(Spin.LatDeg()));
		}
		GT_CHECK_NEAR(Spin.LatDeg(), L.B0, 0.05);
		GT_CHECK_NEAR(GTGlobePicker::WrapLonDeg(Spin.LonDeg() - L.B1), 0.0, 0.05);
		GT_CHECK_MSG(MaxLat <= std::max(std::fabs(L.A0), std::fabs(L.B0)) + 1e-6, "went poleward of both cities (%g)", MaxLat);
	}
}

GT_TEST(globepicker_spin_crosses_the_antimeridian_the_short_way)
{
	FSpin Spin;
	Spin.Snap(0.0, 179.0);
	double Peak = 0.0;
	bool bMono = false;
	const double T = SpinTo(Spin, 0.0, -179.0, Peak, bMono);
	GT_CHECK(bMono);
	GT_CHECK(T < 6.0);                                          // 2 degrees, not 358
	Spin.Snap(0.0, 179.0);
	for (int I = 0; I < 120; ++I)
	{
		Spin.Step(0.0, -179.0, 1.0 / 60.0);
		GT_CHECK(std::fabs(Spin.LatDeg()) < 0.5);              // it never swings through the other hemisphere
		GT_CHECK(std::fabs(Spin.LonDeg()) > 178.0);
	}
}

GT_TEST(globepicker_spin_survives_poles_and_antipodes)
{
	FSpin Spin;
	Spin.Snap(0.0, 0.0);
	double Peak = 0.0;
	bool bMono = false;
	SpinTo(Spin, 0.0, 180.0, Peak, bMono);                      // exactly antipodal
	GT_CHECK(std::isfinite(Spin.Dir.X) && std::isfinite(Spin.Dir.Y) && std::isfinite(Spin.Dir.Z));
	GT_CHECK_NEAR(Spin.RemainingRad(0.0, 180.0) * kRad2Deg, 0.0, 0.1);
	Spin.Snap(89.99, 20.0);
	SpinTo(Spin, -89.99, -160.0, Peak, bMono);                  // pole to pole
	GT_CHECK(std::isfinite(Spin.LatDeg()) && std::isfinite(Spin.LonDeg()));
	GT_CHECK_NEAR(Spin.RemainingRad(-89.99, -160.0) * kRad2Deg, 0.0, 0.1);
	Spin.Snap(10.0, 10.0);
	GT_CHECK_NEAR(Spin.Step(10.0, 10.0, 1.0 / 60.0), 0.0, 1e-9);    // already there: no motion, no NaN
	GT_CHECK_NEAR(Spin.Step(20.0, 20.0, 0.0), 0.0, 1e-12);          // zero dt
}

GT_TEST(globepicker_spin_retargets_mid_turn_without_a_jump)
{
	FSpin Spin;
	Spin.Snap(21.0, -158.0);
	GTGlobe::V3 Last = Spin.Dir;
	double MaxStepDeg = 0.0;
	for (int I = 0; I < 60 * 6; ++I)
	{
		const bool bSecond = I > 90;                            // the visitor presses down again 1.5 s in
		Spin.Step(bSecond ? 35.0 : 60.9, bSecond ? 139.0 : 7.2, 1.0 / 60.0);
		MaxStepDeg = std::max(MaxStepDeg, AngleBetween(Last, Spin.Dir) * kRad2Deg);
		Last = Spin.Dir;
	}
	GT_CHECK_MSG(MaxStepDeg < 38.0 / 60.0 * 1.05, "largest per-frame step %g deg", MaxStepDeg);
}

GT_TEST(globepicker_labels_avoid_markers_labels_and_blocked_areas)
{
	using namespace GTGlobePicker;
	FLayoutConfig Cfg;
	Cfg.Blocked.push_back({54.0f, 160.0f, 500.0f, 560.0f});     // the strip
	std::vector<FPinMark> Pins(4);
	Pins[0] = {1000.0f, 500.0f, 220.0f, true};
	Pins[1] = {1040.0f, 520.0f, 240.0f, true};                   // right next to pin 0 (the Waimea case)
	Pins[2] = {300.0f, 300.0f, 200.0f, true};                    // under the strip
	Pins[3] = {1700.0f, 600.0f, 260.0f, true};                   // near the right edge
	const std::vector<FLabelPlacement> Out = LayoutLabels(Pins, 0, Cfg);
	GT_CHECK(Out[0].bShown);                                     // the priority pin always gets a label
	for (size_t I = 0; I < Pins.size(); ++I)
	{
		if (!Out[I].bShown) { continue; }
		for (const FRect& B : Cfg.Blocked) { GT_CHECK(!Out[I].Rect.Overlaps(B) || I == 0); }
		for (size_t J = 0; J < Pins.size(); ++J)
		{
			if (J == I) { continue; }
			const FRect Mark = {Pins[J].X - Cfg.MarkerReach, Pins[J].Y - Cfg.MarkerReach, Pins[J].X + Cfg.MarkerReach, Pins[J].Y + Cfg.MarkerReach};
			GT_CHECK_MSG(!Out[I].Rect.Overlaps(Mark), "label %zu covers marker %zu", I, J);
			if (J < I && Out[J].bShown) { GT_CHECK_MSG(!Out[I].Rect.Overlaps(Out[J].Rect), "label %zu covers label %zu", I, J); }
		}
		GT_CHECK(Out[I].Rect.X1 <= Cfg.ScreenW && Out[I].Rect.X0 >= 0.0f);
	}
	GT_CHECK(Out[3].bShown && Out[3].bLeft);                     // the edge pin's label turns inward
}

GT_TEST(globepicker_labels_priority_pin_is_labelled_even_when_crowded)
{
	using namespace GTGlobePicker;
	FLayoutConfig Cfg;
	Cfg.Blocked.push_back({0.0f, 0.0f, 1920.0f, 1080.0f});       // nothing is clear
	std::vector<FPinMark> Pins(2);
	Pins[0] = {900.0f, 500.0f, 200.0f, true};
	Pins[1] = {950.0f, 500.0f, 200.0f, true};
	const std::vector<FLabelPlacement> Out = LayoutLabels(Pins, 1, Cfg);
	GT_CHECK(Out[1].bShown);
	GT_CHECK(!Out[0].bShown);                                    // the others give way: marker only
	Pins[0].bVisible = false;
	GT_CHECK(!LayoutLabels(Pins, 1, Cfg)[0].bShown);              // a pin behind the globe gets nothing
}

namespace
{
	FGTFlowController MakeChoose()
	{
		FGTFlowController C;
		C.Config.bChooseAutoAdvance = true;   // these tests cover the autoplay timers and their countdown
		C.SetFinishedAircraft({EGTAircraftId::Lantern, EGTAircraftId::Petrel, EGTAircraftId::Halcyon});
		C.SetScanStructureCount(4);
		C.SetPickedStructure(3);
		C.Reset();
		FGTFlowInput Press;
		Press.bConfirm = true;
		Press.bAnyButton = true;
		C.Tick(1.0, Press, FGTFlowHostStatus());
		return C;
	}
	bool RunFor(FGTFlowController& C, double Seconds, const FGTFlowInput& In)
	{
		const FGTFlowHostStatus Host;
		for (int I = 0; I < static_cast<int>(Seconds * 60.0 + 0.5); ++I)
		{
			if (C.Tick(1.0 / 60.0, In, Host).bStateChanged) { return true; }
		}
		return false;
	}
}

GT_TEST(globepicker_flow_hold_blocks_the_timed_start_while_browsing_a_locked_row)
{
	FGTFlowController C = MakeChoose();
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	FGTFlowInput Browse;
	Browse.bBrowse = true;
	Browse.bHoldChoose = true;
	GT_CHECK(!RunFor(C, 0.1, Browse));
	FGTFlowInput Hold;
	Hold.bHoldChoose = true;
	GT_CHECK(!RunFor(C, 20.0, Hold));                            // a visitor reading a locked card is not flown away
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
}

GT_TEST(globepicker_flow_browse_delays_the_timed_start_by_the_idle_window)
{
	FGTFlowController C = MakeChoose();
	FGTFlowInput Browse;
	Browse.bBrowse = true;
	GT_CHECK(!RunFor(C, 1.0 / 60.0, Browse));                    // browse at about 0.0 s of Choose
	GT_CHECK(!RunFor(C, 7.5, FGTFlowInput()));                   // past the 7 s mark, still inside the 8 s idle window
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	GT_CHECK(RunFor(C, 1.0, FGTFlowInput()));                    // idle window over: it starts
	GT_CHECK(C.GetState() == EGTFlowState::Brief);               // [Gemini GEM-R2] Choose -> Brief precedes Drop
}

GT_TEST(globepicker_flow_without_browsing_keeps_the_original_timing)
{
	FGTFlowController C = MakeChoose();
	GT_CHECK(!RunFor(C, 5.9, FGTFlowInput()));
	GT_CHECK(RunFor(C, 0.3, FGTFlowInput()));                    // auto-pick at 6 s, as before
	GT_CHECK(C.GetSelectedAircraft() == EGTAircraftId::Petrel);
	FGTFlowController D = MakeChoose();
	FGTFlowInput Right;
	Right.MoveX = 1;
	D.Tick(1.0 / 60.0, Right, FGTFlowHostStatus());              // touched without browse
	GT_CHECK(!RunFor(D, 6.5, FGTFlowInput()));
	GT_CHECK(RunFor(D, 0.6, FGTFlowInput()));                    // 7 s
}

GT_TEST(globepicker_adapter_maps_choose_pin_hover_and_click)
{
	const FGTUIActionResult Hover = GTUITargetToAction(GTUIMakeTarget(EGTUITargetKind::ChoosePin, 3), false);
	GT_CHECK_EQ(Hover.Input.ChoosePin, 3);
	GT_CHECK(!Hover.Input.bConfirm && Hover.Input.bAnyButton);
	const FGTUIActionResult Click = GTUITargetToAction(GTUIMakeTarget(EGTUITargetKind::ChoosePin, 3), true);
	GT_CHECK_EQ(Click.Input.ChoosePin, 3);
	GT_CHECK(Click.Input.bConfirm);
	GT_CHECK_EQ(GTUITargetToAction(GTUIMakeTarget(EGTUITargetKind::ChooseCard, 1), true).Input.ChoosePin, -1);
	FGTFlowInput Merged;
	GTMergeFlowInput(Merged, Click.Input);
	GT_CHECK_EQ(Merged.ChoosePin, 3);
}

namespace
{
	/** The Choose camera's distance from the Earth's centre (centre at (0, 0, -R) in the mission frame) for a view direction given in Earth-fixed terms. */
	double OrbitRadiusFor(const GTGlobe::V3& Dir, double AnchorLat, double AnchorLon, double T, bool* bOutFinite = nullptr, bool* bOutTangent = nullptr)
	{
		GTShots::FGTShotContext X;
		const GTGlobe::V3 E = GTGlobe::DirectionInAnchorEnu(Dir, AnchorLat, AnchorLon);
		X.GlobeDirEnu = FGTVec3(E.X, E.Y, E.Z);
		const FGTChaseCameraPose P = GTShots::ChooseShot(X, T);
		if (bOutFinite) { *bOutFinite = std::isfinite(P.PositionM.X) && std::isfinite(P.PositionM.Y) && std::isfinite(P.PositionM.Z) && std::isfinite(P.ForwardDir.X) && std::isfinite(P.UpDir.X); }
		if (bOutTangent) { *bOutTangent = P.bTangentFrame; }
		const double Zc = P.PositionM.Z + GTGlobe::kEarthRadiusM;
		return std::sqrt(P.PositionM.X * P.PositionM.X + P.PositionM.Y * P.PositionM.Y + Zc * Zc);
	}
}

GT_TEST(globepicker_choose_camera_keeps_a_constant_orbit_radius_through_every_spin)
{
	const double AnchorLat = 36.0, AnchorLon = -112.0;
	const double Radius = GTGlobe::kEarthRadiusM + GTShots::kGlobeAltitudeM;
	struct Leg { double A0, A1, B0, B1; };
	const Leg Legs[] = {{21.0, -158.0, 60.9, 7.2}, {60.9, 7.2, 40.7, -74.0}, {40.7, -74.0, 29.6, 35.4}, {36.0, -112.0, -36.0, 68.0} /* antipode of the anchor */};
	for (const Leg& L : Legs)
	{
		FSpin Spin;
		Spin.Snap(L.A0, L.A1);
		for (int I = 0; I < 60 * 12; ++I)
		{
			Spin.Step(L.B0, L.B1, 1.0 / 60.0);
			bool bFinite = false, bTangent = false;
			const double R = OrbitRadiusFor(Spin.Dir, AnchorLat, AnchorLon, I / 60.0, &bFinite, &bTangent);
			GT_CHECK(bFinite && bTangent);
			GT_CHECK_NEAR(R, Radius, 1.0);                               // never closer to the centre, never higher: the camera only turns around the Earth
			if (R < Radius - 1.0) { break; }
		}
	}
}

GT_TEST(globepicker_antipodal_spin_is_deterministic_finite_and_arrives)
{
	FSpin A, B;
	A.Snap(36.0, -112.0);
	B.Snap(36.0, -112.0);
	double MinTo = 1e9, MaxFromStart = 0.0;
	for (int I = 0; I < 60 * 20; ++I)
	{
		A.Step(-36.0, 68.0, 1.0 / 60.0);
		B.Step(-36.0, 68.0, 1.0 / 60.0);
		GT_CHECK(std::isfinite(A.Dir.X) && std::isfinite(A.Dir.Y) && std::isfinite(A.Dir.Z));
		GT_CHECK_NEAR(GTGlobePicker::Length(A.Dir), 1.0, 1e-9);
		GT_CHECK(A.Dir.X == B.Dir.X && A.Dir.Y == B.Dir.Y && A.Dir.Z == B.Dir.Z);   // same turn axis every time
		MinTo = std::min(MinTo, A.RemainingRad(-36.0, 68.0));
		MaxFromStart = std::max(MaxFromStart, AngleBetween(GTGlobe::Unit(36.0, -112.0), A.Dir));
	}
	GT_CHECK(MinTo < 1e-3);                                      // arrives
	GT_CHECK_NEAR(MaxFromStart, 3.14159265358979, 1e-3);          // by turning, not by jumping
}

GT_TEST(globepicker_pin_at_the_view_centre_projects_to_the_picture_centre)
{
	const double Cities[][2] = {{21.0, -158.0}, {60.9, 7.2}, {40.7, -74.0}, {29.6, 35.4}, {-36.0, 68.0}};
	for (const auto& C : Cities)
	{
		GTGlobe::FView V;
		V.CenterLatDeg = C[0];
		V.CenterLonDeg = C[1];
		V.DistanceM = GTShots::GlobeDistanceM(0.0);
		V.FovDegrees = GTShots::kGlobeFovDegrees;
		const GTGlobe::FScreenPin P = GTGlobe::Project(V, C[0], C[1]);
		GT_CHECK_NEAR(P.X, 0.5, 1e-9);
		GT_CHECK_NEAR(P.Y, 0.5, 1e-9);
		GT_CHECK(P.bOnScreen);
	}
}

GT_TEST(globepicker_choose_start_countdown_is_visible_in_every_case_except_a_locked_row)
{
	FGTFlowController C = MakeChoose();
	FGTFlowSnapshot S;
	C.FillSnapshot(S);
	GT_CHECK_NEAR(S.ChooseStartSecondsRemaining, 6.0, 0.05);       // untouched: the 6 s auto-pick
	GT_CHECK_NEAR(S.ChooseStartTotalSeconds, 6.0, 1e-9);
	FGTFlowInput Browse;
	Browse.bBrowse = true;
	RunFor(C, 1.0 / 60.0, Browse);
	RunFor(C, 2.0, FGTFlowInput());
	C.FillSnapshot(S);
	GT_CHECK_NEAR(S.ChooseStartSecondsRemaining, 8.0 - 2.0, 0.1);  // browsed: the 8 s idle window runs from the last move
	GT_CHECK_NEAR(S.ChooseStartTotalSeconds, 8.0, 0.05);
	RunFor(C, 1.0 / 60.0, Browse);                                  // moving the list again refills the bar
	C.FillSnapshot(S);
	GT_CHECK(S.ChooseStartSecondsRemaining > 7.5);
	FGTFlowInput Hold;
	Hold.bHoldChoose = true;
	RunFor(C, 1.0 / 60.0, Hold);
	C.FillSnapshot(S);
	GT_CHECK(S.ChooseStartSecondsRemaining < 0.0);                  // a locked row never starts by itself, so no countdown either
	RunFor(C, 1.0 / 60.0, FGTFlowInput());
	C.FillSnapshot(S);
	GT_CHECK(S.ChooseStartSecondsRemaining >= 0.0);                 // off the locked row: it counts again
}
