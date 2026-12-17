#pragma once

#include "CoreMinimal.h"

/**
 * Engine-independent arcade sound synthesiser for the flight minigame: retro cue jingles plus a continuous engine
 * loop per airframe class. Everything is generated procedurally (no audio assets) as 48 kHz mono float samples, so it
 * is deterministic for a given seed and testable outside Unreal. Not thread-safe: the owner serialises access.
 */
namespace GTFlightAudio
{
	enum class ECue : uint8
	{
		MenuMove, MenuSelect, MenuBack,
		CountBeep, CountGo,
		Gate, Bullseye, Ring, Boost, Bump, Crash,
		TimeWarn, TimeUp, Finish, NewBest,
		Type, Delete, Toggle, Error, Saved,
		// TARGET ACQUISITION (Flow/GTAcqFeedback.h): the pitch argument rises with the tile index for AcqReveal and AcqOk.
		AcqReveal, AcqGo, AcqOk, AcqWrong, AcqTimeout, AcqSuccess, AcqWarn,
		// ANTIPODE hypersonic (GTArcadeHypersonic.h): the dual-mode engine transition at Mach 3.5 (mechanical clunk and a deep roar) and the sonic boom at Mach 1.
		Clunk, SonicBoom,
		Count
	};

	enum class EEngine : uint8 { None, SmallRotor, LargeRotor, Prop, Jet, PropLegacy };   // PropLegacy: the original PETREL buzz, kept only for the audition renders (Tools/audio_audition)

	struct FEngineState
	{
		EEngine Kind = EEngine::None;
		/** Throttle / thrust, 0..1. */
		float Power = 0.f;
		/** Airspeed as a fraction of the airframe's maximum, 0..1 (drives wind noise). */
		float Speed = 0.f;
		/** Boost intensity, 0..1. */
		float Boost = 0.f;
		float Volume = 1.f;
		float BrakePitch = 1.f;
		float BrakeRush = 0.f;
		float BrakeRushHz = 1000.f;
		// [Gemini GEM-AUDIO] High-G aerodynamic buffet roar (0..1) and low-AGL ground rush presence (0..1).
		float GLoad = 0.f;
		float GroundRush = 0.f;
		// ANTIPODE hypersonic layers, 0..1 each (FHyperOutput): the eerie whistle around Mach 1, highs ducked while outrunning the sound, sub-bass rumble, airframe creaks.
		float Whistle = 0.f;
		float Duck = 0.f;
		float SubBass = 0.f;
		float Creak = 0.f;
		// ANTIPODE engine sound by Mach: transonic rumble, supersonic roar, hypersonic drone (0..1) and the jet tone's pitch multiplier (1 = as authored).
		float Rumble = 0.f;
		float Roar = 0.f;
		float Drone = 0.f;
		float Pitch = 1.f;
	};

	class GROUNDTRUTH_API FSynth
	{
	public:
		static constexpr int32 SampleRate = 48000;
		static constexpr int32 MaxVoices = 12;
		static constexpr float MasterGain = 0.5f;

		FSynth() { Reset(1); }
		void Reset(uint32 Seed);
		void SetEngine(const FEngineState& State) { EngineTarget = State; }
		/** Pitch scales every note of the cue (1 = as authored). Steals the oldest voice when all are busy. */
		void Trigger(ECue Cue, float Pitch = 1.f);
		/** Writes NumFrames mono samples in [-1, 1]. */
		void Render(float* Out, int32 NumFrames);
		int32 ActiveVoices() const;
		/** Seconds until the cue's last voice ends. */
		static float CueDuration(ECue Cue);

	private:
		enum class EWave : uint8 { Square, Triangle, Saw, Sine, Noise };

		struct FLayer
		{
			EWave Wave = EWave::Square;
			float BaseHz = 440.f;
			/** Frequency (or noise cutoff) ratio reached by the end of the layer. */
			float GlideRatio = 1.f;
			float StepSeconds = 0.f;
			int8 Steps[8] = {};
			int8 NumSteps = 1;
			/** Ring-out after the last note starts. */
			float TailSeconds = 0.1f;
			float Gain = 0.2f;
			/** Exponential amplitude decay per note, 1/s. */
			float Decay = 10.f;
			float Duty = 0.5f;
		};

		struct FVoice
		{
			const FLayer* Layer = nullptr;
			float Pitch = 1.f;
			int32 Sample = 0;
			int32 TotalSamples = 0;
			int32 StepSamples = 0;
			int32 Step = -1;
			uint32 Age = 0;
			double Phase = 0.0;
			float NoteHz = 0.f;
			float Glide = 1.f;
			float GlideMul = 1.f;
			float Env = 0.f;
			float EnvMul = 1.f;
			float Lowpass = 0.f;
		};

		static const FLayer* CueLayers(ECue Cue, int32& OutCount);
		float RenderVoice(FVoice& Voice);
		void UpdateEngineControl(int32 BlockFrames);
		float RenderEngine();
		float RenderBrakeRush();
		float Noise();

		FVoice Voices[MaxVoices];
		uint32 NextAge = 1;
		uint32 NoiseState = 1;

		FEngineState EngineTarget;
		FEngineState Engine;
		EEngine EngineKind = EEngine::None;
		float EngineLevel = 0.f;
		double EnginePhase[4] = {};
		float EngineFilter[5] = {};
		/** Control-rate engine coefficients. */
		float EngineHz = 0.f;
		float BrakeHighFilter = 0.f, BrakeLowFilter = 0.f;
		float BrakeHighCoef = 0.f, BrakeLowCoef = 0.f, BrakeNorm = 0.f;
		/** PETREL's propeller: the spooled power (the shaft cannot change speed as fast as the stick), a slow rpm wobble, a twin-blade clock and the output low-pass. */
		float PropPower = 0.f, PropWobble = 0.f, PropLp[2] = {}, PropLpCoef = 0.f;
		double PropClock = 0.0;
		float NoiseCoef[4] = {};
		float NoiseNorm[4] = {};
		// [Gemini GEM-AUDIO] Bandpass (high LP minus low LP) for G-load aero roar + LP for low-AGL ground rush.
		float AeroFilterHigh = 0.f;
		float AeroFilterLow = 0.f;
		float GroundFilter = 0.f;
		float AeroHighCoef = 0.f;
		float AeroHighNorm = 0.f;
		float AeroLowCoef = 0.f;
		float GroundCoef = 0.f;
		float GroundNorm = 0.f;
		// Hypersonic layers: whistle and sub-bass phases, the duck low-pass, the airframe creak voice.
		double HyperPhase[3] = {};
		double SubPhase = 0.0;
		double CreakPhase = 0.0;
		double DronePhase = 0.0, DronePhase2 = 0.0, RumblePhase = 0.0;
		float DuckFilter = 0.f;
		float DuckCoef = 1.f;
		float CreakEnv = 0.f;
		float CreakHz = 200.f;
		float CreakAmp = 0.f;
	};
}
