#pragma once

// Ground Truth UI (WS6, gt-ui): the font slot table. The storyboard type is Big Shoulders Display (headlines and numerals),
// IBM Plex Mono (labels and readouts) and IBM Plex Sans (the one sentence a brief needs). Those open-licence files are NOT in
// the repo and nothing here downloads them, so each slot falls back to a font that ships with the engine:
//
//   slot     target file (drop into Content/GroundTruthData/UI/Fonts/)   placeholder today
//   Display  BigShouldersDisplay-ExtraBold.ttf                           Engine/Content/Slate/Fonts/Roboto-BoldCondensed.ttf
//   Mono     IBMPlexMono-Medium.ttf (or -Regular)                        Engine/Content/Slate/Fonts/DroidSansMono.ttf
//   Sans     IBMPlexSans-Regular.ttf                                     Engine/Content/Slate/Fonts/Roboto-Regular.ttf
//
// Content/GroundTruthData/UI/Fonts/font_slots.json lists the same table (file names, licence, fallbacks). When a target file
// exists on disk the slot uses it with no code change; a missing or unreadable file falls back and logs once. Slot lookups are
// by role, never by font name, so a different family can be dropped in the same way.

#include "CoreMinimal.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/SlateFontInfo.h"

enum class EGTUIFont : uint8
{
	/** Headlines and big numerals: condensed, heavy. */
	Display = 0,
	/** Labels, readouts, prompts: mono, set in capitals with wide spacing. */
	Mono,
	/** The one sentence a brief needs. */
	Sans,
	Count
};

class FGTUIFonts
{
public:
	/** The process-wide table (game thread). Initialised on first use. */
	static FGTUIFonts& Get();

	/** Read the slot table and build the composite fonts. Safe to call again (it rebuilds). */
	void Initialize();

	/**
	 * A Slate font for the slot. EmSlateUnits is the em height in Slate units (what the layout calls pixels); LetterSpacing is in
	 * thousandths of an em (the storyboard's 0.14 em label tracking is 140).
	 */
	FSlateFontInfo Make(EGTUIFont Slot, float EmSlateUnits, int32 LetterSpacing = 0) const;

	/** Width and height of the text in Slate units at scale 1, cached. Falls back to an estimate with no renderer. */
	FVector2f Measure(const FString& Text, EGTUIFont Slot, float EmSlateUnits, int32 LetterSpacing = 0) const;

	/** True while the slot uses the engine placeholder (the real file is absent). */
	bool IsPlaceholder(EGTUIFont Slot) const;
	/** One line per slot for the log and UI.md: which file each slot really uses. */
	FString Describe() const;

	static const TCHAR* SlotName(EGTUIFont Slot);
	/** Slate font sizes are points at 96 dpi: 0.75 points per Slate unit of em height. */
	static constexpr float PointsPerSlateUnit = 0.75f;

private:
	struct FSlot
	{
		TSharedPtr<const FCompositeFont> Composite;
		FName Typeface = NAME_None;
		FString ResolvedFile;
		FString TargetFile;
		bool bPlaceholder = true;
	};

	FSlot Slots[static_cast<int32>(EGTUIFont::Count)];
	bool bInitialized = false;
	mutable TMap<uint64, FVector2f> MeasureCache;
};
