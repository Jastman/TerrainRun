#pragma once

// TARGET ACQUISITION feedback (Docs/GroundTruth/ACQUISITION.md). Plain C++, no engine types: the flow turns the acquisition machine's changes into CUES, and the
// host plays each cue three ways at once (picture, sound, controller rumble). One table here defines the rumble; the sounds are in Audio/GTFlightSynth.cpp
// (ECue::Acq*), the pictures in UI/GTUIScreensFlight.cpp (Acquire), so the three always answer the same events:
//   Reveal     a sequence tile is shown (Showing phase), Index = the tile, rising pitch
//   Go         the window opens
//   InputOk    a correct input, Index = the slot just judged; each one rises a step
//   InputWrong a wrong input, Index = the slot just judged; the next slot becomes active (Jake, 2026-11-28: try all four, partial credit)
//   Timeout    the window or a per-input limit ran out: ends the sequence
//   Success    all four entered, in order: the ultimate success (also follows the fourth InputOk)
//   Warning    the window has WarnSeconds left (once)
// Successes rise and brighten; failures are low and harsh; a timeout is a soft fall, so a visitor can tell the three outcomes apart without looking.

#include <algorithm>
#include <cstdint>

#include "Flow/GTAcquisition.h"

enum class EGTAcqCue : uint8_t { None, Reveal, Go, InputOk, InputWrong, Timeout, Success, Warning };

inline const char* GTAcqCueName(EGTAcqCue Cue)
{
	switch (Cue)
	{
	case EGTAcqCue::None: return "None";
	case EGTAcqCue::Reveal: return "Reveal";
	case EGTAcqCue::Go: return "Go";
	case EGTAcqCue::InputOk: return "InputOk";
	case EGTAcqCue::InputWrong: return "InputWrong";
	case EGTAcqCue::Timeout: return "Timeout";
	case EGTAcqCue::Success: return "Success";
	case EGTAcqCue::Warning: return "Warning";
	}
	return "None";
}

struct FGTAcqCueEvent
{
	EGTAcqCue Cue = EGTAcqCue::None;
	int Index = 0;
};

inline constexpr int GTAcqMaxCuesPerTick = 12;   // 4 reveals + go + 4 ok + warning + the end, even if one huge delta covers every phase
inline constexpr double GTAcqWarnSeconds = 2.0;

/** How many of the four tiles are showing: 0 while armed, 1..4 through the preview (ceil of the fraction), 4 from then on. Shared by the UI and the cues. */
inline int GTAcqRevealedCount(const FGTAcqSnapshot& S)
{
	switch (S.State)
	{
	case EGTAcqState::Idle:
	case EGTAcqState::Armed: return 0;
	case EGTAcqState::Showing:
	{
		const int N = static_cast<int>(S.ShowFraction * 4.0 + 0.999);
		return std::min(4, std::max(0, N));
	}
	default: return 4;
	}
}

/** Watches the machine between ticks and says what just happened. Reset when a new acquisition is armed. */
class FGTAcqFeedback
{
public:
	void Reset()
	{
		PrevRevealed = 0;
		PrevAttempted = 0;
		bGo = bWarned = bEnded = false;
		LastCue = EGTAcqCue::None;
		LastIndex = 0;
		CueAge = 1.0e9;
	}

	/** Real seconds since the last cue (for the flashes). */
	void Advance(double RealDt) { CueAge += RealDt > 0.0 ? RealDt : 0.0; }

	/** Call after the machine's Tick and presses. Writes at most Max events (in the order they happened) and returns how many. */
	int Observe(const FGTAcqSnapshot& S, const FGTAcqResult& R, FGTAcqCueEvent* Out, int Max)
	{
		int N = 0;
		auto Emit = [&](EGTAcqCue Cue, int Index)
		{
			LastCue = Cue;
			LastIndex = Index;
			CueAge = 0.0;
			if (N < Max) { Out[N++] = {Cue, Index}; }
		};
		const int Revealed = GTAcqRevealedCount(S);
		for (int I = PrevRevealed; I < Revealed; ++I) { Emit(EGTAcqCue::Reveal, I); }
		PrevRevealed = std::max(PrevRevealed, Revealed);
		const bool bLive = S.State == EGTAcqState::Entering || R.bFinished;
		if (bLive && !bGo) { bGo = true; Emit(EGTAcqCue::Go, 0); }
		for (int I = PrevAttempted; I < R.Attempted && I < GTAcqSequenceLength; ++I) { Emit(R.SlotOutcome[static_cast<size_t>(I)] > 0 ? EGTAcqCue::InputOk : EGTAcqCue::InputWrong, I); }
		PrevAttempted = std::max(PrevAttempted, R.Attempted);
		if (S.State == EGTAcqState::Entering && !bWarned && S.WindowRemaining > 0.0 && S.WindowRemaining <= GTAcqWarnSeconds)
		{
			bWarned = true;
			Emit(EGTAcqCue::Warning, 0);
		}
		if (R.bFinished && !bEnded)
		{
			bEnded = true;
			if (R.bFullSuccess) { Emit(EGTAcqCue::Success, 0); }
			else if (R.Fail == EGTAcqFail::Timeout) { Emit(EGTAcqCue::Timeout, R.Attempted); }
			// all four pressed with some wrong: the last slot's own InputOk/InputWrong was the final cue
		}
		return N;
	}

	EGTAcqCue GetLastCue() const { return LastCue; }
	int GetLastIndex() const { return LastIndex; }
	double GetCueAge() const { return CueAge; }

private:
	int PrevRevealed = 0;
	int PrevAttempted = 0;
	bool bGo = false;
	bool bWarned = false;
	bool bEnded = false;
	EGTAcqCue LastCue = EGTAcqCue::None;
	int LastIndex = 0;
	double CueAge = 1.0e9;
};

// ---------------------------------------------------------------------------------------------------------------------
// Controller rumble: one pattern per cue, as square pulses. Large is the heavy body motor, Small the light one (the host maps them to the two body
// motors of a pad). Intensities are 0..1. Nothing here plays for the keyboard.
// ---------------------------------------------------------------------------------------------------------------------

struct FGTAcqPulse
{
	double Delay = 0.0;      // seconds after the cue
	double Duration = 0.0;   // seconds
	float Large = 0.f;
	float Small = 0.f;
};

inline constexpr int GTAcqMaxPulses = 4;

inline int GTAcqHapticPattern(EGTAcqCue Cue, int Index, FGTAcqPulse* Out, int Max)
{
	const int I = std::min(3, std::max(0, Index));
	const float Step = static_cast<float>(I);
	FGTAcqPulse P[GTAcqMaxPulses];
	int N = 0;
	switch (Cue)
	{
	case EGTAcqCue::Reveal: P[N++] = {0.0, 0.04, 0.f, 0.16f + 0.05f * Step}; break;                                        // a light tick under the thumb
	case EGTAcqCue::Go: P[N++] = {0.0, 0.10, 0.35f, 0.35f}; break;                                                       // one even pulse: it is your turn
	case EGTAcqCue::InputOk: P[N++] = {0.0, 0.07, 0.15f + 0.05f * Step, 0.55f + 0.10f * Step}; break;                      // a crisp tap that firms up with each correct input
	case EGTAcqCue::InputWrong: P[N++] = {0.0, 0.45, 1.0f, 0.80f}; break;                                                  // one long hard buzz
	case EGTAcqCue::Timeout:                                                                                              // two fading low thumps, no light motor
		P[N++] = {0.0, 0.25, 0.60f, 0.f};
		P[N++] = {0.40, 0.25, 0.30f, 0.f};
		break;
	case EGTAcqCue::Success:                                                                                              // three rising taps then a long swell: the reward
		P[N++] = {0.0, 0.08, 0.40f, 0.70f};
		P[N++] = {0.14, 0.08, 0.55f, 0.80f};
		P[N++] = {0.28, 0.08, 0.70f, 0.90f};
		P[N++] = {0.44, 0.45, 0.90f, 1.00f};
		break;
	case EGTAcqCue::Warning: P[N++] = {0.0, 0.05, 0.f, 0.35f}; break;
	case EGTAcqCue::None: break;
	}
	N = std::min(N, Max);
	for (int K = 0; K < N; ++K) { Out[K] = P[K]; }
	return N;
}
