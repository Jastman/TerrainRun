#pragma once

// TERRAIN RUN ARCADE: the seam between the cabinet's controls and the booth's input layer (ARCADE.md feature 2). Plain C++ and header-only, no Unreal types. Flow/GTInputLayer.h
// declares these functions before its mappers and includes this file at its end; including either header gives both. Tested in GroundTruthTests/Test_ArcadeInput.cpp.
//
// The idea: the cabinet never gets logic of its own. While FGTRawInput::bArcadeProfile is set, a mapper first TRANSLATES its side of the cabinet into the controls the booth's mapper
// already understands, and then runs unchanged:
//   menus and the finale scan   stick -> the D-pad; buttons 1..8 -> A B X Y LB RB LT RT (FGTArcadeProfile::MenuButtons); Start -> confirm; coin -> a start press
//   flight, fixed wing          stick -> the arrow keys (the ramped digital path), yoke pitch by default; Faster / Slower -> the speed keys; Left / Right -> the bounded rudder
//   flight, multirotor          stick -> forward, back and strafe; Faster / Slower -> climb and descend; MultirotorBoost -> X; Left / Right -> turn (or strafe)
// So every rule the booth's mappers already keep (edges not repeats, the guard times, one scan press per push, the ramp, no instant anything) holds for the cabinet too, per side.
// The admin buttons are never translated: alone they do nothing, together for 2 s they are the staff exit (FGTQuitGuard).
//
// Which SIDE a mapper reads is its ArcadePlayer: -1 both (one loop and one aircraft that either side works: the single-player default until the flow knows who pressed Start),
// 0 = P1 (left), 1 = P2 (right). The development gamepad and scripted booth keys stay live beside the cabinet when bDevDevices is set.

#include <cmath>

#include "Arcade/GTArcadeProfile.h"
#include "Flow/GTInputLayer.h"

namespace GTArcade
{
	/** A side's 14 controls sit in one block of EGTControl in this order (ArcP1Up .. ArcP1Coin); P2's block follows P1's, then the two admin buttons. */
	inline constexpr int kControlsPerSide = 14;
	enum ESideControl : int { SideUp = 0, SideDown = 1, SideLeft = 2, SideRight = 3, SideButton1 = 4, SideStart = 12, SideCoin = 13 };

	static_assert(static_cast<int>(EGTControl::ArcP1Coin) - static_cast<int>(EGTControl::ArcP1Up) == kControlsPerSide - 1, "a side is 14 controls");
	static_assert(static_cast<int>(EGTControl::ArcP2Up) - static_cast<int>(EGTControl::ArcP1Up) == kControlsPerSide, "P2's block follows P1's");
	static_assert(static_cast<int>(EGTControl::ArcP2Coin) - static_cast<int>(EGTControl::ArcP2Up) == kControlsPerSide - 1, "both sides have the same order");
	static_assert(static_cast<int>(EGTControl::ArcP1B1) - static_cast<int>(EGTControl::ArcP1Up) == SideButton1 && static_cast<int>(EGTControl::ArcP1B8) - static_cast<int>(EGTControl::ArcP1B1) == kButtonsPerSide - 1, "8 buttons after the stick");
	static_assert(static_cast<int>(EGTControl::ArcP1Start) - static_cast<int>(EGTControl::ArcP1Up) == SideStart, "Start follows the buttons");
	static_assert(static_cast<int>(EGTControl::ArcAdminA) == static_cast<int>(EGTControl::ArcP2Coin) + 1 && static_cast<int>(EGTControl::ArcAdminB) == static_cast<int>(EGTControl::ArcAdminA) + 1, "the admin buttons close the block");

	/** The control of one side: Player 0 = P1 (left), 1 = P2 (right); Offset is an ESideControl (SideButton1 + N for button N + 1). */
	inline EGTControl SideControl(int Player, int Offset)
	{
		return static_cast<EGTControl>(static_cast<int>(EGTControl::ArcP1Up) + (Player == 1 ? kControlsPerSide : 0) + Offset);
	}
	/** Button 1..8 of a side as an index 0..7. */
	inline EGTControl ButtonControl(int Player, int Button) { return SideControl(Player, SideButton1 + Button); }
	inline bool IsArcadeControl(EGTControl C) { return C >= EGTControl::ArcP1Up && C <= EGTControl::ArcAdminB; }
	/** The side a cabinet control belongs to: 0 or 1, or -1 for the admin buttons and for every control that is not the cabinet's. */
	inline int PlayerOfControl(EGTControl C)
	{
		if (C >= EGTControl::ArcP1Up && C <= EGTControl::ArcP1Coin) { return 0; }
		if (C >= EGTControl::ArcP2Up && C <= EGTControl::ArcP2Coin) { return 1; }
		return -1;
	}

	/** Some control of that side is down (Player -1: of either side). The admin buttons belong to no side. */
	inline bool CabinetDown(const FGTRawInput& Device, int Player)
	{
		for (int Side = 0; Side < kPlayers; ++Side)
		{
			if (Player >= 0 && Player != Side) { continue; }
			for (int Offset = 0; Offset < kControlsPerSide; ++Offset) { if (Device.IsDown(SideControl(Side, Offset))) { return true; } }
		}
		return false;
	}

	/** The staff chord while the cabinet profile is on: both admin buttons, or the development gamepad's Back and Start. Esc alone, Ctrl+Shift+Q and every player control are not it. */
	inline bool StaffChordDown(const FGTRawInput& Raw)
	{
		return (Raw.IsDown(EGTControl::ArcAdminA) && Raw.IsDown(EGTControl::ArcAdminB)) || (Raw.IsDown(EGTControl::PadBack) && Raw.IsDown(EGTControl::PadStart));
	}

	/** One side's START and COIN both down: the players' Settings shortcut (GTArcade::FStartCoinCombo). While the pair is held the menu fold ignores both, so it cannot also start the Wall. */
	inline bool StartCoinDown(const FGTRawInput& Raw, int Side) { return Raw.bArcadeProfile && Raw.IsDown(SideControl(Side, SideStart)) && Raw.IsDown(SideControl(Side, SideCoin)); }

	/** ADMIN A down and ADMIN B up: the first half of the staff's Settings combo (Arcade/GTArcadeSettings.h). While it is held every player control is ignored, so the two coin buttons
	 *  of the combo do not start the Wall. Both admin buttons together are the staff exit instead, which this never is. */
	inline bool StaffModifierDown(const FGTRawInput& Raw) { return Raw.bArcadeProfile && Raw.IsDown(EGTControl::ArcAdminA) && !Raw.IsDown(EGTControl::ArcAdminB); }

	/** The profile's fixed stick rates in the form the flight mapper's ramped key path takes. */
	inline FGTDigitalStick DigitalStick()
	{
		const FGTArcadeProfile& P = Profile();
		FGTDigitalStick S;
		S.BankAttack = P.BankAttackPerSecond;
		S.BankRelease = P.BankReleasePerSecond;
		S.PitchAttack = P.PitchAttackPerSecond;
		S.PitchRelease = P.PitchReleasePerSecond;
		S.bUnitCircle = P.bUnitCircleDiagonal;
		return S;
	}

	namespace FoldDetail
	{
		/** The start of every translation: the development devices (gamepad, scripted booth keys) when the mapper keeps them, nothing otherwise, and never a cabinet control: what
		 *  follows is plain booth vocabulary, so the booth's loops over all controls cannot count a cabinet key twice or leak one side into the other. */
		inline void Begin(const FGTRawInput& Device, bool bDevDevices, FGTRawInput& Out)
		{
			Out = bDevDevices ? Device : FGTRawInput();
			for (int I = static_cast<int>(EGTControl::ArcP1Up); I <= static_cast<int>(EGTControl::ArcAdminB); ++I) { Out.Set(static_cast<EGTControl>(I), false); }
			Out.bArcadeProfile = false;
		}
		inline bool Reads(int Player, int Side) { return Player < 0 || Player == Side; }
	}

	/** Menus and the finale scan. Returns Device itself when the cabinet profile is off (the booth: nothing is copied or changed), Scratch otherwise. */
	inline const FGTRawInput& FoldForFlow(const FGTRawInput& Device, int Player, bool bDevDevices, FGTRawInput& Scratch)
	{
		if (!Device.bArcadeProfile) { return Device; }
		using C = EGTControl;
		const FGTArcadeProfile& P = Profile();
		FoldDetail::Begin(Device, bDevDevices, Scratch);
		if (StaffModifierDown(Device)) { return Scratch; }   // ADMIN A held on its own: the staff are at the cabinet (Settings combo), every player control is ignored
		for (int Side = 0; Side < kPlayers; ++Side)
		{
			if (!FoldDetail::Reads(Player, Side)) { continue; }
			// The stick is the D-pad: one step per push on the lists and the initials, and never a start press or a confirm.
			if (Device.IsDown(SideControl(Side, SideUp))) { Scratch.Set(C::PadDUp, true); }
			if (Device.IsDown(SideControl(Side, SideDown))) { Scratch.Set(C::PadDDown, true); }
			if (Device.IsDown(SideControl(Side, SideLeft))) { Scratch.Set(C::PadDLeft, true); }
			if (Device.IsDown(SideControl(Side, SideRight))) { Scratch.Set(C::PadDRight, true); }
			for (int B = 0; B < kButtonsPerSide; ++B)
			{
				if (!Device.IsDown(ButtonControl(Side, B))) { continue; }
				switch (P.MenuButtons[static_cast<size_t>(B)])
				{
				case EGTArcadePad::A: Scratch.Set(C::PadA, true); break;
				case EGTArcadePad::B: Scratch.Set(C::PadB, true); break;
				case EGTArcadePad::X: Scratch.Set(C::PadX, true); break;
				case EGTArcadePad::Y: Scratch.Set(C::PadY, true); break;
				case EGTArcadePad::LB: Scratch.Set(C::PadLB, true); break;
				case EGTArcadePad::RB: Scratch.Set(C::PadRB, true); break;
				// A button has no travel, so the two trigger inputs are their keys: the scan key (one press per push, like the other six) and the held replay scrub.
				case EGTArcadePad::LT: Scratch.Set(C::KeyN, true); Scratch.Set(C::KeyComma, true); break;
				case EGTArcadePad::RT: Scratch.Set(C::KeyM, true); Scratch.Set(C::KeyPeriod, true); break;
				}
			}
			if (StartCoinDown(Device, Side)) { continue; }   // START+COIN together is the players' Settings shortcut (Flow/GTFlowDirectorArcadeSettings.cpp): neither press may also start the Wall or confirm
			if (Device.IsDown(SideControl(Side, SideStart)))
			{
				if (P.bStartConfirms) { Scratch.Set(C::KeyEnter, true); }   // confirm, and start-eligible; never a scan input
				else { Scratch.bAnyStartKeyDown = true; }                   // only a start press
			}
			if (Device.IsDown(SideControl(Side, SideCoin))) { Scratch.bAnyStartKeyDown = true; }   // free play: a coin is one more button that starts the Wall
		}
		return Scratch;
	}

	/** Flight. Returns Device itself when the cabinet profile is off, Scratch otherwise. The stick becomes the arrow keys, so it flies through the flight mapper's ramped key path. */
	inline const FGTRawInput& FoldForFlight(const FGTRawInput& Device, int Player, bool bFixedWing, bool bDevDevices, FGTRawInput& Scratch)
	{
		if (!Device.bArcadeProfile) { return Device; }
		using C = EGTControl;
		const FGTArcadeProfile& P = Profile();
		FoldDetail::Begin(Device, bDevDevices, Scratch);
		if (StaffModifierDown(Device)) { return Scratch; }   // ADMIN A held on its own: the staff are at the cabinet (Settings combo), every player control is ignored
		for (int Side = 0; Side < kPlayers; ++Side)
		{
			if (!FoldDetail::Reads(Player, Side)) { continue; }
			const bool bUp = Device.IsDown(SideControl(Side, SideUp)), bDown = Device.IsDown(SideControl(Side, SideDown));
			const bool bLeft = Device.IsDown(SideControl(Side, SideLeft)), bRight = Device.IsDown(SideControl(Side, SideRight));
			bool bFaster = false, bSlower = false, bRoleLeft = false, bRoleRight = false;
			for (int B = 0; B < kButtonsPerSide; ++B)
			{
				if (!Device.IsDown(ButtonControl(Side, B))) { continue; }
				switch (P.FlightButtons[static_cast<size_t>(B)])
				{
				case EGTArcadeFlight::Faster: bFaster = true; break;
				case EGTArcadeFlight::Slower: bSlower = true; break;
				case EGTArcadeFlight::Left: bRoleLeft = true; break;
				case EGTArcadeFlight::Right: bRoleRight = true; break;
				case EGTArcadeFlight::MultirotorBoost: if (!bFixedWing) { Scratch.Set(C::KeyX, true); } break;
				case EGTArcadeFlight::None: break;
				}
			}
			if (bFaster) { Scratch.Set(C::KeyShift, true); }   // fixed wing: faster (boost); multirotor: climb
			if (bSlower) { Scratch.Set(C::KeyCtrl, true); }    // fixed wing: slower (brake); multirotor: descend
			if (bFixedWing)
			{
				if (bLeft) { Scratch.Set(C::KeyLeft, true); }
				if (bRight) { Scratch.Set(C::KeyRight, true); }
				// Yoke: pulling the stick back (down) climbs. The mapper's key for "climb" is Up.
				if (P.bYokePitch ? bDown : bUp) { Scratch.Set(C::KeyUp, true); }
				if (P.bYokePitch ? bUp : bDown) { Scratch.Set(C::KeyDown, true); }
				if (bRoleLeft) { Scratch.Set(C::PadLB, true); }    // the bounded, ramped rudder: never an instant yaw
				if (bRoleRight) { Scratch.Set(C::PadRB, true); }
			}
			else
			{
				if (bUp) { Scratch.Set(C::KeyUp, true); }          // forward and back are never inverted
				if (bDown) { Scratch.Set(C::KeyDown, true); }
				const bool bTurnLeft = P.bMultirotorStickTurns ? bLeft : bRoleLeft, bTurnRight = P.bMultirotorStickTurns ? bRight : bRoleRight;
				const bool bStrafeLeft = P.bMultirotorStickTurns ? bRoleLeft : bLeft, bStrafeRight = P.bMultirotorStickTurns ? bRoleRight : bRight;
				if (bTurnLeft) { Scratch.Set(C::KeyQ, true); }
				if (bTurnRight) { Scratch.Set(C::KeyE, true); }
				if (bStrafeLeft) { Scratch.Set(C::KeyLeft, true); }
				if (bStrafeRight) { Scratch.Set(C::KeyRight, true); }
			}
		}
		return Scratch;
	}
}
