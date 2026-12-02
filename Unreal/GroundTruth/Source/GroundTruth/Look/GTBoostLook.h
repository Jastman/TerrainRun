#pragma once

#include "CoreMinimal.h"

#include "Flight/GTBoost.h"

class UCameraComponent;

/**
 * Boost feel on the chase camera (2026-11-28, boost session): an FOV kick, a small rotational shake and a camera post-process (chromatic fringe,
 * a stronger vignette, optional motion blur) that ramp in and out with a smoothed boost amount. Presentation only: the flight core never sees it.
 * [Gemini GEM-LOOK] Keeps Camera->PostProcessBlendWeight = 1.0f and toggles only boost-owned override bits (vignette, scene fringe, optional blur)
 * so other camera post-process owners (GTGlobeScene space EV100 lock, GTBriefHoloActor anti-whiteout) are never zeroed out when not boosting.
 *
 * Console variables (read every frame):
 *   gt.Boost.Look        1 (default) on, 0 off
 *   gt.Boost.Fov         extra FOV degrees at full boost (default 5)
 *   gt.Boost.Shake       shake amplitude in degrees at full boost (default 0.22)
 *   gt.Boost.Preview     0 (default); 0..1 shows the boost look and afterburner at that intensity without boosting (frame captures only)
 *   gt.Boost.MotionBlur  camera motion blur amount at full boost (default 0; needs r.MotionBlurQuality > 0, which DefaultEngine.ini sets to 0)
 */
struct GROUNDTRUTH_API FGTBoostLook
{
	/** 0..1, smoothed: rises in about 0.25 s when boost is applied, falls in about 0.6 s after it stops. */
	float Amount = 0.0f;
	float TimeSeconds = 0.0f;

	void Reset() { Amount = 0.0f; TimeSeconds = 0.0f; }

	/** Steps the amount. bAllowed false (a cinematic pose, not flying) eases it out. */
	void Update(float DeltaSeconds, const FGTBoostState& Boost, bool bAllowed);

	/** Boost unchanged, unless gt.Boost.Preview > 0: then active at that intensity (visuals only, for frame captures; the flight never sees it). */
	static FGTBoostState WithPreview(const FGTBoostState& Boost);

	/** Applies to the camera after the chase pose has set its location, rotation and FOV. */
	void Apply(UCameraComponent* Camera) const;
};
