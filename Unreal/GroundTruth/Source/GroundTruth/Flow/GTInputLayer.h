#pragma once

// The booth's input layer (WS5, gt-flow): ONE action layer between the devices (gamepad, keyboard, mouse or touch through the UI's pointer
// targets) and the game. Plain C++, header-only, tested without the editor. The Unreal side only fills FGTRawInput from the player
// controller and feeds pointer actions from the UI; the autopilot, the tests and the click-through smoke test use the same layer.
//
// Parts:
//   FGTFlowInputMapper    raw devices -> the loop's button edges (FGTFlowInput): confirm, move, lens, floor, replay, back.
//   FGTFlightInputMapper  raw devices -> the pilot's stick axes (FGTPilotInput), with a short ramp on keyboard keys.
//   GTMergeFlowInput      pointer input (Flow/GTUIInputAdapter.h: a click or touch on a UI target) merged with the devices' edges.
//   FGTQuitGuard          when the game may exit: Esc in development, never in kiosk; a staff chord held 2 s in both.
//
// Gamepad names are the Xbox ones (A confirm, B back, X lens, Y radar floor, LB and RB replay, Back and Start staff-only, LS and the D-pad
// move, RT and LT the triggers). Start and Back do nothing in the game except the staff chord, so a staff member holding them never also
// starts, launches or skips anything.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "Arcade/GTArcadeStickTuning.h"
#include "Flight/GTMath.h"
#include "Flight/GTPilot.h"
#include "Flow/GTFlowController.h"

enum class EGTControl : uint8_t
{
	PadA, PadB, PadX, PadY, PadLB, PadRB, PadStart, PadBack, PadDUp, PadDDown, PadDLeft, PadDRight,
	KeyEnter, KeySpace, KeyEsc, KeyBackspace, KeyX, KeyT, KeyV, KeyW, KeyA, KeyS, KeyD, KeyUp, KeyDown, KeyLeft, KeyRight, KeyQ, KeyE, KeyP, KeyR, KeyComma, KeyPeriod, KeyShift, KeyCtrl,
	KeyI, KeyJ, KeyK, KeyL, KeyU, KeyO, KeyN, KeyM,   // the TARGET ACQUISITION keys (A B X Y LB RB LT RT in that order); nothing else uses them
	KeyTab,       // opens the settings menu (with the pad's Start, development builds only)
	// ARCADE (Arcade/GTArcadeProfile.h, GTArcadeKeyMap.h): the cabinet's own controls. One block per side in the same order (stick up down left right, buttons 1..8, Start, coin),
	// then the two shared admin buttons. The booth's devices never set them, and they mean something only while FGTRawInput::bArcadeProfile is set (Arcade/GTArcadeInputFold.h).
	ArcP1Up, ArcP1Down, ArcP1Left, ArcP1Right, ArcP1B1, ArcP1B2, ArcP1B3, ArcP1B4, ArcP1B5, ArcP1B6, ArcP1B7, ArcP1B8, ArcP1Start, ArcP1Coin,
	ArcP2Up, ArcP2Down, ArcP2Left, ArcP2Right, ArcP2B1, ArcP2B2, ArcP2B3, ArcP2B4, ArcP2B5, ArcP2B6, ArcP2B7, ArcP2B8, ArcP2Start, ArcP2Coin,
	ArcAdminA, ArcAdminB,
	Count
};

/** The state of every control this frame (digital: down or not; analog: -1..1 sticks, 0..1 triggers). */
struct FGTRawInput
{
	std::array<bool, static_cast<size_t>(EGTControl::Count)> Down{};
	float LeftX = 0.0f, LeftY = 0.0f, RightX = 0.0f, RightY = 0.0f, LeftTrigger = 0.0f, RightTrigger = 0.0f;
	/** ARCADE: some keyboard key or pad button that is not one of the controls above is down (the cabinet's buttons are keys such as LAlt, Z, C, 1 and 2 that no control names).
	 *  Filled by the Unreal side (GTFillRawInput) with the same exclusions as GTIsStartButton: never a direction, Esc, Tab, or the staff Back button. */
	bool bAnyStartKeyDown = false;
	/** ARCADE: the devices were read through the cabinet's input profile (Arcade/GTArcadeProfile.h). The Arc controls are live and each mapper below first translates its side of the
	 *  cabinet into the booth's controls (Arcade/GTArcadeInputFold.h); Esc is not a way out and the staff chord is the two admin buttons. False = the booth, exactly as before. */
	bool bArcadeProfile = false;

	bool IsDown(EGTControl C) const { return Down[static_cast<size_t>(C)]; }
	void Set(EGTControl C, bool bDown) { Down[static_cast<size_t>(C)] = bDown; }
};

// ---------------------------------------------------------------------------------------------------------------------
// ARCADE seam: declared here, defined in Arcade/GTArcadeInputFold.h (included at the end of this file). With FGTRawInput::bArcadeProfile false, the booth, none of it changes anything.
// ---------------------------------------------------------------------------------------------------------------------

/** The flight mapper's ramped key path: its rates in stick units per second (attack toward a larger deflection, release toward a smaller one) and whether two directions held together
 *  stay inside the unit circle. The defaults are the booth's keyboard. */
struct FGTDigitalStick
{
	double BankAttack = 7.0, BankRelease = 8.0;     // left and right (the multirotor's strafe)
	double PitchAttack = 7.0, PitchRelease = 8.0;   // climb and dive (the multirotor's forward and back)
	bool bUnitCircle = false;
};

namespace GTArcade
{
	/** The cabinet's controls of one side (Player 0 = P1, 1 = P2, -1 = both) translated into the booth's controls; Device itself when the cabinet profile is off. */
	inline const FGTRawInput& FoldForFlow(const FGTRawInput& Device, int Player, bool bDevDevices, FGTRawInput& Scratch);
	inline const FGTRawInput& FoldForFlight(const FGTRawInput& Device, int Player, bool bFixedWing, bool bDevDevices, FGTRawInput& Scratch);
	inline FGTDigitalStick DigitalStick();                               // the cabinet stick's fixed rates (FGTArcadeProfile)
	inline bool StaffChordDown(const FGTRawInput& Raw);                  // both admin buttons (or the pad's Back and Start)
	inline bool CabinetDown(const FGTRawInput& Device, int Player);      // some control of that side is down
}

// ---------------------------------------------------------------------------------------------------------------------
// Pointer (mouse and touch): the UI reports targets (UI/GTUIInput.h); Flow/GTUIInputAdapter.h turns each into an FGTFlowInput, merged here.
// ---------------------------------------------------------------------------------------------------------------------

/** Merges B into A (digital edges OR together, selections and seeks take B's when set). */
inline void GTMergeFlowInput(FGTFlowInput& A, const FGTFlowInput& B)
{
	A.bConfirm = A.bConfirm || B.bConfirm;
	A.bAnyButton = A.bAnyButton || B.bAnyButton;
	A.bStartPress = A.bStartPress || B.bStartPress;
	if (B.MoveX != 0) { A.MoveX = B.MoveX; }
	if (B.MoveY != 0) { A.MoveY = B.MoveY; }
	A.bToggleFloor = A.bToggleFloor || B.bToggleFloor;
	A.bToggleCamera = A.bToggleCamera || B.bToggleCamera;
	A.bCycleLens = A.bCycleLens || B.bCycleLens;
	A.bReplayPlayPause = A.bReplayPlayPause || B.bReplayPlayPause;
	A.bReplayRate = A.bReplayRate || B.bReplayRate;
	if (B.ReplayScrub != 0) { A.ReplayScrub = B.ReplayScrub; }
	A.bBack = A.bBack || B.bBack;
	A.AcqPressMask |= B.AcqPressMask;
	if (B.SelectIndex >= 0) { A.SelectIndex = B.SelectIndex; }
	if (B.ChoosePin >= 0) { A.ChoosePin = B.ChoosePin; }
	if (B.ModeSelect >= 0) { A.ModeSelect = B.ModeSelect; }
	if (B.InitialsCursor >= 0) { A.InitialsCursor = B.InitialsCursor; }
	if (B.ReplaySetRate > 0) { A.ReplaySetRate = B.ReplaySetRate; }
	if (B.ReplaySeek >= 0.0) { A.ReplaySeek = B.ReplaySeek; }
}

// ---------------------------------------------------------------------------------------------------------------------
// Devices -> the loop's button edges
// ---------------------------------------------------------------------------------------------------------------------

/** ARCADE (Press Start): is a START-ELIGIBLE button down? Any button or key that is not a direction (the cabinet's stick is the arrow keys, the pad's is the D-pad and sticks), not Esc or Tab
 *  (quit and settings in development builds) and not the staff Back button; the pad's Start counts only without Back (with Back it is the staff chord). Sticks and triggers are analog and never
 *  count. A key no control names (bAnyStartKeyDown) counts too. The final exclusion list follows the verified cabinet key map (ARCADE.md task 2). */
inline bool GTIsStartButtonDown(const FGTRawInput& Raw)
{
	using C = EGTControl;
	if (Raw.bAnyStartKeyDown) { return true; }
	for (size_t I = 0; I < static_cast<size_t>(C::Count); ++I)
	{
		const C Control = static_cast<C>(I);
		if (!Raw.IsDown(Control)) { continue; }
		switch (Control)
		{
		case C::PadDUp: case C::PadDDown: case C::PadDLeft: case C::PadDRight: case C::PadBack:
		case C::KeyUp: case C::KeyDown: case C::KeyLeft: case C::KeyRight: case C::KeyEsc: case C::KeyTab:
			break;
		case C::PadStart:
			if (!Raw.IsDown(C::PadBack)) { return true; }
			break;
		default:
			return true;
		}
	}
	return false;
}

class FGTFlowInputMapper
{
public:
	/** ARCADE: the side of the cabinet this mapper reads while FGTRawInput::bArcadeProfile is set: -1 both, 0 = P1 (left), 1 = P2 (right); and whether the development devices (the
	 *  gamepad, scripted booth keys) count for it as well. Nothing reads them in the booth. */
	int ArcadePlayer = -1;
	bool bArcadeDevDevices = true;
	bool bAcqDirections = false; // enable Arcade scan directions even without the cabinet profile

	/** One frame: the edges (pressed this frame) and the held scrub. Pointer actions are merged by the caller with GTMergeFlowInput. */
	FGTFlowInput Update(const FGTRawInput& Device)
	{
		using C = EGTControl;
		FGTRawInput Folded;
		const FGTRawInput& Now = GTArcade::FoldForFlow(Device, ArcadePlayer, bArcadeDevDevices, Folded);   // the booth: Now is Device itself
		FGTFlowInput In;
		auto Edge = [&](C Control) { return Now.IsDown(Control) && !Prev.IsDown(Control); };
		In.bConfirm = Edge(C::PadA) || Edge(C::KeyEnter) || Edge(C::KeySpace);
		// Settings: Tab, or Start pressed alone (Start with Back is the staff chord and never opens anything). The director ignores it in kiosk mode.
		In.bOpenSettings = Edge(C::KeyTab) || (Edge(C::PadStart) && !Now.IsDown(C::PadBack));
		const bool bLeft = Edge(C::PadDLeft) || Edge(C::KeyLeft) || Edge(C::KeyA);
		const bool bRight = Edge(C::PadDRight) || Edge(C::KeyRight) || Edge(C::KeyD);
		const bool bUp = Edge(C::PadDUp) || Edge(C::KeyUp) || Edge(C::KeyW);
		const bool bDown = Edge(C::PadDDown) || Edge(C::KeyDown) || Edge(C::KeyS);
		// The left stick gives one step when it crosses StickThreshold and re-arms only after it falls back under StickRelease (hysteresis: a stick
		// resting near the threshold does not chatter). Stick steps are ONLY directions: they move the Choose selection and the Debrief initials,
		// where the prompts show the stick. They never confirm, skip or wake anything (Jake, 2026-11-10: "only the keys that you see on screen").
		auto Latch = [](bool& bLatched, double V) { const bool bWas = bLatched; bLatched = bLatched ? V > StickRelease : V > StickThreshold; return bLatched && !bWas; };
		const bool bStickEdgeLeft = Latch(PrevStickLeft, -Now.LeftX), bStickEdgeRight = Latch(PrevStickRight, Now.LeftX);
		const bool bStickEdgeUp = Latch(PrevStickUp, Now.LeftY), bStickEdgeDown = Latch(PrevStickDown, -Now.LeftY);
		In.MoveX = ((bRight || bStickEdgeRight) ? 1 : 0) - ((bLeft || bStickEdgeLeft) ? 1 : 0);
		In.MoveY = ((bUp || bStickEdgeUp) ? 1 : 0) - ((bDown || bStickEdgeDown) ? 1 : 0);
		// ARCADE initials (Arcade/GTArcadeScores.h): the up or down that is HELD now, on the same controls as the step above. Only the Debrief reads it, to keep a letter turning.
		In.InitialsHoldY = ((Now.IsDown(C::PadDUp) || Now.IsDown(C::KeyUp) || Now.IsDown(C::KeyW) || PrevStickUp) ? 1 : 0) - ((Now.IsDown(C::PadDDown) || Now.IsDown(C::KeyDown) || Now.IsDown(C::KeyS) || PrevStickDown) ? 1 : 0);
		In.bToggleFloor = Edge(C::PadY) || Edge(C::KeyT);
		// [Gemini GEM-35] Y on gamepad or V on keyboard toggles 1st/3rd person camera during flight.
		In.bToggleCamera = Edge(C::PadY) || Edge(C::KeyV);
		In.bCycleLens = Edge(C::PadX) || Edge(C::KeyX);
		In.bReplayPlayPause = Edge(C::PadLB) || Edge(C::KeyP);
		In.bReplayRate = Edge(C::PadRB) || Edge(C::KeyR);
		const bool bScrubBack = Now.LeftTrigger > 0.5f || Now.IsDown(C::KeyComma);
		const bool bScrubForward = Now.RightTrigger > 0.5f || Now.IsDown(C::KeyPeriod);
		In.ReplayScrub = (bScrubForward ? 1 : 0) - (bScrubBack ? 1 : 0);
		// [Gemini GEM-R2] Backspace backs out cleanly on keyboard without triggering dev-mode Esc quit.
		In.bBack = Edge(C::PadB) || Edge(C::KeyEsc) || Edge(C::KeyBackspace);
		// bAnyButton: a BUTTON or KEY was pressed this frame (activity only: the kiosk cursor and the logs may use it). Since 2026-11-10 it advances
		// nothing: the Wall and the Recap move on only with the confirm button they show (A, Enter or Space, or a click). Stick movement is never
		// part of it, nor the staff-only buttons (Start, Back), Esc (quit in development) or the modifier keys (the staff chord, the flight keys).
		bool bAny = In.bConfirm || In.bToggleFloor || In.bToggleCamera || In.bCycleLens || In.bReplayPlayPause || In.bReplayRate;
		for (size_t I = 0; I < static_cast<size_t>(C::Count) && !bAny; ++I)
		{
			const C Control = static_cast<C>(I);
			if (Control == C::PadStart || Control == C::PadBack || Control == C::KeyEsc || Control == C::KeyShift || Control == C::KeyCtrl) { continue; }
			bAny = Edge(Control);
		}
		In.bAnyButton = bAny;
		In.bStartPress = !Device.bArcadeProfile && GTIsStartButtonDown(Now) && !GTIsStartButtonDown(Prev);   // an edge: holding a button does not start the next run
		// TARGET ACQUISITION presses (the flow reads them only in Acquire). Bit order is EGTAcqInput. Pad buttons and the keyboard keys
		// I J K L U O N M both map, whichever the visitor holds. The triggers go through FGTAcqTriggerEdge (hysteresis, one press per pull; a trigger held
		// from the flight must be released first). AcqDevice follows the last device touched, for the glyphs.
		static constexpr C PadAcq[6] = {C::PadA, C::PadB, C::PadX, C::PadY, C::PadLB, C::PadRB};
		static constexpr C KeyAcq[8] = {C::KeyI, C::KeyJ, C::KeyK, C::KeyL, C::KeyU, C::KeyO, C::KeyN, C::KeyM};
		uint32_t Mask = 0;
		for (uint32_t Bit = 0; Bit < 6; ++Bit) { if (Edge(PadAcq[Bit])) { Mask |= 1u << Bit; } }
		for (uint32_t Bit = 0; Bit < 8; ++Bit) { if (Edge(KeyAcq[Bit])) { Mask |= 1u << Bit; } }
		if (LeftTriggerEdge.Update(Now.LeftTrigger)) { Mask |= 1u << 6; LastDevice = EGTAcqDevice::Pad; }
		if (RightTriggerEdge.Update(Now.RightTrigger)) { Mask |= 1u << 7; LastDevice = EGTAcqDevice::Pad; }
		const uint32_t Direction = UpdateAcqDirection(Now);
		if (bAcqDirections || Device.bArcadeProfile) { Mask |= Direction; }
		// The last pad control or key pressed is the device in use. A stick or trigger moved past a small deadzone is the pad too (a visitor flies with the
		// sticks and presses no pad button, so a key pressed earlier would otherwise leave the keyboard glyphs up). Esc and the modifier keys say nothing.
		for (size_t I = 0; I < static_cast<size_t>(C::Count); ++I)
		{
			const C Control = static_cast<C>(I);
			if (Control == C::KeyEsc || Control == C::KeyShift || Control == C::KeyCtrl) { continue; }
			if (Edge(Control)) { LastDevice = Control <= C::PadDRight ? EGTAcqDevice::Pad : EGTAcqDevice::Keyboard; }
		}
		constexpr float kPadAxisDeadzone = 0.3f;
		if (std::fabs(Now.LeftX) > kPadAxisDeadzone || std::fabs(Now.LeftY) > kPadAxisDeadzone || std::fabs(Now.RightX) > kPadAxisDeadzone || std::fabs(Now.RightY) > kPadAxisDeadzone
			|| Now.LeftTrigger > kPadAxisDeadzone || Now.RightTrigger > kPadAxisDeadzone) { LastDevice = EGTAcqDevice::Pad; }
		// ARCADE: a side's 8 buttons stand for the pad's 8 inputs, so the cabinet is the pad here until it has glyphs of its own (Start alone would otherwise read as a keyboard).
		if (Device.bArcadeProfile && GTArcade::CabinetDown(Device, ArcadePlayer)) { LastDevice = EGTAcqDevice::Pad; }
		In.AcqPressMask = Mask;
		In.AcqDevice = LastDevice;
		Prev = Now;
		return In;
	}

private:
	static constexpr double StickThreshold = 0.6;
	static constexpr double StickRelease = 0.35;

	uint32_t UpdateAcqDirection(const FGTRawInput& Now)
	{
		using C = EGTControl;
		static constexpr C DPad[] = {C::PadDUp, C::PadDDown, C::PadDLeft, C::PadDRight};
		static constexpr C Arrows[] = {C::KeyUp, C::KeyDown, C::KeyLeft, C::KeyRight};
		const auto Bit = [](EGTAcqInput Input) { return 1u << static_cast<int>(Input); };
		uint32_t Down = 0;
		for (int I = 0; I < 4; ++I)
		{
			if (Now.IsDown(DPad[I]) || Now.IsDown(Arrows[I])) { Down |= 1u << (GTAcqButtonPool + I); }
		}
		const float X = std::fabs(Now.LeftX), Y = std::fabs(Now.LeftY);
		// An ambiguous push is consumed too: rolling off a diagonal does not create a delayed press.
		if (bAcqDirectionLatched)
		{
			bAcqDirectionLatched = Down != 0 || X > StickRelease || Y > StickRelease;
			return 0;
		}
		if (X > StickThreshold || Y > StickThreshold)
		{
			bAcqDirectionLatched = true;
			if (std::fabs(X - Y) < 0.2f) { return 0; }
			Down |= Bit(X > Y ? (Now.LeftX > 0 ? EGTAcqInput::Right : EGTAcqInput::Left)
			                 : (Now.LeftY > 0 ? EGTAcqInput::Up : EGTAcqInput::Down));
		}
		bAcqDirectionLatched = Down != 0;
		return (Down & (Down - 1u)) == 0 ? Down : 0;
	}

	FGTRawInput Prev;
	FGTAcqTriggerEdge LeftTriggerEdge, RightTriggerEdge;
	EGTAcqDevice LastDevice = EGTAcqDevice::Pad;
	bool bAcqDirectionLatched = false;
	bool PrevStickLeft = false, PrevStickRight = false, PrevStickUp = false, PrevStickDown = false;
};

// ---------------------------------------------------------------------------------------------------------------------
// Devices -> the pilot's sticks
// ---------------------------------------------------------------------------------------------------------------------

class FGTFlightInputMapper
{
public:
	// [Gemini GEM-FLIGHT] Optional gamepad pitch inversion for fixed-wing flight (false: stick up = climb; true: pull back = climb; keyboard W/S & arrows are never inverted).
	bool bInvertPitch = false;
	/** Player settings (Flow/GTPlayerSettings.h); the engine-free defaults below keep every older test unchanged. The pawn copies the live settings in each frame. */
	bool bInvertKeyPitch = false;   // fixed wing: W / Up dive and S / Down climb
	bool bInvertLookY = false;      // right stick Y (the look / glance camera)
	/** ARCADE (Arcade/GTArcadeStickTuning.h): the digital stick's ease-in on pitch and roll, the faster auto-level and the roll-to-rudder coupling. Applies only while FGTRawInput::bArcadeProfile is
	 *  set; false (the default) leaves the booth and every older test untouched. The pawn sets it from GTArcadeCabinetProfileOn(). */
	bool bArcadeTuning = false;
	/** 2026-12-02 (Jake: "go left/right and pull back on the thumbstick for deeper turns"): a pad's stick is gated in a circle, so a full diagonal reads about 0.71 on each axis and
	 *  full bank plus full pull was impossible. The fixed wing's flying stick is mapped from that circle to the square: a full diagonal gives 1.0 on both axes, a pure left, right,
	 *  up or down is unchanged, and partial deflections keep their direction (each axis grows by the same factor, at most to 1). Fixed wing only; multirotors and the look stick
	 *  keep the circle. */
	bool bSquareFlightStick = true;
	double DeadZone = StickDeadZone;
	double Expo = 1.5;
	/** ARCADE: the side of the cabinet this mapper flies while FGTRawInput::bArcadeProfile is set (-1 both, 0 = P1, 1 = P2), and whether the development devices count as well. */
	int ArcadePlayer = -1;
	bool bArcadeDevDevices = true;

	/**
	 * Gamepad and keyboard to the pilot's axes (each -1..1).
	 * [Gemini GEM-FLIGHT] Gold-standard Xbox / Ace Combat 7 layout:
	 * Fixed wing (PETREL, HALCYON):
	 *   LS (left stick), A/D or Left/Right & W/S or Up/Down   steer (bank) & pitch (climb/dive; bInvertPitch inverts LS-Y only)
	 *   RS (right stick), J/L & I/K                           free-look / orbit camera (springs back on release)
	 *   RT / LT, Shift/E & Ctrl/Q                             boost / airbrake (absolute throttle)
	 *   LB / RB                                               bounded aerodynamic rudder yaw (smoothly ramped)
	 * Multirotor (LANTERN, MOTH — twin-stick drone/FPS standard):
	 *   LS, WASD or arrows                                    move & strafe
	 *   RS-X, Q/E                                             smooth analog yaw / turn
	 *   RS-Y, I/K                                             camera pitch glance (tilt up/down)
	 *   LB / RB, J/L                                          camera horizontal glance (ramped)
	 *   RT / LT, Space/Shift & Ctrl                           climb up / descend down
	 *   X                                                    hold to boost horizontal movement
	 * Both sticks pass through a 2D scaled radial deadzone (StickDeadZone = 0.12, expo 1.5, tiny cardinal snap inside R < 0.22).
	 */
	FGTPilotInput Update(const FGTRawInput& Device, bool bFixedWing, double DeltaSeconds)
	{
		using C = EGTControl;
		// ARCADE: the cabinet's digital 8-way stick arrives as the arrow keys and flies through the ramped key path below with the profile's fixed rates, inside the unit circle.
		FGTRawInput Folded;
		const FGTRawInput& Raw = GTArcade::FoldForFlight(Device, ArcadePlayer, bFixedWing, bArcadeDevDevices, Folded);   // the booth: Raw is Device itself
		FGTDigitalStick Stick = Device.bArcadeProfile ? GTArcade::DigitalStick() : FGTDigitalStick();                 // the booth: 7 and 8 on both axes, no unit circle
		const bool bTune = bArcadeTuning && Device.bArcadeProfile;   // ARCADE: ease-in, auto-level, coordinated yaw (Arcade/GTArcadeStickTuning.h)
		if (bTune) { Stick.BankRelease = std::max(Stick.BankRelease, GTArcade::StickTuning::kRollReleasePerSecond); }
		auto Key = [&](C Positive, C PositiveAlt, C Negative, C NegativeAlt) { return (Raw.IsDown(Positive) || Raw.IsDown(PositiveAlt) ? 1.0 : 0.0) - (Raw.IsDown(Negative) || Raw.IsDown(NegativeAlt) ? 1.0 : 0.0); };
		double LX = 0.0, LY = 0.0, RX = 0.0, RY = 0.0;
		ShapeStick(Raw.LeftX, Raw.LeftY, LX, LY, DeadZone, Expo);
		ShapeStick(Raw.RightX, Raw.RightY, RX, RY, DeadZone, Expo);
		if (bInvertLookY) { RY = -RY; }
		const double RT = Trigger(Raw.RightTrigger), LT = Trigger(Raw.LeftTrigger);
		const double Right = Key(C::KeyD, C::KeyRight, C::KeyA, C::KeyLeft);
		const double LookKeyY = Key(C::KeyI, C::KeyI, C::KeyK, C::KeyK);
		FGTPilotInput In;
		if (bFixedWing)
		{
			const double Climb = Key(C::KeyW, C::KeyUp, C::KeyS, C::KeyDown);
			const double Speed = (Raw.IsDown(C::KeyShift) || Raw.IsDown(C::KeyE) ? 1.0 : 0.0) - (Raw.IsDown(C::KeyCtrl) || Raw.IsDown(C::KeyQ) ? 1.0 : 0.0);
			const double Rudder = (Raw.IsDown(C::PadRB) ? 1.0 : 0.0) - (Raw.IsDown(C::PadLB) ? 1.0 : 0.0);
			const double LookKeyX = Key(C::KeyL, C::KeyL, C::KeyJ, C::KeyJ);
			const double Diagonal = DiagonalScale(Stick, Right, Climb);
			const double AuthRight = bTune ? EaseRight.Update(GTArcade::StickTuning::SignOf(Right), DeltaSeconds) : 1.0;
			const double AuthClimb = bTune ? EaseClimb.Update(GTArcade::StickTuning::SignOf(Climb), DeltaSeconds) : 1.0;
			KeyRight = Ramp(KeyRight, Right * Diagonal * AuthRight, DeltaSeconds, Stick.BankAttack, Stick.BankRelease);
			KeyClimb = Ramp(KeyClimb, Climb * Diagonal * AuthClimb, DeltaSeconds, Stick.PitchAttack, Stick.PitchRelease);
			if (Stick.bUnitCircle) { LimitToUnitCircle(KeyRight, KeyClimb); }
			KeyForward = Ramp(KeyForward, Speed, DeltaSeconds);
			KeyYaw = Ramp(KeyYaw, Rudder, DeltaSeconds);
			if (bSquareFlightStick) { SquareStick(LX, LY); }
			KeyLookX = 0.0;
			In.Right = Clamp(LX + KeyRight);
			const bool bBackClimbs = Device.bArcadeProfile ? GTArcade::PullBackClimbs(ArcadePlayer) : bInvertKeyPitch;
			In.Climb = Clamp((bInvertPitch ? -LY : LY) + (bBackClimbs ? -KeyClimb : KeyClimb));
			In.Yaw = Clamp(KeyYaw);
			if (bTune) { In.Yaw = Clamp(KeyYaw + GTArcade::StickTuning::kYawPerRoll * In.Right); }   // coordinated yaw: the bank feeds the rudder (bounded by the aircraft's own rudder rate)
			In.Forward = Clamp(RT - LT + KeyForward);
			In.LookX = Clamp(RX + LookKeyX);
			In.LookY = Clamp(RY + LookKeyY);
			In.bAbsoluteThrottle = true;
		}
		else
		{
			const double Move = Key(C::KeyW, C::KeyUp, C::KeyS, C::KeyDown);
			const double Turn = Key(C::KeyE, C::KeyE, C::KeyQ, C::KeyQ);
			const double Lift = (Raw.IsDown(C::KeySpace) || Raw.IsDown(C::KeyShift) ? 1.0 : 0.0) - (Raw.IsDown(C::KeyCtrl) ? 1.0 : 0.0);
			const double GlanceX = Clamp((Raw.IsDown(C::PadRB) ? 1.0 : 0.0) - (Raw.IsDown(C::PadLB) ? 1.0 : 0.0) + Key(C::KeyL, C::KeyL, C::KeyJ, C::KeyJ));
			const double Diagonal = DiagonalScale(Stick, Right, Move);
			const double AuthRight = bTune ? EaseRight.Update(GTArcade::StickTuning::SignOf(Right), DeltaSeconds) : 1.0;
			const double AuthMove = bTune ? EaseClimb.Update(GTArcade::StickTuning::SignOf(Move), DeltaSeconds) : 1.0;
			KeyRight = Ramp(KeyRight, Right * Diagonal * AuthRight, DeltaSeconds, Stick.BankAttack, Stick.BankRelease);
			KeyForward = Ramp(KeyForward, Move * Diagonal * AuthMove, DeltaSeconds, Stick.PitchAttack, Stick.PitchRelease);
			if (Stick.bUnitCircle) { LimitToUnitCircle(KeyRight, KeyForward); }
			KeyYaw = Ramp(KeyYaw, Turn, DeltaSeconds);
			KeyClimb = Ramp(KeyClimb, Lift, DeltaSeconds);
			KeyLookX = Ramp(KeyLookX, GlanceX, DeltaSeconds);
			In.Forward = Clamp(LY + KeyForward);
			In.Right = Clamp(LX + KeyRight);
			// [Gemini GEM-28] Gentle precision expo on multirotor analog yaw so small RS-X inputs steer smoothly in narrow NYC streets while full deflection keeps 80 deg/s authority.
			const double SmoothYaw = (RX < 0.0 ? -1.0 : 1.0) * std::pow(std::fabs(RX), 1.35);
			In.Yaw = Clamp(SmoothYaw + KeyYaw);
			In.Climb = Clamp(RT - LT + KeyClimb);
			In.bMultirotorBoost = Raw.IsDown(C::PadX) || Raw.IsDown(C::KeyX);
			In.LookX = Clamp(KeyLookX);
			// [Gemini GEM-28] Prevent accidental vertical camera tilt when yawing with RS-X on multirotor; require intentional up/down push on RS-Y.
			const double LookYStick = (std::fabs(RY) > std::fabs(RX) * 0.85 && std::fabs(RY) > 0.25) ? RY : 0.0;
			In.LookY = Clamp(LookYStick + LookKeyY);
		}
		return In;
	}

	void Reset() { KeyForward = KeyRight = KeyYaw = KeyClimb = KeyLookX = 0.0; EaseRight.Reset(); EaseClimb.Reset(); }

	/** Stick dead zone (2D radial) and trigger dead zone. */
	static constexpr double StickDeadZone = 0.12;
	static constexpr double TriggerDeadZone = 0.06;

	/** [Gemini GEM-FLIGHT] 2D scaled radial deadzone with expo 1.5 and tiny cardinal snap only near centre (R < 0.22) — eliminates cardinal cross-sticking. */
	static void ShapeStick(double RawX, double RawY, double& OutX, double& OutY, double DeadZoneIn = StickDeadZone, double ExpoIn = 1.5)
	{
		if (!GT::IsFinite(RawX) || !GT::IsFinite(RawY)) { OutX = 0.0; OutY = 0.0; return; }
		const double Dz = GT::Clamp(DeadZoneIn, 0.0, 0.5);   // this call's dead zone
		double X = RawX;
		double Y = RawY;
		const double R = std::hypot(X, Y);
		if (!(R > Dz)) { OutX = 0.0; OutY = 0.0; return; }
		if (R < 0.22)
		{
			if (std::fabs(X) < 0.02) { X = 0.0; }
			if (std::fabs(Y) < 0.02) { Y = 0.0; }
		}
		const double SnappedR = std::hypot(X, Y);
		if (!(SnappedR > Dz)) { OutX = 0.0; OutY = 0.0; return; }
		const double Norm = std::min((SnappedR - Dz) / (1.0 - Dz), 1.0);
		const double Mag = std::pow(Norm, ExpoIn);
		OutX = (X / SnappedR) * Mag;
		OutY = (Y / SnappedR) * Mag;
	}

	/** Circle to square on an already shaped stick: both axes grow by R / max(|x|, |y|), so a stick pushed to the rim at 45 degrees (0.71, 0.71) reads (1, 1). Cardinals are untouched. */
	static void SquareStick(double& X, double& Y)
	{
		const double M = std::max(std::fabs(X), std::fabs(Y));
		if (!(M > 1.e-9)) { return; }
		const double Scale = std::hypot(X, Y) / M;
		X = GT::Clamp(X * Scale, -1.0, 1.0);
		Y = GT::Clamp(Y * Scale, -1.0, 1.0);
	}

	/** 1D dead zone with the rest of the range rescaled, then expo 1.5 (kept for legacy test compatibility). */
	static double Shape(double V)
	{
		const double M = std::fabs(V);
		if (!(M > StickDeadZone)) { return 0.0; }   // also NaN
		return (V < 0.0 ? -1.0 : 1.0) * std::pow(std::min((M - StickDeadZone) / (1.0 - StickDeadZone), 1.0), 1.5);
	}
	/** 0..1 trigger after its dead zone, rescaled to the full range. */
	static double Trigger(double V)
	{
		if (!(V > TriggerDeadZone)) { return 0.0; }
		return std::min((V - TriggerDeadZone) / (1.0 - TriggerDeadZone), 1.0);
	}

private:
	static double Clamp(double V) { return GT::Clamp(V, -1.0, 1.0); }
	static double Ramp(double Current, double Target, double Dt, double Attack = 7.0, double Release = 8.0)
	{
		// [Gemini GEM-FLIGHT] Faster keyboard attack ramp (4.0 -> 7.0) for crisp WASD/arrow feel without stacking lag on core smoothing.
		// ARCADE: the cabinet's stick passes its own fixed rates (FGTDigitalStick); the defaults are the keyboard's 7 and 8.
		const double Rate = std::fabs(Target) > std::fabs(Current) ? Attack : Release;
		const double Step = Rate * (Dt > 0.0 ? Dt : 0.0);
		return Current + GT::Clamp(Target - Current, -Step, Step);
	}
	/** ARCADE: with two directions held and the unit circle on, each axis aims at 0.71, so the pair is one unit of deflection. 1 otherwise, and always 1 in the booth. */
	static double DiagonalScale(const FGTDigitalStick& Stick, double A, double B) { return (Stick.bUnitCircle && A != 0.0 && B != 0.0) ? 0.70710678118654752 : 1.0; }
	/** ARCADE: the ramped pair never leaves the unit circle, also while one axis is still on its way down and the other on its way up. */
	static void LimitToUnitCircle(double& A, double& B)
	{
		const double R = std::hypot(A, B);
		if (R > 1.0) { A /= R; B /= R; }
	}

	double KeyForward = 0.0, KeyRight = 0.0, KeyYaw = 0.0, KeyClimb = 0.0, KeyLookX = 0.0;
	GTArcade::StickTuning::FAxisEase EaseRight, EaseClimb;   // ARCADE: how long each digital axis has been held (ease-in)
};

// ---------------------------------------------------------------------------------------------------------------------
// Quit
// ---------------------------------------------------------------------------------------------------------------------

enum class EGTQuitReason : uint8_t
{
	None,
	/** Esc pressed in development mode. */
	DevEscape,
	/** The staff chord was held for the full time (gamepad Back and Start together, or the keyboard chord Ctrl, Shift and Q). */
	StaffChord
};

/**
 * Decides when the game may exit.
 *   Development (the default): Esc exits (the caller uses the engine's exit path), and the window's own close button works (the engine's).
 *   Kiosk (the booth): Esc and every pilot control do nothing; only the staff chord exits.
 * The staff chord is held for HoldSeconds (2 s) without a break: gamepad Back and Start together, or the keyboard chord Ctrl, Shift and Q.
 * It works in both modes. No flight or loop action uses Back, Start, Ctrl+Shift+Q as a combination, and neither Back nor Start alone does anything.
 */
class FGTQuitGuard
{
public:
	bool bKiosk = false;
	double HoldSeconds = 2.0;

	EGTQuitReason Update(double DeltaSeconds, const FGTRawInput& Raw)
	{
		const bool bEscEdge = Raw.IsDown(EGTControl::KeyEsc) && !bPrevEsc;
		bPrevEsc = Raw.IsDown(EGTControl::KeyEsc);
		// ARCADE (FGTRawInput::bArcadeProfile): the chord is the cabinet's two admin buttons, or the pad's Back and Start. Ctrl, Shift and Q are three player buttons there.
		const bool bChord = Raw.bArcadeProfile ? GTArcade::StaffChordDown(Raw) : ((Raw.IsDown(EGTControl::PadBack) && Raw.IsDown(EGTControl::PadStart)) ||
			(Raw.IsDown(EGTControl::KeyCtrl) && Raw.IsDown(EGTControl::KeyShift) && Raw.IsDown(EGTControl::KeyQ)));
		if (bChord) { Held += DeltaSeconds > 0.0 ? DeltaSeconds : 0.0; }
		else { Held = 0.0; bLatched = false; }
		if (!bLatched && Held >= HoldSeconds - 1.0e-9)
		{
			bLatched = true;
			return EGTQuitReason::StaffChord;
		}
		if (!bKiosk && bEscEdge && !Raw.bArcadeProfile) { return EGTQuitReason::DevEscape; }   // ARCADE: Esc never quits while the cabinet profile is on
		return EGTQuitReason::None;
	}

	/** Quit decision for a click on the development-mode "Esc to quit" hint: the same rule as Esc (never in kiosk mode). */
	bool AllowsUiQuit() const { return !bKiosk; }

	/** 0..1 progress of the staff chord (for a subtle indicator for staff only). */
	double GetChordProgress() const { return HoldSeconds > 0.0 ? std::min(1.0, Held / HoldSeconds) : 0.0; }

private:
	bool bPrevEsc = false;
	bool bLatched = false;
	double Held = 0.0;
};

// ARCADE: the definitions of the GTArcade functions declared near the top (the cabinet's controls translated into the booth's). Last, because they use every type in this file.
#include "Arcade/GTArcadeInputFold.h"
