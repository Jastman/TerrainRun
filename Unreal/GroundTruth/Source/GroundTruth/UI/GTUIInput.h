#pragma once

// Ground Truth UI (WS6, gt-ui): the mouse side of the booth UI, as one small plain interface. gt-flow (WS5) implements
// IGTUIInputSink and turns each target into the SAME action the gamepad or keyboard would do. Plain C++, no Unreal types, tested.
//
// How it works: while it paints, the UI registers a rectangle (in 1920 x 1080 design pixels) for everything that can be clicked. The
// widget hit-tests the pointer against that list (the last registered rectangle on top) and calls the sink.
//   OnUIPointerHover(target)   the pointer moved onto a different target, or off all of them (Kind None). Hover only highlights: the UI
//                              draws its own highlight, so the sink needs to do nothing. (A flow may also treat a hovered Choose card
//                              like the stick moving the selection.)
//   OnUIPointerClick(target)   left button released over a target (Down and Up on the same target).
//
// Targets and the gamepad action each one equals (what the sink should do):
//   WallStart              anywhere on the Wall: any button wakes the Wall, as A does.
//   ChoosePin(index)       a row of the Choose location strip (Index = FGTGlobeState::Pins index). Hover = highlight (the globe turns to it); click = highlight and confirm (locked: nothing)
//   ChooseMode(index)      ARCADE mode screen card (Arcade/GTArcadeModes.h): hover = highlight, click = highlight and confirm
//   ChooseCard(index)      a card on Choose; Index is the index into FGTFlowSnapshot::Aircraft. Click = select that aircraft and confirm
//                          (move the stick to it, then A). Hover may move the selection.
//   PromptA                the pill with the A button: Launch (Brief), Fly (Choose), What you just saw (Debrief), Next flight (Recap).
//   PromptB                reserved for Back; not drawn yet.
//   PromptX                Brief: cycle the lens.
//   PromptY                Brief: toggle the radar floor.
//   ReplayPlayPause        Debrief: replay play or pause.
//   ReplayRate(rate)       Debrief: Index = 1, 2 or 4.
//   ReplayScrub            Debrief: Value = 0..1 along the scrubber (fraction of the flight time).
//   InitialLetter(slot,d)  Debrief: Index = 0..2, Direction = +1 up (next letter), -1 down (previous), 0 = just move the cursor there.
//   RecapContinue          anywhere on the Recap: the next visitor steps up, back to the Wall (the guard time still applies).
//   QuitHint               the small development-mode hint: quit the window cleanly (what Esc does).
// Fly and Scan have no targets (the cursor is hidden there).

#include <cstdint>
#include <vector>

enum class EGTUITargetKind : uint8_t
{
	None = 0,
	WallStart,
	ChooseCard,
	PromptA,
	PromptB,
	PromptX,
	PromptY,
	ReplayPlayPause,
	ReplayRate,
	ReplayScrub,
	InitialLetter,
	RecapContinue,
	QuitHint,
	ChoosePin,  // a row of the Choose location list (Index = the pin's index in FGTGlobeState::Pins; unlocked or locked)
	// [Gemini GEM-30] Escape quit confirmation modal targets.
	QuitConfirm,
	QuitCancel,
	// Settings menu: OpenSettings is the small development-mode hint (like QuitHint); SettingsRow(Index = row, Direction = -1 / +1 / 0 = confirm);
	// SettingsClose is the DONE button or a click outside the panel. The flow director handles all three itself (never the loop).
	OpenSettings,
	SettingsRow,
	SettingsClose,
	SettingsQuit,  // the "QUIT [ESC]" button at the top of the settings panel: closes the menu and asks the quit question (the director handles it)
	ChooseMode     // ARCADE: a card on the mode screen (Index = 0 Single Player, 1 Versus Battle, 2 Free Fly). Hover = highlight it; click = highlight and confirm (a locked card only shakes)
};

struct FGTUITarget
{
	EGTUITargetKind Kind = EGTUITargetKind::None;
	int32_t Index = 0;
	int32_t Direction = 0;
	/** ReplayScrub only: 0..1 along the bar, filled in by the widget when it reports a hover or click. */
	float Value = 0.0f;

	bool IsNone() const { return Kind == EGTUITargetKind::None; }
	/** Same thing (Kind, Index, Direction); Value is ignored. */
	bool Same(const FGTUITarget& O) const { return Kind == O.Kind && Index == O.Index && Direction == O.Direction; }
};

inline FGTUITarget GTUIMakeTarget(EGTUITargetKind Kind, int32_t Index = 0, int32_t Direction = 0)
{
	FGTUITarget T;
	T.Kind = Kind;
	T.Index = Index;
	T.Direction = Direction;
	return T;
}

class IGTUIInputSink
{
public:
	virtual ~IGTUIInputSink() = default;
	virtual void OnUIPointerHover(const FGTUITarget& Target) = 0;
	virtual void OnUIPointerClick(const FGTUITarget& Target) = 0;
	/** ARCADE loading cutscene (Arcade/GTArcadeLoadingClip.h): true while the screen is showing (or about to show) a clip that has not played to its end; the flow must not start the reveal or release the Drop. */
	virtual void OnUILoadingClipHold(bool /*bHold*/) {}
};

/** The clickable rectangles of the last painted frame, in design pixels. Later entries are on top. */
class FGTUIHitList
{
public:
	struct FEntry
	{
		FGTUITarget Target;
		float X = 0.0f, Y = 0.0f, W = 0.0f, H = 0.0f;
	};

	void Reset() { Entries.clear(); }
	void Add(const FGTUITarget& Target, float X, float Y, float W, float H)
	{
		if (Target.IsNone() || !(W > 0.0f) || !(H > 0.0f)) { return; }
		FEntry E;
		E.Target = Target; E.X = X; E.Y = Y; E.W = W; E.H = H;
		Entries.push_back(E);
	}
	/** The topmost entry under the point, or null. For ReplayScrub the caller computes Value from the entry. */
	const FEntry* Find(float X, float Y) const
	{
		for (size_t I = Entries.size(); I > 0; --I)
		{
			const FEntry& E = Entries[I - 1];
			if (X >= E.X && X < E.X + E.W && Y >= E.Y && Y < E.Y + E.H) { return &E; }
		}
		return nullptr;
	}
	/** The target under the point (Kind None when nothing is), with Value set for a scrubber. */
	FGTUITarget Resolve(float X, float Y) const
	{
		const FEntry* E = Find(X, Y);
		if (!E) { return FGTUITarget(); }
		FGTUITarget T = E->Target;
		if (T.Kind == EGTUITargetKind::ReplayScrub)
		{
			const float V = (X - E->X) / E->W;
			T.Value = V < 0.0f ? 0.0f : (V > 1.0f ? 1.0f : V);
		}
		return T;
	}
	size_t Count() const { return Entries.size(); }
	const std::vector<FEntry>& GetEntries() const { return Entries; }

private:
	std::vector<FEntry> Entries;
};
