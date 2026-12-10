// TERRAIN RUN ARCADE: Versus Battle rules (Docs/GroundTruth/ARCADE_VERSUS.md). Engine-free.
#include <cmath>
#include <vector>

#include "Arcade/GTArcadeVersus.h"
#include "Arcade/GTArcadeGhost.h"
#include "Arcade/GTArcadeInputFold.h"
#include "Arcade/GTArcadeModes.h"
#include "GTTestHarness.h"
#include "GTTestSupport.h"

namespace
{
	namespace V = GTArcade::Versus;

	std::vector<FGTGate> VGates(int Count)
	{
		std::vector<FGTGate> Out(static_cast<size_t>(Count));
		for (int I = 0; I < Count; ++I) { Out[static_cast<size_t>(I)].RadiusM = 20.0; Out[static_cast<size_t>(I)].CentreM = FGTVec3(0.0, 300.0 * (I + 1), 100.0); }
		return Out;
	}

	V::FRound VRound(int Gates = 5) { V::FRound R; R.Reset(Gates); return R; }
}

GT_TEST(arcade_versus_first_through_a_gate_gets_the_bonus_once)
{
	V::FRound R = VRound();
	GT_CHECK(V::OnGate(R, 1, 0, 100, 5.0));     // P2 first
	GT_CHECK(!V::OnGate(R, 0, 0, 100, 5.5));    // P1 second: points, no bonus
	GT_CHECK_EQ(R.P[0].Score(), 100);
	GT_CHECK_EQ(R.P[1].Score(), 100 + V::kFirstBonus);
	GT_CHECK(!V::OnGate(R, 1, 0, 100, 6.0));    // a repeat of the same gate is ignored
	GT_CHECK_EQ(R.P[1].Gates, 1);
	GT_CHECK(V::OnGate(R, 1, 2, 100, 6.0));     // order does not matter: gate 2 after a miss of gate 1 is fine
	V::OnMiss(R, 1, 1);
	GT_CHECK(R.P[1].Resolved == 3 && R.P[1].Gates == 2);
	V::OnMiss(R, 1, 1);                         // a repeat changes nothing
	GT_CHECK_EQ(R.P[1].Resolved, 3);
	GT_CHECK_EQ(R.FirstBy[0], 1);
}

GT_TEST(arcade_versus_same_tick_clear_goes_to_the_first_caller_and_ties_break_by_gates_then_time)
{
	V::FRound R = VRound(2);
	V::OnGate(R, 0, 0, 100, 4.0); V::OnGate(R, 1, 0, 100, 4.0);
	GT_CHECK_EQ(R.P[0].FirstBonuses, 1);
	GT_CHECK_EQ(R.P[1].FirstBonuses, 0);
	V::OnGate(R, 1, 1, 100, 9.0); V::OnGate(R, 0, 1, 100, 9.5);   // P2 takes gate 2 first: scores 300 vs 300
	GT_CHECK_EQ(R.P[0].Score(), 300);
	GT_CHECK_EQ(R.P[1].Score(), 300);
	GT_CHECK_EQ(V::DecideWinner(R), 1);                           // equal gates, P2 reached the last one earlier
	R.P[1].LastGateT = R.P[0].LastGateT;
	GT_CHECK_EQ(V::DecideWinner(R), -1);                          // a dead heat
}

GT_TEST(arcade_versus_a_squeezed_pilot_is_judged_on_the_smaller_gate)
{
	V::FRound R = VRound();
	GT_CHECK_EQ(V::PassPoints(R, 1, 16.0, 20.0, 100), 100);
	V::OnSabotage(R, 0, V::ESabotage::Squeeze);
	GT_CHECK_EQ(V::PassPoints(R, 1, 16.0, 20.0, 100), 0);     // 16 m off a 14 m gate
	GT_CHECK_EQ(V::PassPoints(R, 1, 12.0, 20.0, 100), 100);
	GT_CHECK_EQ(V::PassPoints(R, 0, 16.0, 20.0, 100), 100);   // the taker is untouched
}

GT_TEST(arcade_versus_cash_counts_and_a_finished_round_stops_scoring)
{
	V::FRound R = VRound(2);
	V::OnCash(R, 0, 300);
	GT_CHECK_EQ(R.P[0].Score(), 300);
	V::OnGate(R, 0, 0, 100, 1.0); V::OnGate(R, 0, 1, 100, 2.0);
	GT_CHECK(R.P[0].bFinished && !R.P[1].bFinished && !V::BothFinished(R));
	V::MarkDone(R, 1);
	GT_CHECK(V::BothFinished(R));
	V::Finish(R);
	GT_CHECK_EQ(R.Winner, 0);
	const int S = R.P[0].Score();
	V::OnCash(R, 0, 300); V::OnGate(R, 1, 0, 100, 3.0);
	GT_CHECK_EQ(R.P[0].Score(), S);
	GT_CHECK_EQ(R.P[1].Gates, 0);
}

GT_TEST(arcade_versus_sabotage_lands_on_the_opponent_never_the_taker)
{
	V::FRound R = VRound();
	V::OnSabotage(R, 0, V::ESabotage::Squeeze);
	GT_CHECK(!R.P[0].Fx.Squeezed() && R.P[1].Fx.Squeezed());
	V::OnSabotage(R, 1, V::ESabotage::Jam);
	GT_CHECK(V::HudJammed(R, 0) && !V::HudJammed(R, 1));
	V::OnSabotage(R, 0, V::ESabotage::Cloak);
	GT_CHECK(!V::GhostVisibleTo(R, 1) && V::GhostVisibleTo(R, 0));
	GT_CHECK_EQ(R.P[0].SabotageTaken, 2);
}

GT_TEST(arcade_versus_effects_decay_and_squeeze_is_spent_by_gates)
{
	V::FRound R = VRound();
	V::OnSabotage(R, 0, V::ESabotage::Squeeze);
	GT_CHECK_NEAR(V::EffectiveGateRadius(R, 1, 20.0), 14.0, 1e-9);
	GT_CHECK_NEAR(V::EffectiveGateRadius(R, 0, 20.0), 20.0, 1e-9);
	GT_CHECK_NEAR(V::EffectiveGateRadius(R, 1, 10.0), V::kMinRadiusM, 1e-9);   // the floor
	GT_CHECK_NEAR(V::EffectiveGateRadius(R, 1, 6.0), 6.0, 1e-9);               // never grows a small gate
	V::OnGate(R, 1, 0, 100, 1.0); V::OnGate(R, 1, 1, 100, 2.0); V::OnGate(R, 1, 2, 100, 3.0);
	GT_CHECK(!R.P[1].Fx.Squeezed());                                           // three gates spent it
	V::OnSabotage(R, 0, V::ESabotage::Squeeze);
	V::OnSabotage(R, 0, V::ESabotage::Squeeze);                                // refresh, not stack
	GT_CHECK_EQ(R.P[1].Fx.SqueezeGatesLeft, V::kSqueezeGates);
	V::Tick(R, V::kSqueezeSeconds + 0.1);
	GT_CHECK(!R.P[1].Fx.Squeezed());
	GT_CHECK_EQ(R.P[1].Fx.SqueezeGatesLeft, 0);
	V::OnSabotage(R, 0, V::ESabotage::Jam);
	V::Tick(R, V::kJamSeconds - 0.1);
	GT_CHECK(V::HudJammed(R, 1));
	V::Tick(R, 0.2);
	GT_CHECK(!V::HudJammed(R, 1));
}

GT_TEST(arcade_versus_best_of_three_ends_at_two_wins_and_rematch_resets)
{
	V::FMatch M; M.Start(2);
	// round 1: P1 wins
	V::OnGate(M.Round, 0, 0, 100, 1.0);
	GT_CHECK(M.EndRound());
	GT_CHECK_EQ(M.Wins[0], 1);
	GT_CHECK_EQ(M.RoundNumber(), 2);
	GT_CHECK_EQ(M.Round.P[0].Gates, 0);                // fresh round
	// round 2: P2 wins
	V::OnGate(M.Round, 1, 0, 100, 1.0);
	GT_CHECK(M.EndRound());
	GT_CHECK_EQ(M.Wins[1], 1);
	// round 3: P2 wins the match
	V::OnGate(M.Round, 1, 0, 100, 1.0);
	GT_CHECK(!M.EndRound());
	GT_CHECK(M.bOver && M.Winner == 1);
	M.Rematch();
	GT_CHECK(!M.bOver && M.Wins[0] == 0 && M.Wins[1] == 0 && M.RoundsPlayed == 0 && M.Round.GateCount == 2);
	// 2-0
	V::OnGate(M.Round, 0, 0, 100, 1.0); M.EndRound();
	V::OnGate(M.Round, 0, 0, 100, 1.0);
	GT_CHECK(!M.EndRound() && M.bOver && M.Winner == 0 && M.RoundsPlayed == 2);
}

GT_TEST(arcade_versus_dead_heat_rounds_give_no_pip_and_three_of_them_end_level)
{
	V::FMatch M; M.Start(1);
	for (int I = 0; I < 3; ++I) { M.EndRound(); }
	GT_CHECK(M.bOver && M.Winner == -1 && M.Wins[0] == 0 && M.Wins[1] == 0);
	GT_CHECK(!M.EndRound());                           // nothing after the match is over
}

GT_TEST(arcade_versus_sabotage_pickups_fit_the_gaps_and_are_taken_once)
{
	GT_CHECK(V::Layout(VGates(2)).empty());
	const std::vector<V::FPickup> L = V::Layout(VGates(8));
	GT_CHECK_EQ(L.size(), 3);                                                   // gaps (2,3) (4,5) (6,7) in 1-based gates
	GT_CHECK_NEAR(L[0].CentreM.Y, 750.0, 1e-9);                                  // midway between gate index 1 (y 600) and 2 (y 900)
	GT_CHECK(L[0].Kind == V::ESabotage::Squeeze && L[1].Kind == V::ESabotage::Jam && L[2].Kind == V::ESabotage::Cloak);
	GT_CHECK(L[0].CentreM.X * L[1].CentreM.X < 0.0);
	V::FPickupTracker T; T.Reset(L.size());
	const FGTVec3 A(L[0].CentreM.X, L[0].CentreM.Y - 40.0, 100.0), B(L[0].CentreM.X, L[0].CentreM.Y + 40.0, 100.0);
	GT_CHECK_EQ(T.Tick(L, A, B), static_cast<int>(V::ESabotage::Squeeze));
	GT_CHECK_EQ(T.Tick(L, A, B), -1);                                           // already taken
	GT_CHECK(T.IsTaken(0) && !T.IsTaken(1));
}

GT_TEST(arcade_versus_mode_stays_split_free_and_the_record_ghost_stays_off)
{
	GT_CHECK(!GTArcade::GhostAllowed(EGTPlayMode::VersusBattle));
	GT_CHECK(GTArcade::ModeInfo(1).Mode == EGTPlayMode::VersusBattle);
}

GT_TEST(arcade_versus_each_side_flies_only_its_own_aircraft)
{
	FGTRawInput Dev;
	Dev.bArcadeProfile = true;
	Dev.Set(GTArcade::SideControl(1, 0), true);   // P2 stick up
	FGTRawInput S0, S1;
	const FGTRawInput& F0 = GTArcade::FoldForFlight(Dev, 0, true, false, S0);
	const bool bP1Moved = F0.IsDown(EGTControl::KeyUp) || F0.IsDown(EGTControl::KeyDown);
	const FGTRawInput& F1 = GTArcade::FoldForFlight(Dev, 1, true, false, S1);
	GT_CHECK(!bP1Moved && (F1.IsDown(EGTControl::KeyUp) || F1.IsDown(EGTControl::KeyDown)));   // the yoke maps stick-up to one of the pitch keys
}
