#pragma once

#include "Flight/GTMath.h"

/**
 * Boost energy (2026-11-28, Jake: "limit boosts to time limits"). Pure, Unreal-free; stepped by FGTFlightRun at the fixed 120 Hz tick.
 *
 * Energy is 0..1. A boost request (positive fixed-wing throttle or the multirotor boost button while moving) drains it at request / BoostSeconds per second, so a full bar is
 * BoostSeconds of full boost. At 0 the boost cuts out and the meter LOCKS: no boost until the bar has refilled completely. When not
 * boosting it refills at 1 / RefillSeconds per second after a short delay. Slow and cruise are never limited.
 */
struct FGTBoostMeter
{
	double BoostSeconds = 4.0;
	double RefillSeconds = 8.0;
	/** Seconds after boosting stops before the refill starts (keeps feathering the trigger from refilling for free). */
	double RefillDelaySeconds = 0.5;

	double Energy = 1.0;
	bool bLocked = false;
	/** The boost actually applied this tick, 0..1 (0 while locked or off the throttle). */
	double Intensity = 0.0;
	double SinceBoostSeconds = 1.0e9;
	/** ARCADE terrain skim: how many times faster the bar refills (1 = as always). Set by the run each tick. */
	double RefillRateScale = 1.0;

	bool IsEnabled() const { return BoostSeconds > 0.0; }
	bool IsActive() const { return Intensity > 0.0; }

	void Reset(double InBoostSeconds, double InRefillSeconds)
	{
		BoostSeconds = InBoostSeconds;
		RefillSeconds = InRefillSeconds;
		Energy = 1.0;
		bLocked = false;
		Intensity = 0.0;
		SinceBoostSeconds = 1.0e9;
	}

	/** Gates the absolute throttle (-1 slow .. 0 cruise .. +1 boost) and steps the energy. Returns the throttle to fly. Disabled (BoostSeconds <= 0): unchanged. */
	double Step(double Dt, double Throttle)
	{
		if (!IsEnabled()) { Intensity = GT::Clamp(Throttle, 0.0, 1.0); return Throttle; }
		double Want = GT::Clamp(Throttle, 0.0, 1.0);
		if (bLocked || Energy <= 0.0) { Want = 0.0; }
		if (Want > 0.0)
		{
			const double Drain = Want * Dt / BoostSeconds;
			if (Drain >= Energy)
			{
				// Spend what is left this tick, then lock.
				Want = Energy * BoostSeconds / Dt;
				Energy = 0.0;
				bLocked = true;
			}
			else
			{
				Energy -= Drain;
			}
			SinceBoostSeconds = 0.0;
		}
		else
		{
			SinceBoostSeconds += Dt;
			if (SinceBoostSeconds >= RefillDelaySeconds)
			{
				Energy = RefillSeconds > 0.0 ? GT::Clamp(Energy + Dt * RefillRateScale / RefillSeconds, 0.0, 1.0) : 1.0;
			}
			if (bLocked && Energy >= 1.0) { bLocked = false; }
		}
		Intensity = Want;
		return Throttle > 0.0 ? Want : Throttle;
	}
};

/** Read-only snapshot for the HUD, camera feel and the engine sound. */
struct FGTBoostState
{
	bool bEnabled = false;
	double Energy = 1.0;     // 0..1
	bool bLocked = false;    // empty, waiting for a full refill
	bool bActive = false;    // boosting this tick
	double Intensity = 0.0;  // 0..1 boost actually applied
};
