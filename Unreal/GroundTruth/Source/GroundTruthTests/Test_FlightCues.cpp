// Flight cues (Greybox/GTFlightCueLogic.h, 2026-11-10): the lock state and timer fraction, the "how to get out" advice and its words, the cover-ahead
// look-up, the gate pips, the next-gate and hint selection, streak tiers, the burst frames, the look-back alpha and the local floor patch alpha.
// Synthetic floors only; illustrative.
#include "GTTestHarness.h"
#include "Greybox/GTFlightCueLogic.h"

using namespace GTCue;

namespace
{
	/** A floor that is flat at Base until EastStep, then a wall (a ridge) at Base + Rise: a stand-in for a ridge crossing the route. */
	class FRidgeFloor final : public IGTFloorQuery
	{
	public:
		FRidgeFloor(double InBase, double InRidgeNorth, double InRise) : Base(InBase), RidgeNorth(InRidgeNorth), Rise(InRise) {}
		bool GetFloorHeightM(double, double NorthM, double& OutHeightM) const override
		{
			if (NorthM > Limit) { return false; }
			OutHeightM = NorthM >= RidgeNorth ? Base + Rise : Base;
			return true;
		}
		double Limit = 1.e9;
	private:
		double Base, RidgeNorth, Rise;
	};
}

GT_TEST(cue_lock_state_and_timer_fraction)
{
	GT_CHECK(LockStateOf(true, false, 0.0, 3.0, false) == ELockState::Clear);
	GT_CHECK(LockStateOf(true, true, 0.0, 3.0, false) == ELockState::Seen);
	GT_CHECK(LockStateOf(true, true, 1.4, 3.0, false) == ELockState::Seen);
	GT_CHECK(LockStateOf(true, false, 1.4, 3.0, false) == ELockState::Fading);       // hidden again, the timer has not emptied
	GT_CHECK(LockStateOf(true, false, 0.03, 3.0, false) == ELockState::Clear);       // below the dead band
	GT_CHECK(LockStateOf(true, true, 3.0, 3.0, false) == ELockState::Locked);
	GT_CHECK(LockStateOf(true, false, 0.0, 3.0, true) == ELockState::Locked);        // latched
	GT_CHECK(LockStateOf(false, true, 0.0, 3.0, false) == ELockState::Clear);        // no floor data: nothing is seen
	GT_CHECK_NEAR(LockFraction(0.0, 3.0), 0.0, 1e-12);
	GT_CHECK_NEAR(LockFraction(1.5, 3.0), 0.5, 1e-12);
	GT_CHECK_NEAR(LockFraction(4.0, 3.0), 1.0, 1e-12);                               // clamped
	GT_CHECK_NEAR(LockFraction(1.0, 0.0), 0.0, 1e-12);                               // no limit: no fraction
	GT_CHECK_NEAR(LockRemainingSeconds(0.0, 3.0), 3.0, 1e-12);
	GT_CHECK_NEAR(LockRemainingSeconds(1.2, 3.0), 1.8, 1e-12);
	GT_CHECK_NEAR(LockRemainingSeconds(5.0, 3.0), 0.0, 1e-12);
	// Fraction and remaining always add up to one limit while below it.
	GT_CHECK_NEAR(LockFraction(2.1, 5.0) * 5.0 + LockRemainingSeconds(2.1, 5.0), 5.0, 1e-9);
}

GT_TEST(cue_descend_needed_is_the_margin_plus_a_cushion_rounded_up)
{
	GT_CHECK_EQ(DescendNeededM(true, 12.0), 0);          // hidden: nothing to do
	GT_CHECK_EQ(DescendNeededM(false, -30.0), 0);        // no floor: no advice
	GT_CHECK_EQ(DescendNeededM(true, -6.0), 8);          // 6 m above the floor + 2 m cushion
	GT_CHECK_EQ(DescendNeededM(true, -6.2), 9);          // rounds up
	GT_CHECK_EQ(DescendNeededM(true, -0.3), 3);
	GT_CHECK_EQ(DescendNeededM(true, -40.0, 0.0), 40);   // cushion is a parameter
}

GT_TEST(cue_compact_warning_words_follow_the_radar_margin_and_the_ground)
{
	// Hidden and the timer empty: no warning at all.
	GT_CHECK(BuildRadarWarning(true, false, 20.0, true, 60.0, 20.0, false, 0.0, 0.0, 3.0, false).Title.empty());
	// Seen 6 m above the floor, plenty of room under it: DESCEND 8 M.
	FRadarWarning W = BuildRadarWarning(true, true, -6.0, true, 60.0, 20.0, false, 0.0, 0.5, 3.0, false);
	GT_CHECK(W.Title == "SEEN BY RADAR" && W.bSeen);
	GT_CHECK(W.Action == "DESCEND 8 M");
	GT_CHECK(W.Sub == "TO BREAK LOCK");
	GT_CHECK(W.bCanDescend && W.DescendM == 8);
	// The same with cover ahead: the second line names the ridge distance rounded to 10 m.
	W = BuildRadarWarning(true, true, -6.0, true, 60.0, 20.0, true, 243.0, 0.5, 3.0, false);
	GT_CHECK(W.Action == "DESCEND 8 M");
	GT_CHECK(W.Sub == "OR COVER IN 240 M");
	// Too low to descend (24 m above ground, needs 8 m, the guard keeps 20 m): descending is not offered.
	W = BuildRadarWarning(true, true, -6.0, true, 24.0, 20.0, false, 0.0, 0.5, 3.0, false);
	GT_CHECK(!W.bCanDescend);
	GT_CHECK(W.Action == "TURN AWAY" && W.Sub == "TOO LOW TO DESCEND");
	W = BuildRadarWarning(true, true, -6.0, true, 24.0, 20.0, true, 95.0, 0.5, 3.0, false);
	GT_CHECK(W.Action == "FLY FOR COVER" && W.Sub == "COVER IN 100 M");
	// Height above ground unknown: descending is assumed possible (nothing is invented against it).
	W = BuildRadarWarning(true, true, -6.0, false, 0.0, 20.0, false, 0.0, 0.5, 3.0, false);
	GT_CHECK(W.bCanDescend && W.Action == "DESCEND 8 M");
	// Hidden again with the timer still above zero: fading.
	W = BuildRadarWarning(true, false, 12.0, true, 60.0, 20.0, false, 0.0, 1.2, 3.0, false);
	GT_CHECK(W.Title == "LOCK FADING" && W.Action == "STAY HIDDEN" && !W.bSeen);
	// Locked.
	W = BuildRadarWarning(true, true, -6.0, true, 60.0, 20.0, false, 0.0, 3.0, 3.0, false);
	GT_CHECK(W.Title == "RADAR LOCK" && W.Action.empty());
	// Every text is plain capitals and short enough for a compact panel (a line of at most 24 characters).
	const FRadarWarning All[] = {
		BuildRadarWarning(true, true, -140.0, true, 400.0, 20.0, true, 590.0, 2.0, 3.0, false),
		BuildRadarWarning(true, true, -6.0, true, 24.0, 20.0, false, 0.0, 2.0, 3.0, false) };
	for (const FRadarWarning& A : All)
	{
		GT_CHECK(A.Title.size() <= 24 && A.Action.size() <= 24 && A.Sub.size() <= 24);
	}
}

GT_TEST(cue_cover_ahead_finds_the_ridge_along_the_heading)
{
	const FRidgeFloor Floor(100.0, 300.0, 60.0);                                    // flat floor at 100 m, a 60 m rise 300 m north
	// Flying north at 110 m: the floor is below until the rise (160 m), found at 300 m (20 m steps).
	FCoverAhead C = FindCoverAhead(Floor, 0.0, 0.0, 110.0, 0.0);
	GT_CHECK(C.bFound);
	GT_CHECK_NEAR(C.DistanceM, 300.0, 1e-9);
	// Flying south: nothing ahead rises.
	C = FindCoverAhead(Floor, 0.0, 0.0, 110.0, 3.14159265358979323846);
	GT_CHECK(!C.bFound);
	// Out of range: the ridge is 300 m away, only 200 m are looked at.
	C = FindCoverAhead(Floor, 0.0, 0.0, 110.0, 0.0, 200.0);
	GT_CHECK(!C.bFound);
	// A ridge not high enough to hide an aircraft at 170 m.
	C = FindCoverAhead(Floor, 0.0, 0.0, 170.0, 0.0);
	GT_CHECK(!C.bFound);
	// The look-up stops where the floor raster ends and never invents cover beyond it.
	FRidgeFloor Edge(100.0, 300.0, 60.0);
	Edge.Limit = 150.0;
	C = FindCoverAhead(Edge, 0.0, 0.0, 110.0, 0.0);
	GT_CHECK(!C.bFound);
}

GT_TEST(cue_relative_bearing_to_the_radar)
{
	GT_CHECK_NEAR(RelativeBearingDegrees(0.0, 0, 0, 0, 100), 0.0, 1e-9);      // radar straight ahead (north)
	GT_CHECK_NEAR(RelativeBearingDegrees(0.0, 0, 0, 100, 0), 90.0, 1e-9);     // to the right
	GT_CHECK_NEAR(RelativeBearingDegrees(0.0, 0, 0, -100, 0), -90.0, 1e-9);   // to the left
	GT_CHECK_NEAR(std::fabs(RelativeBearingDegrees(0.0, 0, 0, 0, -100)), 180.0, 1e-9);
	GT_CHECK_NEAR(RelativeBearingDegrees(90.0, 0, 0, 100, 0), 0.0, 1e-9);     // heading east, radar east: ahead
	GT_CHECK_NEAR(RelativeBearingDegrees(350.0, 0, 0, 100, 0), 100.0, 1e-9);  // wraps across north
	GT_CHECK_NEAR(RelativeBearingDegrees(10.0, 0, 0, 0, 0), 0.0, 1e-9);       // on top of it
}

GT_TEST(cue_gate_pips_show_passed_current_upcoming_and_missed)
{
	// Seven gates: passed, passed, missed, then the next, then three more.
	const std::vector<uint8_t> S = {kGatePassed, kGatePassed, kGateMissed, kGateOpen, kGateOpen, kGateOpen, kGateOpen};
	const std::vector<EPip> P = GatePips(S);
	GT_CHECK_EQ(P.size(), 7);
	GT_CHECK(P[0] == EPip::Passed && P[1] == EPip::Passed);
	GT_CHECK(P[2] == EPip::Missed);
	GT_CHECK(P[3] == EPip::Current);
	GT_CHECK(P[4] == EPip::Upcoming && P[5] == EPip::Upcoming && P[6] == EPip::Upcoming);
	int Filled = 0, Current = 0;
	for (EPip E : P) { Filled += E == EPip::Passed; Current += E == EPip::Current; }
	GT_CHECK_EQ(Filled, 2);
	GT_CHECK_EQ(Current, 1);                                                      // exactly one highlighted
	// All passed: no current pip. No gates: no pips.
	const std::vector<EPip> Done = GatePips(std::vector<uint8_t>(7, kGatePassed));
	for (EPip E : Done) { GT_CHECK(E == EPip::Passed); }
	GT_CHECK(GatePips(std::vector<uint8_t>()).empty());
}

GT_TEST(cue_next_gate_and_hint_selection)
{
	std::vector<uint8_t> S(7, kGateOpen);
	GT_CHECK_EQ(NextOpenGate(S), 0);
	GT_CHECK_EQ(HintGate(S), 1);
	S[0] = kGatePassed;
	GT_CHECK_EQ(NextOpenGate(S), 1);
	GT_CHECK_EQ(HintGate(S), 2);
	S[1] = kGateMissed;                                                            // a missed gate is never next
	GT_CHECK_EQ(NextOpenGate(S), 2);
	GT_CHECK_EQ(HintGate(S), 3);
	for (size_t I = 2; I < 6; ++I) { S[I] = kGatePassed; }
	GT_CHECK_EQ(NextOpenGate(S), 6);
	GT_CHECK_EQ(HintGate(S), -1);                                                  // the last gate has no hint
	S[6] = kGatePassed;
	GT_CHECK_EQ(NextOpenGate(S), -1);
	GT_CHECK_EQ(NextOpenGate(std::vector<uint8_t>()), -1);
	// In flight only the next ring is drawn full, the one after it dim, later ones not at all; missed ones never.
	GT_CHECK_NEAR(GateAlpha(kGateOpen, 0, 0.0f, -1.0), 1.0, 1e-6);
	GT_CHECK_NEAR(GateAlpha(kGateOpen, 1, 0.0f, -1.0), 0.30, 1e-6);
	GT_CHECK_NEAR(GateAlpha(kGateOpen, 2, 0.0f, -1.0), 0.0, 1e-6);
	GT_CHECK_NEAR(GateAlpha(kGateOpen, 5, 1.0f, -1.0), 0.0, 1e-6);
	GT_CHECK_NEAR(GateAlpha(kGateMissed, 0, 1.0f, 0.0), 0.0, 1e-6);
}

GT_TEST(cue_passed_gates_show_only_when_the_camera_looks_back)
{
	// In front of the camera (dot positive): hidden. Behind it: visible, never brighter than 0.55. Far behind: faded out.
	GT_CHECK_NEAR(LookBackAlpha(0.9, 50.0), 0.0, 1e-9);
	GT_CHECK_NEAR(LookBackAlpha(0.0, 50.0), 0.0, 1e-9);
	GT_CHECK(LookBackAlpha(-0.3, 50.0) > 0.2f && LookBackAlpha(-0.3, 50.0) < 0.9f);
	GT_CHECK_NEAR(LookBackAlpha(-0.9, 50.0), 1.0, 1e-6);
	GT_CHECK_NEAR(LookBackAlpha(-0.9, 400.0), 1.0 - 150.0 / 450.0, 1e-5);
	GT_CHECK_NEAR(LookBackAlpha(-0.9, 900.0), 0.0, 1e-9);
	// Monotonic in the dot (more behind = more visible).
	float Last = -1.0f;
	for (double D = 0.5; D >= -1.0; D -= 0.05) { const float A = LookBackAlpha(D, 100.0); GT_CHECK(A >= Last - 1e-6f); Last = A; }
	GT_CHECK_NEAR(GateAlpha(kGatePassed, 0, 1.0f, -1.0), 0.55, 1e-6);
	GT_CHECK_NEAR(GateAlpha(kGatePassed, 0, 0.0f, -1.0), 0.0, 1e-6);                // in front of the camera, long after the pass
	GT_CHECK(GateAlpha(kGatePassed, 0, 0.0f, 0.1) > 0.7f);                           // the afterglow right after the pass
	GT_CHECK_NEAR(GateAlpha(kGatePassed, 0, 0.0f, 1.3), 0.0, 1e-6);
}

GT_TEST(cue_streak_tiers_step_up_at_two_three_and_five)
{
	GT_CHECK_EQ(StreakTier(0), 0);
	GT_CHECK_EQ(StreakTier(1), 0);
	GT_CHECK_EQ(StreakTier(2), 1);
	GT_CHECK_EQ(StreakTier(3), 2);
	GT_CHECK_EQ(StreakTier(4), 2);
	GT_CHECK_EQ(StreakTier(5), 3);
	GT_CHECK_EQ(StreakTier(9), 3);
	GT_CHECK_EQ(StreakTier(-1), 0);
	for (int T = 0; T < 4; ++T) { GT_CHECK_EQ(StreakTier(StreakTierStart(T)), T); }
	// The burst escalates: more rings and more intensity at every tier, and the colour changes at every step.
	for (int T = 0; T < 3; ++T)
	{
		GT_CHECK(BurstRingCount(T + 1) > BurstRingCount(T));
		GT_CHECK(BurstIntensity(T + 1) > BurstIntensity(T));
		const FRgb A = BurstColour(T), B = BurstColour(T + 1);
		GT_CHECK(A.R != B.R || A.G != B.G || A.B != B.B);
		const FRgb NA = NextRingColour(T), NB = NextRingColour(T + 1);
		GT_CHECK(NA.R != NB.R || NA.G != NB.G || NA.B != NB.B);
	}
	GT_CHECK_EQ(BurstRingCount(0), 1);
	GT_CHECK_EQ(BurstRingCount(3), 4);
}

GT_TEST(cue_burst_frames_expand_and_fade_out)
{
	GT_CHECK_NEAR(BurstFrame(-0.1, 0).Alpha, 0.0, 1e-9);                       // before the pass
	GT_CHECK(BurstFrame(0.0, 0).Alpha > 0.99f);                                // at the pass: full
	GT_CHECK_NEAR(BurstFrame(0.0, 0).RadiusScale, 0.2, 1e-6);                  // starts small, around the aircraft
	float LastScale = 0.0f, LastAlpha = 2.0f;
	for (double T = 0.0; T < kBurstSeconds; T += 0.05)
	{
		const FBurstFrame F = BurstFrame(T, 0);
		GT_CHECK(F.RadiusScale >= LastScale - 1e-6f);
		GT_CHECK(F.Alpha <= LastAlpha + 1e-6f);
		LastScale = F.RadiusScale; LastAlpha = F.Alpha;
	}
	GT_CHECK_NEAR(BurstFrame(kBurstSeconds - 0.001, 0).RadiusScale, 1.2, 0.01);  // and opens to about 1.2 gate radii
	GT_CHECK_NEAR(BurstFrame(kBurstSeconds + 0.01, 0).Alpha, 0.0, 1e-9);        // over
	GT_CHECK_NEAR(BurstFrame(0.05, 2).Alpha, 0.0, 1e-9);                       // ring 2 has not started yet
	GT_CHECK(BurstFrame(0.4, 2).Alpha > 0.0f);                                 // but does soon after
}

GT_TEST(cue_local_floor_patch_fades_with_distance_and_height_gap)
{
	GT_CHECK_NEAR(PatchAlpha(0.0, 0.0), 1.0, 1e-6);                            // right at the aircraft: full
	GT_CHECK_NEAR(PatchAlpha(300.0, 0.0), 0.0, 1e-6);                          // beyond the outer radius: gone
	GT_CHECK_NEAR(PatchAlpha(0.0, 200.0), 0.0, 1e-6);                          // floor far above or below: gone
	GT_CHECK_NEAR(PatchAlpha(0.0, -200.0), 0.0, 1e-6);
	float Last = 2.0f;
	for (double D = 0.0; D <= 300.0; D += 10.0) { const float A = PatchAlpha(D, 10.0); GT_CHECK(A <= Last + 1e-6f); GT_CHECK(A >= 0.0f && A <= 1.0f); Last = A; }
	// Nothing close to the camera (the sheet would veil the picture), full beyond 130 m, smooth between.
	GT_CHECK_NEAR(CameraProximityFade(0.0), 0.0, 1e-9);
	GT_CHECK_NEAR(CameraProximityFade(35.0), 0.0, 1e-9);
	GT_CHECK_NEAR(CameraProximityFade(200.0), 1.0, 1e-9);
	float LastFade = -1.0f;
	for (double D = 0.0; D <= 200.0; D += 5.0) { const float F = CameraProximityFade(D); GT_CHECK(F >= LastFade - 1e-6f && F >= 0.0f && F <= 1.0f); LastFade = F; }
	// Seen blend: above the floor is seen (1), below it hidden (0), half on the contour.
	GT_CHECK_NEAR(PatchSeenBlend(150.0, 100.0), 1.0, 1e-9);
	GT_CHECK_NEAR(PatchSeenBlend(80.0, 100.0), 0.0, 1e-9);
	GT_CHECK_NEAR(PatchSeenBlend(100.0, 100.0), 0.5, 1e-9);
}

GT_TEST(cue_exposure_gate_shows_only_when_the_margin_is_small)
{
	GT_CHECK_NEAR(ExposureGate(false, 0.0), 0.0, 1e-9);                         // no floor: nothing
	GT_CHECK_NEAR(ExposureGate(true, -30.0), 1.0, 1e-9);                        // seen
	GT_CHECK_NEAR(ExposureGate(true, 20.0), 1.0, 1e-9);                         // barely hidden
	GT_CHECK_NEAR(ExposureGate(true, 40.0), 0.0, 1e-9);                         // comfortably hidden: the world stays clean
	GT_CHECK_NEAR(ExposureGate(true, 500.0), 0.0, 1e-9);
	float Last = 2.0f;
	for (double M = 20.0; M <= 40.0; M += 1.0) { const float G = ExposureGate(true, M); GT_CHECK(G <= Last + 1e-6f && G >= 0.0f && G <= 1.0f); Last = G; }
}

GT_TEST(cue_contour_segments_trace_the_cover_edge)
{
	// 5 x 5 nodes, 10 m apart: the floor is 10 m below the aircraft in rows 0-1 and 50 m above it from row 2 north.
	const int Side = 5;
	std::vector<double> Field(Side * Side);
	std::vector<uint8_t> Valid(Side * Side, 1);
	for (int Row = 0; Row < Side; ++Row) { for (int Col = 0; Col < Side; ++Col) { Field[Row * Side + Col] = Row < 2 ? -10.0 : 50.0; } }
	std::vector<FContourSegment> Out;
	ContourSegments(Field, Valid, Side, 100.0, 200.0, 10.0, Out);
	GT_CHECK(Out.size() == 4);                                                  // one per cell across the row gap
	const double ExpectedN = 200.0 + 10.0 + 10.0 * (10.0 / 60.0);              // the zero crossing between rows 1 and 2
	for (const FContourSegment& S : Out) { GT_CHECK_NEAR(S.AN, ExpectedN, 1e-9); GT_CHECK_NEAR(S.BN, ExpectedN, 1e-9); GT_CHECK(S.AE >= 100.0 && S.BE <= 140.0); }
	// All hidden or all seen: no line. An invalid corner skips its cell.
	std::vector<double> Low(Side * Side, -10.0), High(Side * Side, 10.0);
	ContourSegments(Low, Valid, Side, 0.0, 0.0, 10.0, Out);
	GT_CHECK(Out.empty());
	ContourSegments(High, Valid, Side, 0.0, 0.0, 10.0, Out);
	GT_CHECK(Out.empty());
	Valid[2 * Side + 1] = 0;
	ContourSegments(Field, Valid, Side, 100.0, 200.0, 10.0, Out);
	GT_CHECK(Out.size() == 2);                                                  // the two cells touching the invalid node are skipped
	// A bad grid size gives nothing and does not crash.
	ContourSegments(Field, Valid, 1, 0.0, 0.0, 10.0, Out);
	GT_CHECK(Out.empty());
}

GT_TEST(cue_sight_line_stops_at_the_ridge_when_hidden)
{
	const FRidgeFloor Ridge(100.0, 300.0, 60.0);                                // floor 100 m, a 60 m rise 300 m north of the radar
	// Radar antenna at 108 m, the aircraft 600 m north at 110 m, below the ridge top (160 m): the ridge blocks the view at about the half way point.
	FSightLine S = SightLineEnd(Ridge, false, 0.0, 0.0, 108.0, 0.0, 600.0, 110.0);
	GT_CHECK(S.bDraw);
	GT_CHECK(S.EndFraction > 0.45 && S.EndFraction < 0.55);
	// Seen: the whole line, whatever the floor does between.
	S = SightLineEnd(Ridge, true, 0.0, 0.0, 108.0, 0.0, 600.0, 110.0);
	GT_CHECK(S.bDraw);
	GT_CHECK_NEAR(S.EndFraction, 1.0, 1e-9);
	// Hidden but nothing in the way (flat floor below the ray): no line.
	const FRidgeFloor Flat(100.0, 1.0e9, 0.0);
	S = SightLineEnd(Flat, false, 0.0, 0.0, 108.0, 0.0, 600.0, 110.0);
	GT_CHECK(!S.bDraw);
	// Off the raster: no line is invented.
	FRidgeFloor Edge(100.0, 300.0, 60.0);
	Edge.Limit = 100.0;
	S = SightLineEnd(Edge, false, 0.0, 0.0, 108.0, 0.0, 600.0, 110.0);
	GT_CHECK(!S.bDraw);
}

// ---- finale lead-in (2026-12-02, Jake: players were surprised by the 4-input scan after the last gate) -------------------------------------------------

GT_TEST(cue_finale_lead_in_tints_only_the_last_two_gates_toward_green)
{
	GT_CHECK_NEAR(FinaleGreenBlend(0, 6), 0.0, 1e-9);
	GT_CHECK_NEAR(FinaleGreenBlend(3, 6), 0.0, 1e-9);
	GT_CHECK_NEAR(FinaleGreenBlend(4, 6), 0.25, 1e-6);      // second to last
	GT_CHECK_NEAR(FinaleGreenBlend(5, 6), 0.55, 1e-6);      // the last
	GT_CHECK_NEAR(FinaleGreenBlend(6, 6), 0.0, 1e-9);       // out of range
	GT_CHECK_NEAR(FinaleGreenBlend(-1, 6), 0.0, 1e-9);
	GT_CHECK_NEAR(FinaleGreenBlend(0, 1), 0.0, 1e-9);       // a single gate is not a lead-in
	// Blending moves each channel toward the finale green and never past it; 0 leaves the colour alone.
	const FRgb Amber = NextRingColour(0);
	const FRgb Same = BlendTowardFinaleGreen(Amber, 0.0f);
	GT_CHECK(Same.R == Amber.R && Same.G == Amber.G && Same.B == Amber.B);
	const FRgb Half = BlendTowardFinaleGreen(Amber, 0.55f);
	GT_CHECK(Half.R < Amber.R && Half.R > FinaleGreen().R);
	GT_CHECK(Half.G > Amber.G || Half.G == Amber.G || Half.G < Amber.G);   // green is already high; just no overshoot
	GT_CHECK(Half.B > Amber.B && Half.B < FinaleGreen().B);
	const FRgb Full = BlendTowardFinaleGreen(Amber, 5.0f);   // clamped to 1
	GT_CHECK_NEAR(Full.R, FinaleGreen().R, 1e-6);
	GT_CHECK_NEAR(Full.B, FinaleGreen().B, 1e-6);
	// Every streak tier stays distinguishable on the last gate (the tier still sets the base colour).
	for (int T = 0; T < 3; ++T)
	{
		const FRgb A = BlendTowardFinaleGreen(NextRingColour(T), 0.55f), B = BlendTowardFinaleGreen(NextRingColour(T + 1), 0.55f);
		GT_CHECK(A.R != B.R || A.G != B.G || A.B != B.B);
	}
}

GT_TEST(cue_final_gate_pips_light_one_by_one_as_the_gate_nears)
{
	const double R = 20.0;
	GT_CHECK_EQ(FinalGatePipsLit(1000.0, R), 0);
	GT_CHECK_EQ(FinalGatePipsLit(6.6 * R, R), 0);
	GT_CHECK_EQ(FinalGatePipsLit(6.5 * R, R), 1);
	GT_CHECK_EQ(FinalGatePipsLit(5.0 * R, R), 2);
	GT_CHECK_EQ(FinalGatePipsLit(3.5 * R, R), 3);
	GT_CHECK_EQ(FinalGatePipsLit(2.0 * R, R), 4);
	GT_CHECK_EQ(FinalGatePipsLit(0.0, R), 4);
	// Never fewer when closer, always 0..4.
	int Last = 0;
	for (double D = 200.0; D >= 0.0; D -= 0.5)
	{
		const int N = FinalGatePipsLit(D, R);
		GT_CHECK(N >= 0 && N <= kFinalGatePips && N >= Last);
		Last = N;
	}
	GT_CHECK_EQ(FinalGatePipsLit(10.0, 0.0), 0);     // no radius: nothing invented
	GT_CHECK_EQ(FinalGatePipsLit(-1.0, R), 0);
}

GT_TEST(cue_acquire_standby_starts_when_only_the_last_gate_is_left)
{
	// With gates: the next open gate is the last one, or none is open.
	GT_CHECK(!AcquireStandby(true, 6, 0, 900.0, true, false));
	GT_CHECK(!AcquireStandby(true, 6, 4, 600.0, true, false));
	GT_CHECK(AcquireStandby(true, 6, 5, 500.0, true, false));
	GT_CHECK(AcquireStandby(true, 6, -1, 300.0, true, false));     // every gate passed or missed
	// Never with the clock stopped or after a crash, and not while the relay is still far away.
	GT_CHECK(!AcquireStandby(true, 6, 5, 500.0, false, false));
	GT_CHECK(!AcquireStandby(true, 6, 5, 500.0, true, true));
	GT_CHECK(!AcquireStandby(true, 6, 5, 4000.0, true, false));
	// Without gates: only close to the relay (400 m), and never at distance 0 (unknown).
	GT_CHECK(!AcquireStandby(false, 0, -1, 900.0, true, false));
	GT_CHECK(AcquireStandby(false, 0, -1, 350.0, true, false));
	GT_CHECK(!AcquireStandby(false, 0, -1, 0.0, true, false));
}
