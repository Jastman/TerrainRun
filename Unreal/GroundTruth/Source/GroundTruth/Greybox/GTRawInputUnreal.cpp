#include "Greybox/GTRawInputUnreal.h"

#include "Arcade/GTArcadeInput.h"
#include "Arcade/GTArcadeKeyMap.h"
#include "Arcade/GTArcadeProfile.h"
#include "CoreGlobals.h"
#include "GameFramework/InputSettings.h"
#include "GameFramework/PlayerController.h"
#include "GroundTruth.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
	TFunction<void(FGTRawInput&)>& GTRawOverlay()
	{
		static TFunction<void(FGTRawInput&)> Overlay;
		return Overlay;
	}

	/** ARCADE: one row of the key-map table (Arcade/GTArcadeKeyMap.h) with its key resolved. */
	struct FGTArcadeKey
	{
		FKey Key;
		EGTControl Control;
	};

	/** ARCADE: the key-map table as Unreal keys, resolved once, with one log line per row that says whether the row was ever read on a real unit. A row whose name is not an
	 *  Unreal key is an error in the log and is left out (that control is dead until the table is fixed). */
	const TArray<FGTArcadeKey>& GTArcadeKeys()
	{
		static TArray<FGTArcadeKey> Keys;
		static bool bBuilt = false;
		if (bBuilt) { return Keys; }
		bBuilt = true;
		UE_LOG(LogGroundTruth, Display, TEXT("GTARCIN cabinet input profile ON (-GTInputProfile=booth turns it off): %d key-map rows, %d UNVERIFIED. They are the expected MAME defaults; run -GTKeyLog on the unit to read the real keys."),
			GTArcade::kKeyMapCount, GTArcade::UnverifiedKeyCount());
		for (int32 I = 0; I < GTArcade::kKeyMapCount; ++I)
		{
			const GTArcade::FKeyBinding& B = GTArcade::KeyBinding(I);
			const FKey Key(B.UEKey);
			if (!Key.IsValid())
			{
				UE_LOG(LogGroundTruth, Error, TEXT("GTARCIN key-map row %d (%s): '%s' is not an Unreal key name, so that control is dead."), I, UTF8_TO_TCHAR(B.Role), UTF8_TO_TCHAR(B.UEKey));
				continue;
			}
			Keys.Add(FGTArcadeKey{Key, B.Control});
			UE_LOG(LogGroundTruth, Display, TEXT("GTARCIN   %-16s %-14s %s"), UTF8_TO_TCHAR(B.Role), *Key.GetFName().ToString(), B.bVerified ? TEXT("verified") : TEXT("UNVERIFIED"));
		}
		return Keys;
	}

	/** ARCADE checks only (-GTArcadeInputLog): the per-player mapper (Arcade/GTArcadeInput.h) run beside the game on the same raw state, once a frame, and what it makes of it
	 *  written to the log: each cabinet control going down or up, each side's menu edges, and each side's pilot input (as a fixed wing) four times a second while it is off
	 *  centre. A packaged run with an input script that presses only ArcP1.. or only ArcP2.. controls shows the two sides arriving apart. It changes nothing in the game. */
	void GTArcadeInputLogFrame(const FGTRawInput& Raw)
	{
		static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("GTArcadeInputLog"));
		if (!bOn) { return; }
		static uint64 LastFrame = MAX_uint64;
		if (GFrameCounter == LastFrame) { return; }   // GTFillRawInput is called several times a frame (the director twice, the pawn once)
		LastFrame = GFrameCounter;
		static FGTArcadeInputMapper Mapper;
		static FGTRawInput Prev;
		static double PilotClock[GTArcade::kPlayers] = {0.0, 0.0};
		const double Dt = FMath::Clamp(FApp::GetDeltaTime(), 0.0, 0.1);
		const FGTArcadeInputFrame Frame = Mapper.Update(Raw, Dt, true, true);
		for (int32 I = static_cast<int32>(EGTControl::ArcP1Up); I <= static_cast<int32>(EGTControl::ArcAdminB); ++I)
		{
			const EGTControl Control = static_cast<EGTControl>(I);
			if (Raw.IsDown(Control) == Prev.IsDown(Control)) { continue; }
			const GTArcade::FKeyBinding* B = GTArcade::FindKeyBinding(Control);
			const FString Role = B ? FString(UTF8_TO_TCHAR(B->Role)) : FString(TEXT("?"));
			UE_LOG(LogGroundTruth, Display, TEXT("GTARCIN %s %s"), *Role, Raw.IsDown(Control) ? TEXT("down") : TEXT("up"));
		}
		Prev = Raw;
		for (int32 P = 0; P < GTArcade::kPlayers; ++P)
		{
			const FGTArcadePlayerInput& Side = Frame.Player[P];
			const FGTFlowInput& In = Side.Flow;
			FString Edges;
			if (In.bConfirm) { Edges += TEXT(" confirm"); }
			if (In.bBack) { Edges += TEXT(" back"); }
			if (In.MoveX != 0 || In.MoveY != 0) { Edges += FString::Printf(TEXT(" move(%d,%d)"), In.MoveX, In.MoveY); }
			if (In.bStartPress) { Edges += TEXT(" start-press"); }
			if (In.AcqPressMask != 0) { Edges += FString::Printf(TEXT(" scan(0x%02X)"), static_cast<uint32>(In.AcqPressMask)); }
			if (In.bCycleLens) { Edges += TEXT(" lens"); }
			if (In.bToggleCamera) { Edges += TEXT(" view"); }
			if (In.bReplayPlayPause) { Edges += TEXT(" replay-pause"); }
			if (In.bReplayRate) { Edges += TEXT(" replay-rate"); }
			if (Side.bStartPressed) { Edges += TEXT(" START"); }
			if (Side.bCoinPressed) { Edges += TEXT(" COIN"); }
			if (!Edges.IsEmpty()) { UE_LOG(LogGroundTruth, Display, TEXT("GTARCIN P%d flow:%s"), P + 1, *Edges); }
			const FGTPilotInput& Pilot = Side.Pilot;
			PilotClock[P] += Dt;
			if ((Pilot.Right != 0.0 || Pilot.Climb != 0.0 || Pilot.Yaw != 0.0 || Pilot.Forward != 0.0) && PilotClock[P] >= 0.25)
			{
				PilotClock[P] = 0.0;
				UE_LOG(LogGroundTruth, Display, TEXT("GTARCIN P%d pilot (as a fixed wing): right %+.2f climb %+.2f rudder %+.2f speed %+.2f"), P + 1, Pilot.Right, Pilot.Climb, Pilot.Yaw, Pilot.Forward);
			}
		}
	}
}

void GTSetRawInputOverlay(TFunction<void(FGTRawInput&)> Overlay) { GTRawOverlay() = MoveTemp(Overlay); }

bool GTArcadeCabinetProfileOn()
{
	static const bool bOn = []()
	{
		bool bProfile = GTArcade::kInputProfile;
		FString Name;
		if (FParse::Value(FCommandLine::Get(), TEXT("GTInputProfile="), Name))
		{
			if (Name.Equals(TEXT("booth"), ESearchCase::IgnoreCase)) { bProfile = false; }
			else if (Name.Equals(TEXT("arcade"), ESearchCase::IgnoreCase)) { bProfile = true; }
			else { UE_LOG(LogGroundTruth, Warning, TEXT("GTARCIN unknown -GTInputProfile=%s (booth or arcade); keeping %s."), *Name, bProfile ? TEXT("arcade") : TEXT("booth")); }
		}
		if (!bProfile)
		{
			UE_LOG(LogGroundTruth, Display, TEXT("GTARCIN cabinet input profile OFF: the booth's keyboard, pad and Esc."));
			return false;
		}
		// LAlt and Enter are two of the cabinet's buttons (P1 button 2 and an admin button in the table): together they must not change the window mode.
		if (UInputSettings* Input = GetMutableDefault<UInputSettings>())
		{
			if (Input->bAltEnterTogglesFullscreen)
			{
				Input->bAltEnterTogglesFullscreen = false;
				UE_LOG(LogGroundTruth, Display, TEXT("GTARCIN the engine's Alt+Enter full-screen toggle is off for this run (F11 still changes the window mode)."));
			}
		}
		return true;
	}();
	return bOn;
}

bool GTArcadeKeyLogOn()
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("GTKeyLog"));
	return bOn;
}

void GTFillRawInput(const APlayerController* Controller, FGTRawInput& Raw)
{
	Raw = FGTRawInput();
	const bool bArcade = GTArcadeCabinetProfileOn();
	Raw.bArcadeProfile = bArcade;
	if (GTArcadeKeyLogOn()) { return; }   // ARCADE: the key logger owns the devices (it consumes every event before the game); nothing is held and no script presses anything
	if (!Controller) { if (GTRawOverlay()) { GTRawOverlay()(Raw); } GTArcadeInputLogFrame(Raw); return; }
	using C = EGTControl;
	auto Set = [&](C Control, std::initializer_list<FKey> Keys)
	{
		for (const FKey& Key : Keys)
		{
			// ARCADE: with the cabinet profile on the keyboard belongs to the key-map table below (W A S D, Enter, Esc ... are cabinet controls there), so only the pad's names apply.
			if (bArcade && !Key.IsGamepadKey()) { continue; }
			if (Controller->IsInputKeyDown(Key)) { Raw.Set(Control, true); return; }
		}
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
	// ARCADE (feature 2): the cabinet. Each row of the key-map table whose key is down sets its own control (P1's and P2's stick, buttons 1 to 8, Start and coin, the two admin
	// buttons); the mappers translate them per side (Arcade/GTArcadeInputFold.h). The keys are the EXPECTED MAME defaults: no row has been read on the real unit yet.
	if (bArcade)
	{
		for (const FGTArcadeKey& K : GTArcadeKeys()) { if (Controller->IsInputKeyDown(K.Key)) { Raw.Set(K.Control, true); } }
	}
	// ARCADE (Press Start): a key or pad button that no control above names (the cabinet's buttons: LAlt, Z, C, 1, 2 ...). Same exclusions as GTIsStartButtonDown (Flow/GTInputLayer.h):
	// no mouse (a click is the pointer path), no analog axis, no direction (arrows, D-pad, stick and trigger keys), no Esc, Tab or the staff Back button.
	// With the cabinet profile on, the keys of the key-map table are not candidates either: each is a control of its own above (an admin button must not start a game, a stick
	// must not either), so what is left is a key the table does not know. It still starts the Wall, which keeps a cabinet with a wrong table playable.
	{
		static TArray<FKey> StartCandidates;
		if (StartCandidates.Num() == 0)
		{
			TArray<FKey> All;
			EKeys::GetAllKeys(All);
			for (const FKey& Key : All)
			{
				if (!Key.IsValid() || Key.IsMouseButton() || Key.IsTouch() || Key.IsAxis1D() || Key.IsAxis2D() || Key.IsAxis3D() || Key.IsGesture() || Key == EKeys::AnyKey) { continue; }
				if (Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::Left || Key == EKeys::Right || Key == EKeys::Escape || Key == EKeys::Tab || Key == EKeys::Gamepad_Special_Left) { continue; }
				const FString Name = Key.GetFName().ToString();
				if (Name.Contains(TEXT("DPad")) || Name.Contains(TEXT("Stick_")) || Name.Contains(TEXT("Trigger"))) { continue; }
				if (bArcade && GTArcadeKeys().ContainsByPredicate([&Key](const FGTArcadeKey& K) { return K.Key == Key; })) { continue; }
				StartCandidates.Add(Key);
			}
		}
		for (const FKey& Key : StartCandidates) { if (Controller->IsInputKeyDown(Key)) { Raw.bAnyStartKeyDown = true; break; } }
	}
	Raw.LeftX = Controller->GetInputAnalogKeyState(EKeys::Gamepad_LeftX);
	Raw.LeftY = Controller->GetInputAnalogKeyState(EKeys::Gamepad_LeftY);
	Raw.RightX = Controller->GetInputAnalogKeyState(EKeys::Gamepad_RightX);
	Raw.RightY = Controller->GetInputAnalogKeyState(EKeys::Gamepad_RightY);
	Raw.LeftTrigger = Controller->GetInputAnalogKeyState(EKeys::Gamepad_LeftTriggerAxis);
	Raw.RightTrigger = Controller->GetInputAnalogKeyState(EKeys::Gamepad_RightTriggerAxis);
	if (GTRawOverlay()) { GTRawOverlay()(Raw); }
	GTArcadeInputLogFrame(Raw);
}
