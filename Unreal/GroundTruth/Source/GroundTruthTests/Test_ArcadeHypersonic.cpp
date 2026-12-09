// TERRAIN RUN ARCADE (Jake, 2026-12-08): the hypersonic look driver of ANTIPODE (Arcade/GTArcadeHypersonic.h).
#include <algorithm>
#include <cmath>

#include "Arcade/GTArcadeHypersonic.h"
#include "GTTestHarness.h"

namespace
{
	GTArcade::FHyperInput Flying(double Mach, double Boost = 0.0, double G = 1.0, double Agl = 5000.0)
	{
		GTArcade::FHyperInput In;
		In.Dt = 0.01;
		In.Mach = Mach;
		In.Boost = Boost;
		In.Throttle = Boost > 0.0 ? 1.0 : 0.5;
		In.GLoad = G;
		In.AglM = Agl;
		In.bActive = true;
		return In;
	}
	void Run(GTArcade::FHyperDriver& D, double Mach, double Seconds, double Boost = 0.0, double G = 1.0, double Agl = 5000.0)
	{
		for (int K = 0; K < static_cast<int>(Seconds * 100.0); ++K) { D.Update(Flying(Mach, Boost, G, Agl)); }
	}
}

GT_TEST(arcade_hypersonic_the_heat_glow_climbs_from_cherry_red_to_orange_white)
{
	using namespace GTArcade;
	double Prev = -1.0;
	for (double M = 0.0; M <= 10.5; M += 0.25)
	{
		const double L = HeatLevelAtMach(M);
		GT_CHECK(L >= Prev && L >= 0.0 && L <= 1.0);
		Prev = L;
	}
	GT_CHECK_NEAR(HeatGlowAtLevel(HeatLevelAtMach(1.5)).Gain, 0.0, 1.0e-9);
	const FHyperHeat Cherry = HeatGlowAtLevel(HeatLevelAtMach(3.6));
	const FHyperHeat White = HeatGlowAtLevel(HeatLevelAtMach(10.0));
	GT_CHECK(Cherry.R > 0.8 && Cherry.G < 0.1 && Cherry.B < 0.02);          // dull cherry red
	GT_CHECK(White.R >= 1.0 && White.G > 0.75 && White.B > 0.4);            // orange-white
	GT_CHECK(White.Gain > 5.0 * Cherry.Gain);
}

GT_TEST(arcade_hypersonic_the_heat_lags_the_mach_and_the_plasma_starts_near_mach_seven)
{
	using namespace GTArcade;
	FHyperDriver D;
	Run(D, 0.5, 1.0);
	Run(D, 8.0, 0.2);
	GT_CHECK(D.Get().HeatLevel < 0.2);                                       // 0.2 s after a jump to Mach 8 the skin is still cool
	Run(D, 8.0, 15.0);
	GT_CHECK(D.Get().HeatLevel > 0.7);
	GT_CHECK(D.Get().Plasma > 0.8);
	FHyperDriver E;
	Run(E, 5.0, 10.0);
	GT_CHECK(E.Get().Plasma < 0.02);
	FHyperDriver F;
	Run(F, 7.0, 10.0);
	GT_CHECK(F.Get().Plasma > 0.1 && F.Get().Plasma < 0.8);
}

GT_TEST(arcade_hypersonic_the_boom_fires_once_per_crossing_of_mach_one_and_the_mode_switch_once_at_three_and_a_half)
{
	using namespace GTArcade;
	FHyperDriver D;
	Run(D, 0.8, 1.0);
	for (double M = 0.8; M < 4.0; M += 0.01) { D.Update(Flying(M, 1.0)); }
	GT_CHECK(D.Get().BoomCount == 1);
	GT_CHECK(D.Get().ModeSwitchCount == 1);
	GT_CHECK(D.Get().EngineMode > 0.5);
	Run(D, 4.0, 2.0);
	GT_CHECK(D.Get().BoomCount == 1 && D.Get().ModeSwitchCount == 1);
	// hovering at Mach 1.0 does not boom again; dropping well below and crossing again does
	for (int K = 0; K < 100; ++K) { D.Update(Flying(1.0 + 0.001 * std::sin(K * 0.3) + 3.0)); }
	GT_CHECK(D.Get().BoomCount == 1);
	for (double M = 4.0; M > 0.5; M -= 0.02) { D.Update(Flying(M)); }
	GT_CHECK(D.Get().ModeSwitchCount == 2);                                  // and back to turbine
	for (double M = 0.5; M < 2.0; M += 0.01) { D.Update(Flying(M)); }
	GT_CHECK(D.Get().BoomCount == 2);
	// starting a mission already supersonic raises no boom, and a mode flapping around 3.5 is held by the hysteresis
	FHyperDriver S;
	Run(S, 3.4, 0.5);
	const uint32_t Base = S.Get().ModeSwitchCount;
	for (int K = 0; K < 400; ++K) { S.Update(Flying(3.35 + 0.12 * std::sin(K * 0.2))); }
	GT_CHECK(S.Get().ModeSwitchCount == Base);
	FHyperDriver T;
	Run(T, 2.0, 1.0);
	GT_CHECK(T.Get().BoomCount == 0);
}

GT_TEST(arcade_hypersonic_the_camera_surges_and_buffets_while_the_mach_climbs_and_settles_dead_steady_at_the_top)
{
	using namespace GTArcade;
	FHyperDriver D;
	Run(D, 5.0, 3.0);
	double Mach = 5.0, PeakSurge = 0.0, PeakBuffet = 0.0;
	for (int K = 0; K < 2000; ++K)   // 20 s at +0.25 Mach/s
	{
		Mach += 0.0025;
		D.Update(Flying(Mach, 1.0));
		PeakSurge = std::max(PeakSurge, D.Get().SurgeM);
		PeakBuffet = std::max(PeakBuffet, D.Get().Buffet);
	}
	GT_CHECK(PeakSurge > 3.0 && PeakSurge < 8.0);
	GT_CHECK(PeakBuffet > 0.5);
	Run(D, Mach, 8.0, 1.0);
	GT_CHECK(D.Get().SurgeM < 0.1 && D.Get().Buffet < 0.05);
	GT_CHECK(std::fabs(D.Get().ShakeRightM) < 0.005 && std::fabs(D.Get().ShakeUpM) < 0.005);
	// the shake stays small in metres whatever happens
	GT_CHECK(PeakSurge <= 7.2);
}

GT_TEST(arcade_hypersonic_the_haze_is_wide_when_slow_and_tight_at_speed_and_the_vapour_follows_g_and_altitude)
{
	using namespace GTArcade;
	FHyperDriver Slow, Fast;
	Run(Slow, 0.4, 3.0);
	Run(Fast, 6.0, 8.0);
	GT_CHECK(Slow.Get().Haze > Fast.Get().Haze * 1.8);
	GT_CHECK(Slow.Get().HazeLengthM > 2.0 * Fast.Get().HazeLengthM);
	FHyperDriver Hard, Easy, High;
	Run(Hard, 0.9, 3.0, 0.0, 6.0, 400.0);
	Run(Easy, 0.9, 3.0, 0.0, 1.2, 400.0);
	Run(High, 0.9, 3.0, 0.0, 6.0, 9000.0);
	GT_CHECK(Hard.Get().Vortex > 0.8 && Hard.Get().VaporSheet > 0.6);
	GT_CHECK(Easy.Get().Vortex < 0.01 && Easy.Get().VaporSheet < 0.01);
	GT_CHECK(High.Get().Vortex < 0.05);
}

GT_TEST(arcade_hypersonic_dust_needs_supersonic_speed_below_about_100_metres_and_everything_eases_out_when_inactive)
{
	using namespace GTArcade;
	FHyperDriver Low, Slow, High;
	Run(Low, 2.0, 3.0, 0.0, 1.0, 30.0);
	Run(Slow, 0.8, 3.0, 0.0, 1.0, 30.0);
	Run(High, 2.0, 3.0, 0.0, 1.0, 400.0);
	GT_CHECK(Low.Get().Dust > 0.9 && Slow.Get().Dust < 0.01 && High.Get().Dust < 0.01);
	FHyperInput Off;
	Off.Dt = 0.05;
	Off.bActive = false;
	for (int K = 0; K < 60; ++K) { Low.Update(Off); }
	GT_CHECK(!Low.Get().bActive && Low.Get().Dust < 0.001 && Low.Get().Plasma < 0.001 && Low.Get().SurgeM < 0.001);
}

GT_TEST(arcade_hypersonic_audio_layers_whistle_at_mach_one_duck_the_highs_on_the_boost_and_rumble_at_the_top)
{
	using namespace GTArcade;
	FHyperDriver W, Top, Duck;
	Run(W, 1.1, 3.0);
	Run(Top, 9.0, 8.0, 1.0);
	GT_CHECK(W.Get().Whistle > 0.9 && Top.Get().Whistle < 0.01);
	GT_CHECK(Top.Get().SubBass > 0.9 && W.Get().SubBass < 0.01);
	Run(Duck, 4.0, 3.0);
	const double Before = Duck.Get().HighDuck;
	Run(Duck, 4.0, 0.1, 1.0);
	GT_CHECK(Duck.Get().HighDuck > 0.6 && Duck.Get().HighDuck > Before + 0.4);
	Run(Duck, 4.0, 0.5, 0.0);
	Run(Duck, 4.0, 8.0, 0.0);
	GT_CHECK(Duck.Get().HighDuck < 0.1);
	GT_CHECK(Top.Get().Creak > 0.2);
}

GT_TEST(arcade_hypersonic_the_surfaces_lose_authority_flutter_and_the_rudders_split_as_the_mach_climbs)
{
	using namespace GTArcade;
	GT_CHECK(HyperSurfaceAuthority(0.8) == 1.0 && HyperSurfaceAuthority(1.9) == 1.0);
	GT_CHECK(HyperSurfaceAuthority(10.1) < 0.56 && HyperSurfaceAuthority(10.1) > 0.5);
	GT_CHECK(HyperSurfaceAuthority(5.0) < HyperSurfaceAuthority(3.0));
	GT_CHECK(HyperRudderToeOutDeg(3.0) == 0.0 && HyperRudderToeOutDeg(10.1) > 8.9 && HyperRudderToeOutDeg(6.0) > 0.0 && HyperRudderToeOutDeg(6.0) < HyperRudderToeOutDeg(9.0));
	// flutter: a buzz at the transonic crossing, quiet in between, big at the top
	GT_CHECK(HyperFlutterTargetDeg(1.0, 0.0) > 0.6 && HyperFlutterTargetDeg(2.5, 0.0) < 0.01 && HyperFlutterTargetDeg(10.0, 0.0) > 1.4);
	GT_CHECK(HyperFlutterTargetDeg(3.0, 1.0) > 0.45);
	// the waveform is bounded, and no two surfaces move together
	double Max = 0.0, Diff = 0.0;
	for (int K = 0; K < 2000; ++K)
	{
		const double T = K * 0.004;
		for (int I = 0; I < 6; ++I) { Max = std::max(Max, std::fabs(HyperFlutterWave(T, I))); }
		Diff = std::max(Diff, std::fabs(HyperFlutterWave(T, 4) - HyperFlutterWave(T, 5)));
	}
	GT_CHECK(Max <= 1.0 && Max > 0.7 && Diff > 0.5);
	// the driver: at Mach 9 the authority is low, the flutter is up and the rudders are toed out; at Mach 1.5 nothing; inactive eases back to the neutral values
	FHyperDriver Top, Low;
	Run(Top, 9.0, 8.0, 1.0);
	Run(Low, 1.5, 8.0);
	GT_CHECK(Top.Get().SurfaceAuthority < 0.65 && Top.Get().FlutterDeg > 1.0 && Top.Get().RudderToeOutDeg > 6.0);
	GT_CHECK(Low.Get().SurfaceAuthority > 0.99 && Low.Get().FlutterDeg < 0.05 && Low.Get().RudderToeOutDeg < 0.01);
	FHyperInput Off;
	Off.Dt = 0.05;
	for (int K = 0; K < 80; ++K) { Top.Update(Off); }
	GT_CHECK(Top.Get().SurfaceAuthority > 0.99 && Top.Get().FlutterDeg < 0.01 && Top.Get().RudderToeOutDeg < 0.01);
	GT_CHECK(FHyperDriver().Get().SurfaceAuthority == 1.0);
}
