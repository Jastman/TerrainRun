#pragma once

// Coarse picture of the ILLUSTRATIVE radar floor for the HUD map (radar mechanic pass 2026-11-13). One byte per cell from the floor's height above the ground:
//   0 = clear, or not near the route (the map shades a band along the route only: the canyon walls beside it would drown the picture)
//   1 = seen above about 60 m (floor under 60 m above the ground)
//   2 = seen above about 30 m (floor under 30 m above the ground: only a low flight is hidden)
// Display tiers only (2026-11-12: were 36/50 m with a 220 m band, which left the 50 m tier a thin rim on the Waimea route); the radar
// mechanic and scoring never read them.
// Built once per mission (BuildBrief), never per frame. Plain C++, tested in GroundTruthTests.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

#include "Flight/GTQueries.h"

struct FGTCoverageRaster
{
	int Columns = 0;
	int Rows = 0;
	double MinEastM = 0.0, MinNorthM = 0.0, CellSizeM = 1.0;   // cell (Column, Row) centre = Min + (index + 0.5) * CellSize; row 0 = the southern edge
	std::vector<uint8_t> Level;                                // Columns * Rows
	bool IsValid() const { return Columns > 0 && Rows > 0 && Level.size() == static_cast<size_t>(Columns) * static_cast<size_t>(Rows); }
};

namespace GTCoverage
{
	inline constexpr double kSeenAboveFarM = 60.0;
	inline constexpr double kSeenAboveNearM = 30.0;
	inline constexpr double kBandHalfWidthM = 160.0;
}

inline FGTCoverageRaster GTBuildCoverageRaster(const IGTFloorQuery& Floor, const IGTGroundQuery& Ground, double MinE, double MaxE, double MinN, double MaxN,
	const std::vector<std::pair<double, double>>* RouteEN = nullptr, int MaxCells = 56)
{
	FGTCoverageRaster R;
	const double W = MaxE - MinE, H = MaxN - MinN;
	if (!(W > 0.0 && H > 0.0) || MaxCells < 2) { return R; }
	R.CellSizeM = std::max(W, H) / static_cast<double>(MaxCells);
	R.Columns = std::max(1, static_cast<int>(std::ceil(W / R.CellSizeM)));
	R.Rows = std::max(1, static_cast<int>(std::ceil(H / R.CellSizeM)));
	R.MinEastM = MinE;
	R.MinNorthM = MinN;
	R.Level.assign(static_cast<size_t>(R.Columns) * static_cast<size_t>(R.Rows), 0);
	for (int Row = 0; Row < R.Rows; ++Row)
	{
		for (int Col = 0; Col < R.Columns; ++Col)
		{
			const double E = MinE + (Col + 0.5) * R.CellSizeM, N = MinN + (Row + 0.5) * R.CellSizeM;
			if (RouteEN && RouteEN->size() >= 2)
			{
				double Best = 1.0e18;
				for (size_t I = 0; I + 1 < RouteEN->size(); ++I)
				{
					const double Ax = (*RouteEN)[I].first, Ay = (*RouteEN)[I].second, Dx = (*RouteEN)[I + 1].first - Ax, Dy = (*RouteEN)[I + 1].second - Ay;
					const double L2 = Dx * Dx + Dy * Dy;
					const double T = L2 > 1.0e-9 ? std::min(1.0, std::max(0.0, ((E - Ax) * Dx + (N - Ay) * Dy) / L2)) : 0.0;
					Best = std::min(Best, std::hypot(Ax + Dx * T - E, Ay + Dy * T - N));
				}
				if (Best > GTCoverage::kBandHalfWidthM) { continue; }
			}
			double F = 0.0, G = 0.0;
			if (!Floor.GetFloorHeightM(E, N, F) || !Ground.GetGroundHeightM(E, N, G)) { continue; }
			const double Agl = F - G;
			R.Level[static_cast<size_t>(Row) * static_cast<size_t>(R.Columns) + static_cast<size_t>(Col)] =
				Agl < GTCoverage::kSeenAboveNearM ? 2 : (Agl < GTCoverage::kSeenAboveFarM ? 1 : 0);
		}
	}
	return R;
}

/** Display only (minimap legibility pass 2026-11-12): Passes of a 3x3 mode filter, so single-cell speckle and stair-step corners of the band
 *  read as smooth shapes on the small HUD map. A cell takes the level held by at least 5 of its 9 neighbours (itself included); otherwise it keeps its own. */
inline void GTSmoothCoverage(FGTCoverageRaster& R, int Passes = 2)
{
	if (!R.IsValid()) { return; }
	for (int Pass = 0; Pass < Passes; ++Pass)
	{
		std::vector<uint8_t> Out = R.Level;
		for (int Row = 0; Row < R.Rows; ++Row)
		{
			for (int Col = 0; Col < R.Columns; ++Col)
			{
				int Count[3] = {0, 0, 0};
				for (int Dr = -1; Dr <= 1; ++Dr)
				{
					for (int Dc = -1; Dc <= 1; ++Dc)
					{
						const int Rr = std::min(R.Rows - 1, std::max(0, Row + Dr)), Cc = std::min(R.Columns - 1, std::max(0, Col + Dc));
						++Count[std::min<int>(2, R.Level[static_cast<size_t>(Rr) * static_cast<size_t>(R.Columns) + static_cast<size_t>(Cc)])];
					}
				}
				for (int L = 0; L < 3; ++L) { if (Count[L] >= 5) { Out[static_cast<size_t>(Row) * static_cast<size_t>(R.Columns) + static_cast<size_t>(Col)] = static_cast<uint8_t>(L); } }
			}
		}
		R.Level.swap(Out);
	}
}
