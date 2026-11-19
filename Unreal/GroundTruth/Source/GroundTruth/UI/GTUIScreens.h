#pragma once

// Ground Truth UI (WS6, gt-ui): the booth screens, drawn from one plain view-model. Scenes 01 Wall, 02 Choose your aircraft, 03 Drop,
// 04 Brief, 05 Fly (05A hidden, 05B seen with the lock banner), 05C Relay scan (core version), 06 Debrief and 06B What you just
// saw (with the 06C flight code as text). All of it reads FGTFlowSnapshot (Flow/GTFlowSnapshot.h) plus FGTUIExtras and never writes
// to either. Splats are parked: no screen draws a splat card.

#include "CoreMinimal.h"
#include "UI/GTUIAnim.h"
#include "UI/GTUILogic.h"
#include "UI/GTUILogos.h"
#include "UI/GTUIPainter.h"

struct FGTUIPaintContext
{
	const FGTFlowSnapshot& Snapshot;
	const FGTUIExtras& Extras;
	const FGTUIAnimState& Anim;
	const FGTUILogos& Logos;
	/** The gallery draws a placeholder dusk landscape behind the UI so glass and scrims can be judged; the game never does. */
	bool bGalleryBackdrop = false;
	/** Filled while painting: the clickable rectangles of this frame. May be null (the layout preview). */
	FGTUIHitList* Hits = nullptr;
	/** The target the pointer is over (drawn highlighted). */
	FGTUITarget Hovered;
};

/** Paint the screen the snapshot's state names, plus the footer that must stay on screen. Game thread only. */
void GTUIPaintScreen(FGTUIPainter& Painter, const FGTUIPaintContext& Context);
