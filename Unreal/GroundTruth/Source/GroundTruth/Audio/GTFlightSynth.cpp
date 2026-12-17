#include "Audio/GTFlightSynth.h"
#include "Audio/GTPropSound.h"

namespace GTFlightAudio
{
	namespace
	{
		constexpr double TwoPi = 6.283185307179586;
		constexpr int32 ControlBlock = 32;

		float PolyBlep(double T, double Dt)
		{
			if (T < Dt)
			{
				const double X = T / Dt;
				return static_cast<float>(X + X - X * X - 1.0);
			}
			if (T > 1.0 - Dt)
			{
				const double X = (T - 1.0) / Dt;
				return static_cast<float>(X * X + X + X + 1.0);
			}
			return 0.f;
		}

		float Saw(double T, double Dt) { return static_cast<float>(2.0 * T - 1.0) - PolyBlep(T, Dt); }

		/** Band-limited pulse with its DC offset removed. */
		float Pulse(double T, double Dt, double Duty)
		{
			double Shifted = T + 1.0 - Duty;
			if (Shifted >= 1.0) { Shifted -= 1.0; }
			const float Naive = T < Duty ? 1.f : -1.f;
			return Naive + PolyBlep(T, Dt) - PolyBlep(Shifted, Dt) - static_cast<float>(2.0 * Duty - 1.0);
		}

		float Triangle(double T) { return static_cast<float>(4.0 * FMath::Abs(T - 0.5) - 1.0); }

		/** Smooth saturation (Pade tanh) so stacked cues never exceed full scale. */
		float SoftClip(float X)
		{
			if (X >= 3.f) { return 1.f; }
			if (X <= -3.f) { return -1.f; }
			return X * (27.f + X * X) / (27.f + 9.f * X * X);
		}

		double Advance(double& Phase, double Dt)
		{
			Phase += Dt;
			if (Phase >= 1.0) { Phase -= 1.0; }
			return Phase;
		}

		float OnePoleCoef(double Hz)
		{
			return static_cast<float>(1.0 - FMath::Exp(-TwoPi * FMath::Clamp(Hz, 1.0, 20000.0) / FSynth::SampleRate));
		}
	}

	const FSynth::FLayer* FSynth::CueLayers(ECue Cue, int32& OutCount)
	{
		using W = EWave;
		// Retro arcade palette: pulse/triangle arpeggios for rewards, filtered noise sweeps for impacts and boost.
		static const FLayer MenuMove[] = {{.Wave = W::Square, .BaseHz = 880.f, .TailSeconds = 0.05f, .Gain = 0.14f, .Decay = 45.f, .Duty = 0.25f}};
		static const FLayer MenuSelect[] = {
			{.Wave = W::Square, .BaseHz = 659.25f, .StepSeconds = 0.05f, .Steps = {0, 7, 12}, .NumSteps = 3, .TailSeconds = 0.14f, .Gain = 0.18f, .Decay = 16.f}};
		static const FLayer MenuBack[] = {
			{.Wave = W::Square, .BaseHz = 659.25f, .StepSeconds = 0.05f, .Steps = {7, 0}, .NumSteps = 2, .TailSeconds = 0.1f, .Gain = 0.16f, .Decay = 20.f}};
		static const FLayer CountBeep[] = {
			{.Wave = W::Square, .BaseHz = 440.f, .TailSeconds = 0.2f, .Gain = 0.2f, .Decay = 10.f},
			{.Wave = W::Triangle, .BaseHz = 220.f, .TailSeconds = 0.2f, .Gain = 0.2f, .Decay = 10.f}};
		static const FLayer CountGo[] = {
			{.Wave = W::Square, .BaseHz = 880.f, .TailSeconds = 0.5f, .Gain = 0.2f, .Decay = 4.f},
			{.Wave = W::Triangle, .BaseHz = 440.f, .StepSeconds = 0.06f, .Steps = {0, 12}, .NumSteps = 2, .TailSeconds = 0.45f, .Gain = 0.24f, .Decay = 4.f}};
		static const FLayer Gate[] = {
			{.Wave = W::Square, .BaseHz = 523.25f, .StepSeconds = 0.045f, .Steps = {0, 4, 7, 12}, .NumSteps = 4, .TailSeconds = 0.18f, .Gain = 0.17f, .Decay = 14.f},
			{.Wave = W::Triangle, .BaseHz = 261.63f, .StepSeconds = 0.09f, .Steps = {0, 7}, .NumSteps = 2, .TailSeconds = 0.2f, .Gain = 0.2f, .Decay = 10.f}};
		static const FLayer Bullseye[] = {
			{.Wave = W::Square, .BaseHz = 1046.5f, .StepSeconds = 0.035f, .Steps = {0, 7, 12, 19, 24}, .NumSteps = 5, .TailSeconds = 0.25f, .Gain = 0.12f, .Decay = 10.f, .Duty = 0.25f},
			{.Wave = W::Sine, .BaseHz = 2093.f, .GlideRatio = 1.5f, .TailSeconds = 0.4f, .Gain = 0.07f, .Decay = 6.f}};
		static const FLayer Ring[] = {
			{.Wave = W::Triangle, .BaseHz = 1318.5f, .StepSeconds = 0.04f, .Steps = {0, 5, 12}, .NumSteps = 3, .TailSeconds = 0.2f, .Gain = 0.2f, .Decay = 12.f},
			{.Wave = W::Sine, .BaseHz = 2637.f, .TailSeconds = 0.25f, .Gain = 0.06f, .Decay = 12.f}};
		static const FLayer Boost[] = {
			{.Wave = W::Noise, .BaseHz = 300.f, .GlideRatio = 8.f, .TailSeconds = 0.4f, .Gain = 0.3f, .Decay = 4.f},
			{.Wave = W::Saw, .BaseHz = 110.f, .GlideRatio = 2.5f, .TailSeconds = 0.35f, .Gain = 0.12f, .Decay = 5.f}};
		static const FLayer Bump[] = {
			{.Wave = W::Noise, .BaseHz = 900.f, .GlideRatio = 0.2f, .TailSeconds = 0.25f, .Gain = 0.45f, .Decay = 14.f},
			{.Wave = W::Square, .BaseHz = 140.f, .GlideRatio = 0.5f, .TailSeconds = 0.2f, .Gain = 0.2f, .Decay = 16.f}};
		static const FLayer Crash[] = {
			{.Wave = W::Noise, .BaseHz = 1800.f, .GlideRatio = 1.f / 30.f, .TailSeconds = 1.1f, .Gain = 0.55f, .Decay = 3.f},
			{.Wave = W::Square, .BaseHz = 220.f, .GlideRatio = 40.f / 220.f, .TailSeconds = 0.8f, .Gain = 0.2f, .Decay = 4.f}};
		static const FLayer TimeWarn[] = {{.Wave = W::Square, .BaseHz = 987.77f, .TailSeconds = 0.08f, .Gain = 0.16f, .Decay = 30.f, .Duty = 0.25f}};
		static const FLayer TimeUp[] = {
			{.Wave = W::Square, .BaseHz = 392.f, .StepSeconds = 0.12f, .Steps = {0, -4, -7, -12}, .NumSteps = 4, .TailSeconds = 0.4f, .Gain = 0.18f, .Decay = 5.f},
			{.Wave = W::Triangle, .BaseHz = 196.f, .StepSeconds = 0.12f, .Steps = {0, -4, -7, -12}, .NumSteps = 4, .TailSeconds = 0.4f, .Gain = 0.2f, .Decay = 5.f}};
		static const FLayer Finish[] = {
			{.Wave = W::Square, .BaseHz = 523.25f, .StepSeconds = 0.11f, .Steps = {0, 4, 7, 12, 7, 12}, .NumSteps = 6, .TailSeconds = 0.5f, .Gain = 0.16f, .Decay = 4.f},
			{.Wave = W::Triangle, .BaseHz = 261.63f, .StepSeconds = 0.11f, .Steps = {0, 4, 7, 12, 7, 12}, .NumSteps = 6, .TailSeconds = 0.5f, .Gain = 0.2f, .Decay = 4.f}};
		static const FLayer NewBest[] = {
			{.Wave = W::Square, .BaseHz = 783.99f, .StepSeconds = 0.07f, .Steps = {0, 4, 7, 12, 16, 19, 24}, .NumSteps = 7, .TailSeconds = 0.5f, .Gain = 0.13f, .Decay = 5.f, .Duty = 0.25f},
			{.Wave = W::Triangle, .BaseHz = 392.f, .StepSeconds = 0.16f, .Steps = {0, 7, 12}, .NumSteps = 3, .TailSeconds = 0.5f, .Gain = 0.2f, .Decay = 5.f}};
		static const FLayer Type[] = {{.Wave = W::Square, .BaseHz = 1200.f, .TailSeconds = 0.03f, .Gain = 0.1f, .Decay = 80.f, .Duty = 0.25f}};
		static const FLayer Delete[] = {{.Wave = W::Square, .BaseHz = 600.f, .GlideRatio = 0.6f, .TailSeconds = 0.05f, .Gain = 0.1f, .Decay = 50.f}};
		static const FLayer Toggle[] = {
			{.Wave = W::Square, .BaseHz = 700.f, .StepSeconds = 0.03f, .Steps = {0, 5}, .NumSteps = 2, .TailSeconds = 0.06f, .Gain = 0.12f, .Decay = 40.f}};
		static const FLayer Error[] = {
			{.Wave = W::Square, .BaseHz = 180.f, .StepSeconds = 0.09f, .Steps = {0, 0}, .NumSteps = 2, .TailSeconds = 0.12f, .Gain = 0.18f, .Decay = 12.f}};
		static const FLayer Saved[] = {
			{.Wave = W::Triangle, .BaseHz = 783.99f, .StepSeconds = 0.06f, .Steps = {0, 4, 7, 12}, .NumSteps = 4, .TailSeconds = 0.3f, .Gain = 0.2f, .Decay = 8.f},
			{.Wave = W::Square, .BaseHz = 392.f, .StepSeconds = 0.08f, .Steps = {0, 7, 12}, .NumSteps = 3, .TailSeconds = 0.3f, .Gain = 0.1f, .Decay = 8.f}};

		// TARGET ACQUISITION. Right answers rise and sparkle; a wrong input is low, dissonant and noisy; a timeout is a soft slow fall; the full success is the biggest rising run.
		static const FLayer AcqReveal[] = {
			{.Wave = W::Triangle, .BaseHz = 659.25f, .TailSeconds = 0.09f, .Gain = 0.18f, .Decay = 26.f}};
		static const FLayer AcqGo[] = {
			{.Wave = W::Square, .BaseHz = 880.f, .StepSeconds = 0.07f, .Steps = {0, 7}, .NumSteps = 2, .TailSeconds = 0.3f, .Gain = 0.16f, .Decay = 8.f},
			{.Wave = W::Triangle, .BaseHz = 440.f, .StepSeconds = 0.07f, .Steps = {0, 7}, .NumSteps = 2, .TailSeconds = 0.3f, .Gain = 0.2f, .Decay = 8.f}};
		static const FLayer AcqOk[] = {
			{.Wave = W::Square, .BaseHz = 659.25f, .StepSeconds = 0.045f, .Steps = {0, 12}, .NumSteps = 2, .TailSeconds = 0.16f, .Gain = 0.15f, .Decay = 16.f, .Duty = 0.25f},
			{.Wave = W::Sine, .BaseHz = 1318.5f, .TailSeconds = 0.22f, .Gain = 0.08f, .Decay = 12.f}};
		static const FLayer AcqWrong[] = {
			{.Wave = W::Square, .BaseHz = 130.81f, .StepSeconds = 0.11f, .Steps = {0, -1}, .NumSteps = 2, .TailSeconds = 0.3f, .Gain = 0.22f, .Decay = 5.f},
			{.Wave = W::Saw, .BaseHz = 98.f, .GlideRatio = 0.6f, .TailSeconds = 0.4f, .Gain = 0.16f, .Decay = 5.f},
			{.Wave = W::Noise, .BaseHz = 900.f, .GlideRatio = 0.15f, .TailSeconds = 0.35f, .Gain = 0.32f, .Decay = 9.f}};
		static const FLayer AcqTimeout[] = {
			{.Wave = W::Triangle, .BaseHz = 440.f, .StepSeconds = 0.14f, .Steps = {0, -3, -7, -12}, .NumSteps = 4, .TailSeconds = 0.5f, .Gain = 0.22f, .Decay = 5.f},
			{.Wave = W::Sine, .BaseHz = 220.f, .GlideRatio = 0.5f, .TailSeconds = 0.7f, .Gain = 0.12f, .Decay = 4.f}};
		static const FLayer AcqSuccess[] = {
			{.Wave = W::Square, .BaseHz = 523.25f, .StepSeconds = 0.07f, .Steps = {0, 4, 7, 12, 16, 19, 24}, .NumSteps = 7, .TailSeconds = 0.8f, .Gain = 0.14f, .Decay = 4.f, .Duty = 0.25f},
			{.Wave = W::Triangle, .BaseHz = 261.63f, .StepSeconds = 0.14f, .Steps = {0, 7, 12, 19}, .NumSteps = 4, .TailSeconds = 0.8f, .Gain = 0.2f, .Decay = 4.f},
			{.Wave = W::Sine, .BaseHz = 2093.f, .GlideRatio = 1.5f, .TailSeconds = 0.8f, .Gain = 0.07f, .Decay = 4.f}};
		static const FLayer AcqWarn[] = {
			{.Wave = W::Triangle, .BaseHz = 1174.66f, .StepSeconds = 0.09f, .Steps = {0, 0}, .NumSteps = 2, .TailSeconds = 0.07f, .Gain = 0.16f, .Decay = 30.f}};

		// ANTIPODE: the Mach 3.5 engine mode change (a hard mechanical clunk, a metallic ring, then a deep bass roar that swells and falls away) and the Mach 1 sonic boom (a crack, a body-thump N-wave and a long sub rumble).
		static const FLayer Clunk[] = {
			{.Wave = W::Square, .BaseHz = 95.f, .GlideRatio = 0.35f, .TailSeconds = 0.22f, .Gain = 0.5f, .Decay = 20.f},
			{.Wave = W::Noise, .BaseHz = 900.f, .GlideRatio = 0.12f, .TailSeconds = 0.18f, .Gain = 0.4f, .Decay = 26.f},
			{.Wave = W::Triangle, .BaseHz = 310.f, .GlideRatio = 0.9f, .TailSeconds = 0.5f, .Gain = 0.12f, .Decay = 9.f},
			{.Wave = W::Saw, .BaseHz = 48.f, .GlideRatio = 0.7f, .TailSeconds = 1.5f, .Gain = 0.32f, .Decay = 2.2f},
			{.Wave = W::Noise, .BaseHz = 260.f, .GlideRatio = 0.5f, .TailSeconds = 1.6f, .Gain = 0.38f, .Decay = 2.0f}};
		static const FLayer SonicBoom[] = {
			{.Wave = W::Noise, .BaseHz = 6000.f, .GlideRatio = 0.04f, .TailSeconds = 0.18f, .Gain = 0.7f, .Decay = 30.f},
			{.Wave = W::Noise, .BaseHz = 1400.f, .GlideRatio = 1.f / 30.f, .TailSeconds = 1.4f, .Gain = 0.75f, .Decay = 3.0f},
			{.Wave = W::Sine, .BaseHz = 82.f, .GlideRatio = 0.4f, .TailSeconds = 1.3f, .Gain = 0.62f, .Decay = 3.5f},
			{.Wave = W::Square, .BaseHz = 41.f, .GlideRatio = 0.6f, .TailSeconds = 1.0f, .Gain = 0.3f, .Decay = 5.f}};

		struct FCueDef { const FLayer* Layers; int32 Count; };
#define GT_CUE(Name) {Name, UE_ARRAY_COUNT(Name)}
		static const FCueDef Table[] = {
			GT_CUE(MenuMove), GT_CUE(MenuSelect), GT_CUE(MenuBack),
			GT_CUE(CountBeep), GT_CUE(CountGo),
			GT_CUE(Gate), GT_CUE(Bullseye), GT_CUE(Ring), GT_CUE(Boost), GT_CUE(Bump), GT_CUE(Crash),
			GT_CUE(TimeWarn), GT_CUE(TimeUp), GT_CUE(Finish), GT_CUE(NewBest),
			GT_CUE(Type), GT_CUE(Delete), GT_CUE(Toggle), GT_CUE(Error), GT_CUE(Saved),
			GT_CUE(AcqReveal), GT_CUE(AcqGo), GT_CUE(AcqOk), GT_CUE(AcqWrong), GT_CUE(AcqTimeout), GT_CUE(AcqSuccess), GT_CUE(AcqWarn),
			GT_CUE(Clunk), GT_CUE(SonicBoom)};
#undef GT_CUE
		static_assert(UE_ARRAY_COUNT(Table) == static_cast<int32>(ECue::Count), "Every cue needs a definition");

		const int32 Index = static_cast<int32>(Cue);
		if (Index < 0 || Index >= static_cast<int32>(ECue::Count))
		{
			OutCount = 0;
			return nullptr;
		}
		OutCount = Table[Index].Count;
		return Table[Index].Layers;
	}

	float FSynth::CueDuration(ECue Cue)
	{
		int32 Count = 0;
		const FLayer* Layers = CueLayers(Cue, Count);
		float Longest = 0.f;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const FLayer& L = Layers[Index];
			Longest = FMath::Max(Longest, static_cast<float>(FMath::Max(L.NumSteps - 1, 0)) * L.StepSeconds + L.TailSeconds);
		}
		return Longest;
	}

	void FSynth::Reset(uint32 Seed)
	{
		for (FVoice& Voice : Voices) { Voice = FVoice(); }
		NextAge = 1;
		NoiseState = Seed != 0 ? Seed : 0x6D2B79F5u;
		EngineTarget = FEngineState();
		Engine = FEngineState();
		EngineKind = EEngine::None;
		EngineLevel = 0.f;
		for (double& Phase : EnginePhase) { Phase = 0.0; }
		for (float& Filter : EngineFilter) { Filter = 0.f; }
		EngineHz = 0.f;
		BrakeHighFilter = BrakeLowFilter = 0.f;
		PropPower = PropWobble = PropLp[0] = PropLp[1] = PropLpCoef = 0.f;
		PropClock = 0.0;
		for (int32 Index = 0; Index < 4; ++Index)
		{
			NoiseCoef[Index] = 0.f;
			NoiseNorm[Index] = 0.f;
		}
		// [Gemini GEM-AUDIO] Reset aero bandpass & ground-rush filter states.
		AeroFilterHigh = 0.f;
		AeroFilterLow = 0.f;
		GroundFilter = 0.f;
		AeroHighCoef = 0.f;
		AeroHighNorm = 0.f;
		AeroLowCoef = 0.f;
		GroundCoef = 0.f;
		GroundNorm = 0.f;
	}

	float FSynth::Noise()
	{
		NoiseState ^= NoiseState << 13;
		NoiseState ^= NoiseState >> 17;
		NoiseState ^= NoiseState << 5;
		return static_cast<float>(static_cast<double>(NoiseState) * (2.0 / 4294967296.0) - 1.0);
	}

	void FSynth::Trigger(ECue Cue, float Pitch)
	{
		int32 Count = 0;
		const FLayer* Layers = CueLayers(Cue, Count);
		for (int32 LayerIndex = 0; LayerIndex < Count; ++LayerIndex)
		{
			FVoice* Slot = nullptr;
			for (FVoice& Voice : Voices)
			{
				if (!Voice.Layer)
				{
					Slot = &Voice;
					break;
				}
				if (!Slot || Voice.Age < Slot->Age) { Slot = &Voice; }
			}
			const FLayer& L = Layers[LayerIndex];
			FVoice& V = *Slot;
			V = FVoice();
			V.Layer = &L;
			V.Pitch = FMath::Clamp(Pitch, 0.1f, 8.f);
			V.StepSamples = FMath::Max(1, FMath::RoundToInt(L.StepSeconds * SampleRate));
			V.TotalSamples = FMath::Max(L.NumSteps - 1, 0) * V.StepSamples + FMath::Max(1, FMath::RoundToInt(L.TailSeconds * SampleRate));
			V.Age = NextAge++;
			V.GlideMul = static_cast<float>(FMath::Pow(static_cast<double>(FMath::Max(L.GlideRatio, 0.001f)), 1.0 / V.TotalSamples));
			V.EnvMul = static_cast<float>(FMath::Exp(-static_cast<double>(L.Decay) / SampleRate));
		}
	}

	int32 FSynth::ActiveVoices() const
	{
		int32 Count = 0;
		for (const FVoice& Voice : Voices) { Count += Voice.Layer ? 1 : 0; }
		return Count;
	}

	float FSynth::RenderVoice(FVoice& V)
	{
		if (!V.Layer) { return 0.f; }
		if (V.Sample >= V.TotalSamples)
		{
			V.Layer = nullptr;
			return 0.f;
		}
		const FLayer& L = *V.Layer;
		const int32 Step = FMath::Min(V.Sample / V.StepSamples, FMath::Max(L.NumSteps - 1, 0));
		if (Step != V.Step)
		{
			V.Step = Step;
			V.NoteHz = L.BaseHz * V.Pitch * static_cast<float>(FMath::Pow(2.0, L.Steps[Step] / 12.0));
			V.Env = 1.f;
		}
		const double Hz = static_cast<double>(V.NoteHz) * V.Glide;
		const double Dt = FMath::Min(Hz / SampleRate, 0.45);
		float Osc = 0.f;
		switch (L.Wave)
		{
		case EWave::Square: Osc = Pulse(V.Phase, Dt, L.Duty); break;
		case EWave::Triangle: Osc = Triangle(V.Phase); break;
		case EWave::Saw: Osc = Saw(V.Phase, Dt); break;
		case EWave::Sine: Osc = static_cast<float>(FMath::Sin(TwoPi * V.Phase)); break;
		case EWave::Noise:
		{
			// The glide sweeps the cutoff; normalising keeps loudness steady as it moves.
			const float Coef = OnePoleCoef(Hz);
			V.Lowpass += Coef * (Noise() - V.Lowpass);
			Osc = V.Lowpass * static_cast<float>(FMath::Sqrt((2.0 - Coef) / Coef)) * 0.577f;
			break;
		}
		}
		const float Attack = FMath::Min(1.f, static_cast<float>(V.Sample - Step * V.StepSamples) / (0.002f * SampleRate));
		const float Release = FMath::Min(1.f, static_cast<float>(V.TotalSamples - V.Sample) / (0.006f * SampleRate));
		const float Out = Osc * L.Gain * V.Env * Attack * Release;
		V.Env *= V.EnvMul;
		V.Glide *= V.GlideMul;
		Advance(V.Phase, Dt);
		++V.Sample;
		return Out;
	}

	void FSynth::UpdateEngineControl(int32 BlockFrames)
	{
		const float Smooth = static_cast<float>(1.0 - FMath::Exp(-static_cast<double>(BlockFrames) / (0.06 * SampleRate)));
		const bool bSwitching = EngineTarget.Kind != EngineKind;
		const float TargetLevel = bSwitching ? 0.f : FMath::Clamp(EngineTarget.Volume, 0.f, 1.f);
		EngineLevel += (TargetLevel - EngineLevel) * Smooth;
		if (bSwitching && EngineLevel < 0.002f)
		{
			// Faded out: swap the engine voice and fade the new one in from rest.
			EngineKind = EngineTarget.Kind;
			EngineLevel = 0.f;
			for (double& Phase : EnginePhase) { Phase = 0.0; }
			for (float& Filter : EngineFilter) { Filter = 0.f; }
			AeroFilterHigh = 0.f;
			AeroFilterLow = 0.f;
			GroundFilter = 0.f;
		}
		Engine.Power += (FMath::Clamp(EngineTarget.Power, 0.f, 1.f) - Engine.Power) * Smooth;
		Engine.Speed += (FMath::Clamp(EngineTarget.Speed, 0.f, 1.f) - Engine.Speed) * Smooth;
		Engine.Boost += (FMath::Clamp(EngineTarget.Boost, 0.f, 1.f) - Engine.Boost) * Smooth;
		Engine.BrakePitch += (EngineTarget.BrakePitch - Engine.BrakePitch) * Smooth;
		Engine.BrakeRush += (EngineTarget.BrakeRush - Engine.BrakeRush) * Smooth;
		if (Engine.BrakeRush > 0.0001f)
		{
			if (EngineTarget.BrakeRush > 0.f)
			{
				Engine.BrakeRushHz += (EngineTarget.BrakeRushHz - Engine.BrakeRushHz) * Smooth;
			}
			BrakeHighCoef = OnePoleCoef(Engine.BrakeRushHz);
			BrakeLowCoef = OnePoleCoef(Engine.BrakeRushHz * 0.25);
			BrakeNorm = static_cast<float>(FMath::Sqrt((2.0 - BrakeHighCoef) / BrakeHighCoef) * 0.577);
		}
		Engine.GLoad += (FMath::Clamp(EngineTarget.GLoad, 0.f, 1.f) - Engine.GLoad) * Smooth;
		Engine.GroundRush += (FMath::Clamp(EngineTarget.GroundRush, 0.f, 1.f) - Engine.GroundRush) * Smooth;
		Engine.Whistle += (FMath::Clamp(EngineTarget.Whistle, 0.f, 1.f) - Engine.Whistle) * Smooth;
		Engine.Duck += (FMath::Clamp(EngineTarget.Duck, 0.f, 1.f) - Engine.Duck) * Smooth;
		Engine.SubBass += (FMath::Clamp(EngineTarget.SubBass, 0.f, 1.f) - Engine.SubBass) * Smooth;
		Engine.Creak += (FMath::Clamp(EngineTarget.Creak, 0.f, 1.f) - Engine.Creak) * Smooth;
		Engine.Rumble += (FMath::Clamp(EngineTarget.Rumble, 0.f, 1.f) - Engine.Rumble) * Smooth;
		Engine.Roar += (FMath::Clamp(EngineTarget.Roar, 0.f, 1.f) - Engine.Roar) * Smooth;
		Engine.Drone += (FMath::Clamp(EngineTarget.Drone, 0.f, 1.f) - Engine.Drone) * Smooth;
		Engine.Pitch += (FMath::Clamp(EngineTarget.Pitch, 0.4f, 1.f) - Engine.Pitch) * Smooth;
		DuckCoef = OnePoleCoef(FMath::Lerp(16000.0, 450.0, static_cast<double>(Engine.Duck)));
		// An airframe creak now and then (only with the Creak layer up, so every other aircraft stays bit-identical): a stick-slip groan that falls in pitch.
		if (Engine.Creak > 0.001f)
		{
			CreakEnv *= static_cast<float>(FMath::Exp(-static_cast<double>(BlockFrames) / (0.2 * SampleRate)));
			if (CreakEnv < 0.02f && Noise() * 0.5f + 0.5f < Engine.Creak * 0.0004f)
			{
				CreakEnv = 1.f;
				CreakHz = 120.f + 160.f * (Noise() * 0.5f + 0.5f);
				CreakAmp = 0.5f + 0.5f * (Noise() * 0.5f + 0.5f);
			}
			CreakHz *= 0.9998f;
		}
		else { CreakEnv = 0.f; }

		{
			// The propeller spools: about 0.3 s up and 0.5 s down, so a stick move is heard as the shaft speeding up or slowing down, never as a step; and its speed drifts a fraction of a percent.
			const float Target = FMath::Clamp(Engine.Power, 0.f, 1.f);
			PropPower = static_cast<float>(GTPropSound::SpoolStep(PropPower, Target, static_cast<double>(BlockFrames) / SampleRate));
			PropClock += static_cast<double>(BlockFrames) / SampleRate;
			PropWobble = static_cast<float>(GTPropSound::Drift(PropClock));
			PropLpCoef = OnePoleCoef(3000.0);
		}
		const double P = Engine.Power;
		double EngineNoiseHz = 2500.0;
		double RoarHz = 800.0;
		switch (EngineKind)
		{
		case EEngine::SmallRotor: EngineHz = static_cast<float>((190.0 + 280.0 * P) * (1.0 + 0.12 * Engine.Boost)); break;
		case EEngine::LargeRotor: EngineHz = static_cast<float>((85.0 + 120.0 * P) * (1.0 + 0.08 * Engine.Boost)); EngineNoiseHz = 900.0; break;
		case EEngine::PropLegacy: EngineHz = static_cast<float>((70.0 + 140.0 * P) * (1.0 + 0.1 * Engine.Boost)); EngineNoiseHz = 1500.0; break;
		case EEngine::Prop: EngineHz = static_cast<float>(GTPropSound::BladePassHz(PropPower, Engine.Boost, PropWobble)); EngineNoiseHz = GTPropSound::NoiseCutoffHz(PropPower); break;   // the blade-pass frequency of a two-blade pusher
		case EEngine::Jet: EngineHz = static_cast<float>((1800.0 + 2400.0 * P) * Engine.Pitch); RoarHz = (350.0 + 1300.0 * P) * Engine.Pitch; break;
		default: EngineHz = 0.f; break;
		}
		EngineHz *= Engine.BrakePitch;
		const double Cutoffs[4] = {EngineNoiseHz, 500.0 + 1800.0 * Engine.Speed, 160.0, RoarHz};
		for (int32 Index = 0; Index < 4; ++Index)
		{
			NoiseCoef[Index] = OnePoleCoef(Cutoffs[Index]);
			NoiseNorm[Index] = static_cast<float>(FMath::Sqrt((2.0 - NoiseCoef[Index]) / NoiseCoef[Index]) * 0.577);
		}
		// [Gemini GEM-AUDIO] Bandpass aerodynamic G-load air rush (140..1900 Hz) + low-AGL ground rush (220..500 Hz).
		const double AeroHighHz = 550.0 + 1350.0 * Engine.GLoad;
		const double AeroLowHz = 140.0 + 180.0 * Engine.GLoad;
		const double GroundHz = 220.0 + 280.0 * Engine.GroundRush;
		AeroHighCoef = OnePoleCoef(AeroHighHz);
		AeroHighNorm = static_cast<float>(FMath::Sqrt((2.0 - AeroHighCoef) / AeroHighCoef) * 0.577);
		AeroLowCoef = OnePoleCoef(AeroLowHz);
		GroundCoef = OnePoleCoef(GroundHz);
		GroundNorm = static_cast<float>(FMath::Sqrt((2.0 - GroundCoef) / GroundCoef) * 0.577);
	}

	float FSynth::RenderEngine()
	{
		if (EngineKind == EEngine::None || EngineLevel <= 0.f) { return 0.f; }
		const float P = Engine.Power;
		const float V = Engine.Speed;
		const float B = Engine.Boost;
		auto LowNoise = [this](int32 Index)
		{
			EngineFilter[Index] += NoiseCoef[Index] * (Noise() - EngineFilter[Index]);
			return EngineFilter[Index] * NoiseNorm[Index];
		};
		const double Dt = static_cast<double>(EngineHz) / SampleRate;
		float S = 0.f;
		switch (EngineKind)
		{
		case EEngine::SmallRotor:
		{
			const float Buzz = Saw(Advance(EnginePhase[0], Dt), Dt) + Saw(Advance(EnginePhase[1], Dt * 1.013), Dt * 1.013);
			S = (0.08f * Buzz + 0.05f * (0.4f + P) * LowNoise(0)) * (0.6f + 0.4f * P);
			break;
		}
		case EEngine::LargeRotor:
		{
			const float Chop = 0.6f + 0.4f * static_cast<float>(FMath::Sin(TwoPi * Advance(EnginePhase[2], Dt * 0.25)));
			const float Tone = 0.12f * Saw(Advance(EnginePhase[0], Dt), Dt) + 0.08f * Pulse(Advance(EnginePhase[1], Dt * 0.5), Dt * 0.5, 0.5);
			S = (Tone * Chop + 0.06f * LowNoise(0)) * (0.6f + 0.4f * P);
			break;
		}
		case EEngine::PropLegacy:
		{
			EngineFilter[4] += 0.17f * (Saw(Advance(EnginePhase[0], Dt), Dt) - EngineFilter[4]);
			S = (0.3f * EngineFilter[4] + 0.04f * LowNoise(0)) * (0.6f + 0.4f * P);
			break;
		}
		case EEngine::Prop:
		{
			// A small electric pusher: the blade-pass tone and its first harmonics (a smooth falling series, band-limited well under 3 kHz, phases spread so the wave has no sharp peaks),
			// a detuned twin of the first three that beats slowly, a faint motor whine, and the breathy air noise that swells with each blade. Low-passed below with the rest of the voice.
			static constexpr float HarmAmp[10] = {1.0f, 0.62f, 0.42f, 0.30f, 0.21f, 0.15f, 0.105f, 0.075f, 0.05f, 0.035f};
			const double Ph = Advance(EnginePhase[0], Dt);
			const double Ph2 = Advance(EnginePhase[1], Dt * 1.0042);
			const double PhW = Advance(EnginePhase[2], Dt * 9.0);
			float Tone = 0.f;
			for (int32 N = 1; N <= 10; ++N)
			{
				const float Fade = static_cast<float>(GTPropSound::HarmonicFade(N, EngineHz));
				if (Fade <= 0.f) { break; }
				Tone += HarmAmp[N - 1] * Fade * static_cast<float>(FMath::Sin(TwoPi * (static_cast<double>(N) * Ph + 0.13 * N * N)));
			}
			for (int32 N = 1; N <= 3; ++N) { Tone += 0.35f * HarmAmp[N - 1] * static_cast<float>(FMath::Sin(TwoPi * (static_cast<double>(N) * Ph2 + 0.29 * N))); }
			const float Chop = 0.72f + 0.28f * static_cast<float>(FMath::Sin(TwoPi * Ph));
			const float Raw = 0.085f * Tone * (0.55f + 0.45f * PropPower) + 0.006f * (0.3f + PropPower) * static_cast<float>(FMath::Sin(TwoPi * PhW))
				+ (0.03f + 0.055f * PropPower) * Chop * LowNoise(0);
			S = Raw;
			break;
		}
		case EEngine::Jet:
		{
			const float Whine = static_cast<float>(FMath::Sin(TwoPi * Advance(EnginePhase[0], Dt)));
			S = (0.1f + 0.12f * P) * LowNoise(3) + (0.02f + 0.03f * P) * Whine;
			break;
		}
		default: break;
		}
		S += 0.18f * B * LowNoise(2);
		S += 0.14f * V * V * LowNoise(1);
		if (EngineKind == EEngine::Prop)
		{
			// The whole propeller voice (tone, air noise, boost and wind rush) through a 2-pole low-pass at 3 kHz and up to the old buzz's level: nothing above ~4 kHz to tire the ear.
			PropLp[0] += PropLpCoef * (S - PropLp[0]);
			PropLp[1] += PropLpCoef * (PropLp[0] - PropLp[1]);
			S = 1.75f * PropLp[1];
		}
		// [Gemini GEM-AUDIO] Subtle G-load aerodynamic buffet roar & low-AGL ground-rush presence (zero cost & bit-identical when 0).
		if (Engine.GLoad > 0.001f)
		{
			const float AeroRaw = Noise();
			AeroFilterHigh += AeroHighCoef * (AeroRaw - AeroFilterHigh);
			AeroFilterLow += AeroLowCoef * (AeroRaw - AeroFilterLow);
			S += 0.13f * Engine.GLoad * (AeroFilterHigh - AeroFilterLow) * AeroHighNorm;
		}
		else
		{
			AeroFilterHigh = 0.f;
			AeroFilterLow = 0.f;
		}
		if (Engine.GroundRush > 0.001f)
		{
			GroundFilter += GroundCoef * (Noise() - GroundFilter);
			S += 0.10f * Engine.GroundRush * (GroundFilter * GroundNorm);
		}
		else
		{
			GroundFilter = 0.f;
		}
		// ANTIPODE hypersonic layers: the highs ducked while outrunning the sound, then the whistle, the sub-bass and the airframe creaks on top.
		if (Engine.Duck > 0.002f) { DuckFilter += DuckCoef * (S - DuckFilter); S = DuckFilter; }
		else { DuckFilter = S; }
		// Engine sound by Mach (all zero for every other aircraft, so they stay bit-identical): a slow-throbbing rumble around the sound barrier, a broadband roar above it,
		// then a low two-tone drone that takes over at hypersonic speed.
		if (Engine.Rumble > 0.001f)
		{
			RumblePhase += 13.0 / SampleRate; if (RumblePhase >= 1.0) { RumblePhase -= 1.0; }
			S += 0.32f * Engine.Rumble * LowNoise(2) * (0.65f + 0.35f * static_cast<float>(FMath::Sin(TwoPi * RumblePhase)));
		}
		if (Engine.Roar > 0.001f) { S += 0.26f * Engine.Roar * (LowNoise(1) + 0.5f * LowNoise(3)); }
		if (Engine.Drone > 0.001f)
		{
			DronePhase += 41.0 / SampleRate; if (DronePhase >= 1.0) { DronePhase -= 1.0; }
			DronePhase2 += 61.6 / SampleRate; if (DronePhase2 >= 1.0) { DronePhase2 -= 1.0; }
			S += Engine.Drone * (0.16f * static_cast<float>(FMath::Sin(TwoPi * DronePhase)) + 0.10f * static_cast<float>(FMath::Sin(TwoPi * DronePhase2)) + 0.05f * LowNoise(2));
		}
		if (Engine.Whistle > 0.001f)
		{
			const double Vib = 1.0 + 0.012 * FMath::Sin(TwoPi * HyperPhase[2]);
			const double F0 = 2350.0 * Vib / SampleRate;
			HyperPhase[2] += 5.5 / SampleRate; if (HyperPhase[2] >= 1.0) { HyperPhase[2] -= 1.0; }
			const float W1 = static_cast<float>(FMath::Sin(TwoPi * Advance(HyperPhase[0], F0)));
			const float W2 = static_cast<float>(FMath::Sin(TwoPi * Advance(HyperPhase[1], F0 * 1.503)));
			S += 0.06f * Engine.Whistle * (W1 + 0.45f * W2) * (0.8f + 0.2f * static_cast<float>(FMath::Sin(TwoPi * HyperPhase[2] * 3.0)));
		}
		if (Engine.SubBass > 0.001f)
		{
			// Sub-bass at 31 Hz rides on the slow vibrato phase accumulators, so it needs no extra state: a sine from the whistle phase would drift, so use its own.
			SubPhase += (28.0 + 7.0 * Engine.SubBass) / SampleRate; if (SubPhase >= 1.0) { SubPhase -= 1.0; }
			S += Engine.SubBass * (0.20f * static_cast<float>(FMath::Sin(TwoPi * SubPhase)) + 0.10f * LowNoise(2));
		}
		if (CreakEnv > 0.003f)
		{
			CreakPhase += CreakHz / SampleRate; if (CreakPhase >= 1.0) { CreakPhase -= 1.0; }
			const float Slip = 0.5f + 0.5f * Noise();
			S += 0.16f * Engine.Creak * CreakEnv * CreakAmp * Slip * Triangle(CreakPhase) * (0.6f + 0.4f * static_cast<float>(FMath::Sin(TwoPi * CreakPhase * 7.0)));
		}
		return S * EngineLevel;
	}

	float FSynth::RenderBrakeRush()
	{
		// The airframe layer also plays when the base engine comes from a recorded loop.
		if (Engine.BrakeRush <= 0.0001f || EngineLevel <= 0.f)
		{
			BrakeHighFilter = BrakeLowFilter = 0.f;
			return 0.f;
		}
		const float Raw = Noise();
		BrakeHighFilter += BrakeHighCoef * (Raw - BrakeHighFilter);
		BrakeLowFilter += BrakeLowCoef * (Raw - BrakeLowFilter);
		return (BrakeHighFilter - BrakeLowFilter) * BrakeNorm * Engine.BrakeRush * EngineLevel;
	}

	void FSynth::Render(float* Out, int32 NumFrames)
	{
		if (!Out) { return; }
		int32 Done = 0;
		while (Done < NumFrames)
		{
			const int32 Block = FMath::Min(ControlBlock, NumFrames - Done);
			UpdateEngineControl(Block);
			for (int32 Frame = 0; Frame < Block; ++Frame)
			{
				float Sum = RenderEngine();
				Sum += RenderBrakeRush();
				for (FVoice& Voice : Voices) { Sum += RenderVoice(Voice); }
				Out[Done + Frame] = SoftClip(Sum * MasterGain);
			}
			Done += Block;
		}
	}
}
