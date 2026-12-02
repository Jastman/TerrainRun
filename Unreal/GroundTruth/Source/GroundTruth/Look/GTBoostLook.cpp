#include "Look/GTBoostLook.h"

#include "Camera/CameraComponent.h"
#include "HAL/IConsoleManager.h"

namespace
{
	TAutoConsoleVariable<int32> GTBoostCVarLook(TEXT("gt.Boost.Look"), 1, TEXT("Ground Truth: 1 = boost FOV kick, shake and post-process on the chase camera (default); 0 = off."), ECVF_Default);
	// [Gemini GEM-LOOK] Lowered default extra boost FOV 7.0 -> 5.0 so PETREL combined FOV stays <= 97 deg.
	TAutoConsoleVariable<float> GTBoostCVarFov(TEXT("gt.Boost.Fov"), 5.0f, TEXT("Ground Truth: extra field of view in degrees at full boost (default 5)."), ECVF_Default);
	TAutoConsoleVariable<float> GTBoostCVarShake(TEXT("gt.Boost.Shake"), 0.22f, TEXT("Ground Truth: camera shake amplitude in degrees at full boost (default 0.22)."), ECVF_Default);
	TAutoConsoleVariable<float> GTBoostCVarBlur(TEXT("gt.Boost.MotionBlur"), 0.0f,
		TEXT("Ground Truth: camera motion blur amount at full boost (default 0). Only visible with r.MotionBlurQuality > 0 (DefaultEngine.ini sets 0)."), ECVF_Default);
	TAutoConsoleVariable<float> GTBoostCVarPreview(TEXT("gt.Boost.Preview"), 0.0f,
		TEXT("Ground Truth: 0 (default); 0..1 shows the boost camera look and the HALCYON afterburner at that intensity without boosting (frame captures only, never the flight)."), ECVF_Default);
}

FGTBoostState FGTBoostLook::WithPreview(const FGTBoostState& Boost)
{
	const float Preview = FMath::Clamp(GTBoostCVarPreview.GetValueOnGameThread(), 0.0f, 1.0f);
	if (Preview <= 0.0f) { return Boost; }
	FGTBoostState Out = Boost;
	Out.bEnabled = true;
	Out.bActive = true;
	Out.Intensity = Preview;
	return Out;
}

void FGTBoostLook::Update(float DeltaSeconds, const FGTBoostState& Boost, bool bAllowed)
{
	TimeSeconds += DeltaSeconds;
	const float Target = (bAllowed && Boost.bEnabled && GTBoostCVarLook.GetValueOnGameThread() != 0) ? static_cast<float>(Boost.Intensity) : 0.0f;
	const float Tau = Target > Amount ? 0.25f : 0.6f;
	Amount += (Target - Amount) * (1.0f - FMath::Exp(-DeltaSeconds / Tau));
	if (Amount < 0.001f && Target <= 0.0f) { Amount = 0.0f; }
}

void FGTBoostLook::Apply(UCameraComponent* Camera) const
{
	if (!Camera) { return; }
	const float A = FMath::SmoothStep(0.0f, 1.0f, Amount);
	FPostProcessSettings& P = Camera->PostProcessSettings;
	// [Gemini GEM-LOOK] Keep PostProcessBlendWeight = 1.0f so GTGlobeScene space EV100 lock and GTBriefHoloActor anti-whiteout are never zeroed out when not boosting.
	Camera->PostProcessBlendWeight = 1.0f;
	if (A <= 0.001f)
	{
		// Clear only boost-owned override flags; leave exposure fields untouched.
		P.bOverride_VignetteIntensity = false;
		P.bOverride_SceneFringeIntensity = false;
		P.bOverride_MotionBlurAmount = false;
		P.bOverride_MotionBlurMax = false;
		return;
	}

	Camera->SetFieldOfView(Camera->FieldOfView + GTBoostCVarFov.GetValueOnGameThread() * A);

	// A small rotational shake: three incommensurate sines per axis, so it never visibly loops. Rotational, so it reads the same at any camera distance.
	const float Amp = GTBoostCVarShake.GetValueOnGameThread() * A;
	const float T = TimeSeconds;
	const float Pitch = Amp * (0.55f * FMath::Sin(T * 23.0f) + 0.30f * FMath::Sin(T * 37.7f + 1.3f) + 0.15f * FMath::Sin(T * 61.1f + 0.4f));
	const float Yaw = Amp * (0.55f * FMath::Sin(T * 19.3f + 2.1f) + 0.30f * FMath::Sin(T * 41.9f + 0.7f) + 0.15f * FMath::Sin(T * 57.3f + 2.9f));
	Camera->AddLocalRotation(FRotator(Pitch, Yaw, 0.0f));

	// [Gemini GEM-LOOK] Lerp boost-only overrides directly (since PostProcessBlendWeight stays 1.0f); vignette toned down from 0.85 -> 0.55 over PP_Global's 0.22 baseline.
	constexpr float FringeMax = 2.2f;
	P.bOverride_SceneFringeIntensity = true;
	P.SceneFringeIntensity = FMath::Lerp(0.0f, FringeMax, A);
	P.bOverride_VignetteIntensity = true;
	P.VignetteIntensity = FMath::Lerp(0.22f, 0.55f, A);
	const float Blur = GTBoostCVarBlur.GetValueOnGameThread();
	P.bOverride_MotionBlurAmount = Blur > 0.0f;
	P.MotionBlurAmount = Blur * A;
	P.bOverride_MotionBlurMax = Blur > 0.0f;
	P.MotionBlurMax = 3.0f;
}
