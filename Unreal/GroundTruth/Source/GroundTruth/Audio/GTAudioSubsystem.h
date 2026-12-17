#pragma once

// Ground Truth sound (2026-11-28): music by flow state, engine layers per aircraft, wind, and one-shot cues read off the flow snapshot.
// A world subsystem that only reads AGTFlowDirector::GetSnapshot() and the player pawn, so the director needs no sound calls.
// Data: Content/GroundTruthData/Audio/audio.json (staged as loose files with the rest of GroundTruthData, so nothing string-loaded can be
// left out of the cook). WAVs are read at world start; a missing file falls back to the procedural synth (engine, wind, cues) or to
// silence (music). Logic is in GTAudioLogic.h (tested in GroundTruthTests/Test_Audio.cpp).
//
// Settings: gt.Audio.Master, gt.Audio.Music, gt.Audio.SFX (0..1); -GTNoAudio on the command line turns the whole thing off
// (including the acquisition synth, through GTFlightAudio::GetVolumeSetting).

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Sound/SoundWaveProcedural.h"
#include "Audio/GTAudioLogic.h"
#include <string>
#include "GTAudioSubsystem.generated.h"

class UAudioComponent;
class UGTFlightSynthWave;
class AGTFlowDirector;

namespace GTAudioSettings
{
	GROUNDTRUTH_API bool IsDisabled();   // -GTNoAudio
	GROUNDTRUTH_API float Master();
	GROUNDTRUTH_API float Music();
	GROUNDTRUTH_API float Sfx();
}

/** 48 kHz stereo procedural wave around GTAudio::FMixer. The game thread posts loop targets and one-shots; the render thread mixes. */
UCLASS(Transient)
class GROUNDTRUTH_API UGTAudioMixWave : public USoundWaveProcedural
{
	GENERATED_BODY()

public:
	static constexpr int32 OutRate = 48000;
	// [Gemini GEM-AUDIO] Public batch structs so UGTAudioSubsystem commits all loops + shots under one lock per frame.
	struct FLoopTarget { GTAudio::FPcmPtr Pcm; float Gain = 0.f; float Pitch = 1.f; float CutoffHz = 0.f; };
	struct FShotReq { GTAudio::FPcmPtr Pcm; float Gain = 1.f; float Pitch = 1.f; };

	UGTAudioMixWave(const FObjectInitializer& ObjectInitializer);

	/** InCutoffHz > 0 runs the slot through the music low-pass (see GTAudioLogic.h); 0 = no filter. */
	void SetLoop(int32 Slot, const GTAudio::FPcmPtr& Pcm, float Gain, float InPitch, float InCutoffHz = 0.f);
	void Trigger(const GTAudio::FPcmPtr& Pcm, float Gain, float InPitch);
	/** [Gemini GEM-AUDIO] Coalesces all loop targets and pending one-shot cues into a single lock acquisition per tick. */
	void CommitFrame(const FLoopTarget (&InLoops)[GTAudio::FMixer::kLoops], TArray<FShotReq>& InOutShots);

	virtual int32 OnGeneratePCMAudio(TArray<uint8>& OutAudio, int32 NumSamples) override;
	virtual Audio::EAudioMixerStreamDataFormat::Type GetGeneratedPCMDataFormat() const override { return Audio::EAudioMixerStreamDataFormat::Float; }

private:
	FCriticalSection Lock;
	FLoopTarget Pending[GTAudio::FMixer::kLoops];
	TArray<FShotReq> PendingShots;

	/** Render thread only. */
	GTAudio::FMixer Mixer;
	TArray<FShotReq> RenderShots;
};

UCLASS()
class GROUNDTRUTH_API UGTAudioSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	struct FLayer { GTAudio::FPcmPtr Pcm; GTAudio::FRange Gain{0.f, 1.f}; GTAudio::FRange Pitch{1.f, 1.f}; float SpeedWeight = 0.f; };
	struct FEngine { TArray<FLayer> Layers; uint8 SynthKind = 0; };
	struct FCue { GTAudio::FPcmPtr Pcm; float Gain = 1.f; float Pitch = 1.f; };

	void LoadConfig();
	/** LoopFadeSeconds > 0: the loop seam blend for a track that is not a seamless loop (0 = the short default). */
	GTAudio::FPcmPtr LoadWav(const FString& RelPath, float LoopFadeSeconds = 0.f);
	void PlayCues(uint32 Fired, const FGTFlowSnapshot& S);

	UPROPERTY(Transient) TObjectPtr<UGTAudioMixWave> MixWave;
	UPROPERTY(Transient) TObjectPtr<UAudioComponent> MixComponent;
	UPROPERTY(Transient) TObjectPtr<UGTFlightSynthWave> SynthWave;
	UPROPERTY(Transient) TObjectPtr<UAudioComponent> SynthComponent;
	/** ARCADE Versus: pilot 2's engine (and afterburner) on its own synth voice, a little quieter than pilot 1's. */
	UPROPERTY(Transient) TObjectPtr<UGTFlightSynthWave> RivalSynthWave;
	UPROPERTY(Transient) TObjectPtr<UAudioComponent> RivalSynthComponent;
	float RivalLevel = 0.f;

	TWeakObjectPtr<AGTFlowDirector> Director;
	GTAudio::FCueTracker Cues;
	bool bActive = false;

	// audio.json
	GTAudio::FPcmPtr Beds[4];          // indexed by GTAudio::EBed
	float BedGain[4] = {0.f, 0.6f, 0.45f, 0.6f};
	float CrossfadeSeconds = 2.5f;
	struct FBed { GTAudio::FPcmPtr Pcm; float Gain = 0.45f; };
	TMap<FString, FBed> MissionBeds;   // music.missions: action track by mission id or aircraft name (upper case); else the "flight" bed
	FBed FlightNow;                    // the action track picked for the current mission (swapped only while the flight bed is silent)
	// ARCADE Free Fly place music (Arcade/GTArcadeFreeFlyMusic.h): the chosen place's track is decoded on a worker thread once the Drop begins, then replaces the mission track.
	FString FreeFlyWantedPlace;        // the place whose track is wanted now (empty outside Free Fly)
	FString FreeFlyLoadingPlace;       // the place a decode is running for
	FString FreeFlyReadyPlace;         // the place FreeFlyBed holds
	FBed FreeFlyBed;
	TFuture<GTAudio::FPcmPtr> FreeFlyFuture;
	// Title screen and launch (2026-11-29): music.title "mission" (default) = the Wall plays the mission track, muffled by this low-pass, which sweeps open at the
	// Launch; "menu" = the Wall plays the calm menu bed and only the entrance into the flight is filtered. music.lowpass sets the cutoffs and times.
	bool bTitleIsMission = true;
	GTAudio::FLowPassSweep MissionSweep;
	EGTFlowState LoggedState = EGTFlowState::Recap;
	GTAudio::EBed LoggedBed = GTAudio::EBed::None;   // to log a line only when the state or its bed changes
	TMap<FString, FEngine> Engines;    // by aircraft name ("PETREL")
	GTAudio::FPcmPtr WindPcm;
	float WindGain = 0.5f;
	GTAudio::FRange WindPitch{0.85f, 1.3f};
	float SmoothSeconds = 0.25f;
	TMap<uint32, FCue> CueFiles;       // by GTAudio::ECue bit
	TMap<FString, GTAudio::FPcmPtr> Loaded;

	// Smoothed state
	float BedLevel[4] = {0.f, 0.f, 0.f, 0.f};
	float EngineLevel = 0.f;
	float Drive = 0.f;
	float SpeedLevel = 0.f;
	GTAudio::FBrakeEnvelope BrakeEnvelope;
	float LastMaster = -1.f;
	float LastSynthVolume = -1.f;

	// [Gemini GEM-AUDIO] Per-frame batch buffer (single lock) and UTF-8 -> uppercase FString caches (zero allocs per tick).
	UGTAudioMixWave::FLoopTarget FrameLoops[GTAudio::FMixer::kLoops];
	TArray<UGTAudioMixWave::FShotReq> FrameShots;
	std::string CachedAircraftUtf8;
	FString CachedAircraftUpper;
	uint8 CachedDefaultSynth = 0;
	/** ANTIPODE hypersonic one-shots already played (GTGreyboxPawn::GetHyper counters). */
	uint32 HyperBoomSeen = 0;
	uint32 HyperModeSeen = 0;
	bool bHyperSeen = false;
	std::string CachedMissionIdUtf8;
	FString CachedMissionIdUpper;
	int32 DebriefTickStep = 0;
	bool bUnlockCueSeen = false;   // the NEW AIRCRAFT UNLOCKED banner's cue has played for this result
};
