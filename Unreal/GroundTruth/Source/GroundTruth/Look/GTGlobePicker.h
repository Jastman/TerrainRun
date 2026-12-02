#pragma once

// GTGlobePicker: the pure logic behind the Choose screen's location list strip, plain C++ (no Unreal), tested in GroundTruthTests.
//   - StepCursor / StripFirstRow: which row the thumbstick highlights and which rows the strip shows.
//   - FSpin: the globe view's centre gliding to a target EAST-WEST ONLY (smooth in, smooth out, capped speed): longitude takes the short way round,
//     latitude eases between the two cities, so the Earth never rolls over a pole (Jake, 2026-11-28) and the turn is one continuous move (no cut).
//   - LayoutLabels: where each pin's label goes so no label covers another pin's marker, another label or the strip.
// See Docs/GroundTruth/GLOBE_PICKER.md.

#include <algorithm>
#include <cmath>
#include <vector>

#include "Look/GTGlobeMath.h"

namespace GTGlobePicker
{
	/** Moves the highlighted row by Delta (+1 = next, -1 = previous), wrapping at both ends. -1 when the list is empty. */
	inline int StepCursor(int Count, int Cursor, int Delta)
	{
		if (Count <= 0) { return -1; }
		const int From = std::max(0, std::min(Count - 1, Cursor));
		return ((From + Delta) % Count + Count) % Count;
	}

	/** The first row the strip draws so the cursor is always inside a window of MaxRows (the window only moves when the cursor would leave it). */
	inline int StripFirstRow(int Count, int Cursor, int MaxRows, int PreviousFirst = 0)
	{
		if (Count <= MaxRows || MaxRows <= 0) { return 0; }
		int First = std::max(0, std::min(Count - MaxRows, PreviousFirst));
		if (Cursor < First) { First = Cursor; }
		if (Cursor >= First + MaxRows) { First = Cursor - MaxRows + 1; }
		return std::max(0, std::min(Count - MaxRows, First));
	}

	// ---- great circle ----------------------------------------------------------------------------------------------------------------------

	inline GTGlobe::V3 Cross(const GTGlobe::V3& A, const GTGlobe::V3& B) { return {A.Y * B.Z - A.Z * B.Y, A.Z * B.X - A.X * B.Z, A.X * B.Y - A.Y * B.X}; }
	inline double Length(const GTGlobe::V3& A) { return std::sqrt(GTGlobe::Dot(A, A)); }
	inline GTGlobe::V3 Normalized(const GTGlobe::V3& A)
	{
		const double L = Length(A);
		return L > 1e-12 ? GTGlobe::V3{A.X / L, A.Y / L, A.Z / L} : GTGlobe::V3{1.0, 0.0, 0.0};
	}

	/** Angle in radians (0..pi) between two unit vectors; robust for tiny and near-antipodal angles. */
	inline double AngleBetween(const GTGlobe::V3& A, const GTGlobe::V3& B) { return std::atan2(Length(Cross(A, B)), GTGlobe::Dot(A, B)); }

	/** A rotated toward B along the great circle by AngleRad (clamped to the whole way). Antipodal inputs head north (any way is as short). */
	inline GTGlobe::V3 RotateToward(const GTGlobe::V3& A, const GTGlobe::V3& B, double AngleRad)
	{
		const double Total = AngleBetween(A, B);
		const double Move = std::max(0.0, std::min(Total, AngleRad));
		if (Total < 1e-12 || Move <= 0.0) { return A; }
		const double Along = GTGlobe::Dot(A, B);
		GTGlobe::V3 T = {B.X - A.X * Along, B.Y - A.Y * Along, B.Z - A.Z * Along};
		if (Length(T) < 1e-9)
		{
			const double Lat = std::asin(std::max(-1.0, std::min(1.0, A.Z))) / GTGlobe::kDeg, Lon = std::atan2(A.Y, A.X) / GTGlobe::kDeg;
			T = std::abs(A.Z) > 0.999 ? GTGlobe::East(Lon) : GTGlobe::North(Lat, Lon);
		}
		T = Normalized(T);
		const double C = std::cos(Move), S = std::sin(Move);
		return Normalized({A.X * C + T.X * S, A.Y * C + T.Y * S, A.Z * C + T.Z * S});
	}

	/** Midpoint of the shortest path (used by tests and by anything that needs a point on the way). */
	inline GTGlobe::V3 Slerp(const GTGlobe::V3& A, const GTGlobe::V3& B, double T01) { return RotateToward(A, B, AngleBetween(A, B) * T01); }

	/** Longitude wrapped to (-180, 180]. */
	inline double WrapLonDeg(double LonDeg)
	{
		LonDeg = std::fmod(LonDeg, 360.0);
		if (LonDeg > 180.0) { LonDeg -= 360.0; }
		else if (LonDeg <= -180.0) { LonDeg += 360.0; }
		return LonDeg;
	}

	/** Length in radians of the east-west-only path between two points: latitude changes steadily, longitude takes the short way round
	 *  (never more than 180 degrees), and the path never goes over a pole. Simpson's rule on the true surface speed (longitude shrinks with cos(lat)). */
	inline double EastWestPathRad(double Lat0, double Lon0, double Lat1, double Lon1)
	{
		const double DLat = Lat1 - Lat0, DLon = WrapLonDeg(Lon1 - Lon0);
		constexpr int N = 8;   // even
		double Sum = 0.0;
		for (int I = 0; I <= N; ++I)
		{
			const double C = std::fabs(std::cos((Lat0 + DLat * (static_cast<double>(I) / N)) * GTGlobe::kDeg)) * DLon;
			const double G = std::sqrt(DLat * DLat + C * C);
			Sum += G * ((I == 0 || I == N) ? 1.0 : (I % 2 ? 4.0 : 2.0));
		}
		return Sum / (3.0 * N) * GTGlobe::kDeg;
	}

	/** The globe view's centre gliding to a target: a critically damped glide with a speed cap. The turn is EAST-WEST ONLY (Jake, 2026-11-28):
	 *  longitude takes the short way round and latitude eases between the two cities, so the Earth never rolls over the poles. */
	struct FSpin
	{
		GTGlobe::V3 Dir = {1.0, 0.0, 0.0};   // the centre as a unit vector (derived from Lat/Lon; read-only for callers)
		double VelocityRadPerS = 0.0;     // rate the remaining path closes (>= 0)
		double SmoothSeconds = 1.5;       // about the time to settle; larger = slower start and landing
		double MaxDegPerS = 38.0;         // "slowly": about 4 s for a 120 degree turn
		bool bSet = false;
		double CurLatDeg = 0.0, CurLonDeg = 0.0;

		void Snap(double LatDeg, double LonDeg) { CurLatDeg = LatDeg; CurLonDeg = WrapLonDeg(LonDeg); Dir = GTGlobe::Unit(CurLatDeg, CurLonDeg); VelocityRadPerS = 0.0; bSet = true; }
		double LatDeg() const { return CurLatDeg; }
		double LonDeg() const { return CurLonDeg; }
		double RemainingRad(double LatDegTarget, double LonDegTarget) const { return EastWestPathRad(CurLatDeg, CurLonDeg, LatDegTarget, LonDegTarget); }

		/** Advances by Dt toward the target; returns the path length turned this step in radians. */
		double Step(double TargetLatDeg, double TargetLonDeg, double Dt)
		{
			const double Dist = EastWestPathRad(CurLatDeg, CurLonDeg, TargetLatDeg, TargetLonDeg);
			if (Dt <= 0.0) { return 0.0; }
			if (Dist < 1e-7) { Snap(TargetLatDeg, TargetLonDeg); return Dist; }
			// Unity-style SmoothDamp on the remaining distance (target 0).
			const double Omega = 2.0 / std::max(0.05, SmoothSeconds);
			const double X = Omega * Dt;
			const double Exp = 1.0 / (1.0 + X + 0.48 * X * X + 0.235 * X * X * X);
			const double MaxChange = MaxDegPerS * GTGlobe::kDeg * SmoothSeconds;
			const double Change = std::min(Dist, MaxChange);
			const double Goal = Dist - Change;
			const double Temp = (-VelocityRadPerS + Omega * Change) * Dt;
			double Vel = (-VelocityRadPerS - Omega * Temp) * Exp;
			double Out = Goal + (Change + Temp) * Exp;
			if (Out < 0.0 || Out > Dist) { Out = std::max(0.0, std::min(Dist, Out)); Vel = 0.0; }
			VelocityRadPerS = -Vel;
			const double Moved = Dist - Out;
			if (Moved >= Dist) { Snap(TargetLatDeg, TargetLonDeg); return Moved; }
			// The same fraction F of the remaining latitude and longitude: a straight, east-west line on the map. F is sized by the true surface speed
			// where the view is now, so the turn rate on the globe stays within the cap whatever the latitude.
			const double DLon = WrapLonDeg(TargetLonDeg - CurLonDeg);   // exactly antipodal in longitude: +180 (east), the same every time
			const double DLat = TargetLatDeg - CurLatDeg;
			const double Local = std::sqrt(DLat * DLat + std::pow(std::cos(CurLatDeg * GTGlobe::kDeg) * DLon, 2.0)) * GTGlobe::kDeg;   // rad per unit F
			if (Local < 1e-12) { Snap(TargetLatDeg, TargetLonDeg); return Moved; }
			const double F = std::min(1.0, Moved / Local);
			CurLatDeg += (TargetLatDeg - CurLatDeg) * F;
			CurLonDeg = WrapLonDeg(CurLonDeg + DLon * F);
			Dir = GTGlobe::Unit(CurLatDeg, CurLonDeg);
			return Moved;
		}
	};

	// ---- label layout ----------------------------------------------------------------------------------------------------------------------

	struct FRect
	{
		float X0 = 0.0f, Y0 = 0.0f, X1 = 0.0f, Y1 = 0.0f;
		bool Overlaps(const FRect& O) const { return X0 < O.X1 && O.X0 < X1 && Y0 < O.Y1 && O.Y0 < Y1; }
	};

	struct FPinMark
	{
		float X = 0.0f, Y = 0.0f;       // design pixels
		float LabelW = 0.0f;            // the label block's width (text plus lock glyph)
		bool bVisible = false;
	};

	struct FLabelPlacement
	{
		bool bShown = false;            // false: draw the marker only (no room for the text)
		bool bLeft = false;             // the label is on the left of the marker, right-aligned to it
		float Dy = 0.0f;                // vertical offset of the label from the marker
		FRect Rect;                     // the area the label covers
	};

	struct FLayoutConfig
	{
		float ScreenW = 1920.0f, ScreenH = 1080.0f;
		float MarkerReach = 34.0f;      // half-size of the box around a marker (dot, ring and selection ring)
		float GapX = 26.0f;             // marker to label
		float LabelUp = 22.0f, LabelDown = 40.0f;   // label block extent above and below its baseline
		float StepDy = 64.0f;
		std::vector<FRect> Blocked;     // the strip, the aircraft card, readouts
	};

	/** Places a label for every visible pin. The Priority pin goes first and always gets one (even if it has to overlap something); the others
	 *  take the first of {right, left} x {0, +1, -1, +2, -2 steps down} that overlaps no marker, no label placed before it and no blocked rect. */
	inline std::vector<FLabelPlacement> LayoutLabels(const std::vector<FPinMark>& Pins, int Priority, const FLayoutConfig& Cfg)
	{
		std::vector<FLabelPlacement> Out(Pins.size());
		std::vector<int> Order;
		if (Priority >= 0 && Priority < static_cast<int>(Pins.size())) { Order.push_back(Priority); }
		for (int I = 0; I < static_cast<int>(Pins.size()); ++I) { if (I != Priority) { Order.push_back(I); } }
		auto MakeRect = [&](const FPinMark& P, bool bLeft, float Dy)
		{
			FRect R;
			R.X0 = bLeft ? P.X - Cfg.GapX - P.LabelW : P.X + Cfg.GapX;
			R.X1 = R.X0 + P.LabelW;
			R.Y0 = P.Y + Dy - Cfg.LabelUp;
			R.Y1 = P.Y + Dy + Cfg.LabelDown;
			return R;
		};
		const float Steps[] = {0.0f, 1.0f, -1.0f, 2.0f, -2.0f};
		for (const int I : Order)
		{
			const FPinMark& P = Pins[static_cast<size_t>(I)];
			if (!P.bVisible) { continue; }
			const bool bPreferLeft = P.X + Cfg.GapX + P.LabelW > Cfg.ScreenW - 40.0f;
			bool bDone = false;
			for (const float S : Steps)
			{
				for (int Side = 0; Side < 2 && !bDone; ++Side)
				{
					const bool bLeft = (Side == 0) == bPreferLeft;
					const FRect R = MakeRect(P, bLeft, S * Cfg.StepDy);
					if (R.X0 < 8.0f || R.X1 > Cfg.ScreenW - 8.0f || R.Y0 < 0.0f || R.Y1 > Cfg.ScreenH) { continue; }
					bool bClear = true;
					for (const FRect& B : Cfg.Blocked) { if (R.Overlaps(B)) { bClear = false; break; } }
					for (int J = 0; J < static_cast<int>(Pins.size()) && bClear; ++J)
					{
						const FPinMark& Q = Pins[static_cast<size_t>(J)];
						if (J == I || !Q.bVisible) { continue; }
						const FRect Mark = {Q.X - Cfg.MarkerReach, Q.Y - Cfg.MarkerReach, Q.X + Cfg.MarkerReach, Q.Y + Cfg.MarkerReach};
						if (R.Overlaps(Mark)) { bClear = false; }
						if (Out[static_cast<size_t>(J)].bShown && R.Overlaps(Out[static_cast<size_t>(J)].Rect)) { bClear = false; }
					}
					if (bClear) { Out[static_cast<size_t>(I)] = {true, bLeft, S * Cfg.StepDy, R}; bDone = true; }
				}
				if (bDone) { break; }
			}
			if (!bDone && I == Priority) { Out[static_cast<size_t>(I)] = {true, bPreferLeft, 0.0f, MakeRect(P, bPreferLeft, 0.0f)}; }
		}
		return Out;
	}
}
