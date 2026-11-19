// WS5 (gt-flow): what a 2.5 m terrain raster (Zion Narrows, quantized-mesh level 16) can and cannot say about a slot's width.
// An ideal slot with vertical walls (floor inside, plateau outside) is point-sampled onto a 2.5 m grid at every phase and at three angles to the
// grid, sampled back bilinearly, and the apparent wall positions at a flight height are compared with the true ones. A synthetic study of the
// sampling geometry alone: real walls have a batter and ledges, and the real raster is a triangulated mesh, so these are bounds, not measurements of Zion.
#include <algorithm>
#include <cmath>
#include <vector>

#include "GTTestHarness.h"

namespace
{
	constexpr double CellM = 2.5;
	constexpr double WallHeightM = 100.0;

	struct FSlot
	{
		double WidthM, Angle, PhaseX, PhaseY;
		double AxisX = 0.0, AxisY = 0.0;
		/** Signed distance across the slot (positive to the slot's left) of a point, relative to the slot axis through (0,0). */
		double Across(double X, double Y) const { return -std::sin(Angle) * (X - AxisX) + std::cos(Angle) * (Y - AxisY); }
		/** The ideal terrain: the floor inside the slot, the plateau outside. */
		double Ideal(double X, double Y) const { return std::fabs(Across(X, Y)) < 0.5 * WidthM ? 0.0 : WallHeightM; }
		/** The raster node value (point-sampled on a grid shifted by the phase). */
		double Node(long I, long J) const { return Ideal(static_cast<double>(I) * CellM + PhaseX, static_cast<double>(J) * CellM + PhaseY); }
		double Bilinear(double X, double Y) const
		{
			const double Gx = (X - PhaseX) / CellM, Gy = (Y - PhaseY) / CellM;
			const long I = static_cast<long>(std::floor(Gx)), J = static_cast<long>(std::floor(Gy));
			const double Fx = Gx - static_cast<double>(I), Fy = Gy - static_cast<double>(J);
			return (1 - Fx) * (1 - Fy) * Node(I, J) + Fx * (1 - Fy) * Node(I + 1, J) + (1 - Fx) * Fy * Node(I, J + 1) + Fx * Fy * Node(I + 1, J + 1);
		}
	};

	/** Apparent slot width on the perpendicular through (0,0): the distance between the first crossings of the flight height either side of the axis. -1 when the slot is closed. */
	double ApparentWidth(const FSlot& S, double HeightM)
	{
		const double Step = 0.02;
		const double Dx = -std::sin(S.Angle), Dy = std::cos(S.Angle);
		if (S.Bilinear(0.0, 0.0) >= HeightM) { return -1.0; }
		double Edge[2] = {0.0, 0.0};
		for (int Side = 0; Side < 2; ++Side)
		{
			const double Sign = Side == 0 ? 1.0 : -1.0;
			double T = 0.0;
			for (; T < 40.0; T += Step) { if (S.Bilinear(Sign * T * Dx, Sign * T * Dy) >= HeightM) { break; } }
			Edge[Side] = T;
		}
		return Edge[0] + Edge[1];
	}
}

GT_TEST(corridor_raster_2p5m_width_error_bounds_for_a_slot_with_vertical_walls)
{
	const double Widths[] = {6.0, 10.0, 20.0, 30.0};
	const double Angles[] = {0.0, 0.3926990817, 0.7853981634};      // 0, 22.5 and 45 degrees to the grid
	const double Heights[] = {5.0, 50.0, 95.0};                     // flight height as a share of the wall: low, middle, near the rim
	GT_INFO("2.5 m raster, ideal vertical-wall slot, apparent width minus true width (m), over 10 x 10 phases and 3 angles; the apparent width is where the raster, sampled bilinearly, reaches the flight height:");
	GT_INFO("  true width | at 5 pct of wall height: min / mean / max | at 50 pct | at 95 pct | closed cases");
	double WorstMid = 0.0, WorstAny = 0.0;
	bool bSixClosed = false, bTenClosed = false;
	for (double W : Widths)
	{
		double Min[3] = {1e9, 1e9, 1e9}, Max[3] = {-1e9, -1e9, -1e9}, Sum[3] = {};
		int Count[3] = {};
		int Closed = 0;
		for (double A : Angles)
		{
			for (int Px = 0; Px < 10; ++Px)
			{
				for (int Py = 0; Py < 10; ++Py)
				{
					FSlot S{W, A, CellM * Px / 10.0, CellM * Py / 10.0};
					for (int H = 0; H < 3; ++H)
					{
						const double Apparent = ApparentWidth(S, Heights[H]);
						if (Apparent < 0.0) { ++Closed; continue; }
						const double Error = Apparent - W;
						Min[H] = std::min(Min[H], Error); Max[H] = std::max(Max[H], Error); Sum[H] += Error; ++Count[H];
						WorstAny = std::max(WorstAny, std::fabs(Error));
						if (H == 1) { WorstMid = std::max(WorstMid, std::fabs(Error)); }
					}
				}
			}
		}
		GT_INFO("  %5.0f m     | %+5.2f / %+5.2f / %+5.2f | %+5.2f / %+5.2f / %+5.2f | %+5.2f / %+5.2f / %+5.2f | %d of %d",
			W, Min[0], Count[0] ? Sum[0] / Count[0] : 0.0, Max[0], Min[1], Count[1] ? Sum[1] / Count[1] : 0.0, Max[1], Min[2], Count[2] ? Sum[2] / Count[2] : 0.0, Max[2], Closed, 3 * 300);
		if (W == 6.0) { bSixClosed = Closed > 0; }
		if (W == 10.0) { bTenClosed = Closed > 0; }
		if (W >= 10.0)
		{
			GT_CHECK_MSG(Closed == 0, "a %.0f m slot closed in the raster", W);
		}
	}
	GT_INFO("worst absolute width error at mid wall height %.2f m (%.2f cells), at any height %.2f m (%.2f cells)", WorstMid, WorstMid / CellM, WorstAny, WorstAny / CellM);
	// What can be claimed: at the middle of the wall the width is good to about one cell (the two walls' errors add, each at most half a cell); near the floor or the rim it can be
	// out by up to two cells. A slot of 10 m or more never closes; anything under about 10 m is not carried reliably.
	GT_CHECK(WorstMid <= 1.0 * CellM + 0.2);
	GT_CHECK(WorstAny <= 2.0 * CellM + 0.2);
	GT_INFO("6 m slot closed at some phase: %s; 10 m slot closed at some phase: %s", bSixClosed ? "yes" : "no", bTenClosed ? "yes" : "no");
	GT_CHECK(!bTenClosed);
}
