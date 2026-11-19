#pragma once

// Gate 1 greybox flow: Ready -> Flying -> Ended -> (Flying again). Plain C++, header-only, no Unreal types, so it is
// tested without the editor. The full booth state machine (Wall, Choose your aircraft, Drop, Brief, Scan, Recap, attract)
// is later work; the greybox needs start, fly, end and restart, plus optional timeouts so an unattended build can recover.

#include <cstdint>

enum class EGTGreyboxPhase : uint8_t
{
	/** Aircraft at its start; waiting for the visitor (or for the ready timeout, when one is set). */
	Ready,
	Flying,
	/** The run finished (complete, locked, timed out); shows the result until the visitor confirms (after a short lockout) or
	 *  the ended timeout fires. */
	Ended
};

enum class EGTGreyboxEvent : uint8_t
{
	None,
	/** The owner should (re)start the run now. */
	StartRun
};

struct FGTGreyboxFlowConfig
{
	/** Ready waits for a confirm; if > 0 it starts by itself after this many seconds. 0 = wait forever. */
	double ReadyTimeoutSeconds = 0.0;
	/** Confirm is ignored for this long after the run ends, so a stick mash at the finish does not skip the result. */
	double EndedLockoutSeconds = 1.5;
	/** If > 0, a new run starts by itself this long after the end (an unattended booth); 0 = wait for a confirm. */
	double EndedTimeoutSeconds = 0.0;
};

class FGTGreyboxFlow
{
public:
	FGTGreyboxFlowConfig Config;

	void Reset(const FGTGreyboxFlowConfig& InConfig)
	{
		Config = InConfig;
		Reset();
	}

	/** Back to Ready (a new mission or aircraft was loaded). */
	void Reset()
	{
		Phase = EGTGreyboxPhase::Ready;
		PhaseSeconds = 0.0;
	}

	EGTGreyboxPhase GetPhase() const { return Phase; }
	double GetPhaseSeconds() const { return PhaseSeconds; }
	/** Seconds left before the Ended phase restarts by itself, or a negative number when that timeout is off. */
	double GetEndedSecondsRemaining() const
	{
		return (Phase == EGTGreyboxPhase::Ended && Config.EndedTimeoutSeconds > 0.0) ? Config.EndedTimeoutSeconds - PhaseSeconds : -1.0;
	}

	/** bConfirm: the visitor pressed the start button this frame. bRunFinished: the flight core reports the run is over. */
	EGTGreyboxEvent Tick(double DeltaSeconds, bool bConfirm, bool bRunFinished)
	{
		PhaseSeconds += DeltaSeconds > 0.0 ? DeltaSeconds : 0.0;
		switch (Phase)
		{
		case EGTGreyboxPhase::Ready:
			if (bConfirm || (Config.ReadyTimeoutSeconds > 0.0 && PhaseSeconds >= Config.ReadyTimeoutSeconds))
			{
				return Begin();
			}
			break;
		case EGTGreyboxPhase::Flying:
			if (bRunFinished)
			{
				Phase = EGTGreyboxPhase::Ended;
				PhaseSeconds = 0.0;
			}
			break;
		case EGTGreyboxPhase::Ended:
			if ((bConfirm && PhaseSeconds >= Config.EndedLockoutSeconds) || (Config.EndedTimeoutSeconds > 0.0 && PhaseSeconds >= Config.EndedTimeoutSeconds))
			{
				return Begin();
			}
			break;
		}
		return EGTGreyboxEvent::None;
	}

private:
	EGTGreyboxEvent Begin()
	{
		Phase = EGTGreyboxPhase::Flying;
		PhaseSeconds = 0.0;
		return EGTGreyboxEvent::StartRun;
	}

	EGTGreyboxPhase Phase = EGTGreyboxPhase::Ready;
	double PhaseSeconds = 0.0;
};
