// Terrain-hug assist, the synthetic valley and the forgiving-success mission. Synthetic and illustrative.
#include "GTTestHarness.h"
#include "GTTestSupport.h"

using namespace GTTest;

namespace
{
	struct FFlown
	{
		EGTRunOutcome Outcome = EGTRunOutcome::None;
		double Seconds = 0.0, Exposure = 0.0, MinAgl = 1e9, MaxAgl = -1e9, MaxLateralM = 0.0, MinSpeed = 1e9, MaxVertical = 0.0, ClosestCallM = 0.0;
		int Contacts = 0, SaturatedTicks = 0, SeenSegments = 0;
		double DistanceM = 0.0;
		double ProgressFraction = 0.0;
	};

	FFlown FlyValley(const FValley& V, EGTAircraftId Id, double PreferredAglM, double SpeedFraction = 1.0, double LookaheadSeconds = 3.0, double Tau = 1.5,
		const FGTAircraftSpec* SpecOverride = nullptr, double ParSeconds = 0.0)
	{
		FGTGridGroundQuery Ground(&V.Ground);
		FGTGridFloorQuery Floor(&V.Floor);
		FGTMissionSpec M = V.MakeMission(Id);
		M.GoalRadiusM = Id == EGTAircraftId::Halcyon ? 200.0 : (Id == EGTAircraftId::Petrel ? 40.0 : 15.0);
		if (ParSeconds > 0.0) { M.ParSeconds = ParSeconds; }
		M.RunLimitSeconds = 400.0;
		M.StartAglM = PreferredAglM;
		FGTFlightRun Run;
		Run.Start(M, &Ground, &Floor, 0, false, SpecOverride);
		FGTRoutePilotConfig C;
		C.PreferredAglM = PreferredAglM;
		C.SpeedFraction = SpeedFraction;
		C.LookaheadSeconds = LookaheadSeconds;
		C.TurnTauSeconds = Tau;
		FGTRoutePilot Pilot(M.Route, C);
		FFlown F;
		while (Run.IsRunning())
		{
			Run.StepTick(Pilot.GetInput(Run));
			double Agl = 0.0;
			if (Run.GetAglM(Agl)) { F.MinAgl = std::min(F.MinAgl, Agl); F.MaxAgl = std::max(F.MaxAgl, Agl); }
			F.MaxLateralM = std::max(F.MaxLateralM, V.LateralDistanceM(Run.GetPositionM().X, Run.GetPositionM().Y));
			F.MinSpeed = std::min(F.MinSpeed, Run.GetSpeedMps());
			F.MaxVertical = std::max(F.MaxVertical, std::fabs(Run.GetVelocityMps().Z));
		}
		const FGTRunSummary S = Run.GetSummary();
		F.Outcome = S.Outcome; F.Seconds = S.FlightSeconds; F.Exposure = S.ExposureSeconds; F.Contacts = S.Contacts; F.SaturatedTicks = Run.GetAssist().SaturatedTicks;
		F.ClosestCallM = S.ClosestCallM; F.SeenSegments = S.SeenSegments; F.DistanceM = S.DistanceFlownM;
		F.ProgressFraction = Pilot.GetProgressM() / V.TotalLengthM;
		return F;
	}

	const FValley& PetrelValley()
	{
		static const FValley V = [] { FValleySpec S; return MakeValley(S); }();
		return V;
	}
}

GT_TEST(valley_generator_is_parameterised_by_length_and_bend_radius)
{
	const FValley& V = PetrelValley();
	GT_INFO("PETREL valley: length %.0f m, min bend radius %.0f m, %.1f%% of the centreline tighter than 120 m, grid %d x %d cells of %.0f m",
		V.TotalLengthM, V.MinRadiusM, 100.0 * V.FractionTighterThanM(120.0), V.Ground.Columns, V.Ground.Rows, V.Ground.CellSizeM);
	GT_CHECK_NEAR(V.TotalLengthM, 1500.0, 15.0);
	GT_CHECK_NEAR(V.FractionTighterThanM(0.95 * V.Spec.MinBendRadiusM), 0.0, 1e-9);   // nothing tighter than the minimum
	GT_CHECK(V.FractionTighterThanM(1.3 * V.Spec.MinBendRadiusM) > 0.05);             // and it does have real bends
	// Walls rise: ground at the rim is far above the valley floor; the floor raster is never below the ground.
	double Bottom = 0.0, Rim = 0.0, FloorH = 0.0;
	FGTGridGroundQuery G(&V.Ground);
	FGTGridFloorQuery F(&V.Floor);
	const double E0 = V.Center[40].EastM, N0 = V.Center[40].NorthM;
	GT_CHECK(G.GetGroundHeightM(E0, N0, Bottom));
	GT_CHECK(F.GetFloorHeightM(E0, N0, FloorH));
	GT_CHECK(FloorH >= Bottom + 1.0);
	// Find the rim by walking east until the lateral distance exceeds the rim distance.
	double Along = 0.0;
	while (V.LateralDistanceM(E0 + Along, N0) < V.RimDistanceM() + 5.0 && Along < 5000.0) { Along += 5.0; }
	GT_CHECK(G.GetGroundHeightM(E0 + Along, N0, Rim));
	GT_INFO("valley floor %.0f m, rim %.0f m, radar floor above the bottom %.0f m", Bottom, Rim, FloorH - Bottom);
	GT_CHECK(Rim - Bottom > 0.8 * V.Spec.RidgeHeightM);
}

GT_TEST(petrel_assist_holds_the_agl_band_over_rolling_terrain)
{
	FRollingGround Ground;
	FGTMissionSpec M = OpenAirMission(EGTAircraftId::Petrel, 45.0, true);
	M.AssistMode = EGTAssistMode::Hug;     // the full hug (an option since 2026-11-09; PETREL's default is the ground guard)
	M.StartNorthM = 0.0;
	M.StartHeadingRadians = 0.3;
	FGTFlightRun Run;
	Run.Start(M, &Ground, nullptr);
	const FGTAssistProfile& P = Run.GetSpec().Assist;
	FGTPilotInput In;   // wings level, throttle untouched: only the assist steers height
	double MinAgl = 1e9, MaxAgl = -1e9;
	for (int K = 0; K < 120 * 90; ++K)
	{
		Run.StepTick(In);
		double Agl = 0.0;
		GT_CHECK(Run.GetAglM(Agl));
		if (K > 120 * 5) { MinAgl = std::min(MinAgl, Agl); MaxAgl = std::max(MaxAgl, Agl); }
	}
	GT_INFO("90 s over rolling terrain: AGL %.1f to %.1f m (band %.0f to %.0f, preferred %.0f), contacts %d, assist saturated ticks %d",
		MinAgl, MaxAgl, P.MinAglM, P.MaxAglM, P.PreferredAglM, Run.GetContacts(), Run.GetAssist().SaturatedTicks);
	GT_CHECK(MinAgl >= P.MinAglM * 0.8);
	GT_CHECK(MaxAgl <= P.MaxAglM);
	GT_CHECK_EQ(Run.GetContacts(), 0);
	GT_CHECK_EQ(Run.GetAssist().SaturatedTicks, 0);
}

GT_TEST(petrel_assist_respects_the_climb_limit_and_cannot_hover_the_wing)
{
	// A cliff the wing cannot out-climb: the assist must saturate (and say so), never exceed the climb limit, and the wing
	// keeps flying (a bounce at worst), never hovering.
	struct FCliff final : IGTGroundQuery
	{
		bool GetGroundHeightM(double, double N, double& Out) const override { Out = N > 400.0 ? 300.0 : 0.0; return true; }
	} Ground;
	FGTMissionSpec M = OpenAirMission(EGTAircraftId::Petrel, 45.0, true);
	M.AssistMode = EGTAssistMode::Hug;
	FGTFlightRun Run;
	Run.Start(M, &Ground, nullptr);
	FGTPilotInput In;
	double MaxVertical = 0.0, MinSpeed = 1e9;
	for (int K = 0; K < 120 * 40; ++K)
	{
		Run.StepTick(In);
		MaxVertical = std::max(MaxVertical, std::fabs(Run.GetVelocityMps().Z));
		MinSpeed = std::min(MinSpeed, Run.GetSpeedMps());
	}
	GT_INFO("300 m cliff: saturated ticks %d, contacts %d (bounces), peak vertical speed %.2f m/s (limit %.1f), min speed %.1f m/s",
		Run.GetAssist().SaturatedTicks, Run.GetContacts(), MaxVertical, Run.GetSpec().MaxClimbMps, MinSpeed);
	GT_CHECK(Run.GetAssist().SaturatedTicks > 0);
	GT_CHECK(MaxVertical <= Run.GetSpec().MaxClimbMps * 1.3);
	GT_CHECK(MinSpeed > Run.GetModel().GetStallSpeedMps());
	GT_CHECK(Run.IsRunning());
}

GT_TEST(petrel_forgiving_success_scripted_pilot_reaches_the_goal_under_three_seconds_exposed)
{
	const FValley& V = PetrelValley();
	const FFlown F = FlyValley(V, EGTAircraftId::Petrel, 30.0);
	GT_INFO("scripted terrain-following run: %s in %.1f s, flew %.0f m of a %.0f m valley, exposed %.2f s (%d segment), closest call %.1f m, AGL %.1f to %.1f m, max distance from centreline %.0f m (rim %.0f m), min speed %.1f m/s, contacts %d, assist saturated ticks %d",
		GTOutcomeText(F.Outcome), F.Seconds, F.DistanceM, V.TotalLengthM, F.Exposure, F.SeenSegments, F.ClosestCallM, F.MinAgl, F.MaxAgl, F.MaxLateralM, V.RimDistanceM(), F.MinSpeed, F.Contacts, F.SaturatedTicks);
	GT_CHECK(F.Outcome == EGTRunOutcome::Complete);
	GT_CHECK(F.Exposure < 3.0);
	GT_CHECK_EQ(F.Contacts, 0);
	GT_CHECK_EQ(F.SaturatedTicks, 0);
	GT_CHECK(F.MaxLateralM < V.RimDistanceM());
	GT_CHECK(F.MinSpeed > 0.8 * GTGetAircraftSpec(EGTAircraftId::Petrel).MinSpeedMps);
}

GT_TEST(petrel_flying_high_above_the_floor_gets_locked_and_the_run_ends)
{
	const FValley& V = PetrelValley();
	const FFlown F = FlyValley(V, EGTAircraftId::Petrel, 140.0);   // top of the assist band: well above the 60 m mask
	GT_INFO("flying at the top of the band: %s after %.1f s, exposure %.2f s", GTOutcomeText(F.Outcome), F.Seconds, F.Exposure);
	GT_CHECK(F.Outcome == EGTRunOutcome::Locked);
	GT_CHECK_NEAR(F.Exposure, 3.0, 0.03);
}

GT_TEST(petrel_mission_pace_at_the_28_mps_cruise)
{
	// 2026-11-09: PETREL cruises at 28 m/s, so a 1.5 km valley run takes about 53 s at cruise (SKILL_CONTENT.md 6.6; it was 58 s at 25 m/s).
	// The synthetic valley's line is a little longer than 1.5 km and has bends, so allow a few seconds either way.
	const FValley& V = PetrelValley();
	const FFlown F = FlyValley(V, EGTAircraftId::Petrel, 30.0, 1.0, 3.0, 1.5, nullptr, 53.0);
	GT_INFO("pace at cruise (%.0f m/s), ground guard, pilot flying 30 m: %s in %.1f s over %.0f m, exposed %.2f s, contacts %d, saturated ticks %d, min AGL %.1f m",
		GTGetAircraftSpec(EGTAircraftId::Petrel).CruiseSpeedMps, GTOutcomeText(F.Outcome), F.Seconds, V.TotalLengthM, F.Exposure, F.Contacts, F.SaturatedTicks, F.MinAgl);
	GT_CHECK(F.Outcome == EGTRunOutcome::Complete);
	GT_CHECK_RANGE(F.Seconds, 48.0, 58.0);
	GT_CHECK(F.Exposure < 3.0);
	GT_CHECK_EQ(F.Contacts, 0);
	GT_CHECK_EQ(F.SaturatedTicks, 0);
}
