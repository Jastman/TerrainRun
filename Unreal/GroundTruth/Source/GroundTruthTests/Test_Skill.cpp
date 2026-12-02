// The valley-run skill work of 2026-11-09 (FLIGHT.md, 2026-11-09 section): the ground guard assist, close and hidden, the score lines, and a
// deliberately IMPERFECT pilot model next to the perfect scripted autopilot. These tests prove mechanics only (what the numbers do); they do not
// say anything about how a run feels. Synthetic terrain and floor, illustrative.
#include "GTTestHarness.h"
#include "GTTestSupport.h"
#include "Scoring/GTScoring.h"

#include <deque>

using namespace GTTest;

// ---------------------------------------------------------------------------------------------------------------------
// Assist modes
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(assist_modes_parse_and_resolve_per_aircraft)
{
	EGTAssistMode M = EGTAssistMode::Off;
	GT_CHECK(GTAssistModeFromString("Guard", M) && M == EGTAssistMode::Guard);
	GT_CHECK(GTAssistModeFromString(" hug ", M) && M == EGTAssistMode::Hug);
	GT_CHECK(GTAssistModeFromString("OFF", M) && M == EGTAssistMode::Off);
	GT_CHECK(GTAssistModeFromString("0", M) && M == EGTAssistMode::Off);
	GT_CHECK(GTAssistModeFromString("auto", M) && M == EGTAssistMode::Auto);
	GT_CHECK(!GTAssistModeFromString("sometimes", M));
	FGTMissionSpec Mission;
	// Auto: PETREL's default is NO assist since 2026-11-10 (Jake's Waimea playtest: the guard was a hidden save that fought the descent; the guard and
	// the hug stay available by setting); LANTERN and HALCYON none since 2026-11-28 (Jake: terrain masking paused, "remove any assists").
	GT_CHECK(GTResolveAssistMode(Mission, GTGetAircraftSpec(EGTAircraftId::Petrel)) == EGTAssistMode::Off);
	GT_CHECK(GTResolveAssistMode(Mission, GTGetAircraftSpec(EGTAircraftId::Lantern)) == EGTAssistMode::Off);
	GT_CHECK(GTResolveAssistMode(Mission, GTGetAircraftSpec(EGTAircraftId::Halcyon)) == EGTAssistMode::Off);
	Mission.AssistMode = EGTAssistMode::Hug;
	GT_CHECK(GTResolveAssistMode(Mission, GTGetAircraftSpec(EGTAircraftId::Petrel)) == EGTAssistMode::Hug);
	Mission.AssistMode = EGTAssistMode::Guard;
	GT_CHECK(GTResolveAssistMode(Mission, GTGetAircraftSpec(EGTAircraftId::Lantern)) == EGTAssistMode::Guard);
	Mission.bTerrainAssist = false;        // the old switch still forces it off
	GT_CHECK(GTResolveAssistMode(Mission, GTGetAircraftSpec(EGTAircraftId::Petrel)) == EGTAssistMode::Off);
}

GT_TEST(ground_guard_leaves_the_height_to_the_pilot_above_the_minimum)
{
	// Flat ground, PETREL at 60 m: the climb stick moves the height (the hug would hold 45 m by itself); the guard never acts above 20 m.
	FFlatGround Ground(100.0);
	FGTMissionSpec M = OpenAirMission(EGTAircraftId::Petrel, 60.0, true);
	FGTFlightRun Run;
	Run.Start(M, &Ground, nullptr);
	GT_CHECK(Run.GetAssistMode() == EGTAssistMode::Guard);
	FGTPilotInput In;
	for (int K = 0; K < 120 * 10; ++K) { Run.StepTick(In); }
	double Agl = 0.0;
	GT_CHECK(Run.GetAglM(Agl));
	GT_INFO("hands off for 10 s: AGL %.1f m (start 60 m; the hug would settle at 45 m)", Agl);
	GT_CHECK_NEAR(Agl, 60.0, 1.5);
	In.Climb = 1.0;
	for (int K = 0; K < 120 * 4; ++K) { Run.StepTick(In); }
	In.Climb = 0.0;
	for (int K = 0; K < 120 * 4; ++K) { Run.StepTick(In); }
	GT_CHECK(Run.GetAglM(Agl));
	GT_INFO("after 4 s of full climb stick and 4 s hands off: AGL %.1f m; guard engagements %d", Agl, Run.GetAssist().GuardEngagements);
	GT_CHECK(Agl > 75.0);
	GT_CHECK_EQ(Run.GetAssist().GuardEngagements, 0);
	GT_CHECK_NEAR(Run.GetAssist().GuardSeconds, 0.0, 1e-12);
}

GT_TEST(ground_guard_catches_a_dive_at_the_minimum_then_hands_back)
{
	// Full down stick from 60 m over flat ground: the guard stops the descent near the 20 m minimum, with no contact; with the stick released
	// it hands back and the aircraft holds where the guard left it (the hold does not pull it back down). Fixed-wing rules hold throughout.
	FFlatGround Ground(100.0);
	FGTMissionSpec M = OpenAirMission(EGTAircraftId::Petrel, 60.0, true);
	FGTFlightRun Run;
	Run.Start(M, &Ground, nullptr);
	const FGTAircraftSpec& S = Run.GetSpec();
	FGTPilotInput In;
	// 2026-11-29: PETREL's full stick now sinks at up to 32 m/s, but the guard (like every assist) plans with the old 6 m/s (AssistClimbMps), so this test dives at that
	// rate (a stick of -6/32): the mechanism under test is the guard catching a descent, not out-pulling a 25 m/s plunge. PETREL's assist defaults to Off.
	In.Climb = -S.AssistClimbMps() / std::max(1.0, S.MaxClimbMps);
	double MinAgl = 1e9, MinSpeed = 1e9, MaxClimb = 0.0, MaxHeadingStep = 0.0;
	double PrevTrack = Run.GetTrackRadians();
	for (int K = 0; K < 120 * 20; ++K)
	{
		Run.StepTick(In);
		double Agl = 0.0;
		Run.GetAglM(Agl);
		MinAgl = std::min(MinAgl, Agl);
		MinSpeed = std::min(MinSpeed, Run.GetSpeedMps());
		MaxClimb = std::max(MaxClimb, Run.GetVelocityMps().Z);
		MaxHeadingStep = std::max(MaxHeadingStep, std::fabs(GT::UnwindRadians(Run.GetTrackRadians() - PrevTrack)));
		PrevTrack = Run.GetTrackRadians();
	}
	GT_INFO("20 s of full down stick: min AGL %.1f m (guard minimum %.0f m), contacts %d, guard %.1f s in %d engagements, min speed %.1f m/s, peak climb %.2f m/s, max heading step %.4f deg/tick",
		MinAgl, S.Assist.MinAglM, Run.GetContacts(), Run.GetAssist().GuardSeconds, Run.GetAssist().GuardEngagements, MinSpeed, MaxClimb, GT::RadToDeg(MaxHeadingStep));
	GT_CHECK(MinAgl > 0.75 * S.Assist.MinAglM);
	GT_CHECK_EQ(Run.GetContacts(), 0);
	GT_CHECK(Run.GetAssist().GuardSeconds > 1.0);
	GT_CHECK(MinSpeed > S.MinSpeedMps);                       // never hovers or stalls
	GT_CHECK(MaxClimb <= S.MaxClimbMps + 1e-6);               // never climbs beyond the limit
	GT_CHECK(MaxHeadingStep < GT::DegToRad(0.01));            // the guard never turns the aircraft (wings level throughout)
	// Stick released: the guard hands back and the aircraft holds a height just above the minimum.
	In.Climb = 0.0;
	for (int K = 0; K < 120 * 6; ++K) { Run.StepTick(In); }
	const FGTAssistOutput& Out = Run.GetAssistOutput();
	double Agl = 0.0;
	Run.GetAglM(Agl);
	GT_INFO("stick released for 6 s: AGL %.1f m, guard active %d", Agl, Out.bGuardActive ? 1 : 0);
	GT_CHECK(!Out.bGuardActive);
	GT_CHECK_RANGE(Agl, S.Assist.MinAglM - 1.0, S.Assist.MinAglM + S.Assist.GuardReleaseMarginM + 3.0);
}

GT_TEST(ground_guard_clears_rising_ground_it_can_climb_and_reports_a_cliff_it_cannot)
{
	// A ramp at 15 percent (4.2 m/s of climb at 28 m/s, inside the 6 m/s limit) from 400 m, pilot hands off at 25 m: the guard lifts it in time.
	struct FRamp final : IGTGroundQuery
	{
		bool GetGroundHeightM(double, double N, double& Out) const override { Out = 100.0 + std::max(0.0, std::min(N - 400.0, 800.0)) * 0.15; return true; }
	} Ramp;
	{
		FGTMissionSpec M = OpenAirMission(EGTAircraftId::Petrel, 25.0, true);
		FGTFlightRun Run;
		Run.Start(M, &Ramp, nullptr);
		FGTPilotInput In;
		double MinAgl = 1e9;
		for (int K = 0; K < 120 * 45; ++K) { Run.StepTick(In); double A = 0.0; Run.GetAglM(A); MinAgl = std::min(MinAgl, A); }
		GT_INFO("15 percent ramp, hands off at 25 m: min AGL %.1f m, contacts %d, saturated ticks %d, guard engagements %d", MinAgl, Run.GetContacts(), Run.GetAssist().SaturatedTicks, Run.GetAssist().GuardEngagements);
		GT_CHECK(MinAgl > 0.75 * Run.GetSpec().Assist.MinAglM);
		GT_CHECK_EQ(Run.GetContacts(), 0);
		GT_CHECK_EQ(Run.GetAssist().SaturatedTicks, 0);
		GT_CHECK(Run.GetAssist().GuardEngagements >= 1);
	}
	// A 300 m cliff: no plan clears it; the guard saturates and says so, the wing bounces (no teleport) and keeps flying.
	struct FCliff final : IGTGroundQuery
	{
		bool GetGroundHeightM(double, double N, double& Out) const override { Out = N > 400.0 ? 300.0 : 0.0; return true; }
	} Cliff;
	{
		FGTMissionSpec M = OpenAirMission(EGTAircraftId::Petrel, 45.0, true);
		FGTFlightRun Run;
		Run.Start(M, &Cliff, nullptr);
		FGTPilotInput In;
		double MaxVertical = 0.0, MinSpeed = 1e9;
		for (int K = 0; K < 120 * 40; ++K)
		{
			Run.StepTick(In);
			MaxVertical = std::max(MaxVertical, std::fabs(Run.GetVelocityMps().Z));
			MinSpeed = std::min(MinSpeed, Run.GetSpeedMps());
		}
		GT_INFO("300 m cliff under the guard: saturated ticks %d, contacts %d, peak vertical %.2f m/s, min speed %.1f m/s", Run.GetAssist().SaturatedTicks, Run.GetContacts(), MaxVertical, MinSpeed);
		GT_CHECK(Run.GetAssist().SaturatedTicks > 0);
		GT_CHECK(MaxVertical <= Run.GetSpec().MaxClimbMps * 1.3);
		GT_CHECK(MinSpeed > Run.GetModel().GetStallSpeedMps());
		GT_CHECK(Run.IsRunning());
	}
	// Off: no height assist at all; a dive meets the ground and bounces (a contact, never a teleport), and the wing keeps flying.
	{
		FFlatGround Ground(100.0);
		FGTMissionSpec M = OpenAirMission(EGTAircraftId::Petrel, 40.0, true);
		M.AssistMode = EGTAssistMode::Off;
		FGTFlightRun Run;
		Run.Start(M, &Ground, nullptr);
		FGTPilotInput In;
		In.Climb = -1.0;
		for (int K = 0; K < 120 * 15; ++K) { Run.StepTick(In); }
		GT_CHECK(Run.GetAssistMode() == EGTAssistMode::Off);
		GT_CHECK(Run.GetContacts() > 0);
		GT_CHECK(Run.IsRunning() && Run.GetSpeedMps() > Run.GetSpec().MinSpeedMps);
	}
}

GT_TEST(lantern_hug_still_holds_height_when_set)
{
	// LANTERN over rolling ground, full forward stick and nothing else: the hug holds its 9 m over the hills (without it the hex holds its altitude).
	FRollingGround Rolling;
	FGTMissionSpec R = OpenAirMission(EGTAircraftId::Lantern, 9.0, true);
	FGTFlightRun Run;
	Run.Start(R, &Rolling, nullptr);
	GT_CHECK(Run.GetAssistMode() == EGTAssistMode::Hug);
	FGTPilotInput In;
	In.Forward = 1.0;
	double MinAgl = 1e9, MaxAgl = -1e9;
	for (int K = 0; K < 120 * 40; ++K) { Run.StepTick(In); double A = 0.0; Run.GetAglM(A); if (K > 240) { MinAgl = std::min(MinAgl, A); MaxAgl = std::max(MaxAgl, A); } }
	GT_INFO("LANTERN on its hug over rolling ground: AGL %.1f to %.1f m (preferred %.0f m), contacts %d", MinAgl, MaxAgl, Run.GetSpec().Assist.PreferredAglM, Run.GetContacts());
	GT_CHECK(MinAgl > Run.GetSpec().Assist.MinAglM && MaxAgl < 20.0);
	GT_CHECK_EQ(Run.GetContacts(), 0);
	FFlatGround Ground(50.0);
	FGTMissionSpec M = OpenAirMission(EGTAircraftId::Lantern, 20.0, true);
	In = FGTPilotInput();
	// LANTERN may be put on the guard by setting: a hands-off hover then holds its height, and a full descent is caught at the 3 m minimum.
	M.AssistMode = EGTAssistMode::Guard;
	FGTFlightRun G;
	G.Start(M, &Ground, nullptr);
	In.Climb = -1.0;
	MinAgl = 1e9;
	for (int K = 0; K < 120 * 20; ++K) { G.StepTick(In); double A = 0.0; G.GetAglM(A); MinAgl = std::min(MinAgl, A); }
	GT_INFO("LANTERN on the guard, full descent: min AGL %.2f m (minimum %.0f m), contacts %d", MinAgl, G.GetSpec().Assist.MinAglM, G.GetContacts());
	GT_CHECK(MinAgl > 0.6 * G.GetSpec().Assist.MinAglM);
	GT_CHECK_EQ(G.GetContacts(), 0);
}

// ---------------------------------------------------------------------------------------------------------------------
// Close and hidden
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(close_and_hidden_counts_the_ceiling_and_walls_only_while_hidden)
{
	FGTCloseHiddenTracker T;
	const double Dt = 1.0 / 120.0;
	const double Inf = std::numeric_limits<double>::infinity();
	// 5 s just under the ceiling (margin 6 m against a 9.6 m band), hidden: counts.
	for (int K = 0; K < 600; ++K) { T.Tick(Dt, Inf, true, 6.0, 9.6, true, false, false); }
	GT_CHECK_NEAR(T.CloseHiddenSeconds, 5.0, 1e-6);
	GT_CHECK_NEAR(T.CeilingSeconds, 5.0, 1e-6);
	const int After5 = T.Points;
	// Deep under cover (margin 30 m), no wall: does not count, and the streak lapses after the gap.
	for (int K = 0; K < 120; ++K) { T.Tick(Dt, Inf, true, 30.0, 9.6, true, false, false); }
	GT_CHECK_NEAR(T.CloseHiddenSeconds, 5.0, 1e-6);
	GT_CHECK_NEAR(T.StreakSeconds, 0.0, 1e-12);
	// Near a wall (1.0 s of travel), hidden: counts as a wall second.
	for (int K = 0; K < 120; ++K) { T.Tick(Dt, 1.0, true, 30.0, 9.6, true, false, false); }
	GT_CHECK_NEAR(T.WallSeconds, 1.0, 1e-6);
	// Seen (lock building): never counts, the streak resets.
	for (int K = 0; K < 120; ++K) { T.Tick(Dt, 1.0, true, -2.0, 9.6, false, true, false); }
	GT_CHECK_NEAR(T.CloseHiddenSeconds, 6.0, 1e-6);
	GT_CHECK_NEAR(T.StreakSeconds, 0.0, 1e-12);
	GT_INFO("5 s under the ceiling: %d points; after a wall second and a seen second: %.1f s, %d points (best streak %.1f s)", After5, T.CloseHiddenSeconds, T.Points, T.BestStreakSeconds);
	GT_CHECK(After5 >= 500 && T.Points > After5 && T.Points <= GTCloseHiddenConstants::MaxPoints);
}

// ---------------------------------------------------------------------------------------------------------------------
// A perfect autopilot and a deliberately imperfect pilot on a synthetic valley run with gates
// ---------------------------------------------------------------------------------------------------------------------

namespace
{
	/**
	 * A deliberately IMPERFECT pilot: it wants what the perfect route pilot wants, but it sees the world ReactionSeconds late, moves its stick
	 * through a first-order lag and adds smooth deterministic noise to the turn and climb stick. Its idea of the line is also a little off: the
	 * test gives its inner (ideal) pilot a smaller margin under the ceiling (it misjudges how high it may go), a seeded aim error per gate (it
	 * judges each gate by eye) and a short look ahead at the ceiling (it reacts to the HUD margin instead of reading the map ahead). Deterministic: the noise and the aim errors are seeded functions of sim time and the gate.
	 */
	class FImperfectPilot final : public IGTInputSource
	{
	public:
		FImperfectPilot(IGTInputSource& InIdeal, uint32_t Seed, double InReactionSeconds, double InLagSeconds, double InTurnNoise, double InClimbNoise)
			: Ideal(InIdeal), ReactionTicks(static_cast<size_t>(std::lround(InReactionSeconds * 120.0))), LagSeconds(InLagSeconds),
			  TurnNoise(InTurnNoise), ClimbNoise(InClimbNoise)
		{
			FGTRandom R;
			R.Seed(Seed);
			for (int I = 0; I < 6; ++I) { Phase[I] = 2.0 * GT::Pi * R.Uniform(); Freq[I] = 0.15 + 0.6 * R.Uniform(); }
		}

		FGTPilotInput GetInput(const FGTFlightRun& Run) override
		{
			const FGTPilotInput Want = Ideal.GetInput(Run);
			Delay.push_back(Want);
			FGTPilotInput Seen = Delay.front();
			if (Delay.size() > ReactionTicks) { Delay.pop_front(); }
			const double T = Run.GetElapsedSeconds();
			const double A = std::min(1.0, (1.0 / 120.0) / std::max(1.e-6, LagSeconds));
			Out.Right += (Seen.Right - Out.Right) * A;
			Out.Forward += (Seen.Forward - Out.Forward) * A;
			Out.Climb += (Seen.Climb - Out.Climb) * A;
			Out.Yaw += (Seen.Yaw - Out.Yaw) * A;
			FGTPilotInput Final = Out;
			Final.Right = GT::Clamp(Final.Right + TurnNoise * Noise(T, 0), -1.0, 1.0);
			Final.Climb = GT::Clamp(Final.Climb + ClimbNoise * Noise(T, 1), -1.0, 1.0);
			return Final;
		}

	private:
		double Noise(double T, int Channel) const
		{
			const int A = Channel * 3;
			return (std::sin(2.0 * GT::Pi * Freq[A] * T + Phase[A]) + std::sin(2.0 * GT::Pi * Freq[A + 1] * T + Phase[A + 1]) + std::sin(2.0 * GT::Pi * Freq[A + 2] * T + Phase[A + 2])) / 3.0;
		}

		IGTInputSource& Ideal;
		std::deque<FGTPilotInput> Delay;
		size_t ReactionTicks;
		double LagSeconds, TurnNoise, ClimbNoise;
		FGTPilotInput Out;
		double Phase[6] = {};
		double Freq[6] = {};
	};

	/** A valley run with a 40 m mask (the ceiling 40 m above the valley floor), one thin window where the ceiling drops to 28 m, and six gates on the
	 *  line, each at the ceiling minus 6 m (hidden, close under the ceiling), the window gate low. */
	struct FSkillScene
	{
		FValley V;
		FGTMissionSpec Mission;
	};

	const FSkillScene& SkillScene()
	{
		static const FSkillScene Scene = []
		{
			FSkillScene S;
			FValleySpec Spec;
			Spec.LengthM = 1500.0;
			Spec.MinBendRadiusM = 90.0;
			Spec.FloorMaskM = 40.0;
			Spec.Windows = {{0.48, 0.53, 0.7}};
			S.V = MakeValley(Spec);
			S.Mission = S.V.MakeMission(EGTAircraftId::Petrel);
			S.Mission.MissionId = "synthetic_skill_valley";
			S.Mission.ParSeconds = 53.0;
			S.Mission.RunLimitSeconds = 150.0;
			S.Mission.StartAglM = 32.0;
			const double Fractions[6] = {0.12, 0.26, 0.40, 0.515, 0.68, 0.85};
			for (int I = 0; I < 6; ++I)
			{
				const double Arc = Fractions[I] * S.V.TotalLengthM;
				size_t K = 0;
				while (K + 2 < S.V.Arc.size() && S.V.Arc[K + 1] < Arc) { ++K; }
				const FGTRoutePoint& P = S.V.Center[K];
				const FGTRoutePoint& Q = S.V.Center[K + 1];
				double G = 0.0, F = 0.0;
				S.V.Ground.Sample(P.EastM, P.NorthM, G);
				S.V.Floor.Sample(P.EastM, P.NorthM, F);
				FGTGate Gate;
				Gate.Id = "g" + std::to_string(I + 1);
				Gate.SM = S.V.Arc[K];
				Gate.RadiusM = 18.0;
				Gate.HeightAglM = (F - 6.0) - G;
				Gate.CentreM = FGTVec3(P.EastM, P.NorthM, F - 6.0);
				Gate.Forward = FGTVec3(Q.EastM - P.EastM, Q.NorthM - P.NorthM, 0.0).GetSafeNormal();
				S.Mission.Gates.push_back(Gate);
			}
			return S;
		}();
		return Scene;
	}

	struct FSkillRun
	{
		FGTRunSummary Summary;
		FGTRunScore Score;
	};

	FSkillRun FlySkill(bool bImperfect, uint32_t Seed = 3, double Reaction = 0.45, double Lag = 0.3, double TurnNoise = 0.45, double ClimbNoise = 0.5, double Bias = 3.0, double AimError = 12.0, double CeilingLook = 1.0)
	{
		const FSkillScene& S = SkillScene();
		FGTGridGroundQuery Ground(&S.V.Ground);
		FGTGridFloorQuery Floor(&S.V.Floor);
		FGTFlightRun Run;
		Run.Start(S.Mission, &Ground, &Floor, Seed, false);
		FGTRoutePilotConfig C;
		C.PreferredAglM = 34.0;          // the ceiling is 40 m: 6 m under it between gates
		C.bFlyGates = true;
		C.Ceiling = &Floor;              // the perfect autopilot knows the ceiling and keeps 6 m under it
		FGTRoutePilot Perfect(S.Mission.Route, C);
		FGTRoutePilotConfig CI = C;
		CI.CeilingMarginM = C.CeilingMarginM - Bias;      // the imperfect pilot misjudges the ceiling by Bias metres, and is late, lagged and noisy
		CI.PreferredAglM = C.PreferredAglM + Bias;
		CI.GateAimErrorM = AimError;                     // and judges each gate by eye, a few metres off its centre
		CI.CeilingLookaheadSeconds = CeilingLook;        // and reads the ceiling from the HUD margin, a second or so ahead, not from the map
		CI.Seed = Seed;
		FGTRoutePilot Inner(S.Mission.Route, CI);
		FImperfectPilot Sloppy(Inner, Seed, Reaction, Lag, TurnNoise, ClimbNoise);
		IGTInputSource& Pilot = bImperfect ? static_cast<IGTInputSource&>(Sloppy) : static_cast<IGTInputSource&>(Perfect);
		while (Run.IsRunning()) { Run.StepTick(Pilot.GetInput(Run)); }
		FSkillRun R;
		R.Summary = Run.GetSummary();
		R.Score = GTScoreRun(R.Summary);
		return R;
	}

	void PrintSkill(const char* Who, const FSkillRun& R)
	{
		const FGTRunSummary& S = R.Summary;
		GT_INFO("%s: %s in %.1f s (par %.0f); gates %d of %d (missed %d, best streak %d, precision %.2f, bullseyes %d); close and hidden %.1f s; seen %.2f s",
			Who, GTOutcomeText(S.Outcome), S.FlightSeconds, S.ParSeconds, S.GatesPassed, S.GatesTotal, S.GatesMissed, S.GateBestStreak, S.GatePrecision, S.GateBullseyes, S.CloseHiddenSeconds, S.ExposureSeconds);
		GT_INFO("%s: points %d of %d (%s): completion %d, line %d, close and hidden %d, time %d, hidden bonus %d, exposure -%d",
			Who, R.Score.Points, R.Score.MaxPoints, GTGradeText(R.Score.Grade), R.Score.CompletionPoints, R.Score.LinePoints, R.Score.CloseHiddenPoints, R.Score.TimeBonusPoints,
			R.Score.HiddenBonusPoints, R.Score.ExposurePenaltyPoints);
	}
}

GT_TEST(perfect_autopilot_scores_top_and_an_imperfect_pilot_loses_points_on_line_close_and_exposure)
{
	const FSkillRun Perfect = FlySkill(false);
	PrintSkill("perfect autopilot", Perfect);
	GT_CHECK(Perfect.Summary.Outcome == EGTRunOutcome::Complete);
	GT_CHECK_EQ(Perfect.Summary.GatesPassed, 6);
	GT_CHECK(Perfect.Summary.ExposureSeconds == 0.0);
	GT_CHECK(Perfect.Summary.CloseHiddenSeconds > 20.0);
	GT_CHECK(Perfect.Score.Grade == EGTGrade::S);
	GT_CHECK_EQ(Perfect.Summary.Contacts, 0);

	// The imperfect pilot: late, lagged, noisy and sitting higher. Several seeds, so one lucky draw cannot carry the result.
	int Worse = 0;
	double LineLost = 0.0, CloseLost = 0.0, ExposureGained = 0.0;
	for (uint32_t Seed : {3u, 11u, 29u, 47u})
	{
		const FSkillRun Sloppy = FlySkill(true, Seed);
		char Name[48];
		std::snprintf(Name, sizeof(Name), "imperfect pilot, seed %u", Seed);
		PrintSkill(Name, Sloppy);
		GT_CHECK(Sloppy.Summary.Outcome != EGTRunOutcome::Faulted);
		if (GTCompareRuns(Perfect.Summary, Sloppy.Summary) < 0) { ++Worse; }
		LineLost += Perfect.Score.LinePoints - Sloppy.Score.LinePoints;
		CloseLost += Perfect.Score.CloseHiddenPoints - Sloppy.Score.CloseHiddenPoints;
		ExposureGained += Sloppy.Summary.ExposureSeconds - Perfect.Summary.ExposureSeconds;
		GT_CHECK(Sloppy.Score.Points < Perfect.Score.Points);
	}
	GT_INFO("over 4 seeds the imperfect pilot lost on average %.0f line points and %.0f close-and-hidden points and was seen %.2f s longer per run",
		LineLost / 4.0, CloseLost / 4.0, ExposureGained / 4.0);
	GT_CHECK_EQ(Worse, 4);
	GT_CHECK(LineLost > 0.0);
	GT_CHECK(CloseLost > 0.0 || ExposureGained > 0.0);

	// Sensible, not cliff-edged: a milder pilot (half the delay, noise and bias) loses less than the sloppy one on average.
	double Mild = 0.0, Bad = 0.0;
	for (uint32_t Seed : {3u, 11u, 29u, 47u})
	{
		Mild += FlySkill(true, Seed, 0.22, 0.15, 0.22, 0.25, 1.5, 6.0, 3.0).Score.Points;
		Bad += FlySkill(true, Seed).Score.Points;
	}
	GT_INFO("mean points: perfect %d, mild %.0f, sloppy %.0f", Perfect.Score.Points, Mild / 4.0, Bad / 4.0);
	GT_CHECK(Mild > Bad);
	GT_CHECK(Mild / 4.0 <= Perfect.Score.Points);
}

GT_TEST(scoring_and_gates_are_deterministic_and_survive_the_track_round_trip)
{
	const FSkillRun A = FlySkill(true, 11), B = FlySkill(true, 11);
	GT_CHECK(A.Summary == B.Summary);
	GT_CHECK_EQ(A.Score.Points, B.Score.Points);
	// The summary rides in the track header (format 2) and comes back bit for bit.
	FGTTrack T;
	T.AircraftId = "PETREL";
	T.MissionId = "synthetic_skill_valley";
	T.Summary = A.Summary;
	const std::vector<uint8_t> Bytes = T.Serialize();
	FGTTrack Back;
	std::string Error;
	GT_CHECK_MSG(FGTTrack::Deserialize(Bytes.data(), Bytes.size(), Back, &Error), "%s", Error.c_str());
	GT_CHECK(Back.Summary == A.Summary);
	GT_CHECK_EQ(Back.Summary.GatesPassed, A.Summary.GatesPassed);
}

GT_TEST(scoring_max_points_gates_close_hidden_on_radar_rules)
{
	// [Gemini GEM-FLIGHT] When GTRadarRules() is false, MaxPoints omits both HiddenBonusMax (5,000) and CloseHiddenConstants::MaxPoints (3,000)
	// so disabled radar rules never inject unreachable phantom points into S/A/B/C/D grade thresholds.
	struct FRadarGuard
	{
		bool bPrev = GTRadarRules();
		~FRadarGuard() { GTRadarRules() = bPrev; }
	} Guard;

	FGTRunSummary S;
	S.Outcome = EGTRunOutcome::Complete;
	S.ParSeconds = 50.0;
	S.FlightSeconds = 35.0;       // 0.7x par -> full 2x time bonus (10,000)
	S.GatesTotal = 5;
	S.GatesPassed = 5;
	S.LinePoints = GTMaxLinePoints(5);
	S.CloseHiddenPoints = 0;

	GTRadarRules() = true;
	const FGTRunScore WithRadar = GTScoreRun(S);
	GTRadarRules() = false;
	const FGTRunScore NoRadar = GTScoreRun(S);

	GT_CHECK_EQ(WithRadar.MaxPoints - NoRadar.MaxPoints, GTScoringConstants::HiddenBonusMax + GTCloseHiddenConstants::MaxPoints);
	GT_CHECK_EQ(NoRadar.Points, NoRadar.MaxPoints);
	GT_CHECK(NoRadar.Grade == EGTGrade::S);
}
