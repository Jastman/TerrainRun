#include "Flow/GTFlowDirector.h"

#include "Arcade/GTArcadeDifficulty.h"
#include "Arcade/GTArcadeFlow.h"
#include "Arcade/GTArcadeGhost.h"
#include "Arcade/GTArcadeGuest.h"
#include "Arcade/GTArcadeNightjar.h"
#include "Arcade/GTArcadeStickTuning.h"
#include "Arcade/GTArcadeVersusSubsystem.h"
#include "Arcade/GTArcadeScores.h"

#include "Brief/GTBriefHoloActor.h"
#include "Cesium3DTileset.h"
#include "CesiumGeoreference.h"
#include "CesiumRasterOverlay.h"
#include "CesiumSunSky.h"
#include "CesiumCreditSystem.h"
#include "Blueprint/UserWidget.h"
#include "UObject/UnrealType.h"
#include "Components/SceneComponent.h"
#include "Engine/GameViewportClient.h"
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
#include "Misc/ConfigCacheIni.h"

// Idle autoplay timeout (seconds on the Wall without any visitor input before the booth flies an unattended attract run). 0 = off.
// Precedence: -GTIdleAttract=<s>, console variable gt.Flow.IdleAttractSeconds (>= 0), then the settings menu (Autoplay minutes; default 5).
// The autopilot soak runs never use it.
static double GTResolveIdleAttractSeconds(const FGTGreyboxSettings& Settings)
{
	if (Settings.bFlowAutopilot) { return 0.0; }
	float CmdSeconds = 0.0f;
	if (FParse::Value(FCommandLine::Get(), TEXT("GTIdleAttract="), CmdSeconds)) { return FMath::Max(0.0f, CmdSeconds); }
	if (const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("gt.Flow.IdleAttractSeconds")))
	{
		const float CvarSeconds = Var->GetFloat();
		if (CvarSeconds >= 0.0f) { return CvarSeconds; }
	}
	return GTPlayerSettings().AutoplayMinutes * 60.0;   // the settings menu's "AUTOPLAY AFTER" (default 5 minutes, 0 = off), the same in the booth and in development
}

// Post-mission walk-away (2026-12-02, Jake): seconds the Debrief and the Recap ("What you just saw") may sit untouched before the booth returns to the Wall by itself, with a
// minimal timer and bar in the last 30 s. 120 s in every mode; -GTPostMissionReturn=<s> or DefaultGame.ini [/Script/GroundTruth.GTBooth] PostMissionReturnSeconds=<s> change it
// (0 = off). The autopilot soak runs never use it (they press the Recap's button themselves).
// ARCADE: there is no Recap, so this is the result screen's walk-away and it ends the session on the Debrief (FGTFlowConfig::bSkipRecap); the default is
// GTArcade::kResultsIdleSeconds (90 s, ARCADE.md feature 6) instead of the booth's 120 s. The same switch and ini key still override it.
static bool GTScriptDebrief();
static double GTResolvePostMissionReturnSeconds(const FGTGreyboxSettings& Settings)
{
	if (Settings.bFlowAutopilot && !GTScriptDebrief()) { return 0.0; }
	float CmdSeconds = 0.0f;
	if (FParse::Value(FCommandLine::Get(), TEXT("GTPostMissionReturn="), CmdSeconds)) { return FMath::Max(0.0f, CmdSeconds); }
	float IniSeconds = -1.0f;
	if (GConfig && GConfig->GetFloat(TEXT("/Script/GroundTruth.GTBooth"), TEXT("PostMissionReturnSeconds"), IniSeconds, GGameIni) && IniSeconds >= 0.0f) { return IniSeconds; }
	return GTArcade::kResultsIdleSeconds;
}

// ARCADE checks only: -GTScriptDebrief with -GTFlowAutopilot. The autopilot flies the run and presses every screen up to the Debrief, then lets go of it: the devices (and so an
// -GTInputScript) work the result screen exactly as a player does (the initials entry, the walk-away), and the autopilot does not start a second visit from the Wall after it.
// It is how a packaged run proves a RANKED Debrief, which nothing but a completed flight reaches. Never used on the cabinet.
static bool GTScriptDebrief()
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("GTScriptDebrief"));
	return bOn;
}

// ARCADE high scores (Arcade/GTArcadeScores.h): boards are per mission and per difficulty. This is the difficulty of every board read (the Debrief's rank, the Wall's boards) and of
// every row saved. Easy / Normal / Hard (ARCADE.md feature 7) is not built yet; when it is, return the session's choice here and all three follow.
static std::string GTBoardDifficulty()
{
	return GTArcade::Word(GTArcade::SessionDifficulty(0));   // the session's Easy / Normal / Hard (Arcade/GTArcadeDifficulty.h); Normal on the Wall
}

// The arcade's score file inside Saved/GroundTruth/Arcade (GTArcade::kScoresFolder / kScoresFile: scores_arcade.tsv, never the booth's Leaderboard/leaderboard.tsv). ARCADE checks only:
// -GTScoresFile=<name> (letters, digits, '_' and '-') reads and writes <name>.tsv there instead of scores_arcade.tsv, and lets a scripted run save its row, so a check can prove the whole path (rank, save, reload, the Wall's board) without touching the cabinet's real scores.
static FString GTBoardFileName(bool& bOutScratch)
{
	FString Name, Clean;
	FParse::Value(FCommandLine::Get(), TEXT("GTScoresFile="), Name);
	for (const TCHAR C : Name) { if (FChar::IsAlnum(C) || C == TEXT('_') || C == TEXT('-')) { Clean.AppendChar(C); } }
	bOutScratch = !Clean.IsEmpty();
	return bOutScratch ? Clean + TEXT(".tsv") : FString(UTF8_TO_TCHAR(GTArcade::kScoresFile));
}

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
		case EGTAircraftId::Wren: return 0.92f;   // ARCADE: the camera quad, quicker on the sticks than LANTERN
		case EGTAircraftId::Halcyon: return 0.80f;
		case EGTAircraftId::Nightjar: return 0.30f;   // ARCADE: the unlock jet turns in kilometres (the roster's figure, Arcade/GTArcadeFreeFly.h)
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
	LoadPlayerSettings();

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

	// [Gemini GEM-UI] Offer every visible non-candidate mission for each finished aircraft (e.g. both Manhattan & Zion for LANTERN).
	std::vector<EGTAircraftId> Finished;
	OfferedMissionIds.clear();
	TArray<FString> Tokens;
	Settings.FinishedAircraft.ParseIntoArray(Tokens, TEXT(","), true);
	for (const EGTAircraftId Id : {EGTAircraftId::Lantern, EGTAircraftId::Petrel, EGTAircraftId::Halcyon, EGTAircraftId::Moth, EGTAircraftId::Wren, EGTAircraftId::Nightjar})   // ARCADE: WREN, then the unlock jet ANTIPODE last, so the rows before them keep their order
	{
		for (FString Token : Tokens)
		{
			Token.TrimStartAndEndInline();
			EGTAircraftId Parsed = EGTAircraftId::Petrel;
			if (GTAircraftFromString(TCHAR_TO_UTF8(*Token), Parsed) && Parsed == Id)
			{
				std::vector<std::string> FeaturedIds;
				std::vector<std::string> OtherIds;
				for (const FGTMissionListing& Entry : Listing)
				{
					if (!GTMissionDetail::EqualsNoCase(Entry.AircraftId, GTAircraftName(Id))) { continue; }
					if (Entry.Status == "candidate") { continue; }
					const bool bMatchesMode = Settings.bPreferSynthetic ? Entry.bSynthetic : !Entry.bSynthetic;
					if (!bMatchesMode) { continue; }
					if (!Entry.PinLabel.empty()) { FeaturedIds.push_back(Entry.MissionId); }
					else { OtherIds.push_back(Entry.MissionId); }
				}
				std::vector<std::string> MatchedIds = std::move(FeaturedIds);
				MatchedIds.insert(MatchedIds.end(), OtherIds.begin(), OtherIds.end());
				if (MatchedIds.empty())
				{
					const std::string FallbackId = GTChooseMissionIdForAircraft(Listing, GTAircraftName(Id), !Settings.bPreferSynthetic);
					if (!FallbackId.empty()) { MatchedIds.push_back(FallbackId); }
				}
				if (MatchedIds.empty())
				{
					// ARCADE guest aircraft (Arcade/GTArcadeGuest.h): WREN has no mission of its own in missions.json; it is offered on its host mission, when that one is offered at all.
					for (const FGTMissionListing& Entry : Listing)
					{
						if (GTArcade::IsGuestOf(Id, Entry.MissionId) && Entry.Status != "candidate" && Entry.bSynthetic == Settings.bPreferSynthetic) { MatchedIds.push_back(Entry.MissionId); break; }
					}
				}
				if (MatchedIds.empty())
				{
					UE_LOG(LogGroundTruth, Warning, TEXT("Flow: %s is listed as finished but missions.json has no mission for it; it is not offered."), UTF8_TO_TCHAR(GTAircraftName(Id)));
				}
				else
				{
					for (const std::string& Mid : MatchedIds)
					{
						Finished.push_back(Id);
						OfferedMissionIds.push_back(Mid);
					}
				}
				break;
			}
		}
	}
	FGTFlowConfig Config;
	Config.WallAutoAdvanceSeconds = Settings.FlowWallAutoSeconds;
	Config.bChooseAutoAdvance = Settings.FlowWallAutoSeconds > 0.0f;   // the Choose screen waits for the visitor unless the master autoplay is on
	Config.bRecapAutoAdvance =Settings.FlowWallAutoSeconds > 0.0f;   // the Recap waits for staff unless the master autoplay is on
	Config.bKiosk = Settings.bKiosk;
	Config.RecapAutoReturnSeconds = Settings.bKiosk ? Config.RecapIdleSeconds : 0.0;
	if (Settings.bFlowShots)
	{
		Shots = MakeUnique<FGTFlowShots>();
		Shots->Begin();
	}
	if (FGTWallCapture::IsRequested())
	{
		WallCapture = MakeUnique<FGTWallCapture>();
		WallCapture->Begin();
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
	Config.IdleAttractSeconds = GTResolveIdleAttractSeconds(Settings);
	Config.bWallAnyButtonStarts = GTArcade::kWallAnyButtonStarts;   // ARCADE: the Wall shows PRESS START and any button starts (Arcade/GTArcadeFlow.h)
	Config.IdleReturnSeconds = GTArcade::kIdleReturnSeconds;        // ARCADE: a screen left alone for 5 minutes returns to the Wall
	Config.bInstantRetry = GTArcade::kModeSelect && !FParse::Param(FCommandLine::Get(), TEXT("GTNoInstantRetry"));   // ARCADE: Fly again after a crash restarts at once, in the loaded world (no Brief, no countdown)
	Config.bModeSelect = GTArcade::kModeSelect;                   // ARCADE: after the Wall, three big mode cards (Arcade/GTArcadeModes.h); the booth loop never sets this
	Config.bModeAutoPass = Settings.bFlowAutopilot || Settings.FlowWallAutoSeconds > 0.0f;   // unattended runs pass the cards as Single Player
	Config.PostMissionReturnSeconds = GTResolvePostMissionReturnSeconds(Settings);
	Config.bSkipRecap = GTArcade::kSkipRecap;                       // ARCADE: no Recap, no QR, no upload: the Debrief ends the session and returns to the Wall (Arcade/GTArcadeScores.h)
	Config.bArcadeInitials = GTArcade::kArcadeInitials && (!Settings.bFlowAutopilot || GTScriptDebrief());   // ARCADE: the cabinet's initials entry; the autopilot's one press must still finish the Debrief
	UE_LOG(LogGroundTruth, Log, TEXT("Flow: ARCADE result screen: Recap %s, the Debrief returns to the Wall after %.0f s untouched (0 = off), cabinet initials %s, boards per mission at difficulty '%s', follow-up feeds %s."),
		Config.bSkipRecap ? TEXT("skipped") : TEXT("shown"), Config.PostMissionReturnSeconds, Config.bArcadeInitials ? TEXT("on") : TEXT("off"), UTF8_TO_TCHAR(GTBoardDifficulty().c_str()),
		GTArcade::kWriteFollowUpFeeds ? TEXT("written") : TEXT("not written"));
	Flow.Configure(Config);
	Flow.SetFinishedAircraft(Finished);
	Flow.Reset();
	BeginFreeFly();   // ARCADE Free Fly and the Versus preview (Flow/GTFlowDirectorFreeFly.cpp): their launch switches, after the reset
	BeginUnlocks();   // ARCADE: the session unlock of ANTIPODE (Flow/GTFlowDirectorUnlocks.cpp), after the reset and before the mission list is built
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
			Extras.bShowSettingsHint = !Settings.bKiosk && !Settings.bFlowAutopilot && !GTArcadeCabinetProfileOn();   // ARCADE: no SETTINGS chip on the cabinet
			Extras.bHideSecondaryHints = Settings.bKiosk;
			FillArcadeSettingsChip(Extras);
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
	LoadGate.End();
	UpdateLoadRender(GetWorld());   // never leave the world render off or the frame cap lifted
	if (UWorld* World = GetWorld())
	{
		if (UGTUISubsystem* Ui = World->GetSubsystem<UGTUISubsystem>()) { Ui->HideUI(); }   // the snapshot source is about to go away
	}
	if (bSessionActive) { EndSession(true); }
	if (Shots && !bShotsFinished) { Shots->Finish(false, TEXT("stopped before the first session returned to the Wall")); }
	if (WallCapture) { WallCapture->Finish(TEXT("end play")); }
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
	// ARCADE checks (-GTScriptDebrief): the autopilot lets go of the Debrief and the devices work it; after that visit it leaves the Wall alone too, so the check can look at the Wall the run came back to.
	const bool bScriptedDebrief = GTScriptDebrief() && (Flow.GetState() == EGTFlowState::Debrief || (Flow.GetState() == EGTFlowState::Wall && AutopilotVisitsDone > 0));
	if (Settings.bFlowAutopilot && !bScriptedDebrief)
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
		if (Raw.IsDown(EGTControl::KeyTab) || Input.bOpenSettings)
		{
			UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW settings key: raw Tab down %d, open request %d, state %s"), Raw.IsDown(EGTControl::KeyTab) ? 1 : 0, Input.bOpenSettings ? 1 : 0, UTF8_TO_TCHAR(GTFlowStateName(Flow.GetState())));
		}
		if (Flow.IsAttractDemo())
		{
			// [Gemini GEM-UI] Any stick deflection, trigger pull, or mouse click interrupts an idle booth attract demo cleanly to Choose.
			const bool bStickOrTrigger = FMath::Abs(Raw.LeftX) > 0.35f || FMath::Abs(Raw.LeftY) > 0.35f
				|| FMath::Abs(Raw.RightX) > 0.35f || FMath::Abs(Raw.RightY) > 0.35f
				|| Raw.LeftTrigger > 0.35f || Raw.RightTrigger > 0.35f;
			const bool bMouseClick = Controller->WasInputKeyJustPressed(EKeys::LeftMouseButton)
				|| Controller->WasInputKeyJustPressed(EKeys::RightMouseButton);
			if (bStickOrTrigger || bMouseClick) { Input.bAttractInterrupt = true; }
		}
	}
	// Pointer actions (mouse and touch through the UI, or the click-through) merge with the device edges, once.
	GTMergeFlowInput(Input, PendingPointer);
	PendingPointer = FGTFlowInput();
	PollFreeFlyInput(Controller, DeltaSeconds, Input);   // ARCADE Free Fly globe: the trackball's travel and its buttons
	ApplyChooseListInput(Input);
	if (LoadGate.IsActive() && (Input.bAnyButton || Input.bStartPress || Input.bConfirm)) { bLoadingClipSkip = true; }   // ARCADE loading cutscene: any button skips the clip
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
	if (Flow.IsModeStage()) { ChoosePinCursor = -1; return; }   // ARCADE: the mode cards use the stick, the pointer and confirm themselves (the controller reads them); no list yet
	if (Flow.GetFreeFly().IsActive()) { ChoosePinCursor = -1; return; }   // ARCADE Free Fly: the globe and the aircraft select read the stick and the pointer themselves too; there is no mission list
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
	// Settings menu targets: handled here, never by the loop.
	if (Target.Kind == EGTUITargetKind::OpenSettings) { if (bClick && SettingsMenuAllowed() && !GTArcadeCabinetProfileOn()) { OpenSettings(); } return; }
	if (Target.Kind == EGTUITargetKind::SettingsClose) { if (bClick) { CloseSettings(); } return; }
	if (Target.Kind == EGTUITargetKind::SettingsQuit && ArcSettings.bOpen && !ArcSettings.bStaff) { return; }   // ARCADE: a player's Settings has no quit
	if (Target.Kind == EGTUITargetKind::SettingsQuit) { if (bClick && bSettingsOpen) { AskToQuitFromSettings(); } return; }
	if (Target.Kind == EGTUITargetKind::SettingsRow && ArcSettings.bOpen && !ArcSettings.bMore)
	{
		// ARCADE Updates page: the three buttons (CHECK FOR UPDATES, INSTALL UPDATE, MORE SETTINGS); a hover highlights, a click presses.
		if (Target.Index == 90) { if (bClick && !Settings.bKiosk) { ArcSettings.IdleSeconds = 0.0; FPlatformProcess::LaunchURL(TEXT("https://github.com/jastman"), nullptr, nullptr); } return; }   // the credit URL: default browser, never in kiosk (plain text there)
		if (Target.Index >= 0 && Target.Index < GTArcade::FSettingsController::RowCount)
		{
			ArcSettings.Cursor = Target.Index;
			if (bClick) { ArcSettings.IdleSeconds = 0.0; HandleArcadeSettingsResult(ArcSettings.Input(0, 0, true, false)); }
		}
		return;
	}
	if (Target.Kind == EGTUITargetKind::SettingsRow)
	{
		if (bSettingsOpen && Target.Index >= 0)   // Index -1 is the panel itself: a click on it does nothing
		{
			SettingsCursor = FMath::Clamp(Target.Index, 0, GTSettingsRowCount - 1);   // hover or click puts the highlight on the row
			if (bClick) { ChangeSetting(SettingsCursor, Target.Direction); }
		}
		return;
	}
	if (bSettingsOpen) { return; }   // nothing under the menu reacts to the pointer
	// [Gemini GEM-30] Handle Esc quit confirmation modal clicks before forwarding to normal screen targets.
	if (Target.Kind == EGTUITargetKind::QuitConfirm)
	{
		if (bClick) { RequestExit(TEXT("quit confirmed")); }
		return;
	}
	if (Target.Kind == EGTUITargetKind::QuitCancel)
	{
		if (bClick) { bQuitConfirmOpen = false; }
		return;
	}
	if (bQuitConfirmOpen) { return; }
	const FGTUIActionResult Result = GTUITargetToAction(Target, bClick);
	GTMergeFlowInput(PendingPointer, Result.Input);
	LastPointerSeconds = RealSeconds;
	if (bClick && (Settings.bFlowShots || Settings.bClickThrough))
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW pointer click: target %d (index %d, direction %d) in state %s"), static_cast<int32>(Target.Kind), Target.Index, Target.Direction, UTF8_TO_TCHAR(GTFlowStateName(Flow.GetState())));
	}
	if (Result.bRequestsQuit)
	{
		// The development-mode quit hint: opens the same confirmation dialog as Esc, never in kiosk mode.
		QuitGuard.bKiosk = Settings.bKiosk;
		if (QuitGuard.AllowsUiQuit()) { bQuitConfirmOpen = true; }
		else { UE_LOG(LogGroundTruth, Warning, TEXT("GTFLOW the quit hint was clicked in kiosk mode: ignored.")); }
	}
}

bool AGTFlowDirector::SettingsMenuAllowed() const
{
	if (Settings.bKiosk || Settings.bFlowAutopilot || bQuitConfirmOpen) { return false; }
	if (Snapshot.Loading.bActive || Snapshot.bAttractDemo) { return false; }
	switch (Flow.GetState())
	{
	case EGTFlowState::Wall: case EGTFlowState::Choose: case EGTFlowState::Brief: case EGTFlowState::Debrief: case EGTFlowState::Recap: return true;
	default: return false;   // never mid-flight: the aircraft keeps reading the sticks
	}
}

void AGTFlowDirector::OpenSettings()
{
	bSettingsOpen = true;
	bSettingsDirty = false;
	SettingsCursor = 0;
}

void AGTFlowDirector::CloseSettings()
{
	if (!bSettingsOpen) { return; }
	bSettingsOpen = false;
	ArcSettings.Close();
	if (bSettingsDirty) { SavePlayerSettings(); }
	bSettingsDirty = false;
}

void AGTFlowDirector::AskToQuitFromSettings()
{
	if (ArcSettings.bOpen && !ArcSettings.bStaff) { return; }   // ARCADE: only the staff (hidden combo) can leave the game from Settings
	// The settings menu's "QUIT [ESC]" button, or Esc inside the menu: save and close the menu, then ask the same "are you sure" question.
	QuitGuard.bKiosk = Settings.bKiosk;
	if (!QuitGuard.AllowsUiQuit()) { return; }
	CloseSettings();
	bQuitConfirmOpen = true;
}

static FString GTPlayerSettingsFile()
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), TEXT("player_settings.txt"));
}

void AGTFlowDirector::LoadPlayerSettings()
{
	FString Text;
	if (FFileHelper::LoadFileToString(Text, *GTPlayerSettingsFile()))
	{
		GTPlayerSettings() = GTPlayerSettingsParse(std::string(TCHAR_TO_UTF8(*Text)));
		UE_LOG(LogGroundTruth, Log, TEXT("Flow: player settings loaded from %s (pitch %s)."), *GTPlayerSettingsFile(), GTPlayerSettings().bInvertPitch ? TEXT("inverted") : TEXT("normal"));
	}
	else
	{
		GTPlayerSettings() = FGTPlayerSettings();   // first run: the defaults (classic inverted pitch)
	}
	ApplyPlayerSettings();
}

void AGTFlowDirector::SavePlayerSettings() const
{
	const FString File = GTPlayerSettingsFile();
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
	if (FFileHelper::SaveStringToFile(FString(UTF8_TO_TCHAR(GTPlayerSettingsSerialize(GTPlayerSettings()).c_str())), *File))
	{
		UE_LOG(LogGroundTruth, Log, TEXT("Flow: player settings saved to %s"), *File);
	}
	else
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("Flow: could not save the player settings to %s"), *File);
	}
}

void AGTFlowDirector::ApplyPlayerSettings() const
{
	// Volumes go through the audio subsystem's own console variables; the pawn reads the rest from GTPlayerSettings() every frame.
	const FGTPlayerSettings& P = GTPlayerSettings();
	auto SetVar = [](const TCHAR* Name, float Value)
	{
		if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name)) { Var->Set(Value, ECVF_SetByGameSetting); }
	};
	SetVar(TEXT("gt.Audio.Master"), static_cast<float>(P.MasterVolume));
	SetVar(TEXT("gt.Audio.Music"), static_cast<float>(P.MusicVolume));
	SetVar(TEXT("gt.Audio.SFX"), static_cast<float>(P.SfxVolume));
}

void AGTFlowDirector::ChangeSetting(int32 Row, int32 Direction)
{
	if (Row < 0 || Row >= GTSettingsRowCount) { return; }
	if (GTSettingsAdjust(GTPlayerSettings(), Row, FMath::Clamp(Direction, -1, 1)))
	{
		bSettingsDirty = true;
		ApplyPlayerSettings();
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW setting changed: %s = %s"), UTF8_TO_TCHAR(GTSettingsRowLabel(Row)), UTF8_TO_TCHAR(GTSettingsRowValue(GTPlayerSettings(), Row).c_str()));
	}
}

void AGTFlowDirector::RunSettingsInput(const FGTFlowInput& In)
{
	if (ArcSettings.bOpen)
	{
		// ARCADE: the staff Settings screen. Page one is the Updates section; page two is the booth's rows below, and Back from it returns to page one.
		if (!ArcSettings.bMore) { RunArcadeSettingsInput(In); return; }
		if (In.bBack) { ArcSettings.bMore = false; ArcSettings.IdleSeconds = 0.0; return; }
		if (In.MoveX != 0 || In.MoveY != 0 || In.bConfirm) { ArcSettings.IdleSeconds = 0.0; }
	}
	if (In.bBack || In.bOpenSettings) { CloseSettings(); return; }
	if (In.MoveY != 0) { SettingsCursor = (SettingsCursor + (In.MoveY > 0 ? -1 : 1) + GTSettingsRowCount) % GTSettingsRowCount; }   // MoveY +1 is up
	if (In.MoveX != 0) { ChangeSetting(SettingsCursor, In.MoveX); }
	if (In.bConfirm) { ChangeSetting(SettingsCursor, 0); }
}

void AGTFlowDirector::RequestExit(const TCHAR* Why)
{
	if (bQuitRequested) { return; }
	bQuitRequested = true;
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW quit requested: %s (%s mode)"), Why, Settings.bKiosk ? TEXT("kiosk") : TEXT("development"));
	if (bSessionActive) { EndSession(true); }
	if (Shots && !bShotsFinished) { bShotsFinished = true; Shots->Finish(false, TEXT("quit requested")); }
	if (WallCapture) { WallCapture->Finish(Why); }
	FPlatformMisc::RequestExit(false);   // the engine's orderly exit path, never a kill
}

void AGTFlowDirector::PushUiExtras(bool bKeyboardActive)
{
	BoardDayPushed = BoardToday();   // "today's top 10" is only right for the day it was built; UpdateQuit re-pushes when the day changes
	// The UI shows the keyboard glyphs while the keyboard is the active device, and a subtle "Esc to quit" hint in development mode only.
	if (UWorld* World = GetWorld())
	{
		if (UGTUISubsystem* Ui = World->GetSubsystem<UGTUISubsystem>())
		{
			FGTUIExtras Extras;
			GTUI::SetCabinetPrompts(GTArcadeCabinetProfileOn());   // ARCADE: the prompts name the cabinet's buttons while its input profile is on (-GTInputProfile=booth: the booth's keys)
			Extras.bKeyboardActive = bKeyboardActive;
			Extras.bShowQuitHint = !Settings.bKiosk;
			Extras.bShowSettingsHint = !Settings.bKiosk && !Settings.bFlowAutopilot && !GTArcadeCabinetProfileOn();   // ARCADE: no SETTINGS chip on the cabinet
			Extras.bHideSecondaryHints = Settings.bKiosk;
			FillArcadeSettingsChip(Extras);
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
	// ARCADE unlock: the unattended check flies the jet once, as soon as the session has earned it, and never picks its card (the last one) while it is locked.
	const int32 Jet = UnlockCardIndex();
	if (Jet >= 0 && !IsCardLocked(Snapshot.Aircraft[static_cast<size_t>(Jet)].Id) && !bUnlockJetFlown) { return Jet; }
	if (Jet >= 0 && Jet == Count - 1 && Count > 1) { return Count > 2 ? AutopilotVisitsDone % (Count - 1) : 0; }
	return Count > 1 ? AutopilotVisitsDone % Count : Flow.DefaultIndex();
}

void AGTFlowDirector::LoadBoard()
{
	FString Text;
	bool bScratchBoard = false;
	const FString File = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), UTF8_TO_TCHAR(GTArcade::kScoresFolder), GTBoardFileName(bScratchBoard));
	if (FFileHelper::LoadFileToString(Text, *File))
	{
		const size_t N = Board.Parse(std::string(TCHAR_TO_UTF8(*Text)));
		Board.Trim();
		UE_LOG(LogGroundTruth, Log, TEXT("Flow: leaderboard loaded, %d rows (%s)."), static_cast<int32>(N), *File);
	}
	else { UE_LOG(LogGroundTruth, Log, TEXT("Flow: no leaderboard file yet (%s): the boards start empty."), *File); }
	// The show (for example a trade show) whose dates switch the Wall to the show's boards as well as all time: DefaultGame.ini [/Script/GroundTruth.GTBooth]
	// BoardEventName, BoardEventStart, BoardEventEnd (YYYY-MM-DD, inclusive, local days). Missing or unreadable: no event, the Wall shows all time only.
	BoardEvent = FGTBoardEvent();
	FString EventName, EventStart, EventEnd;
	if (GConfig && GConfig->GetString(TEXT("/Script/GroundTruth.GTBooth"), TEXT("BoardEventName"), EventName, GGameIni) && !EventName.IsEmpty())
	{
		int32 StartDay = 0, EndDay = 0;
		GConfig->GetString(TEXT("/Script/GroundTruth.GTBooth"), TEXT("BoardEventStart"), EventStart, GGameIni);
		GConfig->GetString(TEXT("/Script/GroundTruth.GTBooth"), TEXT("BoardEventEnd"), EventEnd, GGameIni);
		if (GTParseDay(std::string(TCHAR_TO_UTF8(*EventStart)), StartDay) && GTParseDay(std::string(TCHAR_TO_UTF8(*EventEnd)), EndDay) && EndDay >= StartDay)
		{
			BoardEvent.Name = TCHAR_TO_UTF8(*EventName);
			BoardEvent.StartDay = StartDay;
			BoardEvent.EndDay = EndDay;
			UE_LOG(LogGroundTruth, Log, TEXT("Flow: board event '%s' %s to %s (%s today)."), *EventName, *EventStart, *EventEnd, BoardEvent.Contains(BoardToday()) ? TEXT("includes") : TEXT("does not include"));
		}
		else { UE_LOG(LogGroundTruth, Warning, TEXT("Flow: board event '%s' has unreadable dates ('%s', '%s'; want YYYY-MM-DD, end not before start): no event, all-time boards only."), *EventName, *EventStart, *EventEnd); }
	}
}

void AGTFlowDirector::FillBoardExtras(FGTUIExtras& Extras) const
{
	// ARCADE: the Wall rotates through one page per offered mission (a hard mission must not rank beside an easy one), real rows only. A page is the mission's two boards side by side,
	// THIS WEEK (left) and ALL TIME (right), from the cabinet's own scores (Arcade/GTArcadeBoards.h). Every mission has a page even with no rows yet, so the panel is a fixed size
	// and does not appear, vanish or change shape as scores come in; an empty column shows dashes.
	auto Fill = [](const std::vector<FGTLeaderRow>& Rows)
	{
		std::vector<FGTUILeaderEntry> Out;
		for (const FGTLeaderRow& Row : Rows)
		{
			FGTUILeaderEntry E;
			for (int32 I = 0; I < static_cast<int32>(EGTAircraftId::Count); ++I)
			{
				if (Row.Aircraft == GTAircraftName(static_cast<EGTAircraftId>(I))) { E.Aircraft = static_cast<EGTAircraftId>(I); break; }
			}
			E.Initials = Row.Initials;
			E.FlightSeconds = Row.FlightSeconds;
			E.SeenSeconds = Row.SeenSeconds;
			E.Points = Row.Points;
			Out.push_back(E);
		}
		return Out;
	};
	for (const FGTAircraftChoice& Card : Snapshot.Aircraft)
	{
		if (Card.MissionId.empty()) { continue; }
		if (GTArcade::IsRepeatMission(Snapshot.Aircraft, static_cast<size_t>(&Card - Snapshot.Aircraft.data()))) { continue; }   // ARCADE guest aircraft: two cards, one mission, one board (Arcade/GTArcadeGuest.h)
		// "New York City", "Waimea Canyon": the place name up to its first comma (the display names carry a region after it).
		std::string Place = Card.PlaceName.empty() ? Card.MissionName : Card.PlaceName;
		const size_t Comma = Place.find(',');
		if (Comma != std::string::npos) { Place.resize(Comma); }
		FGTUILeaderPage Page;
		Page.Title = Place + ", " + GTUI::DifficultyOf(Card.Name);   // "Waimea Canyon, MEDIUM"
		Page.Rows = Fill(Board.TopWeek(Card.MissionId, GTBoardDifficulty(), GTArcade::kBoardShown));
		Page.Rows2 = Fill(Board.TopAllTime(Card.MissionId, GTBoardDifficulty(), GTArcade::kBoardShown));
		Extras.LeaderPages.push_back(std::move(Page));
	}
}

void AGTFlowDirector::RecordBoardRow()
{
	const FGTDebriefData& D = Snapshot.Debrief;
	if (bBoardRowAdded || !D.bValid) { return; }
	bBoardRowAdded = true;
	FGTLeaderRow Row;
	Row.Aircraft = CachedSummary.AircraftId;
	Row.Initials = Flow.GetInitials();   // the controller's own letters: the snapshot's copy is a frame old when the last press both set a letter and finished the entry
	Row.Points = D.ScorePoints;
	Row.FlightSeconds = D.FlightSeconds;
	Row.SeenSeconds = D.ExposureSeconds;
	Row.Code = Log.GetShortCode();
	Row.Day = BoardToday();
	// The mission is what a board is keyed on (a hard mission must not rank beside an easy one): the run's own id, else the loaded mission's.
	Row.Mission = !CachedSummary.MissionId.empty() ? CachedSummary.MissionId : ((Pawn.IsValid() && Pawn->HasMission()) ? Pawn->GetMission()->MissionId : std::string());
	Row.Difficulty = GTBoardDifficulty();   // ARCADE: the other half of the board's key
	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), UTF8_TO_TCHAR(GTArcade::kScoresFolder));
	IFileManager::Get().MakeDirectory(*Directory, true);
	// 2026-11-19 (Jake: crashed flights get a QR too): every flight with a valid debrief, crashed or not, is appended to flights.tsv, which the booth
	// follow-up uploader reads so its /f/<code> page exists. Only a completed flight is ranked: the leaderboard file and the board stay as before.
	// ARCADE: no uploader and no QR page, so the feed is not written (GTArcade::kWriteFollowUpFeeds).
	if (GTArcade::kWriteFollowUpFeeds)
	{
		const FString FlightsFile = FPaths::Combine(Directory, TEXT("flights.tsv"));
		FString Existing;
		FFileHelper::LoadFileToString(Existing, *FlightsFile);
		if (Existing.IsEmpty()) { Existing = TEXT("# groundtruth flights 1: aircraft, initials, points, flight_seconds, seen_seconds, code, day, outcome_id (1 = complete; unranked unless 1)\n"); }
		FGTLeaderboard Single;
		Single.Add(Row);
		FString Line = UTF8_TO_TCHAR(Single.Serialize(false).c_str());   // seven columns, then the outcome: the follow-up uploader reads flights.tsv by position
		const int32 NewLine = Line.Find(TEXT("\n"));      // drop Serialize()'s header line, keep the one row
		Line = NewLine != INDEX_NONE ? Line.Mid(NewLine + 1).TrimEnd() : FString();
		if (!Line.IsEmpty()) { FFileHelper::SaveStringToFile(Existing + Line + FString::Printf(TEXT("\t%d\n"), static_cast<int32>(D.Outcome)), *FlightsFile); }
	}
	if (D.Outcome != EGTRunOutcome::Complete) { return; }   // ranked board: completed flights only
	// WINDOWS-FIX 2026-12-02: scripted runs (-GTFlowAutopilot soaks and stills, -GTInputScript shots) are never visitors. Their identical "BAA" rows (34513, 35258,
	// 31843 ...) filled all ten slots of the Wall's "Today's top 10", so real visitors' scores never showed. They stay in flights.tsv (above), not on the board.
	FString ScriptPath;
	const bool bScriptedRun = Settings.bFlowAutopilot || (FParse::Value(FCommandLine::Get(), TEXT("-GTInputScript="), ScriptPath) && !ScriptPath.IsEmpty());
	bool bScratchBoard = false;
	const FString BoardFile = GTBoardFileName(bScratchBoard);   // ARCADE checks: -GTScoresFile=<name> is a scratch board, the one place a scripted run may save its row
	if (bScriptedRun && !bScratchBoard)
	{
		UE_LOG(LogGroundTruth, Log, TEXT("Flow: scripted run (autopilot or input script): row for %s, %d points kept out of the ranked leaderboard."), UTF8_TO_TCHAR(Row.Aircraft.c_str()), Row.Points);
		return;
	}
	Board.Add(Row);
	const FString File = FPaths::Combine(Directory, BoardFile);
	// ARCADE: saved through a temporary file and a rename, so a cabinet switched off at the wall in the middle of a write cannot leave half a board behind.
	const FString TempFile = File + TEXT(".tmp");
	if (FFileHelper::SaveStringToFile(FString(UTF8_TO_TCHAR(Board.Serialize().c_str())), *TempFile) && IFileManager::Get().Move(*File, *TempFile, true, true))
	{
		UE_LOG(LogGroundTruth, Log, TEXT("Flow: leaderboard row added (%s %s, %d points, mission %s, difficulty %s) and saved to %s"), UTF8_TO_TCHAR(Row.Aircraft.c_str()), UTF8_TO_TCHAR(Row.Initials.c_str()),
			Row.Points, UTF8_TO_TCHAR(Row.Mission.c_str()), UTF8_TO_TCHAR(Row.Difficulty.c_str()), *File);
	}
	else { UE_LOG(LogGroundTruth, Warning, TEXT("Flow: the leaderboard could not be saved to %s (the row stays on the board until the game closes)."), *File); }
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
	const int32 ChipKey = (bArcChipFocus ? 1 : 0) | (ArcadeChipFocusable() ? 2 : 0);   // ARCADE: the SETTINGS item's look
	if (bKeyboardNow != bKeyboardActiveLast || !bExtrasPushed || BoardToday() != BoardDayPushed || ChipKey != ArcChipPushedKey)
	{
		bKeyboardActiveLast = bKeyboardNow;
		bExtrasPushed = true;
		ArcChipPushedKey = ChipKey;
		PushUiExtras(bKeyboardActiveLast);
	}
	if (Reason == EGTQuitReason::StaffChord)
	{
		RequestExit(TEXT("staff chord held for 2 s"));
	}
	else if (Reason == EGTQuitReason::DevEscape)
	{
		// [Gemini GEM-30] Require confirmation on Esc before quitting (Esc again cancels; Enter/A confirms).
		// Esc always asks to quit, on every screen and inside the settings menu (its "QUIT [ESC]" button): the menu closes (and saves) and the question opens.
		// The settings menu opens with Tab, the pad's Start, or the SETTINGS button; B, Tab, Start or DONE close it.
		if (bQuitConfirmOpen) { bQuitConfirmOpen = false; }
		else if (bSettingsOpen) { AskToQuitFromSettings(); }
		else { bQuitConfirmOpen = true; }
	}
}

void AGTFlowDirector::ConfigureCursor(APlayerController* Controller, float RealDt)
{
	(void)RealDt;
	if (!Controller) { return; }
	if (!bCursorConfigured)
	{
		bCursorConfigured = true;
		// [Gemini GEM-UI] One-time click/mouseover enablement only; FGTUIHost::UpdateCursor is the single owner of cursor visibility and input mode (fixes dueling cursor bug).
		Controller->bEnableClickEvents = true;
		Controller->bEnableMouseOverEvents = true;
	}
}

void AGTFlowDirector::BeginSession()
{
	// -GTStartFpv (review runs, 2026-11-30): start in first person even under the autopilot, to capture the first-person HUD and the FPV props.
	if (Pawn.IsValid()) { Pawn->SetFirstPerson((GTPlayerSettings().bStartInCockpit && !Settings.bFlowAutopilot) || FParse::Param(FCommandLine::Get(), TEXT("GTStartFpv"))); }
	bSessionActive = true;
	bAttractSession = Flow.IsAttractDemo();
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
	if (GTArcade::kWriteFollowUpFeeds && bWriteLog && bSessionActive && bMissionLoadedForSession)   // ARCADE: the per-session JSON is the uploader's feed for the QR page; not written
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
	const int32 SelIdx = Flow.GetSelectedIndex();
	// [Gemini GEM-UI] Load the exact selected MissionId (supports multiple missions per aircraft, e.g. Manhattan & Zion for LANTERN) unless pinned by gt.Mission.
	FString TargetMissionId = Settings.MissionId;
	if (TargetMissionId.IsEmpty() && SelIdx >= 0 && static_cast<size_t>(SelIdx) < OfferedMissionIds.size())
	{
		TargetMissionId = FString(UTF8_TO_TCHAR(OfferedMissionIds[static_cast<size_t>(SelIdx)].c_str()));
	}
	if (!Pawn->LoadMission(FString(UTF8_TO_TCHAR(GTAircraftName(Id))), TargetMissionId))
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
	bSceneTarget = false;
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
		// A real building in the map (splat_targets.json "scene_target": true, Glass Canyon's tower): there is no splat, but the layout's volumes ghost over the building in the
		// Scan and the Debrief and stay hidden otherwise, exactly as over a splat (UpdateCompoundColours); the Acquire eye and the finale marker follow the same flag.
		bSceneTarget = bFromLayout && AGTSplatTargetActor::LoadIsSceneTarget(FString(UTF8_TO_TCHAR(M.MissionId.c_str())));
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
	SplatActor = Splat;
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
	const std::vector<EGTAircraftId>& FinishedList = Flow.GetFinished();
	for (size_t EntryIdx = 0; EntryIdx < FinishedList.size(); ++EntryIdx)
	{
		const EGTAircraftId Id = FinishedList[EntryIdx];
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
		// [Gemini GEM-UI] Bind each card to its specific offered MissionId so multi-mission aircraft (LANTERN: Manhattan + Zion) each get a distinct card & pin.
		Card.MissionId = EntryIdx < OfferedMissionIds.size() ? OfferedMissionIds[EntryIdx] : GTChooseMissionIdForAircraft(Listing, Spec.Name, !Settings.bPreferSynthetic);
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
		// ARCADE guest aircraft (Arcade/GTArcadeGuest.h): WREN's card flies another aircraft's mission, so it is a second row of that site, named for the aircraft on the card.
		const bool bGuest = !bLocked && AircraftIndex >= 0 && static_cast<size_t>(AircraftIndex) < Snapshot.Aircraft.size() && GTArcade::IsGuestOf(Snapshot.Aircraft[static_cast<size_t>(AircraftIndex)].Id, L.MissionId);
		for (const FGTGlobePin& Have : GlobePins) { if (!bGuest && Have.MissionId == L.MissionId) { return; } }
		// ARCADE unlock: ANTIPODE's mission starts 3 km from HALCYON's (the same valley); it is a row of its own all the same.
		const bool bOwnRow = GTArcade::IsUnlockAircraft(L.AircraftId);
		// Two sites within 30 km (a placeholder next to the real mission of the same place) would draw one on top of the other: keep the first.
		for (const std::pair<double, double>& P : GlobePinLatLon)
		{
			const double DLat = (P.first - L.OriginLatDeg) * 111.0;
			const double DLon = GTGlobe::LonDelta(L.OriginLonDeg, P.second) * 111.0 * std::cos(L.OriginLatDeg * GTGlobe::kDeg);
			if (!bGuest && !bOwnRow && std::hypot(DLat, DLon) < 30.0) { return; }
		}
		FGTGlobePin Pin;
		Pin.Label = !L.PinLabel.empty() ? L.PinLabel : L.DisplayName;
		Pin.AircraftName = bGuest ? Snapshot.Aircraft[static_cast<size_t>(AircraftIndex)].Name : L.AircraftId;
		Pin.MissionId = L.MissionId;
		Pin.AircraftIndex = bLocked ? -1 : AircraftIndex;
		Pin.bLocked = bLocked;
		GlobePins.push_back(Pin);
		GlobePinLatLon.emplace_back(L.OriginLatDeg, L.OriginLonDeg);
	};
	for (size_t I = 0; I < Snapshot.Aircraft.size(); ++I)
	{
		for (const FGTMissionListing& L : Listing) { if (L.MissionId == Snapshot.Aircraft[I].MissionId) { Push(L, static_cast<int>(I), IsCardLocked(Snapshot.Aircraft[I].Id)); } }   // ARCADE unlock: ANTIPODE's row is listed LOCKED until the session earns it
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
	// 2026-12-01 (Jake: "locked/unfinished missions shouldn't appear on the mission select screen"): locked pins are listed only with -GTShowLockedMissions.
	if (!FParse::Param(FCommandLine::Get(), TEXT("GTShowLockedMissions"))) { return; }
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
	if (Settings.bGates) { for (const FGTGate& Gt : M.Spec.Gates) { B.Gates.push_back({Gt.CentreM.X, Gt.CentreM.Y}); } }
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

void AGTFlowDirector::PopulateBriefPreviewFromSelection()
{
	// [Gemini GEM-R2] Populate Snapshot.Mission from the chosen listing entry on Choose -> Brief BEFORE LoadMissionForSelection() runs.
	FGTMissionBrief Preview;
	const int32 SelIdx = Flow.GetSelectedIndex();
	if (SelIdx >= 0 && static_cast<size_t>(SelIdx) < Snapshot.Aircraft.size())
	{
		const FGTAircraftChoice& Choice = Snapshot.Aircraft[static_cast<size_t>(SelIdx)];
		Preview.bValid = true;
		Preview.MissionId = Choice.MissionId;
		Preview.DisplayName = Choice.PlaceName.empty() ? Choice.MissionName : Choice.PlaceName;
		Preview.MissionName = Preview.DisplayName;
		Preview.DeveloperName = Choice.MissionName;
		Preview.AircraftName = Choice.Name;
		Preview.RouteLengthM = Choice.MissionLengthM;
		Preview.ParSeconds = Choice.ParSeconds;
		Preview.ObjectiveText = "Reach the relay and scan the site.";
		for (const FGTMissionListing& Entry : Listing)
		{
			if (Entry.MissionId != Choice.MissionId) { continue; }
			if (!Entry.DisplayName.empty()) { Preview.DisplayName = Entry.DisplayName; Preview.MissionName = Entry.DisplayName; }
			Preview.Label = Entry.PinLabel;
			Preview.bSynthetic = Entry.bSynthetic;
			if (Entry.RouteLengthM > 0.0) { Preview.RouteLengthM = Entry.RouteLengthM; }
			if (Entry.ParSeconds > 0.0) { Preview.ParSeconds = Entry.ParSeconds; }
			break;
		}
	}
	Snapshot.Mission = Preview;
}

void AGTFlowDirector::CaptureResult(bool bAborted)
{
	if (!Pawn.IsValid() || bResultCaptured) { return; }
	const FGTFlightRun& Run = Pawn->GetRun();
	CachedSummary = Run.GetSummary();
	GTApplyAcquisition(CachedSummary, Flow.GetAcquisitionResult(), Flow.AcquisitionAttempted());   // the relay award, the acquisition points and the saved track all see it
	if (bSessionActive) { Log.RecordAcquisition(CachedSummary.bAcquisitionAttempted, CachedSummary.AcquisitionEntered, CachedSummary.AcquisitionPoints); }
	if (bAborted && CachedSummary.Outcome == EGTRunOutcome::None) { CachedSummary.Outcome = EGTRunOutcome::TimedOut; }
	CachedTrack = Run.GetTrack();
	GTBuildDebrief(CachedSummary, CachedTrack, Structures, Snapshot.Debrief);
	if (CachedSummary.Outcome == EGTRunOutcome::Complete)
	{
		// ARCADE: the rank on this mission's all-time board at this difficulty (the board the Wall lists), from the real leaderboard; only a completed run is ranked.
		// (The booth showed the rank among today's flights of the aircraft.)
		const std::string BoardMission = !CachedSummary.MissionId.empty() ? CachedSummary.MissionId : (Pawn->HasMission() ? Pawn->GetMission()->MissionId : std::string());
		Snapshot.Debrief.bRankKnown = true;
		Snapshot.Debrief.Rank = Board.RankAllTime(BoardMission, GTBoardDifficulty(), Snapshot.Debrief.ScorePoints, Snapshot.Debrief.FlightSeconds);
		Snapshot.Debrief.RankWeek = Board.RankWeek(BoardMission, GTBoardDifficulty(), Snapshot.Debrief.ScorePoints, Snapshot.Debrief.FlightSeconds);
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
		int Overlays = 0;
		if (UWorld* World = GetWorld())
		{
			for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
			{
				TArray<UCesiumRasterOverlay*> TilesetOverlays;
				It->GetComponents<UCesiumRasterOverlay>(TilesetOverlays);
				for (const UCesiumRasterOverlay* Overlay : TilesetOverlays) { if (Overlay && Overlay->IsActive()) { ++Overlays; } }
				USceneComponent* TilesetRoot = It->GetRootComponent();
				if (!TilesetRoot) { continue; }
				TArray<USceneComponent*> ChildComps;
				TilesetRoot->GetChildrenComponents(false, ChildComps);
				for (const USceneComponent* Child : ChildComps) { if (Child && Child->IsVisible()) { ++Count; } }
			}
		}
		TilesLoadedNow = Count;
		if (bSessionActive)
		{
			Log.RecordTiles(Count);
			if (Count > 0)
			{
				Log.RecordImagery(Overlays);
				if (UWorld* World = GetWorld())
				{
					if (const ACesiumGeoreference* Geo = ACesiumGeoreference::GetDefaultGeoreference(World))
					{
						Log.RecordGeoreference(Geo->GetOriginLatitude(), Geo->GetOriginLongitude());
					}
					for (TActorIterator<ACesiumSunSky> Sky(World); Sky; ++Sky)
					{
						if (!Sky->IsHidden()) { Log.RecordSunSky(Sky->SolarTime); break; }
					}
				}
			}
		}
	}
	if (bSessionActive) { Log.Advance(DeltaSeconds); Log.RecordSplatFrame(DeltaSeconds, bSplatShowing);
		if (bSplatShowing && SplatActor.IsValid()) { Log.RecordTerrainClipFrame(DeltaSeconds, SplatActor->GetTerrainClipRadiusM()); } }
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
	X.AcquireEyeAddM = CompoundData.AcquireEyeAddM;
	X.AcquireBackM = CompoundData.AcquireBackM;
	X.AcquireStencilM = CompoundData.AcquireStencilM;
	X.AcquireMarginM = CompoundData.AcquireMarginM;
	X.RecapRadiusM = CompoundData.RecapRadiusM;
	X.RecapHeightM = CompoundData.RecapHeightM;
	X.RecapLookM = CompoundData.RecapLookM;
	X.StartHeadingRadians = M.Spec.StartHeadingRadians;
	X.ScanStartAngleRadians = ScanStartAngle;
	X.Ground = Pawn->GetGroundQuery();
	X.DropSeconds = Config.DropSeconds;
	X.ScanSeconds = Config.ScanSeconds;
	double StartGround = MapCenter.Z;
	if (X.Ground) { X.Ground->GetGroundHeightM(M.Spec.StartEastM, M.Spec.StartNorthM, StartGround); }
	X.Start = FGTVec3(M.Spec.StartEastM, M.Spec.StartNorthM, StartGround);
	if (M.Spec.bFreeFly) { X.Start.Z = StartGround + std::max(0.0, M.Spec.StartAglM - 560.0); }   // ARCADE Free Fly: the ground here is the flat safety floor far below; the dive (it ends 600 m over X.Start) ends just above the aircraft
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
		// [Gemini GEM-R2] Pre-load Brief (Choose -> Brief -> Drop) showcases the live Cesium globe smoothly; crash-retry Brief keeps BriefShot/BriefHolo.
		if (!bMissionLoadedForSession)
		{
			OutPose = GTShots::ChooseShot(X, WallClockSeconds);
			return true;
		}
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
		// The takeoff beat: the camera eases from the Brief view to the active flight view (chase or 1st-person; the pawn keeps both warm), then holds there for the
		// countdown, so the hand-over to Fly is the same picture. The aircraft stays on its rails until the countdown ends.
		OutPose = Pawn->GetActiveFlightPose();
		if (UGTArcadeVersusSubsystem* VersusCine = GetWorld() ? GetWorld()->GetSubsystem<UGTArcadeVersusSubsystem>() : nullptr)   // ARCADE Versus: the 3-2-1 cuts between the two pilots
		{
			FGTChaseCameraPose Cine;
			if (VersusCine->GetLaunchPose(Cine)) { OutPose = Cine; }
		}
		ApplyGhostIntroPose(OutPose);   // ARCADE: while the ghost intro runs the camera is on the ghost aircraft (Flow/GTFlowDirectorArcadeCamera.cpp)
		return true;
	case EGTFlowState::Acquire:
		// Over the shoulder, locked on the compound (Jake, 2026-11-13): the aircraft is frozen on its rails here, so the pose is a pure function of
		// its position and the target; the ring UI is drawn around screen centre where the target sits.
		{
			GTShots::FGTShotClearance AcquireClearance;   // the booth default unless the target's scan layout asks for a tighter one (a street between walls: acquire_stencil_m, acquire_margin_m)
			if (X.AcquireStencilM > 0.0) { AcquireClearance.StencilRadiusM = X.AcquireStencilM; }
			if (X.AcquireMarginM > 0.0) { AcquireClearance.MarginM = X.AcquireMarginM; }
			OutPose = GTShots::AcquireShot(Pawn->GetRun().GetPositionM(), X.ScanCenter + FGTVec3(0.0, 0.0, 0.5 * X.MastTopM), AcquireHeading, Flow.GetStateSeconds(), X.Ground, AcquireClearance, X.AcquireEyeAddM, X.AcquireBackM);
		}
		return true;
	case EGTFlowState::Scan: OutPose = GTShots::ScanShot(X, Flow.GetStateSeconds() / Config.ScanSeconds); return true;
	case EGTFlowState::Debrief:
		{
			// ARCADE Versus results: the camera orbits the winner (Arcade/GTArcadeVersus.h WinCamPose).
			FGTVec3 WinEye, WinAim;
			if (GTArcade::Versus::WinCamPose(GTArcade::Versus::StatusRef(), Flow.GetStateSeconds(), WinEye, WinAim)) { OutPose = GTShots::LookAt(WinEye, WinAim, 60.0); return true; }
		}
		OutPose = GTShots::DebriefShot(X); return true;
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
		Pawn->SetFpvAllowsHide(State == EGTFlowState::Fly || State == EGTFlowState::Launch);
		const bool bAircraftVisible = (State == EGTFlowState::Brief || State == EGTFlowState::Launch || State == EGTFlowState::Fly || State == EGTFlowState::Acquire || State == EGTFlowState::Scan || State == EGTFlowState::Debrief)
			&& !(State == EGTFlowState::Debrief && Pawn->DidCrash() && !Pawn->IsVersusWinner());   // a crashed aircraft is not shown again (the impact effect played in the Fly view)
		Pawn->SetAircraftVisible(bAircraftVisible && bMissionLoadedForSession && !(State == EGTFlowState::Brief && IsBriefHoloBuilt()));   // the hologram has its own blue drone
		// A building target: the finale marker (dome, ring, beam at the relay) is the way in during the flight and would only draw over the tower once the scan starts.
		Pawn->SetFinaleSuppressed(bSceneTarget && (State == EGTFlowState::Acquire || State == EGTFlowState::Scan || State == EGTFlowState::Debrief || State == EGTFlowState::Recap));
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
// 2026-11-30 (Jake: "loading missions takes too long ... improve loading speeds by at least 50%"). Measured on the Halcyon Drop the same day: the gate timed out at 30 s
// with World Terrain at 77 % (no request cache) and needed 18.8 s to reach 85 % with it.
// The streaming boost below is OFF by default: in interleaved A/B runs (packaged, Halcyon, same build) 48 / 32 parallel loads HALVED the frame rate during the load
// (about 80 -> 40 fps: more tiles finishing per frame on the game thread) and reached 50 % later (16-20 s against 7-8 s), so the 18 / 12 flight limits stay.
static TAutoConsoleVariable<int32> CVarGTLoadBoostTileLoads(TEXT("gt.Flow.LoadBoostTileLoads"), 0, TEXT("Parallel tile loads per tileset while a loading screen or preload runs (the flight profile keeps 18). 0 = no boost (default: 48 halved the frame rate and slowed the load)."));
static TAutoConsoleVariable<int32> CVarGTLoadBoostOverlayLoads(TEXT("gt.Flow.LoadBoostOverlayLoads"), 0, TEXT("Parallel imagery (raster overlay) tile loads while a loading screen or preload runs (the flight profile keeps 12). 0 = no boost (default)."));
static TAutoConsoleVariable<int32> CVarGTPrestream(TEXT("gt.Flow.Prestream"), 1, TEXT("1 = Choose and Brief stream the highlighted / chosen mission's start area before the Drop loads it."));
static TAutoConsoleVariable<float> CVarGTGlobeSettleMaxSeconds(TEXT("gt.Flow.GlobeSettleMaxSeconds"), 10.0f, TEXT("Choose/Brief: longest wait, in seconds, for the globe's own tiles before the mission prestream views start anyway."));
// The Brief now comes BEFORE the Drop (Choose -> Brief -> Drop -> Launch), so the Brief camera is never on screen after the mission gate; its preload view only
// competed with the views that are (one of four). 1 restores it.
static TAutoConsoleVariable<int32> CVarGTPreloadBriefView(TEXT("gt.Flow.PreloadBriefView"), 0, TEXT("1 = the mission load gate also streams the Brief hologram camera's view (only useful when the Brief follows the Drop)."));
// The load is game-thread bound (the A/B above: half the frame rate, half the speed). Behind the fully opaque loading cover nothing of the 3D world is visible, so its
// render is skipped (the Slate UI still draws) and the booth's 60 fps cap (booth_launch_win.ps1: t.MaxFPS 60) is lifted, giving Cesium more ticks per second.
// Tile selection uses the camera poses, not the rendered image, and occlusion culling is off (CesiumRuntimeSettings EnableExperimentalOcclusionCullingFeature unset).
static TAutoConsoleVariable<int32> CVarGTLoadSkipWorldRender(TEXT("gt.Flow.LoadSkipWorldRender"), 1, TEXT("1 = skip the 3D world render while the loading cover is fully opaque."));
static TAutoConsoleVariable<float> CVarGTLoadMaxFps(TEXT("gt.Flow.LoadMaxFps"), 240.0f, TEXT("t.MaxFPS while the loading cover is fully opaque (restored after); < 0 = leave the cap alone, 0 = uncapped."));
// Idle autoplay timeout: < 0 uses the default (300 s); 0 disables; > 0 sets explicit seconds. See GTResolveIdleAttractSeconds.
static TAutoConsoleVariable<float> CVarGTIdleAttractSeconds(TEXT("gt.Flow.IdleAttractSeconds"), -1.0f, TEXT("Seconds on the Wall without visitor input before the booth flies an unattended attract run (-1 = 300 s, 0 = off)."));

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
	if (M.Spec.bFreeFly && Flow.IsFreeFly() && !Pawn->GetRun().GetSpec().IsFixedWing()
		&& Flow.GetFreeFly().Place().CopterStart.AglM > 0.0)
	{
		// Looking down from the open sky keeps terrain and building meshes at the probe site in view even if the street-level chase camera is occluded.
		const FGTVec3 Start = Pawn->GetRun().GetPositionM();
		AddPose(GTShots::LookAt(Start + FGTVec3(0.0, 0.0, 230.0), Start, 90.0, FGTVec3(0.0, 1.0, 0.0)));
	}
	// The Brief camera (2026-11-19): the hologram terrain copy is hidden through the Drop and the swap needs it loaded where the Brief looks, so the Brief pose is a
	// preload view too (the same chase pose as ComputeStatePose, without the terrain lift: a small margin on the eye instead). Off by default since 2026-11-30 (gt.Flow.PreloadBriefView).
	if (CVarGTPreloadBriefView.GetValueOnGameThread() != 0 && IsBriefHoloBuilt())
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
	if (bRoute && Route.size() >= 2 && X.Ground && MaxRouteViews > 0 && !M.Spec.bFreeFly)   // ARCADE Free Fly: no route to stream along (its ground is the flat safety floor, often under the terrain)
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
	LoadMilestone = 0;
	bLoadingClipSkip = false;   // ARCADE loading cutscene: the press that started this load is not a skip
	bLoadingClipHold = false;
	LoadingClipHoldSeconds = 0.0;
	if (Reason == EGTLoadReason::Mission)
	{
		TArray<FCesiumCamera> Views;
		BuildPreloadViews(Views, false);   // staged: the route views follow once the gate opened
		Preload.SetViews(GetWorld(), Views);   // replaces the Choose/Brief prestream views (their tiles stay resident)
		PrestreamMissionId.clear();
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
			FGTLoadSample Sample = FGTWorldPreload::Sample(World, bSupport);
			if (LoadGate.GetReason() == EGTLoadReason::Mission && bFreeFlyCopterStartPending && Pawn.IsValid())
			{
				const TOptional<float> CollisionProgress = Pawn->FreeFlyCopterSpawnLoadProgress();
				if (CollisionProgress.IsSet())
				{
					Sample.MinProgress = Sample.TilesetCount > 0 ? FMath::Min(Sample.MinProgress, static_cast<double>(CollisionProgress.GetValue())) : CollisionProgress.GetValue();
					++Sample.TilesetCount;
					Sample.bSupportReady &= CollisionProgress.GetValue() >= 100.0f;
				}
			}
			const bool bGateReady = LoadGate.Tick(Step, Sample);
			{
				// GTLOADSTAT (2026-11-30): when the tiles crossed 50 / 85 / 95 %, to compare loads run to run without the 5 s GTLOADPROGRESS sampling.
				static const double Milestones[] = { 50.0, 85.0, 95.0 };
				while (LoadMilestone < static_cast<int32>(UE_ARRAY_COUNT(Milestones)) &&LoadGate.LastProgress() >= Milestones[LoadMilestone])
				{
					UE_LOG(LogGroundTruth, Display, TEXT("GTLOADSTAT %s gate: tiles %.0f%% after %.1f s"), LoadGate.GetReason() == EGTLoadReason::Mission ? TEXT("mission") : TEXT("launch"), Milestones[LoadMilestone], LoadGate.ElapsedSeconds());
					++LoadMilestone;
				}
			}
			if (bGateReady)
			{
				if (LoadGate.GetReason() == EGTLoadReason::Mission) { ResolveFreeFlyCopterStart(); }
				LoadRevealSeconds = 0.0;
				if (LoadGate.GetReason() == EGTLoadReason::Mission && Preload.HasViews())
				{
					TArray<FCesiumCamera> All;
					BuildPreloadViews(All, true);   // stage 2: along-route views stream in the background while the player flies
					Preload.SetViews(World, All);
					UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW preload stage 2: %d view(s)"), All.Num());
				}
				UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW load gate ready after %.1f s%s (tiles %.1f%%)"), LoadGate.ElapsedSeconds(), LoadGate.TimedOut() ? TEXT(" (TIMED OUT: continuing with what is loaded)") : LoadGate.Stalled() ? TEXT(" (STALLED: released)") : TEXT(""), LoadGate.LastProgress());
			}
		}
		else
		{
			// ARCADE loading cutscene: a clip that has not played to its end holds the reveal (the world is ready underneath; the cover stays). The UI clears the hold when the clip ends or
			// is skipped; the limit below is only a guard against a UI that never does.
			constexpr double kMaxClipHoldSeconds = 45.0;
			if (bLoadingClipHold && LoadingClipHoldSeconds < kMaxClipHoldSeconds)
			{
				LoadingClipHoldSeconds += Step;
				if (LoadingClipHoldSeconds >= kMaxClipHoldSeconds) { UE_LOG(LogGroundTruth, Warning, TEXT("GTFLOW loading clip hold released after %.0f s (the UI never ended the clip)"), kMaxClipHoldSeconds); }
			}
			else
			{
				LoadRevealSeconds += Step;
				if (LoadRevealSeconds >= GTLoadRevealSeconds) { LoadGate.End(); LoadRevealSeconds = -1.0; }
			}
		}
	}
	else { bLoadingClipHold = false; }
	// [Gemini GEM-UI] 60 FPS win: clear all virtual preload cameras as soon as Fly begins (eliminates off-axis Cesium tile rendering & VSM overflow during flight).
	// 2026-11-30: Choose is no longer in this list: it swaps the Wall views for the prestream of the highlighted mission instead (UpdatePrestream).
	if (Preload.HasViews() && (State == EGTFlowState::Fly || State == EGTFlowState::Acquire
		|| State == EGTFlowState::Scan || State == EGTFlowState::Debrief || State == EGTFlowState::Recap))
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW preload cleared on state %s"), UTF8_TO_TCHAR(GTFlowStateName(State)));
		Preload.Clear(World);
		PrestreamMissionId.clear();
	}
	// 2026-12-01 (Jake: "globe maps dont seem to be loading ... entire globe map should show on mission picker screen"): the preload / prestream views are virtual cameras
	// at ground level over the mission; their (many, near) tile requests ran ahead of the main camera's far globe tiles in Cesium's load queue, so Choose and Brief showed a
	// blue ball with only the mission's patch textured (packaged stills 20261201-143307 vs 20261201-143627 with both preloads off). Now the globe screens start with no extra
	// views, wait until the globe's own tiles are resident (or gt.Flow.GlobeSettleMaxSeconds), and only then prestream the mission.
	const bool bGlobeUp = State == EGTFlowState::Choose || (State == EGTFlowState::Brief && !bMissionLoadedForSession);
	if (State == EGTFlowState::Wall) { bGlobeSettled = false; GlobeSettleSeconds = 0.0; }
	else if (bGlobeUp && !bGlobeSettled && !LoadGate.IsActive())
	{
		GlobeSettleSeconds += FMath::Clamp(RealDt, 0.0f, 1.0f);
		if (Preload.HasViews()) { Preload.Clear(World); PrestreamMissionId.clear(); }   // the Wall's views must not follow the visitor onto the globe
		const double MaxWait = FMath::Max(0.0f, CVarGTGlobeSettleMaxSeconds.GetValueOnGameThread());
		// Cesium reports the previous views' progress for a moment after the camera moves, so a short warm-up comes first (the same trap as the load gate's first ticks).
		const FGTLoadSample Globe = GlobeSettleSeconds >= 0.75 ? FGTWorldPreload::Sample(World, true) : FGTLoadSample();
		const bool bResident = GlobeSettleSeconds >= 0.75 && Globe.TilesetCount > 0 && Globe.MinProgress >= 99.0;
		if (bResident || GlobeSettleSeconds >= MaxWait)
		{
			bGlobeSettled = true;
			UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW globe settled after %.1f s (tiles %.1f%%)%s: mission prestream may start"), GlobeSettleSeconds, Globe.MinProgress, bResident ? TEXT("") : TEXT(" (TIMED OUT)"));
		}
	}
	if ((State == EGTFlowState::Choose || State == EGTFlowState::Brief) && !LoadGate.IsActive())
	{
		if (bGlobeSettled || !bGlobeUp) { UpdatePrestream(World, RealDt); }
	}
	else if (State == EGTFlowState::Wall && !PrestreamMissionId.empty())
	{
		Preload.Clear(World);   // back at the Wall: its own preload (below) takes over
		PrestreamMissionId.clear();
	}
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
	// More parallel tile requests while anything is being preloaded or a loading screen is up; the flight limits come back when the preload is cleared at Fly.
	const int32 BoostTiles = CVarGTLoadBoostTileLoads.GetValueOnGameThread(), BoostOverlays = CVarGTLoadBoostOverlayLoads.GetValueOnGameThread();
	Preload.SetStreamingBoost(World, (LoadGate.IsActive() || Preload.HasViews()) && (BoostTiles > 0 || BoostOverlays > 0), BoostTiles, BoostOverlays);
	UpdateLoadRender(World);
}

void AGTFlowDirector::UpdateLoadRender(UWorld* World)
{
	// Fully opaque = the gate is still loading and (for a mission load) the cover has finished its 0.3 s fade-in over the globe (GTUIScreensLoading.cpp).
	// The render comes back on the tick the gate is ready, before the reveal starts dissolving the cover.
	const bool bOpaque = LoadGate.IsActive() && !LoadGate.IsReady() && (LoadGate.GetReason() == EGTLoadReason::Launch || LoadGate.ElapsedSeconds() >= 0.4);
	UGameViewportClient* VC = World ? World->GetGameViewport() : nullptr;
	const bool bSkip = bOpaque && VC && CVarGTLoadSkipWorldRender.GetValueOnGameThread() != 0;
	if (bSkip != bLoadRenderSkipped && VC)
	{
		VC->bDisableWorldRendering = bSkip;
		bLoadRenderSkipped = bSkip;
		UE_LOG(LogGroundTruth, Display, TEXT("GTLOADRENDER world render %s"), bSkip ? TEXT("skipped behind the loading cover") : TEXT("back on"));
	}
	static IConsoleVariable* const MaxFps = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS"));   // cached: looked up every tick otherwise
	const float Want = CVarGTLoadMaxFps.GetValueOnGameThread();
	const bool bLift = bOpaque && MaxFps && Want >= 0.0f;
	if (bLift && !bLoadFpsLifted)
	{
		LoadSavedMaxFps = MaxFps->GetFloat();
		LoadSetMaxFps = Want;
		MaxFps->Set(Want, ECVF_SetByConsole);   // the booth sets the cap with -ExecCmds (console priority), so set and restore at the same priority
		bLoadFpsLifted = true;
		UE_LOG(LogGroundTruth, Display, TEXT("GTLOADRENDER t.MaxFPS %.0f -> %.0f while loading"), LoadSavedMaxFps, Want);
	}
	else if (!bLift && bLoadFpsLifted)
	{
		if (MaxFps && FMath::IsNearlyEqual(MaxFps->GetFloat(), LoadSetMaxFps)) { MaxFps->Set(LoadSavedMaxFps, ECVF_SetByConsole); }   // unless someone changed it meanwhile
		bLoadFpsLifted = false;
		UE_LOG(LogGroundTruth, Display, TEXT("GTLOADRENDER t.MaxFPS back to %.0f"), LoadSavedMaxFps);
	}
}

void AGTFlowDirector::UpdatePrestream(UWorld* World, float RealDt)
{
	// 2026-11-30 (Jake: "loading missions takes too long"): the visitor spends 5 to 30 s on Choose and the Brief with the mission already picked, and nothing
	// streamed for it until the Drop. Now the highlighted (Choose) or chosen (Brief) mission's start area streams through 3 virtual cameras placed from
	// missions.json alone (origin + start), so it works before the mission is loaded and the georeference moved. Picture only, like every preload view.
	if (CVarGTPrestream.GetValueOnGameThread() == 0)
	{
		if (!PrestreamMissionId.empty()) { Preload.Clear(World); PrestreamMissionId.clear(); }
		return;
	}
	if (UpdateFreeFlyPrestream(World)) { return; }   // ARCADE Free Fly stages: the chosen place's start area, not a mission of the list
	std::string Want;
	const EGTFlowState State = Flow.GetState();
	if (!Settings.MissionId.IsEmpty()) { Want = TCHAR_TO_UTF8(*Settings.MissionId); }   // gt.Mission pins the mission
	else if (State == EGTFlowState::Choose)
	{
		if (ChoosePinCursor >= 0 && static_cast<size_t>(ChoosePinCursor) < GlobePins.size() && !GlobePins[static_cast<size_t>(ChoosePinCursor)].bLocked)
		{
			Want = GlobePins[static_cast<size_t>(ChoosePinCursor)].MissionId;
		}
	}
	else
	{
		const int32 SelIdx = Flow.GetSelectedIndex();
		if (SelIdx >= 0 && static_cast<size_t>(SelIdx) < OfferedMissionIds.size()) { Want = OfferedMissionIds[static_cast<size_t>(SelIdx)]; }
	}
	// While the cursor sweeps over pins, wait until one stays highlighted for a moment (the Brief's choice is final: no wait).
	if (Want != PrestreamCandidate) { PrestreamCandidate = Want; PrestreamCandidateSeconds = 0.0; }
	PrestreamCandidateSeconds += FMath::Clamp(RealDt, 0.0f, 1.0f);
	if (Want.empty() || Want == PrestreamMissionId || (State == EGTFlowState::Choose && PrestreamCandidateSeconds < 0.35)) { return; }

	const FGTMissionListing* L = nullptr;
	for (const FGTMissionListing& Entry : Listing) { if (Entry.MissionId == Want && Entry.bHasOrigin) { L = &Entry; break; } }
	PrestreamMissionId = Want;
	if (!L) { return; }
	constexpr double EarthR = 6378137.0;
	auto Offset = [&](double EastM, double NorthM, double& OutLat, double& OutLon)
	{
		OutLat = L->OriginLatDeg + FMath::RadiansToDegrees(NorthM / EarthR);
		OutLon = L->OriginLonDeg + FMath::RadiansToDegrees(EastM / (EarthR * FMath::Max(0.05, FMath::Cos(FMath::DegreesToRadians(L->OriginLatDeg)))));
	};
	TArray<FCesiumCamera> Views;
	FCesiumCamera C;
	// 1. The whole mission box from 3 km over its centre, straight down: the coarse tiles the Drop dive starts on.
	{
		double Lat = 0.0, Lon = 0.0;
		Offset(0.0, -1.0, Lat, Lon);
		if (FGTWorldPreload::MakeGeoCamera(World, L->OriginLonDeg, L->OriginLatDeg, L->OriginHeightM + 3000.0, Lon, Lat, L->OriginHeightM, 75.0, C)) { Views.Add(C); }
	}
	if (L->bHasStart)
	{
		const double H = FMath::DegreesToRadians(L->StartHeadingDeg);   // compass heading: 0 = north, 90 = east
		const double FE = FMath::Sin(H), FN = FMath::Cos(H);
		const double G = L->StartGroundM;
		auto Along = [&](double AheadM, double& OutLat, double& OutLon) { Offset(L->StartEastM + FE * AheadM, L->StartNorthM + FN * AheadM, OutLat, OutLon); };
		double ELat, ELon, ALat, ALon;
		// 2. The end of the dive: high behind the start, looking down the first stretch.
		Along(-700.0, ELat, ELon);
		Along(400.0, ALat, ALon);
		if (FGTWorldPreload::MakeGeoCamera(World, ELon, ELat, G + 900.0, ALon, ALat, G, 90.0, C)) { Views.Add(C); }
		// 3. The chase view at the start (the Launch and the first seconds of flight).
		Along(-150.0, ELat, ELon);
		Along(700.0, ALat, ALon);
		if (FGTWorldPreload::MakeGeoCamera(World, ELon, ELat, G + 90.0, ALon, ALat, G, 90.0, C)) { Views.Add(C); }
	}
	if (Views.Num() > 0)
	{
		Preload.SetViews(World, Views);
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW prestream on %s: %d view(s) for mission %s"), UTF8_TO_TCHAR(GTFlowStateName(State)), Views.Num(), UTF8_TO_TCHAR(Want.c_str()));
	}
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
	L.bClipSkip = bLoadingClipSkip;
	if (!L.bLaunch) { L.MissionName = Snapshot.Mission.MissionName; L.MissionId = Snapshot.Mission.MissionId; }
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
	// On Choose the view glides to the highlighted row, locked or not (east-west only, never over a pole; slow ease). Later states hold the selected unlocked pin;
	// before any selection it sits on the loaded mission.
	if (UpdateFreeFlyGlobeCenter(DeltaSeconds)) { return; }   // ARCADE Free Fly: the trackball's turn, the highlighted place, then the chosen one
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
	// [Gemini GEM-UI] Skip Cesium georeference pin projection work when the globe is not on screen.
	const EGTFlowState PinState = Flow.GetState();
	if (PinState != EGTFlowState::Wall && PinState != EGTFlowState::Choose && PinState != EGTFlowState::Drop)
	{
		ChooseStripFirst = 0;
		Snapshot.Globe.CursorPin = -1;
		Snapshot.Globe.StripFirst = -1;
		return;
	}
	Snapshot.Globe.Pins = GlobePins;
	Snapshot.Globe.CursorPin = Flow.GetState() == EGTFlowState::Choose ? ChoosePinCursor : -1;
	// The strip window persists between frames and only scrolls when the cursor would leave it (it used to be recomputed from row 0 every frame, so past row 6 the
	// highlight stayed glued to the bottom row while the whole list slid under it). Jake, 2026-11-29: "the highlighted option seems to jump around".
	if (Flow.GetState() == EGTFlowState::Choose)
	{
		ChooseStripFirst = GTGlobePicker::StripFirstRow(static_cast<int>(GlobePins.size()), FMath::Max(ChoosePinCursor, 0), kChooseStripRows, ChooseStripFirst);
		Snapshot.Globe.StripFirst = ChooseStripFirst;
	}
	else { ChooseStripFirst = 0; Snapshot.Globe.StripFirst = -1; }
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
	{
		// ARCADE Free Fly picker (Jake, 2026-12-08: "square blue patches" on the globe): the water mask + water material shades the ocean tile by tile (tiles with the mask dark, the ones
		// without it light), a quilt of squares at orbit distance. Free Fly shows Google tiles with CWT hidden, so the globe runs with the plain material for the whole Free Fly stay and
		// the mission maps get the water back when it ends (SetEnableWaterMask reloads the tileset, so it only flips with the mode).
		const bool bFreeFlyMode = Flow.IsFreeFly();
		for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
		{
			ACesium3DTileset* T = *It;
			if (T->GetTilesetSource() != ETilesetSource::FromCesiumIon || T->GetIonAssetID() != 1) { continue; }
			if (bFreeFlyMode && T->GetEnableWaterMask()) { T->SetEnableWaterMask(false); bFreeFlyWaterOff = true; }
			else if (!bFreeFlyMode && bFreeFlyWaterOff && !T->GetEnableWaterMask() && T->GetWaterMaterial()) { T->SetEnableWaterMask(true); }
		}
		if (!bFreeFlyMode) { bFreeFlyWaterOff = false; }
	}
	UCameraComponent* Camera = Pawn->GetCameraComponent();
	const double AltitudeM = Pawn->GetCameraAltitudeM();
	const EGTFlowState State = Flow.GetState();
	// [Gemini GEM-R2] Keep the globe active during pre-load Brief (Choose -> Brief -> Drop) so the right half showcases Earth cleanly.
	const bool bShowsGlobe = (State == EGTFlowState::Choose || (State == EGTFlowState::Brief && !bMissionLoadedForSession) || State == EGTFlowState::Drop || AltitudeM > 30000.0);
	if (bShowsGlobe && Camera) { GlobeScene->Apply(AltitudeM, Camera->GetComponentLocation(), Camera, Preload.HasViews() || (LoadGate.IsActive() && !LoadGate.IsReady())); }   // terrain keeps the map SSE while a preload runs (it loaded 2x slower at the globe's SSE 4)
	else { GlobeScene->Release(Camera); }
}

void AGTFlowDirector::UpdateCesiumCredits(float DeltaSeconds)
{
	// Jake, 2026-11-29: "during mission and after i see cesium ion credits at bottom of screen. please hide this". Cesium for Unreal draws its credit band with a UMG widget
	// owned by the credit system (its header is private to the plugin, so the widget is reached through reflection). Hidden from the takeoff beat to the Recap; the
	// menu screens (Wall, Choose, Drop, Brief) keep it. The widget's own visibility is restored when the loop comes back to a menu.
	CreditsCheckTimer -= DeltaSeconds;
	if (CreditsCheckTimer > 0.0f) { return; }
	CreditsCheckTimer = 0.25f;
	UWorld* World = GetWorld();
	if (!World) { return; }
	const EGTFlowState State = Flow.GetState();
	const bool bHide = State == EGTFlowState::Launch || State == EGTFlowState::Fly || State == EGTFlowState::Acquire || State == EGTFlowState::Scan
		|| State == EGTFlowState::Debrief || State == EGTFlowState::Recap;
	static const FObjectProperty* WidgetProperty = CastField<FObjectProperty>(ACesiumCreditSystem::StaticClass()->FindPropertyByName(TEXT("CreditsWidget")));
	if (!WidgetProperty) { return; }
	for (TActorIterator<ACesiumCreditSystem> It(World); It; ++It)
	{
		UUserWidget* Widget = Cast<UUserWidget>(WidgetProperty->GetObjectPropertyValue_InContainer(*It));
		if (!Widget) { continue; }
		if (!bCreditsVisibilityKnown && Widget->GetVisibility() != ESlateVisibility::Collapsed)
		{
			CreditsOriginalVisibility = static_cast<uint8>(Widget->GetVisibility());
			bCreditsVisibilityKnown = true;
		}
		const ESlateVisibility Want = bHide ? ESlateVisibility::Collapsed : static_cast<ESlateVisibility>(CreditsOriginalVisibility);
		if (Widget->GetVisibility() != Want) { Widget->SetVisibility(Want); }
	}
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
	const bool bSceneShown = bSplatShowing || bSceneTarget;   // a splat that is on screen, or a real building that is always in the map
	const EGTBodyMode Mode = !bSceneShown ? EGTBodyMode::Solid : (bScan || Flow.GetState() == EGTFlowState::Debrief) ? EGTBodyMode::Ghost : EGTBodyMode::Hidden;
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
	if (!Pawn.IsValid() || !Pawn->HasMission()) { return; }
	const bool bClock = Snapshot.Live.bClockRunning;
	FillLiveFor(Snapshot.Live, Pawn->GetRun(), *Pawn->GetMission(), Pawn->GetLastCameraPose(), ScoreFeed);
	// ARCADE Versus split screen: pilot 2's HUD numbers from the same code (its own run, camera pose and score feed).
	Snapshot.bRivalLive = false;
	if (UGTArcadeVersusSubsystem* Versus = GetWorld() ? GetWorld()->GetSubsystem<UGTArcadeVersusSubsystem>() : nullptr)
	{
		if (const FGTFlightRun* RivalRun = Versus->GetSplitRival())
		{
			Snapshot.RivalLive.bClockRunning = bClock;
			FillLiveFor(Snapshot.RivalLive, *RivalRun, *Pawn->GetMission(), Versus->GetRivalCameraPose(), RivalScoreFeed);
			Snapshot.bRivalLive = true;
		}
	}
}

void AGTFlowDirector::FillLiveFor(FGTLiveFlight& L, const FGTFlightRun& R, const FGTGreyboxMission& M, const FGTChaseCameraPose& Cam, FGTScoreFeed& Feed)
{
	const bool bRunning = L.bClockRunning;
	L.bClockRunning = bRunning;
	L.ClockSeconds = R.GetElapsedSeconds();
	L.ParSeconds = M.Spec.ParSeconds;
	L.bHasClock = R.HasClock();
	L.ClockRemainingSeconds = R.GetClockRemainingSeconds();
	L.CheckpointsTotal = R.GetCheckpointCount();
	L.CheckpointsPassed = R.GetCheckpointsPassed();
	L.LastCheckpointBonusSeconds = R.GetLastCheckpointBonusSeconds();
	L.LastCheckpointAgeSeconds = R.GetLastCheckpointSeconds() >= 0.0 ? R.GetElapsedSeconds() - R.GetLastCheckpointSeconds() : -1.0;
	L.SpeedMps = R.GetSpeedMps();
	L.SpeedFraction = R.GetSpeedFraction();
	{ const FGTBoostState B = R.GetBoost(); L.bBoostEnabled = B.bEnabled; L.BoostEnergy = B.Energy; L.bBoostLocked = B.bLocked; L.bBoostActive = B.bActive; }   // boost bar (2026-11-28, boost session)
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
	// The live score and the gate / combo pops (2026-12-02, Jake: the HUD showed no score, no "+points" and a hidden combo; Scoring/GTScoreFeed.h).
	// ScorePoints is what GTScoreRun would add up from the in-flight terms: gates, close-and-hidden, minus the exposure penalty, floored at zero.
	{
		const FGTGateTracker& G = R.GetGateTracker();
		const FGTCloseHiddenTracker& Ch = R.GetCloseHidden();
		FGTScoreFeedInput In;
		In.NowSeconds = R.GetElapsedSeconds();
		In.GatesPassed = G.Passed;
		In.GatesMissed = G.Missed;
		In.Streak = G.Streak;
		In.Multiplier = G.GetCurrentMultiplier();
		FGTGateEvent LastEvent;
		if (G.GetLastEvent(LastEvent) && LastEvent.bPassed)
		{
			In.LastGatePoints = LastEvent.Points;
			In.bLastGateBullseye = LastEvent.bBullseye;
			In.LastGateMultiplier = LastEvent.Multiplier;
		}
		Feed.Update(In);
		L.ScorePops = Feed.Active(In.NowSeconds);
		L.LastGateMultiplier = In.LastGateMultiplier;
		L.ScoreLinePoints = std::max(0, G.LinePoints);
		// The radar terms (close-and-hidden, the exposure penalty) only count when the radar rules are on (gt.Flow.RadarRules; Jake 2026-12-02: the radar / seen
		// obstacle is no longer part of the game, so the live score is the gates alone).
		const bool bRadar = GTRadarRules();
		L.ScoreClosePoints = bRadar ? std::min(std::max(0, Ch.Points), GTCloseHiddenConstants::MaxPoints) : 0;
		L.ScoreExposurePenalty = bRadar ? static_cast<int>(std::lround(GTScoringConstants::ExposurePenaltyPerSecond * E.ExposureSeconds)) : 0;
		L.ScorePoints = std::max(0, L.ScoreLinePoints + L.ScoreClosePoints - L.ScoreExposurePenalty);
		L.bCloseHiddenNow = bRadar && bRunning && Ch.bCloseNow;
		L.CloseHiddenMultiplier = Ch.GetMultiplier();
		L.bSkimActive = bRunning && R.GetSkim().IsActive();   // ARCADE terrain skim chip (Arcade/GTArcadeSkim.h)
		L.SkimMultiplier = R.GetSkim().Multiplier();
		L.PowerUpDoubleSeconds = bRunning ? R.GetPowerUps().GetDoubleLeftSeconds() : 0.0;
		L.PowerUpWideSeconds = bRunning ? R.GetPowerUps().GetWideLeftSeconds() : 0.0;
		L.PowerUpToastKind = -1;
		GTArcade::PowerUps::FEvent PU;
		if (bRunning && R.GetPowerUps().GetLastEvent(PU) && R.GetElapsedSeconds() - PU.TimeSeconds < GTArcade::PowerUps::kToastSeconds) { L.PowerUpToastKind = static_cast<int>(PU.Kind); }
	}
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
		// [Gemini GEM-UI] Build camera basis & actual viewport aspect once so NextGateNdc and FpmNdc project accurately on 16:9, 16:10, and 21:9 displays.
		double ViewAspect = 16.0 / 9.0;
		if (const UCameraComponent* CamComp = Pawn->GetCameraComponent(); CamComp && CamComp->bConstrainAspectRatio && CamComp->AspectRatio > 0.1f)
		{
			ViewAspect = static_cast<double>(CamComp->AspectRatio);
		}
		else if (UWorld* VpWorld = GetWorld())
		{
			if (UGameViewportClient* Gvc = VpWorld->GetGameViewport())
			{
				FVector2D VpSize(0.0, 0.0);
				Gvc->GetViewportSize(VpSize);
				if (VpSize.X > 1.0 && VpSize.Y > 1.0) { ViewAspect = VpSize.X / VpSize.Y; }
			}
		}
		const double SplitAspect = GTArcade::Versus::StatusRef().bSplit ? GTArcade::Versus::StatusRef().SplitViewAspect : 0.0;   // ARCADE Versus: one of two tall views
		if (SplitAspect > 0.1) { ViewAspect = SplitAspect; }
		constexpr double DesignAspect = 16.0 / 9.0;
		const FGTVec3& CamFwd = Cam.ForwardDir;
		const FGTVec3& CamUpHint = Cam.UpDir;
		// UpDir is only a hint (not perpendicular to Forward): build the real camera basis, or a pitched-down camera misplaces projected markers.
		FGTVec3 CamRight(CamFwd.Y * CamUpHint.Z - CamFwd.Z * CamUpHint.Y, CamFwd.Z * CamUpHint.X - CamFwd.X * CamUpHint.Z, CamFwd.X * CamUpHint.Y - CamFwd.Y * CamUpHint.X);
		const double RightLen = std::sqrt(CamRight.X * CamRight.X + CamRight.Y * CamRight.Y + CamRight.Z * CamRight.Z);
		if (RightLen > 1.0e-6) { CamRight = FGTVec3(CamRight.X / RightLen, CamRight.Y / RightLen, CamRight.Z / RightLen); }
		const FGTVec3 CamTrueUp(CamRight.Y * CamFwd.Z - CamRight.Z * CamFwd.Y, CamRight.Z * CamFwd.X - CamRight.X * CamFwd.Z, CamRight.X * CamFwd.Y - CamRight.Y * CamFwd.X);
		const double EffFovDegrees = SplitAspect > 0.1 ? GTArcade::Versus::SplitHorizontalFov(Cam.FovDegrees, SplitAspect) : Cam.FovDegrees;
		const double TanH = std::tan(0.5 * EffFovDegrees * 3.14159265358979 / 180.0);
		const double DesignScaleX = SplitAspect > 0.1 ? 1.0 : (ViewAspect >= DesignAspect ? (ViewAspect / DesignAspect) : 1.0);   // split: the NDC is over the view itself
		const double DesignScaleY = SplitAspect > 0.1 ? 1.0 : (ViewAspect < DesignAspect ? (DesignAspect / ViewAspect) : 1.0);
		auto ProjectToDesignNdc = [&](const FGTVec3& WorldPt, double& OutNdcX, double& OutNdcY, double& OutDepth, double& OutSide, double& OutUp)
		{
			const FGTVec3 Rel = WorldPt - Cam.PositionM;
			OutDepth = Rel.X * CamFwd.X + Rel.Y * CamFwd.Y + Rel.Z * CamFwd.Z;
			OutSide = Rel.X * CamRight.X + Rel.Y * CamRight.Y + Rel.Z * CamRight.Z;
			OutUp = Rel.X * CamTrueUp.X + Rel.Y * CamTrueUp.Y + Rel.Z * CamTrueUp.Z;
			if (OutDepth > 1.0 && TanH > 1.0e-6)
			{
				const double VpNdcX = (OutSide / OutDepth) / TanH;
				const double VpNdcY = (OutUp / OutDepth) * ViewAspect / TanH;
				OutNdcX = VpNdcX * DesignScaleX;
				OutNdcY = VpNdcY * DesignScaleY;
			}
			else
			{
				OutNdcX = OutSide >= 0.0 ? 2.0 : -2.0;
				OutNdcY = OutUp >= 0.0 ? 0.6 : -0.6;
			}
		};
		// Where the next gate's centre is on the screen (the chase camera looks down, so the ring is often above the frame): the HUD draws an edge marker.
		L.bNextGateMarker = false; L.NextGateNdcX = 0.0; L.NextGateNdcY = 0.0;
		if (Next >= 0 && static_cast<size_t>(Next) < R.GetGates().size())
		{
			double GateNdcX = 0.0, GateNdcY = 0.0, Depth = 0.0, Side = 0.0, Up = 0.0;
			ProjectToDesignNdc(R.GetGates()[static_cast<size_t>(Next)].CentreM, GateNdcX, GateNdcY, Depth, Side, Up);
			L.NextGateNdcX = GateNdcX;
			L.NextGateNdcY = GateNdcY;
			if (Depth <= 1.0)
			{
				L.bNextGateMarker = true;
			}
			else
			{
				// Marker when the centre is near the edge OR when the ring (its radius, plus a margin) would be cropped by the frame.
				const double RadiusNdcX = ((R.GetGates()[static_cast<size_t>(Next)].RadiusM / Depth) / TanH) * DesignScaleX;
				const double RadiusNdcY = ((R.GetGates()[static_cast<size_t>(Next)].RadiusM / Depth) * ViewAspect / TanH) * DesignScaleY;
				L.bNextGateMarker = std::fabs(L.NextGateNdcX) + RadiusNdcX > 0.9 || std::fabs(L.NextGateNdcY) + RadiusNdcY > 0.85;
			}
		}
		// [Gemini GEM-UI] Project velocity-vector point (AircraftPos + VelDir * 500 m) to 0..1 screen coords for fixed-wing Flight Path Vector (FPV).
		L.bFpmValid = false;
		L.FpmNdcX = 0.5f;
		L.FpmNdcY = 0.5f;
		const FGTVec3 VelVec = R.GetVelocityMps();
		const double SpeedNow = VelVec.Size();
		if (bRunning && R.GetOutcome() != EGTRunOutcome::Crashed && SpeedNow > 2.0)
		{
			const FGTVec3 AimPt = R.GetPositionM() + (VelVec / SpeedNow) * 500.0;
			double FpmX = 0.0, FpmY = 0.0, FpmDepth = 0.0, FpmSide = 0.0, FpmUp = 0.0;
			ProjectToDesignNdc(AimPt, FpmX, FpmY, FpmDepth, FpmSide, FpmUp);
			if (FpmDepth > 1.0)
			{
				const float ScreenX = static_cast<float>(0.5 + 0.5 * FpmX);
				const float ScreenY = static_cast<float>(0.5 - 0.5 * FpmY);
				if (ScreenX >= 0.05f && ScreenX <= 0.95f && ScreenY >= 0.08f && ScreenY <= 0.92f)
				{
					L.FpmNdcX = ScreenX;
					L.FpmNdcY = ScreenY;
					L.bFpmValid = true;
				}
			}
		}
		// First-person HUD (2026-11-30): where the true horizon is in this camera, in design pixels, and how many pixels one degree of elevation is.
		L.bHorizonValid = false;
		{
			const double FlatLen = std::sqrt(CamFwd.X * CamFwd.X + CamFwd.Y * CamFwd.Y);
			if (FlatLen > 0.05)
			{
				const FGTVec3 Flat(CamFwd.X / FlatLen, CamFwd.Y / FlatLen, 0.0);
				constexpr double FarM = 20000.0;
				auto ToDesignPx = [&](const FGTVec3& Dir, double& OutX, double& OutY) -> bool
				{
					double Nx = 0.0, Ny = 0.0, D = 0.0, Sd = 0.0, Up = 0.0;
					ProjectToDesignNdc(Cam.PositionM + Dir * FarM, Nx, Ny, D, Sd, Up);
					OutX = (0.5 + 0.5 * Nx) * 1920.0;
					OutY = (0.5 - 0.5 * Ny) * 1080.0;
					return D > 1.0;
				};
				const double Turn = 10.0 * 3.14159265358979 / 180.0;
				const FGTVec3 Right(Flat.X * std::cos(Turn) + Flat.Y * std::sin(Turn), -Flat.X * std::sin(Turn) + Flat.Y * std::cos(Turn), 0.0);   // 10 deg clockwise (east of north)
				const FGTVec3 Raised(Flat.X * std::cos(Turn), Flat.Y * std::cos(Turn), std::sin(Turn));
				double Hx = 0.0, Hy = 0.0, Rx = 0.0, Ry = 0.0, Ux = 0.0, Uy = 0.0;
				if (ToDesignPx(Flat, Hx, Hy) && ToDesignPx(Right, Rx, Ry) && ToDesignPx(Raised, Ux, Uy))
				{
					const double Dx = Rx - Hx, Dy = Ry - Hy;
					const double DLen = std::sqrt(Dx * Dx + Dy * Dy);
					const double PxPer10 = std::sqrt((Ux - Hx) * (Ux - Hx) + (Uy - Hy) * (Uy - Hy));
					if (DLen > 1.0 && PxPer10 > 1.0)
					{
						L.HorizonX = static_cast<float>(Hx);
						L.HorizonY = static_cast<float>(Hy);
						L.HorizonDirX = static_cast<float>(Dx / DLen);
						L.HorizonDirY = static_cast<float>(Dy / DLen);
						L.PitchPxPerDeg = static_cast<float>(PxPer10 / 10.0);
						L.bHorizonValid = true;
					}
				}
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
	// [Gemini GEM-UI] Ace Combat attitude, G-load, and vertical speed telemetry.
	{
		const FGTQuat Att = R.GetModel().Attitude;
		const FGTVec3 BodyFwd = Att.GetForwardVector();
		const FGTVec3 BodyLeft = Att.GetSideVector();
		const FGTVec3 BodyUp = Att.GetUpVector();
		L.PitchDegrees = GT::RadToDeg(std::asin(GT::Clamp(BodyFwd.Z, -1.0, 1.0)));
		L.RollDegrees = GT::RadToDeg(std::atan2(BodyLeft.Z, BodyUp.Z));
		L.LoadFactorG = R.GetLoadFactor();
		L.VerticalSpeedMps = R.GetVelocityMps().Z;
	}
	L.bFirstPerson = Pawn->IsFirstPerson();
	L.Prompts.clear();
	// [Gemini GEM-UI] Sync Fly prompts with new Xbox control scheme (LS flies/moves, RS looks/turns, LB/RB rudder or glance, RT/LT boost/brake or up/down).
	if (GTGetAircraftSpec(M.Spec.Aircraft).IsFixedWing())
	{
		L.Prompts = {"Steer & climb: left stick", "Look around: right stick", "Rudder: LB RB", "Boost, brake: RT LT"};
	}
	else
	{
		L.Prompts = {"Move & strafe: left stick", "Turn & look: right stick", "Up & down: RT LT", "Glance: LB RB"};
	}
}

void AGTFlowDirector::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const float Dt = FMath::Clamp(DeltaSeconds, 0.0f, 0.1f);
	RealSeconds += DeltaSeconds;
	const bool bHavePawn = FindPawn();
	{
		static const bool bHideAircraft = FParse::Param(FCommandLine::Get(), TEXT("GTHideAircraft"));   // art captures (the Free Fly loading backgrounds): the 3D view without the aircraft. Development only
		if (bHideAircraft && bHavePawn) { Pawn->SetActorHiddenInGame(true); }
	}
	APlayerController* Controller = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	UpdateInputScript(DeltaSeconds);   // before every raw-input read of this frame
	ConfigureCursor(Controller, DeltaSeconds);
	const bool bQuitWasOpen = bQuitConfirmOpen;
	const bool bSettingsWasOpen = bSettingsOpen;
	UpdateQuit(Controller, DeltaSeconds);
	const bool bSettingsOpenedByEsc = bSettingsOpen && !bSettingsWasOpen;
	const bool bQuitToggledThisFrame = (bQuitConfirmOpen != bQuitWasOpen);
	TickArcadeSettings(Controller, DeltaSeconds);   // ARCADE: the staff combo, the Updates page

	FGTFlowHostStatus Host;
	Host.bMissionReady = bMissionLoadedForSession && bHavePawn && Pawn->HasMission();
	Host.bMissionFailed = bMissionLoadFailed;
	Host.bLaunchIntro = GhostIntro.IsActive();   // ARCADE ghost intro: the Launch clock holds while it runs
	PollBallLook(Controller, DeltaSeconds);       // ARCADE solo flight: the trackball's free-look gimbal
	Host.bWorldReady = !LoadGate.IsActive() || (LoadGate.IsReady() && !(bLoadingClipHold && LoadingClipHoldSeconds < 45.0));   // the Wall and the Drop hold until every tileset is fully loaded (UpdateLoadGate)
	if (bHavePawn && Pawn->HasMission())
	{
		const FGTFlightRun& R = Pawn->GetRun();
		Host.bRunFinished = Flow.GetState() == EGTFlowState::Fly && R.IsFinished();
		Host.Outcome = R.GetOutcome();
		Host.FlightSeconds = R.GetElapsedSeconds();
	}
	FillFreeFlyHost(Controller, Host);   // ARCADE Free Fly: where the globe is centred, and whether anybody is flying

	// The TARGET ACQUISITION sequence for this run, drawn when the run completes: a fresh seed from the clock and the loop serial, or -GTAcqSeed=<n> to
	// reproduce a run in QA. The window is REAL time: Dt here is the real frame time (no time dilation in v1; when it lands, pass the undilated delta).
	{
		static int64 FixedAcqSeed = 0;
		static const bool bFixedAcqSeed = FParse::Value(FCommandLine::Get(), TEXT("GTAcqSeed="), FixedAcqSeed);
		Host.AcquisitionSeed = bFixedAcqSeed ? static_cast<uint64>(FixedAcqSeed) : GTAcqMix(FPlatformTime::Cycles64() ^ (static_cast<uint64>(Flow.GetSerial()) << 32));
	}
	FGTFlowInput FrameInput = PollInput(Controller, Dt);
	// [Gemini GEM-30] While the Esc quit confirmation modal is open (or just closed by Esc this frame), intercept Confirm/Back and suppress flow input underneath.
	if (bQuitConfirmOpen)
	{
		if (!bQuitToggledThisFrame)
		{
			if (FrameInput.bConfirm) { RequestExit(TEXT("Esc confirmed")); }
			else if (FrameInput.bBack) { bQuitConfirmOpen = false; }
		}
		FrameInput = FGTFlowInput();
	}
	else if (bQuitToggledThisFrame)
	{
		FrameInput.bBack = false;
	}
	RunArcadeSettingsChip(FrameInput);   // ARCADE: the SETTINGS item's stick focus, A to open (Flow/GTFlowDirectorArcadeSettings.cpp)
	// Settings menu: Tab or Start opens it on the menu screens (development builds); while open it takes every input and the loop sees none.
	// B, Esc (UpdateQuit ignores Esc while it is open), Tab or Start close it.
	if (bSettingsOpen)
	{
		if (bSettingsOpenedByEsc) { FrameInput.bBack = false; }   // the Esc that opened the menu must not also close it
		RunSettingsInput(FrameInput);
		FrameInput = FGTFlowInput();
	}
	else if (FrameInput.bOpenSettings && SettingsMenuAllowed() && !GTArcadeCabinetProfileOn())   // ARCADE: with the cabinet profile on, Tab and the pad's Start open nothing (the staff combo does)
	{
		OpenSettings();
		FrameInput = FGTFlowInput();
	}
	else
	{
		if (FrameInput.bOpenSettings)
		{
			UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW settings menu not opened: state %s, kiosk %d, autopilot %d, quit modal %d, loading %d, attract %d"), UTF8_TO_TCHAR(GTFlowStateName(Flow.GetState())),
				Settings.bKiosk ? 1 : 0, Settings.bFlowAutopilot ? 1 : 0, bQuitConfirmOpen ? 1 : 0, Snapshot.Loading.bActive ? 1 : 0, Snapshot.bAttractDemo ? 1 : 0);
		}
		FrameInput.bOpenSettings = false;
	}
	if (Flow.GetState() == EGTFlowState::Acquire && FrameInput.AcqPressMask != 0)
	{
		// Every acquisition press with the slot it is judged against (Jake's 2026-11-28 play-test: a press during the preview used to be dropped silently).
		FGTFlowSnapshot AcqSnap;
		Flow.FillSnapshot(AcqSnap);
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW acquisition press mask 0x%02x in %d, slot %d of 4 (%d correct so far)"), FrameInput.AcqPressMask, static_cast<int32>(AcqSnap.Acquisition.State), AcqSnap.Acquisition.Attempted + 1, AcqSnap.Acquisition.Entered);
	}
	// Keep the idle autoplay timeout synced with the settings (console variable can change it live) in every screen.
	Flow.Config.IdleAttractSeconds = GTResolveIdleAttractSeconds(Settings);
	// [Gemini GEM-35] Y on gamepad or V on keyboard toggles 1st/3rd person view during Fly & Launch.
	if (!bQuitConfirmOpen && bHavePawn && FrameInput.bToggleCamera && (Flow.GetState() == EGTFlowState::Fly || Flow.GetState() == EGTFlowState::Launch))
	{
		Pawn->ToggleFirstPerson();
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW camera view toggled: %s"), Pawn->IsFirstPerson() ? TEXT("1st person") : TEXT("3rd person"));
	}
	// ARCADE: on the Brief (the last screen before Launch) the cabinet's button 3 (the loop's X, unused there) flips INVERT PITCH for the session (Arcade/GTArcadeStickTuning.h).
	if (GTArcadeCabinetProfileOn() && !bQuitConfirmOpen && Flow.GetState() == EGTFlowState::Brief && FrameInput.bCycleLens)
	{
		bool& bInvert = GTArcade::InvertPitchSession(0);
		bInvert = !bInvert;
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW arcade INVERT PITCH %s (Brief, button 3)"), bInvert ? TEXT("ON") : TEXT("OFF"));
	}
	const FGTFlowEvents Events = Flow.Tick(Dt, FrameInput, Host);
	UpdateGhostIntro(DeltaSeconds, Events, FrameInput);   // ARCADE: the ghost intro before the countdown (Flow/GTFlowDirectorArcadeCamera.cpp)

	if (Events.bNewSession || Events.bEndSession) { GTArcade::ResetSessionStickSettings(); GTArcade::ResetSessionDifficulty(); }   // ARCADE: INVERT PITCH and the difficulty are remembered for one session only
	GTArcade::GhostOptions().Difficulty = GTArcade::Word(GTArcade::SessionDifficulty(0));   // ghost slots are per difficulty too
	if (Events.bNewSession) { BeginSession(); }
	if (Events.bLoadMission) { if (Flow.IsFreeFly()) { LoadFreeFlyMission(); } else { LoadMissionForSelection(); } }   // ARCADE Free Fly: a flight built from the chosen place and aircraft
	UpdateFreeFly(Events);
	// [Gemini GEM-R2] Fill Brief metadata immediately from the selected Choose entry before mission loading begins.
	if (Events.bStateChanged && Events.To == EGTFlowState::Brief && !Events.bFlyAgain)
	{
		PopulateBriefPreviewFromSelection();
	}
	// [Gemini GEM-UI] If a human interrupted an idle attract demo straight to Choose, cancel any active load gate / preload immediately.
	if (Events.bSkipBoardRecord && Events.bStateChanged && Events.To == EGTFlowState::Choose)
	{
		LoadGate.End();
		LoadRevealSeconds = -1.0;
		Preload.Clear(GetWorld());
	}
	UpdateLoadGate(DeltaSeconds, Events);
	if (Events.bStartRun && bHavePawn && !Events.bInstantRetry)   // an instant retry starts its run below, after the reset
	{
		bResultCaptured = false;
		bRunAborted = false;
		Pawn->LaunchRun();
		if (bSessionActive) { Log.MarkFlightStart(); }
		if ((Settings.bFlowAutopilot || Flow.IsAttractDemo()) && Pawn->HasMission())
		{
			const FGTMissionSpec& Spec = Pawn->GetMission()->Spec;
			FGTRoutePilotConfig PilotConfig;
			PilotConfig.PreferredAglM = Settings.AutopilotHugM;
			PilotConfig.SpeedFraction = Settings.AutopilotSpeed;
			PilotConfig.bFlyGates = true;                         // through the optional gates when the mission has them
			PilotConfig.Ceiling = Pawn->GetFloorQuery();          // and under the radar ceiling it reads from the mission floor
			if (FParse::Param(FCommandLine::Get(), TEXT("GTAutopilotSeen"))) { PilotConfig.Ceiling = nullptr; }
			if (FParse::Param(FCommandLine::Get(), TEXT("GTAutopilotNoGates"))) { PilotConfig.bFlyGates = false; }   // capture only (gt-radar 2026-11-12): the gate line-up holds gate height and overrides -GTAutopilotHug; this lets the hug height fly so a SEEN frame can be captured   // review runs (gt-hud 2026-11-10): ignore the ceiling so the scripted pilot is SEEN and the radar warning, lock ring and cues appear (use with -GTAutopilotHug=<m above ground>)
			GTArcade::TuneRoutePilotFor(Spec.Aircraft, PilotConfig);   // ARCADE: ANTIPODE's route is flown at its designed height, at cruise at most (Arcade/GTArcadeNightjar.h)
			AutoPilotPilot = MakeUnique<FGTRoutePilot>(Spec.Route, PilotConfig);
			Pawn->SetInputSource(AutoPilotPilot.Get());
			StartGoalDistanceM = std::max(1.0, std::hypot(Spec.GoalEastM - Spec.StartEastM, Spec.GoalNorthM - Spec.StartNorthM));
		}
	}
	if (Events.bFlyAgain && bHavePawn)
	{
		// [Gemini GEM-UI] Give crash retries a fresh SessionId/ShortCode via BeginSession() while keeping the loaded mission intact.
		const double RetryStartSeconds = FPlatformTime::Seconds();
		const bool bHadMission = bMissionLoadedForSession;
		const bool bKeepFpv = Pawn->IsFirstPerson();
		// ARCADE instant retry: the crashed run is recorded once, exactly as when the Debrief is left (RecordBoardRow keeps its own once-only flag), before the session is renewed.
		if (Events.bInstantRetry && !bAttractSession && !Flow.IsAttractDemo() && !Flow.ShouldSkipBoardRecord()) { RecordBoardRow(); }
		BeginSession();
		Pawn->SetFirstPerson(bKeepFpv);
		bMissionLoadedForSession = bHadMission;
		if (Pawn->HasMission())
		{
			const FGTGreyboxMission& M = *Pawn->GetMission();
			Log.SetMission(M.MissionId, GTAircraftName(M.Spec.Aircraft), M.bSynthetic);
		}
		// Fly again after a crash: the same mission from the start, no Wall, no Choose, no Drop. The Brief shows the start; Brief -> Fly calls LaunchRun.
		Pawn->ResetRun();
		bResultCaptured = false;
		bRunAborted = false;
		if (Events.bInstantRetry)
		{
			// No Brief, no Launch, no countdown, no reload: the loaded mission and the resident tiles stay, the run, the ghost (re-armed by its subsystem at the run's start) and the clock restart.
			Pawn->LaunchRun();
			if (bSessionActive) { Log.MarkFlightStart(); }
			UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW INSTANT RETRY: fresh session %s (code %s), run restarted at the start in %.1f ms of the press's own frame (no level or tile reload)."),
				UTF8_TO_TCHAR(Log.GetSessionId().c_str()), UTF8_TO_TCHAR(Log.GetShortCode().c_str()), (FPlatformTime::Seconds() - RetryStartSeconds) * 1000.0);
		}
		else
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW fly again after a crash: fresh session %s (code %s), run reset, back to the Brief."),
			UTF8_TO_TCHAR(Log.GetSessionId().c_str()), UTF8_TO_TCHAR(Log.GetShortCode().c_str()));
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
	// [Gemini GEM-UI] Record flights.tsv (and leaderboard.tsv on Complete) when reaching Recap, including crashed flights, but never on attract demos.
	// ARCADE (no Recap): the Debrief ends the session itself, so the row is recorded when it returns to the Wall (the initials confirmed, or the walk-away with the letters as they stand).
	const bool bLeftDebriefForGood = Events.To == EGTFlowState::Recap || (Events.To == EGTFlowState::Wall && Flow.Config.bSkipRecap) || Events.bContinueSession;   // ARCADE unlock: or left for the cards, the session still open
	if (Events.bStateChanged && Events.From == EGTFlowState::Debrief && bLeftDebriefForGood)
	{
		if (!bAttractSession && !Flow.IsAttractDemo() && !Flow.ShouldSkipBoardRecord() && !Events.bSkipBoardRecord)
		{
			RecordBoardRow();
		}
	}
	if (Events.bEndSession)
	{
		const bool bWriteCapLog = !bAttractSession && !Events.bSkipBoardRecord;
		EndSession(bWriteCapLog);
		bAttractSession = false;
		++AutopilotVisitsDone;
	}
	UpdateUnlocks(Events);   // ARCADE: the session unlock of ANTIPODE (Flow/GTFlowDirectorUnlocks.cpp), after the result is captured and the row recorded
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
	Snapshot.Launch.bIntro = GhostIntro.IsActive();   // ARCADE ghost intro (Flow/GTFlowDirectorArcadeCamera.cpp): the Launch screen draws the SCORE TO BEAT card
	Snapshot.Launch.IntroAlpha = GhostIntro.CardAlpha();
	Snapshot.Launch.IntroScore = GhostIntroScore;
	Snapshot.bKioskMode = Settings.bKiosk;
	Snapshot.bShowQuitHint = !Settings.bKiosk;   // a subtle "Esc to quit" hint in development mode only
	Snapshot.bQuitConfirmOpen = bQuitConfirmOpen;
	Snapshot.bSettingsOpen = bSettingsOpen;
	Snapshot.SettingsCursor = SettingsCursor;
	Snapshot.PlayerSettings = GTPlayerSettings();
	Snapshot.ArcadeSettings = ArcSettings.MakeView();
	for (size_t I = 0; I < Snapshot.Aircraft.size(); ++I) { Snapshot.Aircraft[I].bSelected = static_cast<int>(I) == Flow.GetSelectedIndex(); }
	FillGlobePins();
	FillFreeFlyPins();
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
	UpdateCesiumCredits(Dt);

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
	if (WallCapture)
	{
		FString MissionId, AircraftName;
		if (bHavePawn && Pawn->HasMission())
		{
			MissionId = UTF8_TO_TCHAR(Pawn->GetMission()->MissionId.c_str());
			AircraftName = UTF8_TO_TCHAR(GTAircraftName(Pawn->GetMission()->Spec.Aircraft));
		}
		WallCapture->Update(Snapshot, bHavePawn ? Pawn.Get() : nullptr, MissionId, AircraftName);
	}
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
				if (WallCapture) { WallCapture->Finish(bTooLong ? TEXT("timed out") : TEXT("visit complete")); }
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
