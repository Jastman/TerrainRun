// Ground Truth - WS14 (gt-splat). See GTSplatPostScopeComponent.h.

#include "Showcase/Splat/GTSplatPostScopeComponent.h"

#include "Cesium3DTileset.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/LightComponent.h"
#include "Components/LocalLightComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Showcase/Splat/GTSplatLibrary.h"
#include "Showcase/Splat/GTSplatTypes.h"

TWeakObjectPtr<UGTSplatPostScopeComponent> UGTSplatPostScopeComponent::ActiveScope;

UGTSplatPostScopeComponent::UGTSplatPostScopeComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork; // after the tilesets have selected tiles this frame

	const TCHAR* const Defaults[] = {
		TEXT("r.MotionBlurQuality"),
		TEXT("r.DepthOfFieldQuality"),
		TEXT("r.AmbientOcclusionLevels"),
		TEXT("r.Lumen.ScreenProbeGather.ShortRangeAO"),
	};
	for (const TCHAR* Name : Defaults)
	{
		FGTSplatCVarOverride Override;
		Override.Name = Name;
		Override.Value = TEXT("0");
		CVarOverrides.Add(Override);
	}
}

void UGTSplatPostScopeComponent::BeginScope()
{
	if (bActive)
	{
		return;
	}
	if (ActiveScope.IsValid() && ActiveScope.Get() != this)
	{
		UE_LOG(LogGTSplat, Warning, TEXT("GTSPLAT scope: another splat scope is already active (%s); not opening a second one."),
			*ActiveScope->GetPathName());
		return;
	}
	ActiveScope = this;
	bActive = true;
	AutoIdleSeconds = 0.f;
	SavedCVars.Reset();
	SavedLights.Reset();

	for (const FGTSplatCVarOverride& Override : CVarOverrides)
	{
		FSavedCVar Saved;
		Saved.Name = Override.Name;
		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*Override.Name);
		if (CVar)
		{
			Saved.bFound = true;
			Saved.Prior = CVar->GetString();
			CVar->Set(*Override.Value, ECVF_SetByCode);
			Saved.Applied = CVar->GetString(); // as the variable formats it, for an exact comparison at restore time
		}
		else
		{
			UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT scope: console variable %s not found on this build; skipped."), *Override.Name);
		}
		SavedCVars.Add(MoveTemp(Saved));
	}

	UWorld* World = GetWorld();
	if (World && (bLimitToOneDirectionalLight || bDisableLocalLightShadows))
	{
		TArray<UDirectionalLightComponent*> Directionals;
		TArray<ULocalLightComponent*> Locals;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			TInlineComponentArray<ULightComponent*> Lights(*It);
			for (ULightComponent* Light : Lights)
			{
				if (UDirectionalLightComponent* Directional = Cast<UDirectionalLightComponent>(Light))
				{
					if (Directional->IsVisible())
					{
						Directionals.Add(Directional);
					}
				}
				else if (ULocalLightComponent* Local = Cast<ULocalLightComponent>(Light))
				{
					Locals.Add(Local);
				}
			}
		}

		if (bLimitToOneDirectionalLight && Directionals.Num() > 1)
		{
			UDirectionalLightComponent* Keep = Directionals[0];
			for (UDirectionalLightComponent* Directional : Directionals)
			{
				if (Directional->Intensity > Keep->Intensity)
				{
					Keep = Directional;
				}
			}
			for (UDirectionalLightComponent* Directional : Directionals)
			{
				if (Directional == Keep)
				{
					continue;
				}
				FSavedLight Saved;
				Saved.Light = Directional;
				Saved.bWasVisible = Directional->GetVisibleFlag();
				Saved.bWasCastShadows = Directional->CastShadows != 0;
				Saved.bChangedVisibility = true;
				Directional->SetVisibility(false);
				SavedLights.Add(Saved);
			}
		}

		if (bDisableLocalLightShadows)
		{
			for (ULocalLightComponent* Local : Locals)
			{
				if (Local->CastShadows == 0)
				{
					continue;
				}
				FSavedLight Saved;
				Saved.Light = Local;
				Saved.bWasVisible = Local->GetVisibleFlag();
				Saved.bWasCastShadows = true;
				Saved.bChangedShadows = true;
				Local->SetCastShadows(false);
				SavedLights.Add(Saved);
			}
		}
	}

	UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT scope BEGIN: %s"), *DescribeApplied());
}

void UGTSplatPostScopeComponent::EndScope()
{
	if (!bActive)
	{
		return;
	}
	bActive = false;
	if (ActiveScope.Get() == this)
	{
		ActiveScope.Reset();
	}

	for (FSavedCVar& Saved : SavedCVars)
	{
		if (!Saved.bFound)
		{
			continue;
		}
		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*Saved.Name);
		if (!CVar)
		{
			continue;
		}
		const FString Now = CVar->GetString();
		if (Now != Saved.Applied)
		{
			// Someone else changed it during the window (for example a quality-tier switch): keep their value.
			Saved.bRestoreSkipped = true;
			UE_LOG(LogGTSplat, Warning, TEXT("GTSPLAT scope: %s changed during the window (%s, expected %s); keeping the newer value."),
				*Saved.Name, *Now, *Saved.Applied);
			continue;
		}
		CVar->Set(*Saved.Prior, ECVF_SetByCode);
	}

	for (const FSavedLight& Saved : SavedLights)
	{
		ULightComponent* Light = Saved.Light.Get();
		if (!Light)
		{
			continue;
		}
		if (Saved.bChangedVisibility && !Light->GetVisibleFlag())
		{
			Light->SetVisibility(Saved.bWasVisible);
		}
		if (Saved.bChangedShadows && Light->CastShadows == 0)
		{
			Light->SetCastShadows(Saved.bWasCastShadows);
		}
	}

	FString Report;
	const bool bRestored = VerifyRestored(Report);
	UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT scope END: restored=%s %s"), bRestored ? TEXT("true") : TEXT("false"), *Report);
}

bool UGTSplatPostScopeComponent::VerifyRestored(FString& OutReport) const
{
	bool bAll = true;
	TArray<FString> Parts;
	for (const FSavedCVar& Saved : SavedCVars)
	{
		if (!Saved.bFound)
		{
			continue;
		}
		const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*Saved.Name);
		const FString Now = CVar ? CVar->GetString() : FString(TEXT("<missing>"));
		const bool bOk = !bActive && Now == Saved.Prior;
		bAll &= bOk;
		Parts.Add(FString::Printf(TEXT("%s=%s->%s%s"), *Saved.Name, *Saved.Prior, *Now, bOk ? TEXT("") : TEXT("(DIFF)")));
	}
	for (const FSavedLight& Saved : SavedLights)
	{
		const ULightComponent* Light = Saved.Light.Get();
		if (!Light)
		{
			continue;
		}
		const bool bOk = !bActive && Light->GetVisibleFlag() == Saved.bWasVisible && (Light->CastShadows != 0) == Saved.bWasCastShadows;
		bAll &= bOk;
		Parts.Add(FString::Printf(TEXT("%s visible=%d shadows=%d%s"), *Light->GetPathName(), Light->GetVisibleFlag() ? 1 : 0,
			Light->CastShadows ? 1 : 0, bOk ? TEXT("") : TEXT("(DIFF)")));
	}
	OutReport = FString::Join(Parts, TEXT("; "));
	return bAll;
}

FString UGTSplatPostScopeComponent::DescribeApplied() const
{
	TArray<FString> Parts;
	for (const FSavedCVar& Saved : SavedCVars)
	{
		Parts.Add(Saved.bFound ? FString::Printf(TEXT("%s %s->%s"), *Saved.Name, *Saved.Prior, *Saved.Applied)
							   : FString::Printf(TEXT("%s (absent)"), *Saved.Name));
	}
	int32 HiddenDirectional = 0;
	int32 ShadowsOff = 0;
	for (const FSavedLight& Saved : SavedLights)
	{
		HiddenDirectional += Saved.bChangedVisibility ? 1 : 0;
		ShadowsOff += Saved.bChangedShadows ? 1 : 0;
	}
	Parts.Add(FString::Printf(TEXT("extra directional lights hidden=%d, local light shadows off=%d"), HiddenDirectional, ShadowsOff));
	return FString::Join(Parts, TEXT(", "));
}

void UGTSplatPostScopeComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!IsValid(AutoWatchTileset))
	{
		return;
	}
	const FGTSplatFrameStats Stats = UGTSplatLibrary::SampleSplatStats(AutoWatchTileset);
	const bool bSplatsOnScreen = Stats.SplatTilesRendered > 0;
	if (bSplatsOnScreen)
	{
		AutoIdleSeconds = 0.f;
		BeginScope();
	}
	else if (bActive)
	{
		AutoIdleSeconds += DeltaTime;
		if (AutoIdleSeconds >= AutoReleaseSeconds)
		{
			EndScope();
		}
	}
}

void UGTSplatPostScopeComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	EndScope();
	Super::EndPlay(EndPlayReason);
}
