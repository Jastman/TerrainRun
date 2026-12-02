#pragma once

// Soft wall assist for canyon corridors (WS5, gt-flow; core code, plain C++, header-only). It reads OUR corridor data (Flight/GTCorridor.h)
// and edits only the pilot's stick, so the flight model's own limits still apply: no teleport, no instant yaw, no hover for a fixed wing,
// minimum airspeed held, a multirotor may hover and strafe. It does nothing without a corridor, and nothing above the walls.
//
// Fixed wing (PETREL, HALCYON): lane keeping on the BANK stick only. It measures the offset from the middle of the lane and the lateral speed,
// predicts the position a second ahead, and blends the pilot's bank toward a proportional-derivative centring command. Authority depends on the
// corridor width: a narrow canal (40 m or less) always owns at least 70 percent of the bank stick, rising to all of it near a wall (a 21 m canal
// is not flyable by a casual pilot otherwise, see GREYBOX.md section 17); a wide one (150 m or more) has no standing authority and only acts as
// the aircraft nears a wall (from 60 percent of the way to it); in between it is interpolated. Gains scale with 1 over the speed so the
// lane-keeping loop has the same natural frequency at any cruise speed.
//
// Multirotor (LANTERN): a soft deflection (a push away from each wall, growing from the warning distance to the near-miss distance, applied to the
// forward and strafe sticks) and a speed limiter (the forward stick is scaled down, to at least 30 percent, as the clearance falls below the
// distance the aircraft covers in the warning time at its top speed).

#include <algorithm>
#include <cmath>

#include "Flight/GTCorridor.h"
#include "Flight/GTFlightRun.h"

struct FGTWallAssistConfig
{
	bool bEnabled = true;
	// Fixed wing
	double WideWidthM = 150.0;
	double NarrowWidthM = 40.0;
	double MinWeightNarrow = 0.7;
	double Ky = 0.03;               // bank per metre of lane offset at the reference speed
	double Kv = 0.20;               // bank per m/s of lateral speed
	double PredictSeconds = 0.6;      // fixed wing predicts the offset this far ahead; the multirotor counts a closing wall as this much nearer
	// Multirotor
	double DeflectGain = 1.0;
	double MinSpeedFactor = 0.3;
};

class FGTWallAssist
{
public:
	FGTWallAssistConfig Config;

	/** The authority of the last call (0 = the pilot's stick untouched, 1 = the assist's own command), for tests and the HUD. */
	double GetWeight() const { return LastWeight; }

	FGTPilotInput Apply(const FGTFlightRun& Run, const FGTPilotInput& In)
	{
		LastWeight = 0.0;
		const FGTCorridor* Corridor = Run.GetCorridor();
		if (!Config.bEnabled || !Corridor || !Corridor->IsValid() || !Run.IsRunning()) { return In; }
		const FGTVec3 P = Run.GetPositionM();
		const FGTVec3 V = Run.GetVelocityMps();
		const FGTCorridor::FQuery Q = Corridor->Query(P.X, P.Y);
		const bool bLeft = FGTCorridor::LeftBlocks(Q, P.Z), bRight = FGTCorridor::RightBlocks(Q, P.Z);
		if (!bLeft && !bRight) { return In; }                 // above both walls: nothing to keep out of
		return Run.GetSpec().IsFixedWing() ? ApplyFixedWing(Run, Q, P, V, In, bLeft, bRight) : ApplyMultirotor(Run, Corridor, Q, P, V, In, bLeft, bRight);
	}

private:
	FGTPilotInput ApplyFixedWing(const FGTFlightRun& Run, const FGTCorridor::FQuery& Q, const FGTVec3&, const FGTVec3& V, const FGTPilotInput& In, bool bLeft, bool bRight)
	{
		const double Speed = V.Size2D();
		if (Speed < 1.0) { return In; }
		const double Direction = (V.X * Q.TangentE + V.Y * Q.TangentN) >= 0.0 ? 1.0 : -1.0;   // flying along or against the corridor
		const double Closing = V.X * Q.RightE() + V.Y * Q.RightN();                          // lateral speed toward the right wall
		const double Ref = std::max(Run.GetSpec().CruiseSpeedMps, 1.0);
		const double Scale = Ref / Speed;
		double Offset = 0.0, Half = 0.0;
		if (bLeft && bRight) { Offset = Q.LaneOffsetM(); Half = 0.5 * Q.WidthM(); }
		else if (bRight) { Half = Q.HalfRightM; Offset = std::max(0.0, 0.5 * Q.HalfRightM - Q.RightClearanceM); }       // only a right wall: keep half the room to it
		else { Half = Q.HalfLeftM; Offset = -std::max(0.0, 0.5 * Q.HalfLeftM - Q.LeftClearanceM); }
		const double Predicted = Offset + Config.PredictSeconds * Closing;
		const double T = GT::Clamp((Q.WidthM() - Config.NarrowWidthM) / std::max(1.0, Config.WideWidthM - Config.NarrowWidthM), 0.0, 1.0);
		const double MinWeight = Config.MinWeightNarrow * (1.0 - T);
		const double Start = GT::Lerp(0.10, 0.60, T), Full = GT::Lerp(0.40, 0.90, T);
		const double Ramp = GT::Clamp((std::fabs(Predicted) / std::max(Half, 1.0) - Start) / (Full - Start), 0.0, 1.0);
		const double Weight = std::max(MinWeight, Ramp);
		LastWeight = Weight;
		const double Centring = GT::Clamp(-Direction * (Config.Ky * Scale * Offset + Config.Kv * Closing), -1.0, 1.0);
		FGTPilotInput Out = In;
		Out.Right = GT::Clamp((1.0 - Weight) * In.Right + Weight * Centring, -1.0, 1.0);
		return Out;
	}

	FGTPilotInput ApplyMultirotor(const FGTFlightRun& Run, const FGTCorridor* Corridor, const FGTCorridor::FQuery& Q, const FGTVec3&, const FGTVec3& V, const FGTPilotInput& In, bool bLeft, bool bRight)
	{
		const FGTCorridorAssistConfig& Cue = Corridor->Assist;
		const double Speed = std::max(V.Size2D(), 6.0);
		// The push starts at the warning distance and is full at the near-miss distance, but never starts closer to the middle than the wall's own
		// room allows (a 10 m slot is inside the warning distance everywhere; the push must still leave the middle of it alone).
		auto Push = [&](double Clearance, double HalfRoom)
		{
			const double StartM = std::min(Cue.WarnSeconds * Speed, 0.6 * HalfRoom);
			const double FullM = std::min(Cue.NearMissSeconds * Speed, 0.2 * HalfRoom);
			return GT::Clamp((StartM - Clearance) / std::max(0.1, StartM - FullM), 0.0, 1.0) * Config.DeflectGain;
		};
		const double ClosingRight = V.X * Q.RightE() + V.Y * Q.RightN();     // lateral speed toward the right wall (negative: toward the left wall)
		const double Predict = Config.PredictSeconds;                          // a wall that is being approached fast counts as nearer
		const double PushFromLeft = bLeft ? Push(Q.LeftClearanceM + std::min(0.0, ClosingRight) * Predict, Q.HalfLeftM) : 0.0;      // a push to the right
		const double PushFromRight = bRight ? Push(Q.RightClearanceM - std::max(0.0, ClosingRight) * Predict, Q.HalfRightM) : 0.0;  // a push to the left
		const double Away = PushFromLeft - PushFromRight;                      // positive: toward the corridor's right
		const FGTVec3 Forward = Run.GetModel().Attitude.GetForwardVector();
		const double NoseE = Forward.X, NoseN = Forward.Y;
		const double NoseLen = std::hypot(NoseE, NoseN);
		FGTPilotInput Out = In;
		if (NoseLen > 1.e-6)
		{
			const double Fe = NoseE / NoseLen, Fn = NoseN / NoseLen;
			const double Re = Fn, Rn = -Fe;                                   // right of the nose
			const double AxisRight = Q.RightE() * Re + Q.RightN() * Rn;        // corridor-right in stick terms
			const double AxisForward = Q.RightE() * Fe + Q.RightN() * Fn;
			const double Sideways = In.Right * AxisRight + In.Forward * AxisForward;   // what the pilot is asking for across the corridor
			double Delta = Away;
			if (Sideways * Away < 0.0) { Delta += -Sideways * std::fabs(Away); }       // the part of the stick that heads for the wall is faded out as the wall nears
			Out.Right = GT::Clamp(In.Right + Delta * AxisRight, -1.0, 1.0);
			Out.Forward = GT::Clamp(In.Forward + Delta * AxisForward, -1.0, 1.0);
		}
		// Speed limiter: the forward stick may not ask for more speed than the nearest wall allows at the alert time, so a slot is flown at the
		// speed its width supports (a limit on the stick, never a push: a pilot already below it is untouched).
		const double Clearance = std::min(bLeft ? Q.LeftClearanceM : 1.e9, bRight ? Q.RightClearanceM : 1.e9);
		const double TopSpeed = std::max(Run.GetSpec().MaxSpeedMps, 1.0);
		const double Limit = GT::Clamp(Clearance / (Cue.AlertSeconds * TopSpeed), Config.MinSpeedFactor, 1.0);
		Out.Forward = GT::Clamp(Out.Forward, -Limit, Limit);
		LastWeight = std::max(Away < 0.0 ? -Away : Away, 1.0 - Limit);
		return Out;
	}

	double LastWeight = 0.0;
};

/** Runs the wall assist on whatever pilot is wrapped, on every tick. */
class FGTWallAssistSource final : public IGTInputSource
{
public:
	FGTWallAssistSource(IGTInputSource& InInner, FGTWallAssist& InAssist) : Inner(InInner), Assist(InAssist) {}
	FGTPilotInput GetInput(const FGTFlightRun& Run) override { return Assist.Apply(Run, Inner.GetInput(Run)); }

private:
	IGTInputSource& Inner;
	FGTWallAssist& Assist;
};

/** A fixed stick state as an input source (the pawn's held input, wrapped by the assist). */
class FGTHeldInputSource final : public IGTInputSource
{
public:
	FGTPilotInput Input;
	FGTPilotInput GetInput(const FGTFlightRun&) override { return Input; }
};
