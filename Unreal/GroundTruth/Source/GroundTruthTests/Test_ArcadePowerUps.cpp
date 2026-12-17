// TERRAIN RUN ARCADE (Jake, 2026-12-07): power-ups. Layout, collection, the three effects, and the run integration. Engine-free.
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "Arcade/GTArcadePowerUps.h"
#include "GTTestHarness.h"
#include "GTTestSupport.h"
#include "Scoring/GTGates.h"

namespace
{
	namespace PU = GTArcade::PowerUps;

	FGTHeightGrid PickupSurface()
	{
		FGTHeightGrid Surface;
		Surface.OriginEastM = -100.0;
		Surface.CellSizeM = 5.0;
		Surface.Columns = 41;
		Surface.Rows = 501;
		Surface.Heights.resize(static_cast<size_t>(Surface.Columns * Surface.Rows), 0.0f);
		return Surface;
	}

	std::vector<FGTGate> PUGates(int Count)
	{
		std::vector<FGTGate> Out(static_cast<size_t>(Count));
		for (int I = 0; I < Count; ++I) { Out[static_cast<size_t>(I)].RadiusM = 20.0; Out[static_cast<size_t>(I)].CentreM = FGTVec3(0.0, 300.0 * (I + 1), 100.0); }
		return Out;
	}

	PU::FPickup PUAt(PU::EKind K, double Y)
	{
		PU::FPickup P;
		P.Kind = K;
		P.CentreM = FGTVec3(0.0, Y, 100.0);
		return P;
	}
}

GT_TEST(arcade_powerups_layout_puts_one_in_every_second_gap_off_the_line)
{
	const FGTHeightGrid Surface = PickupSurface();
	GT_CHECK(PU::Layout(PUGates(0), Surface).empty());
	GT_CHECK(PU::Layout(PUGates(2), Surface).empty());
	const std::vector<PU::FPickup> L = PU::Layout(PUGates(8), Surface);
	GT_CHECK(L.size() == 3);                                              // gaps 1-2, 3-4, 5-6
	GT_CHECK_NEAR(L[0].CentreM.Y, 750.0, 1e-9);                           // midway between gates 1 and 2 (y 600 and 900)
	GT_CHECK_NEAR(std::fabs(L[0].CentreM.X), PU::kOffsetM, 1e-9);         // beside the line, not on it
	GT_CHECK(L[0].CentreM.X * L[1].CentreM.X < 0.0);                      // alternating sides
	GT_CHECK(L[0].Kind == PU::EKind::Boost && L[1].Kind == PU::EKind::Double && L[2].Kind == PU::EKind::Cash);
	GT_CHECK_NEAR(L[0].CentreM.Z, 100.0, 1e-9);
	const std::vector<PU::FPickup> Again = PU::Layout(PUGates(8), Surface);
	GT_CHECK(Again.size() == L.size() && Again[1].CentreM.X == L[1].CentreM.X);   // deterministic
}

GT_TEST(arcade_powerups_collection_uses_the_sphere_in_all_three_dimensions)
{
	const std::vector<PU::FPickup> P{PUAt(PU::EKind::Cash, 500.0)};
	PU::FTracker T;
	T.Reset(P);
	const double R = PU::kPickupRadiusM;
	T.Tick(P, FGTVec3(0, 400, 100 + R + 0.01), FGTVec3(0, 600, 100 + R + 0.01), 0.01, 1.0);
	T.Tick(P, FGTVec3(0, 400, 100 - R - 0.01), FGTVec3(0, 600, 100 - R - 0.01), 0.01, 2.0);
	T.Tick(P, FGTVec3(0.8 * R, 400, 100 + 0.8 * R), FGTVec3(0.8 * R, 600, 100 + 0.8 * R), 0.01, 3.0);
	GT_CHECK(T.Collected == 0);
	T.Tick(P, FGTVec3(0, 400, 100 + R), FGTVec3(0, 600, 100 + R), 0.01, 4.0);
	GT_CHECK(T.Collected == 1);
}

GT_TEST(arcade_powerups_clear_the_whole_footprint_and_reject_unknown_surface)
{
	FGTHeightGrid Surface = PickupSurface();
	FGTVec3 Centre(0, 750, 100);
	const size_t Roof = 151 * static_cast<size_t>(Surface.Columns) + 21;   // (5,755), not at the centre or on an axis
	Surface.Heights[Roof] = 100.0f;
	GT_CHECK(PU::TryPlace(Centre, Surface));
	GT_CHECK_NEAR(Centre.Z - PU::kPickupRadiusM, 100.0 + PU::kSurfaceMarginM, 1e-9);

	FGTVec3 OffRaster(-95, 750, 100);
	GT_CHECK(!PU::TryPlace(OffRaster, Surface));
	Surface.Heights[Roof] = std::numeric_limits<float>::quiet_NaN();
	GT_CHECK(!PU::TryPlace(Centre, Surface));
}

GT_TEST(arcade_powerups_try_the_route_before_dropping_an_unreachable_pickup)
{
	FGTHeightGrid Surface = PickupSurface();
	const auto Gates = PUGates(5);
	const size_t Row = 150 * static_cast<size_t>(Surface.Columns);
	Surface.Heights[Row + 24] = 180.0f;   // tall building at the preferred spot
	const auto Shifted = PU::Layout(Gates, Surface);
	GT_CHECK(Shifted.size() == 2);
	GT_CHECK_NEAR(Shifted[0].CentreM.X, 0.0, 1e-9);
	GT_CHECK_NEAR(Shifted[0].CentreM.Z, 100.0, 1e-9);
	Surface.Heights[Row + 20] = 180.0f;   // the route midpoint is blocked too
	const auto Dropped = PU::Layout(Gates, Surface);
	GT_CHECK(Dropped.size() == 1 && Dropped[0].Kind == PU::EKind::Double);
}

GT_TEST(arcade_powerups_a_pickup_counts_once_and_a_fast_segment_cannot_skip_it)
{
	const std::vector<PU::FPickup> P{PUAt(PU::EKind::Cash, 500.0)};
	PU::FTracker T;
	T.Reset(P);
	T.Tick(P, FGTVec3(0, 0, 100), FGTVec3(0, 100, 100), 0.01, 1.0);
	GT_CHECK(T.Collected == 0);
	T.Tick(P, FGTVec3(0, 400, 100), FGTVec3(0, 700, 100), 0.01, 2.0);    // a 300 m step straight through it
	GT_CHECK(T.Collected == 1 && T.IsTaken(0));
	T.Tick(P, FGTVec3(0, 400, 100), FGTVec3(0, 700, 100), 0.01, 3.0);    // again: no farming
	GT_CHECK(T.Collected == 1);
	GT_CHECK(T.TakeCashPoints() == PU::kCashPoints);
	GT_CHECK(T.TakeCashPoints() == 0);
	T.Reset(P);
	T.Tick(P, FGTVec3(40, 400, 100), FGTVec3(40, 700, 100), 0.01, 1.0);  // missed by more than the pickup radius: nothing
	GT_CHECK(T.Collected == 0);
}

GT_TEST(arcade_powerups_double_runs_12_s_restarts_and_does_not_stack)
{
	const std::vector<PU::FPickup> P{PUAt(PU::EKind::Double, 100.0), PUAt(PU::EKind::Double, 200.0)};
	PU::FTracker T;
	T.Reset(P);
	GT_CHECK_NEAR(T.Multiplier(), 1.0, 1e-12);
	T.Tick(P, FGTVec3(0, 90, 100), FGTVec3(0, 110, 100), 0.1, 1.0);
	GT_CHECK(T.IsDoubleActive());
	GT_CHECK_NEAR(T.Multiplier(), 2.0, 1e-12);
	GT_CHECK_NEAR(T.GetDoubleLeftSeconds(), PU::kDoubleSeconds, 1e-9);
	for (int I = 0; I < 50; ++I) { T.Tick(P, FGTVec3(0, 0, 0), FGTVec3(0, 0, 0), 0.1, 1.0 + I * 0.1); }   // 5 s later
	GT_CHECK_NEAR(T.GetDoubleLeftSeconds(), PU::kDoubleSeconds - 5.0, 1e-9);
	T.Tick(P, FGTVec3(0, 190, 100), FGTVec3(0, 210, 100), 0.0, 6.0);
	GT_CHECK_NEAR(T.GetDoubleLeftSeconds(), PU::kDoubleSeconds, 1e-9);   // restarted to 12, not 19
	for (int I = 0; I < 130; ++I) { T.Tick(P, FGTVec3(0, 0, 0), FGTVec3(0, 0, 0), 0.1, 7.0 + I * 0.1); }
	GT_CHECK(!T.IsDoubleActive());
	GT_CHECK_NEAR(T.Multiplier(), 1.0, 1e-12);
}

GT_TEST(arcade_powerups_boost_asks_for_a_refill_once_and_reports_the_last_pickup)
{
	const std::vector<PU::FPickup> P{PUAt(PU::EKind::Boost, 100.0)};
	PU::FTracker T;
	T.Reset(P);
	PU::FEvent E;
	GT_CHECK(!T.GetLastEvent(E));
	T.Tick(P, FGTVec3(0, 90, 100), FGTVec3(0, 110, 100), 0.1, 4.5);
	GT_CHECK(T.TakeBoostRefill());
	GT_CHECK(!T.TakeBoostRefill());
	GT_CHECK(T.GetLastEvent(E) && E.Kind == PU::EKind::Boost && E.Index == 0 && std::fabs(E.TimeSeconds - 4.5) < 1e-12);
}

GT_TEST(arcade_powerups_in_a_run_double_doubles_gate_points_and_cash_adds)
{
	GTTest::FFlatGround Ground{0.0};
	const auto Fly = [&](const std::vector<PU::FPickup>& Pickups, FGTFlightRun& Run)
	{
		FGTMissionSpec M = GTTest::OpenAirMission(EGTAircraftId::Petrel, 100.0);
		FGTGate G;
		G.RadiusM = 60.0;
		G.CentreM = FGTVec3(0.0, 220.0, 100.0);
		M.Gates.push_back(G);
		M.PowerUps = Pickups;
		Run.Start(M, &Ground, nullptr, 1);
		FGTPilotInput In;
		In.bAbsoluteThrottle = true;
		for (int I = 0; I < 120 * 8; ++I) { Run.StepTick(In); }
	};
	FGTFlightRun Plain, Doubled, Cashed;
	Fly({}, Plain);
	Fly({PUAt(PU::EKind::Double, 90.0)}, Doubled);
	Fly({PUAt(PU::EKind::Cash, 90.0)}, Cashed);
	GT_CHECK(Plain.GetGateTracker().Passed == 1 && Doubled.GetGateTracker().Passed == 1);
	GT_CHECK(Plain.GetGateTracker().LinePoints > 0);
	GT_CHECK(Doubled.GetPowerUps().Collected == 1 && Cashed.GetPowerUps().Collected == 1);
	GT_CHECK(Doubled.GetGateTracker().LinePoints == 2 * Plain.GetGateTracker().LinePoints);
	GT_CHECK(Cashed.GetGateTracker().LinePoints == Plain.GetGateTracker().LinePoints + PU::kCashPoints);
}

GT_TEST(arcade_powerups_boost_pickup_refills_the_bar_in_a_run)
{
	GTTest::FFlatGround Ground{0.0};
	FGTMissionSpec M = GTTest::OpenAirMission(EGTAircraftId::Petrel, 100.0);
	M.PowerUps = {PUAt(PU::EKind::Boost, 900.0)};
	FGTFlightRun Run;
	Run.Start(M, &Ground, nullptr, 1);
	FGTPilotInput In;
	In.bAbsoluteThrottle = true;
	In.Forward = 1.0;
	double Min = 1.0;
	for (int I = 0; I < 120 * 30 && Run.GetPowerUps().Collected == 0; ++I)
	{
		Run.StepTick(In);
		Min = std::min(Min, Run.GetBoost().Energy);
	}
	GT_CHECK(Run.GetPowerUps().Collected == 1);
	GT_CHECK(Min < 0.95);                                    // the bar had been drained by the boost
	GT_CHECK(Run.GetBoost().Energy > Min + 0.02);            // and the pickup put it back
}

GT_TEST(arcade_powerups_no_pickups_changes_nothing)
{
	GTTest::FFlatGround Ground{0.0};
	FGTMissionSpec M = GTTest::OpenAirMission(EGTAircraftId::Petrel, 100.0);
	FGTFlightRun Run;
	Run.Start(M, &Ground, nullptr, 1);
	for (int I = 0; I < 600; ++I) { Run.StepTick(FGTPilotInput()); }
	GT_CHECK(Run.GetPowerUps().GetTotal() == 0 && Run.GetPowerUps().Collected == 0);
	GT_CHECK_NEAR(Run.GetPowerUps().Multiplier(), 1.0, 1e-12);
}

GT_TEST(arcade_powerups_wide_widens_every_gate_for_10_s_and_then_stops)
{
	const std::vector<PU::FPickup> P{PUAt(PU::EKind::Wide, 100.0)};
	PU::FTracker T;
	T.Reset(P);
	GT_CHECK_NEAR(T.WideScale(), 1.0, 1e-12);
	T.Tick(P, FGTVec3(0, 90, 100), FGTVec3(0, 110, 100), 0.1, 1.0);
	GT_CHECK(T.IsWideActive());
	GT_CHECK_NEAR(T.WideScale(), PU::kWideScale, 1e-12);
	for (int I = 0; I < 101; ++I) { T.Tick(P, FGTVec3(0, 0, 0), FGTVec3(0, 0, 0), 0.1, 2.0 + I * 0.1); }
	GT_CHECK(!T.IsWideActive());
	GT_CHECK_NEAR(T.WideScale(), 1.0, 1e-12);
	// A pass 25 m off a 20 m gate misses at scale 1 and passes at 1.5 (30 m), with precision measured on the wider radius.
	FGTGate G;
	G.CentreM = FGTVec3(0.0, 100.0, 50.0);
	G.RadiusM = 20.0;
	const std::vector<FGTGate> Gates{G};
	FGTGateTracker Narrow, Wide;
	Narrow.Reset(Gates);
	Wide.Reset(Gates);
	Wide.RadiusScale = PU::kWideScale;
	Narrow.Tick(Gates, FGTVec3(25.0, 90.0, 50.0), FGTVec3(25.0, 110.0, 50.0), 1.0, false);
	Wide.Tick(Gates, FGTVec3(25.0, 90.0, 50.0), FGTVec3(25.0, 110.0, 50.0), 1.0, false);
	GT_CHECK(Narrow.Passed == 0);
	GT_CHECK(Wide.Passed == 1 && Wide.LinePoints >= 500);
}

GT_TEST(arcade_powerups_every_kind_has_a_name_and_a_one_line_benefit)
{
	for (int K = 0; K < 4; ++K)
	{
		const PU::EKind Kind = static_cast<PU::EKind>(K);
		GT_CHECK(std::string(PU::Name(Kind)).size() >= 4);
		GT_CHECK(std::string(PU::Benefit(Kind)).size() >= 8);
		GT_CHECK(std::string(PU::Benefit(Kind)).find('\n') == std::string::npos);
	}
	GT_CHECK(std::string(PU::Name(PU::EKind::Wide)) != std::string(PU::Name(PU::EKind::Double)));
}
