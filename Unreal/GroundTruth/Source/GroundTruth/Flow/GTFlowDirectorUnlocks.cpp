// TERRAIN RUN ARCADE: the director's side of the session unlock (Jake, 2026-12-07: the fifth aircraft "needs to be unlocked in a play session"). The rule is plain C++
// (Arcade/GTArcadeUnlocks.h, tested in GroundTruthTests/Test_ArcadeUnlocks.cpp and Test_Nightjar.cpp); this file feeds it the flow's events and applies what it decides:
// the Free Fly roster's lock, the mission list's LOCKED row, the flow's "the session goes on" flag, the attract flight's skip and the result screen's one line.
// Every function here is called from one line in GTFlowDirector.cpp (as Flow/GTFlowDirectorFreeFly.cpp does), so the booth loop's code stays as it is.
// Two more things live here because they came with ANTIPODE and need the director: the flow's Fly cap following the mission's own clock (GTArcade::FlyHardCapFor), and
// -GTTileLog, the in-flight terrain streaming measurement its speed was chosen with.

#include "Flow/GTFlowDirector.h"

#include "Arcade/GTArcadeNightjar.h"
#include "Arcade/GTArcadeStatsRuntime.h"
#include "Arcade/GTArcadeUnlocks.h"
#include "Misc/App.h"
#include "Cesium3DTileset.h"
#include "EngineUtils.h"
#include "Greybox/GTGreyboxPawn.h"
#include "GroundTruth.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace
{
	/** Today's local date as the unlock file keeps it ("YYYY-MM-DD"). */
	std::string GTULToday() { return std::string(TCHAR_TO_UTF8(*FDateTime::Now().ToString(TEXT("%Y-%m-%d")))); }
	FString GTULFile() { return FPaths::Combine(FPaths::ProjectSavedDir(), UTF8_TO_TCHAR(GTArcade::kUnlockFileName)); }
	bool GTULFlourish = false;   // the result on screen opened the jet for the day (not just for the session): the NEW AIRCRAFT UNLOCKED banner plays

	constexpr EGTAircraftId GTULAircraft = EGTAircraftId::Nightjar;   // the aircraft behind the lock (GTArcade::kUnlockAircraftName)

	/** -GTTileLog (a measurement, not a game feature): once a second of a flight, how much of the view the terrain has loaded (ACesium3DTileset::GetLoadProgress, 0..100, the lowest
	 *  over the visible tilesets) beside the aircraft's speed, and a summary line when the flight ends. It answers "how fast can ANTIPODE fly before the terrain cannot keep up". */
	struct FGTULTileLog
	{
		bool bOn = false;
		bool bFlying = false;
		double NextSampleSeconds = 0.0;
		double Sum = 0.0;
		double SpeedSum = 0.0;
		float Lowest = 100.0f;
		int32 Samples = 0;
		int32 Below99 = 0;
		int32 Below90 = 0;
	};
	FGTULTileLog GTULTiles;

	void GTULTickTileLog(const UWorld* World, const AGTGreyboxPawn* FlightPawn, bool bFly)
	{
		FGTULTileLog& T = GTULTiles;
		if (!T.bOn) { return; }
		if (bFly && FlightPawn && World)
		{
			const double Now = FPlatformTime::Seconds();
			if (!T.bFlying) { T = FGTULTileLog(); T.bOn = true; T.bFlying = true; T.NextSampleSeconds = Now; }
			if (Now < T.NextSampleSeconds) { return; }
			T.NextSampleSeconds = Now + 1.0;
			float Min = 100.0f;
			int32 Count = 0;
			for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
			{
				if (It->IsHidden() || !It->GetRootComponent() || !It->GetRootComponent()->IsVisible()) { continue; }
				++Count;
				Min = FMath::Min(Min, It->GetLoadProgress());
			}
			const double SpeedMps = FlightPawn->GetRun().GetSpeedMps();
			++T.Samples;
			T.Sum += Min;
			T.SpeedSum += SpeedMps;
			T.Lowest = FMath::Min(T.Lowest, Min);
			if (Min < 99.0f) { ++T.Below99; }
			if (Min < 90.0f) { ++T.Below90; }
			UE_LOG(LogGroundTruth, Display, TEXT("GTTILES %5.1f s  %4.0f m/s  terrain loaded %5.1f %% (the lowest of %d tilesets)"), FlightPawn->GetRun().GetElapsedSeconds(), SpeedMps, Min, Count);
		}
		else if (T.bFlying)
		{
			T.bFlying = false;
			const double N = T.Samples > 0 ? static_cast<double>(T.Samples) : 1.0;
			UE_LOG(LogGroundTruth, Display, TEXT("GTTILES flight over: %d samples a second apart, mean speed %.0f m/s, terrain loaded mean %.1f %%, lowest %.1f %%, %d samples under 99 %%, %d under 90 %%"),
				T.Samples, T.SpeedSum / N, T.Sum / N, T.Lowest, T.Below99, T.Below90);
		}
	}
}

void AGTFlowDirector::BeginUnlocks()
{
	// A check of the jet without an ACE RUN first: every session starts with it unlocked.
	bUnlockPreview = FParse::Param(FCommandLine::Get(), TEXT("GTArcadeUnlocked"));
	GTULTiles = FGTULTileLog();
	GTULTiles.bOn = FParse::Param(FCommandLine::Get(), TEXT("GTTileLog"));
	UnlockSession.End();
	bUnlockJetFlown = false;
	// The day's unlock: still open when the file says it was earned today (a restart, a crash and a reboot do not take it away).
	FString DayText;
	FFileHelper::LoadFileToString(DayText, *GTULFile());
	DayUnlock.Load(std::string(TCHAR_TO_UTF8(*DayText)), GTULToday());
	DayCheckRealSeconds = FPlatformTime::Seconds();
	const bool bOpenAtStart = !IsCardLocked(GTULAircraft);
	Flow.SetRosterLocked(GTULAircraft, !bOpenAtStart);
	Flow.Config.bDebriefContinuesSession = false;
	Flow.Config.AttractSkipAircraft = bOpenAtStart ? EGTAircraftId::Count : GTULAircraft;
	Snapshot.Unlock = FGTUnlockState();
	Snapshot.Unlock.AircraftName = GTArcade::kUnlockAircraftName;
	Snapshot.Unlock.bUnlocked = bOpenAtStart;
	if (!GTArcade::IsUnlockAircraft(GTAircraftName(GTULAircraft)))
	{
		UE_LOG(LogGroundTruth, Error, TEXT("GTUNLOCK the lock names %s but the aircraft behind it is %s."), UTF8_TO_TCHAR(GTArcade::kUnlockAircraftName), UTF8_TO_TCHAR(GTAircraftName(GTULAircraft)));
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTUNLOCK %s: %s (one ACE RUN in a session unlocks it: every gate, par or better, the full scan; the end of the session locks it again)."),
		UTF8_TO_TCHAR(GTArcade::kUnlockAircraftName), bUnlockPreview ? TEXT("unlocked for every session (-GTArcadeUnlocked)") : (DayUnlock.IsUnlocked() ? TEXT("UNLOCKED, earned earlier today (unlocks.json)") : TEXT("locked")));
}

bool AGTFlowDirector::IsCardLocked(EGTAircraftId Id) const
{
	return Id == GTULAircraft && !bUnlockPreview && !UnlockSession.IsUnlocked() && !DayUnlock.IsUnlocked();
}

int32 AGTFlowDirector::UnlockCardIndex() const
{
	for (size_t I = 0; I < Snapshot.Aircraft.size(); ++I) { if (Snapshot.Aircraft[I].Id == GTULAircraft) { return static_cast<int32>(I); } }
	return -1;
}

void AGTFlowDirector::ApplyUnlockState()
{
	const bool bOpen = !IsCardLocked(GTULAircraft);
	Flow.SetRosterLocked(GTULAircraft, !bOpen);                                      // the Free Fly aircraft select's tile
	Flow.Config.AttractSkipAircraft = bOpen ? EGTAircraftId::Count : GTULAircraft;     // the unattended flight never shows a locked aircraft
	// The mission list's row, in place: the rows keep their order, so the list's cursor stays where it is.
	const int32 Card = UnlockCardIndex();
	for (FGTGlobePin& Pin : GlobePins)
	{
		if (!GTArcade::IsUnlockAircraft(Pin.AircraftName)) { continue; }
		Pin.bLocked = !bOpen || Card < 0;
		Pin.AircraftIndex = Pin.bLocked ? -1 : Card;
	}
}

void AGTFlowDirector::UpdateUnlocks(const FGTFlowEvents& Events)
{
	const bool bWasOpen = !IsCardLocked(GTULAircraft);
	// A new day locks the jet again: checked as the Wall or the mission list opens and every 15 s while one of them is up, never in a flight or on a result.
	{
		const EGTFlowState Now = Flow.GetState();
		const double Real = FPlatformTime::Seconds();
		if ((Now == EGTFlowState::Wall || Now == EGTFlowState::Choose) && DayUnlock.IsUnlocked() && (Events.bStateChanged || Real - DayCheckRealSeconds >= 15.0))
		{
			DayCheckRealSeconds = Real;
			if (DayUnlock.Refresh(GTULToday())) { UE_LOG(LogGroundTruth, Display, TEXT("GTUNLOCK the day changed: %s locks again."), UTF8_TO_TCHAR(GTArcade::kUnlockAircraftName)); }
		}
	}
	if (Events.bNewSession)
	{
		// The Wall's Start. The attract flight (nobody at the controls) is not a session.
		if (Flow.IsAttractDemo()) { UnlockSession.End(); } else { UnlockSession.Begin(); }
		bUnlockJetFlown = false;
	}
	if (Events.bStartRun)
	{
		UnlockSession.StartRun();
		GTULFlourish = false;
		// The unattended autopilot gets one flight with the jet open, whatever it flies (the jet when it has a card; nothing else if gt.Flow.Finished leaves the jet out), so a
		// soak run can never loop on "the session goes on". Seen 2026-12-07: a finished list without the jet flew PETREL's ACE RUN again and again.
		if (bWasOpen && !Flow.IsFreeFly() && (Flow.GetSelectedAircraft() == GTULAircraft || Settings.bFlowAutopilot)) { bUnlockJetFlown = true; }
		// The flow's Fly cap follows the mission's own clock (GTArcade::FlyHardCapFor): ANTIPODE's run may last 300 s, the booth's missions 150 (their cap stays the flow's 160).
		const AGTGreyboxPawn* RunPawn = Pawn.Get();
		const double RunLimitSeconds = (RunPawn && RunPawn->HasMission() && !Flow.IsFreeFly()) ? RunPawn->GetMission()->Spec.RunLimitSeconds : 0.0;
		Flow.Config.FlyHardCapSeconds = GTArcade::FlyHardCapFor(FGTFlowConfig().FlyHardCapSeconds, RunLimitSeconds);
		// -GTTileLogSpeed=<fraction of cruise> with -GTTileLog (the measurement only): the unattended pilot flies the unlock aircraft faster than its tune allows (cruise at most),
		// to see the terrain at boost speed. It may go wide of the gates; the flight's result means nothing.
		float MeasureSpeed = 0.0f;
		if (GTULTiles.bOn && AutoPilotPilot.IsValid() && Pawn.IsValid() && Pawn->HasMission() && Pawn->GetMission()->Spec.Aircraft == GTULAircraft
			&& FParse::Value(FCommandLine::Get(), TEXT("GTTileLogSpeed="), MeasureSpeed) && MeasureSpeed > 0.0f)
		{
			FGTRoutePilotConfig PilotConfig;
			PilotConfig.bFlyGates = true;
			GTArcade::TuneRoutePilotFor(GTULAircraft, PilotConfig);
			PilotConfig.SpeedFraction = MeasureSpeed;
			PilotConfig.SharpTurnDegrees = 360.0;   // never back to cruise for a turn: the speed is the point
			AutoPilotPilot = MakeUnique<FGTRoutePilot>(Pawn->GetMission()->Spec.Route, PilotConfig);
			Pawn->SetInputSource(AutoPilotPilot.Get());
			UE_LOG(LogGroundTruth, Display, TEXT("GTTILES measurement pilot: %.2f x cruise (-GTTileLogSpeed)."), MeasureSpeed);
		}
	}
	// A flight's result is known when the result screen is entered (CaptureResult ran before this call). Free Fly has no result screen; the attract flight is nobody's.
	if (Events.bStateChanged && Events.To == EGTFlowState::Debrief && bResultCaptured)
	{
		const bool bCounts = !bAttractSession && !Flow.IsAttractDemo();
		const GTArcade::FAceReport Report = GTArcade::AceReport(CachedSummary);
		const bool bUnlockedNow = UnlockSession.RecordRun(CachedSummary, 0, bCounts);
		if (bUnlockedNow && !bUnlockPreview)
		{
			// Earned: the jet stays open for the rest of the local day, through a restart. Only the first one of the day plays the banner.
			GTULFlourish = DayUnlock.Grant(GTULToday());
			if (GTULFlourish && !FFileHelper::SaveStringToFile(FString(UTF8_TO_TCHAR(DayUnlock.ToJson().c_str())), *GTULFile()))
			{
				UE_LOG(LogGroundTruth, Warning, TEXT("GTUNLOCK could not write %s: the jet is open for this session only."), *GTULFile());
			}
		}
		UE_LOG(LogGroundTruth, Display, TEXT("GTUNLOCK result on %s: finished %d, gates %d (%d of %d, %d missed), par %d (%.1f s against %.1f s), scan %d (attempted %d) -> %s%s"),
			UTF8_TO_TCHAR(CachedSummary.MissionId.c_str()), Report.bFinished ? 1 : 0, Report.bGates ? 1 : 0, CachedSummary.GatesPassed, CachedSummary.GatesTotal, CachedSummary.GatesMissed,
			Report.bPar ? 1 : 0, CachedSummary.FlightSeconds, CachedSummary.ParSeconds, Report.bScan ? 1 : 0, Report.bHasScan ? 1 : 0,
			Report.IsAce() ? TEXT("ACE RUN") : TEXT("not an ACE RUN"), bUnlockedNow ? TEXT(": AIRCRAFT UNLOCKED") : (bCounts ? TEXT("") : TEXT(" (not counted: nobody at the controls)")));
	}
	if (Events.bContinueSession)
	{
		// The result screen was left for the cards with the session open (FGTFlowConfig::bDebriefContinuesSession). The director's own session is one flight's id and log:
		// that one ends here and the next begins, as it does at the Wall; the unlock is the cabinet session's and stays.
		EndSession(!bAttractSession);
		BeginSession();
		UE_LOG(LogGroundTruth, Display, TEXT("GTUNLOCK the session goes on: back to the cards with %s unlocked."), UTF8_TO_TCHAR(GTArcade::kUnlockAircraftName));
	}
	if (Events.bEndSession)
	{
		UnlockSession.End();
		bUnlockJetFlown = false;
	}
	const bool bOpen = !IsCardLocked(GTULAircraft);
	if (bOpen != bWasOpen)
	{
		ApplyUnlockState();
		UE_LOG(LogGroundTruth, Display, TEXT("GTUNLOCK %s is now %s."), UTF8_TO_TCHAR(GTArcade::kUnlockAircraftName), bOpen ? TEXT("UNLOCKED for this session") : TEXT("locked again (the session ended)"));
	}
	// While the session holds the jet, the result screen leads back to the cards. The unattended autopilot only for one more flight (the jet's): a soak run must end.
	Flow.Config.bDebriefContinuesSession = GTArcade::SessionContinuesAfterDebrief(UnlockSession) && !(Settings.bFlowAutopilot && bUnlockJetFlown);
	Snapshot.Unlock.bUnlocked = bOpen;
	Snapshot.Unlock.CardIndex = UnlockCardIndex();   // the locked row's stats come from this card
	Snapshot.Unlock.bJustUnlocked = UnlockSession.JustUnlocked() && !bUnlockPreview && GTULFlourish;
	static const bool bFlourishPreview = FParse::Param(FCommandLine::Get(), TEXT("GTUnlockFlourishPreview"));   // a check of the banner: every result screen plays it
	if (bFlourishPreview) { Snapshot.Unlock.bJustUnlocked = Flow.GetState() == EGTFlowState::Debrief; }   // the check switch has nothing to announce: the jet was open already
	GTULTickTileLog(GetWorld(), Pawn.Get(), Flow.GetState() == EGTFlowState::Fly);   // -GTTileLog only

	// ARCADE usage statistics (Arcade/GTArcadeStatsRuntime.h): feed this frame's events and flight, and take the Wall's FUN FACTS card for the snapshot.
	{
		const AGTGreyboxPawn* StatsPawn = Pawn.Get();
		GTArcadeStatsRT::FInput In;
		In.RealSeconds = RealSeconds;
		In.Dt = FMath::Clamp(FApp::GetDeltaTime(), 0.0, 0.1);
		In.bCounts = !bAttractSession && !Flow.IsAttractDemo();
		In.bOnWall = Flow.GetState() == EGTFlowState::Wall;
		In.bFlying = Flow.GetState() == EGTFlowState::Fly && StatsPawn && StatsPawn->IsFlightActive();
		In.bNewSession = Events.bNewSession;
		In.bStartRun = Events.bStartRun;
		In.bResult = Events.bStateChanged && Events.To == EGTFlowState::Debrief && bResultCaptured;
		In.bSessionEnded = Events.bEndSession;
		if (StatsPawn)
		{
			In.RunDistanceM = StatsPawn->GetRun().GetDistanceFlownM();
			In.SpeedMps = StatsPawn->GetRun().GetSpeedMps();
			In.AltitudeM = StatsPawn->GetRun().GetAltitudeM();
			if (In.bStartRun && StatsPawn->HasMission())
			{
				const FGTGreyboxMission& M = *StatsPawn->GetMission();
				In.Location = !M.DisplayName.empty() ? M.DisplayName : M.MissionId;
				In.Aircraft = GTAircraftName(M.Spec.Aircraft);
				In.Mode = Flow.IsFreeFly() ? "freefly" : "single";
			}
		}
		if (In.bResult)
		{
			In.GatesPassed = CachedSummary.GatesPassed;
			In.bCrashed = CachedSummary.Outcome == EGTRunOutcome::Crashed;
			In.bAce = GTArcade::IsAceRun(CachedSummary);
			In.bUnlockedJet = UnlockSession.JustUnlocked() && !bUnlockPreview;
		}
		GTArcadeStatsRT::Update(In, Snapshot.FunFact);
	}
}
