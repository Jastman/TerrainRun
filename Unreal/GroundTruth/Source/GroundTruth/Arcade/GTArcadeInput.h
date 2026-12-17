#pragma once

// TERRAIN RUN ARCADE: the PER-PLAYER input mapper (ARCADE.md feature 2: "the mapper must produce a per-player flow input and pilot input"). Plain C++ and header-only, no Unreal
// types, tested in GroundTruthTests/Test_ArcadeInput.cpp.
//
// One FGTRawInput (the devices this frame, the cabinet's keys in it) goes in; out come two independent players: P1 = the left side, P2 = the right side. Each has
//   Flow    the loop's own FGTFlowInput (confirm, back, one step per stick push, the finale scan's presses) made from that side's stick and 8 buttons only;
//   Pilot   the flight core's FGTPilotInput from that side's stick (the ramped digital path with the profile's fixed rates, never outside the unit circle) and flight buttons.
// Nothing is re-implemented here: each side owns one FGTFlowInputMapper and one FGTFlightInputMapper (Flow/GTInputLayer.h) with its ArcadePlayer set, so both sides keep exactly the
// rules of the booth's mappers and cannot disturb each other (separate edge memories, separate ramps).
//
// Not wired into the game yet: the single-player game still uses the director's one flow mapper and the pawn's one flight mapper, which read BOTH sides (ArcadePlayer -1). The live
// 2-player work (ARCADE.md feature 3) is the first user of this class, or of the same two mappers with ArcadePlayer 0 and 1.

#include <cstdint>

#include "Arcade/GTArcadeInputFold.h"
#include "Flow/GTInputLayer.h"

/** One side of the cabinet this frame. */
struct FGTArcadePlayerInput
{
	FGTFlowInput Flow;            // menus and the finale scan, in the loop's vocabulary
	FGTPilotInput Pilot;          // flight
	bool bStartPressed = false;   // this side's Start went down this frame (1P or 2P, joining a run): reported on its own, whatever else Start does
	bool bCoinPressed = false;    // this side's coin button went down this frame (free play: nothing needs it yet)
	bool bAnyDown = false;        // some control of this side is held
	int StickX = 0;               // the stick as read: -1 left, +1 right
	int StickY = 0;               // +1 up (away from the player), -1 down (toward the player)
	uint8_t ButtonsDown = 0;      // bit N: button N + 1 is held
};

struct FGTArcadeInputFrame
{
	FGTArcadePlayerInput Player[GTArcade::kPlayers];   // [0] = P1 (left side), [1] = P2 (right side)
};

class FGTArcadeInputMapper
{
public:
	FGTArcadeInputMapper()
	{
		for (int P = 0; P < GTArcade::kPlayers; ++P)
		{
			FlowMappers[P].ArcadePlayer = P;
			FlowMappers[P].bAcqDirections = true;
			FlightMappers[P].ArcadePlayer = P;
			SetDevDevices(P, P == 0);
		}
	}

	/** The development gamepad and scripted booth keys act as this player as well as that side of the cabinet. Default: P1 only. Without the cabinet profile they are the only
	 *  devices there are, so a player without them then gets no input at all. */
	void SetDevDevices(int Player, bool bOn)
	{
		if (Player < 0 || Player >= GTArcade::kPlayers) { return; }
		bDevDevices[Player] = bOn;
		FlowMappers[Player].bArcadeDevDevices = bOn;
		FlightMappers[Player].bArcadeDevDevices = bOn;
	}

	/** One frame. Device: the devices' raw state (GTFillRawInput). bP1FixedWing / bP2FixedWing: the kind of aircraft each side flies (what the stick and the flight buttons mean). */
	FGTArcadeInputFrame Update(const FGTRawInput& Device, double DeltaSeconds, bool bP1FixedWing, bool bP2FixedWing)
	{
		FGTArcadeInputFrame Out;
		const bool bFixedWing[GTArcade::kPlayers] = {bP1FixedWing, bP2FixedWing};
		const FGTRawInput None;
		for (int P = 0; P < GTArcade::kPlayers; ++P)
		{
			FGTArcadePlayerInput& Side = Out.Player[P];
			// With the cabinet profile on, the fold inside each mapper picks this side. Without it there is one set of devices and it belongs to whoever has the development devices.
			const FGTRawInput& Source = (Device.bArcadeProfile || bDevDevices[P]) ? Device : None;
			const bool bStaffHeld = Device.bArcadeProfile && GTArcade::StaffModifierDown(Device);   // ADMIN A held: the Settings combo, no player control counts
			Side.Flow = FlowMappers[P].Update(Source);
			Side.Pilot = FlightMappers[P].Update(Source, bFixedWing[P], DeltaSeconds);
			bool bStart = false, bCoin = false;
			if (Device.bArcadeProfile && !bStaffHeld)
			{
				using namespace GTArcade;
				Side.StickX = (Device.IsDown(SideControl(P, SideRight)) ? 1 : 0) - (Device.IsDown(SideControl(P, SideLeft)) ? 1 : 0);
				Side.StickY = (Device.IsDown(SideControl(P, SideUp)) ? 1 : 0) - (Device.IsDown(SideControl(P, SideDown)) ? 1 : 0);
				for (int B = 0; B < kButtonsPerSide; ++B) { if (Device.IsDown(ButtonControl(P, B))) { Side.ButtonsDown = static_cast<uint8_t>(Side.ButtonsDown | (1u << B)); } }
				bStart = Device.IsDown(SideControl(P, SideStart));
				bCoin = Device.IsDown(SideControl(P, SideCoin));
				Side.bAnyDown = CabinetDown(Device, P);
			}
			Side.bStartPressed = bStart && !bPrevStart[P];
			Side.bCoinPressed = bCoin && !bPrevCoin[P];
			bPrevStart[P] = bStart;
			bPrevCoin[P] = bCoin;
		}
		return Out;
	}

	/** A new run for that side: its stick ramps start from centre. */
	void ResetFlight(int Player) { if (Player >= 0 && Player < GTArcade::kPlayers) { FlightMappers[Player].Reset(); } }

	/** That side's mappers, for the settings the pawn copies in each frame (invert, dead zone ...). */
	FGTFlightInputMapper& Flight(int Player) { return FlightMappers[Player == 1 ? 1 : 0]; }
	FGTFlowInputMapper& Flow(int Player) { return FlowMappers[Player == 1 ? 1 : 0]; }

private:
	FGTFlowInputMapper FlowMappers[GTArcade::kPlayers];
	FGTFlightInputMapper FlightMappers[GTArcade::kPlayers];
	bool bDevDevices[GTArcade::kPlayers] = {true, false};
	bool bPrevStart[GTArcade::kPlayers] = {false, false};
	bool bPrevCoin[GTArcade::kPlayers] = {false, false};
};
