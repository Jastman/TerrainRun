#include "Flow/GTWallCapture.h"

#include "Flow/GTFlowController.h"
#include "Flow/GTFlowSnapshot.h"
#include "Greybox/GTGreyboxPawn.h"
#include "GroundTruth.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

bool FGTWallCapture::IsRequested()
{
	return FCString::Strifind(FCommandLine::Get(), TEXT("-GTWallCapture")) != nullptr;   // -GTWallCapture, -GTWallCapture=<dir> (and any -GTWallCapture* option)
}

void FGTWallCapture::Begin()
{
	if (bBegun) { return; }
	bBegun = true;
	const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"));
	FString Dir;
	if (FParse::Value(FCommandLine::Get(), TEXT("GTWallCapture="), Dir) && !Dir.IsEmpty()) { OutputDir = FPaths::ConvertRelativePathToFull(Dir); }
	else { OutputDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), TEXT("WallCapture"), Stamp)); }
	IFileManager::Get().MakeDirectory(*FPaths::Combine(OutputDir, TEXT("frames")), true);

	double Value = 0.0;
	if (FParse::Value(FCommandLine::Get(), TEXT("GTWallCaptureFps="), Value) && Value >= 10.0 && Value <= 120.0) { Fps = Value; }
	FString Text;
	if (FParse::Value(FCommandLine::Get(), TEXT("GTWallCaptureFpv="), Text, false))
	{
		TArray<FString> Parts;
		Text.ParseIntoArray(Parts, TEXT(","), true);
		FpvPeriod = Parts.Num() > 0 ? FCString::Atod(*Parts[0]) : 0.0;
		FpvSeconds = Parts.Num() > 1 ? FCString::Atod(*Parts[1]) : 4.0;
		if (FpvPeriod <= 0.0 || FpvSeconds <= 0.0 || FpvSeconds >= FpvPeriod) { FpvPeriod = 0.0; }
	}
	if (FParse::Value(FCommandLine::Get(), TEXT("GTWallCaptureExt="), Text) && (Text == TEXT("png") || Text == TEXT("bmp") || Text == TEXT("jpg"))) { Ext = Text; }
	FParse::Value(FCommandLine::Get(), TEXT("GTWallCaptureTag="), Tag);
	FString StateList = TEXT("Choose,Drop,Launch,Fly,Scan,Debrief,Recap");
	FParse::Value(FCommandLine::Get(), TEXT("GTWallCaptureStates="), StateList, false);
	StateList.ParseIntoArray(States, TEXT(","), true);

	// Deterministic frame stepping: every frame advances exactly 1/Fps of game time.
	FApp::SetUseFixedTimeStep(true);
	FApp::SetFixedDeltaTime(1.0 / Fps);
	// -dumpmovie was only needed to make the viewport render off-window at start-up; we name and request the frames ourselves.
	const bool bDumpMovie = GIsDumpingMovie != 0;
	GIsDumpingMovie = 0;
	// The greybox Canvas HUD draws into the 3D frame (the Slate UI does not); the frames carry terrain and aircraft only.
	if (IConsoleVariable* Hud = IConsoleManager::Get().FindConsoleVariable(TEXT("gt.Greybox.Hud"))) { Hud->Set(0, ECVF_SetByCode); }

	CsvBuffer = TEXT("frame,file,state,serial,state_t,game_t,clock,cam,seen,lock,agl,alt,speed,togoal,gates_passed,gates_missed,boost,crashed\n");
	FFileHelper::SaveStringToFile(FString(), *FPaths::Combine(OutputDir, TEXT("events.jsonl")));
	UE_LOG(LogGroundTruth, Display, TEXT("GTWALLCAP begin: %s, %.0f fps fixed step, states %s, fpv %.1f/%.1f s, %s frames%s"), *OutputDir, Fps, *StateList, FpvPeriod, FpvSeconds, *Ext,
		bDumpMovie ? TEXT("") : TEXT(" (WARNING: started without -dumpmovie; the viewport renders to the window and the read-back may fail)"));
}

bool FGTWallCapture::IsCapturedState(const char* StateName) const
{
	const FString Name = UTF8_TO_TCHAR(StateName);
	for (const FString& S : States) { if (S.Equals(Name, ESearchCase::IgnoreCase)) { return true; } }
	return false;
}

void FGTWallCapture::Event(const FString& Kind, const FString& DetailJson)
{
	EventBuffer += FString::Printf(TEXT("{\"frame\":%d,\"game_t\":%.3f,\"kind\":\"%s\"%s%s}\n"), Frames, GameSeconds, *Kind, DetailJson.IsEmpty() ? TEXT("") : TEXT(","), *DetailJson);
	UE_LOG(LogGroundTruth, Display, TEXT("GTWALLCAP event %s frame %d t=%.2f %s"), *Kind, Frames, GameSeconds, *DetailJson);
}

void FGTWallCapture::Flush()
{
	if (!CsvBuffer.IsEmpty())
	{
		FFileHelper::SaveStringToFile(CsvBuffer, *FPaths::Combine(OutputDir, TEXT("frames.csv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append);
		CsvBuffer.Reset();
	}
	if (!EventBuffer.IsEmpty())
	{
		FFileHelper::SaveStringToFile(EventBuffer, *FPaths::Combine(OutputDir, TEXT("events.jsonl")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append);
		EventBuffer.Reset();
	}
}

void FGTWallCapture::Update(const FGTFlowSnapshot& S, AGTGreyboxPawn* Pawn, const FString& MissionId, const FString& AircraftName)
{
	if (!bBegun || bFinished) { return; }
	GameSeconds += FApp::GetDeltaTime();
	if (!MissionId.IsEmpty()) { Mission = MissionId; }
	if (!AircraftName.IsEmpty()) { Aircraft = AircraftName; }
	const char* StateName = GTFlowStateName(S.State);
	const FString State = UTF8_TO_TCHAR(StateName);
	const FGTLiveFlight& L = S.Live;

	if (S.StateSerial != LastSerial)
	{
		Event(TEXT("state"), FString::Printf(TEXT("\"from\":\"%s\",\"to\":\"%s\",\"serial\":%u,\"mission\":\"%s\",\"aircraft\":\"%s\""), *LastState, *State, S.StateSerial, *Mission, *Aircraft));
		if (LastState == TEXT("Fly") && bForcedFpv && Pawn) { Pawn->SetFirstPerson(false); bForcedFpv = false; }
		LastSerial = S.StateSerial;
		LastState = State;
	}
	const bool bFly = S.State == EGTFlowState::Fly;
	if (bFly)
	{
		if (L.bSeen != bLastSeen) { Event(L.bSeen ? TEXT("seen_on") : TEXT("seen_off"), FString::Printf(TEXT("\"margin_m\":%.1f,\"lock\":%.3f,\"agl\":%.1f"), L.HiddenMarginM, L.LockFraction, L.AglM)); bLastSeen = L.bSeen; }
		if (L.bBoostActive != bLastBoost) { Event(L.bBoostActive ? TEXT("boost_on") : TEXT("boost_off"), FString()); bLastBoost = L.bBoostActive; }
		if (L.GatesPassed > LastGatesPassed) { Event(TEXT("gate_pass"), FString::Printf(TEXT("\"passed\":%d,\"of\":%d,\"bullseye\":%s"), L.GatesPassed, L.GatesTotal, L.bLastGateBullseye ? TEXT("true") : TEXT("false"))); }
		if (L.GatesMissed > LastGatesMissed) { Event(TEXT("gate_miss"), FString::Printf(TEXT("\"missed\":%d,\"of\":%d"), L.GatesMissed, L.GatesTotal)); }
		LastGatesPassed = L.GatesPassed;
		LastGatesMissed = L.GatesMissed;
		if (L.bCrashed && !bLastCrashed) { Event(TEXT("crash"), FString::Printf(TEXT("\"wall\":%s"), L.bImpactWall ? TEXT("true") : TEXT("false"))); }
		bLastCrashed = L.bCrashed;

		// The low forward cut: first person for the last FpvSeconds of every FpvPeriod of the Fly state (not in the first period, so each clip opens on the chase camera).
		if (Pawn && FpvPeriod > 0.0)
		{
			const double Phase = FMath::Fmod(S.StateSeconds, FpvPeriod);
			const bool bWant = S.StateSeconds > FpvPeriod * 0.5 && Phase >= FpvPeriod - FpvSeconds && !L.bCrashed;
			if (bWant != Pawn->IsFirstPerson())
			{
				Pawn->SetFirstPerson(bWant);
				bForcedFpv = bWant;
				Event(TEXT("camera"), FString::Printf(TEXT("\"cam\":\"%s\""), bWant ? TEXT("fpv") : TEXT("chase")));
			}
		}
	}

	// While the load gate holds the world render off (gt.Flow.LoadSkipWorldRender) the viewport is black under the Slate loading screen: no frames then.
	if (S.Loading.bActive != bLastLoading)
	{
		Event(S.Loading.bActive ? TEXT("loading_on") : TEXT("loading_off"), FString());
		bLastLoading = S.Loading.bActive;
	}
	if (IsCapturedState(StateName) && !S.Loading.bActive)
	{
		if (FScreenshotRequest::IsScreenshotRequested())
		{
			++SkippedBusy;   // the previous frame's request was not taken (no viewport draw that frame); never queue two
		}
		else
		{
			const FString File = FString::Printf(TEXT("frames/f_%06d.%s"), Frames, *Ext);
			FScreenshotRequest::RequestScreenshot(FPaths::Combine(OutputDir, File), false, false);
			const bool bFpv = Pawn && Pawn->IsFirstPerson();
			CsvBuffer += FString::Printf(TEXT("%d,%s,%s,%u,%.3f,%.3f,%.2f,%s,%d,%.3f,%.1f,%.1f,%.1f,%.0f,%d,%d,%d,%d\n"),
				Frames, *File, *State, S.StateSerial, S.StateSeconds, GameSeconds, L.ClockSeconds, bFpv ? TEXT("fpv") : TEXT("chase"), L.bSeen ? 1 : 0, L.LockFraction,
				L.AglM, L.AltitudeM, L.SpeedMps, L.DistanceToGoalM, L.GatesPassed, L.GatesMissed, L.bBoostActive ? 1 : 0, L.bCrashed ? 1 : 0);
			++Frames;
			if ((Frames % 30) == 0) { Flush(); }
			if ((Frames % 300) == 0) { UE_LOG(LogGroundTruth, Display, TEXT("GTWALLCAP %d frames (%s, game %.1f s)"), Frames, *State, GameSeconds); }
		}
	}
}

void FGTWallCapture::Finish(const TCHAR* Why)
{
	if (!bBegun || bFinished) { return; }
	bFinished = true;
	Event(TEXT("end"), FString::Printf(TEXT("\"why\":\"%s\""), Why));
	Flush();
	FString StatesJson;
	for (const FString& S : States) { StatesJson += (StatesJson.IsEmpty() ? TEXT("\"") : TEXT(",\"")) + S + TEXT("\""); }
	const FString Json = FString::Printf(TEXT("{\n  \"tag\": \"%s\",\n  \"mission\": \"%s\",\n  \"aircraft\": \"%s\",\n  \"fps\": %.3f,\n  \"ext\": \"%s\",\n  \"states\": [%s],\n  \"fpv_period_s\": %.2f,\n  \"fpv_seconds\": %.2f,\n  \"frames\": %d,\n  \"skipped_busy\": %d,\n  \"game_seconds\": %.2f,\n  \"end\": \"%s\",\n  \"utc\": \"%s\"\n}\n"),
		Tag.IsEmpty() ? *Aircraft : *Tag, *Mission, *Aircraft, Fps, *Ext, *StatesJson, FpvPeriod, FpvSeconds, Frames, SkippedBusy, GameSeconds, Why, *FDateTime::UtcNow().ToIso8601());
	FFileHelper::SaveStringToFile(Json, *FPaths::Combine(OutputDir, TEXT("capture.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	UE_LOG(LogGroundTruth, Display, TEXT("GTWALLCAP done: %d frames (%d skipped busy) in %s (%s)"), Frames, SkippedBusy, *OutputDir, Why);
}
