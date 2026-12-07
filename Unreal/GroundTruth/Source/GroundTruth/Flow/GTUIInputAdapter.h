#pragma once

// Mouse and touch into the booth loop (WS5): turns a target the UI reports (UI/GTUIInput.h, gt-ui) into the loop input the gamepad or
// keyboard would give for the same thing. Plain C++, header-only, tested; the flow director implements IGTUIInputSink with it.
//
//   WallStart            -> any button (A)               PromptA  -> A (Launch, Fly, What you just saw, Next flight)
//   ChoosePin(i) hover   -> highlight row i (globe turns)  ChoosePin(i) click -> highlight row i and A (a locked row does nothing)
//   ChooseCard(i) hover  -> highlight card i             ChooseCard(i) click -> select card i and A
//   ChooseMode(i) hover  -> highlight mode card i        ChooseMode(i) click -> highlight mode card i and A (ARCADE mode screen)
//   PromptX / PromptY    -> X lens / Y radar floor       PromptB  -> back (the loop has no use for it)
//   ReplayPlayPause      -> LB                           ReplayRate(1|2|4) -> set that rate        ReplayScrub(v) -> jump to v of the flight
//   InitialLetter(s, d)  -> cursor to letter s, then up (d = 1), down (d = -1) or just the cursor (d = 0)
//   RecapContinue        -> A (the Recap's guard time still applies)
//   QuitHint             -> quit, but only in development mode: the same rule as Esc (FGTQuitGuard::AllowsUiQuit); never in kiosk mode

#include "Flow/GTInputLayer.h"
#include "UI/GTUIInput.h"

struct FGTUIActionResult
{
	FGTFlowInput Input;
	/** A click on the development-mode quit hint (the caller checks the kiosk rule before exiting). */
	bool bRequestsQuit = false;
};

inline FGTUIActionResult GTUITargetToAction(const FGTUITarget& Target, bool bClick)
{
	FGTUIActionResult R;
	FGTFlowInput& In = R.Input;
	if (!bClick)
	{
		// Hover only moves the Choose selection (as the stick would); everything else highlights in the UI.
		if (Target.Kind == EGTUITargetKind::ChooseCard && Target.Index >= 0) { In.SelectIndex = Target.Index; In.bAnyButton = true; }
		if (Target.Kind == EGTUITargetKind::ChoosePin && Target.Index >= 0) { In.ChoosePin = Target.Index; In.bAnyButton = true; }
		if (Target.Kind == EGTUITargetKind::ChooseMode && Target.Index >= 0) { In.ModeSelect = Target.Index; In.bAnyButton = true; }
		return R;
	}
	In.bAnyButton = true;
	switch (Target.Kind)
	{
	case EGTUITargetKind::None: In.bAnyButton = false; break;
	case EGTUITargetKind::WallStart: In.bConfirm = true; break;
	case EGTUITargetKind::ChooseCard: In.SelectIndex = Target.Index; In.bConfirm = true; break;
	case EGTUITargetKind::ChoosePin: In.ChoosePin = Target.Index; In.bConfirm = true; break;
	case EGTUITargetKind::ChooseMode: In.ModeSelect = Target.Index; In.bConfirm = true; break;
	case EGTUITargetKind::PromptA: In.bConfirm = true; break;
	case EGTUITargetKind::PromptB: In.bBack = true; In.bAnyButton = false; break;
	case EGTUITargetKind::PromptX: In.bCycleLens = true; break;
	case EGTUITargetKind::PromptY: In.bToggleFloor = true; break;
	case EGTUITargetKind::ReplayPlayPause: In.bReplayPlayPause = true; break;
	case EGTUITargetKind::ReplayRate: In.ReplaySetRate = Target.Index; break;
	case EGTUITargetKind::ReplayScrub: In.ReplaySeek = Target.Value; break;
	case EGTUITargetKind::InitialLetter:
		In.InitialsCursor = Target.Index;
		if (Target.Direction > 0) { In.MoveY = 1; }
		else if (Target.Direction < 0) { In.MoveY = -1; }
		break;
	case EGTUITargetKind::RecapContinue: In.bConfirm = true; break;
	case EGTUITargetKind::QuitHint: R.bRequestsQuit = true; In.bAnyButton = false; break;
	case EGTUITargetKind::OpenSettings: case EGTUITargetKind::SettingsRow: case EGTUITargetKind::SettingsClose:
		In.bAnyButton = false; break;   // the flow director handles the settings targets itself; the loop never sees them
	default: In.bAnyButton = false; break;
	}
	return R;
}
