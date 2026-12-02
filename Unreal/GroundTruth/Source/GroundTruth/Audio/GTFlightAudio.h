#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundWaveProcedural.h"
#include "Audio/GTFlightSynth.h"
#include "GTFlightAudio.generated.h"

class UAudioComponent;

namespace GTFlightAudio
{
	/** gt.Flight.Volume (0..1, default 1). Set to 0 to mute the flight game for captures. */
	GROUNDTRUTH_API float GetVolumeSetting();
}

/**
 * Procedural 48 kHz mono float sound wave driven by GTFlightAudio::FSynth. The game thread queues cues and the
 * engine state; the audio render thread applies them at the start of each buffer, so no audio asset is required.
 */
UCLASS(Transient)
class GROUNDTRUTH_API UGTFlightSynthWave : public USoundWaveProcedural
{
	GENERATED_BODY()

public:
	UGTFlightSynthWave(const FObjectInitializer& ObjectInitializer);

	void QueueCue(GTFlightAudio::ECue Cue, float Pitch = 1.f);
	void SetEngine(const GTFlightAudio::FEngineState& State);
	/** Silences every voice and the engine at the next buffer. */
	void ResetSynth();

	virtual int32 OnGeneratePCMAudio(TArray<uint8>& OutAudio, int32 NumSamples) override;
	virtual Audio::EAudioMixerStreamDataFormat::Type GetGeneratedPCMDataFormat() const override;

private:
	struct FPendingCue
	{
		GTFlightAudio::ECue Cue = GTFlightAudio::ECue::MenuMove;
		float Pitch = 1.f;
	};

	FCriticalSection PendingLock;
	TArray<FPendingCue> PendingCues;
	GTFlightAudio::FEngineState PendingEngine;
	bool bResetPending = false;
	uint32 ResetSeed = 1;

	/** Audio render thread only. */
	GTFlightAudio::FSynth Synth;
	TArray<FPendingCue> RenderCues;
};

/** Owns the flight game's single procedural voice. Not a UObject: the owning app holds the UPROPERTY references. */
struct GROUNDTRUTH_API FGTFlightAudio
{
	/** Creates the wave/component on first use and starts playback. Safe when audio is disabled (-nosound). */
	static void Start(UObject* Owner, TObjectPtr<UGTFlightSynthWave>& Wave, TObjectPtr<UAudioComponent>& Component);
	static void Stop(UGTFlightSynthWave* Wave, UAudioComponent* Component);
	/** Applies gt.Flight.Volume when it changes. */
	static void SyncVolume(UAudioComponent* Component);
	static void Destroy(TObjectPtr<UGTFlightSynthWave>& Wave, TObjectPtr<UAudioComponent>& Component);
};
