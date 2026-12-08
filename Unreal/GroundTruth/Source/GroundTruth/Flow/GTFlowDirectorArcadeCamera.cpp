// TERRAIN RUN ARCADE camera work of the flow director (2026-12-08): the trackball's free-look gimbal in a solo flight, and the ghost intro before the countdown. The logic is plain C++ in
// Arcade/GTArcadeCamera.h (tested in GroundTruthTests/Test_ArcadeCamera.cpp); this file only reads the devices, asks the ghost subsystem for the ghost and moves the camera.
// Picture only: nothing here touches the flight model.

#include "Flow/GTFlowDirector.h"

#include "Arcade/GTArcadeCamera.h"
#include "Arcade/GTArcadeGhostSubsystem.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "Greybox/GTGreyboxPawn.h"
#include "GroundTruth.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
	/** -GTBallLookTest=<counts/s X>,<counts/s Y>,<start s>,<length s>: a pretend ball travel on the Fly clock, to check the gimbal without a ball (a scripted run). */
	struct FBallLookTest
	{
		double X = 0.0, Y = 0.0, Start = 0.0, Seconds = 0.0;
		FBallLookTest()
		{
			FString Roll;
			if (FParse::Value(FCommandLine::Get(), TEXT("GTBallLookTest="), Roll, false))
			{
				TArray<FString> Parts;
				Roll.ParseIntoArray(Parts, TEXT(","));
				if (Parts.Num() >= 4)
				{
					X = FCString::Atod(*Parts[0]); Y = FCString::Atod(*Parts[1]);
					Start = FMath::Max(0.0, FCString::Atod(*Parts[2])); Seconds = FMath::Max(0.0, FCString::Atod(*Parts[3]));
					UE_LOG(LogGroundTruth, Display, TEXT("GTBALLLOOK test: %.0f, %.0f counts/s from %.1f s for %.1f s of the flight (-GTBallLookTest)."), X, Y, Start, Seconds);
				}
			}
		}
	};
}

void AGTFlowDirector::PollBallLook(const APlayerController* Controller, float RealDt)
{
	static const FBallLookTest Test;
	if (!Pawn.IsValid()) { return; }
	const bool bSolo = Flow.Config.bModeSelect && Flow.GetPlayMode() == EGTPlayMode::SinglePlayer;   // ARCADE only; the booth never sets bModeSelect
	const bool bWanted = bSolo && Pawn->HasMission() && Flow.GetState() == EGTFlowState::Fly && !Settings.bFlowAutopilot && !Flow.IsAttractDemo() && !bQuitConfirmOpen && !bSettingsOpen
		&& Controller != nullptr && !FParse::Param(FCommandLine::Get(), TEXT("GTNoBallLook"));
	double X = 0.0, Y = 0.0;
	if (bWanted)
	{
		// The Fly state gives the game the mouse (UI/GTUIHost.cpp hides the pointer), so the viewport reports the ball's own travel: the RAW value, not scaled by a mouse's look sensitivity.
		if (const UPlayerInput* Devices = Controller->PlayerInput)
		{
			X = static_cast<double>(Devices->GetRawKeyValue(EKeys::MouseX));
			Y = static_cast<double>(Devices->GetRawKeyValue(EKeys::MouseY));   // up positive: the camera drops and looks up, like a gimbal pulled back
		}
		const double Dt = FMath::Clamp(static_cast<double>(RealDt), 0.0, 0.1);
		const double FlightSeconds = Flow.GetStateSeconds();
		if (Test.Seconds > 0.0 && FlightSeconds >= Test.Start && FlightSeconds < Test.Start + Test.Seconds) { X += Test.X * Dt; Y += Test.Y * Dt; }
	}
	BallLook.Update(RealDt, X, Y, bWanted);
	Pawn->SetBallLook(BallLook.X, BallLook.Y);
}

void AGTFlowDirector::UpdateGhostIntro(float RealDt, const FGTFlowEvents& Events, const FGTFlowInput& Input)
{
	const bool bHavePawn = Pawn.IsValid() && Pawn->HasMission();
	if (Events.bStateChanged && Events.To == EGTFlowState::Launch && !Events.bFlyAgain)
	{
		GhostIntro.Reset();
		bool bHave = false;
		const bool bSolo = Flow.Config.bModeSelect && Flow.GetPlayMode() == EGTPlayMode::SinglePlayer;
		if (bHavePawn && bSolo && !FParse::Param(FCommandLine::Get(), TEXT("GTNoGhostIntro")) && GetWorld())
		{
			if (UGTArcadeGhostSubsystem* Ghosts = GetWorld()->GetSubsystem<UGTArcadeGhostSubsystem>())
			{
				bHave = Ghosts->PrepareIntro(*Pawn, Flow.IsAttractDemo());
			}
		}
		if (bHave)
		{
			const FGTMissionSpec& Spec = Pawn->GetMission()->Spec;
			const std::vector<FGTLeaderRow> Rows = Board.TopAllTime(Spec.MissionId, GTArcade::kDefaultDifficulty, GTArcade::kBoardStoredCap);
			GhostIntroScore = GTArcade::ScoreToBeat(Rows, GTAircraftName(Spec.Aircraft));
			GhostIntro.Begin(true);
			UE_LOG(LogGroundTruth, Display, TEXT("GTINTRO ghost intro begins: mission %s, aircraft %s, score to beat %d (-1 = none stored), %.1f s then the countdown."), UTF8_TO_TCHAR(Spec.MissionId.c_str()),
				UTF8_TO_TCHAR(GTAircraftName(Spec.Aircraft)), GhostIntroScore, GTArcade::kGhostIntroOutSeconds + GTArcade::kGhostIntroHoldSeconds + GTArcade::kGhostIntroBackSeconds);
		}
		else { UE_LOG(LogGroundTruth, Display, TEXT("GTINTRO no ghost intro (no ghost to race, or not a solo arcade run).")); }
	}
	if (GhostIntro.IsActive() && (Flow.GetState() != EGTFlowState::Launch || !bHavePawn)) { GhostIntro.Reset(); }
	const bool bWasActive = GhostIntro.IsActive();
	if (bWasActive)
	{
		const bool bSkip = !Settings.bFlowAutopilot && (Input.bConfirm || Input.bAnyButton || Input.bStartPress);   // any button
		GhostIntro.Tick(RealDt, bSkip);
		if (!GhostIntro.IsActive()) { UE_LOG(LogGroundTruth, Display, TEXT("GTINTRO ghost intro ends: the countdown starts.")); }
	}
	// The player's own aircraft stands on the same spot as the ghost: it is hidden while the camera is on the ghost, and back as the camera comes round behind it.
	const bool bHide = bHavePawn && IsGhostIntroShowingGhost();
	if (bHide != bGhostIntroPlayerHidden && Pawn.IsValid())
	{
		bGhostIntroPlayerHidden = bHide;
		Pawn->SetAircraftVisible(!bHide);
	}
}

void AGTFlowDirector::ApplyGhostIntroPose(FGTChaseCameraPose& InOutPose) const
{
	if (!GhostIntro.IsActive() || !Pawn.IsValid() || !Pawn->HasMission()) { return; }
	const double B = GhostIntro.Blend();
	if (B <= 0.001) { return; }
	const FGTMissionSpec& Spec = Pawn->GetMission()->Spec;
	const FGTChaseCameraPose Ghost = GTArcade::IntroShot(Pawn->GetRun().GetPositionM(), Spec.StartHeadingRadians, GTGetAircraftSpec(Spec.Aircraft).GetHullRadiusM(), GhostIntro.ShotSeconds());
	// A plain blend, not BlendSafe: the shot stays within about 11 m of the aircraft, which is in the air; the shot clearance (25 m above the highest ground in a stencil) lifted it far
	// above the roofs in a canyon, and the first packaged run showed a city aerial instead of the aircraft.
	InOutPose = GTShots::Blend(InOutPose, Ghost, B);
}
