// Loading-cutscene flyover path (Arcade/GTArcadeFlyover.h).
#include <cmath>
#include <string>
#include <vector>

#include "Arcade/GTArcadeFlyover.h"
#include "GTTestHarness.h"

namespace
{
	std::vector<double> Bumpy(int N)
	{
		std::vector<double> G(N);
		for (int I = 0; I < N; ++I) { G[I] = 2000.0 + 600.0 * std::sin(I * 0.07) + (I % 17 == 0 ? 80.0 : 0.0) + 3.0 * I; }
		return G;
	}
}

GT_TEST(arcade_flyover_progress_is_monotonic_from_zero_to_one_and_never_stands_still)
{
	double Last = -1.0;
	for (double T = 0.0; T <= 20.0001; T += 0.05)
	{
		const double P = GTArcade::Flyover::Progress(T, 20.0);
		GT_CHECK(P >= Last);
		Last = P;
	}
	GT_CHECK(std::fabs(GTArcade::Flyover::Progress(0.0, 20.0)) < 1e-9);
	GT_CHECK(std::fabs(GTArcade::Flyover::Progress(20.0, 20.0) - 1.0) < 1e-9);
	GT_CHECK(GTArcade::Flyover::Progress(0.1, 20.0) > 0.0004);   // moving from the first frame
}

GT_TEST(arcade_flyover_every_track_is_smooth_calm_at_the_start_and_at_a_cinematic_speed)
{
	using namespace GTArcade::Flyover;
	for (const char* Id : { "matterhorn", "new_york" })
	{
		const FSpec& S = *SpecFor(Id);
		const int Frames = static_cast<int>(S.DurationS * 30.0);
		auto UAt = [&](double T) { return S.bClosed ? T / S.DurationS : Progress(T, S.DurationS, S.EaseGain); };
		FTrackPoint Prev = Track(S, UAt(-1.0 / 30.0));   // one frame before the start: a closed track's seam is checked too
		if (!S.bClosed) { Prev = Track(S, UAt(0.0)); }
		double MaxSpeed = 0.0, PrevHeading = 0.0, FirstSecondM = 0.0, MeanSpeed = TrackLengthM(S) / S.DurationS;
		for (int F = 1; F <= Frames; ++F)
		{
			const FTrackPoint P = Track(S, UAt(F / 30.0));
			const double Step = std::hypot(P.EastM - Prev.EastM, P.NorthM - Prev.NorthM);
			MaxSpeed = std::max(MaxSpeed, Step * 30.0);
			if (F <= 30) { FirstSecondM += Step; }
			const double Heading = std::atan2(P.EastM - Prev.EastM, P.NorthM - Prev.NorthM);
			double Dh = Heading - PrevHeading; while (Dh > 3.14159265) { Dh -= 6.28318531; } while (Dh < -3.14159265) { Dh += 6.28318531; }
			if (F > 2 || (S.bClosed && F > 1)) { GT_CHECK_MSG(std::fabs(Dh) < 0.07, "%s heading jumps %.3f rad at frame %d", Id, Dh, F); }
			PrevHeading = Heading;
			Prev = P;
		}
		GT_CHECK_MSG(MaxSpeed < 400.0, "%s max %.0f m/s", Id, MaxSpeed);
		GT_CHECK_MSG(S.bClosed || FirstSecondM < 0.5 * MeanSpeed, "%s covers %.0f m in its first second (mean speed %.0f m/s): not a calm start", Id, FirstSecondM, MeanSpeed);
	}
}

GT_TEST(arcade_flyover_profile_never_dips_under_the_ground_and_is_smooth)
{
	const std::vector<double> G = Bumpy(300);
	const std::vector<double> H = GTArcade::Flyover::ProfileHeights(G, 15.0, 100.0, 300.0, 120.0);
	GT_CHECK(H.size() == G.size());
	double MaxStep = 0.0;
	for (size_t I = 0; I < G.size(); ++I)
	{
		GT_CHECK_MSG(H[I] >= G[I] - 1e-9, "profile under the ground at %zu", I);
		if (I > 0) { MaxStep = std::max(MaxStep, std::fabs(H[I] - H[I - 1])); }
	}
	GT_CHECK_MSG(MaxStep < 120.0, "profile step %.0f m", MaxStep);
}

GT_TEST(arcade_flyover_matterhorn_opens_wide_flies_in_arcs_round_the_peak_goes_on_to_the_next_one_and_ends_wide_again)
{
	using namespace GTArcade::Flyover;
	const FSpec* S = SpecFor("matterhorn");
	GT_CHECK(S && !SpecFor("matterhorn_a") && !SpecFor("matterhorn_b"));
	if (!S) { return; }
	GT_CHECK_MSG(S->DurationS >= 32.0 && S->DurationS <= 38.0, "%.1f s", S->DurationS);   // minus the 3 s of dissolve: 28 to 35 s in the game
	const std::vector<double> Ground(200, 2500.0);
	const FAim& Summit = S->Aims[0];
	auto DistToPeak = [&](const FPose& P) { return std::hypot(P.EastM - Summit.EastM, P.NorthM - Summit.NorthM); };
	// The opening is a distant view of the whole pyramid (4 km or more), the summit dead ahead of the camera.
	const FPose First = PoseAt(*S, Ground, 0.0);
	GT_CHECK_MSG(DistToPeak(First) > 4000.0, "opens only %.0f m from the peak", DistToPeak(First));
	GT_CHECK(std::fabs(First.AimEastM - Summit.EastM) < 1.0 && std::fabs(First.AimNorthM - Summit.NorthM) < 1.0);
	// It flies towards the peak (comes within 2.5 km), then on to the second peak (the Dent d'Herens is the look-at for a stretch), and finishes wide on the summit again, so the loop's
	// dissolve is between two wide views of the pyramid, never a close-up of the tip.
	double Nearest = 1e9; bool bDent = false;
	for (double T = 0.0; T <= S->DurationS; T += 0.25)
	{
		const FPose P = PoseAt(*S, Ground, T);
		Nearest = std::min(Nearest, DistToPeak(P));
		const FAim& Dent = S->Aims[1];
		if (std::hypot(P.AimEastM - Dent.EastM, P.AimNorthM - Dent.NorthM) < 1.0) { bDent = true; }
		GT_CHECK_MSG(std::isfinite(P.HeightM) && std::isfinite(P.AimHeightM), "non-finite at %.2f", T);
		GT_CHECK_MSG(P.HeightM >= 2500.0 + 80.0, "under the profile at %.2f", T);
	}
	GT_CHECK_MSG(Nearest < 2500.0, "never closer than %.0f m", Nearest);
	GT_CHECK(bDent);
	const FPose Last = PoseAt(*S, Ground, S->DurationS);
	GT_CHECK_MSG(DistToPeak(Last) > 4000.0, "ends only %.0f m from the peak", DistToPeak(Last));
	GT_CHECK(std::fabs(Last.AimEastM - Summit.EastM) < 1.0 && std::fabs(Last.AimNorthM - Summit.NorthM) < 1.0);
	// Air: mist and thin clouds are asked for.
	GT_CHECK(S->FogDensity > 0.0 && S->CloudBottomKm > 0.0);
}

GT_TEST(arcade_flyover_new_york_is_a_closed_midtown_loop_that_ends_exactly_where_it_starts)
{
	using namespace GTArcade::Flyover;
	const FSpec* S = SpecFor("new_york");
	GT_CHECK(S && !SpecFor("new_york_b") && !SpecFor("nowhere"));
	if (!S) { return; }
	GT_CHECK_MSG(S->DurationS >= 32.0 && S->DurationS <= 46.0, "%.1f s", S->DurationS);
	GT_CHECK(S->bClosed && S->bAbsoluteHeights && S->ClearanceM >= 25.0 && S->WaypointCount <= 40);
	// Times Square (about 1230, 6450) is on the circuit, within 120 m; the Empire State Building (1207, 5375) is within 450 m of it (dead ahead down 5th Avenue).
	auto Closest = [&](double E, double N) { double B = 1e9; for (int I = 0; I <= 800; ++I) { const FTrackPoint P = Track(*S, I / 800.0); B = std::min(B, std::hypot(P.EastM - E, P.NorthM - N)); } return B; };
	GT_CHECK_MSG(Closest(1230.0, 6450.0) < 120.0, "Times Square at %.0f m", Closest(1230.0, 6450.0));
	GT_CHECK_MSG(Closest(1207.0, 5375.0) < 450.0, "Empire State at %.0f m", Closest(1207.0, 5375.0));
	// A steady pitch: the look-at is the same slope below the camera all round the circuit (frame 0 included), within half a degree, whatever the turns do.
	{
		double Lo = 1e9, Hi = -1e9;
		for (int F = 0; F < static_cast<int>(S->DurationS * 30.0); ++F)
		{
			const FPose P = PoseAt(*S, std::vector<double>(), F / 30.0);
			const double Pitch = std::atan2(P.HeightM - P.AimHeightM, std::hypot(P.AimEastM - P.EastM, P.AimNorthM - P.NorthM));
			Lo = std::min(Lo, Pitch); Hi = std::max(Hi, Pitch);
		}
		GT_CHECK_MSG(Hi - Lo < 0.0087 && Lo > 0.10 && Hi < 0.18, "pitch runs from %.3f to %.3f rad", Lo, Hi);
	}
	// The loop point: the pose at the end of the clip is the pose at its start (position, aim, bank), and the last frame is one ordinary step from the first.
	const std::vector<double> None;
	const FPose A = PoseAt(*S, None, 0.0), B = PoseAt(*S, None, S->DurationS), Last = PoseAt(*S, None, S->DurationS - 1.0 / 30.0);
	GT_CHECK(std::hypot(A.EastM - B.EastM, A.NorthM - B.NorthM) < 0.01 && std::fabs(A.HeightM - B.HeightM) < 0.01);
	GT_CHECK(std::hypot(A.AimEastM - B.AimEastM, A.AimNorthM - B.AimNorthM) < 0.01 && std::fabs(A.RollRad - B.RollRad) < 1e-6);
	const FPose Next = PoseAt(*S, None, 1.0 / 30.0);
	const double SeamStep = std::hypot(A.EastM - Last.EastM, A.NorthM - Last.NorthM), NormalStep = std::hypot(Next.EastM - A.EastM, Next.NorthM - A.NorthM);
	GT_CHECK_MSG(std::fabs(SeamStep - NormalStep) < 0.1 * NormalStep, "seam step %.2f m against %.2f m", SeamStep, NormalStep);
	// Even spacing round the circuit (speed follows spacing, constant speed: no ease).
	double Mean = 0.0, Max = 0.0;
	for (int I = 0; I < S->WaypointCount; ++I)
	{
		const FWaypoint& P = S->Waypoints[I]; const FWaypoint& Q = S->Waypoints[(I + 1) % S->WaypointCount];
		const double D = std::hypot(Q.EastM - P.EastM, Q.NorthM - P.NorthM); Mean += D; Max = std::max(Max, D);
	}
	Mean /= S->WaypointCount;
	GT_CHECK_MSG(Max < 1.3 * Mean, "gap %.0f m against a mean of %.0f m", Max, Mean);
	// Banking stays gentle.
	for (int F = 0; F <= static_cast<int>(S->DurationS * 30.0); ++F)
	{
		const FPose P = PoseAt(*S, None, F / 30.0);
		GT_CHECK(std::isfinite(P.RollRad) && std::fabs(P.RollRad) <= 0.12 + 1e-9);
	}
}

GT_TEST(arcade_flyover_cover_heights_rise_before_a_tall_building_stay_above_every_need_and_wrap)
{
	using namespace GTArcade::Flyover;
	std::vector<double> Need(100, 50.0);
	Need[40] = 300.0; Need[41] = 310.0;      // a tower
	Need[0] = 120.0;                         // and one right at the loop point
	const std::vector<double> H = CoverHeights(Need, 30.0, 350.0, 250.0);
	for (int I = 0; I < 100; ++I) { GT_CHECK_MSG(H[I] >= Need[I] - 1e-9, "station %d: %.0f under the need %.0f", I, H[I], Need[I]); }
	GT_CHECK_MSG(H[32] > 100.0, "no climb ahead of the tower (%.0f at 240 m before it)", H[32]);
	for (int I = 0; I < 100; ++I) { GT_CHECK_MSG(std::fabs(H[(I + 1) % 100] - H[I]) < 60.0, "step %d", I); }
	GT_CHECK(std::fabs(H[99] - H[0]) < 60.0);   // the seam is as smooth as anywhere else
}

GT_TEST(arcade_flyover_street_snap_moves_each_waypoint_onto_the_open_street_and_keeps_it_smooth)
{
	using namespace GTArcade::Flyover;
	FSpec S;
	S.SnapCount = 6; S.AboveStreetM = 40.0; S.RiseM = 0.0;
	std::vector<FWaypoint> W;
	for (int I = 0; I < 8; ++I) { W.push_back({ 100.0 * I, 0.0, 0.0 }); }   // the path runs due east: "right" is south
	S.WaypointCount = 8;
	for (int I = 0; I < 8; ++I) { S.Waypoints[I] = W[I]; }
	// Cross-sections of +-30 m at 3 m steps: buildings (80 m up) everywhere except a street 12 m wide whose centre is 9 m to the right of the path; its surface is at -20 m.
	const int K = 21;
	std::vector<std::vector<double>> Surface(6, std::vector<double>(K, 80.0));
	for (int I = 0; I < 6; ++I) { for (int J = 0; J < K; ++J) { const double Off = (J - K / 2) * 3.0; if (std::fabs(Off - 9.0) <= 6.0) { Surface[I][J] = -20.0; } } }
	SnapToStreet(S, Surface, 3.0);
	for (int I = 0; I < 6; ++I)
	{
		GT_CHECK_MSG(std::fabs(S.Waypoints[I].EastM - 100.0 * I) < 1e-6, "waypoint %d moved along the path", I);
		GT_CHECK_MSG(std::fabs(S.Waypoints[I].NorthM - (-9.0)) < 2.0, "waypoint %d sits %.1f m off the street centre", I, S.Waypoints[I].NorthM);   // 9 m to the right of an eastward path is 9 m south
		GT_CHECK_MSG(std::fabs(S.Waypoints[I].AglM - 20.0) < 1.0, "height %.1f", S.Waypoints[I].AglM);          // -20 + 40
	}
	GT_CHECK(S.Waypoints[6].AglM == 0.0 && S.Waypoints[7].NorthM == 0.0);   // the unsnapped ones are left alone
	// A section with no open street at all keeps the path where it is.
	std::vector<std::vector<double>> Walls(6, std::vector<double>(K, 80.0));
	SnapToStreet(S, Walls, 3.0);
	GT_CHECK(std::isfinite(S.Waypoints[3].NorthM));
}
