#pragma once

// TERRAIN RUN ARCADE camera and cue logic (2026-12-08). Plain C++, header-only, no Unreal types, so the game and the tests share it (GroundTruthTests/Test_ArcadeCamera.cpp).
//  1. FBallLook      the trackball (relative mouse travel) as a free-look gimbal: it feeds the chase camera's own look input (-1..1 yaw and pitch, which the camera smooths and
//                    clamps), holds where it was left and rubber-bands back behind the tail after kBallLookIdleSeconds without ball travel.
//  2. FGhostIntro    the Mario-Kart start: the camera pans to the ghost aircraft, holds, and pans back behind the player; the countdown waits for it. Any button skips (the pan
//                    back is then quick). IntroShot is the ghost camera, ScoreToBeat the best stored score for the mission and aircraft.
//  3. ChevronTrail   the EASY gate hint: a holographic chevron stream from the active gate to the next one, as a pure function of time and the camera, fading with distance.
// Everything is picture only: nothing here touches the flight model, the collision or the radar floor.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "Cameras/GTCinematicShots.h"
#include "Scoring/GTLeaderboard.h"

namespace GTArcade
{
	// ---- 1. the free-look gimbal -------------------------------------------------------------------------------------------------------------------

	inline constexpr double kBallLookIdleSeconds = 1.5;      // no ball travel for this long and the camera starts back behind the tail
	inline constexpr double kBallLookReturnSeconds = 0.45;   // time constant of the rubber band
	inline constexpr double kBallLookSmoothSeconds = 0.06;   // the output follows the target with this lag
	inline constexpr double kBallLookUnitsPerCount = 1.0 / 260.0;   // raw ball counts for a full deflection (1.0 = the chase camera's maximum swing)
	inline constexpr double kBallLookMaxYaw = 1.0;
	inline constexpr double kBallLookMaxPitch = 0.8;

	class FBallLook
	{
	public:
		double X = 0.0;   // the output, -1..1 (right positive), the chase camera's LookX
		double Y = 0.0;   // the output, -1..1 (ball pushed away positive: the camera drops and looks up), the chase camera's LookY

		void Reset() { X = Y = TargetX = TargetY = 0.0; IdleSeconds = 0.0; }

		/** One frame. CountsX / CountsY: the ball's raw travel this frame (right and away from the player positive). bActive false (not flying solo, a cinematic is up) puts
		 *  the gimbal straight back. */
		void Update(double Dt, double CountsX, double CountsY, bool bActive)
		{
			Dt = std::min(std::max(Dt, 0.0), 0.25);
			if (!bActive) { Reset(); return; }
			if (CountsX != 0.0 || CountsY != 0.0)
			{
				TargetX = Clamp(TargetX + CountsX * kBallLookUnitsPerCount, kBallLookMaxYaw);
				TargetY = Clamp(TargetY + CountsY * kBallLookUnitsPerCount, kBallLookMaxPitch);
				IdleSeconds = 0.0;
			}
			else
			{
				IdleSeconds += Dt;
				if (IdleSeconds > kBallLookIdleSeconds)
				{
					const double K = std::exp(-Dt / kBallLookReturnSeconds);
					TargetX *= K;
					TargetY *= K;
					if (std::fabs(TargetX) < 1.e-4) { TargetX = 0.0; }
					if (std::fabs(TargetY) < 1.e-4) { TargetY = 0.0; }
				}
			}
			const double F = 1.0 - std::exp(-Dt / kBallLookSmoothSeconds);
			X += (TargetX - X) * F;
			Y += (TargetY - Y) * F;
		}

		bool IsOff() const { return std::fabs(X) < 1.e-3 && std::fabs(Y) < 1.e-3 && TargetX == 0.0 && TargetY == 0.0; }

	private:
		static double Clamp(double V, double M) { return std::min(std::max(V, -M), M); }
		double TargetX = 0.0, TargetY = 0.0;
		double IdleSeconds = 0.0;
	};

	// ---- 2. the ghost intro ------------------------------------------------------------------------------------------------------------------------

	inline constexpr double kGhostIntroOutSeconds = 1.1;    // the pan over to the ghost
	inline constexpr double kGhostIntroHoldSeconds = 2.5;   // the hold, with SCORE TO BEAT up
	inline constexpr double kGhostIntroBackSeconds = 1.1;   // the pan back behind the player
	inline constexpr double kGhostIntroSkipGuardSeconds = 0.35;   // a press in the first moments is the one that started the Launch, not a skip
	inline constexpr double kGhostIntroSkipBackSeconds = 0.45;   // the pan back after a skip, from a full pan

	class FGhostIntro
	{
	public:
		enum class EStage : uint8_t { Idle, Out, Hold, Back, Done };

		/** Starts the intro; without a ghost to race there is none (Done at once). */
		void Begin(bool bHaveGhost)
		{
			Stage = bHaveGhost ? EStage::Out : EStage::Done;
			StageSeconds = 0.0;
			TotalSeconds = 0.0;
			BackFrom = 0.0;
			BackLength = kGhostIntroBackSeconds;
		}
		void Reset() { Stage = EStage::Idle; StageSeconds = TotalSeconds = BackFrom = 0.0; BackLength = kGhostIntroBackSeconds; }

		void Tick(double Dt, bool bSkip)
		{
			if (!IsActive()) { return; }
			Dt = std::min(std::max(Dt, 0.0), 0.25);
			TotalSeconds += Dt;
			if (bSkip && TotalSeconds > kGhostIntroSkipGuardSeconds && Stage != EStage::Back)
			{
				BackFrom = Blend();
				BackLength = std::max(0.2, kGhostIntroSkipBackSeconds * BackFrom);
				Stage = EStage::Back;
				StageSeconds = 0.0;
			}
			StageSeconds += Dt;
			if (Stage == EStage::Out && StageSeconds >= kGhostIntroOutSeconds) { Stage = EStage::Hold; StageSeconds -= kGhostIntroOutSeconds; BackFrom = 1.0; }
			if (Stage == EStage::Hold && StageSeconds >= kGhostIntroHoldSeconds) { Stage = EStage::Back; StageSeconds -= kGhostIntroHoldSeconds; BackFrom = 1.0; BackLength = kGhostIntroBackSeconds; }
			if (Stage == EStage::Back && StageSeconds >= BackLength) { Stage = EStage::Done; StageSeconds = 0.0; }
		}

		/** True from Begin until the pan back has landed: the countdown holds meanwhile. */
		bool IsActive() const { return Stage == EStage::Out || Stage == EStage::Hold || Stage == EStage::Back; }
		EStage GetStage() const { return Stage; }
		/** 0 = the camera behind the player, 1 = on the ghost (already smoothed in each pan). */
		double Blend() const
		{
			switch (Stage)
			{
			case EStage::Out: return Smooth(StageSeconds / kGhostIntroOutSeconds);
			case EStage::Hold: return 1.0;
			case EStage::Back: return BackFrom * (1.0 - Smooth(StageSeconds / BackLength));
			default: return 0.0;
			}
		}
		/** Seconds into the hold (0 before it, kGhostIntroHoldSeconds after), for the slow drift of the ghost camera. */
		double ShotSeconds() const { return Stage == EStage::Hold ? StageSeconds : (Stage == EStage::Back ? kGhostIntroHoldSeconds : 0.0); }
		/** The SCORE TO BEAT card is up from the end of the pan out to the start of the pan back. */
		double CardAlpha() const
		{
			if (Stage == EStage::Hold) { return Smooth(StageSeconds / 0.35) * Smooth((kGhostIntroHoldSeconds - StageSeconds) / 0.35); }
			return 0.0;
		}

	private:
		static double Smooth(double T) { return GTShots::Smooth(T); }
		EStage Stage = EStage::Idle;
		double StageSeconds = 0.0;
		double TotalSeconds = 0.0;
		double BackFrom = 0.0;
		double BackLength = kGhostIntroBackSeconds;
	};

	/** How much of the screen width the aircraft fills in the ghost shot (up close, so the ghost is the picture). */
	inline constexpr double kGhostIntroFillFraction = 0.70;
	inline constexpr double kGhostIntroFovDegrees = 52.0;   // horizontal

	/** The distance (metres) at which an object SizeM across fills Fill of the screen width at a horizontal field of view FovDegrees. Works for any airframe: it is only the size. */
	inline double IntroDistanceM(double SizeM, double FovDegrees = kGhostIntroFovDegrees, double Fill = kGhostIntroFillFraction)
	{
		const double Half = std::tan(0.5 * FovDegrees * 3.14159265358979323846 / 180.0);
		return std::max(0.05, SizeM) / (2.0 * Half * std::max(0.1, Fill));
	}

	/** The ghost camera in the flight core's ENU frame: a front three-quarter view of the aircraft at PositionM heading HeadingRadians (clockwise from north), drifting a few
	 *  degrees round it over the hold, close enough that the aircraft (SizeM, its longest side) fills about kGhostIntroFillFraction of the screen width. Looks at the aircraft's middle. */
	inline FGTChaseCameraPose IntroShot(const FGTVec3& PositionM, double HeadingRadians, double SizeM, double HoldSeconds)
	{
		const FGTVec3 Fwd(std::sin(HeadingRadians), std::cos(HeadingRadians), 0.0);
		const FGTVec3 Right(std::cos(HeadingRadians), -std::sin(HeadingRadians), 0.0);
		const double D = IntroDistanceM(SizeM);
		const double Swing = (0.62 + 0.05 * HoldSeconds);   // radians from the nose towards the right wing: drifts slowly
		const FGTVec3 Offset = Fwd * (D * std::cos(Swing)) + Right * (D * std::sin(Swing)) + FGTVec3(0.0, 0.0, 0.18 * D);
		return GTShots::LookAt(PositionM + Offset, PositionM, kGhostIntroFovDegrees);
	}

	/** The best stored score for a mission and aircraft: Rows are one board's rows (best first); the first one flown by Aircraft (GTAircraftName), or -1 when none. */
	inline int32_t ScoreToBeat(const std::vector<FGTLeaderRow>& Rows, const std::string& Aircraft)
	{
		for (const FGTLeaderRow& R : Rows) { if (R.Aircraft == Aircraft) { return R.Points; } }
		return -1;
	}

	// ---- 3. the EASY gate chevron trail -----------------------------------------------------------------------------------------------------------

	/** EASY missions, as the mission list labels them by aircraft (GTUI::DifficultyOf): the hover-and-strafe multirotors. PETREL is MEDIUM, HALCYON and NIGHTJAR (ANTIPODE) are HARD. */
	inline bool IsEasyAircraft(EGTAircraftId Aircraft) { return Aircraft == EGTAircraftId::Lantern || Aircraft == EGTAircraftId::Moth || Aircraft == EGTAircraftId::Wren; }

	struct FChevronConfig
	{
		double SpacingM = 26.0;
		double SpeedMps = 24.0;            // how fast the stream flows towards the next gate
		double MinLengthM = 30.0;          // gates closer than this get no trail
		double EndFadeM = 16.0;            // fades in over this far from the active gate and out before the next one
		double FullAlphaDistanceM = 110.0; // fully drawn within this far of the camera ...
		double MaxDistanceM = 650.0;       // ... and gone beyond this
		double BaseAlpha = 0.55;           // subtle but readable over a bright city
		int MaxCount = 40;
	};

	/** One chevron: a V pointing along Dir, flat in the plane of Dir and the horizontal side vector. Metres in the frame of the inputs. */
	struct FChevron
	{
		FGTVec3 PositionM;
		FGTVec3 Dir;
		FGTVec3 Side;          // unit, horizontal, to the right of Dir
		double HalfWidthM = 2.0;
		double DepthM = 1.8;   // how far the tip is ahead of the wing tips
		double ThicknessM = 0.5;
		double Alpha = 0.0;    // 0..1
	};

	/** The chevrons between A (the active gate) and B (the next gate) at TimeSeconds, seen from CameraM. Appends to Out and returns how many. Pure: the same inputs give the same stream. */
	inline int ChevronTrail(const FGTVec3& A, const FGTVec3& B, const FGTVec3& CameraM, double TimeSeconds, const FChevronConfig& C, std::vector<FChevron>& Out)
	{
		const FGTVec3 Delta = B - A;
		const double Length = Delta.Size();
		if (!(Length >= C.MinLengthM) || C.SpacingM <= 0.1) { return 0; }
		const FGTVec3 Dir = Delta / Length;
		FGTVec3 Side = Dir.Cross(FGTVec3(0.0, 0.0, 1.0));
		Side = Side.Size() < 1.e-4 ? FGTVec3(1.0, 0.0, 0.0) : Side.GetSafeNormal();
		const double Phase = std::fmod(std::max(0.0, TimeSeconds) * C.SpeedMps / C.SpacingM, 1.0);
		int Added = 0;
		for (int K = 0; K < 4096 && Added < C.MaxCount; ++K)
		{
			const double S = (static_cast<double>(K) + Phase) * C.SpacingM;
			if (S >= Length) { break; }
			const FGTVec3 P = A + Dir * S;
			const double Dist = (P - CameraM).Size();
			if (Dist >= C.MaxDistanceM) { continue; }
			const double EndFade = GTShots::Smooth(S / C.EndFadeM) * GTShots::Smooth((Length - S) / C.EndFadeM);
			const double DistFade = 1.0 - GTShots::Smooth((Dist - C.FullAlphaDistanceM) / std::max(1.0, C.MaxDistanceM - C.FullAlphaDistanceM));
			const double Shimmer = 0.85 + 0.15 * std::sin(TimeSeconds * 5.0 + static_cast<double>(K) * 0.9);
			const double Alpha = C.BaseAlpha * EndFade * DistFade * Shimmer;
			if (Alpha < 0.01) { continue; }
			FChevron V;
			V.PositionM = P;
			V.Dir = Dir;
			V.Side = Side;
			V.HalfWidthM = std::min(std::max(2.4 + 0.012 * Dist, 2.4), 9.0);
			V.DepthM = 0.9 * V.HalfWidthM;
			V.ThicknessM = std::max(0.5, 0.30 * V.HalfWidthM);
			V.Alpha = Alpha;
			Out.push_back(V);
			++Added;
		}
		return Added;
	}
}
