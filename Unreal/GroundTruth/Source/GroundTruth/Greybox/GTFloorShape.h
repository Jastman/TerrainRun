#pragma once

// Gameplay shaping of the ILLUSTRATIVE radar floor (2026-11-13, radar mechanic pass). The baked floor stays as generated; a mission may carry
// "floor.shape" in missions.json and the loader applies it to the in-memory floor grid, so the HUD, the lock timer, the Debrief, the world cue and the
// map all read the same shaped floor. Plain C++ (no Unreal), tested in GroundTruthTests.
//   "shape": { "bias_m": -10, "min_agl_m": 14,
//              "caps": [ {"s0_m": 980, "s1_m": 1130, "agl_m": 28, "half_width_m": 70, "ramp_m": 60}, ... ] }
//  bias_m     added to the whole floor (negative lowers it: low flight matters). The floor never goes below ground + min_agl_m after the bias.
//  caps       an "exposed stretch": along the route between arc lengths s0 and s1 the floor is pulled down to ground + agl_m within half_width_m of the
//             route, blending back to the baked floor over ramp_m. Only ever lowers the floor.

#include <algorithm>
#include <cmath>
#include <vector>

#include "Flight/GTMission.h"
#include "Flight/GTQueries.h"
#include "Scoring/GTGates.h"

struct FGTFloorCap
{
	double S0M = 0.0;
	double S1M = 0.0;
	double AglM = 30.0;
	double HalfWidthM = 70.0;
	double RampM = 60.0;
};

struct FGTFloorShape
{
	double BiasM = 0.0;
	double MinAglM = 12.0;
	std::vector<FGTFloorCap> Caps;
	/** Every gate stays hideable: within GateReachM of a gate (blending out over the same distance again) the floor is kept at least GateClearanceM above
	 *  the gate centre, never above the baked floor. */
	double GateClearanceM = 4.0;
	double GateReachM = 30.0;
	bool IsActive() const { return BiasM != 0.0 || !Caps.empty(); }
};

namespace GTFloorShapeDetail
{
	inline double SmoothStep(double T)
	{
		T = std::min(1.0, std::max(0.0, T));
		return T * T * (3.0 - 2.0 * T);
	}

	/** Distance from (E, N) to the part of the polyline between arc lengths S0 and S1. */
	inline double DistanceToSubPath(const std::vector<FGTRoutePoint>& Route, const std::vector<double>& Cum, double S0, double S1, double E, double N)
	{
		double Best = 1.0e18;
		for (size_t I = 0; I + 1 < Route.size(); ++I)
		{
			const double A0 = Cum[I], A1 = Cum[I + 1];
			if (A1 < S0 || A0 > S1) { continue; }
			const double Len = A1 - A0;
			if (Len <= 1.0e-9) { continue; }
			const double T0 = std::max(0.0, (S0 - A0) / Len), T1 = std::min(1.0, (S1 - A0) / Len);
			const double Ax = Route[I].EastM + (Route[I + 1].EastM - Route[I].EastM) * T0, Ay = Route[I].NorthM + (Route[I + 1].NorthM - Route[I].NorthM) * T0;
			const double Bx = Route[I].EastM + (Route[I + 1].EastM - Route[I].EastM) * T1, By = Route[I].NorthM + (Route[I + 1].NorthM - Route[I].NorthM) * T1;
			const double Dx = Bx - Ax, Dy = By - Ay;
			const double L2 = Dx * Dx + Dy * Dy;
			double T = L2 > 1.0e-12 ? ((E - Ax) * Dx + (N - Ay) * Dy) / L2 : 0.0;
			T = std::min(1.0, std::max(0.0, T));
			const double Px = Ax + Dx * T - E, Py = Ay + Dy * T - N;
			Best = std::min(Best, std::sqrt(Px * Px + Py * Py));
		}
		return Best;
	}
}

/** Applies the shape to Floor in place. Gates (optional) are kept hideable. Ground is sampled at each floor cell (the two grids normally share a layout). Cells with no ground are left alone. */
inline void GTApplyFloorShape(FGTHeightGrid& Floor, const FGTHeightGrid& Ground, const std::vector<FGTRoutePoint>& Route, const FGTFloorShape& Shape,
	const std::vector<FGTGate>* Gates = nullptr)
{
	if (!Shape.IsActive() || !Floor.IsValid()) { return; }
	std::vector<double> Cum(Route.size(), 0.0);
	for (size_t I = 1; I < Route.size(); ++I)
	{
		Cum[I] = Cum[I - 1] + std::hypot(Route[I].EastM - Route[I - 1].EastM, Route[I].NorthM - Route[I - 1].NorthM);
	}
	for (int Row = 0; Row < Floor.Rows; ++Row)
	{
		for (int Col = 0; Col < Floor.Columns; ++Col)
		{
			const double E = Floor.OriginEastM + Col * Floor.CellSizeM;
			const double N = Floor.OriginNorthM + Row * Floor.CellSizeM;
			double G = 0.0;
			if (!Ground.Sample(E, N, G)) { continue; }
			float& F = Floor.Heights[static_cast<size_t>(Row) * static_cast<size_t>(Floor.Columns) + static_cast<size_t>(Col)];
			double V = static_cast<double>(F) + Shape.BiasM;
			V = std::max(V, G + Shape.MinAglM);
			if (Route.size() >= 2)
			{
				for (const FGTFloorCap& Cap : Shape.Caps)
				{
					const double D = GTFloorShapeDetail::DistanceToSubPath(Route, Cum, Cap.S0M, Cap.S1M, E, N);
					const double Reach = Cap.HalfWidthM + Cap.RampM;
					if (D >= Reach) { continue; }
					const double W = Cap.RampM > 1.0e-6 ? 1.0 - GTFloorShapeDetail::SmoothStep((D - Cap.HalfWidthM) / Cap.RampM) : 1.0;
					const double Target = G + Cap.AglM;
					if (Target < V) { V += (Target - V) * W; }
				}
			}
			if (Gates)
			{
				const double Baked = static_cast<double>(F);
				for (const FGTGate& Gate : *Gates)
				{
					const double D = std::hypot(E - Gate.CentreM.X, N - Gate.CentreM.Y);
					if (D >= Shape.GateReachM * 2.0) { continue; }
					const double W = D <= Shape.GateReachM ? 1.0 : 1.0 - GTFloorShapeDetail::SmoothStep((D - Shape.GateReachM) / std::max(1.0e-6, Shape.GateReachM));
					const double Lift = std::min(Baked, Gate.CentreM.Z + Shape.GateClearanceM);
					if (Lift > V) { V += (Lift - V) * W; }
				}
			}
			F = static_cast<float>(V);
		}
	}
}
