#pragma once

// Ground Truth UI (WS6, gt-ui): the plain-C++ rules behind the screens. No Unreal types, so everything here is tested without
// the editor (UI/PlainTests, see UI.md). The screens read FGTFlowSnapshot (Flow/GTFlowSnapshot.h, WS5) plus the small FGTUIExtras
// below; they never write to it.
//
// Conventions kept here, in one place, so they cannot drift between screens:
//  - HiddenMarginM: POSITIVE MEANS HIDDEN. "HIDDEN +38 m", "SEEN -12 m" (a real minus sign). Never the other sign.
//  - A capability card exists only for an entry marked rendered. Splat cards are parked (kSplatCardsParked): never shown.
//    Vector tiles always carry "technology preview".
//  - Nothing says easy, hard, or "coming soon".

#include <cstdint>
#include <string>
#include <vector>

#include "Flight/GTAircraft.h"
#include "Flow/GTFlowSnapshot.h"
#include "Greybox/GTFlightCueLogic.h"
#include "UI/GTUIInput.h"
#include "UI/GTUITokens.h"

/** One line of "Today's best, by aircraft" on the Wall. Comes from the leaderboard (WS10) when it exists; none yet. */
struct FGTUILeaderEntry
{
	EGTAircraftId Aircraft = EGTAircraftId::Petrel;
	std::string Initials;       // three letters
	double FlightSeconds = 0.0;
	double SeenSeconds = 0.0;   // no longer shown (the radar-seen stat is not tracked any more); kept so older callers still compile
	int32_t Points = 0;         // the score, shown on the Wall's top 10 (last, so the gallery's brace initialisers still compile)
};

/** One board of the Wall's leaderboard panel: a title ("All Time Top 10, Waimea Canyon, Medium") and its rows, best first (at most 10). */
struct FGTUILeaderPage
{
	std::string Title;
	std::vector<FGTUILeaderEntry> Rows;    // ARCADE: the THIS WEEK column (left)
	std::vector<FGTUILeaderEntry> Rows2;   // ARCADE: the ALL TIME column (right)
};

/** What the screens need that FGTFlowSnapshot does not carry. Every field is optional; an empty or false field hides its element
 *  (nothing is invented). See UI_CONTRACT.md. */
struct FGTUIExtras
{
	/** Wall: the leaderboard boards (real rows only), one per mission and per scope (the show's, then all time). The panel shows one at a time and
	 *  rotates through them every kLeaderPageSeconds. Empty hides the panel. */
	std::vector<FGTUILeaderPage> LeaderPages;
	/** Drop: the live camera altitude of the drop path, metres above the ellipsoid. False hides the readout. */
	bool bHasDropCamera = false;
	double DropCameraAltitudeM = 0.0;
	/** Drop: vector features currently draped on the terrain. 0 hides the counter (there are no vector layers yet). */
	int DropVectorFeatures = 0;
	/** Wall: the "Streaming the same 3D Tiles to Unreal, Unity, CesiumJS" line from the storyboard. Off: it states ecosystem
	 *  support this booth build does not demonstrate. The orchestrator decides. */
	bool bShowEcosystemLine = false;
	/** Scan: the picked structure's card says "read from tile metadata" only when this is true (the authored compound behind a
	 *  facilities tileset). The placeholder compound is built from basic shapes, not read from a tile, so it says "structure data". */
	bool bMetadataFromTiles = false;
	/** The input device the visitor last used. With the keyboard active the prompt pills show keys (ENTER, WASD) as the main glyph. */
	bool bKeyboardActive = false;
	/** Development mode: a small hint "ESC TO QUIT" in the top left corner. Set by the flow; never in kiosk mode. */
	bool bShowQuitHint = false;
	/** Development mode: a small "TAB SETTINGS" hint beside the quit hint, on the screens where the menu may open. Set by the flow; never in kiosk mode. */
	bool bShowSettingsHint = false;
	/** ARCADE cabinet: the SETTINGS item (gear and word, bottom left) and the footer hint "START+COIN SETTINGS". bSettingsChipFocusable: the stick can reach it here (Wall, mode cards); bSettingsChipFocus: it has the focus now. */
	bool bCabinetSettingsChip = false;
	bool bSettingsChipFocusable = false;
	bool bSettingsChipFocus = false;
	/** Kiosk (booth) mode: the small second line of a prompt pill that names the OTHER device's key ("ENTER OR SPACE" under the gamepad
	 *  button) is not drawn while the gamepad is the active device. The pad glyph and the one-word instruction stay. Set by the flow in kiosk mode. */
	bool bHideSecondaryHints = false;
	/** Gallery only: the hovered target and a drawn cursor, so the hover states can be photographed. */
	FGTUITarget GalleryHover;
	bool bGalleryCursor = false;
	float GalleryCursorX = 0.0f;
	float GalleryCursorY = 0.0f;
	/** Gallery only: a small tag in the corner naming the frame. Never set by the game. */
	std::string GalleryTag;
	/** Gallery only: draw the colour swatch card (Night, Amber, Cyan, Red, glass) instead of a screen, so the orchestrator can read
	 *  the pixels of the screenshot and check the colour space. Never set by the game. */
	bool bGallerySwatches = false;
};

namespace GTUI
{
	/** Parked: splats are a stretch layer that is on hold. The recap never builds a splat card while this is true. */
	inline constexpr bool kSplatCardsParked = false;   // 2026-11-28 (Jake): splats are on the Recap when they really rendered
	inline constexpr const char* kTechnologyPreview = "technology preview";
	/** How long the Wall's leaderboard panel shows one board before it moves to the next. */
	inline constexpr double kLeaderPageSeconds = 8.0;
	/** The board on screen after a given time on the Wall (0 .. PageCount-1; 0 when there are no pages). */
	inline int LeaderPageIndex(double WallSeconds, int PageCount)
	{
		if (PageCount <= 1 || WallSeconds < 0.0) { return 0; }
		return static_cast<int>(WallSeconds / kLeaderPageSeconds) % PageCount;
	}
	/** A real minus sign (U+2212), UTF-8. */
	inline constexpr const char* kMinus = "\xE2\x88\x92";
	inline constexpr const char* kEnDash = "\xE2\x80\x93";
	inline constexpr const char* kMiddleDot = "\xC2\xB7";

	// ---- aircraft glyph and difficulty (the Choose mission list; Jake, 2026-11-29) ----------------------------------------------
	enum class EAircraftGlyph : uint8_t { Hexacopter, FixedWingProp, FixedWingJet, Quadcopter };   // Quadcopter: WREN (ARCADE, 2026-12-07), added last so the older values keep theirs
	inline bool NameIs(const std::string& Name, const char* Upper)
	{
		size_t I = 0;
		for (; I < Name.size() && Upper[I] != '\0'; ++I)
		{
			const char C = Name[I] >= 'a' && Name[I] <= 'z' ? static_cast<char>(Name[I] - 'a' + 'A') : Name[I];
			if (C != Upper[I]) { return false; }
		}
		return I == Name.size() && Upper[I] == '\0';
	}
	/** The icon for an aircraft name: PETREL a propeller wing, HALCYON a jet, everything else (LANTERN, MOTH) a hexacopter. */
	inline EAircraftGlyph AircraftGlyphOf(const std::string& Name)
	{
		if (NameIs(Name, "PETREL")) { return EAircraftGlyph::FixedWingProp; }
		if (NameIs(Name, "HALCYON") || NameIs(Name, "ANTIPODE")) { return EAircraftGlyph::FixedWingJet; }   // ARCADE: ANTIPODE, the unlock jet, shares the jet icon
		if (NameIs(Name, "WREN")) { return EAircraftGlyph::Quadcopter; }   // ARCADE: the camera quad has its own four-rotor icon
		return EAircraftGlyph::Hexacopter;
	}
	/** "EASY", "MEDIUM" or "HARD" for the mission list, by aircraft: the hover-and-strafe multirotors are easy, the propeller wing (it banks to turn and never
	 *  hovers) is medium, the fast jet is hard. */
	inline const char* DifficultyOf(const std::string& Name)
	{
		if (NameIs(Name, "HALCYON") || NameIs(Name, "ANTIPODE")) { return "HARD"; }
		if (NameIs(Name, "PETREL")) { return "MEDIUM"; }
		return "EASY";
	}

	// ---- formatting ----------------------------------------------------------------------------------------------------------
	/** "0:47" (whole seconds, floored). Negative or NaN reads "0:00". */
	std::string FormatClock(double Seconds);
	/** "0:45.2". */
	std::string FormatClockTenths(double Seconds);
	/** "+38 m" when hidden, "-12 m" (real minus) when seen. Below one metre it shows one decimal so the sign is never "0". */
	std::string FormatMargin(double HiddenMarginM);
	/** "1.8 s". */
	std::string FormatSeconds1(double Seconds);
	/** "8.2 km". */
	std::string FormatKm(double Meters);
	/** "640 m" below one kilometre, otherwise "2.7 km". */
	std::string FormatDistance(double Meters);
	/** "14,880". */
	std::string FormatCount(int64_t Value);
	/** "0:50" for a par time. */
	std::string FormatPar(double Seconds);
	/** Camera altitude for the Drop readout: "8,000 km", "118 km", "2.4 km", "600 m". */
	std::string FormatAltitude(double Meters);

	// ---- radar margin --------------------------------------------------------------------------------------------------------
	enum class EMarginState : uint8_t { NoFloor, Hidden, Seen };
	EMarginState ClassifyMargin(bool bFloorKnown, bool bSeen);
	/** "HIDDEN BY TERRAIN", "SEEN BY RADAR", "NO FLOOR DATA". */
	const char* MarginWord(EMarginState State);
	/** The one word on the gauge: "HIDDEN", "SEEN". */
	const char* MarginShortWord(EMarginState State);
	FRgba MarginColor(EMarginState State);
	/** Half range of the gauge in metres: the same table as the greybox HUD (LANTERN and MOTH 40, PETREL 100, HALCYON 300). */
	double GaugeHalfRangeM(EGTAircraftId Aircraft);
	/** HiddenMarginM mapped to -1 (full seen end) .. +1 (full hidden end). Clamped; NaN gives 0. */
	float GaugeFraction(double HiddenMarginM, double HalfRangeM);

	// ---- aircraft ------------------------------------------------------------------------------------------------------------
	/** The aircraft the snapshot is about: the selected card in Choose, Mission.AircraftName afterwards, PETREL when unknown. */
	EGTAircraftId ResolveAircraft(const FGTFlowSnapshot& Snapshot);
	bool IsMultirotor(EGTAircraftId Aircraft);

	/** A prompt pill: the real button on the left, one or two words on the right, the other device's equivalent as small secondary text.
	 *  Short labels only (STEER, SPEED, HUG TERRAIN): the flow's longer prompt strings are not used, they overflow the pills. */
	struct FPrompt
	{
		std::string Glyph;      // gamepad: "A", "X", "Y", "LS", "RS", "LT", "RT"
		std::string KeyGlyph;   // keyboard: "ENTER", "X", "A D", "WASD", "ESC" ...
		std::string Label;
		std::string KeyHint;    // the keyboard equivalent in words, shown small under the label while the gamepad is the active device
		std::string KeyLabel;   // [Gemini GEM-UI] optional label override when keyboard is active (e.g. multirotor Q E "Turn", IJKL "Look")
	};
	/** The three always-visible Fly prompts. Fixed wing banks and never hovers; the multirotor adds hover and strafe. LiveLabels is
	 *  accepted for source compatibility and ignored. */
	std::vector<FPrompt> FlyPrompts(EGTAircraftId Aircraft, const std::vector<std::string>& LiveLabels);
	/** ARCADE: while the cabinet input profile is on (the director sets this from GTArcadeCabinetProfileOn()), every prompt names the cabinet's controls (STICK, BUTTON 1, BUTTON 2 ...)
	 *  from the profile's button table (Arcade/GTArcadeProfile.h) instead of the booth's keys and pad buttons; the small second line is empty. False (-GTInputProfile=booth): unchanged. */
	bool CabinetPrompts();
	void SetCabinetPrompts(bool bOn);
	/** The cabinet's word for a pad glyph ("A" -> "A" (button 1 wears the letter A), "LS" -> "STICK"); the glyph itself when the cabinet has no control for it. */
	std::string CabinetFace(const std::string& PadGlyph);
	/** A fixed action prompt (label empty): "confirm" (A), "lens" (X), "floor" (Y), "back" (B), "choose" (LS), "letters" (LS). */
	FPrompt ActionPrompt(const std::string& Action);
	/** What a pill shows: the glyph and the small second line for the device in use. With the gamepad active the glyph is the pad button
	 *  and the second line the keyboard words; with the keyboard active the glyph is the key and the second line names the pad button. */
	void PromptFaces(const FPrompt& Prompt, bool bKeyboardActive, std::string& OutGlyph, std::string& OutSecondLine);

	/** A short visitor-facing name for the mission that fits one line: the terrain type of the aircraft's card ("Fjord coast") when
	 *  there is one, otherwise the mission name with any "(...)" tag and any "AIRCRAFT:" prefix removed. Never a developer label. */
	std::string VisitorMissionName(const FGTFlowSnapshot& Snapshot);
	/** The longer terrain description of the aircraft's card ("Slot canyon with walls close on both sides"), tags removed, first letter
	 *  capitalised, for a wrapped sub-line under the short title. Empty when there is none or when it only repeats the title. */
	std::string MissionTerrainSubline(const FGTFlowSnapshot& Snapshot);
	/** The Brief's route line: the mission's MEASURED route claims (Mission.RouteClaims) joined with a middle dot, first letter capitalised
	 *  ("6 bends . a 30 m crest . 6 optional gates"); empty when there are none. Never adds a claim of its own. */
	std::string BriefRouteLine(const FGTFlowSnapshot& Snapshot);
	/** Straight-line distance in metres from the radar to the middle of the route (the route point halfway along its length). 0 when the
	 *  route has fewer than two points. Used for the Brief tile when the mission carries no radar max range (the real missions have none). */
	double RadarToRouteMiddleM(const std::vector<FGTMapPoint>& Route, const FGTMapPoint& Radar);
	/** The second line of a prompt pill, after the kiosk rule: empty when bHideSecondaryHints and the gamepad is the active device. */
	std::string KioskSecondLine(const std::string& SecondLine, bool bKeyboardActive, bool bHideSecondaryHints);

	// ---- Choose card terrain thumbnails (generated line-and-fill illustrations, never a photo) -------------------------------------
	enum class EThumbStyle : uint8_t { Gorge, Slot, Valley, Coast };
	/** Picks the illustration from the card's terrain description ("slot canyon ..." gives Slot, "river gorge ..." Gorge, "fjord" Coast,
	 *  anything else Valley). Case-insensitive. */
	EThumbStyle ThumbStyleFor(const std::string& TerrainText);
	/** Ridge height 0..1 (fraction of the box height above the bottom) at Columns evenly spaced columns, for layer 0 (far) to 2 (near).
	 *  Deterministic (no random numbers). The Slot style leaves a gap near the centre whose width is the clear fraction of the box. */
	std::vector<float> ThumbRidge(EThumbStyle Style, int Layer, int Columns);

	/** The card's number line, worded to match what the log really measured ("N tiles in view at peak", not "tiles loaded"). */
	std::string HonestDetail(const std::string& Id, const std::string& Detail);
	/** Removes every "(...)" part and an "AIRCRAFT:" prefix. */
	std::string StripTags(std::string Name);

	/** Label boxes (top-left X, Y, size W, H, in the order drawn). Moves labels down, then up, until none overlaps another or any Fixed box such as a marker (with Gap). */
	struct FLabelBox
	{
		float X = 0.0f, Y = 0.0f, W = 0.0f, H = 0.0f;
	};
	void SeparateLabels(std::vector<FLabelBox>& Labels, float Gap, float MinY, float MaxY, const std::vector<FLabelBox>& Fixed = std::vector<FLabelBox>());

	/** Bounds for the Debrief map: the track, the start and the relay, plus the radar when it is not so far away that it would shrink the
	 *  track to a corner (then bRadarInside is false and the radar is drawn on the edge), with a margin. False when there is nothing to fit. */
	bool DebriefMapBounds(const FGTFlowSnapshot& Snapshot, double& MinEast, double& MaxEast, double& MinNorth, double& MaxNorth, bool& bRadarInside);

	/** Bounds for the Brief map: the route, every gate, the start and the relay, with the same margin. False when there is nothing to fit. */
	bool BriefMapBounds(const FGTMissionBrief& Mission, double& MinEast, double& MaxEast, double& MinNorth, double& MaxNorth);

	// ---- capability cards (06B) ----------------------------------------------------------------------------------------------
	struct FCapabilityCard
	{
		std::string Id;
		std::string Number;        // "01"
		std::string Name;
		std::string Sentence;
		std::string Detail;        // numbers from the log, may be empty
		std::string SeenText;      // "Seen 0:00 - 1:27", may be empty
		bool bTechnologyPreview = false;
	};
	/** Only entries marked rendered, in the given order, at most four, renumbered 01.. with no gaps. Splat entries (id "splat" or
	 *  "splats", or a name that contains "splat") are dropped while kSplatCardsParked. Vector entries are always flagged preview. */
	std::vector<FCapabilityCard> BuildCapabilityCards(const std::vector<FGTCapabilityEntry>& Entries);
	/** True when this entry would be a splat card. */
	bool IsSplatEntry(const FGTCapabilityEntry& Entry);

	// ---- layout helpers ------------------------------------------------------------------------------------------------------
	struct FRows
	{
		float RowHeight = 0.0f;
		float Gap = 0.0f;
		float Total = 0.0f;
	};
	/** N equal rows in Available height, each at most MaxRow. N <= 0 gives zeros. */
	FRows StackRows(int N, float Available, float MaxRow, float Gap);

	struct FMapFit
	{
		float Scale = 1.0f;    // design pixels per metre
		float OffsetX = 0.0f;
		float OffsetY = 0.0f;
		float Width = 0.0f;    // used size
		float Height = 0.0f;
	};
	/** Fit a rectangle of local metres into a box of Width x Height pixels, centred, north up. Degenerate bounds give scale 1. */
	FMapFit FitMap(double MinEast, double MaxEast, double MinNorth, double MaxNorth, float BoxWidth, float BoxHeight);
	/** Margin around the route on the maps: the coverage band half width (GTCoverage::kBandHalfWidthM, 160 m) plus 30 m. */
	inline constexpr double kMapBandPadM = 190.0;
	/** Grow the bounds about their centre to the box's aspect so FitMap leaves no empty border; with Outer {MinE, MaxE, MinN, MaxN}
	 *  (the basemap extent) slide them inside it where they fit. */
	void FillMapBox(double& MinEast, double& MaxEast, double& MinNorth, double& MaxNorth, float BoxWidth, float BoxHeight, const double* Outer = nullptr);
	inline float MapX(const FMapFit& Fit, double East, double MinEast) { return Fit.OffsetX + static_cast<float>(East - MinEast) * Fit.Scale; }
	inline float MapY(const FMapFit& Fit, double North, double MaxNorth) { return Fit.OffsetY + static_cast<float>(MaxNorth - North) * Fit.Scale; }

	/** Drop: which third of the camera move (0 Orbit, 1 Region, 2 Arrival) and how far through it. */
	struct FDropStage
	{
		int Index = 0;
		float Fraction = 0.0f;
	};
	FDropStage DropStageAt(double StateSeconds, double LimitSeconds);
	const char* DropStageName(int Index);

	// ---- result text ---------------------------------------------------------------------------------------------------------
	/** "RELAY REACHED", "RADAR LOCK", "OUT OF TIME", "RUN ENDED". */
	const char* OutcomeHeadline(EGTRunOutcome Outcome);
	/** One plain sentence on what happened and what the visitor can do. */
	const char* OutcomeLine(EGTRunOutcome Outcome);

	// ---- valley-run score and gates (2026-11-09) -------------------------------------------------------------------------------
	/** One cell of the Debrief score lines: a short upper-case label with its figure ("GATES 5/6", "CLOSE 12.3 S", "TIME 0:51", "SEEN 1.2 S",
	 *  "RELAY") and the signed points ("+5,900", "-1,200" with a real minus). bPenalty draws it red. */
	struct FScoreCell
	{
		std::string Text;
		std::string Points;
		bool bPenalty = false;
		bool bHighlight = false;   // the acquisition row (2026-12-02): drawn gold on a band, so the bonus is the thing the eye finds
	};
	/** The Debrief score cells in order: relay, gates (only when the mission has gates), close and hidden, time against par, seen (the hidden
	 *  bonus minus the exposure penalty). Empty when !Debrief.bScore. They add up to ScorePoints (the total floors at zero). */
	std::vector<FScoreCell> DebriefScoreCells(const FGTDebriefData& Debrief);
	/** "33,252 S" (points and grade; no grade when the run did not complete). */
	std::string DebriefScoreTotal(const FGTDebriefData& Debrief);
	/** Fly: "3/6" (passed of total), or empty when the mission has no gates. */
	std::string GateCounterText(const FGTLiveFlight& Live);
	/** Fly: "STREAK X2" when the current streak is two or more, else empty. */
	std::string GateStreakText(const FGTLiveFlight& Live);
	/** Fly: a short flash after a gate for FlashSeconds: "+1,125" (or "BULLSEYE +1,125") after a pass, "MISSED" after a miss; empty otherwise. */
	std::string GateFlashText(const FGTLiveFlight& Live, double FlashSeconds = 1.6);

	// ---- the live score, the combo and the score pops (2026-12-02, Jake: no points on screen, no "+points", the combo nearly hidden) -------------------------
	/** Fly: the banked score with thousands separators, "12,450". */
	std::string LiveScoreText(int Points);
	/** A multiplier as the HUD writes it: "X2" or "X2.5" (one decimal only when it is needed). */
	std::string MultiplierText(double Multiplier);
	/** Fly: "COMBO X2.5" while a streak is running (what the NEXT gate pays); empty without gates or without a streak. */
	std::string ComboText(const FGTLiveFlight& Live);
	/** Fly: "3 IN A ROW" for the running streak, empty below one. */
	std::string ComboStreakText(const FGTLiveFlight& Live);
	/** Fly: "CLOSE +150/S" while close-and-hidden is paying (100 points a second times its own multiplier; the Debrief calls the line CLOSE too); empty otherwise. */
	std::string CloseHiddenText(const FGTLiveFlight& Live);
	/** Fly: "SEEN -1,000/S" while the radar sees the aircraft (the exposure penalty runs), empty otherwise. */
	std::string SeenPenaltyText(const FGTLiveFlight& Live);
	/** The two lines of a score pop: Title is the big one ("+1,125", "GATE MISSED", "COMBO LOST"), Sub the small one ("BULLSEYE - COMBO X2.5 - 3 IN A ROW"). */
	struct FScorePopText
	{
		std::string Title;
		std::string Sub;
	};
	FScorePopText ScorePopText(const FGTScorePop& Pop);
	/** Pop size, 0..1.2 of full: it springs up past full size in 0.16 s, settles by 0.3 s, then holds. */
	float ScorePopScale(double AgeSeconds);
	/** Pop opacity 0..1: in over 0.06 s, out over the last 0.45 s of its life. */
	float ScorePopAlpha(const FGTScorePop& Pop);

	// ---- the acquisition bonus on the Acquire screen (2026-12-02, Jake: the bonus was not clear or celebrated) --------------
	/** Acquire: the pop at a correct press inside the timing window, "+250 FAST". */
	std::string AcquirePopText(int Points);
	/** Acquire: what a miss left behind, "4,000 BONUS NOT EARNED"; empty when the bonus is unknown. */
	std::string AcquireMissedText(int BonusPoints);
	/** A number counting up from 0 to Target over DurationSeconds (ease out), AgeSeconds after it started; Target when the age is past the duration. */
	int AcquireCountUp(int Target, double AgeSeconds, double DurationSeconds = 0.9);

	// ---- radar warning, lock timer and gate pips (2026-11-10, gt-hud; rules in Greybox/GTFlightCueLogic.h) ---------------------------------------
	/** What the compact radar warning shows, from the snapshot alone. bShow false: draw nothing. Title is the red heading, Action the big line
	 *  ("DESCEND 8 M"), Sub the small one ("OR COVER IN 240 M"). LockFraction 0..1 fills the ring; LockText is the seconds left until the lock
	 *  completes ("1.8"). RadarText is "RADAR 640 M" with RadarBearingDegrees relative to the heading (0 ahead, +90 right), when the mission has a radar. */
	struct FRadarWarningView
	{
		bool bShow = false;
		bool bSeen = false;
		bool bFading = false;
		bool bLocked = false;
		std::string Title;
		std::string Action;
		std::string Sub;
		float LockFraction = 0.0f;
		std::string LockText;
		bool bHasRadar = false;
		double RadarBearingDegrees = 0.0;
		std::string RadarText;
	};
	FRadarWarningView BuildRadarWarningView(const FGTFlowSnapshot& Snapshot);
	/** Where the Fly panels sit, in design pixels (1920 x 1080): the gates panel top right, the compact radar warning under it (or at the top
	 *  right when the mission has no gates). Both hug the right edge so the middle of the picture, where the aircraft is, stays clear. */
	struct FPanelRect
	{
		float X = 0.0f, Y = 0.0f, W = 0.0f, H = 0.0f;
		bool Overlaps(const FPanelRect& O) const { return X < O.X + O.W && O.X < X + W && Y < O.Y + O.H && O.Y < Y + H; }
	};
	// ---- the in-flight layout (2026-12-02, Jake: one strip at the top centre, one circular minimap, nothing else in the corners) ----------------------------
	/** The top-centre strip, left to right: the clock, the score (the tallest, the biggest number) and the gate count. 8 px apart, 820 px wide, centred on the
	 *  screen. It stays clear of the right-edge radar warning and of the aircraft; the point deltas, the stand-by plate and the terrain warning hang under it. */
	FPanelRect ClockPanelRect();
	FPanelRect ScorePanelRect();
	FPanelRect GatesPanelRect();
	/** The radar warning, top right. The gate count moved into the strip, so it no longer sits under a gates panel (bHasGates is kept for the callers). */
	FPanelRect RadarWarningRect(bool bHasGates);
	/** The circular minimap block, bottom right: the imagery credit on top, the circle, the relay pill on its lower rim, the altitude and speed line under it. */
	inline constexpr float kMiniMapDiameter = 300.0f;
	FPanelRect MiniMapPodRect();
	/** The compact radar-margin indicator, right-aligned with and directly above the minimap (radar rules only; they are off in the shipped config). */
	FPanelRect MarginIndicatorRect();
	/** The start-of-mission controls card, bottom left: the keyboard cap list (440 wide) or the gamepad silhouette (700 wide). */
	FPanelRect ControlsCardRect(bool bGamepad);
	/** The fixed Fly panels (clock, score, gates, stand-by plate, boost bar, margin gauge, minimap, the larger controls card), for the layout test. */
	std::vector<FPanelRect> FlyFixedPanels();

	/** Point deltas (Jake, 2026-12-02): "+1,125" or "COMBO LOST" floats under the score and is gone one second after it began. */
	inline constexpr double kScoreDeltaSeconds = 1.0;
	/** Opacity 0..1: in over 0.12 s, out over the last 0.4 s, 0 from kScoreDeltaSeconds on. */
	float ScoreDeltaAlpha(double AgeSeconds);
	/** Vertical offset in design pixels: 14 px above its slot at birth, settled by 0.12 s, then a 16 px drift down as it fades. */
	float ScoreDeltaDrift(double AgeSeconds);
	/** True for the red ones (a missed gate, a lost combo). */
	bool ScoreDeltaIsLoss(const FGTScorePop& Pop);

	/** The gamepad controls card (2026-12-02): Jake's Xbox controller outline with a leader line from each control in use to one word. The drawing is generated data
	 *  (Tools/gamepad_outline/svg_to_cpp.py from his SVG): the points are in a 360 x GamepadBoxHeight() box that the card places at its own origin. */
	struct FGamepadPoint
	{
		float X = 0.0f, Y = 0.0f;
	};
	/** The body outline (a closed polygon). */
	std::vector<FGamepadPoint> GamepadOutline();
	/** The closed outlines: Role "BODY", "SHOULDER_L", "SHOULDER_R" (the bumper and trigger bump on top), "DPAD_CROSS", "SHARE". */
	struct FGamepadShape
	{
		std::string Role;
		std::vector<FGamepadPoint> Points;
	};
	std::vector<FGamepadShape> GamepadShapes();
	/** The circles: Role "LS", "LS_OUTER", "RS", "RS_OUTER" (the two rings of a stick), "Y", "A", "B", "X", "DPAD", "VIEW", "MENU", "XBOX". */
	struct FGamepadCircle
	{
		std::string Role;
		float X = 0.0f, Y = 0.0f, R = 0.0f;
	};
	std::vector<FGamepadCircle> GamepadCircles();
	float GamepadBoxHeight();
	struct FGamepadCallout
	{
		std::string Control;      // "LT", "LB", "LS", "RT", "RB", "Y", "RS"
		bool bLeft = false;       // the label is left of the controller
		float LabelY = 0.0f;      // where the leader line ends, in card coordinates (the label sits on it)
		FGamepadPoint Anchor;     // the control, in controller coordinates
		std::string Label;        // one capitalised word
	};
	std::vector<FGamepadCallout> GamepadCallouts(EGTAircraftId Aircraft);

	/** Clips segment A-B to a circle. True when part of it is inside; T0 and T1 (0..1 along the segment) are where the inside part begins and ends. */
	bool ClipSegmentToCircle(float Ax, float Ay, float Bx, float By, float Cx, float Cy, float Radius, float& T0, float& T1);
	/** One pip per gate (passed, current, upcoming, missed); empty without gates. */
	std::vector<GTCue::EPip> GatePipStates(const FGTLiveFlight& Live);
	/** "NEXT 240 M" while a gate is open, empty otherwise. */
	std::string NextGateText(const FGTLiveFlight& Live);
	/** Streak tier 0..3 from the live streak (steps at 2, 3 and 5). */
	int GateStreakTier(const FGTLiveFlight& Live);

	// ---- easing and smoothing ------------------------------------------------------------------------------------------------
	float Clamp01(float V);
	float EaseOutCubic(float T);
	float EaseInOutCubic(float T);
	float SmoothStep(float T);
	/** Frame-rate independent move of Current toward Target with the given half life in seconds (0 snaps). */
	float Approach(float Current, float Target, float HalfLifeSeconds, float DeltaSeconds);
	/** Entrance progress 0..1 (eased) of staggered group Group, EnterSeconds after the state began. */
	float EnterProgress(float EnterSeconds, int Group);
	/** A smooth 0..1..0 pulse with the given period. */
	float Pulse(float Seconds, float PeriodSeconds);
}
