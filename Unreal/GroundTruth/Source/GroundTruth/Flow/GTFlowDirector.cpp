#include "Flow/GTFlowDirector.h"

#include "Brief/GTBriefHoloActor.h"
#include "Cesium3DTileset.h"
#include "CesiumGeoreference.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GroundTruth.h"
#include "Greybox/GTFlightCueLogic.h"
#include "Greybox/GTGreyboxPawn.h"
#include "Greybox/GTRawInputUnreal.h"
#include "Greybox/GTRelayCompoundActor.h"
#include "Look/GTGlobeScene.h"
#include "Camera/CameraComponent.h"
#include "Showcase/Splat/GTSplatTargetActor.h"
#include "InputCoreTypes.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UI/GTUISubsystem.h"
#include "UI/GTUILogic.h"
#include "Components/AudioComponent.h"
#include "Flow/GTDebriefBuilder.h"

namespace
{
	constexpr double GTFDBlendSeconds = 0.9;
	constexpr double GTFDLaunchBlendSeconds = 1.6;   // Brief view -> chase view behind the aircraft

	float GTFDSpeedBar(const FGTAircraftSpec& Spec)
	{
		const double Max = Spec.IsFixedWing() ? Spec.MaxSpeedMps : Spec.MaxSpeedMps;
		return static_cast<float>(FMath::Clamp(FMath::Loge(1.0 + Max) / FMath::Loge(216.0), 0.0, 1.0));
	}

	/** Greybox values: how nimble each aircraft feels (hover and strafe, quick roll). Not a performance claim. */
	float GTFDControlBar(EGTAircraftId Id)
	{
		switch (Id)
		{
		case EGTAircraftId::Lantern: return 0.85f;
		case EGTAircraftId::Moth: return 0.95f;
		case EGTAircraftId::Halcyon: return 0.80f;
		default: return 0.55f;
		}
	}
}

AGTFlowDirector::AGTFlowDirector()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;
	SetCanBeDamaged(false);
	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
}

void AGTFlowDirector::BeginPlay()
{
	Super::BeginPlay();
	Settings = GTGreyboxReadSettings();

	// The mission list (for the aircraft cards) comes from the same file the pawn loads.
	FString JsonText;
	const FString Path = FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("missions.json"));
	if (FFileHelper::LoadFileToString(JsonText, *Path))
	{
		std::string Error;
		if (!GTListGreyboxMissions(std::string(TCHAR_TO_UTF8(*JsonText)), Listing, Error))
		{
			UE_LOG(LogGroundTruth, Error, TEXT("Flow: %s"), UTF8_TO_TCHAR(Error.c_str()));
		}
	}
	else
	{
		UE_LOG(LogGroundTruth, Error, TEXT("Flow: cannot read %s"), *Path);
	}

	// Finished aircraft, in canonical order, only those that have a mission.
	std::vector<EGTAircraftId> Finished;
	TArray<FString> Tokens;
	Settings.FinishedAircraft.ParseIntoArray(Tokens, TEXT(","), true);
	for (const EGTAircraftId Id : {EGTAircraftId::Lantern, EGTAircraftId::Petrel, EGTAircraftId::Halcyon, EGTAircraftId::Moth})
	{
		for (FString Token : Tokens)
		{
			Token.TrimStartAndEndInline();
			EGTAircraftId Parsed = EGTAircraftId::Petrel;
			if (GTAircraftFromString(TCHAR_TO_UTF8(*Token), Parsed) && Parsed == Id)
			{
				if (GTChooseMissionIdForAircraft(Listing, GTAircraftName(Id), !Settings.bPreferSynthetic).empty())
				{
					UE_LOG(LogGroundTruth, Warning, TEXT("Flow: %s is listed as finished but missions.json has no mission for it; it is not offered."), UTF8_TO_TCHAR(GTAircraftName(Id)));
				}
				else
				{
					Finished.push_back(Id);
				}
				break;
			}
		}
	}
	FGTFlowConfig Config;
	Config.WallAutoAdvanceSeconds = Settings.FlowWallAutoSeconds;
	if (Settings.bFlowShots)
	{
		Shots = MakeUnique<FGTFlowShots>();
		Shots->Begin();
	}
	if (Settings.bFlowAutopilot)
	{
		Autopilot.Config.HugHeightM = Settings.AutopilotHugM;
		Autopilot.Config.SpeedFraction = Settings.AutopilotSpeed;
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW autopilot on: scripted buttons, route follower at %.0f m above ground and %.2f x cruise%s%s"), Settings.AutopilotHugM, Settings.AutopilotSpeed,
			Settings.bFlowShots ? TEXT(", screenshots on") : TEXT(""), Settings.bFlowQuit ? TEXT(", quits at the end of the Recap") : TEXT(""));
	}
	{
		// Capture only: -GTWallSeconds=<s> makes the autopilot idle that long at the Wall before it presses (the real Wall waits for a visitor), to measure the Wall-time preload.
		double WallSeconds = 0.0;
		if (FParse::Value(FCommandLine::Get(), TEXT("GTWallSeconds="), WallSeconds) && WallSeconds > 0.5) { Autopilot.Config.WallPress = WallSeconds; }
	}
	{
		// Capture only: -GTBriefSeconds=<s> lengthens the Brief (and the autopilot's Launch press) so a run can film the whole drone loop and its restart.
		double BriefSeconds = 0.0;
		if (FParse::Value(FCommandLine::Get(), TEXT("GTBriefSeconds="), BriefSeconds) && BriefSeconds > 3.0)
		{
			Config.BriefSeconds = BriefSeconds;
			Autopilot.Config.BriefLaunchPress = BriefSeconds - 0.5;
		}
	}
	Config.bFlyAgainOnCrash = !Settings.bFlowAutopilot;   // the unattended autopilot never confirms "Fly again" (a soak test must not loop)
	Flow.Configure(Config);
	Flow.SetFinishedAircraft(Finished);
	Flow.Reset();
	bLoadGateDisabled = FParse::Param(FCommandLine::Get(), TEXT("GTNoLoadGate"));
	BeginInputScript();
	LoadBoard();
	RefreshChoices();
	Flow.FillSnapshot(Snapshot);
	// Hand the snapshot to the real UI (WS6) once. FGTUIExtras is copied once by the host, so only values that never change belong in it:
	// nothing here does (no leaderboard rows, no vector layers, the compound is not read from a tile, the ecosystem line stays off).
	// The live Drop camera altitude is therefore NOT in the extras; it is in the snapshot (Drop.AltitudeM).
	if (UWorld* World = GetWorld())
	{
		UGTUISubsystem* Ui = World->GetSubsystem<UGTUISubsystem>();
		if (Ui && !Ui->IsGalleryRunning())   // the gallery draws its own sample frames
		{
			FGTUIExtras Extras;
			Extras.bShowQuitHint = !Settings.bKiosk;
			Extras.bHideSecondaryHints = Settings.bKiosk;
			FillBoardExtras(Extras);
			Ui->ShowFlow(this, Extras, this);
			UE_LOG(LogGroundTruth, Log, TEXT("Flow: the real UI is attached (UGTUISubsystem::ShowFlow); the developer overlay is hidden unless gt.Flow.OverlayDebug is 1."));
		}
	}
	UE_LOG(LogGroundTruth, Log, TEXT("Flow: booth loop ready, %d finished aircraft (gt.Flow.Finished=%s)."), static_cast<int32>(Finished.size()), *Settings.FinishedAircraft);
}

void AGTFlowDirector::EndPlay(const EEndPlayReason::Type Reason)
{
	Preload.Clear(GetWorld());
	if (UWorld* World = GetWorld())
	{
		if (UGTUISubsystem* Ui = World->GetSubsystem<UGTUISubsystem>()) { Ui->HideUI(); }   // the snapshot source is about to go away
	}
	if (bSessionActive) { EndSession(true); }
	if (Shots && !bShotsFinished) { Shots->Finish(false, TEXT("stopped before the first session returned to the Wall")); }
	if (Compound) { Compound->Destroy(); Compound = nullptr; }
	if (BriefHolo) { BriefHolo->SetShown(false); BriefHolo->Destroy(); BriefHolo = nullptr; }
	StopAcqFeedback();
	FGTFlightAudio::Destroy(AcqWave, AcqAudio);
	if (InputScript) { GTSetRawInputOverlay(nullptr); InputScript.Reset(); }
	Super::EndPlay(Reason);
}

bool AGTFlowDirector::FindPawn()
{
	UWorld* World = GetWorld();
	APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	AGTGreyboxPawn* Found = Controller ? Cast<AGTGreyboxPawn>(Controller->GetPawn()) : nullptr;
	if (Found != Pawn.Get())
	{
		Pawn = Found;
		if (Found)
		{
			Found->SetExternalFlow(true);
			Found->SetFlightActive(false);
			// The pawn loaded a mission at BeginPlay from gt.Aircraft; make sure it is one that is offered.
			const std::vector<EGTAircraftId>& Finished = Flow.GetFinished();
			const bool bOffered = Found->HasMission() && std::find(Finished.begin(), Finished.end(), Found->GetMission()->Spec.Aircraft) != Finished.end();
			if (!bOffered && !Finished.empty())
			{
				Found->LoadMission(FString(UTF8_TO_TCHAR(GTAircraftName(Finished[static_cast<size_t>(Flow.DefaultIndex())]))), FString());
			}
			RebuildCompound();
			BuildBrief();
			RebuildBriefHolo();
			Found->SetAircraftVisible(false);
		}
	}
	return Found != nullptr;
}

FGTFlowInput AGTFlowDirector::PollInput(const APlayerController* Controller, float DeltaSeconds)
{
	(void)DeltaSeconds;
	FGTFlowInput Input;
	if (Settings.bFlowAutopilot)
	{
		// The autopilot replaces the visitor completely: buttons, or (click-through) the same pointer targets the UI reports.
		if (Settings.bClickThrough)
		{
			for (const FGTFlowAutopilot::FClickStep& Step : Autopilot.NextPointer(Flow.GetState(), Flow.GetStateSeconds(), Flow.GetSerial(), AutopilotAircraftIndex()))
			{
				// The same two functions the UI's mouse path calls.
				if (Step.bClick) { OnUIPointerClick(Step.Target); } else { OnUIPointerHover(Step.Target); }
			}
			// The acquisition sequence has no pointer target: even the click-through enters it with the mapped inputs.
			FGTFlowSnapshot AcqSnap;
			Flow.FillSnapshot(AcqSnap);
			Input.AcqPressMask = Autopilot.AcquirePresses(Flow.GetState(), Flow.GetSerial(), AcqSnap.Acquisition);
		}
		else
		{
			FGTFlowSnapshot AcqSnap;
			Flow.FillSnapshot(AcqSnap);
			Input = Autopilot.Next(Flow.GetState(), Flow.GetStateSeconds(), Flow.GetSerial(), &AcqSnap.Acquisition);
			if (Flow.GetState() == EGTFlowState::Choose) { Input.SelectIndex = AutopilotAircraftIndex(); }   // rotate through the finished aircraft, one per visit
		}
	}
	else if (Controller)
	{
		FGTRawInput Raw;
		GTFillRawInput(Controller, Raw);
		Input = InputMapper.Update(Raw);
	}
	// Pointer actions (mouse and touch through the UI, or the click-through) merge with the device edges, once.
	GTMergeFlowInput(Input, PendingPointer);
	PendingPointer = FGTFlowInput();
	ApplyChooseListInput(Input);
	return Input;
}

int AGTFlowDirector::FindPinForAircraft(int AircraftIndex) const
{
	for (size_t I = 0; I < GlobePins.size(); ++I) { if (!GlobePins[I].bLocked && GlobePins[I].AircraftIndex == AircraftIndex) { return static_cast<int>(I); } }
	return -1;
}

void AGTFlowDirector::ApplyChooseListInput(FGTFlowInput& Input)
{
	if (Flow.GetState() != EGTFlowState::Choose) { ChoosePinCursor = -1; return; }
	const int Count = static_cast<int>(GlobePins.size());
	if (Count == 0) { return; }
	if (ChoosePinCursor < 0 || ChoosePinCursor >= Count)
	{
		ChoosePinCursor = FindPinForAircraft(Flow.GetSelectedIndex());
		if (ChoosePinCursor < 0) { ChoosePinCursor = 0; }
		CursorLastMoveSeconds = RealSeconds;
	}
	// Stick or arrows: up = previous row, down = next (left and right step too, as they cycled the cards before). The controller never sees MoveX/MoveY on Choose.
	int Delta = 0;
	if (Input.MoveY != 0) { Delta = Input.MoveY > 0 ? -1 : 1; }
	else if (Input.MoveX != 0) { Delta = Input.MoveX > 0 ? 1 : -1; }
	Input.MoveX = 0;
	Input.MoveY = 0;
	int NewCursor = ChoosePinCursor;
	if (Delta != 0) { NewCursor = GTGlobePicker::StepCursor(Count, ChoosePinCursor, Delta); }
	if (Input.ChoosePin >= 0 && Input.ChoosePin < Count) { NewCursor = Input.ChoosePin; }
	else if (Input.SelectIndex >= 0)
	{
		const int ForCard = FindPinForAircraft(Input.SelectIndex);
		if (ForCard >= 0) { NewCursor = ForCard; }
	}
	Input.ChoosePin = -1;
	const bool bIdleOnLocked = GlobePins[static_cast<size_t>(NewCursor)].bLocked && RealSeconds - CursorLastMoveSeconds > 20.0;
	if (bIdleOnLocked)
	{
		// A visitor who walked away on a locked row: the globe turns back to the default aircraft's site, then the normal timer runs.
		const int Back = FindPinForAircraft(Flow.DefaultIndex());
		if (Back >= 0) { NewCursor = Back; }
	}
	if (NewCursor != ChoosePinCursor)
	{
		ChoosePinCursor = NewCursor;
		CursorLastMoveSeconds = RealSeconds;
		Input.bBrowse = true;
		if (Settings.bFlowShots || Settings.bFlowAutopilot) { UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW choose list: row %d of %d (%s)%s"), NewCursor, Count, UTF8_TO_TCHAR(GlobePins[static_cast<size_t>(NewCursor)].Label.c_str()), GlobePins[static_cast<size_t>(NewCursor)].bLocked ? TEXT(" LOCKED") : TEXT("")); }
	}
	const FGTGlobePin& Pin = GlobePins[static_cast<size_t>(ChoosePinCursor)];
	Input.SelectIndex = Pin.bLocked ? -1 : Pin.AircraftIndex;
	Input.bHoldChoose = Pin.bLocked;
	if (Pin.bLocked && Input.bConfirm)
	{
		Input.bConfirm = false;   // a locked row does nothing but shake
		LockedShakeStartSeconds = RealSeconds;
		if (Settings.bFlowShots || Settings.bFlowAutopilot) { UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW choose list: confirm on locked row %d ignored"), ChoosePinCursor); }
	}
}

void AGTFlowDirector::OnUIPointerHover(const FGTUITarget& Target) { HandleUiTarget(Target, false); }
void AGTFlowDirector::OnUIPointerClick(const FGTUITarget& Target) { HandleUiTarget(Target, true); }

void AGTFlowDirector::HandleUiTarget(const FGTUITarget& Target, bool bClick)
{
	const FGTUIActionResult Result = GTUITargetToAction(Target, bClick);
	GTMergeFlowInput(PendingPointer, Result.Input);
	LastPointerSeconds = RealSeconds;
	if (bClick && (Settings.bFlowShots || Settings.bClickThrough))
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW pointer click: target %d (index %d, direction %d) in state %s"), static_cast<int32>(Target.Kind), Target.Index, Target.Direction, UTF8_TO_TCHAR(GTFlowStateName(Flow.GetState())));
	}
	if (Result.bRequestsQuit)
	{
		// The development-mode quit hint: what Esc does, and never in kiosk mode.
		QuitGuard.bKiosk = Settings.bKiosk;
		if (QuitGuard.AllowsUiQuit()) { RequestExit(TEXT("click on the quit hint")); }
		else { UE_LOG(LogGroundTruth, Warning, TEXT("GTFLOW the quit hint was clicked in kiosk mode: ignored.")); }
	}
}

void AGTFlowDirector::RequestExit(const TCHAR* Why)
{
	if (bQuitRequested) { return; }
	bQuitRequested = true;
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW quit requested: %s (%s mode)"), Why, Settings.bKiosk ? TEXT("kiosk") : TEXT("development"));
	if (bSessionActive) { EndSession(true); }
	if (Shots && !bShotsFinished) { bShotsFinished = true; Shots->Finish(false, TEXT("quit requested")); }
	FPlatformMisc::RequestExit(false);   // the engine's orderly exit path, never a kill
}

void AGTFlowDirector::PushUiExtras(bool bKeyboardActive)
{
	// The UI shows the keyboard glyphs while the keyboard is the active device, and a subtle "Esc to quit" hint in development mode only.
	if (UWorld* World = GetWorld())
	{
		if (UGTUISubsystem* Ui = World->GetSubsystem<UGTUISubsystem>())
		{
			FGTUIExtras Extras;
			Extras.bKeyboardActive = bKeyboardActive;
			Extras.bShowQuitHint = !Settings.bKiosk;
			Extras.bHideSecondaryHints = Settings.bKiosk;
			FillBoardExtras(Extras);
			Ui->UpdateExtras(Extras);
		}
	}
}

int32 AGTFlowDirector::BoardToday()
{
	return static_cast<int32>(FDateTime::Now().GetTicks() / ETimespan::TicksPerDay);
}

int32 AGTFlowDirector::AutopilotAircraftIndex() const
{
	const int32 Count = static_cast<int32>(Snapshot.Aircraft.size());
	return Count > 1 ? AutopilotVisitsDone % Count : Flow.DefaultIndex();
}

void AGTFlowDirector::LoadBoard()
{
	FString Text;
	const FString File = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), TEXT("Leaderboard"), TEXT("leaderboard.tsv"));
	if (FFileHelper::LoadFileToString(Text, *File))
	{
		const size_t N = Board.Parse(std::string(TCHAR_TO_UTF8(*Text)));
		UE_LOG(LogGroundTruth, Log, TEXT("Flow: leaderboard loaded, %d rows (%s)."), static_cast<int32>(N), *File);
	}
}

void AGTFlowDirector::FillBoardExtras(FGTUIExtras& Extras) const
{
	// The Wall shows the best of today per aircraft, real rows only (an aircraft nobody flew today has no line).
	const int32 Today = BoardToday();
	for (int32 I = 0; I < static_cast<int32>(EGTAircraftId::Count); ++I)
	{
		const EGTAircraftId Id = static_cast<EGTAircraftId>(I);
		if (const FGTLeaderRow* Best = Board.BestFor(GTAircraftName(Id), Today))
		{
			FGTUILeaderEntry E;
			E.Aircraft = Id;
			E.Initials = Best->Initials;
			E.FlightSeconds = Best->FlightSeconds;
			E.SeenSeconds = Best->SeenSeconds;
			Extras.TodaysBest.push_back(E);
		}
	}
}

void AGTFlowDirector::RecordBoardRow()
{
	const FGTDebriefData& D = Snapshot.Debrief;
	if (bBoardRowAdded || !D.bValid || D.Outcome != EGTRunOutcome::Complete) { return; }
	bBoardRowAdded = true;
	FGTLeaderRow Row;
	Row.Aircraft = CachedSummary.AircraftId;
	Row.Initials = std::string(D.Initials, 3);
	Row.Points = D.ScorePoints;
	Row.FlightSeconds = D.FlightSeconds;
	Row.SeenSeconds = D.ExposureSeconds;
	Row.Code = Log.GetShortCode();
	Row.Day = BoardToday();
	Board.Add(Row);
	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), TEXT("Leaderboard"));
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString File = FPaths::Combine(Directory, TEXT("leaderboard.tsv"));
	if (FFileHelper::SaveStringToFile(FString(UTF8_TO_TCHAR(Board.Serialize().c_str())), *File))
	{
		UE_LOG(LogGroundTruth, Log, TEXT("Flow: leaderboard row added (%s, %d points) and saved to %s"), UTF8_TO_TCHAR(Row.Aircraft.c_str()), Row.Points, *File);
	}
	PushUiExtras(bKeyboardActiveLast);
}

void AGTFlowDirector::UpdateQuit(const APlayerController* Controller, float RealDt)
{
	QuitGuard.bKiosk = Settings.bKiosk;
	FGTRawInput Raw;
	GTFillRawInput(Controller, Raw);
	const EGTQuitReason Reason = QuitGuard.Update(RealDt, Raw);
	Snapshot.StaffExitProgress = QuitGuard.GetChordProgress();
	// Which device is active (for the UI's glyphs): any key down means the keyboard, any pad control or stick means the gamepad.
	bool bKey = false, bPad = false;
	for (size_t I = 0; I < static_cast<size_t>(EGTControl::Count); ++I)
	{
		if (!Raw.Down[I]) { continue; }
		if (I >= static_cast<size_t>(EGTControl::KeyEnter)) { bKey = true; } else { bPad = true; }
	}
	bPad = bPad || FMath::Abs(Raw.LeftX) > 0.3f || FMath::Abs(Raw.LeftY) > 0.3f || FMath::Abs(Raw.RightX) > 0.3f || Raw.RightTrigger > 0.3f || Raw.LeftTrigger > 0.3f;
	bool bKeyboardNow = bKeyboardActiveLast;
	if (bPad) { bKeyboardNow = false; }
	else if (bKey) { bKeyboardNow = true; }
	if (bKeyboardNow != bKeyboardActiveLast || !bExtrasPushed)
	{
		bKeyboardActiveLast = bKeyboardNow;
		bExtrasPushed = true;
		PushUiExtras(bKeyboardActiveLast);
	}
	if (Reason != EGTQuitReason::None)
	{
		RequestExit(Reason == EGTQuitReason::StaffChord ? TEXT("staff chord held for 2 s") : TEXT("Esc"));
	}
}

void AGTFlowDirector::ConfigureCursor(APlayerController* Controller, float RealDt)
{
	(void)RealDt;
	if (!Controller) { return; }
	if (!bCursorConfigured)
	{
		bCursorConfigured = true;
		// The mouse works in the window: the cursor is shown, free to leave the window, and the viewport does not capture or hide it.
		Controller->bEnableClickEvents = true;
		Controller->bEnableMouseOverEvents = true;
		FInputModeGameAndUI Mode;
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		Mode.SetHideCursorDuringCapture(false);
		Controller->SetInputMode(Mode);
	}
	// Development: always shown. Kiosk: shown for 5 s after the pointer last moved or acted (a touch screen or a staff member's mouse), else hidden.
	float X = 0.0f, Y = 0.0f;
	Controller->GetMousePosition(X, Y);
	if (X != LastMouseX || Y != LastMouseY) { LastMouseX = X; LastMouseY = Y; LastPointerSeconds = RealSeconds; }
	Controller->bShowMouseCursor = !Settings.bKiosk || (RealSeconds - LastPointerSeconds) < 5.0;
}

void AGTFlowDirector::BeginSession()
{
	bSessionActive = true;
	bMissionLoadedForSession = false;
	bMissionLoadFailed = false;
	bResultCaptured = false;
	bRunAborted = false;
	bPickRecorded = false;
	bColouringRecorded = false;
	bAppliedValid = false;
	CachedSummary = FGTRunSummary();
	CachedTrack = FGTTrack();
	Snapshot.Debrief = FGTDebriefData();
	bBoardRowAdded = false;
	Snapshot.ErrorText.clear();
	const uint64 Seed = FPlatformTime::Cycles64() ^ static_cast<uint64>(FDateTime::UtcNow().GetTicks());
	Log.BeginSession(Seed, "", "", true);
	Snapshot.SessionId = Log.GetSessionId();
	Snapshot.ShortCode = Log.GetShortCode();
	UE_LOG(LogGroundTruth, Log, TEXT("Flow: session %s (code %s) started."), UTF8_TO_TCHAR(Log.GetSessionId().c_str()), UTF8_TO_TCHAR(Log.GetShortCode().c_str()));
}

void AGTFlowDirector::EndSession(bool bWriteLog)
{
	StopAcqFeedback();
	if (Pawn.IsValid()) { Pawn->SetFlightActive(false); Pawn->SetAircraftVisible(false); }
	if (bWriteLog && bSessionActive && bMissionLoadedForSession)
	{
		const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), TEXT("CapabilityLog"));
		IFileManager::Get().MakeDirectory(*Directory, true);
		const FString File = FPaths::Combine(Directory, FString::Printf(TEXT("%s_%s.json"), UTF8_TO_TCHAR(Log.GetShortCode().c_str()), UTF8_TO_TCHAR(Log.GetSessionId().c_str())));
		if (FFileHelper::SaveStringToFile(FString(UTF8_TO_TCHAR(Log.ToJson().c_str())), *File))
		{
			UE_LOG(LogGroundTruth, Log, TEXT("Flow: capability log written to %s"), *File);
		}
	}
	bSessionActive = false;
}

void AGTFlowDirector::LoadMissionForSelection()
{
	bMissionLoadFailed = false;
	bMissionLoadedForSession = false;
	if (!Pawn.IsValid()) { bMissionLoadFailed = true; Snapshot.ErrorText = "No aircraft pawn."; return; }
	const EGTAircraftId Id = Flow.GetSelectedAircraft();
	if (!Pawn->LoadMission(FString(UTF8_TO_TCHAR(GTAircraftName(Id))), Settings.MissionId))
	{
		bMissionLoadFailed = true;
		Snapshot.ErrorText = std::string(TCHAR_TO_UTF8(*Pawn->GetStatusMessage()));
		return;
	}
	bMissionLoadedForSession = true;
	Pawn->SetFlightActive(false);
	Pawn->SetAircraftVisible(false);
	RebuildCompound();
	BuildBrief();
	RebuildBriefHolo();
	Log.SetMission(Pawn->GetMission()->MissionId, GTAircraftName(Id), Pawn->GetMission()->bSynthetic);
}

void AGTFlowDirector::RebuildCompound()
{
	if (Compound) { Compound->Destroy(); Compound = nullptr; }
	Structures.clear();
	if (!Pawn.IsValid() || !Pawn->HasMission() || !GetWorld()) { return; }
	const FGTGreyboxMission& M = *Pawn->GetMission();
	// Turn the compound to sit along the end of the route.
	double Heading = M.Spec.StartHeadingRadians;
	if (M.Spec.Route.size() >= 2)
	{
		const FGTRoutePoint& A = M.Spec.Route[M.Spec.Route.size() - 2];
		const FGTRoutePoint& B = M.Spec.Route.back();
		Heading = std::atan2(B.EastM - A.EastM, B.NorthM - A.NorthM);
	}
	// A mission with a captured scene takes its structures from Config/splat_targets.json, drawn to match what the scan shows, so the ghost boxes, the pick and the Debrief
	// list all describe the real site and follow the splat's own placement. No entry, or a layout that does not validate, keeps the booth's default four-part compound.
	FGTRelayLayout Layout;
	FGTLayoutPlacement Place;
	FString LayoutWhy;
	bool bFromLayout = false;
	if (AGTSplatTargetActor::LoadStructureLayout(FString(UTF8_TO_TCHAR(M.MissionId.c_str())), Layout, Place, LayoutWhy))
	{
		CompoundData = GTBuildRelayCompoundFromLayout(Layout, M.RelayEastM, M.RelayNorthM, Place, Pawn->GetGroundQuery());
		bFromLayout = CompoundData.MastIndex >= 0;
		if (bFromLayout) { UE_LOG(LogGroundTruth, Log, TEXT("Flow: %s uses its scan layout '%s' (%d structures)."), UTF8_TO_TCHAR(M.MissionId.c_str()), UTF8_TO_TCHAR(Layout.Name.c_str()), static_cast<int32>(Layout.Parts.size())); }
		else { LayoutWhy = TEXT("the layout built no pick"); }
	}
	if (!bFromLayout)
	{
		CompoundData = GTBuildRelayCompound(M.RelayEastM, M.RelayNorthM, Heading, Pawn->GetGroundQuery());
		UE_LOG(LogGroundTruth, Log, TEXT("Flow: %s keeps the default compound (%s)."), UTF8_TO_TCHAR(M.MissionId.c_str()), *LayoutWhy);
	}
	Structures = GTClassifyRelayCompound(CompoundData, Pawn->GetFloorQuery());
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Compound = GetWorld()->SpawnActor<AGTRelayCompoundActor>(AGTRelayCompoundActor::StaticClass(), FTransform::Identity, Params);
	if (Compound) { Compound->Build(CompoundData, Pawn->GetMapper()); }
	// Optional captured-scene target for this mission (Config/splat_targets.json); no entry = nothing spawned.
	AGTSplatTargetActor* Splat = AGTSplatTargetActor::SpawnForMission(GetWorld(), FString(UTF8_TO_TCHAR(M.MissionId.c_str())),
		Pawn->GetMapper().CoreToWorld(FGTVec3(CompoundData.CenterEastM, CompoundData.CenterNorthM, CompoundData.CenterGroundM)));
	// The captured scene stands in for the basic-shape look only while it is really on screen (UpdateCompoundColours draws the boxes solid, as a translucent ghost in the
	// Scan and the Debrief, or not at all). When the splat is out of range or fails to load (for example ion rejects the token) the boxes are solid again, so a missing
	// scan never leaves the site empty. Either way the compound stays as the proxies for structures, picking and the scan cue.
	bSplatShowing = false;
	if (Compound && Splat)
	{
		Splat->OnShowingChanged.AddWeakLambda(this, [this](bool bShowing) { bSplatShowing = bShowing; });
	}
	Flow.SetScanStructureCount(static_cast<int>(Structures.size()));
	Flow.SetPickedStructure(CompoundData.MastIndex);
	bAppliedValid = false;
}

void AGTFlowDirector::RefreshChoices()
{
	Snapshot.Aircraft.clear();
	for (const EGTAircraftId Id : Flow.GetFinished())
	{
		const FGTAircraftSpec& Spec = GTGetAircraftSpec(Id);
		FGTAircraftChoice Card;
		Card.Id = Id;
		Card.Name = Spec.Name;
		Card.ClassText = Spec.ClassText;
		Card.Description = Spec.Description;
		Card.bFinished = true;
		Card.bHoversAndStrafes = !Spec.IsFixedWing();
		Card.HandlingText = Spec.IsFixedWing() ? "Banks to turn. Never hovers." : "Hovers and strafes. Turns on the spot.";
		Card.SpeedBar = GTFDSpeedBar(Spec);
		Card.ControlBar = GTFDControlBar(Id);
		Card.MissionId = GTChooseMissionIdForAircraft(Listing, Spec.Name, !Settings.bPreferSynthetic);
		for (const FGTMissionListing& L : Listing)
		{
			if (L.MissionId != Card.MissionId) { continue; }
			Card.MissionName = L.Name;
			Card.TerrainText = L.TerrainText;
			Card.PlaceName = L.DisplayName;
			Card.MissionLengthM = L.RouteLengthM;
			Card.ParSeconds = L.ParSeconds;
			Card.bTerrainReady = true;
			// The compound is a placeholder built from basic shapes; the chip says the data is there, not that it is authored.
			Card.bRelayReady = L.bHasRelay;
			Card.bFacilitiesReady = L.bHasRelay;
			// No vector layers exist yet: never claim them.
			Card.bVectorLayersReady = false;
		}
		Snapshot.Aircraft.push_back(Card);
	}
	const int Default = Flow.DefaultIndex();
	if (Default >= 0 && static_cast<size_t>(Default) < Snapshot.Aircraft.size()) { Snapshot.Aircraft[static_cast<size_t>(Default)].bIsDefault = true; }

	// Globe pins, all from missions.json (a mission added there appears with no code change). Pin per MISSION SITE, not per aircraft:
	// an unlocked pin is the mission a finished aircraft flies (its card index is the ChooseCard target); a locked pin is a "candidate" mission, or the
	// first mission of an aircraft that is not finished (HALCYON), when it has no candidate of its own. Hidden missions are never listed.
	GlobePins.clear();
	GlobePinLatLon.clear();
	auto Push = [&](const FGTMissionListing& L, int AircraftIndex, bool bLocked)
	{
		if (!L.bHasOrigin) { return; }
		for (const FGTGlobePin& Have : GlobePins) { if (Have.MissionId == L.MissionId) { return; } }
		// Two sites within 30 km (a placeholder next to the real mission of the same place) would draw one on top of the other: keep the first.
		for (const std::pair<double, double>& P : GlobePinLatLon)
		{
			const double DLat = (P.first - L.OriginLatDeg) * 111.0;
			const double DLon = GTGlobe::LonDelta(L.OriginLonDeg, P.second) * 111.0 * std::cos(L.OriginLatDeg * GTGlobe::kDeg);
			if (std::hypot(DLat, DLon) < 30.0) { return; }
		}
		FGTGlobePin Pin;
		Pin.Label = !L.PinLabel.empty() ? L.PinLabel : L.DisplayName;
		Pin.AircraftName = L.AircraftId;
		Pin.MissionId = L.MissionId;
		Pin.AircraftIndex = bLocked ? -1 : AircraftIndex;
		Pin.bLocked = bLocked;
		GlobePins.push_back(Pin);
		GlobePinLatLon.emplace_back(L.OriginLatDeg, L.OriginLonDeg);
	};
	for (size_t I = 0; I < Snapshot.Aircraft.size(); ++I)
	{
		for (const FGTMissionListing& L : Listing) { if (L.MissionId == Snapshot.Aircraft[I].MissionId) { Push(L, static_cast<int>(I), false); } }
	}
	auto IsFinished = [&](const std::string& Aircraft)
	{
		for (const FGTAircraftChoice& C : Snapshot.Aircraft) { if (GTMissionDetail::EqualsNoCase(C.Name, Aircraft.c_str())) { return true; } }
		return false;
	};
	auto HasCandidate = [&](const std::string& Aircraft)
	{
		for (const FGTMissionListing& L : Listing) { if (L.Status == "candidate" && GTMissionDetail::EqualsNoCase(L.AircraftId, Aircraft.c_str())) { return true; } }
		return false;
	};
	for (const FGTMissionListing& L : Listing)
	{
		if (L.Status == "candidate" || (!IsFinished(L.AircraftId) && !HasCandidate(L.AircraftId))) { Push(L, -1, true); }
	}
}

void AGTFlowDirector::BuildBrief()
{
	FGTMissionBrief B;
	if (!Pawn.IsValid() || !Pawn->HasMission()) { Snapshot.Mission = B; return; }
	const FGTGreyboxMission& M = *Pawn->GetMission();
	B.bValid = true;
	B.MissionId = M.MissionId;
	B.DisplayName = M.DisplayName;
	B.DeveloperName = M.Name;       // logs only
	B.MissionName = M.DisplayName;  // screens that read MissionName show the visitor name
	B.Label = M.Label;
	B.Attribution = M.Attribution;
	B.ObjectiveText = "Reach the relay and scan the site.";
	B.RouteClaims = GTRouteClaims(M.RouteFacts, M.RouteClaims, Settings.bGates ? static_cast<int>(M.Spec.Gates.size()) : 0);
	B.AircraftName = GTAircraftName(M.Spec.Aircraft);
	B.bSynthetic = M.bSynthetic;
	B.ParSeconds = M.Spec.ParSeconds;
	B.RadarMaxRangeM = M.RadarMaxRangeM;
	B.bHasRadar = M.bHasRadar;
	B.Radar = {M.RadarEastM, M.RadarNorthM};
	B.Relay = {M.RelayEastM, M.RelayNorthM};
	B.Start = {M.Spec.StartEastM, M.Spec.StartNorthM};
	B.Goal = {M.Spec.GoalEastM, M.Spec.GoalNorthM};
	const FGTHeightGrid& G = M.Ground;
	B.MapMinEastM = G.OriginEastM;
	B.MapMaxEastM = G.OriginEastM + (G.Columns - 1) * G.CellSizeM;
	B.MapMinNorthM = G.OriginNorthM;
	B.MapMaxNorthM = G.OriginNorthM + (G.Rows - 1) * G.CellSizeM;
	B.bHasGeoFrame = !M.bSynthetic;
	B.FrameLatDeg = M.WorldFrame.GetLatDeg();
	B.FrameLonDeg = M.WorldFrame.GetLonDeg();
	B.FrameHeightM = M.WorldFrame.GetHeightM();
	double Length = 0.0, MinE = 1e18, MaxE = -1e18, MinN = 1e18, MaxN = -1e18;
	const std::vector<FGTRoutePoint>& Route = M.Spec.Route;
	const size_t Stride = Route.size() > 200 ? (Route.size() + 199) / 200 : 1;
	for (size_t I = 0; I < Route.size(); ++I)
	{
		if (I > 0) { Length += std::hypot(Route[I].EastM - Route[I - 1].EastM, Route[I].NorthM - Route[I - 1].NorthM); }
		MinE = std::min(MinE, Route[I].EastM); MaxE = std::max(MaxE, Route[I].EastM);
		MinN = std::min(MinN, Route[I].NorthM); MaxN = std::max(MaxN, Route[I].NorthM);
		if (I % Stride == 0 || I + 1 == Route.size()) { B.Route.push_back({Route[I].EastM, Route[I].NorthM}); }
	}
	B.RouteLengthM = M.RouteLengthM > 0.0 ? M.RouteLengthM : Length;
	B.Structures = Structures;
	if (Pawn->GetFloorQuery() && Pawn->GetGroundQuery())
	{
		std::vector<std::pair<double, double>> RouteEN;
		for (const FGTMapPoint& Pt : B.Route) { RouteEN.emplace_back(Pt.EastM, Pt.NorthM); }
		B.Coverage = GTBuildCoverageRaster(*Pawn->GetFloorQuery(), *Pawn->GetGroundQuery(), B.MapMinEastM, B.MapMaxEastM, B.MapMinNorthM, B.MapMaxNorthM, &RouteEN, 200);
		GTSmoothCoverage(B.Coverage, 3);   // minimap legibility 2026-11-12: finer grid (was 56, then 140 cells) and a mode filter, so the band reads smooth, not blocky
	}
	Snapshot.Mission = B;
	// Cameras: the Brief looks at the whole area, the Debrief at the route.
	double GroundAtCenter = 0.0;
	const double CenterE = 0.5 * (B.MapMinEastM + B.MapMaxEastM), CenterN = 0.5 * (B.MapMinNorthM + B.MapMaxNorthM);
	if (Pawn->GetGroundQuery()) { Pawn->GetGroundQuery()->GetGroundHeightM(CenterE, CenterN, GroundAtCenter); }
	MapCenter = FGTVec3(CenterE, CenterN, GroundAtCenter);
	MapExtentM = std::max(B.MapMaxEastM - B.MapMinEastM, B.MapMaxNorthM - B.MapMinNorthM);
	if (!Route.empty())
	{
		const double RouteExtent = std::max(MaxE - MinE, MaxN - MinN) * 1.4 + 200.0;
		double G2 = GroundAtCenter;
		const double RE = 0.5 * (MinE + MaxE), RN = 0.5 * (MinN + MaxN);
		if (Pawn->GetGroundQuery()) { Pawn->GetGroundQuery()->GetGroundHeightM(RE, RN, G2); }
		RouteCenterAndExtent = FGTVec3(RE, RN, G2);
		RouteExtentM = RouteExtent;
	}
}

void AGTFlowDirector::CaptureResult(bool bAborted)
{
	if (!Pawn.IsValid() || bResultCaptured) { return; }
	const FGTFlightRun& Run = Pawn->GetRun();
	CachedSummary = Run.GetSummary();
	GTApplyAcquisition(CachedSummary, Flow.GetAcquisitionResult(), Flow.AcquisitionAttempted());   // the relay award, the acquisition points and the saved track all see it
	if (bAborted && CachedSummary.Outcome == EGTRunOutcome::None) { CachedSummary.Outcome = EGTRunOutcome::TimedOut; }
	CachedTrack = Run.GetTrack();
	GTBuildDebrief(CachedSummary, CachedTrack, Structures, Snapshot.Debrief);
	if (CachedSummary.Outcome == EGTRunOutcome::Complete)
	{
		// Rank today, per aircraft, from the real leaderboard; only a completed run is ranked.
		Snapshot.Debrief.bRankKnown = true;
		Snapshot.Debrief.Rank = Board.RankIfAdded(CachedSummary.AircraftId, BoardToday(), Snapshot.Debrief.ScorePoints, Snapshot.Debrief.FlightSeconds);
	}
	if (Run.GetCrash().bCrashed)
	{
		Snapshot.Debrief.CrashAglM = Run.GetCrash().AglM;
		Snapshot.Debrief.CrashAltitudeM = Run.GetCrash().AltitudeM;
		Snapshot.Debrief.bCrashWall = Run.GetCrash().bWall;
	}
	if (Run.GetCorridor() && Run.GetCorridor()->IsValid())
	{
		const FGTCorridorStats& S = Run.GetCorridorStats();
		FGTDebriefData& D = Snapshot.Debrief;
		D.bCorridor = true;
		D.WallContacts = S.WallContacts;
		D.NearMisses = S.NearMisses;
		D.CloseHiddenSeconds = S.CloseHiddenSeconds;
		D.BestCloseStreakSeconds = S.BestStreakSeconds;
		D.ClosePoints = S.ClosePoints;
		D.MinWallClearanceM = std::isfinite(S.MinClearanceM) ? S.MinClearanceM : 0.0;
		if (bSessionActive)
		{
			Log.RecordCorridor(true, Pawn->IsWallAssistOn(), Run.GetCorridor()->GetLengthM(), S.NearMisses, S.WallContacts, D.MinWallClearanceM, S.WarningSeconds, S.CloseHiddenSeconds, S.ClosePoints);
		}
	}
	bResultCaptured = true;
}

void AGTFlowDirector::UpdateCapabilities(float DeltaSeconds)
{
	TileCountTimer += DeltaSeconds;
	if (TileCountTimer >= 1.0)
	{
		TileCountTimer = 0.0;
		int Count = 0;
		if (UWorld* World = GetWorld())
		{
			for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
			{
				USceneComponent* TilesetRoot = It->GetRootComponent();
				if (!TilesetRoot) { continue; }
				TArray<USceneComponent*> Children;
				TilesetRoot->GetChildrenComponents(false, Children);
				for (const USceneComponent* Child : Children) { if (Child && Child->IsVisible()) { ++Count; } }
			}
		}
		TilesLoadedNow = Count;
		if (bSessionActive) { Log.RecordTiles(Count); }
	}
	if (bSessionActive) { Log.Advance(DeltaSeconds); }
}

GTShots::FGTShotContext AGTFlowDirector::BuildShotContext() const
{
	const FGTGreyboxMission& M = *Pawn->GetMission();
	const FGTFlowConfig& Config = Flow.Config;
	// Every cinematic shot keeps terrain clearance (GTShots::*Shot): the mission's baked ground raster, a 25 m margin, look-ahead.
	GTShots::FGTShotContext X;
	X.MapCenter = MapCenter;
	X.MapExtentM = MapExtentM;
	X.RouteCenter = RouteCenterAndExtent;
	X.RouteExtentM = RouteExtentM;
	X.CompoundCenter = FGTVec3(CompoundData.CenterEastM, CompoundData.CenterNorthM, CompoundData.CenterGroundM);
	X.MastTopM = CompoundData.MastTopM();
	// The Scan orbits and the Acquire locks on the pick (the anchor for the default compound); the Recap keeps orbiting the anchor, which is where the scan sits.
	X.ScanCenter = CompoundData.ScanFocus();
	X.bScanCenter = true;
	X.ScanRadiusScale = CompoundData.ScanRadiusScale;
	X.ScanHeightAddM = CompoundData.ScanHeightAddM;
	X.StartHeadingRadians = M.Spec.StartHeadingRadians;
	X.ScanStartAngleRadians = ScanStartAngle;
	X.Ground = Pawn->GetGroundQuery();
	X.DropSeconds = Config.DropSeconds;
	X.ScanSeconds = Config.ScanSeconds;
	double StartGround = MapCenter.Z;
	if (X.Ground) { X.Ground->GetGroundHeightM(M.Spec.StartEastM, M.Spec.StartNorthM, StartGround); }
	X.Start = FGTVec3(M.Spec.StartEastM, M.Spec.StartNorthM, StartGround);
	if (M.bHasMapOrigin && bGlobeCenterSet)
	{
		const GTGlobe::FView View = GlobeViewNow();
		const GTGlobe::V3 Dir = GTGlobe::DirectionInAnchorEnu(GTGlobe::Unit(View.CenterLatDeg, View.CenterLonDeg), M.MapOriginLatDeg, M.MapOriginLonDeg);
		X.GlobeDirEnu = FGTVec3(Dir.X, Dir.Y, Dir.Z);
	}
	return X;
}

bool AGTFlowDirector::ComputeStatePose(FGTChaseCameraPose& OutPose) const
{
	if (!Pawn.IsValid() || !Pawn->HasMission()) { return false; }
	const FGTGreyboxMission& M = *Pawn->GetMission();
	const FGTFlowConfig& Config = Flow.Config;
	const GTShots::FGTShotContext X = BuildShotContext();
	switch (Flow.GetState())
	{
	case EGTFlowState::Wall: OutPose = GTShots::WallShot(X, WallClockSeconds); return true;
	case EGTFlowState::Choose: OutPose = GTShots::ChooseShot(X, WallClockSeconds); return true;
	case EGTFlowState::Drop: OutPose = GTShots::DropShot(X, Flow.GetStateSeconds() / Config.DropSeconds); return true;
	case EGTFlowState::Brief:
		if (IsBriefHoloBuilt())
		{
			// The hologram slab seen from the south-west, a slow sway, pushed right of centre so the mission card on the left does not cover it.
			const double Span = BriefHolo->GetFrameSpanM();
			FVector C = BriefHolo->GetFrameCentreCore();
			double Az = 4.55 + 0.16 * std::sin(ShotClockSeconds * 0.22);   // from the south, a little west: the long side of the slab faces the screen
			double El = 0.56;   // about 35 degrees above the horizon
			double Dist = Span * 2.1;   // 2026-11-13: pulled back so the whole slab sits right of the card, clear of the frame edges
			double AimRight = Span * 0.36, AimDown = Span * 0.24;
			FVector Focus;
			double Heading = 0.0;
			if (BriefHolo->GetBriefCamera(Focus, Heading))
			{
				// 2026-11-13 r7: a chase camera. It follows the drone along the route from behind and a little to the side, high enough to see the terrain and the gates,
				// and (all of it a pure function of the loop clock, so there is nothing to snap) glides back to the start while the drone is hidden at the loop restart.
				// 2026-11-18 (Jake): do not lock to the drone. The followed point is low-passed (slower in height, so terrain steps under the drone do not move the
				// camera) and so is the heading; the eye below is then lifted clear of the ground. All state resets when the state changes.
				{
					const double Dt = FMath::Clamp(static_cast<double>(BriefCamDt), 0.0, 0.1);
					if (!bBriefCamInit) { BriefCamFocus = Focus; BriefCamHeading = Heading; BriefCamLiftM = 0.0; bBriefCamInit = true; }
					const double AXY = 1.0 - std::exp(-Dt / 1.1), AZ = 1.0 - std::exp(-Dt / 2.6), AH = 1.0 - std::exp(-Dt / 1.4);
					BriefCamFocus.X += (Focus.X - BriefCamFocus.X) * AXY;
					BriefCamFocus.Y += (Focus.Y - BriefCamFocus.Y) * AXY;
					BriefCamFocus.Z += (Focus.Z - BriefCamFocus.Z) * AZ;
					double DH = std::fmod(Heading - BriefCamHeading, 2.0 * PI);
					if (DH > PI) { DH -= 2.0 * PI; } else if (DH < -PI) { DH += 2.0 * PI; }
					BriefCamHeading += DH * AH;
					Focus = BriefCamFocus;
					Heading = BriefCamHeading;
				}
				C = Focus;
				Az = Heading + PI + 0.55 + 0.10 * std::sin(ShotClockSeconds * 0.35);
				El = 0.52;
				Dist = FMath::Clamp(Span * 0.46, 420.0, 800.0);
				AimRight = Dist * 0.20;   // the drone sits right of the mission card
				AimDown = Dist * 0.05;
			}
			const FGTVec3 Target(C.X, C.Y, C.Z);
			const FGTVec3 Dir(std::cos(Az) * std::cos(El), std::sin(Az) * std::cos(El), std::sin(El));
			FGTVec3 Eye = Target + Dir * Dist;
			const FGTVec3 Fwd = (Target - Eye).GetSafeNormal(1.e-8, FGTVec3(0.0, 1.0, 0.0));
			const FGTVec3 Right = Fwd.Cross(FGTVec3::Up()).GetSafeNormal(1.e-8, FGTVec3(1.0, 0.0, 0.0));
			const FGTVec3 Aim = Target - Right * AimRight - FGTVec3(0.0, 0.0, AimDown);
			// Terrain clearance for the eye and for the line from the eye to the aim point (the baked ground raster; the rendered terrain differs by metres,
			// so a 30 m margin on the eye over a wide stencil, 15 m along the sight line). The lift rises at once and relaxes slowly, so it never snaps.
			if (const IGTGroundQuery* Ground = Pawn->GetGroundQuery())
			{
				GTShots::FGTShotClearance Clear;
				Clear.MarginM = 30.0; Clear.StencilRadiusM = 90.0;
				double Need = GTShots::RiseNeeded(*Ground, Eye, Clear);
				for (int K = 1; K <= 10; ++K)
				{
					const double T = 0.09 * K;   // up to 90 percent of the way to the aim
					const FGTVec3 Pt = Eye + (Aim - Eye) * T;
					double H = 0.0;
					if (Ground->GetGroundHeightM(Pt.X, Pt.Y, H)) { Need = std::max(Need, (H + 15.0 - Pt.Z) / (1.0 - T)); }
				}
				const double Dt = FMath::Clamp(static_cast<double>(BriefCamDt), 0.0, 0.1);
				BriefCamLiftM = std::max(Need, BriefCamLiftM + (Need - BriefCamLiftM) * (1.0 - std::exp(-Dt / 1.8)));
				Eye.Z += BriefCamLiftM;
			}
			OutPose = GTShots::LookAt(Eye, Aim, 46.0);   // 2026-11-13 r4: slab raised ~100 px so the relay window below it never overlaps
			return true;
		}
		OutPose = GTShots::BriefShot(X, ShotClockSeconds); return true;
	case EGTFlowState::Fly: return false;
	case EGTFlowState::Launch:
		// The takeoff beat: the camera eases from the Brief view to the chase view behind the aircraft (the pawn keeps its chase camera warm), then holds there for the
		// countdown, so the hand-over to Fly is the same picture. The aircraft stays on its rails until the countdown ends.
		OutPose = Pawn->GetChasePose();
		return true;
	case EGTFlowState::Acquire:
		// Over the shoulder, locked on the compound (Jake, 2026-11-13): the aircraft is frozen on its rails here, so the pose is a pure function of
		// its position and the target; the ring UI is drawn around screen centre where the target sits.
		OutPose = GTShots::AcquireShot(Pawn->GetRun().GetPositionM(), X.ScanCenter + FGTVec3(0.0, 0.0, 0.5 * X.MastTopM), AcquireHeading, Flow.GetStateSeconds(), X.Ground, GTShots::FGTShotClearance());
		return true;
	case EGTFlowState::Scan: OutPose = GTShots::ScanShot(X, Flow.GetStateSeconds() / Config.ScanSeconds); return true;
	case EGTFlowState::Debrief: OutPose = GTShots::DebriefShot(X); return true;
	case EGTFlowState::Recap: OutPose = GTShots::RecapShot(X, ShotClockSeconds); return true;
	}
	return false;
}

void AGTFlowDirector::UpdateCameras(float DeltaSeconds, bool bStateChanged)
{
	if (!Pawn.IsValid()) { return; }
	const EGTFlowState State = Flow.GetState();
	if (bStateChanged)
	{
		BlendFrom = Pawn->GetLastCameraPose();
		if (State == EGTFlowState::Acquire) { AcquireHeading = FGTVec3(BlendFrom.ForwardDir.X, BlendFrom.ForwardDir.Y, 0.0).GetSafeNormal(1.e-6, AcquireHeading); }
		BlendSeconds = 0.0;
		ShotClockSeconds = 0.0;
		const bool bAircraftVisible = (State == EGTFlowState::Brief || State == EGTFlowState::Launch || State == EGTFlowState::Fly || State == EGTFlowState::Acquire || State == EGTFlowState::Scan || State == EGTFlowState::Debrief)
			&& !(State == EGTFlowState::Debrief && Pawn->DidCrash());   // a crashed aircraft is not shown again (the impact effect played in the Fly view)
		Pawn->SetAircraftVisible(bAircraftVisible && bMissionLoadedForSession && !(State == EGTFlowState::Brief && IsBriefHoloBuilt()));   // the hologram has its own blue drone
		if (State == EGTFlowState::Scan && Pawn->HasMission())
		{
			const FGTVec3 P = Pawn->GetRun().GetPositionM();
			const FGTVec3 ScanOrbitCentre = CompoundData.ScanFocus();   // the pick of a scan layout (the anchor for the default compound): the Scan orbit starts on the line from it to the aircraft
			ScanStartAngle = std::atan2(P.Y - ScanOrbitCentre.Y, P.X - ScanOrbitCentre.X);
		}
	}
	if (bStateChanged) { bBriefCamInit = false; }
	BriefCamDt = DeltaSeconds;
	ShotClockSeconds += DeltaSeconds;
	BlendSeconds += DeltaSeconds;
	WallClockSeconds += DeltaSeconds;
	UpdateGlobeCenter(DeltaSeconds);
	FGTChaseCameraPose Target;
	if (ComputeStatePose(Target))
	{
		// Drop -> Brief hologram (2026-11-18): the dive keeps gliding into the Brief camera over the real world for as long as the hologram glide lasts.
		const double BlendLen = State == EGTFlowState::Launch ? GTFDLaunchBlendSeconds : (State == EGTFlowState::Brief && IsBriefHoloBuilt()) ? AGTBriefHoloActor::kGlideSeconds : GTFDBlendSeconds;
		const FGTChaseCameraPose Pose = BlendSeconds < BlendLen ? GTShots::BlendSafe(BlendFrom, Target, BlendSeconds / BlendLen, Pawn->GetGroundQuery(), GTShots::FGTShotClearance()) : Target;
		Pawn->SetCinematicPose(&Pose);
	}
	else
	{
		Pawn->SetCinematicPose(nullptr);
	}
}

// 2026-11-19 (terrain pass): along-route preload views. The 07:38 run (8 views in total) took World Terrain from 99.6 to 31 % and it only reached 59 % by the 45 s cap,
// while the one-view launch gate finished in 15 s. Fewer route views = faster mission load; set 0 to drop them, raise it if the first seconds of flight show low-res tiles.
static TAutoConsoleVariable<int32> CVarGTPreloadRouteViews(TEXT("gt.Flow.PreloadRouteViews"), 2, TEXT("Preload cameras along the route for the mission load gate (0 = none)."));

// 2026-11-19 (load gate): the dive views are far from where the player stands; each extra view multiplies the tiles Cesium must stream (measured: 5 views = World
// Terrain 47 % at 45 s, one view = 88 % in 6 s). 0..2 dive views; the route views are added only AFTER the gate opened (staged), see UpdateLoadGate.
static TAutoConsoleVariable<int32> CVarGTPreloadDropViews(TEXT("gt.Flow.PreloadDropViews"), 2, TEXT("Dive preload cameras for the mission load gate (0..2)."));

static TAutoConsoleVariable<int32> CVarGTWallDiveViews(TEXT("gt.Flow.WallDiveViews"), 2, TEXT("Early-dive poses (orbit over the mission) added to the Wall preload, 0..2."));
static TAutoConsoleVariable<int32> CVarGTWallPreload(TEXT("gt.Flow.WallPreload"), 1, TEXT("1 = start the mission-area terrain preload at the Wall (the mission is already known), so tiles are resident by the Drop/Brief."));

void AGTFlowDirector::BuildPreloadViews(TArray<FCesiumCamera>& Out, bool bRoute) const
{
	Out.Reset();
	if (!Pawn.IsValid() || !Pawn->HasMission()) { return; }
	const FGTGreyboxMission& M = *Pawn->GetMission();
	const FGTGeoMapper& Mapper = Pawn->GetMapper();
	const GTShots::FGTShotContext X = BuildShotContext();
	auto AddPose = [&](const FGTChaseCameraPose& P)
	{
		FVector L;
		FQuat R;
		if (P.bTangentFrame) { Mapper.TangentFrameToWorld(P.PositionM, P.ForwardDir, P.UpDir, L, R); }
		else { Mapper.CoreFrameToWorld(P.PositionM, P.ForwardDir, P.UpDir, L, R); }
		Out.Add(FGTWorldPreload::MakeCamera(L, R, FMath::Max(P.FovDegrees, 75.0)));
	};
	// The dive: from orbit to the start, the same poses the Drop flies. Two views, not five (2026-11-19, Jake: the mission load takes too long; with
	// 8 views Cesium World Terrain went 93 -> 13 % and then crept 1 % per s to the 45 s cap). The middle and the end of the dive keep its tiles resident.
	{
		const int32 NDrop = FMath::Clamp(CVarGTPreloadDropViews.GetValueOnGameThread(), 0, 2);
		const double DropT[2] = { 1.0, 0.6 };   // the end of the dive first
		for (int32 I = 0; I < NDrop; ++I) { AddPose(GTShots::DropShot(X, DropT[I])); }
	}
	// Wall only (2026-11-19): the Drop starts at orbit height straight over the mission, a view the Wall never had (the Wall looks at another pin), and the gate then spent
	// its 30 s streaming that hemisphere. gt.Flow.WallDiveViews = how many early-dive poses (T 0.0, 0.3) the Wall preload adds so they are resident before the press.
	if (bPreloadForWall)
	{
		const double WallT[2] = { 0.0, 0.3 };
		for (int32 I = 0; I < FMath::Clamp(CVarGTWallDiveViews.GetValueOnGameThread(), 0, 2); ++I) { AddPose(GTShots::DropShot(X, WallT[I])); }
	}
	// The start, seen from behind the aircraft (the Launch view and the first seconds of flight).
	AddPose(Pawn->GetChasePose());
	// The Brief camera (2026-11-19): the hologram terrain copy is hidden through the Drop and the swap needs it loaded where the Brief looks, so the Brief pose is a
	// preload view too (the same chase pose as ComputeStatePose, without the terrain lift: a small margin on the eye instead).
	if (IsBriefHoloBuilt())
	{
		FVector Focus;
		double Heading = 0.0;
		if (BriefHolo->GetBriefCamera(Focus, Heading))
		{
			const double Dist = FMath::Clamp(BriefHolo->GetFrameSpanM() * 0.46, 420.0, 800.0);
			const double Az = Heading + PI + 0.55, El = 0.52;
			const FGTVec3 Target(Focus.X, Focus.Y, Focus.Z);
			FGTVec3 Eye = Target + FGTVec3(std::cos(Az) * std::cos(El), std::sin(Az) * std::cos(El), std::sin(El)) * Dist;
			Eye.Z += 30.0;
			AddPose(GTShots::LookAt(Eye, Target, 46.0));
		}
	}
	// The route: a camera every few hundred metres, 140 m over the ground, looking along the route and a little down, so the terrain and buildings ahead are resident.
	const std::vector<FGTRoutePoint>& Route = M.Spec.Route;
	const int32 MaxRouteViews = FMath::Clamp(CVarGTPreloadRouteViews.GetValueOnGameThread(), 0, 12);
	if (bRoute && Route.size() >= 2 && X.Ground && MaxRouteViews > 0)
	{
		int32 RouteViews = 0;
		double Total = 0.0;
		for (size_t I = 1; I < Route.size(); ++I) { Total += std::hypot(Route[I].EastM - Route[I - 1].EastM, Route[I].NorthM - Route[I - 1].NorthM); }
		const double Step = std::max(450.0, Total / double(MaxRouteViews));
		double Since = Step;   // a view at the first point too
		for (size_t I = 0; I + 1 < Route.size(); ++I)
		{
			const double Seg = std::hypot(Route[I + 1].EastM - Route[I].EastM, Route[I + 1].NorthM - Route[I].NorthM);
			Since += Seg;
			if (Since < Step) { continue; }
			Since = 0.0;
			double Ground = 0.0;
			if (!X.Ground->GetGroundHeightM(Route[I].EastM, Route[I].NorthM, Ground)) { continue; }
			const FGTVec3 Forward = FGTVec3(Route[I + 1].EastM - Route[I].EastM, Route[I + 1].NorthM - Route[I].NorthM, 0.0).GetSafeNormal(1.e-8, FGTVec3(0.0, 1.0, 0.0)) + FGTVec3(0.0, 0.0, -0.25);
			FVector L;
			FQuat R;
			Mapper.CoreFrameToWorld(FGTVec3(Route[I].EastM, Route[I].NorthM, Ground + 140.0), Forward.GetSafeNormal(1.e-8, FGTVec3(0.0, 1.0, 0.0)), FGTVec3::Up(), L, R);
			Out.Add(FGTWorldPreload::MakeCamera(L, R, 90.0));
			if (++RouteViews >= MaxRouteViews || Out.Num() >= 16) { break; }
		}
	}
}

void AGTFlowDirector::BeginLoadGate(EGTLoadReason Reason)
{
	if (bLoadGateDisabled) { return; }
	LoadGate.Begin(Reason);
	LoadRevealSeconds = -1.0;
	if (Reason == EGTLoadReason::Mission)
	{
		TArray<FCesiumCamera> Views;
		BuildPreloadViews(Views, false);   // staged: the route views follow once the gate opened
		Preload.SetViews(GetWorld(), Views);
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW load gate: mission, %d preload view(s)"), Views.Num());
	}
	else
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW load gate: launch"));
	}
}

void AGTFlowDirector::UpdateLoadGate(float RealDt, const FGTFlowEvents& Events)
{
	UWorld* World = GetWorld();
	if (!World || bLoadGateDisabled) { return; }
	if (!bLaunchGateStarted) { bLaunchGateStarted = true; BeginLoadGate(EGTLoadReason::Launch); }
	if (Events.bLoadMission && !bMissionLoadFailed) { BeginLoadGate(EGTLoadReason::Mission); }
	const EGTFlowState State = Flow.GetState();
	if (LoadGate.IsActive())
	{
		const float Step = FMath::Clamp(RealDt, 0.0f, 1.0f);   // real time, so a slow frame while tiles stream does not slow the bar or the timeout
		if (!LoadGate.IsReady())
		{
			// The mission gate also waits for the mission and the Brief hologram (both are built synchronously at the load, so they are in once the load did not fail).
			const bool bSupport = LoadGate.GetReason() == EGTLoadReason::Launch || bMissionLoadedForSession || bMissionLoadFailed;
			if (LoadGate.Tick(Step, FGTWorldPreload::Sample(World, bSupport)))
			{
				LoadRevealSeconds = 0.0;
				if (LoadGate.GetReason() == EGTLoadReason::Mission && Preload.HasViews())
				{
					TArray<FCesiumCamera> All;
					BuildPreloadViews(All, true);   // stage 2: along-route views stream in the background while the player flies
					Preload.SetViews(World, All);
					UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW preload stage 2: %d view(s)"), All.Num());
				}
				UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW load gate ready after %.1f s%s (tiles %.1f%%)"), LoadGate.ElapsedSeconds(), LoadGate.TimedOut() ? TEXT(" (TIMED OUT: continuing with what is loaded)") : LoadGate.Stalled() ? TEXT(" (STALLED: released)") : TEXT(""), LoadGate.BestProgress());
			}
		}
		else
		{
			LoadRevealSeconds += Step;
			if (LoadRevealSeconds >= GTLoadRevealSeconds) { LoadGate.End(); LoadRevealSeconds = -1.0; }
		}
	}
	// The virtual views stay for the whole mission (the flight streams along the route) and go when the booth is back at the Wall.
	if (Preload.HasViews() && (State == EGTFlowState::Choose || State == EGTFlowState::Recap)) { Preload.Clear(World); }
	// 2026-11-19 (warm earlier): the mission is known at the Wall (the pawn loaded it at BeginPlay; the booth offers one aircraft), and the Wall can idle for
	// minutes. Cesium streams the mission-area terrain behind the globe (same World Terrain tileset, extra virtual cameras only, nothing is un-hidden or added), so
	// by the Drop the mission gate finds most of it resident. The views are the stage-1 set (dive end + start + Brief); the mission gate replaces them with the same.
	if (State == EGTFlowState::Wall && !LoadGate.IsActive() && !Preload.HasViews() && CVarGTWallPreload.GetValueOnGameThread() != 0 && Pawn.IsValid() && Pawn->HasMission() && !bMissionLoadFailed)
	{
		TArray<FCesiumCamera> Views;
		bPreloadForWall = true;
		BuildPreloadViews(Views, false);
		bPreloadForWall = false;
		if (Views.Num() > 0)
		{
			Preload.SetViews(World, Views);
			UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW preload at the Wall: %d view(s) for mission %s"), Views.Num(), UTF8_TO_TCHAR(Pawn->GetMission()->MissionId.c_str()));
		}
	}
	else if (State == EGTFlowState::Wall && Preload.HasViews() && CVarGTWallPreload.GetValueOnGameThread() == 0) { Preload.Clear(World); }
}

void AGTFlowDirector::FillLoading()
{
	FGTLoadingState& L = Snapshot.Loading;
	L = FGTLoadingState();
	if (!LoadGate.IsActive()) { return; }
	L.bActive = true;
	L.bLaunch = LoadGate.GetReason() == EGTLoadReason::Launch;
	L.Progress = LoadGate.Progress();
	L.Stage = static_cast<int>(LoadGate.GetStage());
	L.ElapsedSeconds = LoadGate.ElapsedSeconds();
	L.RevealSeconds = LoadRevealSeconds;
	L.bTimedOut = LoadGate.TimedOut();
	if (!L.bLaunch) { L.MissionName = Snapshot.Mission.MissionName; }
}

GTGlobe::FView AGTFlowDirector::GlobeViewNow() const
{
	GTGlobe::FView V;
	V.CenterLatDeg = GlobeLatDeg;
	V.CenterLonDeg = GlobeLonDeg + 1.5 * std::sin(WallClockSeconds * 0.23);   // a slow idle drift so the globe is alive; pins use the same view
	V.DistanceM = GTShots::GlobeDistanceM(WallClockSeconds);
	V.FovDegrees = GTShots::kGlobeFovDegrees;
	return V;
}

void AGTFlowDirector::UpdateGlobeCenter(float DeltaSeconds)
{
	// On Choose the view glides to the highlighted row, locked or not (shortest great circle, slow ease). Later states hold the selected unlocked pin;
	// before any selection it sits on the loaded mission.
	double TargetLat = GlobeSpin.LatDeg(), TargetLon = GlobeSpin.LonDeg();
	bool bHaveTarget = false;
	if (Flow.GetState() == EGTFlowState::Choose && ChoosePinCursor >= 0 && ChoosePinCursor < static_cast<int>(GlobePinLatLon.size()))
	{
		TargetLat = GlobePinLatLon[static_cast<size_t>(ChoosePinCursor)].first;
		TargetLon = GlobePinLatLon[static_cast<size_t>(ChoosePinCursor)].second;
		bHaveTarget = true;
	}
	for (size_t I = 0; I < GlobePins.size() && !bHaveTarget; ++I)
	{
		if (!GlobePins[I].bLocked && GlobePins[I].AircraftIndex == Flow.GetSelectedIndex()) { TargetLat = GlobePinLatLon[I].first; TargetLon = GlobePinLatLon[I].second; bHaveTarget = true; }
	}
	if (!bHaveTarget && !bGlobeCenterSet && Pawn.IsValid() && Pawn->HasMission() && Pawn->GetMission()->bHasMapOrigin)
	{
		TargetLat = Pawn->GetMission()->MapOriginLatDeg; TargetLon = Pawn->GetMission()->MapOriginLonDeg; bHaveTarget = true;
	}
	if (!bHaveTarget) { return; }
	if (!bGlobeCenterSet) { GlobeSpin.Snap(TargetLat, TargetLon); bGlobeCenterSet = true; }
	else { GlobeSpin.Step(TargetLat, TargetLon, static_cast<double>(DeltaSeconds)); }
	GlobeLatDeg = GlobeSpin.LatDeg();
	GlobeLonDeg = GlobeSpin.LonDeg();
}

void AGTFlowDirector::FillGlobePins()
{
	Snapshot.Globe.Pins = GlobePins;
	Snapshot.Globe.CursorPin = Flow.GetState() == EGTFlowState::Choose ? ChoosePinCursor : -1;
	const double ShakeAge = RealSeconds - LockedShakeStartSeconds;
	Snapshot.Globe.LockedShakeAgeSeconds = ShakeAge >= 0.0 && ShakeAge < 0.5 ? ShakeAge : -1.0;
	if (Pawn.IsValid()) { Snapshot.Globe.AltitudeM = Pawn->GetCameraAltitudeM(); }
	if (!bGlobeCenterSet) { return; }
	// Pins are projected through the camera that is actually rendering this frame (the pawn's camera component, after its own tick) and the real
	// Cesium georeference, so they stay locked to their lat/lon on the ellipsoid through spin, zoom, drift and the blend into the view. The old
	// idealised spherical view used the director's NEW target pose, one frame ahead of the pawn (pawn ticks pre-physics, director post-physics).
	UCameraComponent* Cam = Pawn.IsValid() ? Pawn->GetCameraComponent() : nullptr;
	UWorld* World = GetWorld();
	if (!Georeference.IsValid() && World) { Georeference = ACesiumGeoreference::GetDefaultGeoreference(World); }
	ACesiumGeoreference* Geo = Georeference.Get();
	if (Cam && Geo)
	{
		const FTransform GeoXf = Geo->GetActorTransform();
		const FVector Eye = Cam->GetComponentLocation();
		const FQuat Rot = Cam->GetComponentQuat();
		const double Fov = FMath::Clamp(static_cast<double>(Cam->FieldOfView), 5.0, 170.0);
		const double Tn = std::tan(0.5 * Fov * GTGlobe::kDeg);
		const double Aspect = Cam->bConstrainAspectRatio && Cam->AspectRatio > 0.1f ? static_cast<double>(Cam->AspectRatio) : 16.0 / 9.0;
		for (size_t I = 0; I < Snapshot.Globe.Pins.size(); ++I)
		{
			const double Lat = GlobePinLatLon[I].first, Lon = GlobePinLatLon[I].second;
			const FVector P0 = GeoXf.TransformPosition(Geo->TransformLongitudeLatitudeHeightPositionToUnreal(FVector(Lon, Lat, 0.0)));
			const FVector P1 = GeoXf.TransformPosition(Geo->TransformLongitudeLatitudeHeightPositionToUnreal(FVector(Lon, Lat, 1000.0)));
			const FVector Normal = (P1 - P0).GetSafeNormal();
			const FVector ToEye = (Eye - P0).GetSafeNormal();
			const double Dot = FVector::DotProduct(Normal, ToEye);   // 1 at the sub-camera point, 0 on the limb, < 0 on the far side
			const FVector D = Rot.UnrotateVector(P0 - Eye);          // camera space: X forward, Y right, Z up
			FGTGlobePin& Pin = Snapshot.Globe.Pins[I];
			Pin.Facing = static_cast<float>(Dot * 0.75);              // about the old scale (0 at the limb, ~0.7 at the centre)
			if (D.X > 1.0)
			{
				const double Nx = (D.Y / D.X) / Tn, Ny = (D.Z / D.X) * Aspect / Tn;
				Pin.X = static_cast<float>(0.5 + 0.5 * Nx);
				Pin.Y = static_cast<float>(0.5 - 0.5 * Ny);
				Pin.bVisible = Dot > 0.04 && Pin.X > 0.0f && Pin.X < 1.0f && Pin.Y > 0.0f && Pin.Y < 1.0f;
			}
			else { Pin.bVisible = false; }
		}
		return;
	}
	const GTGlobe::FView View = GlobeViewNow();
	for (size_t I = 0; I < Snapshot.Globe.Pins.size(); ++I)
	{
		const GTGlobe::FScreenPin Sp = GTGlobe::Project(View, GlobePinLatLon[I].first, GlobePinLatLon[I].second);
		FGTGlobePin& Pin = Snapshot.Globe.Pins[I];
		Pin.X = static_cast<float>(Sp.X);
		Pin.Y = static_cast<float>(Sp.Y);
		Pin.Facing = static_cast<float>(Sp.Facing);
		Pin.bVisible = Sp.bOnScreen && Sp.Facing > 0.03;
	}
}

void AGTFlowDirector::UpdateGlobeScene()
{
	if (!Pawn.IsValid() || !Pawn->HasMission()) { return; }
	UWorld* World = GetWorld();
	if (!World) { return; }
	if (!bGlobeSetupTried)
	{
		bGlobeSetupTried = true;
		if (FParse::Param(FCommandLine::Get(), TEXT("GTNoGlobe"))) { return; }
		GlobeScene = World->SpawnActor<AGTGlobeSceneActor>();
		if (GlobeScene && !GlobeScene->Setup()) { GlobeScene->Destroy(); GlobeScene = nullptr; }
	}
	if (!GlobeScene) { return; }
	UCameraComponent* Camera = Pawn->GetCameraComponent();
	const double AltitudeM = Pawn->GetCameraAltitudeM();
	const EGTFlowState State = Flow.GetState();
	const bool bShowsGlobe = (State == EGTFlowState::Choose || State == EGTFlowState::Drop || AltitudeM > 30000.0);
	if (bShowsGlobe && Camera) { GlobeScene->Apply(AltitudeM, Camera->GetComponentLocation(), Camera, Preload.HasViews() || (LoadGate.IsActive() && !LoadGate.IsReady())); }   // terrain keeps the map SSE while a preload runs (it loaded 2x slower at the globe's SSE 4)
	else { GlobeScene->Release(Camera); }
}

void AGTFlowDirector::UpdateFloorVisibility()
{
	// The radar-floor mesh is a translucent sheet over the whole map. Left on, it also showed as a faint straight band across the Wall and
	// a diagonal one in the Fly pictures (2026-11-09). It is explained and toggled on the Brief; the rest of the loop hides it.
	UWorld* World = GetWorld();
	if (!World) { return; }
	if (FloorActors.Num() == 0 && RealSeconds - FloorSearchSeconds > 1.0)
	{
		FloorSearchSeconds = RealSeconds;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->ActorHasTag(FName(TEXT("gt:floor")))) { FloorActors.Add(*It); }
		}
		FloorShown = -1;
	}
	if (FloorActors.Num() == 0) { return; }
	const EGTFlowState State = Flow.GetState();
	const bool bToggleOn = Snapshot.Mission.bValid ? Snapshot.Mission.bRadarFloorVisible : true;
	const bool bWant = bMissionLoadedForSession && bToggleOn && ((State == EGTFlowState::Brief && !IsBriefHoloBuilt()) || (Settings.bFloorInFlight && State == EGTFlowState::Fly));   // the hologram draws its own coverage
	const int32 Want = bWant ? 1 : 0;
	if (Want == FloorShown) { return; }
	FloorShown = Want;
	for (const TWeakObjectPtr<AActor>& Actor : FloorActors)
	{
		if (AActor* A = Actor.Get()) { A->SetActorHiddenInGame(!bWant); }
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW radar floor mesh %s (%d actor(s), state %s)"), bWant ? TEXT("shown") : TEXT("hidden"), FloorActors.Num(), UTF8_TO_TCHAR(GTFlowStateName(State)));
}

// 2026-11-19 (Jake): the Brief is a 2D card over the dimmed real world; the hologram dive is parked (code kept). 1 = build and use the hologram.
static TAutoConsoleVariable<int32> CVarGTBriefHolo(TEXT("gt.Flow.BriefHolo"), 0, TEXT("1 = Brief shows the 3D hologram (parked); 0 = 2D Brief card over the dimmed world (booth loop)."));

bool AGTFlowDirector::IsBriefHoloBuilt() const
{
	return BriefHolo && BriefHolo->IsBuilt();
}

void AGTFlowDirector::RebuildBriefHolo()
{
	UWorld* World = GetWorld();
	if (BriefHolo) { BriefHolo->SetShown(false); BriefHolo->Destroy(); BriefHolo = nullptr; }
	if (CVarGTBriefHolo.GetValueOnGameThread() == 0) { return; }
	if (!World || !Pawn.IsValid() || !Pawn->HasMission() || !Snapshot.Mission.bValid || !Pawn->GetGroundQuery()) { return; }
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AGTBriefHoloActor* Holo = World->SpawnActor<AGTBriefHoloActor>(AGTBriefHoloActor::StaticClass(), FTransform::Identity, Params);
	if (!Holo) { return; }
	if (!Holo->Build(Snapshot.Mission, Pawn->GetMission()->Spec.Gates, Pawn->GetMapper(), *Pawn->GetGroundQuery()))
	{
		Holo->Destroy();
		return;
	}
	BriefHolo = Holo;
}

void AGTFlowDirector::UpdateBriefHolo()
{
	if (!IsBriefHoloBuilt()) { return; }
	const EGTFlowState State = Flow.GetState();
	const bool bShow = bMissionLoadedForSession && State == EGTFlowState::Brief;
	// No prewarm during the Drop (2026-11-18): un-hiding the holo terrain during the dive drew it as pale flat quads from orbit down to the mission (the
	// "white flash"), and it bought nothing: the holo terrain is no further loaded at the Brief with the prewarm (19%) than without (18%). It is shown at the Brief only.
	BriefHolo->SetPrewarm(bMissionLoadedForSession && State == EGTFlowState::Brief);
	BriefHolo->SetCoverageVisible(Snapshot.Mission.bValid ? Snapshot.Mission.bRadarFloorVisible : true);
	BriefHolo->SetShown(bShow);
}

void AGTFlowDirector::UpdateCompoundColours(float DeltaSeconds)
{
	(void)DeltaSeconds;
	if (!Compound || Structures.empty()) { return; }
	EGTLens Lens = Flow.GetState() == EGTFlowState::Brief || Flow.GetState() == EGTFlowState::Fly || Flow.GetState() == EGTFlowState::Acquire ? Snapshot.Mission.Lens : EGTLens::Exposure;
	const bool bScan = Flow.GetState() == EGTFlowState::Scan;
	// While the captured scene is on screen the boxes are a translucent ghost in the Scan and the Debrief (the lens colours, the pick and the component cue sit on it), hidden in every
	// other state, and solid whenever no scene shows. Every change re-applies the colours, so the ghost always wears the current ones.
	const EGTBodyMode Mode = !bSplatShowing ? EGTBodyMode::Solid : (bScan || Flow.GetState() == EGTFlowState::Debrief) ? EGTBodyMode::Ghost : EGTBodyMode::Hidden;
	const bool bModeChanged = Compound->SetBodyMode(Mode);
	if (bModeChanged)
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTSPLAT placeholder boxes %s (scan %s)"), Mode == EGTBodyMode::Solid ? TEXT("solid") : Mode == EGTBodyMode::Ghost ? TEXT("ghost") : TEXT("hidden"), bSplatShowing ? TEXT("showing") : TEXT("not showing"));
	}
	if (bAppliedValid && Lens != AppliedLens && bSessionActive) { Log.RecordPlaceholderLensChange(); }
	// Leaving the Scan restyles once: the last Scan frame (dim mast, amber component, the pick mid-pulse) would otherwise stay on the boxes through the Debrief.
	const bool bLeftScan = bLastApplyWasScan && !bScan;
	if (!bAppliedValid || Lens != AppliedLens || bScan || bLeftScan || bModeChanged)
	{
		const float Pulse = bScan ? 0.5f + 0.5f * FMath::Sin(static_cast<float>(ShotClockSeconds) * 6.0f) : 0.0f;
		Compound->ApplyLens(Lens, Structures, bScan && Snapshot.Scan.bPicked ? Snapshot.Scan.PickedIndex : -1, Pulse, bScan ? Snapshot.Scan.ComponentIndex : -1);
		AppliedLens = Lens;
		bLastApplyWasScan = bScan;
		bAppliedValid = true;
		if (bSessionActive && !bColouringRecorded) { Log.RecordPlaceholderColouring(static_cast<int>(Structures.size())); bColouringRecorded = true; }
	}
	if (bScan && Snapshot.Scan.bPicked && !bPickRecorded && bSessionActive) { Log.RecordPlaceholderPick(); bPickRecorded = true; }
}

void AGTFlowDirector::FillLive()
{
	FGTLiveFlight& L = Snapshot.Live;
	const bool bRunning = Snapshot.Live.bClockRunning;
	if (!Pawn.IsValid() || !Pawn->HasMission()) { return; }
	const FGTFlightRun& R = Pawn->GetRun();
	const FGTGreyboxMission& M = *Pawn->GetMission();
	L.bClockRunning = bRunning;
	L.ClockSeconds = R.GetElapsedSeconds();
	L.ParSeconds = M.Spec.ParSeconds;
	L.SpeedMps = R.GetSpeedMps();
	L.SpeedFraction = R.GetSpeedFraction();
	L.AltitudeM = R.GetAltitudeM();
	double Agl = 0.0;
	L.bAglKnown = R.GetAglM(Agl);
	L.AglM = Agl;
	const FGTRadarSample& Radar = R.GetRadar();
	L.bFloorKnown = Radar.bFloorKnown;
	L.bSeen = Radar.bSeen;
	L.HiddenMarginM = Radar.HiddenMarginM;
	const FGTExposureTracker& E = R.GetExposure();
	L.ExposureSeconds = E.ExposureSeconds;
	if (bRunning && Radar.bSeen)
	{
		// QA diagnostic (HALCYON lock hunt 2026-11-17): where and how high the radar sees the aircraft, at most 4 lines a second of flight clock.
		static double LastSeenLog = -10.0;
		if (R.GetElapsedSeconds() - LastSeenLog > 0.25 || R.GetElapsedSeconds() < LastSeenLog)
		{
			LastSeenLog = R.GetElapsedSeconds();
			UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW SEEN t=%.1f agl=%.0f margin=%.0f speed=%.0f togoal=%.0f lock=%.2f"), R.GetElapsedSeconds(), L.AglM, Radar.HiddenMarginM, L.SpeedMps, R.GetDistanceToGoalM(), E.LockTimerSeconds);
		}
	}
	L.LockTimerSeconds = E.LockTimerSeconds;
	L.LockSeconds = E.Config.LockSeconds;
	L.LockFraction = E.GetLockFraction();
	L.DistanceToGoalM = R.GetDistanceToGoalM();
	L.ContactCount = R.GetContacts();
	L.bAssistOn = Pawn->IsAssistOn();
	L.AssistMode = GTAssistModeName(R.GetAssistMode());
	{
		const FGTGateTracker& G = R.GetGateTracker();
		L.bGates = G.HasGates();
		L.GatesTotal = G.GetTotal();
		L.GatesPassed = G.Passed;
		L.GatesMissed = G.Missed;
		L.GateStreak = G.Streak;
		L.GateMultiplier = G.GetCurrentMultiplier();
		FGTGateEvent Event;
		if (G.GetLastEvent(Event))
		{
			L.LastGateEvent = Event.bPassed ? 1 : -1;
			L.LastGateEventAgeSeconds = std::max(0.0, R.GetElapsedSeconds() - Event.TimeSeconds);
			L.LastGatePoints = Event.Points;
			L.bLastGateBullseye = Event.bBullseye;
		}
		else { L.LastGateEvent = 0; L.LastGateEventAgeSeconds = 0.0; L.LastGatePoints = 0; L.bLastGateBullseye = false; }
		const int Next = G.GetNextOpen();
		L.NextGateDistanceM = Next >= 0 && static_cast<size_t>(Next) < R.GetGates().size() ? (R.GetGates()[static_cast<size_t>(Next)].CentreM - R.GetPositionM()).Size() : 0.0;
		// Where the next gate's centre is on the screen (the chase camera looks down, so the ring is often above the frame): the HUD draws an edge marker.
		L.bNextGateMarker = false; L.NextGateNdcX = 0.0; L.NextGateNdcY = 0.0;
		if (Next >= 0 && static_cast<size_t>(Next) < R.GetGates().size())
		{
			const FGTChaseCameraPose& Cam = Pawn->GetLastCameraPose();
			const FGTVec3 Rel = R.GetGates()[static_cast<size_t>(Next)].CentreM - Cam.PositionM;
			const FGTVec3& F = Cam.ForwardDir;
			const FGTVec3& U = Cam.UpDir;
			// UpDir is only a hint (not perpendicular to Forward): build the real camera basis, or a pitched-down camera misplaces the ring.
			FGTVec3 Right(F.Y * U.Z - F.Z * U.Y, F.Z * U.X - F.X * U.Z, F.X * U.Y - F.Y * U.X);
			const double RightLen = std::sqrt(Right.X * Right.X + Right.Y * Right.Y + Right.Z * Right.Z);
			if (RightLen > 1.0e-6) { Right = FGTVec3(Right.X / RightLen, Right.Y / RightLen, Right.Z / RightLen); }
			const FGTVec3 TrueUp(Right.Y * F.Z - Right.Z * F.Y, Right.Z * F.X - Right.X * F.Z, Right.X * F.Y - Right.Y * F.X);
			const double Depth = Rel.X * F.X + Rel.Y * F.Y + Rel.Z * F.Z;
			const double Side = Rel.X * Right.X + Rel.Y * Right.Y + Rel.Z * Right.Z;
			const double Up = Rel.X * TrueUp.X + Rel.Y * TrueUp.Y + Rel.Z * TrueUp.Z;
			const double TanH = std::tan(0.5 * Cam.FovDegrees * 3.14159265358979 / 180.0);
			if (Depth <= 1.0)
			{
				L.NextGateNdcX = Side >= 0.0 ? 2.0 : -2.0; L.NextGateNdcY = Up >= 0.0 ? 0.6 : -0.6; L.bNextGateMarker = true;
			}
			else
			{
				L.NextGateNdcX = (Side / Depth) / TanH;
				L.NextGateNdcY = (Up / Depth) / (TanH * (9.0 / 16.0));
				// Marker when the centre is near the edge OR when the ring (its radius, plus a margin) would be cropped by the frame.
				const double RadiusNdcX = (R.GetGates()[static_cast<size_t>(Next)].RadiusM / Depth) / TanH;
				const double RadiusNdcY = (R.GetGates()[static_cast<size_t>(Next)].RadiusM / Depth) / (TanH * (9.0 / 16.0));
				L.bNextGateMarker = std::fabs(L.NextGateNdcX) + RadiusNdcX > 0.9 || std::fabs(L.NextGateNdcY) + RadiusNdcY > 0.85;
			}
		}
		// Per-gate state for the pips and the radar warning's help (gt-hud 2026-11-10).
		L.GateStates.clear();
		for (const EGTGateState GateState : G.GetStates()) { L.GateStates.push_back(GateState == EGTGateState::Passed ? GTCue::kGatePassed : (GateState == EGTGateState::Missed ? GTCue::kGateMissed : GTCue::kGateOpen)); }
		L.NextGateIndex = Next;
	}
	L.MinAglM = R.GetSpec().Assist.MinAglM;
	L.bCoverAhead = false;
	L.CoverAheadM = 0.0;
	if (Radar.bFloorKnown && Radar.bSeen && Pawn->GetFloorQuery())
	{
		const GTCue::FCoverAhead Cover = GTCue::FindCoverAhead(*Pawn->GetFloorQuery(), R.GetPositionM().X, R.GetPositionM().Y, R.GetAltitudeM(), R.GetTrackRadians());
		L.bCoverAhead = Cover.bFound;
		L.CoverAheadM = Cover.DistanceM;
	}
	{
		// Terrain-proximity warning and the crash beat (2026-11-10): the HUD shows a compact text and a screen-edge pulse.
		const FGTImpactWarning& Warn = R.GetImpactWarning();
		L.bImpactWarning = bRunning && Warn.bActive;
		L.ImpactSeconds = Warn.bActive ? Warn.TimeToImpactSeconds : 0.0;
		L.ImpactIntensity = Warn.bActive ? Warn.Intensity : 0.0;
		L.bImpactWall = Warn.bActive && Warn.bWall;
		L.bCrashed = R.GetOutcome() == EGTRunOutcome::Crashed;
	}
	L.Position = {R.GetPositionM().X, R.GetPositionM().Y};
	{
		FGTWallLive& W = L.Wall;
		const FGTWallCueState& C = R.GetWallCues();
		W = FGTWallLive();
		W.bCorridor = R.GetCorridor() != nullptr && R.GetCorridor()->IsValid();
		if (W.bCorridor)
		{
			const FGTCorridorStats& S = R.GetCorridorStats();
			W.bAssistOn = Pawn->IsWallAssistOn();
			W.AssistAuthority = W.bAssistOn ? Pawn->GetWallAssistAuthority() : 0.0;
			W.bLeftWall = C.bValid && std::isfinite(C.LeftClearanceM);
			W.bRightWall = C.bValid && std::isfinite(C.RightClearanceM);
			if (W.bLeftWall) { W.LeftClearanceM = C.LeftClearanceM; W.LeftSeconds = C.LeftSeconds; }
			if (W.bRightWall) { W.RightClearanceM = C.RightClearanceM; W.RightSeconds = C.RightSeconds; }
			W.LeftCue = C.Left; W.RightCue = C.Right; W.Cue = C.Worst;
			if (C.Worst != EGTWallCue::None) { W.CueSide = static_cast<int>(C.Left) >= static_cast<int>(C.Right) ? -1 : 1; }
			W.WidthM = C.WidthM;
			W.NearMisses = S.NearMisses; W.WallContacts = S.WallContacts;
			W.CloseHiddenSeconds = S.CloseHiddenSeconds; W.ClosePoints = S.ClosePoints;
			W.MinClearanceM = std::isfinite(S.MinClearanceM) ? S.MinClearanceM : 0.0;
		}
	}
	double Heading = GT::RadToDeg(R.GetTrackRadians());
	Heading = std::fmod(std::fmod(Heading, 360.0) + 360.0, 360.0);
	L.HeadingDegrees = Heading;
	L.Prompts.clear();
	if (GTGetAircraftSpec(M.Spec.Aircraft).IsFixedWing())
	{
		L.Prompts = {"Steer and climb: left stick", "Faster: right trigger", "Slower: left trigger"};   // 2026-11-10 scheme (FlyPrompts draws the pills)
	}
	else
	{
		L.Prompts = {"Move and strafe: left stick", "Turn: right stick", "Up and down: right and left trigger"};
	}
}

void AGTFlowDirector::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const float Dt = FMath::Clamp(DeltaSeconds, 0.0f, 0.1f);
	RealSeconds += DeltaSeconds;
	const bool bHavePawn = FindPawn();
	APlayerController* Controller = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	UpdateInputScript(DeltaSeconds);   // before every raw-input read of this frame
	ConfigureCursor(Controller, DeltaSeconds);
	UpdateQuit(Controller, DeltaSeconds);

	FGTFlowHostStatus Host;
	Host.bMissionReady = bMissionLoadedForSession && bHavePawn && Pawn->HasMission();
	Host.bMissionFailed = bMissionLoadFailed;
	Host.bWorldReady = !LoadGate.IsActive() || LoadGate.IsReady();   // the Wall and the Drop hold until every tileset is fully loaded (UpdateLoadGate)
	if (bHavePawn && Pawn->HasMission())
	{
		const FGTFlightRun& R = Pawn->GetRun();
		Host.bRunFinished = Flow.GetState() == EGTFlowState::Fly && R.IsFinished();
		Host.Outcome = R.GetOutcome();
		Host.FlightSeconds = R.GetElapsedSeconds();
	}

	// The TARGET ACQUISITION sequence for this run, drawn when the run completes: a fresh seed from the clock and the loop serial, or -GTAcqSeed=<n> to
	// reproduce a run in QA. The window is REAL time: Dt here is the real frame time (no time dilation in v1; when it lands, pass the undilated delta).
	{
		static int64 FixedAcqSeed = 0;
		static const bool bFixedAcqSeed = FParse::Value(FCommandLine::Get(), TEXT("GTAcqSeed="), FixedAcqSeed);
		Host.AcquisitionSeed = bFixedAcqSeed ? static_cast<uint64>(FixedAcqSeed) : GTAcqMix(FPlatformTime::Cycles64() ^ (static_cast<uint64>(Flow.GetSerial()) << 32));
	}
	const FGTFlowEvents Events = Flow.Tick(Dt, PollInput(Controller, Dt), Host);

	if (Events.bNewSession) { BeginSession(); }
	if (Events.bLoadMission) { LoadMissionForSelection(); }
	UpdateLoadGate(DeltaSeconds, Events);
	if (Events.bStartRun && bHavePawn)
	{
		bResultCaptured = false;
		bRunAborted = false;
		Pawn->LaunchRun();
		if (bSessionActive) { Log.MarkFlightStart(); }
		if (Settings.bFlowAutopilot && Pawn->HasMission())
		{
			const FGTMissionSpec& Spec = Pawn->GetMission()->Spec;
			FGTRoutePilotConfig PilotConfig;
			PilotConfig.PreferredAglM = Settings.AutopilotHugM;
			PilotConfig.SpeedFraction = Settings.AutopilotSpeed;
			PilotConfig.bFlyGates = true;                         // through the optional gates when the mission has them
			PilotConfig.Ceiling = Pawn->GetFloorQuery();          // and under the radar ceiling it reads from the mission floor
			if (FParse::Param(FCommandLine::Get(), TEXT("GTAutopilotSeen"))) { PilotConfig.Ceiling = nullptr; }
			if (FParse::Param(FCommandLine::Get(), TEXT("GTAutopilotNoGates"))) { PilotConfig.bFlyGates = false; }   // capture only (gt-radar 2026-11-12): the gate line-up holds gate height and overrides -GTAutopilotHug; this lets the hug height fly so a SEEN frame can be captured   // review runs (gt-hud 2026-11-10): ignore the ceiling so the scripted pilot is SEEN and the radar warning, lock ring and cues appear (use with -GTAutopilotHug=<m above ground>)
			AutoPilotPilot = MakeUnique<FGTRoutePilot>(Spec.Route, PilotConfig);
			Pawn->SetInputSource(AutoPilotPilot.Get());
			StartGoalDistanceM = std::max(1.0, std::hypot(Spec.GoalEastM - Spec.StartEastM, Spec.GoalNorthM - Spec.StartNorthM));
		}
	}
	if (Events.bFlyAgain && bHavePawn)
	{
		// Fly again after a crash: the same mission from the start, no Wall, no Choose, no Drop. The Brief shows the start; Brief -> Fly calls LaunchRun.
		Pawn->ResetRun();
		bResultCaptured = false;
		bRunAborted = false;
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW fly again after a crash: run reset, back to the Brief."));
	}
	if (Events.bStateChanged && Events.From == EGTFlowState::Fly)
	{
		StopScriptedPilot();
		if (bSessionActive) { Log.MarkFlightEnd(); }   // the flight clock ends with the run, not with the visitor leaving
	}
	if (Events.bAbortRun && bHavePawn)
	{
		bRunAborted = true;
		Pawn->SetFlightActive(false);
		CaptureResult(true);
	}
	if (Events.bBeginAcquire) { FGTFlightAudio::Start(this, AcqWave, AcqAudio); }   // lazily creates the voice; a no-op without audio (-nosound)
	if (Flow.GetState() == EGTFlowState::Acquire || Events.NumAcqCues > 0 || AcqRumbleQueue.Num() > 0 || Events.From == EGTFlowState::Acquire)
	{
		FGTFlightAudio::SyncVolume(AcqAudio);
		PlayAcqCues(Events);
		UpdateAcqHaptics(Controller, Dt);
	}
	if (Events.bBeginAcquire && bHavePawn)
	{
		Pawn->SetFlightActive(false);   // the flight clock stops for the whole sequence; the result is captured when it ends (Scan or Debrief)
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW TARGET ACQUISITION begins (sequence %d %d %d %d)"), Flow.GetAcquisitionSequence()[0], Flow.GetAcquisitionSequence()[1], Flow.GetAcquisitionSequence()[2], Flow.GetAcquisitionSequence()[3]);
	}
	if (Events.bBeginScan && bHavePawn)
	{
		CaptureResult(false);
		Pawn->SetFlightActive(false);   // the flight clock stops for the whole scan
	}
	if (Events.bStateChanged && Events.To == EGTFlowState::Debrief && bHavePawn)
	{
		CaptureResult(bRunAborted);
		Pawn->SetFlightActive(false);
	}
	if (Events.bError)
	{
		if (Snapshot.ErrorText.empty()) { Snapshot.ErrorText = "The mission could not be loaded."; }
		UE_LOG(LogGroundTruth, Error, TEXT("Flow: %s"), UTF8_TO_TCHAR(Snapshot.ErrorText.c_str()));
	}
	if (Events.bStateChanged && Events.From == EGTFlowState::Debrief && Events.To == EGTFlowState::Recap) { RecordBoardRow(); }
	if (Events.bEndSession) { EndSession(true); ++AutopilotVisitsDone; }
	if (Events.bStateChanged)
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW state %s -> %s (serial %u, elapsed %.1f s, session %s, mission %s)"), UTF8_TO_TCHAR(GTFlowStateName(Events.From)), UTF8_TO_TCHAR(GTFlowStateName(Events.To)),
			Flow.GetSerial(), RealSeconds, UTF8_TO_TCHAR(Log.GetShortCode().c_str()), bHavePawn && Pawn->HasMission() ? UTF8_TO_TCHAR(Pawn->GetMission()->MissionId.c_str()) : TEXT("none"));
		if (Shots) { Shots->LogState(UTF8_TO_TCHAR(GTFlowStateName(Events.To)), Flow.GetSerial(), RealSeconds); }
	}

	UpdateCapabilities(DeltaSeconds);   // real time: the capability log's clock is the visitor's session clock
	UpdateCameras(Dt, Events.bStateChanged);
	UpdateGlobeScene();
	UpdateBriefHolo();

	// Snapshot: the state machine's parts first, then ours.
	Flow.FillSnapshot(Snapshot);
	Snapshot.bKioskMode = Settings.bKiosk;
	Snapshot.bShowQuitHint = !Settings.bKiosk;   // a subtle "Esc to quit" hint in development mode only
	for (size_t I = 0; I < Snapshot.Aircraft.size(); ++I) { Snapshot.Aircraft[I].bSelected = static_cast<int>(I) == Flow.GetSelectedIndex(); }
	FillGlobePins();
	FillLive();
	FillLoading();
	if (bHavePawn && Flow.GetState() == EGTFlowState::Drop)
	{
		const FGTChaseCameraPose& Pose = Pawn->GetLastCameraPose();
		double StartGround = MapCenter.Z;
		if (Pawn->HasMission() && Pawn->GetGroundQuery()) { Pawn->GetGroundQuery()->GetGroundHeightM(Pawn->GetMission()->Spec.StartEastM, Pawn->GetMission()->Spec.StartNorthM, StartGround); }
		Snapshot.Drop.AltitudeM = Pose.PositionM.Z - StartGround;
		Snapshot.Drop.Stage = GTShots::DropStage(Snapshot.Drop.AltitudeM);
		Snapshot.Drop.Progress = Flow.GetStateSeconds() / Flow.Config.DropSeconds;
		Snapshot.Drop.TilesLoaded = TilesLoadedNow;
		Snapshot.Drop.VectorFeatures = 0;
	}
	if (bHavePawn && Flow.GetState() == EGTFlowState::Scan)
	{
		const FGTVec3 Camera = Pawn->GetLastCameraPose().PositionM;
		const FGTVec3 ScanOrbitCentre = CompoundData.ScanFocus();
		Snapshot.Scan.CameraDistanceM = std::hypot(Camera.X - ScanOrbitCentre.X, Camera.Y - ScanOrbitCentre.Y);
		Snapshot.Scan.ObjectiveClockSeconds = CachedSummary.FlightSeconds;
		// The mast's components (placeholder metadata) and the one highlighted now.
		Snapshot.Scan.Components.clear();
		for (const FGTRelayComponent& K : CompoundData.MastComponents) { Snapshot.Scan.Components.push_back(K.Info); }
		Snapshot.Scan.ComponentIndex = GTScanComponentIndex(Snapshot.Scan.Progress, static_cast<int>(Snapshot.Scan.Components.size()));
	}
	UpdateCompoundColours(Dt);
	UpdateFloorVisibility();

	// Capability entries and ids (cheap, but only rebuilt twice a second and on a state change).
	CapabilityRefreshTimer += Dt;
	if (CapabilityRefreshTimer >= 0.5f || Events.bStateChanged)
	{
		CapabilityRefreshTimer = 0.0f;
		Snapshot.Capabilities = Log.Entries();
		Snapshot.TilesLoadedPeak = Log.GetEvidence().TilesLoadedPeak;
		Snapshot.SessionId = Log.GetSessionId();
		Snapshot.ShortCode = Log.GetShortCode();
	}
	UpdateUnattended(DeltaSeconds, Events);
}

void AGTFlowDirector::BeginInputScript()
{
	FString Path;
	if (!FParse::Value(FCommandLine::Get(), TEXT("-GTInputScript="), Path) || Path.IsEmpty()) { return; }
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		UE_LOG(LogGroundTruth, Error, TEXT("GTINPUT script: cannot read %s; quitting."), *Path);
		RequestExit(TEXT("input script unreadable"));
		return;
	}
	TSharedPtr<FGTInputScript> Script = MakeShared<FGTInputScript>();
	std::string Error;
	if (!Script->Parse(std::string(TCHAR_TO_UTF8(*Text)), Error))
	{
		UE_LOG(LogGroundTruth, Error, TEXT("GTINPUT script: %s; quitting."), UTF8_TO_TCHAR(Error.c_str()));
		RequestExit(TEXT("input script invalid"));
		return;
	}
	if (Settings.bFlowAutopilot) { UE_LOG(LogGroundTruth, Warning, TEXT("GTINPUT script: the autopilot is on as well and replaces the input layer; the script's buttons and axes will not reach the game.")); }
	InputScript = Script;
	InputScriptSeconds = 0.0;
	TWeakPtr<FGTInputScript> Weak = Script;
	GTSetRawInputOverlay([Weak](FGTRawInput& Raw) { if (TSharedPtr<FGTInputScript> S = Weak.Pin()) { S->Overlay(Raw); } });
	if (!Shots) { Shots = MakeUnique<FGTFlowShots>(); Shots->Begin(); }
	UE_LOG(LogGroundTruth, Display, TEXT("GTINPUT script: %d events from %s laid over the gamepad and keyboard (the visitor's input path); pictures in %s."),
		static_cast<int32>(Script->GetEvents().size()), *Path, *Shots->GetOutputDir());
}

void AGTFlowDirector::UpdateInputScript(float RealDt)
{
	if (!InputScript) { return; }
	InputScriptSeconds += RealDt;
	const FGTInputScript::FActions Actions = InputScript->Advance(Flow.GetState(), Flow.GetSerial(), Flow.GetStateSeconds(), InputScriptSeconds);
	for (const std::string& Name : Actions.Shots)
	{
		if (Shots) { Shots->RequestNamed(FString(UTF8_TO_TCHAR(Name.c_str())), Snapshot); }
		const FGTFlightRun* R = Pawn.IsValid() && Pawn->HasMission() ? &Pawn->GetRun() : nullptr;
		UE_LOG(LogGroundTruth, Display, TEXT("GTINPUT shot %s: state %s %.2f s, altitude %.1f m, above ground %.1f m, speed %.1f m/s (fraction %.2f), climb input %+.2f, throttle %+.2f, FOV %.1f"),
			UTF8_TO_TCHAR(Name.c_str()), UTF8_TO_TCHAR(GTFlowStateName(Flow.GetState())), Flow.GetStateSeconds(), R ? R->GetAltitudeM() : 0.0, Snapshot.Live.AglM,
			R ? R->GetSpeedMps() : 0.0, R ? R->GetSpeedFraction() : 0.0, Pawn.IsValid() ? Pawn->GetHeldInput().Climb : 0.0, Pawn.IsValid() ? Pawn->GetThrottleInput() : 0.0,
			Pawn.IsValid() ? Pawn->GetLastCameraPose().FovDegrees : 0.0);
	}
	if (Actions.bQuit && !bInputScriptQuit) { bInputScriptQuit = true; InputScriptQuitGrace = 0.0; UE_LOG(LogGroundTruth, Display, TEXT("GTINPUT script: quit line reached; quitting after the last picture.")); }
	if (InputScriptSeconds > 600.0 && !bInputScriptQuit) { bInputScriptQuit = true; UE_LOG(LogGroundTruth, Warning, TEXT("GTINPUT script: 600 s cap reached; quitting.")); }
	if (bInputScriptQuit)
	{
		InputScriptQuitGrace += RealDt;
		if ((!Shots || Shots->IsIdle()) && InputScriptQuitGrace > 1.0)
		{
			if (Shots && !bShotsFinished) { bShotsFinished = true; Shots->Finish(true, TEXT("input script")); }
			RequestExit(TEXT("input script finished"));
		}
	}
}

void AGTFlowDirector::StopScriptedPilot()
{
	if (Pawn.IsValid()) { Pawn->SetInputSource(nullptr); }
	AutoPilotPilot.Reset();
}

void AGTFlowDirector::UpdateUnattended(float RealDt, const FGTFlowEvents& Events)
{
	if (Shots)
	{
		double Progress = 0.0;
		if (Snapshot.State == EGTFlowState::Fly && Snapshot.Live.bClockRunning)
		{
			const FGTMissionBrief& B = Snapshot.Mission;
			const double Remaining = std::hypot(Snapshot.Live.Position.EastM - B.Goal.EastM, Snapshot.Live.Position.NorthM - B.Goal.NorthM);
			Progress = FMath::Clamp(1.0 - Remaining / StartGoalDistanceM, 0.0, 1.0);
		}
		Shots->Update(RealDt, Snapshot, Progress, FString(UTF8_TO_TCHAR(Snapshot.Mission.MissionId.c_str())), FString(UTF8_TO_TCHAR(Snapshot.Mission.AircraftName.c_str())));
	}
	if (Settings.bFlowQuit)
	{
		if (((Events.bEndSession && AutopilotVisitsDone >= Settings.FlowVisits) || Events.bError) && !bQuitPending)
		{
			bQuitPending = true;
			QuitGraceSeconds = 0.0;
			UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW %d visit(s) returned to the Wall%s; quitting after the last picture (-GTFlowQuit)."), AutopilotVisitsDone, Events.bError ? TEXT(" after an error") : TEXT(""));
		}
		const bool bTooLong = RealSeconds > 900.0 * Settings.FlowVisits;
		if (bTooLong && !bQuitPending)
		{
			bQuitPending = true;
			UE_LOG(LogGroundTruth, Warning, TEXT("GTFLOW the loop did not finish within 900 s; quitting (-GTFlowQuit)."));
		}
		if (bQuitPending)
		{
			QuitGraceSeconds += RealDt;
			if ((!Shots || Shots->IsIdle()) && QuitGraceSeconds > 1.0)
			{
				if (Shots && !bShotsFinished) { bShotsFinished = true; Shots->Finish(!bTooLong && !Events.bError, bTooLong ? TEXT("timed out") : TEXT("")); }
				UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW quitting."));
				FPlatformMisc::RequestExit(false);
				bQuitPending = false;
				Settings.bFlowQuit = false;
			}
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// TARGET ACQUISITION feedback. Sound: the procedural synth (Audio/GTFlightSynth.cpp, ECue::Acq*). Rumble: the pulse table in Flow/GTAcqFeedback.h played with
// the engine's own dynamic force feedback (Large = the two heavy motors, Small = the two light ones; the Mac backend turns them into CoreHaptics intensity and
// sharpness). The keyboard gets sound and picture only. Nothing here changes the flow.
// ---------------------------------------------------------------------------------------------------------------------

void AGTFlowDirector::PlayAcqCues(const FGTFlowEvents& Events)
{
	for (int32 K = 0; K < Events.NumAcqCues; ++K)
	{
		const FGTAcqCueEvent& E = Events.AcqCues[K];
		const int32 Tile = FMath::Clamp(E.Index, 0, 3);
		using ECue = GTFlightAudio::ECue;
		ECue Sound = ECue::AcqReveal;
		float Semitones = 0.f;
		switch (E.Cue)
		{
		case EGTAcqCue::Reveal: Sound = ECue::AcqReveal; Semitones = static_cast<float>(2 * Tile); break;        // 0 2 4 6: climbing as the tiles appear
		case EGTAcqCue::Go: Sound = ECue::AcqGo; break;
		case EGTAcqCue::InputOk: { static const float Rise[4] = {0.f, 3.f, 7.f, 12.f}; Sound = ECue::AcqOk; Semitones = Rise[Tile]; break; }   // each right answer is higher
		case EGTAcqCue::InputWrong: Sound = ECue::AcqWrong; break;
		case EGTAcqCue::Timeout: Sound = ECue::AcqTimeout; break;
		case EGTAcqCue::Success: Sound = ECue::AcqSuccess; break;
		case EGTAcqCue::Warning: Sound = ECue::AcqWarn; break;
		case EGTAcqCue::None: continue;
		}
		if (AcqWave) { AcqWave->QueueCue(Sound, FMath::Pow(2.f, Semitones / 12.f)); }
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW acquisition cue %s %d%s"), UTF8_TO_TCHAR(GTAcqCueName(E.Cue)), E.Index, bKeyboardActiveLast ? TEXT(" (keyboard: no rumble)") : TEXT(""));
		if (bKeyboardActiveLast) { continue; }
		FGTAcqPulse Pulses[GTAcqMaxPulses];
		const int32 N = GTAcqHapticPattern(E.Cue, E.Index, Pulses, GTAcqMaxPulses);
		for (int32 P = 0; P < N; ++P)
		{
			FAcqRumble Pulse;
			Pulse.StartAt = AcqRumbleClock + Pulses[P].Delay;
			Pulse.Duration = Pulses[P].Duration;
			Pulse.Large = Pulses[P].Large;
			Pulse.Small = Pulses[P].Small;
			AcqRumbleQueue.Add(Pulse);
		}
	}
}

void AGTFlowDirector::UpdateAcqHaptics(APlayerController* Controller, float RealDt)
{
	AcqRumbleClock += RealDt;
	if (!Controller)
	{
		AcqRumbleQueue.Reset();
		return;
	}
	for (int32 I = AcqRumbleQueue.Num() - 1; I >= 0; --I)
	{
		const FAcqRumble Pulse = AcqRumbleQueue[I];
		if (Pulse.StartAt > AcqRumbleClock) { continue; }
		AcqRumbleQueue.RemoveAt(I);
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW acquisition rumble large %.2f small %.2f for %.2f s"), Pulse.Large, Pulse.Small, static_cast<float>(Pulse.Duration));
		if (Pulse.Large > 0.f) { Controller->PlayDynamicForceFeedback(Pulse.Large, static_cast<float>(Pulse.Duration), true, false, true, false); }
		if (Pulse.Small > 0.f) { Controller->PlayDynamicForceFeedback(Pulse.Small, static_cast<float>(Pulse.Duration), false, true, false, true); }
	}
}

void AGTFlowDirector::StopAcqFeedback()
{
	AcqRumbleQueue.Reset();   // pulses already playing are short (0.5 s at most) and end by themselves
	if (AcqWave) { AcqWave->ResetSynth(); }
}
