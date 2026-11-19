// Ground Truth - WS14 (gt-splat). Post-effect scope for the Gaussian splat window.
// Owned by gt-splat. See Docs/GroundTruth/SPIKE_SPLATS.md.
//
// Cesium's splat page says splats render through Niagara on a custom path that does not integrate with many built-in
// effects, and recommends turning off motion blur, ambient occlusion and depth of field while splats are on screen,
// using one directional light and reducing dynamic shadows. This component does exactly that for a window
// (the 04 Brief recon window, the 05C scan) and puts back the exact prior values afterwards.
//
// What it changes, all restored on EndScope:
//  - console variables (default list: r.MotionBlurQuality, r.DepthOfFieldQuality, r.AmbientOcclusionLevels,
//    r.Lumen.ScreenProbeGather.ShortRangeAO -> 0). The prior string value is restored at SetByCode priority, the same
//    approach as the engine's TGuardConsoleVariable. If something else changed a variable during the window
//    (for example a quality-tier switch), that newer value is kept and the conflict is logged.
//  - optionally hides every visible directional light except the brightest one;
//  - optionally turns off shadow casting on point, spot and rect lights.
// Nothing else (no post-process volume, camera or material) is touched.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GTSplatPostScopeComponent.generated.h"

class ACesium3DTileset;
class ULightComponent;

USTRUCT(BlueprintType)
struct FGTSplatCVarOverride
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	FString Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	FString Value;
};

UCLASS(ClassGroup = (GroundTruth), meta = (BlueprintSpawnableComponent))
class GROUNDTRUTH_API UGTSplatPostScopeComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UGTSplatPostScopeComponent();

	/** Console variables set for the window. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	TArray<FGTSplatCVarOverride> CVarOverrides;

	/** Hide all visible directional lights except the brightest one during the window. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	bool bLimitToOneDirectionalLight = true;

	/** Turn off shadow casting on point, spot and rect lights during the window. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	bool bDisableLocalLightShadows = true;

	/**
	 * Optional automatic mode: when set, the scope opens while this tileset renders at least one splat tile and
	 * closes AutoReleaseSeconds after it stops. Leave empty and call BeginScope/EndScope from the flow instead.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	TObjectPtr<ACesium3DTileset> AutoWatchTileset;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat", meta = (ClampMin = 0.0))
	float AutoReleaseSeconds = 0.5f;

	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Splat")
	void BeginScope();

	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Splat")
	void EndScope();

	UFUNCTION(BlueprintPure, Category = "GroundTruth|Splat")
	bool IsScopeActive() const { return bActive; }

	/**
	 * After EndScope: true if every value this scope changed is back to the value captured at BeginScope.
	 * OutReport lists each item as name=prior->now.
	 */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Splat")
	bool VerifyRestored(FString& OutReport) const;

	/** Human-readable list of what the scope applied (for the spike log). */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Splat")
	FString DescribeApplied() const;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	struct FSavedCVar
	{
		FString Name;
		FString Prior;
		FString Applied;
		bool bFound = false;
		bool bRestoreSkipped = false;
	};
	struct FSavedLight
	{
		TWeakObjectPtr<ULightComponent> Light;
		bool bWasVisible = true;
		bool bWasCastShadows = true;
		bool bChangedVisibility = false;
		bool bChangedShadows = false;
	};

	bool bActive = false;
	float AutoIdleSeconds = 0.f;
	TArray<FSavedCVar> SavedCVars;
	TArray<FSavedLight> SavedLights;

	/** One scope at a time per process: nested scopes would restore in the wrong order. */
	static TWeakObjectPtr<UGTSplatPostScopeComponent> ActiveScope;
};
