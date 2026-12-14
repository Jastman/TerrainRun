// TERRAIN RUN ARCADE: the game side of the usage statistics. See Arcade/GTArcadeStatsRuntime.h for what is counted and when it is written.
#include "Arcade/GTArcadeStatsRuntime.h"

#include <atomic>

#include "Arcade/GTArcadeBoards.h"
#include "Arcade/GTArcadeMach.h"
#include "Arcade/GTArcadeSettings.h"
#include "Arcade/GTArcadeStats.h"
#include "Async/Async.h"
#include "Cesium3DTileset.h"
#include "GroundTruth.h"
#include "HttpManager.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DateTime.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace
{
	struct FRuntime
	{
		bool bBegun = false;
		GTArcade::FGTArcadeStats Store;
		GTArcade::FFunFactClock Clock;
		std::string JsonPath, DailyPath;
		double LastFlushSeconds = 0.0;
		double LastRunDistanceM = 0.0;
		uint64 LastTiles = 0;
		double FirstFactDelay = GTArcade::kFunFactFirstDelaySeconds;
		std::vector<GTArcade::FFunFact> Facts;
		bool bFactsDirty = true;
		std::atomic<bool> bWriting{false};
		// Upload to the insights site (INSIGHTS_STATS_HANDOFF.md)
		bool bUploadOn = true;
		bool bUploadDirty = false;
		bool bUploadEverTried = false;
		bool bUploadBusy = false;
		double LastUploadAttempt = 0.0;
		double NowSeconds = 0.0;
		std::string Product = "arcade";
		std::string MachineId;
		std::string PendingPath;
		std::string StatusPath, StatusState, LastSentUtc;   // Saved/arcade_stats_status.json: state and time of the last upload, never the key
	};
	FRuntime& R()
	{
		static FRuntime* Instance = new FRuntime();   // never destroyed: the exit hook and a worker thread may still use it
		return *Instance;
	}

	std::string Today()
	{
		return TCHAR_TO_UTF8(*FDateTime::Now().ToString(TEXT("%Y-%m-%d")));
	}

	/** The store's text and the daily row go to disk on a worker thread; one write at a time (a busy writer just leaves the store dirty for the next frame). */
	bool Flush(bool bBlocking)
	{
		FRuntime& S = R();
		if (!S.Store.IsDirty()) { return true; }
		bool bExpected = false;
		if (!S.bWriting.compare_exchange_strong(bExpected, true))
		{
			if (!bBlocking) { return false; }
			while (S.bWriting.load()) { FPlatformProcess::Sleep(0.005f); }
			bExpected = false;
			if (!S.bWriting.compare_exchange_strong(bExpected, true)) { return false; }
		}
		const std::string Json = GTArcade::StatsToJson(S.Store.S);
		const GTArcade::FDaily Delta = S.Store.TakeDailyDelta();
		const std::string Date = Today();
		S.Store.MarkClean();
		auto Write = [Json, Delta, Date]()
		{
			FRuntime& W = R();
			const bool bOk = GTArcade::WriteFileAtomic(W.JsonPath, Json);
			if (!Delta.IsZero()) { GTArcade::AppendDaily(W.DailyPath, Date, Delta); }
			if (!bOk) { UE_LOG(LogGroundTruth, Warning, TEXT("GTSTATS could not write %s."), UTF8_TO_TCHAR(W.JsonPath.c_str())); }
			W.bWriting.store(false);
		};
		if (bBlocking) { Write(); } else { Async(EAsyncExecution::ThreadPool, Write); }
		return true;
	}

	/** The upload key from Tokens\stats_key, GT_STATS_KEY or %USERPROFILE%\.config\groundtruth\stats_key. Never logged or printed. Empty = no upload. */
	std::string ReadStatsKey()
	{
		const FString Env = FPlatformMisc::GetEnvironmentVariable(TEXT("GT_STATS_KEY"));
		if (!Env.IsEmpty()) { return GTArcade::TrimKey(TCHAR_TO_UTF8(*Env)); }
		TArray<FString> Candidates;
		Candidates.Add(FPaths::Combine(FPaths::RootDir(), TEXT("Tokens"), TEXT("stats_key")));
		Candidates.Add(FPaths::Combine(FPaths::ProjectDir(), TEXT(".."), TEXT("Tokens"), TEXT("stats_key")));
		Candidates.Add(FPaths::Combine(FPlatformProcess::BaseDir(), TEXT(".."), TEXT(".."), TEXT(".."), TEXT("Tokens"), TEXT("stats_key")));
		Candidates.Add(FPaths::Combine(FPlatformMisc::GetEnvironmentVariable(TEXT("USERPROFILE")), TEXT(".config"), TEXT("groundtruth"), TEXT("stats_key")));
		for (const FString& C : Candidates)
		{
			std::string Text;
			if (GTArcade::ReadFileText(TCHAR_TO_UTF8(*FPaths::ConvertRelativePathToFull(C)), Text))
			{
				const std::string K = GTArcade::TrimKey(Text);
				if (!K.empty()) { return K; }
			}
		}
		return std::string();
	}

	/** Writes the status file for the Settings screen (only when the state or the last-sent time changed). State: on, no_key, offline, off. */
	void SetStatus(const char* State)
	{
		FRuntime& S = R();
		if (S.StatusPath.empty() || S.StatusState == State) { return; }
		S.StatusState = State;
		GTArcade::WriteFileAtomic(S.StatusPath, GTArcade::FormatStatsStatus(S.StatusState, S.LastSentUtc));
	}

	FString StatsUrl()
	{
		FString Url;
		if (FParse::Value(FCommandLine::Get(), TEXT("GTStatsUrl="), Url) && !Url.IsEmpty()) { return Url; }
		FString FromFile;
		if (FFileHelper::LoadFileToString(FromFile, *FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), TEXT("stats_url.txt"))))
		{
			FromFile.TrimStartAndEndInline();
			if (FromFile.StartsWith(TEXT("http"))) { return FromFile; }
		}
		return UTF8_TO_TCHAR(GTArcade::kStatsDefaultUrl);
	}

	/** One upload attempt: the payload is saved as the pending file first and removed on a 2xx answer; on any failure it stays and the next interval (or the next start) tries again.
	 *  Async (the HTTP module's thread, the answer on the game thread). bBlocking (the exit) waits up to three seconds. Silent without a key. */
	void Upload(bool bBlocking)
	{
		FRuntime& S = R();
		if (!S.bUploadOn || S.bUploadBusy) { return; }
		S.bUploadEverTried = true;   // also with no key: the disk is looked at once per interval, not every frame
		S.LastUploadAttempt = S.NowSeconds;
		const std::string Key = ReadStatsKey();
		if (Key.empty()) { SetStatus("no_key"); return; }
		std::string Daily;
		GTArcade::ReadFileText(S.DailyPath, Daily);
		const std::string Body = GTArcade::BuildUploadPayload(S.Product, S.MachineId, TCHAR_TO_UTF8(FApp::GetBuildVersion()), TCHAR_TO_UTF8(*FDateTime::UtcNow().ToIso8601()), S.Store.S, GTArcade::ParseDaily(Daily));
		GTArcade::WriteFileAtomic(S.PendingPath, Body);
		TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
		Req->SetURL(StatsUrl());
		Req->SetVerb(TEXT("POST"));
		Req->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		Req->SetHeader(TEXT("X-Stats-Key"), UTF8_TO_TCHAR(Key.c_str()));
		Req->SetTimeout(15.0f);
		Req->SetContentAsString(UTF8_TO_TCHAR(Body.c_str()));
		S.bUploadBusy = true;
		S.bUploadEverTried = true;
		S.LastUploadAttempt = S.NowSeconds;
		S.bUploadDirty = false;
		Req->OnProcessRequestComplete().BindLambda([](FHttpRequestPtr, FHttpResponsePtr Resp, bool bOk)
		{
			FRuntime& W = R();
			W.bUploadBusy = false;
			const int32 Code = (bOk && Resp.IsValid()) ? Resp->GetResponseCode() : 0;
			if (Code >= 200 && Code < 300) { IFileManager::Get().Delete(UTF8_TO_TCHAR(W.PendingPath.c_str()), false, true, true); W.LastSentUtc = TCHAR_TO_UTF8(*FDateTime::UtcNow().ToIso8601()); W.StatusState.clear(); SetStatus("on"); UE_LOG(LogGroundTruth, Display, TEXT("GTSTATS uploaded (%d)."), Code); }
			else { W.bUploadDirty = true; SetStatus("offline"); UE_LOG(LogGroundTruth, Display, TEXT("GTSTATS upload failed (%d); it stays queued and is tried again later."), Code); }
		});
		if (!Req->ProcessRequest()) { S.bUploadBusy = false; S.bUploadDirty = true; return; }
		if (bBlocking)
		{
			for (int I = 0; I < 60 && S.bUploadBusy; ++I) { FHttpModule::Get().GetHttpManager().Tick(0.05f); FPlatformProcess::Sleep(0.05f); }
		}
	}
}

namespace GTArcadeStatsRT
{
	void Begin()
	{
		FRuntime& S = R();
		if (S.bBegun) { return; }
		S.bBegun = true;
		const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), UTF8_TO_TCHAR(GTArcade::kScoresFolder));
		S.JsonPath = TCHAR_TO_UTF8(*FPaths::ConvertRelativePathToFull(FPaths::Combine(Dir, UTF8_TO_TCHAR(GTArcade::kStatsFile))));
		S.DailyPath = TCHAR_TO_UTF8(*FPaths::ConvertRelativePathToFull(FPaths::Combine(Dir, UTF8_TO_TCHAR(GTArcade::kStatsDailyFile))));
		GTArcade::FStats Loaded;
		const GTArcade::ELoad Result = GTArcade::LoadStats(S.JsonPath, Loaded);
		if (Result == GTArcade::ELoad::Corrupt)
		{
			// Keep the unreadable file for a look, start again from empty.
			const FString Bad = UTF8_TO_TCHAR(S.JsonPath.c_str());
			IFileManager::Get().Move(*(Bad + TEXT(".bad")), *Bad, true);
			UE_LOG(LogGroundTruth, Warning, TEXT("GTSTATS %s was unreadable: kept as .bad, starting again."), *Bad);
		}
		S.Store.Replace(Loaded);
		S.LastTiles = ACesium3DTileset::GetTilesNewlyRenderedTotal();
		if (FParse::Param(FCommandLine::Get(), TEXT("GTArcadeFunFactNow"))) { S.FirstFactDelay = 1.0; }   // a check: the first card comes a second after the Wall is up
		// The insights upload: product by the exe (the booth's build runs it only with -GTStatsUpload, so the booth is unchanged), a machine id made once and kept in Saved (never the host name).
		S.Product = FString(FPlatformProcess::ExecutableName()).Contains(TEXT("ARCADE"), ESearchCase::IgnoreCase) ? "arcade" : "booth";
		S.bUploadOn = S.Product == "arcade" || FParse::Param(FCommandLine::Get(), TEXT("GTStatsUpload"));
		if (FParse::Param(FCommandLine::Get(), TEXT("GTStatsNoUpload"))) { S.bUploadOn = false; }
		S.PendingPath = S.JsonPath + ".pending_upload";
		const FString IdPath = FPaths::Combine(Dir, TEXT("machine_id.txt"));
		FString Id;
		if (!FFileHelper::LoadFileToString(Id, *IdPath) || Id.TrimStartAndEnd().Len() < 16) { Id = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower(); FFileHelper::SaveStringToFile(Id, *IdPath); }
		S.MachineId = TCHAR_TO_UTF8(*Id.TrimStartAndEnd());
		S.bUploadDirty = IFileManager::Get().FileExists(UTF8_TO_TCHAR(S.PendingPath.c_str())) || !Loaded.IsEmpty();   // a queued payload, or earlier numbers never sent
		// The status file for Settings > Updates: state only (never the key). Starts from the last file (the time of the last upload), then says what this start knows.
		S.StatusPath = TCHAR_TO_UTF8(*FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), UTF8_TO_TCHAR(GTArcade::kStatsStatusFileName))));
		{
			std::string Old;
			if (GTArcade::ReadFileText(S.StatusPath, Old)) { S.LastSentUtc = GTArcade::ParseStatsStatus(Old).LastSentUtc; }
		}
		const bool bHaveKey = !ReadStatsKey().empty();
		UE_LOG(LogGroundTruth, Display, TEXT("GTSTATS stats key configured: %s."), bHaveKey ? TEXT("yes") : TEXT("no"));   // never the value
		SetStatus(!S.bUploadOn ? "off" : (!bHaveKey ? "no_key" : "on"));
		FCoreDelegates::OnPreExit.AddLambda([] { Flush(true); Upload(true); });
		UE_LOG(LogGroundTruth, Display, TEXT("GTSTATS %s (%s): %.1f h, %.0f km, %llu tiles, %llu sessions so far."), UTF8_TO_TCHAR(S.JsonPath.c_str()),
			Result == GTArcade::ELoad::Ok ? TEXT("loaded") : (Result == GTArcade::ELoad::Missing ? TEXT("new") : TEXT("restarted")),
			Loaded.FlightSeconds / 3600.0, Loaded.Km, static_cast<unsigned long long>(Loaded.Tiles), static_cast<unsigned long long>(Loaded.Sessions));
	}

	void Update(const FInput& In, FGTFunFactState& OutCard)
	{
		FRuntime& S = R();
		Begin();
		GTArcade::FGTArcadeStats& St = S.Store;
		bool bFlushNow = false;

		if (In.bNewSession && In.bCounts) { St.AddSession(); S.bFactsDirty = true; }
		if (In.bStartRun && In.bCounts)
		{
			St.FlightStarted(In.Location, In.Aircraft, In.Mode, FDateTime::Now().GetHour());
			S.LastRunDistanceM = In.RunDistanceM;
			S.bFactsDirty = true;
		}
		const uint64 Tiles = ACesium3DTileset::GetTilesNewlyRenderedTotal();
		if (In.bFlying && In.bCounts)
		{
			St.AddFlightTime(In.Dt, 0.0);
			const double Delta = In.RunDistanceM - S.LastRunDistanceM;
			if (Delta > 0.0 && Delta < 5000.0) { St.AddFlightTime(0.0, Delta / 1000.0); }
			if (Tiles > S.LastTiles) { St.AddTiles(Tiles - S.LastTiles); }
			St.NoteMach(GTArcade::MachNumber(In.SpeedMps, In.AltitudeM));
		}
		S.LastRunDistanceM = In.RunDistanceM;
		S.LastTiles = Tiles;
		if (In.bResult && In.bCounts)
		{
			St.FlightResult(In.GatesPassed, In.bCrashed, In.bAce, In.bUnlockedJet);
			S.bFactsDirty = true;
			bFlushNow = true;
		}
		if (In.bSessionEnded) { bFlushNow = true; }
		S.NowSeconds = In.RealSeconds;
		if (St.IsDirty()) { S.bUploadDirty = true; }
		if (S.bUploadOn && GTArcade::UploadDue(In.RealSeconds, S.LastUploadAttempt, S.bUploadEverTried, S.bUploadDirty)) { Upload(false); }
		if (St.IsDirty() && (bFlushNow || In.RealSeconds - S.LastFlushSeconds >= GTArcade::kStatsFlushSeconds))
		{
			if (Flush(false)) { S.LastFlushSeconds = In.RealSeconds; }
		}

		// The Wall's card.
		if (S.bFactsDirty && !In.bOnWall) { S.Facts = GTArcade::BuildFunFacts(St.S); S.bFactsDirty = false; }
		if (S.Facts.empty() && In.bOnWall && S.bFactsDirty) { S.Facts = GTArcade::BuildFunFacts(St.S); S.bFactsDirty = false; }
		const int Index = S.Clock.Update(In.RealSeconds, In.bOnWall, static_cast<int>(S.Facts.size()), S.FirstFactDelay);
		OutCard.bShow = Index >= 0;
		if (OutCard.bShow) { OutCard.Big = S.Facts[static_cast<size_t>(Index)].Big; OutCard.Label = S.Facts[static_cast<size_t>(Index)].Label; }
		else { OutCard.Big.clear(); OutCard.Label.clear(); }
	}

	void FlushNow() { Flush(true); }
}
