#pragma once

// Ground Truth UI (WS6, gt-ui): the small amount of state that makes the screens animate. Plain C++ and header-only, so it is tested
// without the editor. The screens read it; the host updates it once per frame with the flow snapshot and the frame time.
//
//  - EnterSeconds: time since the flow state last changed (StateSerial, or the state itself). Entrances are eased from it.
//  - Margin: the radar margin the gauge shows, followed at a short half life so the needle glides instead of jumping. Hidden
//    stays positive: smoothing never changes the sign convention, and the number text always uses the real value.
//  - SeenBlend: 0 hidden .. 1 seen, eased, drives the red screen edge.
//  - SelectPos: the (fractional) index of the highlighted aircraft card, eased.

#include <cstdint>

#include "Flow/GTFlowSnapshot.h"
#include "UI/GTUILogic.h"

struct FGTUIAnimState
{
	bool bInit = false;
	uint32_t Serial = 0;
	EGTFlowState State = EGTFlowState::Wall;
	float EnterSeconds = 0.0f;
	float TimeSeconds = 0.0f;
	float Margin = 0.0f;
	float SeenBlend = 0.0f;
	float SelectPos = 0.0f;
	/** Real seconds the flight has been in the finale stand-by (GTCue::AcquireStandby), 0 otherwise: the "radio line" shows for its first few seconds. */
	float StandbySeconds = 0.0f;
	/** The banked score as the Fly HUD shows it (2026-12-02): it counts up to Live.ScorePoints (and down when points are lost) instead of jumping. */
	float ScoreShown = 0.0f;

	/** Jump to the values the snapshot implies: no easing from the previous frame (gallery frames, a new session). */
	void Snap(const FGTFlowSnapshot& S)
	{
		bInit = true;
		Serial = S.StateSerial;
		State = S.State;
		EnterSeconds = 0.0f;
		Margin = static_cast<float>(S.Live.HiddenMarginM);
		SeenBlend = (S.State == EGTFlowState::Fly && S.Live.bFloorKnown && S.Live.bSeen) ? 1.0f : 0.0f;
		SelectPos = static_cast<float>(S.SelectedIndex);
		StandbySeconds = 0.0f;
		ScoreShown = static_cast<float>(S.Live.ScorePoints);
	}

	void Update(const FGTFlowSnapshot& S, float DeltaSeconds)
	{
		if (!bInit) { Snap(S); }
		const float Dt = DeltaSeconds > 0.0f ? (DeltaSeconds < 0.25f ? DeltaSeconds : 0.25f) : 0.0f;   // a hitch must not skip an entrance
		if (S.StateSerial != Serial || S.State != State)
		{
			Serial = S.StateSerial;
			State = S.State;
			EnterSeconds = 0.0f;
			Margin = static_cast<float>(S.Live.HiddenMarginM);
			SeenBlend = 0.0f;
			ScoreShown = static_cast<float>(S.Live.ScorePoints);
		}
		EnterSeconds += Dt;
		TimeSeconds += Dt;
		if (S.Live.bFloorKnown)
		{
			Margin = GTUI::Approach(Margin, static_cast<float>(S.Live.HiddenMarginM), GTUI::kGaugeHalfLifeSeconds, Dt);
		}
		const float SeenTarget = (S.State == EGTFlowState::Fly && S.Live.bFloorKnown && S.Live.bSeen) ? 1.0f : 0.0f;
		SeenBlend = GTUI::Approach(SeenBlend, SeenTarget, GTUI::kSeenBlendHalfLifeSeconds, Dt);
		SelectPos = GTUI::Approach(SelectPos, static_cast<float>(S.SelectedIndex), 0.07f, Dt);
		{
			// Count toward the banked score (half life 0.09 s: a 1,100 point gate settles in about half a second); the last half point snaps.
			const float Target = static_cast<float>(S.Live.ScorePoints);
			ScoreShown = GTUI::Approach(ScoreShown, Target, 0.09f, Dt);
			if (ScoreShown > Target - 0.5f && ScoreShown < Target + 0.5f) { ScoreShown = Target; }
		}
		const FGTLiveFlight& L = S.Live;
		const bool bStandby = S.State == EGTFlowState::Fly && GTCue::AcquireStandby(L.bGates, L.GatesTotal, L.NextGateIndex, L.DistanceToGoalM, L.bClockRunning, L.bCrashed);
		StandbySeconds = bStandby ? StandbySeconds + Dt : 0.0f;
	}

	/** Run Seconds of animation in 60 Hz steps (gallery frames settle without waiting). */
	void Advance(const FGTFlowSnapshot& S, float Seconds)
	{
		for (float T = 0.0f; T < Seconds; T += 1.0f / 60.0f) { Update(S, 1.0f / 60.0f); }
	}
};
