#include "Audio/GTAudioSubsystem.h"

#include "Arcade/GTArcadeFlow.h"
#include "Arcade/GTArcadeFreeFlyMusic.h"
#include "Arcade/GTArcadeLocations.h"
#include "Interfaces/IAudioFormat.h"
#include "AudioDecompress.h"
#include "Async/Async.h"
#include "Decoders/VorbisAudioInfo.h"
#include "Arcade/GTArcadeVersus.h"
#include "Audio/GTFlightAudio.h"
#include "Flow/GTFlowDirector.h"
#include "Greybox/GTGreyboxPawn.h"

#include "Components/AudioComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

DEFINE_LOG_CATEGORY_STATIC(LogGTAudio, Log, All);

namespace
{
	TAutoConsoleVariable<float> CVarMaster(TEXT("gt.Audio.Master"), 1.f, TEXT("Ground Truth master volume, 0..1."));
	TAutoConsoleVariable<float> CVarMusic(TEXT("gt.Audio.Music"), 1.f, TEXT("Ground Truth music volume, 0..1 (times the master)."));
	TAutoConsoleVariable<float> CVarSfx(TEXT("gt.Audio.SFX"), 1.f, TEXT("Ground Truth engine, wind and cue volume, 0..1 (times the master)."));

	// Mixer slots: 1..3 music beds (GTAudio::EBed), 4..7 engine layers, 8 wind.
	constexpr int32 SlotEngine = 4;
	constexpr int32 MaxLayers = 4;
	constexpr int32 SlotWind = 8;

	GTAudio::FRange ReadRange(const TSharedPtr<FJsonObject>& O, const TCHAR* Key, GTAudio::FRange Default)
	{
		if (!O.IsValid()) { return Default; }
		const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
		if (O->TryGetArrayField(Key, Arr) && Arr->Num() == 2)
		{
			return {static_cast<float>((*Arr)[0]->AsNumber()), static_cast<float>((*Arr)[1]->AsNumber())};
		}
		double V = 0.0;
		if (O->TryGetNumberField(Key, V)) { return {static_cast<float>(V), static_cast<float>(V)}; }
		return Default;
	}

	float ReadNumber(const TSharedPtr<FJsonObject>& O, const TCHAR* Key, float Default)
	{
		double V = Default;
		return (O.IsValid() && O->TryGetNumberField(Key, V)) ? static_cast<float>(V) : Default;
	}

	uint8 SynthKindFor(const FString& Name)
	{
		using GTFlightAudio::EEngine;
		if (Name == TEXT("Jet")) { return static_cast<uint8>(EEngine::Jet); }
		if (Name == TEXT("Prop")) { return static_cast<uint8>(EEngine::Prop); }
		if (Name == TEXT("LargeRotor")) { return static_cast<uint8>(EEngine::LargeRotor); }
		if (Name == TEXT("SmallRotor")) { return static_cast<uint8>(EEngine::SmallRotor); }
		return static_cast<uint8>(EEngine::None);
	}

	/** Synth stand-in per aircraft until a recorded engine exists (audio.json "synth" overrides). */
	uint8 DefaultSynthFor(const FString& Aircraft)
	{
		if (Aircraft == TEXT("HALCYON") || Aircraft == TEXT("ANTIPODE")) { return SynthKindFor(TEXT("Jet")); }   // ANTIPODE: the ARCADE unlock jet
		if (Aircraft == TEXT("PETREL")) { return SynthKindFor(TEXT("Prop")); }
		if (Aircraft == TEXT("LANTERN")) { return SynthKindFor(TEXT("LargeRotor")); }
		if (Aircraft == TEXT("MOTH") || Aircraft == TEXT("WREN")) { return SynthKindFor(TEXT("SmallRotor")); }   // WREN: the ARCADE camera quad
		return SynthKindFor(TEXT("Prop"));
	}

	GTFlightAudio::ECue SynthCueFor(uint32 Cue)
	{
		using GTFlightAudio::ECue;
		switch (Cue)
		{
		case GTAudio::CueGatePass:       return ECue::Gate;
		case GTAudio::CueGateBullseye:   return ECue::Bullseye;
		case GTAudio::CueGateMiss:       return ECue::Bump;
		case GTAudio::CueCrash:          return ECue::Crash;
		case GTAudio::CueFinish:         return ECue::Finish;
		case GTAudio::CueCountTick:      return ECue::CountBeep;
		case GTAudio::CueCountGo:        return ECue::CountGo;
		// [Gemini GEM-AUDIO] Synth fallbacks for the 16 newly wired SFX cues + GPWS terrain warning.
		case GTAudio::CueBoost:          return ECue::Boost;
		case GTAudio::CueTerrainWarn:    return ECue::TimeWarn;
		case GTAudio::CueUiMove:         return ECue::MenuMove;
		case GTAudio::CueUiConfirm:      return ECue::MenuSelect;
		case GTAudio::CueUiBack:         return ECue::MenuBack;
		case GTAudio::CueUiError:        return ECue::Error;
		case GTAudio::CueDebriefTick:    return ECue::Type;
		case GTAudio::CueScanWave:       return ECue::Ring;
		case GTAudio::CueDataTagPop:     return ECue::Toggle;
		case GTAudio::CueAcquireStart:   return ECue::AcqGo;
		case GTAudio::CueAcquireInputOk: return ECue::AcqOk;
		case GTAudio::CueAcquireSuccess: return ECue::AcqSuccess;
		case GTAudio::CueAcquireFail:    return ECue::AcqWrong;
		case GTAudio::CueRadarBeep:      return ECue::TimeWarn;
		case GTAudio::CueLockAcquired:   return ECue::AcqWarn;
		case GTAudio::CueBreakLock:      return ECue::MenuBack;
		default:                         return ECue::Gate;
		}
	}
}

bool GTAudioSettings::IsDisabled()
{
	static const bool bDisabled = FParse::Param(FCommandLine::Get(), TEXT("GTNoAudio"));
	return bDisabled;
}
float GTAudioSettings::Master() { return IsDisabled() ? 0.f : FMath::Clamp(CVarMaster.GetValueOnGameThread(), 0.f, 1.f); }
float GTAudioSettings::Music() { return FMath::Clamp(CVarMusic.GetValueOnGameThread(), 0.f, 1.f); }
float GTAudioSettings::Sfx() { return FMath::Clamp(CVarSfx.GetValueOnGameThread(), 0.f, 1.f); }

// ---------------------------------------------------------------------------------------------------------------------
// Mix wave
// ---------------------------------------------------------------------------------------------------------------------
UGTAudioMixWave::UGTAudioMixWave(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	VirtualizationMode = EVirtualizationMode::PlayWhenSilent;
	NumChannels = 2;
	SampleRate = OutRate;
	bCanProcessAsync = true;
	Duration = INDEFINITELY_LOOPING_DURATION;
	bLooping = true;
}

void UGTAudioMixWave::SetLoop(int32 Slot, const GTAudio::FPcmPtr& Pcm, float Gain, float InPitch, float InCutoffHz)
{
	if (Slot < 0 || Slot >= GTAudio::FMixer::kLoops) { return; }
	FScopeLock ScopedLock(&Lock);
	Pending[Slot] = {Pcm, Gain, InPitch, InCutoffHz};
}

void UGTAudioMixWave::Trigger(const GTAudio::FPcmPtr& Pcm, float Gain, float InPitch)
{
	FScopeLock ScopedLock(&Lock);
	if (Pcm && PendingShots.Num() < 16) { PendingShots.Add({Pcm, Gain, InPitch}); }
}

void UGTAudioMixWave::CommitFrame(const FLoopTarget (&InLoops)[GTAudio::FMixer::kLoops], TArray<FShotReq>& InOutShots)
{
	// [Gemini GEM-AUDIO] Single mutex acquisition per game tick instead of 8+ separate SetLoop/Trigger locks.
	FScopeLock ScopedLock(&Lock);
	for (int32 I = 0; I < GTAudio::FMixer::kLoops; ++I)
	{
		Pending[I] = InLoops[I];
	}
	for (const FShotReq& Shot : InOutShots)
	{
		if (Shot.Pcm && PendingShots.Num() < 16)
		{
			PendingShots.Add(Shot);
		}
	}
	InOutShots.Reset();
}

int32 UGTAudioMixWave::OnGeneratePCMAudio(TArray<uint8>& OutAudio, int32 NumSamples)
{
	{
		FScopeLock ScopedLock(&Lock);
		for (int32 I = 0; I < GTAudio::FMixer::kLoops; ++I) { Mixer.SetLoop(I, Pending[I].Pcm, Pending[I].Gain, Pending[I].Pitch, Pending[I].CutoffHz); }
		Swap(RenderShots, PendingShots);
		PendingShots.Reset();
	}
	for (const FShotReq& Shot : RenderShots) { Mixer.Trigger(Shot.Pcm, Shot.Gain, Shot.Pitch); }
	RenderShots.Reset();

	const int32 Frames = NumSamples / 2;
	OutAudio.Reset();
	OutAudio.AddZeroed(Frames * 2 * static_cast<int32>(sizeof(float)));
	Mixer.Render(reinterpret_cast<float*>(OutAudio.GetData()), Frames, OutRate);
	return Frames * 2;
}

// ---------------------------------------------------------------------------------------------------------------------
// Subsystem
// ---------------------------------------------------------------------------------------------------------------------
bool UGTAudioSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return !GTAudioSettings::IsDisabled() && Super::ShouldCreateSubsystem(Outer);
}

bool UGTAudioSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UGTAudioSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UGTAudioSubsystem, STATGROUP_Tickables);
}

namespace
{
	/** Decodes a whole Ogg Vorbis file to 16-bit PCM (thread safe: touches nothing shared). Null when it cannot be read. */
	GTAudio::FPcmPtr GTDecodeOgg(const FString& Path, float LoopFadeSeconds)
	{
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *Path, FILEREAD_Silent)) { return nullptr; }
		FVorbisAudioInfo Info;
		FSoundQualityInfo Q;
		FMemory::Memzero(Q);
		if (!Info.ReadCompressedInfo(Bytes.GetData(), static_cast<uint32>(Bytes.Num()), &Q) || Q.SampleDataSize == 0 || Q.NumChannels < 1 || Q.NumChannels > 2) { return nullptr; }
		TArray<uint8> Raw;
		Raw.SetNumUninitialized(static_cast<int32>(Q.SampleDataSize));
		Info.ExpandFile(Raw.GetData(), &Q);
		auto Pcm = std::make_shared<GTAudio::FPcm>();
		Pcm->Channels = static_cast<int>(Q.NumChannels);
		Pcm->SampleRate = static_cast<int>(Q.SampleRate);
		Pcm->Samples.resize(Raw.Num() / sizeof(int16_t));
		FMemory::Memcpy(Pcm->Samples.data(), Raw.GetData(), Pcm->Samples.size() * sizeof(int16_t));
		Pcm->LoopFade = LoopFadeSeconds > 0.f ? FMath::RoundToInt(LoopFadeSeconds * static_cast<float>(Pcm->SampleRate)) : 0;
		return Pcm;
	}
}

GTAudio::FPcmPtr UGTAudioSubsystem::LoadWav(const FString& RelPath, float LoopFadeSeconds)
{
	if (RelPath.IsEmpty()) { return nullptr; }
	if (const GTAudio::FPcmPtr* Hit = Loaded.Find(RelPath)) { return *Hit; }
	const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData/Audio"), RelPath);
	TArray<uint8> Bytes;
	auto Pcm = std::make_shared<GTAudio::FPcm>();
	if (!FFileHelper::LoadFileToArray(Bytes, *Path, FILEREAD_Silent) || !GTAudio::ParseWav(Bytes.GetData(), Bytes.Num(), *Pcm))
	{
		UE_LOG(LogGTAudio, Warning, TEXT("Audio: could not read %s (missing or not 16/24-bit PCM or 32-bit float WAV); using the fallback."), *RelPath);
		Loaded.Add(RelPath, nullptr);
		return nullptr;
	}
	Pcm->LoopFade = LoopFadeSeconds > 0.f ? FMath::RoundToInt(LoopFadeSeconds * static_cast<float>(Pcm->SampleRate)) : 0;
	const FString LoopNote = Pcm->LoopFade > 0 ? FString::Printf(TEXT(", loop blend %.1f s"), LoopFadeSeconds) : FString();
	UE_LOG(LogGTAudio, Log, TEXT("Audio: %s (%d ch, %d Hz, %.1f s%s)"), *RelPath, Pcm->Channels, Pcm->SampleRate, static_cast<double>(Pcm->Frames()) / Pcm->SampleRate, *LoopNote);
	GTAudio::FPcmPtr Shared = Pcm;
	Loaded.Add(RelPath, Shared);
	return Shared;
}

void UGTAudioSubsystem::LoadConfig()
{
	const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData/Audio/audio.json"));
	FString Text;
	TSharedPtr<FJsonObject> Root;
	if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
	{
		UE_LOG(LogGTAudio, Warning, TEXT("Audio: %s missing or invalid; synth engine and cues only, no music."), *Path);
		return;
	}

	const TSharedPtr<FJsonObject>* Music = nullptr;
	if (Root->TryGetObjectField(TEXT("music"), Music))
	{
		CrossfadeSeconds = FMath::Max(0.1f, ReadNumber(*Music, TEXT("crossfade_s"), CrossfadeSeconds));
		// Title screen and launch (Jake 2026-11-29): "title": "mission" (default) or "menu"; "lowpass": cutoffs (Hz) and sweep times (s) of the mission track.
		FString Title;
		if ((*Music)->TryGetStringField(TEXT("title"), Title)) { bTitleIsMission = !Title.Equals(TEXT("menu"), ESearchCase::IgnoreCase); }
		const TSharedPtr<FJsonObject>* LowPass = nullptr;
		if ((*Music)->TryGetObjectField(TEXT("lowpass"), LowPass))
		{
			MissionSweep.Configure(ReadNumber(*LowPass, TEXT("closed_hz"), 800.f), ReadNumber(*LowPass, TEXT("open_hz"), 22000.f),
				ReadNumber(*LowPass, TEXT("open_s"), 3.5f), ReadNumber(*LowPass, TEXT("close_s"), 1.5f));
		}
		const TCHAR* Names[4] = {nullptr, TEXT("calm"), TEXT("flight"), TEXT("outro")};
		for (int32 B = 1; B < 4; ++B)
		{
			const TSharedPtr<FJsonObject>* Bed = nullptr;
			if ((*Music)->TryGetObjectField(Names[B], Bed))
			{
				Beds[B] = LoadWav((*Bed)->GetStringField(TEXT("file")), ReadNumber(*Bed, TEXT("loop_fade_s"), 0.f));
				BedGain[B] = ReadNumber(*Bed, TEXT("gain"), BedGain[B]);
			}
		}
		if (!Beds[3]) { Beds[3] = Beds[1]; BedGain[3] = BedGain[1]; }   // no outro: the calm bed comes back
		// Per-mission action tracks (Jake 2026-11-28: "unique action packed background music for each mission").
		const TSharedPtr<FJsonObject>* Missions = nullptr;
		if ((*Music)->TryGetObjectField(TEXT("missions"), Missions))
		{
			for (const auto& Pair : (*Missions)->Values)
			{
				const TSharedPtr<FJsonObject>* M = nullptr;
				if (!Pair.Value.IsValid() || !Pair.Value->TryGetObject(M)) { continue; }
				FBed MB;
				MB.Pcm = LoadWav((*M)->GetStringField(TEXT("file")), ReadNumber(*M, TEXT("loop_fade_s"), 0.f));
				MB.Gain = ReadNumber(*M, TEXT("gain"), BedGain[2]);
				if (MB.Pcm) { MissionBeds.Add(FString(*Pair.Key).ToUpper(), MB); }
			}
		}
	}

	const TSharedPtr<FJsonObject>* EnginesObj = nullptr;
	if (Root->TryGetObjectField(TEXT("engines"), EnginesObj))
	{
		for (const auto& Pair : (*EnginesObj)->Values)
		{
			const TSharedPtr<FJsonObject> E = Pair.Value->AsObject();
			if (!E.IsValid()) { continue; }
			const FString Name = FString(*Pair.Key).ToUpper();   // the JSON key is a shared string in UE 5.8
			FEngine& Engine = Engines.Add(Name);
			FString Synth;
			Engine.SynthKind = E->TryGetStringField(TEXT("synth"), Synth) ? SynthKindFor(Synth) : DefaultSynthFor(Name);
			const TArray<TSharedPtr<FJsonValue>>* Layers = nullptr;
			if (!E->TryGetArrayField(TEXT("layers"), Layers)) { continue; }
			for (const TSharedPtr<FJsonValue>& V : *Layers)
			{
				const TSharedPtr<FJsonObject> L = V->AsObject();
				if (!L.IsValid() || Engine.Layers.Num() >= MaxLayers) { continue; }
				FLayer Layer;
				Layer.Pcm = LoadWav(L->GetStringField(TEXT("file")));
				if (!Layer.Pcm) { continue; }
				Layer.Gain = ReadRange(L, TEXT("gain"), Layer.Gain);
				Layer.Pitch = ReadRange(L, TEXT("pitch"), Layer.Pitch);
				Layer.SpeedWeight = ReadNumber(L, TEXT("speed_weight"), 0.f);
				Engine.Layers.Add(Layer);
			}
		}
	}

	const TSharedPtr<FJsonObject>* Wind = nullptr;
	if (Root->TryGetObjectField(TEXT("wind"), Wind))
	{
		WindPcm = LoadWav((*Wind)->GetStringField(TEXT("file")));
		WindGain = ReadNumber(*Wind, TEXT("gain"), WindGain);
		WindPitch = ReadRange(*Wind, TEXT("pitch"), WindPitch);
	}
	SmoothSeconds = ReadNumber(Root, TEXT("smoothing_s"), SmoothSeconds);

	const TSharedPtr<FJsonObject>* CuesObj = nullptr;
	if (Root->TryGetObjectField(TEXT("cues"), CuesObj))
	{
		struct FKey { const TCHAR* Key; uint32 Value; };
		const FKey Keys[] = {
			{TEXT("gate_pass"), GTAudio::CueGatePass},
			{TEXT("gate_bullseye"), GTAudio::CueGateBullseye},
			{TEXT("gate_miss"), GTAudio::CueGateMiss},
			{TEXT("crash"), GTAudio::CueCrash},
			{TEXT("finish"), GTAudio::CueFinish},
			{TEXT("count_tick"), GTAudio::CueCountTick},
			{TEXT("count_go"), GTAudio::CueCountGo},
			// [Gemini GEM-AUDIO] 16 newly copied mastered ElevenLabs SFX WAVs + optional terrain_warn override.
			{TEXT("boost"), GTAudio::CueBoost},
			{TEXT("terrain_warn"), GTAudio::CueTerrainWarn},
			{TEXT("ui_move"), GTAudio::CueUiMove},
			{TEXT("ui_confirm"), GTAudio::CueUiConfirm},
			{TEXT("ui_back"), GTAudio::CueUiBack},
			{TEXT("ui_error"), GTAudio::CueUiError},
			{TEXT("debrief_tick"), GTAudio::CueDebriefTick},
			{TEXT("scan_wave"), GTAudio::CueScanWave},
			{TEXT("data_tag_pop"), GTAudio::CueDataTagPop},
			{TEXT("acquire_start"), GTAudio::CueAcquireStart},
			{TEXT("acquire_input_ok"), GTAudio::CueAcquireInputOk},
			{TEXT("acquire_success"), GTAudio::CueAcquireSuccess},
			{TEXT("acquire_fail"), GTAudio::CueAcquireFail},
			{TEXT("radar_beep"), GTAudio::CueRadarBeep},
			{TEXT("lock_acquired"), GTAudio::CueLockAcquired},
			{TEXT("break_lock"), GTAudio::CueBreakLock},
		};
		for (const auto& K : Keys)
		{
			const TSharedPtr<FJsonObject>* C = nullptr;
			if (!(*CuesObj)->TryGetObjectField(K.Key, C)) { continue; }
			FCue Cue;
			Cue.Pcm = LoadWav((*C)->GetStringField(TEXT("file")));
			Cue.Gain = ReadNumber(*C, TEXT("gain"), 1.f);
			Cue.Pitch = ReadNumber(*C, TEXT("pitch"), 1.f);
			if (Cue.Pcm) { CueFiles.Add(K.Value, Cue); }
		}
		// [Gemini GEM-AUDIO] Default GPWS terrain warning to radar_beep.wav when no dedicated terrain_warn entry exists.
		if (!CueFiles.Contains(GTAudio::CueTerrainWarn))
		{
			if (const FCue* RadarCue = CueFiles.Find(GTAudio::CueRadarBeep))
			{
				CueFiles.Add(GTAudio::CueTerrainWarn, *RadarCue);
			}
		}
	}
}

void UGTAudioSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	FrameShots.Reserve(16);
	LoadConfig();
	MixWave = NewObject<UGTAudioMixWave>(this);
	MixComponent = UGameplayStatics::CreateSound2D(&InWorld, MixWave, 1.f, 1.f, 0.f, nullptr, false, false);
	SynthWave = NewObject<UGTFlightSynthWave>(this);
	SynthComponent = UGameplayStatics::CreateSound2D(&InWorld, SynthWave, 1.f, 1.f, 0.f, nullptr, false, false);
	RivalSynthWave = NewObject<UGTFlightSynthWave>(this);
	RivalSynthComponent = UGameplayStatics::CreateSound2D(&InWorld, RivalSynthWave, 1.f, 1.f, 0.f, nullptr, false, false);
	bActive = MixComponent != nullptr;   // null without an audio device (-nosound)
	if (!bActive) { return; }
	MixComponent->Play();
	if (SynthComponent) { SynthComponent->Play(); }
	if (RivalSynthComponent) { RivalSynthComponent->Play(); }
	UE_LOG(LogGTAudio, Log, TEXT("Audio: on (%d engines configured, %d cue files)."), Engines.Num(), CueFiles.Num());
}

void UGTAudioSubsystem::Deinitialize()
{
	for (UAudioComponent* C : {MixComponent.Get(), SynthComponent.Get(), RivalSynthComponent.Get()})
	{
		if (C) { C->Stop(); C->DestroyComponent(); }
	}
	MixComponent = nullptr;
	SynthComponent = nullptr;
	RivalSynthComponent = nullptr;
	RivalSynthWave = nullptr;
	MixWave = nullptr;
	SynthWave = nullptr;
	FrameShots.Reset();
	CachedAircraftUtf8.clear();
	CachedAircraftUpper.Reset();
	CachedMissionIdUtf8.clear();
	CachedMissionIdUpper.Reset();
	DebriefTickStep = 0;
	bActive = false;
	Super::Deinitialize();
}

void UGTAudioSubsystem::PlayCues(uint32 Fired, const FGTFlowSnapshot& S)
{
	if (S.State != EGTFlowState::Debrief) { DebriefTickStep = 0; }
	if (Fired == 0u) { return; }

	const float SfxGain = GTAudioSettings::Sfx();
	for (uint32 Bit = 1u; Bit != 0u && Bit <= GTAudio::CueMaxBit; Bit <<= 1)
	{
		if (!(Fired & Bit)) { continue; }

		// [Gemini GEM-AUDIO] Subtle expressive pitch shaping for streaks, Acquire sequence climb, GPWS urgency & debrief ticks.
		float ExtraPitch = 1.f;
		if (Bit == GTAudio::CueGatePass)
		{
			const int32 StreakStep = FMath::Clamp(S.Live.GateStreak - 1, 0, 5);
			ExtraPitch = FMath::Pow(2.f, static_cast<float>(StreakStep) / 12.f);
		}
		else if (Bit == GTAudio::CueAcquireInputOk)
		{
			static const float AcqRise[4] = {0.f, 2.f, 5.f, 7.f};
			const int32 SlotIdx = FMath::Clamp(S.Acquisition.Entered - 1, 0, 3);
			ExtraPitch = FMath::Pow(2.f, AcqRise[SlotIdx] / 12.f);
		}
		else if (Bit == GTAudio::CueTerrainWarn)
		{
			ExtraPitch = 1.08f + 0.28f * FMath::Clamp(static_cast<float>(S.Live.ImpactIntensity), 0.f, 1.f);
		}
		else if (Bit == GTAudio::CueRadarBeep)
		{
			ExtraPitch = 0.95f + 0.25f * FMath::Clamp(static_cast<float>(S.Live.LockFraction), 0.f, 1.f);
		}
		else if (Bit == GTAudio::CueDebriefTick)
		{
			ExtraPitch = 1.f + 0.04f * static_cast<float>(FMath::Clamp(DebriefTickStep, 0, 6));
			++DebriefTickStep;
		}

		if (const FCue* CueEntry = CueFiles.Find(Bit))
		{
			FrameShots.Add({CueEntry->Pcm, CueEntry->Gain * SfxGain, CueEntry->Pitch * ExtraPitch});
		}
		else if (SynthWave)
		{
			SynthWave->QueueCue(SynthCueFor(Bit), ExtraPitch);
		}
	}
}

void UGTAudioSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UWorld* World = GetWorld();
	if (!bActive || !World || !MixWave) { return; }
	const float Dt = static_cast<float>(FApp::GetDeltaTime());   // real time: the Acquire slow-motion must not slow the fades

	const float Master = GTAudioSettings::Master();
	const float SynthVolume = Master * GTAudioSettings::Sfx();
	if (Master != LastMaster || SynthVolume != LastSynthVolume)
	{
		LastMaster = Master;
		LastSynthVolume = SynthVolume;
		MixComponent->SetVolumeMultiplier(FMath::Max(Master, 0.001f));   // never exactly 0: a silent component may be virtualised and stop rendering
		if (SynthComponent) { SynthComponent->SetVolumeMultiplier(FMath::Max(SynthVolume, 0.001f)); }
		if (RivalSynthComponent) { RivalSynthComponent->SetVolumeMultiplier(FMath::Max(SynthVolume, 0.001f)); }
	}

	if (!Director.IsValid())
	{
		TActorIterator<AGTFlowDirector> It(World);
		if (It) { Director = *It; }
		if (!Director.IsValid()) { return; }
	}
	const FGTFlowSnapshot& S = Director->GetSnapshot();

	// Sample the pawn for the boost edge and continuous flight audio.
	const AGTGreyboxPawn* Pawn = nullptr;
	if (const APlayerController* PC = World->GetFirstPlayerController()) { Pawn = Cast<AGTGreyboxPawn>(PC->GetPawn()); }
	const float BoostAmount = Pawn ? FMath::Clamp(Pawn->GetBoostLookAmount(), 0.f, 1.f) : 0.f;
	const bool bRunActive = Pawn && Pawn->HasMission() && Pawn->GetRun().IsRunning();
	const bool bFixedWing = bRunActive && Pawn->GetRun().GetSpec().IsFixedWing();

	GTAudio::FCueInput CueIn;
	CueIn.Dt = Dt;
	CueIn.BoostAmount = BoostAmount;
	PlayCues(Cues.Update(S, CueIn), S);
	// ARCADE: the NEW AIRCRAFT UNLOCKED banner's moment, once, with the existing acquisition-success cue (the reveal starts 0.35 s into the result screen).
	if (S.Unlock.bJustUnlocked != bUnlockCueSeen)
	{
		bUnlockCueSeen = S.Unlock.bJustUnlocked;
		if (bUnlockCueSeen && SynthWave) { SynthWave->QueueCue(GTFlightAudio::ECue::AcqSuccess, 1.f); }
	}

	// [Gemini GEM-AUDIO] Cache UTF-8 -> uppercase FString conversions so Tick performs zero FString allocations per frame.
	if (S.Mission.AircraftName != CachedAircraftUtf8)
	{
		CachedAircraftUtf8 = S.Mission.AircraftName;
		CachedAircraftUpper = FString(UTF8_TO_TCHAR(CachedAircraftUtf8.c_str())).ToUpper();
		CachedDefaultSynth = DefaultSynthFor(CachedAircraftUpper);
	}
	if (S.Mission.MissionId != CachedMissionIdUtf8)
	{
		CachedMissionIdUtf8 = S.Mission.MissionId;
		CachedMissionIdUpper = FString(UTF8_TO_TCHAR(CachedMissionIdUtf8.c_str())).ToUpper();
	}

	// Music: one bed at a time, crossfaded (tau = a third of the crossfade gets ~95% of the way there).
	// The title screen plays the mission track (muffled) when music.title is "mission", but a loading screen always plays the menu bed.
	// ARCADE (Jake, 2026-12-07): nothing plays on the Wall (it would bother the office all day) or during the idle attract demo; the music starts when the player presses Start.
	const bool bSilent = GTArcade::ShouldBeSilent(S.State == EGTFlowState::Wall, S.bAttractDemo, S.StateSeconds);
	// ARCADE Free Fly (Jake, 2026-12-14): the chosen place has its own track. It is decoded on a worker thread from the Drop (the loading dive) on and the menu bed crossfades into it
	// the moment it is ready; the aircraft's own mission track never plays in Free Fly (the place's, or the generic flight bed if the file is missing).
	const bool bFreeFlySession = S.Session.bFreeFly;
	const bool bDropOrLater = S.State == EGTFlowState::Drop || S.State == EGTFlowState::Launch || S.State == EGTFlowState::Fly;
	if (GTArcade::FreeFlyTrackWanted(bFreeFlySession, bDropOrLater))
	{
		const FString Place = FString(UTF8_TO_TCHAR(GTArcade::Location(S.FreeFly.LocationIndex).Id));
		FreeFlyWantedPlace = Place;
		{
			if (FreeFlyReadyPlace != Place && FreeFlyLoadingPlace != Place && !FreeFlyFuture.IsValid())
			{
				if (const GTArcade::FFreeFlyTrack* T = GTArcade::FindFreeFlyTrack(TCHAR_TO_UTF8(*Place)))
				{
					FreeFlyLoadingPlace = Place;
					const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData/Audio"), FString(UTF8_TO_TCHAR(T->File)));
					UE_LOG(LogGTAudio, Log, TEXT("Audio: Free Fly %s -> track %s"), *Place, UTF8_TO_TCHAR(T->File));
					FreeFlyFuture = Async(EAsyncExecution::ThreadPool, [Path]() { return GTDecodeOgg(Path, GTArcade::kFreeFlyLoopFadeSeconds); });
				}
				else { UE_LOG(LogGTAudio, Warning, TEXT("Audio: Free Fly %s has no track in the table"), *Place); }
			}
		}
		if (FreeFlyFuture.IsValid() && FreeFlyFuture.IsReady())
		{
			const GTAudio::FPcmPtr Pcm = FreeFlyFuture.Get();
			FreeFlyFuture = TFuture<GTAudio::FPcmPtr>();
			if (Pcm)
			{
				FreeFlyBed.Pcm = Pcm; FreeFlyBed.Gain = GTArcade::kFreeFlyTrackGain; FreeFlyReadyPlace = FreeFlyLoadingPlace;
				UE_LOG(LogGTAudio, Log, TEXT("Audio: Free Fly track ready for %s (%.1f s, %d Hz)"), *FreeFlyLoadingPlace, static_cast<double>(Pcm->Frames()) / Pcm->SampleRate, Pcm->SampleRate);
			}
			else { UE_LOG(LogGTAudio, Warning, TEXT("Audio: Free Fly track for %s could not be decoded; the generic flight bed plays"), *FreeFlyLoadingPlace); FreeFlyReadyPlace = FreeFlyLoadingPlace; FreeFlyBed = FBed{Beds[2], BedGain[2]}; }
			FreeFlyLoadingPlace.Reset();
		}
	}
	else if (!bFreeFlySession) { FreeFlyWantedPlace.Reset(); }
	const bool bFreeFlyTrackReady = bFreeFlySession && bDropOrLater && FreeFlyReadyPlace == FreeFlyWantedPlace && !FreeFlyWantedPlace.IsEmpty();
	GTAudio::EBed Bed = bSilent ? GTAudio::EBed::None : GTAudio::BedFor(S.State, bTitleIsMission && !S.Loading.bActive);
	if (bFreeFlySession && !bSilent && Bed == GTAudio::EBed::Flight && !bFreeFlyTrackReady) { Bed = GTAudio::EBed::Calm; }   // Launch/Fly while the track is not ready (or there is none): the menu bed stays
	if (bFreeFlyTrackReady && !bSilent && S.State == EGTFlowState::Drop) { Bed = GTAudio::EBed::Flight; }   // the loading dive already plays the place's music
	const float MusicGain = GTAudioSettings::Music() * static_cast<float>(GTArcade::Versus::MusicDuckRef());   // ARCADE Versus pause ducks the music to 50 % (smooth, Arcade/GTArcadeVersus.h)
	const float FlightLevel = BedLevel[static_cast<int32>(GTAudio::EBed::Flight)];
	if (FlightLevel < 0.01f)   // pick the mission's action track while it cannot be heard
	{
		const FBed* MB = bFreeFlySession ? nullptr : MissionBeds.Find(CachedMissionIdUpper);   // ARCADE Free Fly: never the aircraft's mission track
		if (!MB && !bFreeFlySession) { MB = MissionBeds.Find(CachedAircraftUpper); }
		FlightNow = bFreeFlyTrackReady ? FreeFlyBed : (MB ? *MB : FBed{Beds[2], BedGain[2]});
	}

	// The mission track's low-pass: closed (muffled) through the title and the menus, sweeping open at the Launch (rules in GTAudio::MissionLowPassTick).
	const float FlightCutoffHz = GTAudio::MissionLowPassTick(MissionSweep, bFreeFlyTrackReady ? EGTFlowState::Fly : S.State, Bed, FlightLevel, Dt);
	if (bFreeFlyTrackReady && Bed == GTAudio::EBed::Flight && FlightLevel < 0.01f) { MissionSweep.Snap(true); }   // ARCADE Free Fly: the place's track is never muffled

	if (S.State != LoggedState || Bed != LoggedBed)   // one line per change, so a run's log shows which bed each state played
	{
		LoggedState = S.State;
		LoggedBed = Bed;
		const TCHAR* BedNames[4] = {TEXT("no"), TEXT("menu"), TEXT("mission"), TEXT("outro")};
		const TCHAR* LowPassNote = Bed != GTAudio::EBed::Flight ? TEXT("") : (GTAudio::MissionMuffled(S.State) ? TEXT(", low-pass closed (muffled)") : TEXT(", low-pass sweeping open"));
		UE_LOG(LogGTAudio, Log, TEXT("Audio: %s -> %s bed%s"), UTF8_TO_TCHAR(GTFlowStateName(S.State)), BedNames[static_cast<int32>(Bed)], LowPassNote);
	}

	for (int32 B = 1; B < 4; ++B)
	{
		const bool bFlight = B == static_cast<int32>(GTAudio::EBed::Flight);
		BedLevel[B] = GTAudio::Smooth(BedLevel[B], static_cast<int32>(Bed) == B ? 1.f : 0.f, Dt, CrossfadeSeconds / 3.f);
		const float TrackGain = bFlight ? FlightNow.Gain : BedGain[B];
		// The mission track is parked (exactly zero, so the mixer rewinds it) once it is inaudible, so every entrance starts from its intro; the menu and outro beds run on as before.
		const float SlotGain = (bFlight ? GTAudio::ParkedGain(BedLevel[B], static_cast<int32>(Bed) == B, TrackGain) : BedLevel[B] * TrackGain) * MusicGain;
		FrameLoops[B] = {bFlight ? FlightNow.Pcm : Beds[B], SlotGain, 1.f, bFlight ? FlightCutoffHz : 0.f};
	}

	// Engine and wind: thrust from the pawn, speed from the snapshot. Fades in at takeoff, out at the finish, cuts on a crash.
	const bool bRuns = GTAudio::EngineRuns(S.State, S.Live.bCrashed) && !bSilent;
	EngineLevel = GTAudio::Smooth(EngineLevel, bRuns ? 1.f : 0.f, Dt, bRuns ? 0.5f : (S.Live.bCrashed ? 0.04f : 0.8f));
	Drive = GTAudio::Smooth(Drive, Pawn ? static_cast<float>(Pawn->GetThrustFraction()) : 0.f, Dt, SmoothSeconds);
	SpeedLevel = GTAudio::Smooth(SpeedLevel, static_cast<float>(S.Live.SpeedFraction), Dt, SmoothSeconds);
	const float PitchScale = FMath::Clamp(FMath::Sqrt(UGameplayStatics::GetGlobalTimeDilation(World)), 0.5f, 1.f);   // slow-motion lowers the engine
	const float SfxGain = GTAudioSettings::Sfx();

	GTAudio::FBrakeSound BrakeSound;
	if (bRuns && bRunActive && S.State == EGTFlowState::Fly &&
		!Pawn->GetRun().IsDowned() && !GTArcade::Versus::StatusRef().bPaused)
	{
		const FGTFlightRun& Run = Pawn->GetRun();
		const FGTAircraftSpec& Spec = Run.GetSpec();
		const FGTVec3 Velocity = Run.GetVelocityMps();
		const float Speed = static_cast<float>(bFixedWing ? Velocity.Size() : std::hypot(Velocity.X, Velocity.Y));
		const float ReferenceSpeed = static_cast<float>(bFixedWing ? Spec.CruiseSpeedMps : 0.6 * Spec.MaxSpeedMps);
		const float Amount = BrakeEnvelope.Step(bFixedWing, static_cast<float>(Pawn->GetThrottleInput()), Speed, Run.GetElapsedSeconds(), Dt);
		BrakeSound = GTAudio::BrakeSoundFor(Spec.Id, Amount, Speed / FMath::Max(1.f, ReferenceSpeed));
	}
	else
	{
		BrakeEnvelope = {};
	}

	const FEngine* Engine = Engines.Find(CachedAircraftUpper);
	for (int32 I = 0; I < MaxLayers; ++I)
	{
		if (Engine && I < Engine->Layers.Num())
		{
			const FLayer& L = Engine->Layers[I];
			const float D = GTAudio::EngineDrive(Drive, SpeedLevel, L.SpeedWeight);
			FrameLoops[SlotEngine + I] = {L.Pcm, L.Gain.At(D) * EngineLevel * SfxGain, L.Pitch.At(D) * PitchScale * BrakeSound.PitchScale, 0.f};
		}
		else
		{
			FrameLoops[SlotEngine + I] = {nullptr, 0.f, 1.f, 0.f};
		}
	}
	FrameLoops[SlotWind] = {WindPcm, GTAudio::WindLevel(SpeedLevel) * WindGain * EngineLevel * SfxGain, WindPitch.At(SpeedLevel), 0.f};

	// [Gemini GEM-AUDIO] Commit all 8 loop slots and any triggered WAV cues under 1 single mutex lock.
	MixWave->CommitFrame(FrameLoops, FrameShots);

	if (SynthWave)
	{
		// No recorded engine for this aircraft: the procedural synth plays it (and the wind too when there is no wind file).
		GTFlightAudio::FEngineState E;
		const bool bSynthEngine = !Engine || Engine->Layers.Num() == 0;
		E.Kind = bSynthEngine ? static_cast<GTFlightAudio::EEngine>(Engine ? Engine->SynthKind : CachedDefaultSynth) : GTFlightAudio::EEngine::None;
		E.Power = Drive;
		E.Speed = WindPcm ? 0.f : SpeedLevel;
		E.BrakePitch = BrakeSound.PitchScale;
		E.BrakeRush = BrakeSound.RushGain;
		E.BrakeRushHz = BrakeSound.RushHz;
		// [Gemini GEM-AUDIO] Wire afterburner boost roar, G-load aero buffet, and low-AGL ground rush into GTFlightSynth.
		E.Boost = BoostAmount;
		if (bRunActive && S.State == EGTFlowState::Fly && !S.Live.bCrashed)
		{
			const float LoadG = static_cast<float>(Pawn->GetRun().GetLoadFactor());
			const float GLoadRaw = FMath::Clamp((LoadG - 1.5f) / 3.5f, 0.f, 1.f);
			E.GLoad = GLoadRaw * (0.35f + 0.65f * SpeedLevel);
			if (S.Live.bAglKnown)
			{
				const float MaxRushAgl = bFixedWing ? 45.f : 18.f;
				const float MinRushAgl = bFixedWing ? 8.f : 4.f;
				const float AglT = 1.f - FMath::Clamp((static_cast<float>(S.Live.AglM) - MinRushAgl) / (MaxRushAgl - MinRushAgl), 0.f, 1.f);
				E.GroundRush = AglT * AglT * SpeedLevel;
			}
		}
		// ANTIPODE (2026-12-08): the hypersonic layers and the two one-shots (the Mach 3.5 engine clunk, the Mach 1 sonic boom).
		if (Pawn)
		{
			const GTArcade::FHyperOutput& Hy = Pawn->GetHyper();
			E.Whistle = static_cast<float>(Hy.Whistle);
			E.Duck = static_cast<float>(Hy.HighDuck);
			E.SubBass = static_cast<float>(Hy.SubBass);
			E.Creak = static_cast<float>(Hy.Creak);
			E.Rumble = static_cast<float>(Hy.Rumble);
			E.Roar = static_cast<float>(Hy.Roar);
			E.Drone = static_cast<float>(Hy.Drone);
			E.Pitch = static_cast<float>(Hy.EnginePitch);
			if (!bHyperSeen || Hy.BoomCount < HyperBoomSeen || Hy.ModeSwitchCount < HyperModeSeen) { bHyperSeen = true; HyperBoomSeen = Hy.BoomCount; HyperModeSeen = Hy.ModeSwitchCount; }
			if (Hy.BoomCount != HyperBoomSeen) { HyperBoomSeen = Hy.BoomCount; SynthWave->QueueCue(GTFlightAudio::ECue::SonicBoom, 1.f); }
			if (Hy.ModeSwitchCount != HyperModeSeen) { HyperModeSeen = Hy.ModeSwitchCount; SynthWave->QueueCue(GTFlightAudio::ECue::Clunk, 1.f); }
		}
		E.Volume = EngineLevel;
		SynthWave->SetEngine(E);
		if (RivalSynthWave)
		{
			// ARCADE Versus: pilot 2's engine, with the afterburner, from the Versus status (its own aircraft is not the pawn).
			const GTArcade::Versus::FStatus& VS = GTArcade::Versus::StatusRef();
			RivalLevel = GTAudio::Smooth(RivalLevel, (VS.bRivalEngine && bRuns) ? 1.f : 0.f, Dt, VS.bRivalEngine ? 0.4f : 0.15f);
			GTFlightAudio::FEngineState RE;
			RE.Kind = static_cast<GTFlightAudio::EEngine>(Engine && Engine->SynthKind ? Engine->SynthKind : CachedDefaultSynth);
			RE.Power = VS.RivalThrust;
			RE.Speed = VS.RivalSpeed;
			RE.Boost = VS.RivalBoost;
			RE.Volume = RivalLevel * 0.55f;
			RivalSynthWave->SetEngine(RE);
		}
	}
}
