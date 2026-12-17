#pragma once

// Ground Truth sound (2026-11-28, Jake: "game needs sound - background music, realistic aircraft sounds"). Engine-free logic only (plain C++20,
// tested by Source/GroundTruthTests/Test_Audio.cpp): which music bed a flow state plays, the one-shot cues read off the flow snapshot, the
// engine/wind drive curves, a WAV reader and a looping resampler. The Unreal side is Audio/GTAudioSubsystem.*; the data is
// Content/GroundTruthData/Audio/audio.json (files, gains, pitch ranges), so a sound is swapped without a code change.

#include "Flow/GTFlowSnapshot.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace GTAudio
{
	/** Music beds: calm for the menus, driving for the flight, outro for the results. */
	enum class EBed : uint8_t { None, Calm, Flight, Outro };

	/** The bed a flow state plays. The Wall is the title screen ("Press A to fly"): it plays the calm menu bed, unless bTitleIsMission (Jake, 2026-11-29): then it
	 *  plays the mission's own track, held muffled by the low-pass (MissionMuffled) until the launch opens it. */
	inline EBed BedFor(EGTFlowState S, bool bTitleIsMission = false)
	{
		switch (S)
		{
		case EGTFlowState::Wall: return bTitleIsMission ? EBed::Flight : EBed::Calm;
		case EGTFlowState::Choose:
		case EGTFlowState::Drop:
		case EGTFlowState::Brief: return EBed::Calm;
		case EGTFlowState::Launch:
		case EGTFlowState::Fly:
		case EGTFlowState::Acquire:
		case EGTFlowState::Scan: return EBed::Flight;
		case EGTFlowState::Debrief:
		case EGTFlowState::Recap: return EBed::Outro;
		}
		return EBed::None;
	}

	/** The mission track runs through a low-pass until the run starts: closed (muffled, ambient) on the title screen and through the menus and the loading dive,
	 *  sweeping open at the Launch and staying open through the flight, the results and the recap. */
	inline bool MissionMuffled(EGTFlowState S)
	{
		return S == EGTFlowState::Wall || S == EGTFlowState::Choose || S == EGTFlowState::Drop || S == EGTFlowState::Brief;
	}

	/** The engine runs from the takeoff beat until the run ends (Acquire and Scan keep it, slowed by the time dilation). */
	inline bool EngineRuns(EGTFlowState S, bool bCrashed)
	{
		return !bCrashed && (S == EGTFlowState::Launch || S == EGTFlowState::Fly || S == EGTFlowState::Acquire);
	}

	struct FRange
	{
		float Lo = 0.f;
		float Hi = 1.f;
		float At(float T) const { T = std::clamp(T, 0.f, 1.f); return Lo + (Hi - Lo) * T; }
	};

	/** 0..1 drive of an engine layer: a blend of thrust (engine load) and airspeed fraction. SpeedWeight 0 = thrust only. */
	inline float EngineDrive(float Thrust, float Speed, float SpeedWeight)
	{
		const float W = std::clamp(SpeedWeight, 0.f, 1.f);
		return std::clamp((1.f - W) * std::clamp(Thrust, 0.f, 1.f) + W * std::clamp(Speed, 0.f, 1.f), 0.f, 1.f);
	}

	/** Wind gain rises with the square of the speed fraction (air noise ~ dynamic pressure), so it is quiet at slow speed. */
	inline float WindLevel(float Speed) { const float S = std::clamp(Speed, 0.f, 1.f); return S * S; }

	/** Exponential approach with a time constant in seconds (frame-rate independent). */
	inline float Smooth(float Current, float Target, float Dt, float TauSeconds)
	{
		if (TauSeconds <= 0.f) { return Target; }
		return Current + (Target - Current) * (1.f - std::exp(-std::max(0.f, Dt) / TauSeconds));
	}

	struct FBrakeSound
	{
		float PitchScale = 1.f;
		float RushGain = 0.f;
		float RushHz = 1000.f;
	};

	inline FBrakeSound BrakeSoundFor(EGTAircraftId Id, float Amount, float SpeedRatio)
	{
		float PitchChange, Gain, Hz;
		switch (Id)
		{
		case EGTAircraftId::Lantern: PitchChange = 0.14f; Gain = 0.08f; Hz = 450.f; break;
		case EGTAircraftId::Moth: PitchChange = 0.20f; Gain = 0.05f; Hz = 1000.f; break;
		case EGTAircraftId::Wren: PitchChange = 0.10f; Gain = 0.09f; Hz = 760.f; break;
		case EGTAircraftId::Petrel: PitchChange = -0.10f; Gain = 0.18f; Hz = 1250.f; break;
		case EGTAircraftId::Halcyon: PitchChange = -0.18f; Gain = 0.32f; Hz = 2200.f; break;
		case EGTAircraftId::Nightjar: PitchChange = -0.10f; Gain = 0.42f; Hz = 950.f; break; // ANTIPODE
		default: return {};
		}
		const float Airflow = std::clamp(SpeedRatio, 0.f, 1.4f);
		return {1.f + PitchChange * Amount, Gain * Amount * Airflow * Airflow, Hz * (0.65f + 0.35f * Airflow)};
	}

	struct FBrakeEnvelope
	{
		float Step(bool bFixedWing, float Throttle, float SpeedMps, double RunSeconds, float Dt)
		{
			if (RunSeconds < LastRunSeconds) { *this = {}; }
			float Target = 0.f;
			if (bFixedWing)
			{
				Target = std::clamp((-Throttle - 0.03f) / 0.97f, 0.f, 1.f);
			}
			else
			{
				// Copter back-stick is reverse flight, not an airbrake. Listen for loss of horizontal speed in either direction.
				const double SimDt = RunSeconds - LastRunSeconds;
				if (LastRunSeconds >= 0.0 && SimDt > 0.0)
				{
					const float Decel = static_cast<float>((LastSpeedMps - SpeedMps) / SimDt);
					DecelTarget = std::clamp((Decel - 0.6f) / 5.4f, 0.f, 1.f)
						* std::clamp((LastSpeedMps - 1.f) / 5.f, 0.f, 1.f);
				}
				Target = DecelTarget;
			}
			LastSpeedMps = SpeedMps;
			LastRunSeconds = RunSeconds;
			Amount = Smooth(Amount, Target, Dt, Target > Amount ? 0.09f : 0.24f);
			return Amount;
		}

	private:
		double LastRunSeconds = -1.0;
		float LastSpeedMps = 0.f;
		float DecelTarget = 0.f;
		float Amount = 0.f;
	};

	// -----------------------------------------------------------------------------------------------------------------
	// One-shot cues read off the snapshot (edge detection, so nothing in the flow director has to call the sound code).
	// -----------------------------------------------------------------------------------------------------------------
	enum ECue : uint32_t
	{
		CueGatePass       = 1u << 0,
		CueGateBullseye   = 1u << 1,
		CueGateMiss       = 1u << 2,
		CueCrash          = 1u << 3,
		CueFinish         = 1u << 4,
		CueCountTick      = 1u << 5,
		CueCountGo        = 1u << 6,
		// [Gemini GEM-AUDIO] Phase 2 mastered ElevenLabs SFX + GPWS terrain warning cues.
		CueBoost          = 1u << 7,
		CueTerrainWarn    = 1u << 9,
		CueUiMove         = 1u << 10,
		CueUiConfirm      = 1u << 11,
		CueUiBack         = 1u << 12,
		CueUiError        = 1u << 13,
		CueDebriefTick    = 1u << 14,
		CueScanWave       = 1u << 15,
		CueDataTagPop     = 1u << 16,
		CueAcquireStart   = 1u << 17,
		CueAcquireInputOk = 1u << 18,
		CueAcquireSuccess = 1u << 19,
		CueAcquireFail    = 1u << 20,
		CueRadarBeep      = 1u << 21,
		CueLockAcquired   = 1u << 22,
		CueBreakLock      = 1u << 23,
		CueMaxBit         = CueBreakLock,
	};

	/** [Gemini GEM-AUDIO] Per-tick stimuli outside FGTFlowSnapshot (all numeric/bool fields default to 0/false). */
	struct FCueInput
	{
		float Dt = 0.f;            // real-time delta seconds (drives GPWS, radar, and debrief tick timers)
		float BoostAmount = 0.f;   // 0..1 smoothed boost intensity (rising edge > 0.15f fires CueBoost)
		bool bExtended = true;     // false in the legacy 1-arg Update(S) overload to keep existing tests exact
	};

	class FCueTracker
	{
	public:
		/** Legacy 1-arg overload: fires the original 7 flight/countdown cues (preserves existing Test_Audio.cpp assertions). */
		uint32_t Update(const FGTFlowSnapshot& S)
		{
			FCueInput Legacy;
			Legacy.bExtended = false;
			return Update(S, Legacy);
		}

		/** Returns the cues that fired since the previous call. The first call only takes the baseline (no cues). */
		uint32_t Update(const FGTFlowSnapshot& S, const FCueInput& In)
		{
			uint32_t Out = 0;
			const FGTLiveFlight& L = S.Live;
			const bool bFlyingNow = S.State == EGTFlowState::Fly && !L.bCrashed;
			if (bHave)
			{
				const bool bEntered = S.State != Prev;
				if (bEntered && S.State == EGTFlowState::Launch)
				{
					bFinished = false;
					LastCount = -1;
					bLockFired = false;
				}
				if (S.State == EGTFlowState::Fly || S.State == EGTFlowState::Launch)
				{
					if (L.GatesPassed > GatesPassed) { Out |= L.bLastGateBullseye ? CueGateBullseye : CueGatePass; }
					if (L.GatesMissed > GatesMissed) { Out |= CueGateMiss; }
				}
				if (L.bCrashed && !bCrashed) { Out |= CueCrash; }
				// Reaching the relay: the Acquire sequence begins, or the run goes straight to a completed Debrief (no acquisition).
				const bool bReached = (bEntered && S.State == EGTFlowState::Acquire)
					|| (bEntered && S.State == EGTFlowState::Debrief && S.Debrief.Outcome == EGTRunOutcome::Complete && Prev == EGTFlowState::Fly);
				if (bReached && !bFinished) { Out |= CueFinish; bFinished = true; }
				if (S.State == EGTFlowState::Launch && S.Launch.Count > 0 && S.Launch.Count != LastCount)
				{
					Out |= CueCountTick;
					LastCount = S.Launch.Count;
				}
				if (bEntered && Prev == EGTFlowState::Launch && S.State == EGTFlowState::Fly) { Out |= CueCountGo; }

				// [Gemini GEM-AUDIO] Extended cues: boost/slow, GPWS terrain pulse, radar lock/break, UI, Acquire, Scan, Debrief.
				if (In.bExtended)
				{
					const float StepDt = std::max(0.f, In.Dt);
					if (bFlyingNow)
					{
						if (In.BoostAmount > 0.15f && !bBoostWasActive)
						{
							Out |= CueBoost;
							bBoostWasActive = true;
						}
						else if (In.BoostAmount < 0.05f)
						{
							bBoostWasActive = false;
						}

						if (L.bImpactWarning)
						{
							const float Intensity = std::clamp(static_cast<float>(L.ImpactIntensity), 0.f, 1.f);
							const float Interval = 0.45f + (0.11f - 0.45f) * Intensity;
							if (!bPrevImpactWarning)
							{
								Out |= CueTerrainWarn;
								TerrainWarnTimer = 0.f;
							}
							else
							{
								TerrainWarnTimer += StepDt;
								if (TerrainWarnTimer >= Interval)
								{
									Out |= CueTerrainWarn;
									TerrainWarnTimer = 0.f;
								}
							}
						}
						else
						{
							TerrainWarnTimer = 0.f;
						}

						if (L.bFloorKnown)
						{
							if (L.bSeen)
							{
								const float LockFrac = std::clamp(static_cast<float>(L.LockFraction), 0.f, 1.f);
								const float RadarInterval = 0.60f + (0.18f - 0.60f) * LockFrac;
								if (LockFrac >= 0.999f && !bLockFired)
								{
									Out |= CueLockAcquired;
									bLockFired = true;
								}
								else if (!bPrevSeen)
								{
									if (!(Out & CueTerrainWarn)) { Out |= CueRadarBeep; }
									RadarBeepTimer = 0.f;
								}
								else
								{
									RadarBeepTimer += StepDt;
									if (RadarBeepTimer >= RadarInterval)
									{
										if (!(Out & CueTerrainWarn)) { Out |= CueRadarBeep; }
										RadarBeepTimer = 0.f;
									}
								}
							}
							else
							{
								if (bPrevSeen && PrevLockFraction > 0.15) { Out |= CueBreakLock; }
								RadarBeepTimer = 0.f;
							}
						}
						else
						{
							RadarBeepTimer = 0.f;
						}
					}
					else
					{
						bBoostWasActive = false;
						TerrainWarnTimer = 0.f;
						RadarBeepTimer = 0.f;
						if (bEntered && Prev == EGTFlowState::Fly && S.State == EGTFlowState::Debrief
							&& S.Debrief.Outcome == EGTRunOutcome::Locked && !bLockFired)
						{
							Out |= CueLockAcquired;
							bLockFired = true;
						}
					}

					if (bEntered)
					{
						const bool bConfirmTransition =
							(Prev == EGTFlowState::Wall && (S.State == EGTFlowState::Choose || S.State == EGTFlowState::Drop))
							|| (Prev == EGTFlowState::Choose && S.State == EGTFlowState::Drop)
							|| (Prev == EGTFlowState::Brief && S.State == EGTFlowState::Launch)
							|| (Prev == EGTFlowState::Debrief && (S.State == EGTFlowState::Recap || S.State == EGTFlowState::Brief))
							|| (Prev == EGTFlowState::Recap && S.State == EGTFlowState::Wall)
							// ARCADE (no Recap: the Debrief's own button ends the session and returns to the Wall): the click is for the press only. The unattended ways back,
							// the walk-away at the end of its countdown and the attract demo's Debrief, make no sound (the Wall is silent in the arcade).
							|| (Prev == EGTFlowState::Debrief && S.State == EGTFlowState::Wall && !bPrevAttractDemo && !bPrevWalkAwayDue);
						const bool bBackTransition =
							(Prev == EGTFlowState::Choose && S.State == EGTFlowState::Wall)
							|| (Prev == EGTFlowState::Brief && S.State == EGTFlowState::Choose);
						const bool bLoadError = (Prev == EGTFlowState::Drop && S.State == EGTFlowState::Wall);
						if (bConfirmTransition) { Out |= CueUiConfirm; }
						if (bBackTransition) { Out |= CueUiBack; }
						if (bLoadError) { Out |= CueUiError; }
					}

					if (S.State == EGTFlowState::Choose && Prev == EGTFlowState::Choose)
					{
						const bool bPinMoved = S.Globe.CursorPin >= 0 && S.Globe.CursorPin != PrevCursorPin;
						const bool bCardMoved = S.SelectedIndex != PrevSelectedIndex;
						if (bPinMoved || bCardMoved) { Out |= CueUiMove; }
						if (S.Globe.LockedShakeAgeSeconds >= 0.0
							&& (PrevLockedShakeAge < 0.0 || S.Globe.LockedShakeAgeSeconds < PrevLockedShakeAge))
						{
							Out |= CueUiError;
						}
					}

					if (S.State == EGTFlowState::Debrief && Prev == EGTFlowState::Debrief)
					{
						const bool bInitialChanged = S.Debrief.InitialsCursor != PrevInitialsCursor
							|| S.Debrief.Initials[0] != PrevInitials[0]
							|| S.Debrief.Initials[1] != PrevInitials[1]
							|| S.Debrief.Initials[2] != PrevInitials[2];
						const bool bReplayChanged = S.Debrief.ReplayRate != PrevReplayRate
							|| S.Debrief.bReplayPlaying != bPrevReplayPlaying;
						if (bInitialChanged || bReplayChanged) { Out |= CueUiMove; }
					}

					if (S.State == EGTFlowState::Acquire)
					{
						if (bEntered)
						{
							Out |= CueAcquireStart;
						}
						else
						{
							const bool bInputOk = S.Acquisition.Entered > PrevAcqEntered;
							const bool bWrongPress = S.Acquisition.Attempted > PrevAcqAttempted && !bInputOk;
							if (bInputOk) { Out |= CueAcquireInputOk; }
							if (bWrongPress) { Out |= CueAcquireFail; }
							if (S.Acquisition.bFinished && !bPrevAcqFinished)
							{
								if (S.Acquisition.bFullSuccess) { Out |= CueAcquireSuccess; }
								else if (!bWrongPress) { Out |= CueAcquireFail; }
							}
						}
					}

					if (S.State == EGTFlowState::Scan)
					{
						if (bEntered)
						{
							Out |= CueScanWave;
						}
						else
						{
							const bool bStructRead = S.Scan.StructuresRead > PrevStructuresRead;
							const bool bPickedNow = S.Scan.bPicked && !bPrevScanPicked;
							const bool bCompMoved = S.Scan.ComponentIndex >= 0 && S.Scan.ComponentIndex != PrevScanComponent;
							if (bStructRead || bPickedNow || bCompMoved) { Out |= CueDataTagPop; }
						}
					}

					if (S.State == EGTFlowState::Debrief)
					{
						if (bEntered)
						{
							const bool bHasScore = S.Debrief.ScorePoints > 0
								|| S.Debrief.bScore
								|| S.Debrief.Outcome == EGTRunOutcome::Complete;
							if (bHasScore)
							{
								Out |= CueDebriefTick;
								DebriefTicksLeft = 5;
								DebriefTickTimer = 0.f;
							}
							else
							{
								DebriefTicksLeft = 0;
								DebriefTickTimer = 0.f;
							}
						}
						else if (DebriefTicksLeft > 0)
						{
							DebriefTickTimer += StepDt;
							if (DebriefTickTimer >= 0.10f)
							{
								DebriefTickTimer = 0.f;
								--DebriefTicksLeft;
								Out |= CueDebriefTick;
							}
						}
					}
					else
					{
						DebriefTicksLeft = 0;
						DebriefTickTimer = 0.f;
					}
				}
			}

			bHave = true;
			Prev = S.State;
			GatesPassed = L.GatesPassed;
			GatesMissed = L.GatesMissed;
			bCrashed = L.bCrashed;
			bPrevImpactWarning = bFlyingNow && L.bImpactWarning;
			bPrevSeen = bFlyingNow && L.bFloorKnown && L.bSeen;
			PrevLockFraction = bFlyingNow && L.bFloorKnown ? L.LockFraction : 0.0;
			PrevSelectedIndex = S.SelectedIndex;
			PrevCursorPin = S.Globe.CursorPin;
			PrevLockedShakeAge = S.Globe.LockedShakeAgeSeconds;
			PrevInitialsCursor = S.Debrief.InitialsCursor;
			PrevInitials[0] = S.Debrief.Initials[0];
			PrevInitials[1] = S.Debrief.Initials[1];
			PrevInitials[2] = S.Debrief.Initials[2];
			PrevReplayRate = S.Debrief.ReplayRate;
			bPrevReplayPlaying = S.Debrief.bReplayPlaying;
			PrevAcqEntered = S.Acquisition.Entered;
			PrevAcqAttempted = S.Acquisition.Attempted;
			bPrevAcqFinished = S.Acquisition.bFinished;
			PrevStructuresRead = S.Scan.StructuresRead;
			bPrevScanPicked = S.Scan.bPicked;
			PrevScanComponent = S.Scan.ComponentIndex;
			bPrevAttractDemo = S.bAttractDemo;
			bPrevWalkAwayDue = S.PostMissionReturnSecondsRemaining >= 0.0 && S.PostMissionReturnSecondsRemaining <= 0.5;
			return Out;
		}

	private:
		bool bHave = false;
		EGTFlowState Prev = EGTFlowState::Wall;
		int GatesPassed = 0;
		int GatesMissed = 0;
		bool bCrashed = false;
		bool bFinished = false;
		int LastCount = -1;

		// [Gemini GEM-AUDIO] Extended cue edge/timer tracking.
		bool bBoostWasActive = false;
		bool bPrevImpactWarning = false;
		float TerrainWarnTimer = 0.f;
		bool bPrevSeen = false;
		double PrevLockFraction = 0.0;
		float RadarBeepTimer = 0.f;
		bool bLockFired = false;
		int PrevSelectedIndex = 0;
		int PrevCursorPin = -1;
		double PrevLockedShakeAge = -1.0;
		int PrevInitialsCursor = 0;
		char PrevInitials[3] = {'A', 'A', 'A'};
		int PrevReplayRate = 1;
		bool bPrevReplayPlaying = true;
		int PrevAcqEntered = 0;
		int PrevAcqAttempted = 0;
		bool bPrevAcqFinished = false;
		int PrevStructuresRead = 0;
		bool bPrevScanPicked = false;
		int PrevScanComponent = -1;
		int DebriefTicksLeft = 0;
		float DebriefTickTimer = 0.f;
		bool bPrevAttractDemo = false;   // ARCADE: the snapshot before this one was the idle attract demo, or the last half second of the walk-away countdown
		bool bPrevWalkAwayDue = false;
	};

	// -----------------------------------------------------------------------------------------------------------------
	// WAV (RIFF) reader: PCM 16/24-bit and IEEE float 32-bit, any rate, 1 or 2 channels. Interleaved 16-bit samples out.
	// -----------------------------------------------------------------------------------------------------------------
	struct FPcm
	{
		int Channels = 0;
		int SampleRate = 0;
		/** Loop seam blend in frames of this file: the tail is crossfaded into the head over this many frames and the loop resumes after them (the head
		 *  then plays once, as an intro). 0 = the short default, a click guard for a loop that is already seamless. Music that is not a loop sets seconds. */
		int LoopFade = 0;
		std::vector<int16_t> Samples;   // interleaved 16-bit (half the memory of float: music beds are long)
		int Frames() const { return Channels > 0 ? static_cast<int>(Samples.size() / static_cast<size_t>(Channels)) : 0; }
	};

	inline bool ParseWav(const uint8_t* Data, size_t Size, FPcm& Out)
	{
		auto U16 = [&](size_t O) { return static_cast<uint32_t>(Data[O]) | (static_cast<uint32_t>(Data[O + 1]) << 8); };
		auto U32 = [&](size_t O) { return U16(O) | (U16(O + 2) << 16); };
		Out = FPcm();
		if (!Data || Size < 12 || std::memcmp(Data, "RIFF", 4) != 0 || std::memcmp(Data + 8, "WAVE", 4) != 0) { return false; }
		int Format = 0, Bits = 0;
		size_t Pos = 12;
		while (Pos + 8 <= Size)
		{
			const uint32_t Len = U32(Pos + 4);
			const size_t Body = Pos + 8;
			if (Body + Len > Size && std::memcmp(Data + Pos, "data", 4) != 0) { return false; }
			if (std::memcmp(Data + Pos, "fmt ", 4) == 0 && Len >= 16)
			{
				Format = static_cast<int>(U16(Body));
				Out.Channels = static_cast<int>(U16(Body + 2));
				Out.SampleRate = static_cast<int>(U32(Body + 4));
				Bits = static_cast<int>(U16(Body + 14));
				if (Format == 0xFFFE && Len >= 26) { Format = static_cast<int>(U16(Body + 24)); }   // WAVE_FORMAT_EXTENSIBLE: sub-format GUID starts with the tag
			}
			else if (std::memcmp(Data + Pos, "data", 4) == 0)
			{
				if (Out.Channels < 1 || Out.Channels > 2 || Out.SampleRate < 8000) { return false; }
				const size_t Avail = std::min<size_t>(Len, Size - Body);
				const int Bytes = Bits / 8;
				if (!((Format == 1 && (Bits == 16 || Bits == 24)) || (Format == 3 && Bits == 32))) { return false; }
				const size_t N = Avail / static_cast<size_t>(Bytes);
				Out.Samples.resize(N - N % static_cast<size_t>(Out.Channels));
				for (size_t I = 0; I < Out.Samples.size(); ++I)
				{
					const uint8_t* P = Data + Body + I * static_cast<size_t>(Bytes);
					if (Bits == 16 && Format == 1) { Out.Samples[I] = static_cast<int16_t>(P[0] | (P[1] << 8)); continue; }   // lossless copy
					float V = 0.f;
					if (Format == 3) { uint32_t Raw = static_cast<uint32_t>(P[0]) | (static_cast<uint32_t>(P[1]) << 8) | (static_cast<uint32_t>(P[2]) << 16) | (static_cast<uint32_t>(P[3]) << 24); std::memcpy(&V, &Raw, 4); }
					else { int32_t S = (P[0] << 8) | (P[1] << 16) | (P[2] << 24); V = static_cast<float>(S >> 8) / 8388608.f; }
					Out.Samples[I] = static_cast<int16_t>(std::lround((std::isfinite(V) ? std::clamp(V, -1.f, 1.f) : 0.f) * 32767.f));
				}
				return !Out.Samples.empty();
			}
			Pos = Body + Len + (Len & 1u);
		}
		return false;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Looping (or one-shot) player with a variable playback rate, linear interpolation. Not thread-safe: one owner.
	// -----------------------------------------------------------------------------------------------------------------
	class FLoopPlayer
	{
	public:
		/** Pcm must outlive the player. bLoop false: plays once, then writes silence. A short crossfade hides a loop seam click. */
		void Init(const FPcm* InPcm, bool bInLoop) { Pcm = InPcm; bLoop = bInLoop; Pos = 0.0; bDone = false; }
		bool IsDone() const { return bDone; }
		/** Writes Frames frames of Pcm->Channels interleaved floats; Rate 1 = as recorded. Returns frames written with sound. */
		int Render(float* Out, int Frames, double Rate)
		{
			const int C = Pcm ? Pcm->Channels : 1;
			std::fill(Out, Out + static_cast<size_t>(Frames) * static_cast<size_t>(C), 0.f);
			if (!Pcm || Pcm->Frames() < 2 || bDone) { return 0; }
			const int N = Pcm->Frames();
			const int16_t* S = Pcm->Samples.data();
			constexpr float K = 1.f / 32768.f;
			Rate = std::clamp(Rate, 0.05, 4.0);
			const int Fade = std::min(Pcm->LoopFade > 0 ? Pcm->LoopFade : 256, N / 4);   // loop seam crossfade (frames)
			for (int F = 0; F < Frames; ++F)
			{
				if (Pos >= N)
				{
					if (!bLoop) { bDone = true; return F; }
					// The tail was blended into frames [0, Fade), so the loop resumes at Fade: the seam is continuous.
					Pos = Fade + std::fmod(Pos - N, static_cast<double>(std::max(1, N - Fade)));
				}
				const int I0 = static_cast<int>(Pos);
				const float T = static_cast<float>(Pos - I0);
				const int I1 = I0 + 1 < N ? I0 + 1 : (bLoop ? 0 : I0);
				// Blend the last Fade frames toward the start so the wrap is continuous. Equal power: the tail and the head are different music, so their
				// powers add (a straight linear blend dips 3 dB in the middle, which a seam of several seconds would let you hear).
				float WTail = 1.f, WHead = 0.f;
				if (bLoop && I0 >= N - Fade)
				{
					const float Theta = 1.5707964f * static_cast<float>(I0 - (N - Fade)) / static_cast<float>(Fade);
					WTail = std::cos(Theta);
					WHead = std::sin(Theta);
				}
				for (int Ch = 0; Ch < C; ++Ch)
				{
					const float A = S[I0 * C + Ch] * K;
					float V = A + (S[I1 * C + Ch] * K - A) * T;
					if (WHead > 0.f) { V = V * WTail + S[(I0 - (N - Fade)) * C + Ch] * K * WHead; }
					Out[F * C + Ch] = V;
				}
				Pos += Rate;
			}
			return Frames;
		}

	private:
		const FPcm* Pcm = nullptr;
		bool bLoop = true;
		bool bDone = false;
		double Pos = 0.0;
	};

	// -----------------------------------------------------------------------------------------------------------------
	// Low-pass for the music (Jake, 2026-11-29): the mission track is held muffled on the title screen and sweeps open at the launch.
	// -----------------------------------------------------------------------------------------------------------------

	/** Stereo low-pass: two cascaded 2-pole Butterworth sections (24 dB per octave, -6 dB at the cutoff, no resonance), in the zero-delay-feedback form
	 *  (a trapezoidal state-variable filter), which stays stable and click-free when the cutoff moves every few samples. One owner (the audio thread). */
	class FStereoLowPass
	{
	public:
		struct FCoeffs { float A1 = 0.f, A2 = 0.f, A3 = 0.f; };

		/** Coefficients for a cutoff in Hz at a sample rate. The cutoff is kept between 20 Hz and 0.49 x the rate, where tan() is still well behaved. */
		static FCoeffs Prepare(float Hz, int SampleRate)
		{
			const float Rate = static_cast<float>(std::max(1, SampleRate));
			const float G = std::tan(3.14159265f * std::clamp(Hz, 20.f, 0.49f * Rate) / Rate);
			constexpr float Damping = 1.41421356f;   // 1/Q for Q = 1/sqrt(2)
			FCoeffs Co;
			Co.A1 = 1.f / (1.f + G * (G + Damping));
			Co.A2 = G * Co.A1;
			Co.A3 = G * Co.A2;
			return Co;
		}

		void Reset() { for (FSection& Sec : Sections) { Sec = FSection(); } }

		void Process(float& Left, float& Right, const FCoeffs& Co)
		{
			Left = Run(Sections[1], Run(Sections[0], Left, Co), Co);
			Right = Run(Sections[3], Run(Sections[2], Right, Co), Co);
		}

	private:
		struct FSection { float Ic1 = 0.f, Ic2 = 0.f; };

		static float Flush(float V) { return std::abs(V) < 1e-20f ? 0.f : V; }   // no denormals in a silent passage

		static float Run(FSection& Sec, float In, const FCoeffs& Co)
		{
			const float V3 = In - Sec.Ic2;
			const float V1 = Co.A1 * Sec.Ic1 + Co.A2 * V3;
			const float V2 = Sec.Ic2 + Co.A2 * Sec.Ic1 + Co.A3 * V3;
			Sec.Ic1 = Flush(2.f * V1 - Sec.Ic1);
			Sec.Ic2 = Flush(2.f * V2 - Sec.Ic2);
			return V2;
		}

		FSection Sections[4];
	};

	/** The muffle/open sweep of the mission track. A 0..1 progress moves toward its target at a fixed rate (so a reversal halfway is continuous), is shaped by
	 *  a smoothstep (gentle start and end), and maps onto a cutoff on a log-frequency axis (each octave takes the same time). Starts closed. CutoffHz() is 0
	 *  once fully open, meaning no filter at all (bit-exact), so a track pays nothing for it after the sweep. */
	class FLowPassSweep
	{
	public:
		void Configure(float InClosedHz, float InOpenHz, float InOpenSeconds, float InCloseSeconds)
		{
			ClosedHz = std::max(20.f, InClosedHz);
			OpenHz = std::max(ClosedHz, InOpenHz);
			OpenSeconds = std::max(0.f, InOpenSeconds);
			CloseSeconds = std::max(0.f, InCloseSeconds);
		}

		void SetTarget(bool bOpen) { bTargetOpen = bOpen; }
		/** Jumps to fully open or fully closed with no sweep (use while the track is silent). */
		void Snap(bool bOpen) { bTargetOpen = bOpen; Progress = bOpen ? 1.f : 0.f; }

		void Tick(float Dt)
		{
			const float Seconds = bTargetOpen ? OpenSeconds : CloseSeconds;
			const float Step = Seconds > 0.f ? std::max(0.f, Dt) / Seconds : 1.f;
			Progress = std::clamp(Progress + (bTargetOpen ? Step : -Step), 0.f, 1.f);
		}

		bool IsClosed() const { return Progress <= 0.f; }
		bool IsOpen() const { return Progress >= 0.999f; }
		float Openness() const { return Progress * Progress * (3.f - 2.f * Progress); }
		float CutoffHz() const { return IsOpen() ? 0.f : ClosedHz * std::pow(OpenHz / ClosedHz, Openness()); }

	private:
		float ClosedHz = 800.f;
		float OpenHz = 22000.f;
		float OpenSeconds = 3.5f;
		float CloseSeconds = 1.5f;
		float Progress = 0.f;
		bool bTargetOpen = false;
	};

	/** One tick of the mission track's low-pass as the flow drives it (the audio subsystem calls this every frame). The sweep is closed through the title and the
	 *  menus and opens at the Launch. While the mission track is silent and not about to play (FlightLevel is its crossfade level, 0..1) the sweep parks closed, so
	 *  every entrance starts muffled: the title after a run, the launch. Returns the cutoff in Hz for the mixer slot (0 = fully open, no filter). */
	inline float MissionLowPassTick(FLowPassSweep& Sweep, EGTFlowState State, EBed Bed, float FlightLevel, float Dt)
	{
		Sweep.SetTarget(!MissionMuffled(State));
		if (Bed != EBed::Flight && FlightLevel < 0.01f) { Sweep.Snap(false); }
		else { Sweep.Tick(Dt); }
		return Sweep.CutoffHz();
	}

	/** The gain to hand the mixer for a bed. A bed's level only ever approaches zero, and the mixer rewinds a slot only at exactly zero, so below -60 dB, while another bed
	 *  plays, this returns exactly 0: the track is then parked at its beginning, and every entrance (the title, the launch) starts from its intro instead of wherever the
	 *  track had run on to in the background. */
	inline float ParkedGain(float Level, bool bPlaying, float Gain)
	{
		return (!bPlaying && Level < 0.001f) ? 0.f : Level * Gain;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Stereo mixer: fixed loop slots (music beds, engine layers, wind) with per-buffer gain ramps, plus one-shot voices.
	// One owner (the audio render thread); the Unreal wrapper hands it parameters under a lock once per buffer.
	// -----------------------------------------------------------------------------------------------------------------
	using FPcmPtr = std::shared_ptr<const FPcm>;

	class FMixer
	{
	public:
		static constexpr int kLoops = 12;
		static constexpr int kShots = 8;

		/** Pitch 1 = as recorded (the source rate is resampled to the output rate). A slot whose gain has faded to zero rewinds to the start.
		 *  CutoffHz > 0 runs the slot through the low-pass at that cutoff (it glides from the previous call's value across the buffer); 0 = no filter, bit-exact. */
		void SetLoop(int Slot, const FPcmPtr& Pcm, float Gain, float Pitch, float CutoffHz = 0.f)
		{
			if (Slot < 0 || Slot >= kLoops) { return; }
			FLoop& L = Loops[Slot];
			L.CutoffTarget = std::max(0.f, CutoffHz);
			if (L.Pcm != Pcm) { L.Pcm = Pcm; L.Player.Init(Pcm.get(), true); L.Gain = 0.f; L.Cutoff = L.CutoffTarget; L.Filter.Reset(); }
			L.Target = std::max(0.f, Gain);
			L.Pitch = std::clamp(Pitch, 0.25f, 4.f);
		}
		/** Plays a one-shot; steals the oldest voice when all are busy. */
		void Trigger(const FPcmPtr& Pcm, float Gain, float Pitch)
		{
			if (!Pcm || Pcm->Frames() < 2) { return; }
			FShot& S = Shots[NextShot];
			NextShot = (NextShot + 1) % kShots;
			S.Pcm = Pcm;
			S.Player.Init(Pcm.get(), false);
			S.Gain = std::max(0.f, Gain);
			S.Pitch = std::clamp(Pitch, 0.25f, 4.f);
		}
		int ActiveShots() const { int N = 0; for (const FShot& S : Shots) { N += S.Pcm ? 1 : 0; } return N; }
		/** Writes Frames interleaved stereo floats at OutRate, clipped to [-1, 1]. */
		void Render(float* Out, int Frames, int OutRate)
		{
			std::fill(Out, Out + static_cast<size_t>(Frames) * 2, 0.f);
			if (Frames <= 0 || OutRate <= 0) { return; }
			for (FLoop& L : Loops)
			{
				if (!L.Pcm) { continue; }
				if (L.Gain <= 0.f && L.Target <= 0.f) { L.Player.Init(L.Pcm.get(), true); L.Filter.Reset(); L.Cutoff = L.CutoffTarget; continue; }   // silent: rewind, no work
				Mix(L.Player, *L.Pcm, L.Pitch, L.Gain, L.Target, Out, Frames, OutRate, &L.Filter, L.Cutoff, L.CutoffTarget);
				L.Gain = L.Target;
				L.Cutoff = L.CutoffTarget;
			}
			for (FShot& S : Shots)
			{
				if (!S.Pcm) { continue; }
				Mix(S.Player, *S.Pcm, S.Pitch, S.Gain, S.Gain, Out, Frames, OutRate);
				if (S.Player.IsDone()) { S.Pcm.reset(); }
			}
			for (int I = 0; I < Frames * 2; ++I) { Out[I] = std::clamp(Out[I], -1.f, 1.f); }
		}

	private:
		struct FLoop
		{
			FPcmPtr Pcm; FLoopPlayer Player; float Gain = 0.f, Target = 0.f, Pitch = 1.f;
			FStereoLowPass Filter; float Cutoff = 0.f, CutoffTarget = 0.f;   // low-pass (0 = none); Cutoff is where the last buffer ended
		};
		struct FShot { FPcmPtr Pcm; FLoopPlayer Player; float Gain = 0.f, Pitch = 1.f; };

		static constexpr int kFilterBlock = 32;   // the low-pass coefficients are refreshed every 32 frames; the cutoff glides (log-linear) across the buffer

		/** Filter null (a one-shot) or both cutoffs 0 = no filtering. A cutoff of 0 at one end of the buffer means fully open there (the glide to or from a bypassed slot). */
		void Mix(FLoopPlayer& P, const FPcm& Pcm, float Pitch, float G0, float G1, float* Out, int Frames, int OutRate,
			FStereoLowPass* Filter = nullptr, float Hz0 = 0.f, float Hz1 = 0.f)
		{
			const int C = Pcm.Channels;
			Scratch.resize(static_cast<size_t>(Frames) * static_cast<size_t>(C));
			const int N = P.Render(Scratch.data(), Frames, static_cast<double>(Pitch) * Pcm.SampleRate / OutRate);
			const float Step = (G1 - G0) / static_cast<float>(Frames);
			const bool bFilter = Filter && (Hz0 > 0.f || Hz1 > 0.f);
			if (Filter && !bFilter) { Filter->Reset(); }
			const float OpenHz = 0.49f * static_cast<float>(OutRate);
			const float LogFrom = std::log(Hz0 > 0.f ? Hz0 : OpenHz);
			const float LogTo = std::log(Hz1 > 0.f ? Hz1 : OpenHz);
			FStereoLowPass::FCoeffs Co;
			for (int F = 0; F < N; ++F)
			{
				const float G = G0 + Step * static_cast<float>(F);   // linear ramp across the buffer: no zipper noise
				float L = Scratch[static_cast<size_t>(F) * C];
				float R = C > 1 ? Scratch[static_cast<size_t>(F) * C + 1] : L;
				if (bFilter)
				{
					if ((F & (kFilterBlock - 1)) == 0)
					{
						const float T = (static_cast<float>(F) + 0.5f * static_cast<float>(kFilterBlock)) / static_cast<float>(Frames);
						Co = FStereoLowPass::Prepare(std::exp(LogFrom + (LogTo - LogFrom) * T), OutRate);
					}
					Filter->Process(L, R, Co);
				}
				Out[F * 2] += L * G;
				Out[F * 2 + 1] += R * G;
			}
		}

		FLoop Loops[kLoops];
		FShot Shots[kShots];
		int NextShot = 0;
		std::vector<float> Scratch;
	};
}
