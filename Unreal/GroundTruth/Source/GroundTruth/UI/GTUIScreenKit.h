#pragma once

// Ground Truth UI (WS6, gt-ui): private to the screen files. One class holds the painter and the data for a frame and has one
// method per screen. GTUIScreens.cpp has the shared pieces and scenes 01 to 04; GTUIScreensFlight.cpp has 05 to 06B.

#include "UI/GTUIScreens.h"

class FGTUIScreenKit
{
public:
	FGTUIScreenKit(FGTUIPainter& InPainter, const FGTUIPaintContext& InContext);

	// Shared.
	void Backdrop();
	void Footer();
	void GalleryTag();
	void DevHints();
	/** The settings menu (Tab or Start, development builds): a modal panel of rows over a scrim; rows are click targets (UI/GTUIInput.h SettingsRow). */
	void SettingsMenu();
	/** ARCADE: the cabinet's staff Settings screen with its Updates section (UI/GTUIArcadeSettings.cpp); SettingsMenu() hands over to it when S.ArcadeSettings.bActive. */
	void ArcadeSettingsMenu();
	void Cursor();
	void Swatches();

	// Scenes.
	void Wall();
	void Choose();
	/** ARCADE (Jake, 2026-12-07): the first stage of Choose, three big mode cards (Arcade/GTArcadeModes.h); Choose() hands over to it while the snapshot's Mode.bActive is set. */
	void ModeSelect();
	/** ARCADE Free Fly (UI/GTUIScreensArcade.cpp): the two stages of Choose after the FREE FLY card, the globe with the list of places and the aircraft select. Choose() hands over
	 *  to them while the snapshot's FreeFly.bGlobeActive or FreeFly.bAircraftActive is set. */
	void FreeFlyGlobe();
	void AircraftSelect();
	/** ARCADE Free Fly: the flight's own HUD (no clock, score, gates or relay). Fly() hands over to it while the snapshot's Session.bFreeFly is set. */
	void FreeFlyHud();
	void Drop();
	void Brief();
	// ARCADE: the CLASSIFIED treatment of the locked ANTIPODE (Arcade/GTArcadeUnlocks.h): picture, text panel and the bars that stand for words.
	void ClassifiedImage(FVector2f Pos, FVector2f Size, const std::string& AircraftName);
	void ClassifiedPanel(FVector2f Pos, float Width, const FGTAircraftChoice& Card, const std::string& MissionLabel);
	void RedactBars(FVector2f Pos, const FString& Text, EGTUIFont Font, float Px, float Tracking, bool bBold, float BarHeight);
	/** World loading overlay (GTUIScreensLoading.cpp): drawn over any state while the snapshot's Loading is active, then fades out. */
	void Loading();
	/** Pre-flight beat and the 3-2-1 between the Brief and the flight (GTUIScreensLoading.cpp). */
	void Launch();
	/** ARCADE Versus: whose view the countdown cinematic is showing (PLAYER 1, PLAYER 2, both). */
	void DrawVersusLaunchCaption();
	/** MISSION START, over the first moments of Fly (GTUIScreensLoading.cpp). */
	void MissionStartBanner();
	void Fly();
	void Acquire();
	void Scan();
	void Debrief();
	void Recap();
	/** Debrief and Recap only: in the last 30 s before the booth returns to the Wall by itself, a small centred "Returning to start in N s" line and a draining bar
	 *  in the free band under the content. Nothing is drawn before that (snapshot PostMissionReturnSecondsRemaining < 0). */
	void PostMissionCountdown();
	/** ARCADE: the small version label in the very bottom right corner of the Wall and the boot screen (UI/GTUIScreensLoading.cpp). */
	void VersionTag();

private:
	static FString U(const std::string& Utf8) { return FString(UTF8_TO_TCHAR(Utf8.c_str())); }
	static FString U(const char* Utf8) { return FString(UTF8_TO_TCHAR(Utf8)); }

	/** Entrance animation for a group of elements: fade up, staggered by Group. */
	void Enter(int32 Group);
	void EndEnter();

	/** Left edge x so a block of Width ends at the right margin. */
	static float RightX(float Width) { return GTUI::kDesignWidth - GTUI::kMargin - Width; }

	// Pieces.
	float DrawLogoPair(FVector2f Pos, float CesiumHeight, float BentleyHeight, EGTUIAlign Align);
	void DrawSilhouette(EGTAircraftId Aircraft, FVector2f Pos, FVector2f Size, const GTUI::FRgba& Color, float RotateDeg = 0.0f);   // RotateDeg turns the line art clockwise about its centre (the nose points up at 0)
	void DrawTerrainThumb(const std::string& TerrainText, FVector2f Pos, FVector2f Size);
	void DrawBar(FVector2f Pos, float Fraction, const GTUI::FRgba& On, const GTUI::FRgba& Off);
	void DrawStatBlock(FVector2f Pos, const FString& LabelText, const FString& Value, const GTUI::FRgba& ValueColor, float ValuePx);
	/** The circular minimap (2026-12-02): imagery cropped to a circle, the route clipped to it, the relay and the aircraft arrow kept inside it. */
	void DrawMiniMap(FVector2f Centre, float Radius, bool bSeen);
	/** The bottom-right block: imagery credit, the circular minimap, the relay pill (bearing arrow and distance) on its lower rim, altitude and speed beneath. */
	void DrawNavPod(EGTAircraftId Aircraft, bool bSeen);
	/** The strip's left wing: the mission clock and the par time. */
	void DrawClockPanel();
	/** The next gate: corner brackets and "NEXT 34 M" when the whole ring is in view, an edge arrow with the same label when it is not. */
	void DrawNextGateMarker();
	void DrawNextGateReadout(const FString& Label, FVector2f Anchor, float ViewWidth, EGTUIAlign Align);
	/** The start-of-mission controls: the keyboard cap list or the gamepad silhouette, faded by Fade (GTUIScreensFlight.cpp). */
	void DrawControlsCard(EGTAircraftId Aircraft, float Fade);
	void DrawGamepadCard(FVector2f Pos, EGTAircraftId Aircraft);
	/** The Brief's route map: imagery, the route, numbered gates, the start and the target (2026-11-28). */
	void DrawBriefMap(FVector2f Pos, FVector2f Size);
	void DrawStructurePlan(FVector2f Pos, FVector2f Size);
	/** A prompt pill for an action or a Fly prompt, with the device-aware glyph and second line. */
	FVector2f PromptPill(const GTUI::FPrompt& Prompt, const FString& Label, FVector2f Pos, const FGTUITarget& Target, bool bPulse = false, bool bAmberEdge = false);
	GTUI::FRgba StructureColor(const FGTStructureInfo& Info) const;
	void DrawRedEdge(float Blend);
	/** Speed streaks, the terrain-proximity warning, the crash beat and a small speed readout (2026-11-10; UI/GTUIFlightFx.cpp). */
	void DrawFlightFx();
	void DrawMarginPanel(FVector2f Pos, float Width, EGTAircraftId Aircraft);
	/** The compact radar warning (right edge, below the gates panel, never over the middle of the screen): what is seen, the lock ring with the
	 *  seconds left, how to get out, a bearing arrow to the radar and the ILLUSTRATIVE tag. Gate counter, pips, streak and flash. 2026-11-10. */
	void DrawRadarWarning();
	void DrawGatesPanel();
	/** The live score (2026-12-02, UI/GTUIScoreHud.cpp): the score panel left of the clock on every mission (banked points, combo chip, what is paying or costing
	 *  now) and the score pops over the middle of the view (+points on a gate, GATE MISSED, COMBO LOST). */
	void DrawScorePanel();
	void DrawScorePops();
	/** ARCADE Versus Battle (UI/GTUIScreensArcade.cpp): the 1P and 2P tags on the mission list's aircraft card, both players fly the mission's aircraft. Pos: the top left of the pair (124 x 34). */
	void DrawVersusChips(FVector2f Pos);
	/** ARCADE Versus Battle: the in-flight score bar (both pilots, round pips, effects, the gap). Nothing unless a Versus round is live. */
	void DrawVersusHud();
	/** ARCADE Versus split screen: the two views side by side (each with the whole single-player HUD), the score bar above them and the shared minimap below. Fly() hands over to it. */
	void FlySplit();
	void DrawVersusMiniMap();
	/** One split view's own HUD on a 960 x 1080 canvas (lives, gates, speed, boost, the next-gate marker, warnings and gate points). */
	void DrawSplitView(int32 Who, const FGTLiveFlight& L);
	void DrawSplitTag(int32 Who);
	void DrawVersusSplitBar();
	/** ARCADE Versus: the full-screen win screen (over the orbit camera). Debrief() hands over to it once the round is closed. */
	void DrawVersusWinScreen();
	/** ARCADE Versus Battle: the results panel on the Debrief (winner, scores, A = rematch, B = exit), in the right column at Rx0 and width Rw. */
	void DrawVersusResult(float Rx0, float Rw);

public:
	/** True for the kit that paints one of the two Versus views: it leaves out what is drawn once over both (the score bar). */
	bool bSubView = false;
private:
	FGTUIPainter& P;
	const FGTUIPaintContext& C;
	const FGTFlowSnapshot& S;
	const FGTUIExtras& X;
	const FGTUIAnimState& A;
};
