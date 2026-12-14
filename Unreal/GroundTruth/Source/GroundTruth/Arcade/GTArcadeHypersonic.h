#pragma once

// TERRAIN RUN ARCADE: the hypersonic look of ANTIPODE (Jake, 2026-12-08: "make the speed read physically from Mach 1 to Mach 10.1"). Plain C++, header-only, no Unreal types, tested in
// GroundTruthTests/Test_ArcadeHypersonic.cpp. FHyperDriver turns the flight state (Mach, boost, G-load, height above ground) into smoothed 0..1 intensities for the picture and sound
// effects (heat glow, plasma sheath, plume mode, camera surge and buffet, vortex vapour, dust, haze, audio layers) and into one-shot events (the sonic boom at Mach 1, the engine mode
// change at Mach 3.5). Picture and sound only: nothing here touches the flight model, collision or the radar floor.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace GTArcade
{
	inline constexpr double kHyperSoundBarrierMach = 1.0;
	inline constexpr double kHyperEngineSwitchMach = 3.5;        // turbine -> dual-mode (ramjet) plumes
	inline constexpr double kHyperEngineSwitchBackMach = 3.2;    // hysteresis: back to turbine below this
	inline constexpr double kHyperPlasmaStartMach = 6.0;         // the plasma sheath is faint from here, full by about Mach 8.5
	inline constexpr double kHyperCameraDistanceScale = 0.6;     // ANTIPODE's chase distance, as a fraction of the original framing

	inline double HyperSmooth01(double A, double B, double X)
	{
		if (B == A) { return X >= B ? 1.0 : 0.0; }
		const double T = std::min(std::max((X - A) / (B - A), 0.0), 1.0);
		return T * T * (3.0 - 2.0 * T);
	}
	inline double HyperLerp(double A, double B, double T) { return A + (B - A) * T; }
	inline double HyperFollow(double Current, double Target, double Dt, double RiseSeconds, double FallSeconds)
	{
		const double Tau = std::max(Target > Current ? RiseSeconds : FallSeconds, 1.e-4);
		return Current + (Target - Current) * (1.0 - std::exp(-Dt / Tau));
	}

	// ---- the heat glow: dull cherry red (Mach 3 to 4) to incandescent orange-white (Mach 8 to 10+) ---------------------------------------------------------

	/** Heat level 0..1 from a (thermally lagged) Mach: 0 below Mach 2, about 0.2 at Mach 3.6, 0.5 at Mach 6, 0.75 at Mach 8 and 1 at Mach 10. */
	inline double HeatLevelAtMach(double Mach)
	{
		if (Mach <= 2.0) { return 0.0; }
		if (Mach >= 10.0) { return 1.0; }
		return HyperSmooth01(2.0, 10.0, Mach) * 0.6 + (Mach - 2.0) / 8.0 * 0.4;
	}

	struct FHyperHeat { double R = 0.0, G = 0.0, B = 0.0; double Gain = 0.0; };

	/** Emissive colour (linear) and a gain (multiplies each material's base strength): dark red, cherry, orange, orange-white. */
	inline FHyperHeat HeatGlowAtLevel(double Level)
	{
		struct Key { double L, R, G, B, Gain; };
		static const Key K[] = {
			{0.00, 0.60, 0.020, 0.000, 0.00}, {0.10, 0.80, 0.030, 0.005, 0.18}, {0.22, 0.95, 0.060, 0.010, 0.55}, {0.50, 1.00, 0.230, 0.030, 1.30},
			{0.75, 1.00, 0.500, 0.130, 2.40}, {1.00, 1.00, 0.800, 0.450, 4.00},
		};
		const double L = std::min(std::max(Level, 0.0), 1.0);
		for (int I = 0; I < 5; ++I)
		{
			if (L <= K[I + 1].L)
			{
				const double T = (L - K[I].L) / (K[I + 1].L - K[I].L);
				return {HyperLerp(K[I].R, K[I + 1].R, T), HyperLerp(K[I].G, K[I + 1].G, T), HyperLerp(K[I].B, K[I + 1].B, T), HyperLerp(K[I].Gain, K[I + 1].Gain, T)};
			}
		}
		return {K[5].R, K[5].G, K[5].B, K[5].Gain};
	}

	// ---- the control surfaces (ANTIPODE's elevons and split rudders) -----------------------------------------------------------------------------------------

	/** Fraction of the normal deflection the surfaces are driven to: full below Mach 2, 0.55 at Mach 10 (the same angle moves a lot more air up there). */
	inline double HyperSurfaceAuthority(double Mach) { return HyperLerp(1.0, 0.55, HyperSmooth01(2.0, 10.0, Mach)); }
	/** Both rudders toe out (the left one trailing edge left, the right one right: a split-rudder air brake) from Mach 3.5, 9 degrees by Mach 9.5. */
	inline double HyperRudderToeOutDeg(double Mach) { return 9.0 * HyperSmooth01(kHyperEngineSwitchMach, 9.5, Mach); }
	/** Flutter amplitude target in degrees: a buzz at the transonic crossing, then growing from Mach 5 to 1.5 degrees at Mach 10; a mode-change kick (0..1) adds a burst. */
	inline double HyperFlutterTargetDeg(double Mach, double Kick)
	{
		const double Transonic = std::exp(-std::pow((Mach - 1.0) / 0.14, 2.0)) * 0.7;
		return 1.5 * HyperSmooth01(5.0, 10.0, Mach) + Transonic + 0.5 * std::min(std::max(Kick, 0.0), 1.0);
	}
	/** The flutter waveform of surface Index at time T, -1..1: two unrelated frequencies (about 11 and 17 Hz) so no two surfaces move together. */
	inline double HyperFlutterWave(double T, int Index)
	{
		const double Tau = 6.283185307179586;
		return 0.6 * std::sin(Tau * (11.0 + 1.7 * Index) * T + 1.3 * Index) + 0.4 * std::sin(Tau * (17.3 + 0.9 * Index) * T + 2.1 * Index);
	}

	// ---- the driver ---------------------------------------------------------------------------------------------------------------------------------------

	struct FHyperInput
	{
		double Dt = 0.0;
		double Mach = 0.0;
		double Boost = 0.0;          // 0..1, the boost look intensity
		double Throttle = 0.0;       // 0..1, the engine's thrust fraction
		double GLoad = 1.0;
		double AglM = -1.0;          // height above ground, negative when unknown
		bool bActive = false;        // flying, not in a cinematic, ANTIPODE
	};

	struct FHyperOutput
	{
		bool bActive = false;
		double Mach = 0.0;
		double HeatLevel = 0.0;      // thermally lagged
		FHyperHeat Heat;
		double Plasma = 0.0;         // 0..1 bow shock sheath
		double EngineMode = 0.0;     // 0 turbine ... 1 dual-mode, eased over about 0.35 s
		// camera
		double SurgeM = 0.0;         // the camera falls back this far (the jet surges forward in frame) while the Mach climbs
		double FovExtraDeg = 0.0;
		double ShakeRightM = 0.0, ShakeUpM = 0.0, ShakeRollDeg = 0.0;
		double Buffet = 0.0;         // 0..1, the shake amplitude now (acceleration, transonic and mode-change)
		double BoomPulse = 0.0;      // 0..1 decaying: the screen pulse after the boom
		// effects
		double Haze = 0.0;           // 0..1 strength; HazeLengthM how far behind the nozzles
		double HazeLengthM = 0.0;
		double Vortex = 0.0;         // wingtip vortex trails
		double VaporSheet = 0.0;     // wide vapour over the upper wings
		double Dust = 0.0;           // wake on the terrain under the jet
		// audio
		double Whistle = 0.0;        // eerie whistle around Mach 1
		double HighDuck = 0.0;       // highs ducked (outrunning the sound)
		double SubBass = 0.0;
		double Creak = 0.0;
		// engine sound by Mach (2026-12-11): a subsonic jet, a transonic rumble, a supersonic roar, then a hypersonic low drone; the pitch sinks as the Mach climbs
		double Rumble = 0.0, Roar = 0.0, Drone = 0.0;
		double EnginePitch = 1.0;    // multiplies the jet's tone, 1 down to 0.55
		// control surfaces (see HyperSurfaceAuthority and friends)
		double SurfaceAuthority = 1.0;   // 1 for every other aircraft
		double FlutterDeg = 0.0;
		double RudderToeOutDeg = 0.0;
		// one-shots: counters, so a slow consumer never misses one and a fast one never repeats one
		uint32_t BoomCount = 0;
		uint32_t ModeSwitchCount = 0;
	};

	class FHyperDriver
	{
	public:
		const FHyperOutput& Get() const { return Out; }
		void Reset() { *this = FHyperDriver(); }

		void Update(const FHyperInput& In)
		{
			const double Dt = std::min(std::max(In.Dt, 0.0), 0.1);
			if (!In.bActive)
			{
				// Ease everything out (a cinematic, a pause, another aircraft): no events, no jumps.
				Fade(Dt);
				return;
			}
			if (Dt < 1.e-5) { return; }
			const double Mach = std::max(In.Mach, 0.0);
			Out.bActive = true;
			Out.Mach = Mach;
			Time += Dt;
			if (!bHavePrev)
			{
				bHavePrev = true;
				PrevMach = Mach;
				HeatMach = Mach;
				bBoomArmed = Mach < 0.97;
				bDual = Mach >= kHyperEngineSwitchMach;
				Out.EngineMode = bDual ? 1.0 : 0.0;
			}

			// events
			if (PrevMach < kHyperSoundBarrierMach && Mach >= kHyperSoundBarrierMach && bBoomArmed)
			{
				++Out.BoomCount;
				bBoomArmed = false;
				BoomEnv = 1.0;
				Kick = std::max(Kick, 0.6);
			}
			if (Mach < 0.97) { bBoomArmed = true; }
			if (!bDual && Mach >= kHyperEngineSwitchMach) { bDual = true; ++Out.ModeSwitchCount; Kick = 1.0; ModeFlash = 1.0; }
			else if (bDual && Mach < kHyperEngineSwitchBackMach) { bDual = false; ++Out.ModeSwitchCount; Kick = std::max(Kick, 0.5); }
			Out.EngineMode = HyperFollow(Out.EngineMode, bDual ? 1.0 : 0.0, Dt, 0.35, 0.35);

			// acceleration in Mach per second, smoothed
			const double RawAccel = (Mach - PrevMach) / Dt;
			Accel += (RawAccel - Accel) * (1.0 - std::exp(-Dt / 0.35));
			PrevMach = Mach;

			// heat: thermal inertia (slow to heat, slower to cool)
			HeatMach = HyperFollow(HeatMach, Mach, Dt, 2.5, 4.5);
			Out.HeatLevel = HeatLevelAtMach(HeatMach);
			Out.Heat = HeatGlowAtLevel(Out.HeatLevel);
			Out.Plasma = HyperFollow(Out.Plasma, HyperSmooth01(kHyperPlasmaStartMach, 8.5, Mach), Dt, 0.8, 1.2);

			// camera: the jet surges forward in frame while the Mach climbs, buffets while it accelerates, and sits dead steady once the climb stops
			const double AccelNorm = std::min(std::max(Accel / 0.30, 0.0), 1.0);
			const double SurgeTarget = AccelNorm * (0.35 + 0.65 * std::min(std::max(In.Boost, 0.0), 1.0));
			Surge = HyperFollow(Surge, SurgeTarget, Dt, 0.55, 0.9);
			Kick *= std::exp(-Dt / 0.45);
			BoomEnv *= std::exp(-Dt / 0.5);
			ModeFlash *= std::exp(-Dt / 0.6);
			const double Transonic = std::exp(-std::pow((Mach - 1.0) / 0.14, 2.0)) * 0.55;
			const double ShakeAmp = std::min(1.0, 0.85 * Surge + Transonic + 0.9 * Kick + 0.6 * BoomEnv);
			Out.Buffet = ShakeAmp;
			Out.SurgeM = 5.5 * Surge + 1.6 * Kick;
			Out.FovExtraDeg = 4.2 * Surge + 3.0 * Kick + 1.3 * Surge * std::sin(Time * 2.2) + 5.0 * BoomEnv * BoomEnv;
			Out.ShakeRightM = 0.06 * ShakeAmp * (std::sin(Time * 91.0) * 0.6 + std::sin(Time * 143.0 + 1.3) * 0.4);
			Out.ShakeUpM = 0.07 * ShakeAmp * (std::sin(Time * 107.0 + 0.4) * 0.6 + std::sin(Time * 163.0 + 2.1) * 0.4);
			Out.ShakeRollDeg = 0.22 * ShakeAmp * std::sin(Time * 77.0 + 0.9);
			Out.BoomPulse = BoomEnv;

			// haze behind the nozzles: wide and strong when slow, a tight trail at speed
			const double Power = std::min(std::max(std::max(In.Throttle, In.Boost), 0.25), 1.0);
			const double Slow = 1.0 - HyperSmooth01(0.3, 2.5, Mach);
			Out.Haze = HyperFollow(Out.Haze, (0.30 + 0.70 * Slow) * (0.5 + 0.5 * Power), Dt, 0.3, 0.6);
			Out.HazeLengthM = HyperLerp(7.0, 22.0, Slow) * (0.7 + 0.3 * Power);

			// engine sound bands
			Out.Rumble = HyperFollow(Out.Rumble, HyperSmooth01(0.8, 1.0, Mach) * (1.0 - HyperSmooth01(1.6, 2.8, Mach)), Dt, 0.4, 0.8);
			Out.Roar = HyperFollow(Out.Roar, HyperSmooth01(1.2, 2.5, Mach) * (1.0 - 0.6 * HyperSmooth01(5.0, 9.0, Mach)), Dt, 0.6, 1.0);
			Out.Drone = HyperFollow(Out.Drone, HyperSmooth01(4.5, 9.0, Mach), Dt, 1.0, 1.5);
			Out.EnginePitch = HyperFollow(Out.EnginePitch, HyperLerp(1.0, 0.55, HyperSmooth01(1.0, 9.0, Mach)), Dt, 0.8, 0.8);

			// control surfaces: less authority at speed, flutter, and the rudders splitting
			Out.SurfaceAuthority = HyperFollow(Out.SurfaceAuthority, HyperSurfaceAuthority(Mach), Dt, 0.6, 0.6);
			Out.FlutterDeg = HyperFollow(Out.FlutterDeg, HyperFlutterTargetDeg(Mach, Kick), Dt, 0.5, 1.0);
			Out.RudderToeOutDeg = HyperFollow(Out.RudderToeOutDeg, HyperRudderToeOutDeg(Mach), Dt, 1.0, 1.5);

			// vapour: the wingtip vortices and the sheets over the upper wings in hard turns at lower altitude (more with G, less with height)
			const double Alt = (In.AglM >= 0.0) ? 1.0 - HyperSmooth01(1500.0, 6000.0, In.AglM) : 0.5;
			const double Moving = HyperSmooth01(0.3, 0.9, Mach);
			Out.Vortex = HyperFollow(Out.Vortex, HyperSmooth01(2.2, 5.0, In.GLoad) * Alt * Moving, Dt, 0.25, 0.6);
			Out.VaporSheet = HyperFollow(Out.VaporSheet, HyperSmooth01(3.5, 6.5, In.GLoad) * Alt * Moving, Dt, 0.3, 0.7);

			// dust under a low supersonic jet
			const double Low = (In.AglM >= 0.0) ? 1.0 - HyperSmooth01(55.0, 100.0, In.AglM) : 0.0;
			Out.Dust = HyperFollow(Out.Dust, HyperSmooth01(1.0, 1.4, Mach) * Low, Dt, 0.25, 0.5);

			// audio: a whistle that peaks around Mach 1, highs ducked for a moment when the boost starts to outrun the sound, then sub-bass and airframe creaks
			const bool bBoostEdge = In.Boost > 0.5 && LastBoost <= 0.5 && Mach > 2.0;
			LastBoost = In.Boost;
			if (bBoostEdge) { Duck = 1.0; }
			Duck *= std::exp(-Dt / 1.3);
			Out.Whistle = HyperFollow(Out.Whistle, HyperSmooth01(0.7, 1.0, Mach) * (1.0 - HyperSmooth01(1.4, 2.6, Mach)), Dt, 0.3, 0.8);
			Out.HighDuck = std::min(1.0, Duck * HyperSmooth01(2.0, 5.0, Mach) + 0.45 * HyperSmooth01(5.0, 9.0, Mach) * std::min(std::max(In.Boost, 0.0), 1.0));
			Out.SubBass = HyperFollow(Out.SubBass, HyperSmooth01(3.5, 9.0, Mach), Dt, 1.2, 1.5);
			Out.Creak = HyperFollow(Out.Creak, HyperSmooth01(2.5, 6.0, Mach) * std::min(1.0, 0.25 + Surge + 0.3 * HyperSmooth01(2.0, 5.0, In.GLoad)), Dt, 0.5, 1.0);
		}

	private:
		void Fade(double Dt)
		{
			Out.bActive = false;
			bHavePrev = false;
			const double F = Dt > 0.0 ? std::exp(-Dt / 0.25) : 0.0;
			double* Fields[] = {&Out.Plasma, &Out.SurgeM, &Out.FovExtraDeg, &Out.ShakeRightM, &Out.ShakeUpM, &Out.ShakeRollDeg, &Out.Buffet, &Out.BoomPulse, &Out.Haze, &Out.Vortex,
				&Out.VaporSheet, &Out.Dust, &Out.Whistle, &Out.HighDuck, &Out.SubBass, &Out.Creak, &Out.HeatLevel, &Out.EngineMode, &Out.FlutterDeg, &Out.RudderToeOutDeg, &Out.Rumble, &Out.Roar, &Out.Drone};
			for (double* P : Fields) { *P *= F; }
			Out.SurfaceAuthority = 1.0 - (1.0 - Out.SurfaceAuthority) * F;
			Out.EnginePitch = 1.0 - (1.0 - Out.EnginePitch) * F;
			Out.Heat = HeatGlowAtLevel(Out.HeatLevel);
			Surge *= F; Kick *= F; BoomEnv *= F; ModeFlash *= F; Duck *= F; Accel *= F;
		}

		FHyperOutput Out;
		bool bHavePrev = false;
		bool bBoomArmed = true;
		bool bDual = false;
		double PrevMach = 0.0, HeatMach = 0.0, Accel = 0.0, Surge = 0.0, Kick = 0.0, BoomEnv = 0.0, ModeFlash = 0.0, Duck = 0.0, LastBoost = 0.0, Time = 0.0;
	};
}
