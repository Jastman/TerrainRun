// TERRAIN RUN ARCADE Wall: "PRESS START" is shown, any button starts (Arcade/GTArcadeFlow.h, Flow/GTInputLayer.h GTIsStartButtonDown, Flow/GTFlowController.h bWallAnyButtonStarts).
#include <string>

#include "Arcade/GTArcadeFlow.h"
#include "Flow/GTFlowController.h"
#include "Flow/GTInputLayer.h"
#include "GTTestHarness.h"

namespace
{
	FGTFlowController GTAFMakeWall(bool bAnyButtonStarts)
	{
		FGTFlowController C;
		C.Config.bWallAnyButtonStarts = bAnyButtonStarts;
		C.SetFinishedAircraft({EGTAircraftId::Petrel, EGTAircraftId::Halcyon});
		C.Reset();
		return C;
	}

	/** One mapper frame with exactly these controls down; the mapper's own Prev makes the edge. */
	FGTFlowInput GTAFFrame(FGTFlowInputMapper& M, std::initializer_list<EGTControl> Down, bool bUnnamedKey = false)
	{
		FGTRawInput Raw;
		for (const EGTControl C : Down) { Raw.Set(C, true); }
		Raw.bAnyStartKeyDown = bUnnamedKey;
		return M.Update(Raw);
	}
}

GT_TEST(arcade_wall_prompt_says_press_start_and_blinks_like_the_classic_sign)
{
	GT_CHECK(std::string(GTArcade::kWallPrompt) == "PRESS START");
	GT_CHECK(GTArcade::kWallAnyButtonStarts);
	GT_CHECK(GTArcade::PressStartTextVisible(0.0));
	GT_CHECK(GTArcade::PressStartTextVisible(0.60));
	GT_CHECK(!GTArcade::PressStartTextVisible(0.70));
	GT_CHECK(!GTArcade::PressStartTextVisible(0.99));
	GT_CHECK(GTArcade::PressStartTextVisible(1.10));    // repeats every second
	GT_CHECK(!GTArcade::PressStartTextVisible(7.80));
	GT_CHECK(GTArcade::PressStartTextVisible(-0.20) == GTArcade::PressStartTextVisible(0.80));   // a negative clock still blinks, never throws
}

GT_TEST(arcade_wall_any_start_eligible_button_starts_after_the_guard)
{
	FGTFlowHostStatus Host;
	FGTFlowInput Press;
	Press.bStartPress = true;   // what the mapper makes of any button that is not a direction
	FGTFlowController C = GTAFMakeWall(true);
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	C.Tick(0.1, Press, Host);                                   // inside the 0.4 s guard: ignored, nothing can skip the opening
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	C.Tick(1.0, FGTFlowInput(), Host);                          // past the guard, no input: still waiting (the Wall never times out)
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	C.Tick(1.0 / 60.0, Press, Host);
	GT_CHECK(C.GetState() != EGTFlowState::Wall);               // any button: Choose
}

GT_TEST(booth_wall_still_needs_the_confirm_button_it_shows)
{
	FGTFlowHostStatus Host;
	FGTFlowInput Press;
	Press.bStartPress = true;
	FGTFlowController C = GTAFMakeWall(false);                   // the booth rule: bWallAnyButtonStarts is off
	C.Tick(1.0, FGTFlowInput(), Host);
	C.Tick(1.0 / 60.0, Press, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	FGTFlowInput Confirm;
	Confirm.bConfirm = true;
	C.Tick(1.0 / 60.0, Confirm, Host);
	GT_CHECK(C.GetState() != EGTFlowState::Wall);
}

GT_TEST(arcade_wall_a_stick_or_a_direction_never_starts_it)
{
	FGTFlowHostStatus Host;
	FGTFlowController C = GTAFMakeWall(true);
	FGTFlowInputMapper M;
	C.Tick(1.0, FGTFlowInput(), Host);
	using C_ = EGTControl;
	for (const C_ Direction : {C_::KeyUp, C_::KeyDown, C_::KeyLeft, C_::KeyRight, C_::PadDUp, C_::PadDDown, C_::PadDLeft, C_::PadDRight})
	{
		const FGTFlowInput In = GTAFFrame(M, {Direction});
		GT_CHECK(!In.bStartPress);
		C.Tick(1.0 / 60.0, In, Host);
		GTAFFrame(M, {});
	}
	FGTRawInput Stick;
	Stick.LeftX = 1.0f; Stick.LeftY = -1.0f; Stick.RightX = 1.0f; Stick.LeftTrigger = 1.0f; Stick.RightTrigger = 1.0f;
	const FGTFlowInput StickIn = M.Update(Stick);
	GT_CHECK(!StickIn.bStartPress);
	C.Tick(1.0 / 60.0, StickIn, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
}

GT_TEST(arcade_wall_mapper_makes_a_start_press_from_any_button_on_the_press_edge)
{
	using C_ = EGTControl;
	for (const C_ Button : {C_::PadA, C_::PadB, C_::PadX, C_::PadY, C_::PadLB, C_::PadRB, C_::PadStart, C_::KeyEnter, C_::KeySpace, C_::KeyShift, C_::KeyCtrl, C_::KeyQ, C_::KeyE, C_::KeyW, C_::KeyI})
	{
		FGTFlowInputMapper M;
		GT_CHECK(!GTAFFrame(M, {}).bStartPress);
		GT_CHECK_MSG(GTAFFrame(M, {Button}).bStartPress, "control %d does not start", static_cast<int>(Button));
		GT_CHECK(!GTAFFrame(M, {Button}).bStartPress);      // held: not a second press
		GT_CHECK(!GTAFFrame(M, {}).bStartPress);
		GT_CHECK(GTAFFrame(M, {Button}).bStartPress);       // pressed again: starts again
	}
	// A key no control names (the cabinet's other buttons: LAlt, Z, C, 1, 2 ...), reported by the Unreal side as bAnyStartKeyDown.
	FGTFlowInputMapper Unnamed;
	GTAFFrame(Unnamed, {});
	GT_CHECK(GTAFFrame(Unnamed, {}, true).bStartPress);
	GT_CHECK(!GTAFFrame(Unnamed, {}, true).bStartPress);
	// Not buttons: Esc and Tab (quit and settings in development builds), the staff Back, and Start held with Back (the staff chord).
	for (const C_ NotAButton : {C_::KeyEsc, C_::KeyTab, C_::PadBack})
	{
		FGTFlowInputMapper M;
		GTAFFrame(M, {});
		GT_CHECK_MSG(!GTAFFrame(M, {NotAButton}).bStartPress, "control %d starts", static_cast<int>(NotAButton));
	}
	FGTFlowInputMapper Chord;
	GTAFFrame(Chord, {});
	GT_CHECK(!GTAFFrame(Chord, {C_::PadBack, C_::PadStart}).bStartPress);
}

GT_TEST(arcade_wall_start_press_survives_the_pointer_merge)
{
	// The keyboard and pad start press is kept when the pointer input is merged in (a click is a confirm, handled by the pointer path).
	FGTFlowInput A, B;
	B.bStartPress = true;
	GTMergeFlowInput(A, B);
	GT_CHECK(A.bStartPress);
}
