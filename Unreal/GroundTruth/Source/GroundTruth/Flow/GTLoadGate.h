#pragma once

// World load gate (2026-11-18, Jake: "ensure the full map, terrain and buildings are loaded before we start, so we never show 3D tiles or terrain that is
// low-res or not fully loaded"). Plain C++, header-only, no Unreal types, so it is tested without the editor (Test_LoadGate.cpp).
//
// The director feeds it one FGTLoadSample per frame while a loading screen is up: how many tilesets exist, the LOWEST load progress among them (Cesium's
// ACesium3DTileset::GetLoadProgress, 0..100, for every camera view it is asked about, including the virtual preload cameras), and whether the other things the
// screen waits for are ready (mission loaded, Brief hologram built). The gate says when it is safe to reveal the world.
//
// Rules:
//  - Ready only after MinSeconds (so a fast load does not flash the screen), and only once progress has been at or above ReadyProgress and the support items ready
//    for StableSeconds IN A ROW. Cesium's progress dips again whenever a view asks for new tiles, so a single frame at 100 proves nothing.
//  - A cap (timeout, per reason) lets the booth continue with whatever is loaded rather than hang for ever; bTimedOut says so (the director logs it).
//
// The SHOWN bar (Jake, 2026-11-18: "jumps between statuses instead of flowing smoothly") is decoupled from Cesium's jumpy number:
//  - It is a critically damped follower with a speed limit, so it glides whatever the raw value does and never moves faster than MaxSpeed per second
//    (at 4 fps as well as at 60 fps: the step is limited by real time, not by frame count).
//  - It never goes backwards, and it has a slow asymptotic "creep" floor (CreepCeiling reached over about 3 x CreepSeconds), so a long stream never looks stuck.
//  - It stays below 1 until the load is really done; then a finishing sweep (about 0.4 to 1.3 s) carries it to exactly 1, and only then is the gate ready.
//  - The stage never goes backwards either (the UI derives its three steps from the shown value, not from the stage).

#include <algorithm>
#include <cmath>

enum class EGTLoadReason : unsigned char { Launch, Mission };

enum class EGTLoadStage : unsigned char { Preparing, Streaming, Settling, Ready };

struct FGTLoadGateConfig
{
	double MinSeconds = 1.5;
	double StableSeconds = 0.9;
	double TimeoutSeconds = 0.0;          // 0 = per reason (below); a value above 0 overrides both
	double LaunchTimeoutSeconds = 60.0;   // a cold start streams the globe over the network
	double MissionTimeoutSeconds = 30.0;  // was 45; measured 2026-11-19: a good load is done in well under 20 s, a bad one only creeps
	// Cesium load progress, 0..100 (was 99.9: the last percent is a slow tail of far, tiny tiles). 85 -> 95 (2026-11-30, Jake: "even after the loading bar completes
	// and the mission starts, the cesium terrain and textures still arent finished loading"); the faster streaming (GTWorldPreload boost, prestream) pays for it.
	double ReadyProgress = 95.0;
	// 2026-11-30 (Jake: "the loading bar goes quick to 90-94%, then hangs"): for this long (and WarmupTicks frames) after Begin, Cesium still reports the PREVIOUS
	// views' progress (measured: 90.8 % on the first frame of a Halcyon Drop, 24.8 % once the new views counted). Those samples are ignored.
	double WarmupSeconds = 0.4;
	int WarmupTicks = 6;
	double CreepLead = 0.15;              // the time-based creep never runs more than this ahead of the real progress (the bar must not lie)
	double StallStartSeconds = 10.0;      // stall release: from here on, every StallWindowSeconds the best progress must have risen by StallMinGain points
	double StallWindowSeconds = 6.0;
	double StallMinGain = 1.5;
	double FollowSeconds = 0.45;          // smoothing time of the shown bar
	double MaxSpeed = 0.55;               // shown bar units per second at most
	double CreepCeiling = 0.86;           // where the time-based floor levels off
	double CreepSeconds = 11.0;           // its time constant
	double FinishMinSeconds = 0.35;       // finishing sweep: this plus FinishExtraSeconds x the gap left
	double FinishExtraSeconds = 0.95;
};

struct FGTLoadSample
{
	int TilesetCount = 0;           // tilesets in the world that count
	double MinProgress = 0.0;       // lowest load progress among them, 0..100 (ignored when TilesetCount is 0)
	bool bSupportReady = true;      // mission loaded, hologram built, preload views placed
};

class FGTLoadGate
{
public:
	FGTLoadGateConfig Config;

	void Begin(EGTLoadReason InReason)
	{
		Reason = InReason;
		bActive = true;
		bReady = false;
		bTimedOut = false;
		bFinishing = false;
		bStalled = false;
		Best = 0.0;
		MarkBest = 0.0;
		WindowMax = 0.0;
		MarkT = 0.0;
		Elapsed = 0.0;
		Ticks = 0;
		LastLoaded = 0.0;
		StableFor = 0.0;
		Shown = 0.0;
		Raw = 0.0;
		Target = 0.0;
		Velocity = 0.0;
		FinishT = 0.0;
		FinishDur = 1.0;
		FinishFrom = 0.0;
		Stage = EGTLoadStage::Preparing;
		Timeout = Config.TimeoutSeconds > 0.0 ? Config.TimeoutSeconds : (InReason == EGTLoadReason::Launch ? Config.LaunchTimeoutSeconds : Config.MissionTimeoutSeconds);
	}

	/** Stops the gate (screen revealed or abandoned). */
	void End() { bActive = false; }

	/** Advance by Dt real seconds with the latest sample. Returns true on the tick the gate becomes ready (once). */
	bool Tick(double Dt, const FGTLoadSample& Sample)
	{
		if (!bActive || bReady) { return false; }
		Dt = std::clamp(Dt, 0.0, 1.0);
		Elapsed += Dt;

		if (bFinishing)
		{
			FinishT += Dt;
			const double U = std::clamp(FinishT / std::max(1.0e-6, FinishDur), 0.0, 1.0);
			Shown = FinishFrom + (1.0 - FinishFrom) * (U * U * (3.0 - 2.0 * U));
			if (U >= 1.0)
			{
				Shown = 1.0;
				bReady = true;
				Stage = EGTLoadStage::Ready;
				return true;
			}
			return false;
		}

		++Ticks;
		const bool bWarm = Elapsed >= Config.WarmupSeconds && Ticks > Config.WarmupTicks;   // stale progress of the previous views before this
		const double Loaded = !bWarm ? 0.0 : (Sample.TilesetCount > 0 ? std::clamp(Sample.MinProgress, 0.0, 100.0) : (Sample.bSupportReady ? 100.0 : 0.0));
		LastLoaded = Loaded;
		const bool bTilesOk = Loaded >= Config.ReadyProgress;
		// Until the support items are in, the tile number is only half the story: the bar stops at 80 percent.
		const double Ceiling = Sample.bSupportReady ? 0.95 : 0.80;
		// The bar measures the way to the ready threshold, not to 100 % (2026-11-30): it reads 95 % when the gate's condition is met, then the finishing sweep.
		Raw = std::min(Loaded / std::max(1.0, Config.ReadyProgress) * 0.95, Ceiling);

		if (bTilesOk && Sample.bSupportReady) { StableFor += Dt; } else { StableFor = 0.0; }

		Best = std::max(Best, Loaded);
		WindowMax = std::max(WindowMax, Loaded);   // the window max, not the all-time best: Cesium first reports the PREVIOUS view's progress and then drops
		// Stall release: progress that stops rising will not get better by waiting (swap-bound or bandwidth-bound machine); show what is loaded instead of the cap.
		if (Elapsed >= Config.StallStartSeconds && Sample.bSupportReady && Elapsed - MarkT >= Config.StallWindowSeconds)
		{
			if (MarkT > 0.0 && WindowMax - MarkBest < Config.StallMinGain) { bStalled = true; }
			MarkT = Elapsed;
			MarkBest = Loaded;
			WindowMax = Loaded;
		}
		const bool bStable = StableFor >= Config.StableSeconds && Elapsed >= Config.MinSeconds;
		if (bStable || bStalled || Elapsed >= Timeout)
		{
			bTimedOut = !bStable && !bStalled;
			bFinishing = true;
			FinishFrom = Shown;
			FinishT = 0.0;
			// The smoothstep's peak speed is 1.5 x gap / duration: keep it within the bar's speed limit (the bar is no longer parked near the top, so the gap can be large).
			FinishDur = std::max(Config.FinishMinSeconds + Config.FinishExtraSeconds * (1.0 - Shown), 1.5 * (1.0 - Shown) / std::max(1.0e-3, Config.MaxSpeed * 1.25));
			Stage = EGTLoadStage::Settling;
			return false;
		}

		// The stage only ever moves forward.
		const EGTLoadStage Now = !Sample.bSupportReady && Loaded < 1.0 ? EGTLoadStage::Preparing : (StableFor > 0.0 ? EGTLoadStage::Settling : EGTLoadStage::Streaming);
		if (static_cast<int>(Now) > static_cast<int>(Stage)) { Stage = Now; }

		// Target: what is really loaded, or the slow time-based floor, whichever is further along, never above the ceiling. 2026-11-30: no longer latched at its
		// highest value (one stale frame at 90 % held the bar at ~85 % for the whole load) and the creep stays within CreepLead of the real progress; the SHOWN
		// value still never goes backwards (Follow), so a dip just pauses the bar.
		const double Creep = std::min({ Ceiling, Config.CreepCeiling * (1.0 - std::exp(-Elapsed / std::max(1.0e-6, Config.CreepSeconds))), Raw + Config.CreepLead });
		Target = std::max(Raw, Creep);
		Follow(Dt);
		return false;
	}

	bool IsActive() const { return bActive; }
	bool IsReady() const { return bReady; }
	bool IsStreamingComplete() const { return bReady && !bTimedOut && !bStalled; }
	bool TimedOut() const { return bTimedOut; }
	bool Stalled() const { return bStalled; }
	double BestProgress() const { return Best; }
	double LastProgress() const { return LastLoaded; }   // the tile progress of the last tick (0 during the warm-up)
	double Progress() const { return Shown; }
	double ElapsedSeconds() const { return Elapsed; }
	EGTLoadStage GetStage() const { return Stage; }
	EGTLoadReason GetReason() const { return Reason; }
	double TimeoutSecondsInUse() const { return Timeout; }

private:
	/** Critically damped follower toward Target with a speed limit; never moves the shown value backwards. */
	void Follow(double Dt)
	{
		if (Dt <= 0.0) { return; }
		// The target can now drop below the bar (Cesium's progress dips when views ask for new tiles; 2026-11-30 the target is no longer latched): hold.
		if (Target <= Shown) { Velocity = 0.0; return; }
		const double Tau = std::max(1.0e-3, Config.FollowSeconds);
		const double Omega = 2.0 / Tau;
		const double MaxChange = Config.MaxSpeed * Tau;
		const double Change = std::clamp(Shown - Target, -MaxChange, MaxChange);
		const double Goal = Shown - Change;
		const double X = Omega * Dt;
		const double Decay = 1.0 / (1.0 + X + 0.48 * X * X + 0.235 * X * X * X);
		const double Temp = (Velocity + Omega * Change) * Dt;
		Velocity = (Velocity - Omega * Temp) * Decay;
		double Out = Goal + (Change + Temp) * Decay;
		if ((Target - Shown > 0.0) == (Out > Target)) { Out = Target; Velocity = 0.0; }
		Out = std::clamp(Out, Shown, Shown + Config.MaxSpeed * 1.25 * Dt);   // forward only, and never faster than the limit
		Shown = std::min(Out, Target);
	}

	EGTLoadReason Reason = EGTLoadReason::Launch;
	EGTLoadStage Stage = EGTLoadStage::Preparing;
	bool bActive = false;
	bool bReady = false;
	bool bTimedOut = false;
	bool bStalled = false;
	bool bFinishing = false;
	double Best = 0.0;
	double MarkBest = 0.0;
	double WindowMax = 0.0;
	double MarkT = 0.0;
	double Elapsed = 0.0;
	int Ticks = 0;
	double LastLoaded = 0.0;
	double StableFor = 0.0;
	double Shown = 0.0;
	double Raw = 0.0;
	double Target = 0.0;
	double Velocity = 0.0;
	double Timeout = 60.0;
	double FinishT = 0.0;
	double FinishDur = 1.0;
	double FinishFrom = 0.0;
};
