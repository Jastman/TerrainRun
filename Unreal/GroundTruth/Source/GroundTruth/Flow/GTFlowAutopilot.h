#pragma once

// Deterministic autopilot for unattended runs (WS5): presses the visitor's buttons at fixed times in each state so the whole booth
// loop (Wall, Choose, Drop, Brief, Fly, Acquire, Scan, Debrief, Recap, Wall) walks by itself, and says how the scripted pilot flies the run.
// Plain C++, header-only, tested without the editor. Used by the flow director with -GTFlowAutopilot; never by a visitor.
//
// Why this pilot: on the real Milford mission r2 with the stock PETREL assist and the mission's 3 s lock, the only line found that
// completes (see GREYBOX.md section 12) is the scripted route follower at 1.5 times cruise holding 20 m above ground (it wins with
// 0.06 s of lock to spare). If the mission data changes this may fall back to a lock, which still walks the loop (Debrief without Scan).

#include <cstdint>

#include "Flow/GTFlowSnapshot.h"
#include "Flow/GTFlowController.h"
#include "Flow/GTInputLayer.h"
#include "UI/GTUIInput.h"
#include <vector>

struct FGTAutopilotConfig
{
	/** The scripted route follower: preferred height above ground and speed as a fraction of cruise. */
	double HugHeightM = 20.0;
	double SpeedFraction = 1.5;
	/** Seconds into each state at which the button is pressed. Choose and Brief are pressed later than their guards. */
	double WallPress = 3.0;
	double ChoosePress = 2.5;
	double BriefLensPress = 3.0;     // X once: the Category lens, so a picture shows a second lens
	double BriefLaunchPress = 6.5;
	double DebriefPress = 5.0;
	double RecapPress = 3.5;
	/** The TARGET ACQUISITION SEQUENCE: true enters the shown sequence (so the loop reaches the Scan); false presses nothing, so it times out (soak test of the failure branch). */
	bool bAcquireSucceeds = true;
};

class FGTFlowAutopilot
{
public:
	FGTAutopilotConfig Config;

	/** The visitor input for this frame: a button edge once, when StateSeconds first passes the press time of the state. */
	FGTFlowInput Next(EGTFlowState State, double StateSeconds, uint32_t Serial, const FGTAcqSnapshot* Acq = nullptr)
	{
		if (Serial != LastSerial) { LastSerial = Serial; Fired = 0; }
		FGTFlowInput In;
		auto Fire = [&](int Bit, double At) { if (StateSeconds >= At && !(Fired & (1 << Bit))) { Fired |= (1 << Bit); return true; } return false; };
		switch (State)
		{
		case EGTFlowState::Wall:
			if (Fire(0, Config.WallPress)) { In.bConfirm = true; In.bAnyButton = true; }
			break;
		case EGTFlowState::Choose:
			if (Fire(0, Config.ChoosePress)) { In.bConfirm = true; In.bAnyButton = true; }
			break;
		case EGTFlowState::Brief:
			if (Fire(1, Config.BriefLaunchPress)) { In.bConfirm = true; In.bAnyButton = true; }
			break;
		case EGTFlowState::Debrief:
			if (Fire(0, 2.0)) { In.MoveY = 1; In.bAnyButton = true; }   // initials: the first letter goes from A to B
			if (Fire(1, Config.DebriefPress)) { In.bConfirm = true; In.bAnyButton = true; }
			break;
		case EGTFlowState::Recap:
			if (Fire(0, Config.RecapPress)) { In.bConfirm = true; In.bAnyButton = true; }
			break;
		case EGTFlowState::Acquire:
			if (Acq) { In.AcqPressMask = AcquirePresses(State, Serial, *Acq); In.bAnyButton = In.AcqPressMask != 0; }
			break;
		case EGTFlowState::Drop:
		case EGTFlowState::Launch:   // nothing to press: the takeoff beat and the 3-2-1 run by themselves
		case EGTFlowState::Fly:
		case EGTFlowState::Scan:
			break;   // no input: Drop and Scan are cinematic, Fly is flown by the scripted pilot
		}
		return In;
	}

	/** The mapped inputs to press this frame in Acquire (a one-frame edge for the input now prompted, once per prompt), else 0. Used by Next and by the click-through paths. */
	uint32_t AcquirePresses(EGTFlowState State, uint32_t Serial, const FGTAcqSnapshot& Acq)
	{
		if (Serial != LastAcqSerial) { LastAcqSerial = Serial; AcqPressedIndex = -1; }
		if (State != EGTFlowState::Acquire || !Config.bAcquireSucceeds || Acq.State != EGTAcqState::Entering || Acq.Active < 0 || Acq.Active >= GTAcqSequenceLength) { return 0; }
		if (Acq.Active == AcqPressedIndex) { return 0; }
		AcqPressedIndex = Acq.Active;
		return 1u << Acq.Sequence[static_cast<size_t>(Acq.Active)];
	}

	/** One pointer step of the click-through: a hover or a click on a UI target (UI/GTUIInput.h). */
	struct FClickStep
	{
		FGTUITarget Target;
		bool bClick = true;
	};

	/**
	 * The click-through version: the same script as pointer steps (what a mouse or touch through the UI's targets would send to the input
	 * sink) instead of button presses, so the smoke test covers the mouse path. ChooseIndex is the card to click (the default aircraft's).
	 */
	std::vector<FClickStep> NextPointer(EGTFlowState State, double StateSeconds, uint32_t Serial, int ChooseIndex)
	{
		if (Serial != LastPointerSerial) { LastPointerSerial = Serial; PointerFired = 0; }
		std::vector<FClickStep> Out;
		auto Fire = [&](int Bit, double At) { if (StateSeconds >= At && !(PointerFired & (1 << Bit))) { PointerFired |= (1 << Bit); return true; } return false; };
		auto Click = [&](EGTUITargetKind Kind, int Index = 0, int Direction = 0) { Out.push_back({GTUIMakeTarget(Kind, Index, Direction), true}); };
		switch (State)
		{
		case EGTFlowState::Wall:
			if (Fire(0, Config.WallPress)) { Click(EGTUITargetKind::WallStart); }
			break;
		case EGTFlowState::Choose:
			if (Fire(0, Config.ChoosePress - 1.0)) { Out.push_back({GTUIMakeTarget(EGTUITargetKind::ChooseCard, ChooseIndex), false}); }   // hover
			if (Fire(1, Config.ChoosePress)) { Click(EGTUITargetKind::ChooseCard, ChooseIndex); }
			break;
		case EGTFlowState::Brief:
			if (Fire(2, Config.BriefLaunchPress)) { Click(EGTUITargetKind::PromptA); }
			break;
		case EGTFlowState::Debrief:
			if (Fire(0, 1.8)) { Click(EGTUITargetKind::InitialLetter, 1, 0); }
			if (Fire(1, 2.0)) { Click(EGTUITargetKind::InitialLetter, 1, 1); }
			if (Fire(2, 2.5)) { Click(EGTUITargetKind::ReplayRate, 2); }
			if (Fire(3, Config.DebriefPress)) { Click(EGTUITargetKind::PromptA); }
			break;
		case EGTFlowState::Recap:
			if (Fire(0, Config.RecapPress)) { Click(EGTUITargetKind::RecapContinue); }
			break;
		case EGTFlowState::Acquire:   // no pointer target: the sequence is entered with buttons or keys (AcquirePresses)
		case EGTFlowState::Drop:
		case EGTFlowState::Launch:   // nothing to press: the takeoff beat and the 3-2-1 run by themselves
		case EGTFlowState::Fly:
		case EGTFlowState::Scan:
			break;
		}
		return Out;
	}

private:
	uint32_t LastSerial = 0xFFFFFFFFu;
	uint32_t Fired = 0;
	uint32_t LastPointerSerial = 0xFFFFFFFFu;
	uint32_t PointerFired = 0;
	uint32_t LastAcqSerial = 0xFFFFFFFFu;
	int AcqPressedIndex = -1;
};
