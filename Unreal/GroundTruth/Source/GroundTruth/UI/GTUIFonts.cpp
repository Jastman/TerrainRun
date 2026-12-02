#include "UI/GTUIFonts.h"

#include "Dom/JsonObject.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GroundTruth.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Rendering/SlateRenderer.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/CoreStyle.h"

namespace
{
	/** Where the font files go and where the table lives (project content, loose files, like the logos). */
	FString GTUIFontDir()
	{
		return FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData/UI/Fonts"));
	}

	struct FGTUISlotDefaults
	{
		const TCHAR* Key;               // key in font_slots.json
		const TCHAR* TargetFile;        // used when the JSON is missing
		const TCHAR* EngineFallback;    // under Engine/Content/Slate/Fonts
		const TCHAR* DefaultTypeface;   // typeface name in the engine's default composite (last resort)
	};

	const FGTUISlotDefaults GTUISlotTable[] =
	{
		{ TEXT("display"), TEXT("BigShouldersDisplay-ExtraBold.ttf"), TEXT("Roboto-BoldCondensed.ttf"), TEXT("Bold") },
		{ TEXT("mono"), TEXT("IBMPlexMono-Medium.ttf"), TEXT("DroidSansMono.ttf"), TEXT("Regular") },
		{ TEXT("sans"), TEXT("IBMPlexSans-Regular.ttf"), TEXT("Roboto-Regular.ttf"), TEXT("Regular") },
	};
	static_assert(UE_ARRAY_COUNT(GTUISlotTable) == static_cast<int32>(EGTUIFont::Count), "one table row per font slot");
}

FGTUIFonts& FGTUIFonts::Get()
{
	// Heap allocated and never freed on purpose: the composite fonts register with the garbage collector, and a static destructor
	// at process exit could run after the engine has torn that down.
	static FGTUIFonts* Instance = new FGTUIFonts();
	if (!Instance->bInitialized)
	{
		Instance->Initialize();
	}
	return *Instance;
}

const TCHAR* FGTUIFonts::SlotName(EGTUIFont Slot)
{
	switch (Slot)
	{
	case EGTUIFont::Display: return TEXT("Display");
	case EGTUIFont::Mono: return TEXT("Mono");
	case EGTUIFont::Sans: return TEXT("Sans");
	default: break;
	}
	return TEXT("?");
}

void FGTUIFonts::Initialize()
{
	bInitialized = true;
	MeasureCache.Reset();

	// Optional table: the file names to look for per slot, in order.
	TSharedPtr<FJsonObject> SlotsJson;
	{
		FString Text;
		const FString TablePath = FPaths::Combine(GTUIFontDir(), TEXT("font_slots.json"));
		if (FFileHelper::LoadFileToString(Text, *TablePath))
		{
			TSharedPtr<FJsonObject> Root;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
			if (FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid())
			{
				const TSharedPtr<FJsonObject>* Found = nullptr;
				if (Root->TryGetObjectField(TEXT("slots"), Found) && Found)
				{
					SlotsJson = *Found;
				}
			}
			else
			{
				UE_LOG(LogGroundTruth, Warning, TEXT("GTUI fonts: %s is not valid JSON; using the built-in slot table."), *TablePath);
			}
		}
	}

	for (int32 I = 0; I < static_cast<int32>(EGTUIFont::Count); ++I)
	{
		const FGTUISlotDefaults& Def = GTUISlotTable[I];
		FSlot& Slot = Slots[I];
		Slot = FSlot();

		TArray<FString> Candidates;
		if (SlotsJson.IsValid())
		{
			const TSharedPtr<FJsonObject>* SlotObject = nullptr;
			if (SlotsJson->TryGetObjectField(Def.Key, SlotObject) && SlotObject)
			{
				const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
				if ((*SlotObject)->TryGetArrayField(TEXT("files"), Files) && Files)
				{
					for (const TSharedPtr<FJsonValue>& V : *Files)
					{
						FString Name;
						if (V.IsValid() && V->TryGetString(Name) && !Name.IsEmpty())
						{
							Candidates.Add(Name);
						}
					}
				}
			}
		}
		if (Candidates.IsEmpty())
		{
			Candidates.Add(Def.TargetFile);
		}
		Slot.TargetFile = Candidates[0];

		FString Chosen;
		for (const FString& Name : Candidates)
		{
			// A bare file name only: never follow a path out of the font folder.
			if (Name.Contains(TEXT("/")) || Name.Contains(TEXT("\\")) || Name.Contains(TEXT("..")))
			{
				continue;
			}
			const FString Full = FPaths::Combine(GTUIFontDir(), Name);
			if (IFileManager::Get().FileExists(*Full))
			{
				Chosen = Full;
				Slot.bPlaceholder = false;
				break;
			}
		}
		if (Chosen.IsEmpty())
		{
			const FString Engine = FPaths::Combine(FPaths::EngineContentDir(), TEXT("Slate/Fonts"), Def.EngineFallback);
			if (IFileManager::Get().FileExists(*Engine))
			{
				Chosen = Engine;
			}
		}

		if (!Chosen.IsEmpty())
		{
			Slot.Composite = MakeShared<FStandaloneCompositeFont>(FName(*FString::Printf(TEXT("GTUI_%s"), SlotName(static_cast<EGTUIFont>(I)))), Chosen, EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
			Slot.Typeface = NAME_None;
			Slot.ResolvedFile = Chosen;
		}
		else
		{
			// Last resort: the engine's default Slate composite (Roboto), so text always draws.
			const FSlateFontInfo Default = FCoreStyle::GetDefaultFontStyle(Def.DefaultTypeface, 12);
			Slot.Composite = Default.CompositeFont;
			Slot.Typeface = Def.DefaultTypeface;
			Slot.ResolvedFile = TEXT("(engine default Slate font)");
		}
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTUI fonts:\n%s"), *Describe());
}

FSlateFontInfo FGTUIFonts::Make(EGTUIFont Slot, float EmSlateUnits, int32 LetterSpacing) const
{
	const int32 Index = FMath::Clamp(static_cast<int32>(Slot), 0, static_cast<int32>(EGTUIFont::Count) - 1);
	const FSlot& S = Slots[Index];
	const float Size = FMath::Max(1.0f, FMath::RoundToFloat(EmSlateUnits) * PointsPerSlateUnit);
	FSlateFontInfo Info(S.Composite, Size, S.Typeface);
	Info.LetterSpacing = LetterSpacing;
	return Info;
}

FVector2f FGTUIFonts::Measure(const FString& Text, EGTUIFont Slot, float EmSlateUnits, int32 LetterSpacing) const
{
	if (Text.IsEmpty())
	{
		return FVector2f::ZeroVector;
	}
	uint32 Hash = GetTypeHash(Text);
	Hash = HashCombine(Hash, GetTypeHash(static_cast<int32>(Slot)));
	Hash = HashCombine(Hash, GetTypeHash(FMath::RoundToInt(EmSlateUnits * 4.0f)));
	Hash = HashCombine(Hash, GetTypeHash(LetterSpacing));
	const uint64 Key = (static_cast<uint64>(Hash) << 32) | static_cast<uint64>(Text.Len());
	if (const FVector2f* Hit = MeasureCache.Find(Key))
	{
		return *Hit;
	}

	FVector2f Size(Text.Len() * EmSlateUnits * 0.55f, EmSlateUnits * 1.2f);   // estimate, used only without a renderer
	if (FSlateApplication::IsInitialized())
	{
		if (FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer())
		{
			const TSharedRef<FSlateFontMeasure> Service = Renderer->GetFontMeasureService();
			const FSlateFontInfo Info = Make(Slot, EmSlateUnits, LetterSpacing);
			Size = FVector2f(Service->Measure(Text, Info, 1.0f));
		}
		else
		{
			return Size;   // not cached: the real measure will come once the renderer exists
		}
	}
	else
	{
		return Size;
	}
	if (MeasureCache.Num() > 4096)
	{
		MeasureCache.Reset();
	}
	MeasureCache.Add(Key, Size);
	return Size;
}

bool FGTUIFonts::IsPlaceholder(EGTUIFont Slot) const
{
	const int32 Index = static_cast<int32>(Slot);
	return Index >= 0 && Index < static_cast<int32>(EGTUIFont::Count) ? Slots[Index].bPlaceholder : true;
}

FString FGTUIFonts::Describe() const
{
	FString Out;
	for (int32 I = 0; I < static_cast<int32>(EGTUIFont::Count); ++I)
	{
		Out += FString::Printf(TEXT("  %-8s %s  (%s; target file %s)\n"), SlotName(static_cast<EGTUIFont>(I)), *Slots[I].ResolvedFile,
			Slots[I].bPlaceholder ? TEXT("engine placeholder") : TEXT("project font"), *Slots[I].TargetFile);
	}
	return Out;
}
