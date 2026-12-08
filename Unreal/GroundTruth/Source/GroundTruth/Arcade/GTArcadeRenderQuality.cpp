#include "Arcade/GTArcadeRenderQuality.h"

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

DEFINE_LOG_CATEGORY_STATIC(LogGTQuality, Log, All);

namespace GTArcadeQuality
{
	namespace
	{
		TAutoConsoleVariable<int32> GTCVarQuality(TEXT("gt.Render.Quality"), -1, TEXT("Ground Truth ARCADE: render quality tier 0 fast, 1 balanced, 2 high; -1 = from -GTRenderQuality= (default balanced). Takes effect when read at world start."), ECVF_Default);
		TAutoConsoleVariable<int32> GTCVarWaterMask(TEXT("gt.Water.Mask"), 1, TEXT("Ground Truth ARCADE: 1 = Cesium World Terrain water mask and water shading on the missions (not in the fast tier); 0 = off. Read at world start."), ECVF_Default);

		struct FCvarRow { const TCHAR* Name; const TCHAR* Fast; const TCHAR* Balanced; const TCHAR* High; };

		// One row per console variable the tiers differ on. Balanced is what the arcade shipped with before the tiers existed (so it is the measured baseline), except where a row says why not.
		const FCvarRow GTRows[] = {
			{ TEXT("r.ScreenPercentage"),                      TEXT("62"),  TEXT("80"), TEXT("100") },
			{ TEXT("r.MaxAnisotropy"),                         TEXT("4"),   TEXT("8"),  TEXT("16") },
			{ TEXT("r.Shadow.Virtual.MaxPhysicalPages"),       TEXT("1024"), TEXT("2048"), TEXT("3072") },
			{ TEXT("r.Lumen.Reflections.Allow"),               TEXT("0"),   TEXT("1"),  TEXT("1") },
		};
	}

	bool IsArcadeExe()
	{
		static const bool bArcade = FString(FPlatformProcess::ExecutableName(false)).Contains(TEXT("TerrainRunARCADE")) || FParse::Param(FCommandLine::Get(), TEXT("GTArcadeLook"));
		return bArcade;
	}

	ETier CurrentTier()
	{
		static ETier Tier = ETier::Balanced;
		static bool bRead = false;
		if (!bRead)
		{
			bRead = true;
			FString Name;
			if (FParse::Value(FCommandLine::Get(), TEXT("GTRenderQuality="), Name))
			{
				if (Name.Equals(TEXT("fast"), ESearchCase::IgnoreCase)) { Tier = ETier::Fast; }
				else if (Name.Equals(TEXT("high"), ESearchCase::IgnoreCase)) { Tier = ETier::High; }
				else { Tier = ETier::Balanced; }
			}
		}
		const int32 Cv = GTCVarQuality.GetValueOnGameThread();
		return Cv >= 0 ? static_cast<ETier>(FMath::Clamp(Cv, 0, 2)) : Tier;
	}

	const TCHAR* TierName(ETier Tier)
	{
		return Tier == ETier::Fast ? TEXT("fast") : (Tier == ETier::High ? TEXT("high") : TEXT("balanced"));
	}

	void ApplyOnce()
	{
		static bool bDone = false;
		if (bDone || !IsArcadeExe()) { return; }
		bDone = true;
		const ETier Tier = CurrentTier();
		int32 Set = 0;
		for (const FCvarRow& Row : GTRows)
		{
			IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Row.Name);
			if (!Var) { UE_LOG(LogGTQuality, Warning, TEXT("GTQUALITY: console variable %s not found."), Row.Name); continue; }
			Var->Set(Tier == ETier::Fast ? Row.Fast : (Tier == ETier::High ? Row.High : Row.Balanced), ECVF_SetByCode);
			++Set;
		}
		UE_LOG(LogGTQuality, Display, TEXT("GTQUALITY: arcade render tier %s, %d console variables set."), TierName(Tier), Set);
	}

	bool WaterMaskWanted()
	{
		return IsArcadeExe() && GTCVarWaterMask.GetValueOnGameThread() != 0 && CurrentTier() != ETier::Fast && !FParse::Param(FCommandLine::Get(), TEXT("GTNoWater"));
	}

	float AmbientOcclusionIntensity()
	{
		return 0.0f;
	}
}
