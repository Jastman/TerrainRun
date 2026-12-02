#include "Greybox/GTRawInputUnreal.h"

#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"

namespace
{
	TFunction<void(FGTRawInput&)>& GTRawOverlay()
	{
		static TFunction<void(FGTRawInput&)> Overlay;
		return Overlay;
	}
}

void GTSetRawInputOverlay(TFunction<void(FGTRawInput&)> Overlay) { GTRawOverlay() = MoveTemp(Overlay); }

void GTFillRawInput(const APlayerController* Controller, FGTRawInput& Raw)
{
	Raw = FGTRawInput();
	if (!Controller) { if (GTRawOverlay()) { GTRawOverlay()(Raw); } return; }
	using C = EGTControl;
	auto Set = [&](C Control, std::initializer_list<FKey> Keys)
	{
		for (const FKey& Key : Keys) { if (Controller->IsInputKeyDown(Key)) { Raw.Set(Control, true); return; } }
	};
	Set(C::PadA, {EKeys::Gamepad_FaceButton_Bottom});
	Set(C::PadB, {EKeys::Gamepad_FaceButton_Right});
	Set(C::PadX, {EKeys::Gamepad_FaceButton_Left});
	Set(C::PadY, {EKeys::Gamepad_FaceButton_Top});
	Set(C::PadLB, {EKeys::Gamepad_LeftShoulder});
	Set(C::PadRB, {EKeys::Gamepad_RightShoulder});
	Set(C::PadStart, {EKeys::Gamepad_Special_Right});
	Set(C::PadBack, {EKeys::Gamepad_Special_Left});
	Set(C::PadDUp, {EKeys::Gamepad_DPad_Up});
	Set(C::PadDDown, {EKeys::Gamepad_DPad_Down});
	Set(C::PadDLeft, {EKeys::Gamepad_DPad_Left});
	Set(C::PadDRight, {EKeys::Gamepad_DPad_Right});
	Set(C::KeyEnter, {EKeys::Enter});
	Set(C::KeySpace, {EKeys::SpaceBar});
	Set(C::KeyEsc, {EKeys::Escape});
	// [Gemini GEM-R2] Map BackSpace for clean keyboard back navigation (Brief -> Choose).
	Set(C::KeyBackspace, {EKeys::BackSpace});
	Set(C::KeyX, {EKeys::X});
	Set(C::KeyT, {EKeys::T});
	Set(C::KeyV, {EKeys::V});
	Set(C::KeyW, {EKeys::W});
	Set(C::KeyA, {EKeys::A});
	Set(C::KeyS, {EKeys::S});
	Set(C::KeyD, {EKeys::D});
	Set(C::KeyUp, {EKeys::Up});
	Set(C::KeyDown, {EKeys::Down});
	Set(C::KeyLeft, {EKeys::Left});
	Set(C::KeyRight, {EKeys::Right});
	Set(C::KeyQ, {EKeys::Q});
	Set(C::KeyE, {EKeys::E});
	Set(C::KeyP, {EKeys::P});
	Set(C::KeyR, {EKeys::R});
	Set(C::KeyComma, {EKeys::Comma});
	Set(C::KeyPeriod, {EKeys::Period});
	Set(C::KeyShift, {EKeys::LeftShift, EKeys::RightShift});
	Set(C::KeyCtrl, {EKeys::LeftControl, EKeys::RightControl, EKeys::LeftCommand, EKeys::RightCommand});   // Mac: see the header
	Set(C::KeyI, {EKeys::I});
	Set(C::KeyJ, {EKeys::J});
	Set(C::KeyK, {EKeys::K});
	Set(C::KeyL, {EKeys::L});
	Set(C::KeyU, {EKeys::U});
	Set(C::KeyO, {EKeys::O});
	Set(C::KeyN, {EKeys::N});
	Set(C::KeyM, {EKeys::M});
	Set(C::KeyTab, {EKeys::Tab});
	Raw.LeftX = Controller->GetInputAnalogKeyState(EKeys::Gamepad_LeftX);
	Raw.LeftY = Controller->GetInputAnalogKeyState(EKeys::Gamepad_LeftY);
	Raw.RightX = Controller->GetInputAnalogKeyState(EKeys::Gamepad_RightX);
	Raw.RightY = Controller->GetInputAnalogKeyState(EKeys::Gamepad_RightY);
	Raw.LeftTrigger = Controller->GetInputAnalogKeyState(EKeys::Gamepad_LeftTriggerAxis);
	Raw.RightTrigger = Controller->GetInputAnalogKeyState(EKeys::Gamepad_RightTriggerAxis);
	if (GTRawOverlay()) { GTRawOverlay()(Raw); }
}
