#pragma once

// Shared synthetic terrain and run helpers for the plain-C++ tests. Everything here is synthetic and illustrative: the
// "valley" and its "radar floor" are made-up analytic shapes, not real terrain and not a radar model.

#include <array>
#include <cstdint>
#include <vector>

#include "Flight/GTFlightRun.h"
#include "Flight/GTRoutePilot.h"
#include "Scoring/GTRandom.h"

namespace GTTest
{
	/** Ground at a constant height. */
	struct FFlatGround final : IGTGroundQuery
	{
		double HeightM = 0.0;
		explicit FFlatGround(double InHeight = 0.0) : HeightM(InHeight) {}
		bool GetGroundHeightM(double, double, double& Out) const override { Out = HeightM; return true; }
	};

	/** Constant floor. */
	struct FFlatFloor final : IGTFloorQuery
	{
		double HeightM = 0.0;
		explicit FFlatFloor(double InHeight = 0.0) : HeightM(InHeight) {}
		bool GetFloorHeightM(double, double, double& Out) const override { Out = HeightM; return true; }
	};

	/** Analytic ground for rolling-terrain tests. */
	struct FRollingGround final : IGTGroundQuery
	{
		double BaseM = 200.0, AmpM = 20.0, WavelengthM = 1257.0;
		bool GetGroundHeightM(double E, double N, double& Out) const override
		{
			Out = BaseM + AmpM * std::sin(2.0 * GT::Pi * N / WavelengthM) + 0.5 * AmpM * std::sin(2.0 * GT::Pi * E / (0.8 * WavelengthM) + 1.0);
			return true;
		}
	};

	/** A mission in open air: no goal, no run limit, no assist unless asked. Start altitude is above the flat ground. */
	inline FGTMissionSpec OpenAirMission(EGTAircraftId Id, double StartAglM, bool bAssist = false)
	{
		FGTMissionSpec M;
		M.MissionId = "open_air";
		M.Aircraft = Id;
		M.StartAglM = StartAglM;
		M.GoalRadiusM = 0.0;
		M.RunLimitSeconds = 0.0;
		M.bTerrainAssist = bAssist;
		if (bAssist && Id == EGTAircraftId::Petrel) { M.AssistMode = EGTAssistMode::Guard; }   // since 2026-11-10 PETREL's own default is no assist; these tests are about the guard
		if (bAssist && Id == EGTAircraftId::Lantern) { M.AssistMode = EGTAssistMode::Hug; }    // since 2026-11-28 LANTERN's own default is Off too; these tests are about the hug (still available by setting)
		return M;
	}

	inline double BankDegrees(const FGTFlightModel& M) { return GT::RadToDeg(std::acos(GT::Clamp(M.Attitude.GetUpVector().Z, -1.0, 1.0))); }

	/** Unsigned heading change of the ground track between two samples, radians. */
	inline double TrackOf(const FGTVec3& V) { return std::atan2(V.X, V.Y); }

	// ----------------------------------------------------------------------------------------------------------------
	// Synthetic valley. Centreline: alternating arcs and straights, first arc at exactly MinBendRadiusM, the rest wider.
	// Ground: a bottom elevation plus walls that rise with distance from the centreline. Floor: ground plus a mask depth
	// inside the valley that thins to nothing at the rim, with short "windows" where the mask is thin (a crest where the
	// radar sees down into the valley). Parameterised by length and bend radius so each aircraft gets its own.
	// ----------------------------------------------------------------------------------------------------------------
	struct FValleySpec
	{
		double LengthM = 1500.0;
		double MinBendRadiusM = 150.0;
		double HalfFloorM = 60.0;
		double WallSlope = 0.6;
		double RidgeHeightM = 120.0;
		double CellM = 5.0;
		double BaseElevationM = 40.0;
		double UndulationM = 4.0;
		double FloorMaskM = 60.0;
		/** (start fraction of length, end fraction, mask factor 0..1). */
		std::vector<std::array<double, 3>> Windows = {{0.35, 0.37, 0.3}};
		/** The valley carries on straight for this far beyond the goal, so the terrain ahead of the goal is not a dead-end wall. */
		double ExtensionM = 400.0;
		uint32_t Seed = 7;
	};

	struct FValley
	{
		FValleySpec Spec;
		FGTHeightGrid Ground;
		FGTHeightGrid Floor;
		std::vector<FGTRoutePoint> Center;
		std::vector<double> Arc;
		double TotalLengthM = 0.0;     // arc length from the start to the goal
		size_t GoalIndex = 0;
		double MinRadiusM = 0.0;       // measured on the polyline
		double FractionTighterThanM(double RadiusM) const;

		double LateralDistanceM(double E, double N, double* OutArc = nullptr) const
		{
			double Best = 1.e300, BestArc = 0.0;
			for (size_t I = 0; I < Center.size(); ++I)
			{
				const double D2 = GT::Square(Center[I].EastM - E) + GT::Square(Center[I].NorthM - N);
				if (D2 < Best) { Best = D2; BestArc = Arc[I]; }
			}
			if (OutArc) { *OutArc = BestArc; }
			return std::sqrt(Best);
		}
		/** Distance from the centreline at which the wall reaches the ridge height. */
		double RimDistanceM() const { return Spec.HalfFloorM + Spec.RidgeHeightM / Spec.WallSlope; }
		FGTMissionSpec MakeMission(EGTAircraftId Id) const
		{
			FGTMissionSpec M;
			M.MissionId = "synthetic_valley";
			M.Aircraft = Id;
			M.StartEastM = Center.front().EastM;
			M.StartNorthM = Center.front().NorthM;
			M.StartHeadingRadians = std::atan2(Center[1].EastM - Center[0].EastM, Center[1].NorthM - Center[0].NorthM);
			M.GoalEastM = Center[GoalIndex].EastM;
			M.GoalNorthM = Center[GoalIndex].NorthM;
			M.Route = Center;
			return M;
		}
	};

	inline double FValley::FractionTighterThanM(double RadiusM) const
	{
		// Discrete radius from three polyline points 3 samples apart.
		size_t Tight = 0, Total = 0;
		const size_t K = 3;
		for (size_t I = K; I + K < Center.size(); ++I)
		{
			const FGTRoutePoint &A = Center[I - K], &B = Center[I], &C = Center[I + K];
			const double A1 = std::atan2(B.EastM - A.EastM, B.NorthM - A.NorthM);
			const double A2 = std::atan2(C.EastM - B.EastM, C.NorthM - B.NorthM);
			const double Turn = std::fabs(GT::UnwindRadians(A2 - A1));
			const double Len = 0.5 * (Arc[I + K] - Arc[I - K]);
			const double R = Turn > 1.e-6 ? Len / Turn : 1.e9;
			++Total;
			if (R < RadiusM) { ++Tight; }
		}
		return Total ? static_cast<double>(Tight) / static_cast<double>(Total) : 0.0;
	}

	inline FValley MakeValley(const FValleySpec& S)
	{
		FValley V;
		V.Spec = S;
		FGTRandom Random;
		Random.Seed(S.Seed);
		const double Ds = 10.0;
		double X = 0.0, Y = 0.0, Heading = 0.0, Length = 0.0;
		std::vector<FGTRoutePoint> P;
		P.push_back({X, Y});
		auto Advance = [&](double Dist)
		{
			const double Target = std::min(Length + Dist, S.LengthM);
			while (Length < Target - 1.e-9)
			{
				const double Step = std::min(Ds, Target - Length);
				X += std::sin(Heading) * Step; Y += std::cos(Heading) * Step; Length += Step;
				P.push_back({X, Y});
			}
		};
		auto Arc = [&](double Radius, double Angle, double Sign)
		{
			const double ArcLen = Radius * Angle;
			const double Target = std::min(Length + ArcLen, S.LengthM);
			while (Length < Target - 1.e-9)
			{
				const double Step = std::min(Ds, Target - Length);
				// Midpoint heading for a close circular approximation.
				const double Dh = Sign * Step / Radius;
				X += std::sin(Heading + 0.5 * Dh) * Step; Y += std::cos(Heading + 0.5 * Dh) * Step;
				Heading += Dh; Length += Step;
				P.push_back({X, Y});
			}
		};
		double Sign = 1.0;
		bool bFirst = true;
		Advance(0.6 * S.MinBendRadiusM);
		while (Length < S.LengthM - 1.e-9)
		{
			const double Radius = bFirst ? S.MinBendRadiusM : S.MinBendRadiusM * (1.0 + 0.8 * Random.Uniform());
			const double Angle = GT::DegToRad(45.0 + 35.0 * Random.Uniform());
			Arc(Radius, Angle, Sign);
			Advance(0.6 * S.MinBendRadiusM + 0.5 * S.MinBendRadiusM * Random.Uniform());
			Sign = -Sign;
			bFirst = false;
		}
		V.GoalIndex = P.size() - 1;
		for (double D = 0.0; D < S.ExtensionM - 1.e-9; D += Ds)
		{
			X += std::sin(Heading) * Ds; Y += std::cos(Heading) * Ds;
			P.push_back({X, Y});
		}
		V.Center = P;
		V.Arc.assign(P.size(), 0.0);
		for (size_t I = 1; I < P.size(); ++I) { V.Arc[I] = V.Arc[I - 1] + std::sqrt(GT::Square(P[I].EastM - P[I - 1].EastM) + GT::Square(P[I].NorthM - P[I - 1].NorthM)); }
		V.TotalLengthM = V.Arc[V.GoalIndex];
		V.MinRadiusM = S.MinBendRadiusM;

		const double Rim = V.RimDistanceM();
		const double Border = Rim + 4.0 * S.CellM + 100.0;
		double MinE = 1.e300, MaxE = -1.e300, MinN = 1.e300, MaxN = -1.e300;
		for (const FGTRoutePoint& Pt : P) { MinE = std::min(MinE, Pt.EastM); MaxE = std::max(MaxE, Pt.EastM); MinN = std::min(MinN, Pt.NorthM); MaxN = std::max(MaxN, Pt.NorthM); }
		MinE -= Border; MaxE += Border; MinN -= Border; MaxN += Border;
		const int Columns = static_cast<int>((MaxE - MinE) / S.CellM) + 2;
		const int Rows = static_cast<int>((MaxN - MinN) / S.CellM) + 2;
		for (FGTHeightGrid* G : {&V.Ground, &V.Floor})
		{
			G->OriginEastM = MinE; G->OriginNorthM = MinN; G->CellSizeM = S.CellM; G->Columns = Columns; G->Rows = Rows;
			G->Heights.assign(static_cast<size_t>(Columns) * static_cast<size_t>(Rows), 0.0f);
		}
		const double WallRun = S.RidgeHeightM / S.WallSlope;
		const double Soft = 0.15 * WallRun;
		for (int R = 0; R < Rows; ++R)
		{
			for (int C = 0; C < Columns; ++C)
			{
				const double E = MinE + C * S.CellM, N = MinN + R * S.CellM;
				double NearestArc = 0.0;
				const double D = V.LateralDistanceM(E, N, &NearestArc);
				const double Bottom = S.BaseElevationM - 0.004 * (N - MinN) + S.UndulationM * std::sin(N / 300.0) + 0.5 * S.UndulationM * std::sin(E / 410.0 + 1.0);
				const double X2 = std::max(0.0, D - S.HalfFloorM);
				const double Rise = std::min(S.RidgeHeightM, S.WallSlope * (std::sqrt(X2 * X2 + Soft * Soft) - Soft));
				const double Ground = Bottom + Rise;
				double Mask = 1.0 - GT::Clamp((D - S.HalfFloorM) / (0.8 * WallRun), 0.0, 1.0);
				const double Frac = NearestArc / V.TotalLengthM;
				for (const auto& W : S.Windows) { if (Frac >= W[0] && Frac <= W[1]) { Mask *= W[2]; } }
				V.Ground.Heights[static_cast<size_t>(R) * Columns + C] = static_cast<float>(Ground);
				V.Floor.Heights[static_cast<size_t>(R) * Columns + C] = static_cast<float>(Ground + S.FloorMaskM * Mask);
			}
		}
		return V;
	}

	/** Result of holding full turn stick in open air. */
	struct FTurnResult
	{
		double SteadyRateDegPerSec = 0.0;   // average over one full 360 deg of ground track, after the roll-in
		double RadiusM = 0.0;               // average speed over that 360 deg divided by the rate
		double SpeedAtStartMps = 0.0;
		double SpeedAfter360Mps = 0.0;
		double MinSpeedMps = 1.e9;
		double PeakLoadFactor = 0.0;
		double PeakBankDeg = 0.0;
		double SecondsFor360 = 0.0;
		double AltitudeChangeM = 0.0;
		bool bCompleted360 = false;
	};

	/** Flies level for SettleSeconds, then holds full right stick until the ground track has turned 360 deg (or 90 s). */
	inline FTurnResult MeasureFullTurn(const FGTAircraftSpec* SpecOverride, EGTAircraftId Id, double SettleSeconds = 5.0, double RollInSeconds = 4.0)
	{
		FFlatGround Ground(0.0);
		FGTFlightRun Run;
		const double Agl = 3000.0;
		Run.Start(OpenAirMission(Id, Agl), &Ground, nullptr, 0, false, SpecOverride);
		FGTPilotInput In;
		const int Settle = static_cast<int>(SettleSeconds * 120.0);
		for (int K = 0; K < Settle; ++K) { Run.StepTick(In); }
		In.Right = 1.0;
		const int RollIn = static_cast<int>(RollInSeconds * 120.0);
		for (int K = 0; K < RollIn; ++K) { Run.StepTick(In); }
		FTurnResult R;
		R.SpeedAtStartMps = Run.GetSpeedMps();
		const double Alt0 = Run.GetAltitudeM();
		double Unwrapped = 0.0, Previous = TrackOf(Run.GetVelocityMps());
		double SpeedSum = 0.0; int N = 0;
		for (int K = 0; K < 120 * 90 && Unwrapped < 2.0 * GT::Pi; ++K)
		{
			Run.StepTick(In);
			const double Now = TrackOf(Run.GetVelocityMps());
			Unwrapped += std::fabs(GT::UnwindRadians(Now - Previous));
			Previous = Now;
			SpeedSum += Run.GetSpeedMps(); ++N;
			R.MinSpeedMps = std::min(R.MinSpeedMps, Run.GetSpeedMps());
			R.PeakLoadFactor = std::max(R.PeakLoadFactor, Run.GetLoadFactor());
			R.PeakBankDeg = std::max(R.PeakBankDeg, BankDegrees(Run.GetModel()));
			R.SecondsFor360 = (K + 1) / 120.0;
		}
		R.bCompleted360 = Unwrapped >= 2.0 * GT::Pi;
		R.SpeedAfter360Mps = Run.GetSpeedMps();
		R.AltitudeChangeM = Run.GetAltitudeM() - Alt0;
		R.SteadyRateDegPerSec = GT::RadToDeg(Unwrapped) / std::max(1.e-9, R.SecondsFor360);
		R.RadiusM = (SpeedSum / std::max(1, N)) / GT::DegToRad(R.SteadyRateDegPerSec);
		return R;
	}
}
