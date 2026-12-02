#include "Audio/GTFlightAudio.h"
#include "Audio/GTAudioSubsystem.h"

#include "Components/AudioComponent.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/ScopeLock.h"

namespace
{
	TAutoConsoleVariable<float> CVarFlightVolume(TEXT("gt.Flight.Volume"), 1.f,
		TEXT("Drone flight game synth volume (0 mutes the engine, cues and menu sounds)."));
}

float GTFlightAudio::GetVolumeSetting()
{
	// Under the Ground Truth buses (2026-11-28): gt.Audio.Master x gt.Audio.SFX, and 0 with -GTNoAudio.
	return FMath::Clamp(CVarFlightVolume.GetValueOnGameThread(), 0.f, 1.f) * GTAudioSettings::Master() * GTAudioSettings::Sfx();
}

UGTFlightSynthWave::UGTFlightSynthWave(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	VirtualizationMode = EVirtualizationMode::PlayWhenSilent;
	NumChannels = 1;
	SampleRate = GTFlightAudio::FSynth::SampleRate;
	bCanProcessAsync = true;
	Duration = INDEFINITELY_LOOPING_DURATION;
	bLooping = true;
	PendingCues.Reserve(16);
	RenderCues.Reserve(16);
}

void UGTFlightSynthWave::QueueCue(GTFlightAudio::ECue Cue, float InPitch)
{
	FScopeLock Lock(&PendingLock);
	if (PendingCues.Num() < 32)
	{
		PendingCues.Add({Cue, InPitch});
	}
}

void UGTFlightSynthWave::SetEngine(const GTFlightAudio::FEngineState& State)
{
	FScopeLock Lock(&PendingLock);
	PendingEngine = State;
}

void UGTFlightSynthWave::ResetSynth()
{
	FScopeLock Lock(&PendingLock);
	PendingCues.Reset();
	PendingEngine = GTFlightAudio::FEngineState();
	bResetPending = true;
	++ResetSeed;
}

Audio::EAudioMixerStreamDataFormat::Type UGTFlightSynthWave::GetGeneratedPCMDataFormat() const
{
	return Audio::EAudioMixerStreamDataFormat::Float;
}

int32 UGTFlightSynthWave::OnGeneratePCMAudio(TArray<uint8>& OutAudio, int32 NumSamples)
{
	GTFlightAudio::FEngineState Engine;
	bool bDoReset = false;
	uint32 Seed = 1;
	{
		FScopeLock Lock(&PendingLock);
		Swap(RenderCues, PendingCues);
		PendingCues.Reset();
		Engine = PendingEngine;
		bDoReset = bResetPending;
		bResetPending = false;
		Seed = ResetSeed;
	}

	if (bDoReset)
	{
		Synth.Reset(Seed);
	}
	Synth.SetEngine(Engine);
	for (const FPendingCue& Pending : RenderCues)
	{
		Synth.Trigger(Pending.Cue, Pending.Pitch);
	}
	RenderCues.Reset();

	OutAudio.Reset();
	OutAudio.AddZeroed(NumSamples * static_cast<int32>(sizeof(float)));
	Synth.Render(reinterpret_cast<float*>(OutAudio.GetData()), NumSamples);
	return NumSamples;
}

void FGTFlightAudio::Start(UObject* Owner, TObjectPtr<UGTFlightSynthWave>& Wave, TObjectPtr<UAudioComponent>& Component)
{
	if (!Owner)
	{
		return;
	}
	if (!Wave)
	{
		Wave = NewObject<UGTFlightSynthWave>(Owner);
	}
	if (!Component)
	{
		Component = UGameplayStatics::CreateSound2D(Owner, Wave, 1.f, 1.f, 0.f, nullptr, false, false);
	}
	if (!Component)
	{
		return; // audio disabled (-nosound, dedicated server, or a world without audio playback)
	}
	Wave->ResetSynth();
	Component->SetVolumeMultiplier(GTFlightAudio::GetVolumeSetting());
	if (!Component->IsPlaying())
	{
		Component->Play();
	}
}

void FGTFlightAudio::Stop(UGTFlightSynthWave* Wave, UAudioComponent* Component)
{
	if (Wave)
	{
		Wave->ResetSynth();
	}
	if (Component && Component->IsPlaying())
	{
		Component->Stop();
	}
}

void FGTFlightAudio::SyncVolume(UAudioComponent* Component)
{
	const float Volume = GTFlightAudio::GetVolumeSetting();
	if (Component && !FMath::IsNearlyEqual(Component->VolumeMultiplier, Volume))
	{
		Component->SetVolumeMultiplier(Volume);
	}
}

void FGTFlightAudio::Destroy(TObjectPtr<UGTFlightSynthWave>& Wave, TObjectPtr<UAudioComponent>& Component)
{
	Stop(Wave, Component);
	if (Component)
	{
		Component->DestroyComponent();
	}
	Component = nullptr;
	Wave = nullptr;
}
