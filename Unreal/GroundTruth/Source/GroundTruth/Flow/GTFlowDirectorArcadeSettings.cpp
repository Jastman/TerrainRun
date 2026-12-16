// TERRAIN RUN ARCADE: the staff Settings screen and its Updates section, director side (Jake, 2026-12-08). The rules are plain C++ in Arcade/GTArcadeSettings.h (tested); the screen is
// UI/GTUIArcadeSettings.cpp. This file does what the rules ask for: reads the combo from the raw input, opens and closes the screen, reads and writes the two files the updater and the
// game share, and leaves when the updater has an install ready. The game never runs PowerShell: it writes Saved/arcade_update_request.json and the launcher's updater answers in
// Saved/arcade_update_state.json (Docs/GroundTruth/ARCADE_RELEASE.md, "Settings and update now").

#include "Flow/GTFlowDirector.h"

#include "Arcade/GTArcadeSettings.h"
#include "Arcade/GTArcadeStatus.h"
#include "UI/GTUILogic.h"
#include "GameFramework/PlayerController.h"
#include "Greybox/GTRawInputUnreal.h"
#include "GroundTruth.h"
#include "HAL/FileManager.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
	FString GTSavedFile(const char* Name) { return FPaths::Combine(FPaths::ProjectSavedDir(), UTF8_TO_TCHAR(Name)); }
	/** The folder that holds version.json: the packaged game's project folder is <install>\GroundTruth, so the install is one up. In a development run there is none ("dev"). */
	FString GTInstallRoot() { return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT(".."))); }
	std::string GTUtf8(const FString& S) { return std::string(TCHAR_TO_UTF8(*S)); }
}

bool AGTFlowDirector::ArcadeSettingsAllowed() const
{
	if (Settings.bFlowAutopilot || bQuitConfirmOpen) { return false; }
	if (Snapshot.Loading.bActive || Snapshot.bAttractDemo) { return false; }
	switch (Flow.GetState())
	{
	case EGTFlowState::Wall: case EGTFlowState::Choose: case EGTFlowState::Brief: case EGTFlowState::Debrief: case EGTFlowState::Recap: return true;
	default: return false;   // never during a flight: the aircraft is being flown
	}
}

bool AGTFlowDirector::ArcadePublicSettingsAllowed() const
{
	if (!ArcadeSettingsAllowed()) { return false; }
	const EGTFlowState State = Flow.GetState();
	return State == EGTFlowState::Wall || State == EGTFlowState::Choose || State == EGTFlowState::Debrief || State == EGTFlowState::Recap;   // not the Brief, not a flight
}

void AGTFlowDirector::TickArcadeSettings(const APlayerController* Controller, float RealDt)
{
	if (!GTArcadeCabinetProfileOn())
	{
		if (ArcSettings.bOpen) { CloseSettings(); }
		return;
	}
	FGTRawInput Raw;
	GTFillRawInput(Controller, Raw);
	using C = EGTControl;
	const bool bFired = Raw.bArcadeProfile && ArcSettings.Combo.Update(RealDt, Raw.IsDown(C::ArcAdminA), Raw.IsDown(C::ArcAdminB), Raw.IsDown(C::ArcP1Coin), Raw.IsDown(C::ArcP2Coin));
	if (bFired && !ArcSettings.bOpen)
	{
		if (ArcadeSettingsAllowed()) { OpenArcadeSettings(); }
		else { UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW arcade settings combo held in state %s: not allowed here, ignored"), UTF8_TO_TCHAR(GTFlowStateName(Flow.GetState()))); }
	}
	// The players' shortcut: one side's START and COIN together (Arcade/GTArcadeSettings.h FStartCoinCombo). Opens Settings with player access, or closes it again. Never in a flight, a Brief or the Versus screens.
	bool bPairFired = false;
	for (int Side = 0; Side < 2; ++Side)
	{
		const bool bStart = Raw.bArcadeProfile && Raw.IsDown(Side == 0 ? C::ArcP1Start : C::ArcP2Start);
		const bool bCoin = Raw.bArcadeProfile && Raw.IsDown(Side == 0 ? C::ArcP1Coin : C::ArcP2Coin);
		if (ArcStartCoin[Side].Update(RealDt, bStart, bCoin)) { bPairFired = true; }
	}
	if (bPairFired)
	{
		if (ArcSettings.bOpen) { CloseSettings(); return; }
		if (ArcadePublicSettingsAllowed()) { OpenArcadeSettings(false); }
		else { UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW START+COIN in state %s: Settings not offered here, ignored"), UTF8_TO_TCHAR(GTFlowStateName(Flow.GetState()))); }
	}
	if (!ArcSettings.bOpen) { return; }
	if (!ArcadeSettingsAllowed()) { UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW arcade settings closed: this screen does not allow it")); CloseSettings(); return; }
	if (ArcSettings.Tick(RealDt)) { UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW arcade settings closed after %d s without a touch"), static_cast<int32>(GTArcade::kSettingsIdleCloseSeconds)); CloseSettings(); return; }
	if (RealSeconds >= ArcSettingsPollAt) { ArcSettingsPollAt = RealSeconds + GTArcade::kSettingsPollSeconds; PollArcadeUpdateState(); }
	if (ArcSettings.ShouldLeaveForInstall())
	{
		RequestExit(TEXT("Settings: the update is ready, leaving so the launcher installs it"));
	}
}

void AGTFlowDirector::OpenArcadeSettings(bool bStaff)
{
	bSettingsOpen = true;
	bSettingsDirty = false;
	SettingsCursor = 0;
	ArcSettings.Open(bStaff);
	bArcChipFocus = false;
	ArcSettings.LocalTag.clear();
	ArcSettings.LocalUpdatedUtc.clear();
	ArcNotesKey.Empty();
	const FString VersionFile = FPaths::Combine(GTInstallRoot(), TEXT("version.json"));
	FString Text;
	if (FFileHelper::LoadFileToString(Text, *VersionFile))
	{
		ArcSettings.LocalTag = GTArcade::JsonTopString(GTUtf8(Text), "tag");
		const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*VersionFile);
		ArcSettings.LocalUpdatedUtc = GTArcade::FormatUtcIso8601(Stamp.ToUnixTimestamp());
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW arcade settings opened (%s access, state %s, version %s)"), bStaff ? TEXT("staff") : TEXT("player"), UTF8_TO_TCHAR(GTFlowStateName(Flow.GetState())), UTF8_TO_TCHAR(GTArcade::VersionLabel(ArcSettings.LocalTag).c_str()));
	ArcSettingsPollAt = RealSeconds + GTArcade::kSettingsPollSeconds;
	PollArcadeUpdateState();
}

void AGTFlowDirector::PollArcadeUpdateState()
{
	FString Text;
	if (FFileHelper::LoadFileToString(Text, *GTSavedFile(GTArcade::kUpdateStateFileName))) { ArcSettings.SetState(GTArcade::ParseUpdateState(GTUtf8(Text))); }
	{
		// The usage-stats line: the status file the stats runtime writes (state and time only, never the key).
		FString StatsText;
		const bool bHave = FFileHelper::LoadFileToString(StatsText, *GTSavedFile(GTArcade::kStatsStatusFileName));
		ArcSettings.StatsLine = GTArcade::StatsLine(bHave ? GTArcade::ParseStatsStatus(GTUtf8(StatsText)) : GTArcade::FStatsStatus());
	}
	// The notes: the file the updater names, else release_notes.md beside the installed version. Read again only when the file changed.
	FString NotesPath = UTF8_TO_TCHAR(ArcSettings.State.NotesPath.c_str());
	if (NotesPath.IsEmpty()) { NotesPath = FPaths::Combine(GTInstallRoot(), TEXT("release_notes.md")); }
	else if (FPaths::IsRelative(NotesPath)) { NotesPath = FPaths::Combine(GTInstallRoot(), NotesPath); }
	const FString Key = NotesPath + TEXT("|") + FString::Printf(TEXT("%lld"), IFileManager::Get().GetTimeStamp(*NotesPath).GetTicks());
	if (Key != ArcNotesKey)
	{
		ArcNotesKey = Key;
		FString Notes;
		if (FFileHelper::LoadFileToString(Notes, *NotesPath)) { ArcSettings.SetNotes(GTUtf8(Notes)); }
		else { ArcSettings.SetNotes("No release notes are saved on this cabinet yet."); }
	}
}

void AGTFlowDirector::WriteArcadeUpdateRequest(const char* Action)
{
	// Whole-file write through a temporary name and a rename, so the updater never reads half a request. The time is raised above the updater's last answer so a quick second press
	// can not look already handled.
	const long long Now = FDateTime::UtcNow().ToUnixTimestamp();
	const long long Unix = FMath::Max(Now, ArcSettings.State.HandledRequestUtc + 1);
	const FString File = GTSavedFile(GTArcade::kUpdateRequestFileName);
	const FString Temp = File + TEXT(".tmp");
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
	if (FFileHelper::SaveStringToFile(FString(UTF8_TO_TCHAR(GTArcade::FormatUpdateRequest(Action, Unix).c_str())), *Temp) && IFileManager::Get().Move(*File, *Temp, true, true))
	{
		ArcSettings.OnRequestWritten(Action, Unix);
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW arcade settings: update request '%s' written"), UTF8_TO_TCHAR(Action));
	}
	else { UE_LOG(LogGroundTruth, Warning, TEXT("GTFLOW arcade settings: could not write %s"), *File); }
}

void AGTFlowDirector::HandleArcadeSettingsResult(GTArcade::FSettingsController::EResult Result)
{
	using R = GTArcade::FSettingsController::EResult;
	switch (Result)
	{
	case R::Close: CloseSettings(); break;
	case R::SendCheck: WriteArcadeUpdateRequest("check"); break;
	case R::SendInstall: WriteArcadeUpdateRequest("install"); break;
	case R::ShowMore: ArcSettings.bMore = true; SettingsCursor = 0; break;
	default: break;
	}
}

void AGTFlowDirector::RunArcadeSettingsInput(const FGTFlowInput& In)
{
	HandleArcadeSettingsResult(ArcSettings.Input(In.MoveX, In.MoveY, In.bConfirm, In.bBack));
}

bool AGTFlowDirector::ArcadeChipFocusable() const
{
	if (!ArcadePublicSettingsAllowed()) { return false; }
	const EGTFlowState State = Flow.GetState();
	return State == EGTFlowState::Wall || (State == EGTFlowState::Choose && Flow.IsModeStage());   // the screens where the stick has nothing to do downwards
}

void AGTFlowDirector::FillArcadeSettingsChip(FGTUIExtras& Extras) const
{
	const bool bOn = GTArcadeCabinetProfileOn() && !Settings.bFlowAutopilot;
	Extras.bCabinetSettingsChip = bOn;
	Extras.bSettingsChipFocusable = bOn && ArcadeChipFocusable();
	Extras.bSettingsChipFocus = bOn && bArcChipFocus && Extras.bSettingsChipFocusable;
}

void AGTFlowDirector::RunArcadeSettingsChip(FGTFlowInput& In)
{
	if (!GTArcadeCabinetProfileOn() || bSettingsOpen || bQuitConfirmOpen) { bArcChipFocus = false; return; }
	if (!ArcadeChipFocusable()) { bArcChipFocus = false; return; }
	if (bArcChipFocus)
	{
		if (In.bConfirm) { OpenArcadeSettings(false); In = FGTFlowInput(); }                       // A: open (the stick's push of this frame is dropped with it)
		else if (In.MoveY > 0 || In.bBack) { bArcChipFocus = false; In = FGTFlowInput(); }          // stick up or B: give the focus back, nothing else happens
		else { In.MoveX = 0; In.MoveY = 0; }                                                          // the stick belongs to the item while it is focused
	}
	else if (In.MoveY < 0) { bArcChipFocus = true; In = FGTFlowInput(); }                            // stick down: the item takes the focus (MoveY +1 is up)
}
