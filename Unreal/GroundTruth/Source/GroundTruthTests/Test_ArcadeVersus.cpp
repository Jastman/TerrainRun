// TERRAIN RUN ARCADE: Versus Battle rules (Docs/GroundTruth/ARCADE_VERSUS.md). Engine-free.
#include <cmath>
#include <vector>

#include "Arcade/GTArcadeVersus.h"
#include "Arcade/GTArcadeGhost.h"
#include "Arcade/GTArcadeInputFold.h"
#include "Arcade/GTArcadeModes.h"
#include "Flight/GTFlightRun.h"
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
	V::FMatch M; M.Start(2, 2);   // best of three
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
	V::FMatch M; M.Start(1, 2);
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

GT_TEST(arcade_versus_a_crash_costs_a_life_and_150_points_and_the_pilot_waits_then_blinks)
{
	V::FRound R = VRound();
	V::OnCash(R, 0, 1000);
	GT_CHECK(V::OnCrash(R, 0) == V::ECrash::LifeLost);
	GT_CHECK_EQ(R.P[0].Lives, 2);
	GT_CHECK_EQ(R.P[0].Score(), 1000 - V::kCrashPenalty);
	GT_CHECK(R.P[0].bDown);
	GT_CHECK(V::OnCrash(R, 0) == V::ECrash::Ignored);              // already down: no second life lost
	V::Tick(R, V::kRespawnDelayS - 0.1);
	GT_CHECK(R.P[0].bDown && !V::TakeRespawn(R, 0));
	V::Tick(R, 0.2);
	GT_CHECK(!R.P[0].bDown && V::TakeRespawn(R, 0) && !V::TakeRespawn(R, 0));   // once
	GT_CHECK(R.P[0].InvulnLeftS > 0.0);
	GT_CHECK(V::OnCrash(R, 0) == V::ECrash::Ignored);              // blinking: cannot crash again at once
	GT_CHECK_EQ(R.P[0].Lives, 2);
	V::Tick(R, V::kInvulnS + 0.1);
	GT_CHECK(V::OnCrash(R, 0) == V::ECrash::LifeLost);
	GT_CHECK_EQ(R.P[0].Score(), 1000 - 2 * V::kCrashPenalty);
	GT_CHECK_EQ(V::kCrashPenalty, 150);
}

GT_TEST(arcade_versus_the_score_never_goes_below_zero)
{
	V::FRound R = VRound();
	V::OnCrash(R, 1);
	GT_CHECK_EQ(R.P[1].Score(), 0);
}

GT_TEST(arcade_versus_losing_the_third_life_hands_the_other_pilot_the_win_at_once)
{
	V::FRound R = VRound();
	V::OnGate(R, 0, 0, 500, 1.0);                                  // P1 is behind on score
	for (int I = 0; I < 2; ++I) { GT_CHECK(V::OnCrash(R, 1) == V::ECrash::LifeLost); V::Tick(R, 5.0); V::TakeRespawn(R, 1); V::Tick(R, 3.0); }
	GT_CHECK(!R.bOver);
	GT_CHECK(V::OnCrash(R, 1) == V::ECrash::Eliminated);
	GT_CHECK(R.bOver && R.bElimination && R.Winner == 0);
	GT_CHECK(V::OnCrash(R, 0) == V::ECrash::Ignored);              // nothing counts after the end
	V::FRound Q = VRound();                                        // the leader can lose by crashing out too
	V::OnGate(Q, 1, 0, 900, 1.0);
	for (int I = 0; I < 3; ++I) { V::OnCrash(Q, 1); V::Tick(Q, 5.0); V::TakeRespawn(Q, 1); V::Tick(Q, 3.0); }
	GT_CHECK(Q.bOver && Q.Winner == 0);
}

GT_TEST(arcade_versus_the_single_battle_ends_the_match_and_rematch_starts_fresh)
{
	V::FMatch M; M.Start(3);
	for (int I = 0; I < 3; ++I) { V::OnCrash(M.Round, 1); V::Tick(M.Round, 5.0); V::TakeRespawn(M.Round, 1); V::Tick(M.Round, 3.0); }
	GT_CHECK(!M.EndRound());
	GT_CHECK(M.bOver && M.Winner == 0 && M.Wins[0] == 1);
	M.Rematch();
	GT_CHECK(!M.bOver && M.Round.P[1].Lives == V::kLives && M.Round.P[1].Score() == 0 && M.NeededWins == 1);
}

GT_TEST(arcade_versus_a_level_finish_is_sudden_death_when_the_engine_can_fly_on)
{
	V::FRound R = VRound(3);
	V::OnGate(R, 0, 0, 500, 1.0); V::OnGate(R, 1, 0, 500, 1.0);   // 600 vs 500: P1 first bonus; make them level with cash
	V::OnCash(R, 1, 100);
	GT_CHECK_EQ(R.P[0].Score(), R.P[1].Score());
	V::Finish(R, false);
	GT_CHECK(R.bSuddenDeath && !R.bOver);
	V::OnGate(R, 1, 1, 500, 9.0);
	GT_CHECK(R.bOver && R.Winner == 1);                            // the first gate through
	V::FRound F = VRound(3);                                       // forced (cannot fly on): the old tie-breaks decide
	V::OnGate(F, 0, 0, 500, 1.0); V::OnGate(F, 1, 0, 500, 2.0); V::OnCash(F, 1, 100);
	V::Finish(F, true);
	GT_CHECK(F.bOver && !F.bSuddenDeath);
}

GT_TEST(arcade_versus_the_respawn_point_is_the_last_gate_passed_or_the_start_and_never_in_terrain)
{
	const std::vector<FGTGate> G = VGates(4);
	const FGTVec3 Start(5.0, -50.0, 100.0), Fwd(0.0, 1.0, 0.0);
	V::FRespawnPoint P0 = V::RespawnPoint(G, -1, Start, Fwd, 90.0);
	GT_CHECK(P0.bAtStart && P0.PosM.Y == -50.0);
	V::FRespawnPoint P1 = V::RespawnPoint(G, 2, Start, Fwd, 50.0);
	GT_CHECK(!P1.bAtStart && P1.PosM.Y == 900.0 && P1.PosM.Z == 100.0);
	V::FRespawnPoint P2 = V::RespawnPoint(G, 2, Start, Fwd, 300.0);   // the ground rose: lifted to 40 m above it
	GT_CHECK_NEAR(P2.PosM.Z, 340.0, 1e-9);
	GT_CHECK_NEAR(P2.Forward.Size(), 1.0, 1e-9);
	V::FRound R = VRound(4);
	V::OnGate(R, 0, 0, 100, 1.0); V::OnGate(R, 0, 1, 100, 2.0); V::OnMiss(R, 0, 2);
	GT_CHECK_EQ(R.P[0].LastGatePassed, 1);                         // a miss is not a pass
}

GT_TEST(arcade_versus_the_blink_alternates_while_invulnerable_and_stops_after)
{
	V::FPlayer P;
	GT_CHECK(V::BlinkVisible(P));
	P.InvulnLeftS = 2.0;
	int On = 0, Off = 0;
	for (int I = 0; I < 40; ++I) { P.InvulnLeftS = 2.0 - 0.05 * I; (V::BlinkVisible(P) ? On : Off)++; }
	GT_CHECK(On > 5 && Off > 5);
	P.InvulnLeftS = 0.0;
	GT_CHECK(V::BlinkVisible(P));
}

GT_TEST(arcade_versus_either_start_pauses_everything_and_each_pilot_has_their_own_menu)
{
	V::FPause Pz;
	GT_CHECK(!Pz.bPaused && Pz.SimScale() == 1.0);
	Pz.Pause(1);
	GT_CHECK(Pz.bPaused && Pz.PausedBy == 1 && Pz.SimScale() == 0.0);
	Pz.Move(0, 1); Pz.Move(1, 1); Pz.Move(1, 1);
	GT_CHECK(Pz.Cursor[0] == 1 && Pz.Cursor[1] == 2);              // independent cursors
	GT_CHECK(Pz.Confirm(0) == V::EPauseAction::InvertToggled && Pz.bInvertPitch[0] && !Pz.bInvertPitch[1]);
	GT_CHECK(Pz.bPaused);                                          // toggling a setting does not resume
	GT_CHECK(Pz.Confirm(1) == V::EPauseAction::Restart && !Pz.bPaused);
	Pz.Pause(0); Pz.Move(0, -1);                                   // wraps: Resume -> Exit
	GT_CHECK(Pz.Cursor[0] == 3 && Pz.Confirm(0) == V::EPauseAction::Exit);
	Pz.Pause(0);
	Pz.Pause(1);
	GT_CHECK(Pz.bPaused && Pz.PausedBy == 0);   // START opens, but does not confirm or back out
	Pz.Back();
	GT_CHECK(!Pz.bPaused && Pz.PausedBy == -1 && Pz.SimScale() == 1.0);
	Pz.Pause(1);
	GT_CHECK(Pz.Confirm(1) == V::EPauseAction::Resumed);           // item 0 is Resume
	GT_CHECK(Pz.Confirm(0) == V::EPauseAction::None);              // nothing when not paused
	GT_CHECK(Pz.bInvertPitch[0]);                                  // the setting survives the pause
}

GT_TEST(arcade_versus_the_music_ducks_to_half_smoothly_while_paused_and_returns_to_full)
{
	double G = 1.0;
	G = V::StepDuck(G, true, 0.1);
	GT_CHECK(G < 1.0 && G > V::kDuckGain);                         // smooth, not a jump
	for (int I = 0; I < 40; ++I) { G = V::StepDuck(G, true, 0.1); }
	GT_CHECK_NEAR(G, 0.5, 1e-12);
	G = V::StepDuck(G, false, 0.1);
	GT_CHECK(G > 0.5 && G < 1.0);
	for (int I = 0; I < 40; ++I) { G = V::StepDuck(G, false, 0.1); }
	GT_CHECK_NEAR(G, 1.0, 1e-12);
}

GT_TEST(arcade_versus_the_run_core_waits_downed_after_a_crash_and_flies_on_after_the_respawn)
{
	GTTest::FFlatGround Ground(100.0);
	FGTMissionSpec M = GTTest::OpenAirMission(EGTAircraftId::Petrel, 30.0, false);
	M.bCrashOnImpact = true;
	FGTFlightRun Run;
	Run.SetRespawnOnCrash(true);
	Run.Start(M, &Ground, nullptr);
	Run.SetRespawnOnCrash(true);
	Run.ExternalCrash(FGTVec3(0.0, 400.0, 105.0), false);
	GT_CHECK(Run.IsRunning() && Run.IsDowned() && Run.GetCrashCount() == 1);   // the run did not end
	GT_CHECK(Run.GetOutcome() != EGTRunOutcome::Crashed);
	const uint64_t T0 = Run.GetTickIndex();
	const FGTVec3 Where = Run.GetPositionM();
	for (int K = 0; K < 60; ++K) { Run.StepTick(FGTPilotInput()); }
	GT_CHECK(Run.IsDowned() && Run.GetTickIndex() == T0 + 60 && (Run.GetPositionM() - Where).Size() < 1e-9);   // clock runs, aircraft frozen
	Run.Respawn(FGTVec3(0.0, 700.0, 160.0), FGTVec3(1.0, 1.0, 0.0), 30.0);
	GT_CHECK(!Run.IsDowned() && Run.IsRunning());
	for (int K = 0; K < 240; ++K) { Run.StepTick(FGTPilotInput()); }
	GT_CHECK(Run.IsRunning() && !Run.IsDowned() && Run.GetCrashCount() == 1);   // 2 s of level flight, no new crash
	GT_CHECK(Run.GetPositionM().X > 20.0 && Run.GetPositionM().Y > 700.0);      // it flew along the given forward (north-east)
	GT_CHECK(Run.GetPositionM().Z > 100.0 + 1.2);
}

GT_TEST(arcade_versus_the_win_camera_orbits_the_winner_at_a_steady_distance_and_is_off_without_a_winner)
{
	namespace V = GTArcade::Versus;
	V::FStatus S;
	FGTVec3 Eye, Aim;
	GT_CHECK(!V::WinCamPose(S, 1.0, Eye, Aim));   // no winner: the ordinary Debrief camera
	S.bWinCam = true;
	S.WinPos[0] = 100.0; S.WinPos[1] = -40.0; S.WinPos[2] = 500.0;
	S.WinSizeM = 1.5;
	double MinD = 1e9, MaxD = 0.0, FirstAngle = 0.0, LastAngle = 0.0;
	for (int K = 0; K <= 200; ++K)
	{
		const double T = 0.05 * K;
		GT_CHECK(V::WinCamPose(S, T, Eye, Aim));
		GT_CHECK(std::fabs(Aim.X - 100.0) < 1e-9 && std::fabs(Aim.Z - 500.0) < 1e-9);   // always looks at the winner
		const double D = (Eye - Aim).Size();
		MinD = std::min(MinD, D); MaxD = std::max(MaxD, D);
		GT_CHECK(Eye.Z > Aim.Z);   // above it
		const double A = std::atan2(Eye.Y - Aim.Y, Eye.X - Aim.X);
		if (K == 0) { FirstAngle = A; }
		LastAngle = A;
	}
	GT_CHECK(MinD > 2.5 * S.WinSizeM && MaxD < 5.0 * S.WinSizeM);   // a close orbit, framed by the airframe size
	GT_CHECK(std::fabs(LastAngle - FirstAngle) > 0.3);               // and it moves round
	V::FStatus Tiny;
	Tiny.bWinCam = true; Tiny.WinSizeM = 0.3;
	GT_CHECK(V::WinCamPose(Tiny, 0.0, Eye, Aim) && (Eye - Aim).Size() >= 2.0);   // a camera quad still gets a usable distance
}

GT_TEST(arcade_versus_the_displayed_crash_cost_is_crashes_times_the_penalty_even_when_the_score_is_floored)
{
	namespace V = GTArcade::Versus;
	V::FRound R;
	R.Reset(10);
	V::OnCrash(R, 0);
	R.P[0].InvulnLeftS = 0.0;
	R.P[0].bDown = false;
	V::OnCrash(R, 0);
	GT_CHECK(R.P[0].Crashes == 2 && R.P[0].Score() == 0);   // floored at zero ...
	GT_CHECK(R.P[0].Crashes * V::kCrashPenalty == 300);      // ... but the bar can still show what the crashes cost
}

GT_TEST(arcade_versus_a_tall_split_view_keeps_the_vertical_field_of_view_and_widening_only_adds_to_it)
{
	namespace V = GTArcade::Versus;
	const double Aspect = 0.5 * 1920.0 / 1080.0;
	const double H0 = 76.0 * 3.14159265358979 / 180.0;
	const double TanV0 = std::tan(0.5 * H0) / (16.0 / 9.0);
	const double HFlat = V::SplitHorizontalFov(76.0, Aspect, 1.0) * 3.14159265358979 / 180.0;
	GT_CHECK(std::fabs(std::tan(0.5 * HFlat) / Aspect - TanV0) < 1e-9);          // same vertical view as the full-width camera
	GT_CHECK(V::SplitHorizontalFov(76.0, Aspect, 1.3) > V::SplitHorizontalFov(76.0, Aspect, 1.0));
	GT_CHECK(V::SplitHorizontalFov(76.0, Aspect) < 76.0);                        // a half-width view is narrower than the full screen
	GT_CHECK(V::SplitHorizontalFov(92.0, Aspect) > V::SplitHorizontalFov(76.0, Aspect));   // the speed widening carries over
}

GT_TEST(arcade_versus_the_course_is_cut_to_about_two_minutes_at_cruise_speed_and_never_below_the_minimum)
{
	namespace V = GTArcade::Versus;
	std::vector<FGTGate> Gates(40);
	for (size_t I = 0; I < Gates.size(); ++I) { Gates[I].CentreM = FGTVec3(0.0, 300.0 * static_cast<double>(I + 1), 100.0); }   // 300 m apart, due north
	const FGTVec3 Start(0.0, 0.0, 100.0);
	const int Cap = V::CourseGateCap(Gates, Start, 40.0);   // 40 m/s: 7.5 s a gate, 105 s = 14 gates
	GT_CHECK(Cap == 14);
	GT_CHECK(V::CourseSeconds(Gates, Cap, Start, 40.0) <= V::kCourseTargetS + 1e-9);
	GT_CHECK(V::CourseGateCap(Gates, Start, 400.0) == 40);        // a fast aircraft keeps the whole course
	GT_CHECK(V::CourseGateCap(Gates, Start, 1.0) == V::kCourseMinGates);   // a slow one never drops below the minimum
	std::vector<FGTGate> Few(4);
	GT_CHECK(V::CourseGateCap(Few, Start, 1.0) == 4);             // a short course is left alone
}

GT_TEST(arcade_versus_the_tag_over_the_other_pilot_projects_like_the_gate_marker)
{
	namespace V = GTArcade::Versus;
	const FGTVec3 Cam(0.0, 0.0, 100.0), Fwd(0.0, 1.0, 0.0), Up(0.0, 0.0, 1.0);
	const V::FTagPoint Ahead = V::ProjectTag(Cam, Fwd, Up, 80.0, 0.889, FGTVec3(0.0, 200.0, 100.0));
	GT_CHECK(Ahead.bOnScreen && std::fabs(Ahead.X) < 1e-6 && std::fabs(Ahead.Y) < 1e-6 && std::fabs(Ahead.DistM - 200.0f) < 1e-3f);
	const V::FTagPoint Right = V::ProjectTag(Cam, Fwd, Up, 80.0, 0.889, FGTVec3(100.0, 200.0, 100.0));
	GT_CHECK(Right.X > 0.0f);                                       // to the right of the view
	const V::FTagPoint Behind = V::ProjectTag(Cam, Fwd, Up, 80.0, 0.889, FGTVec3(30.0, -50.0, 100.0));
	GT_CHECK(!Behind.bOnScreen && std::fabs(Behind.X) >= 2.0f);     // behind the camera: pinned to the side, off screen
}
