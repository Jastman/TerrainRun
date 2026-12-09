// TERRAIN RUN ARCADE (Jake, 2026-12-07): gate size by aircraft class and per-gate tier, and the point factor. Engine-free.
#include <cmath>
#include <vector>

#include "Arcade/GTArcadeGateSize.h"
#include "GTTestHarness.h"
#include "Scoring/GTGates.h"

namespace
{
	namespace GS = GTArcade::GateSize;

	std::vector<FGTGate> GSGates(int Count, double RadiusM = 18.0)
	{
		std::vector<FGTGate> Out(static_cast<size_t>(Count));
		for (int I = 0; I < Count; ++I) { Out[static_cast<size_t>(I)].RadiusM = RadiusM; Out[static_cast<size_t>(I)].CentreM = FGTVec3(0.0, 300.0 * (I + 1), 100.0); }
		return Out;
	}
}

GT_TEST(arcade_gate_size_class_follows_the_mission_list_labels)
{
	GT_CHECK(GS::ClassOf(EGTAircraftId::Lantern) == GS::EClass::Easy);
	GT_CHECK(GS::ClassOf(EGTAircraftId::Moth) == GS::EClass::Easy);
	GT_CHECK(GS::ClassOf(EGTAircraftId::Wren) == GS::EClass::Easy);
	GT_CHECK(GS::ClassOf(EGTAircraftId::Petrel) == GS::EClass::Medium);
	GT_CHECK(GS::ClassOf(EGTAircraftId::Halcyon) == GS::EClass::Hard);
	GT_CHECK(GS::ClassOf(EGTAircraftId::Nightjar) == GS::EClass::Hard);
}

GT_TEST(arcade_gate_size_easier_aircraft_get_bigger_gates)
{
	std::vector<FGTGate> E = GSGates(3), M = GSGates(3), H = GSGates(3);
	GS::Apply(E, GS::EClass::Easy);
	GS::Apply(M, GS::EClass::Medium);
	GS::Apply(H, GS::EClass::Hard);
	// Gate 1 of 3 is Standard (a mission under 4 gates has no tiers), so only the class shows.
	GT_CHECK_NEAR(E[1].RadiusM, 18.0 * 1.6, 1e-9);
	GT_CHECK_NEAR(M[1].RadiusM, 18.0 * 1.25, 1e-9);
	GT_CHECK_NEAR(H[1].RadiusM, 18.0, 1e-9);
	GT_CHECK(E[1].RadiusM > M[1].RadiusM && M[1].RadiusM > H[1].RadiusM);
}

GT_TEST(arcade_gate_size_first_and_last_gate_are_always_standard_and_the_pattern_is_fixed)
{
	for (int Count : {4, 5, 9, 12, 30})
	{
		GT_CHECK(GS::TierFor(0, Count) == GS::ETier::Standard);
		GT_CHECK(GS::TierFor(Count - 1, Count) == GS::ETier::Standard);
	}
	GT_CHECK(GS::TierFor(1, 3) == GS::ETier::Standard);   // under 4 gates: no tiers at all
	GT_CHECK(GS::TierFor(1, 10) == GS::ETier::Wide);
	GT_CHECK(GS::TierFor(2, 10) == GS::ETier::Tight);
	bool bWide = false, bTight = false, bStd = false;
	for (int I = 1; I < 11; ++I)
	{
		const GS::ETier T = GS::TierFor(I, 12);
		bWide = bWide || T == GS::ETier::Wide; bTight = bTight || T == GS::ETier::Tight; bStd = bStd || T == GS::ETier::Standard;
	}
	GT_CHECK(bWide && bTight && bStd);
}

GT_TEST(arcade_gate_size_tight_gates_pay_more_and_wide_gates_pay_less)
{
	std::vector<FGTGate> G = GSGates(10);
	GS::Apply(G, GS::EClass::Medium);
	GT_CHECK(G[1].RadiusM > G[0].RadiusM && G[1].PointScale < 1.0);   // wide: bigger, cheaper
	GT_CHECK(G[2].RadiusM < G[0].RadiusM && G[2].PointScale > 1.0);   // tight: smaller, dearer
	GT_CHECK_NEAR(G[0].PointScale, 1.0, 1e-12);
	GT_CHECK_NEAR(G[9].PointScale, 1.0, 1e-12);
}

GT_TEST(arcade_gate_size_radius_is_clamped_and_only_the_radius_changes)
{
	std::vector<FGTGate> G = GSGates(6, 100.0), S = GSGates(6, 2.0);
	GS::Apply(G, GS::EClass::Easy);
	GS::Apply(S, GS::EClass::Hard);
	for (const FGTGate& X : G) { GT_CHECK(X.RadiusM <= GS::kMaxRadiusM + 1e-9); }
	for (const FGTGate& X : S) { GT_CHECK(X.RadiusM >= GS::kMinRadiusM - 1e-9); }
	GT_CHECK_NEAR(G[3].CentreM.Y, 1200.0, 1e-9);   // the centre, the order and the forward are untouched
	GT_CHECK_NEAR(G[3].Forward.Y, 1.0, 1e-12);
}

GT_TEST(arcade_gate_size_point_scale_multiplies_the_pass_points_and_defaults_to_one)
{
	FGTGate Plain;
	Plain.CentreM = FGTVec3(0.0, 100.0, 50.0);
	Plain.RadiusM = 20.0;
	FGTGate Tight = Plain;
	Tight.PointScale = 1.75;
	const auto Pass = [](const FGTGate& G)
	{
		std::vector<FGTGate> Gates{G};
		FGTGateTracker T;
		T.Reset(Gates);
		T.Tick(Gates, FGTVec3(0.0, 90.0, 50.0), FGTVec3(0.0, 110.0, 50.0), 1.0, false);
		return T.LinePoints;
	};
	const int A = Pass(Plain), B = Pass(Tight);
	GT_CHECK(A == 750);                                  // 500 + 250 at the bullseye, x1: the booth number is unchanged
	GT_CHECK(B == static_cast<int>(std::lround(750 * 1.75)));
}
