#include "Greybox/GTGreyboxSettings.h"
#include "Scoring/GTScoring.h"
#include "Flow/GTPlayerSettings.h"

#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"

namespace
{
	TAutoConsoleVariable<FString> GTGBCVarAircraft(TEXT("gt.Aircraft"), TEXT("PETREL"),
		TEXT("Ground Truth greybox: aircraft to fly (LANTERN, PETREL, HALCYON). Applies when the aircraft is selected or the mission reloads."), ECVF_Default);
	TAutoConsoleVariable<FString> GTGBCVarMission(TEXT("gt.Mission"), TEXT(""),
		TEXT("Ground Truth greybox: mission_id from Config/missions.json (overrides gt.Aircraft)."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarAssist(TEXT("gt.Greybox.Assist"), 1,
		TEXT("Ground Truth greybox: 1 = terrain-hug assist on (default), 0 = off."), ECVF_Default);
	TAutoConsoleVariable<FString> GTGBCVarFlightAssist(TEXT("gt.Flight.Assist"), TEXT("Auto"),
		TEXT("Ground Truth: height assist: Auto (each aircraft's default: PETREL Off since 2026-11-10, LANTERN and HALCYON Hug), Guard (ground guard under the assist minimum only), Hug (full terrain hug) or Off. Read when a run starts; also -GTAssist=<mode>."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarCrash(TEXT("gt.Flight.Crash"), 1,
		TEXT("Ground Truth: 1 = hitting the ground or a canyon wall with the aircraft's hull is a CRASH that ends the run (default); 0 = the old arcade bounce. Also -GTNoCrash."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarPullUp(TEXT("gt.Flight.PullUp"), 0,
		TEXT("Ground Truth: 1 = a LIGHT automatic pull-up in the last moments before a predicted terrain impact (never for a wall). Default 0. Also -GTPullUp."), ECVF_Default);
	TAutoConsoleVariable<float> GTGBCVarBoostSeconds(TEXT("gt.Flight.BoostSeconds"), 0.0f,
		TEXT("Ground Truth: seconds of full boost from a full boost bar (fixed wing). 0 = each aircraft's own value (PETREL and HALCYON 4). Read when a run starts."), ECVF_Default);
	TAutoConsoleVariable<float> GTGBCVarBoostRefill(TEXT("gt.Flight.BoostRefillSeconds"), 0.0f,
		TEXT("Ground Truth: seconds to refill the boost bar from empty; an emptied bar locks boost until full. 0 = each aircraft's own value (8). Read when a run starts."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarGates(TEXT("gt.Flight.Gates"), 1,
		TEXT("Ground Truth: 1 = fly the mission's optional gates (they only score; missing one never fails a run), 0 = no gates. Also -GTNoGates."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarGateRings(TEXT("gt.Flight.GateRings"), 1,
		TEXT("Ground Truth: 1 = draw a ring at each gate, 0 = hide the rings (the gates still score). Also -GTNoGateRings."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarMarkers(TEXT("gt.Flight.Markers"), 0,
		TEXT("Ground Truth: 1 = show the map's baked greybox markers (route dots, start sphere, goal/relay cylinders, radar cone) in play, 0 = hide them (default). Test aid. Also -GTMarkers."), ECVF_Default);
	// [Gemini GEM-FLIGHT] Default WallAssist off (0) so corridor lane-keeping never fights Waimea slalom steering or clamps speed.
	TAutoConsoleVariable<int32> GTGBCVarWallAssist(TEXT("gt.Greybox.WallAssist"), 0,
		TEXT("Ground Truth greybox: 0 = soft corridor wall assist off (default), 1 = on (only where the mission has a corridor block)."), ECVF_Default);
	// [Gemini GEM-FLIGHT] Fixed-wing gamepad pitch inversion toggle (stick Y only; keyboard W/S & arrows never inverted).
	TAutoConsoleVariable<int32> GTGBCVarInvertPitch(TEXT("gt.Input.InvertPitch"), -1,
		TEXT("Ground Truth: -1 = use the player setting (default; the settings menu, Tab or Start; classic inverted flight is the default), 0 = force gamepad left stick up climbs, 1 = force pull back climbs (fixed-wing stick Y only)."), ECVF_Default);
	TAutoConsoleVariable<float> GTGBCVarReadyTimeout(TEXT("gt.Greybox.ReadyTimeout"), 0.0f,
		TEXT("Ground Truth greybox: seconds before the Ready screen launches by itself (0 = wait for a button)."), ECVF_Default);
	TAutoConsoleVariable<float> GTGBCVarEndedTimeout(TEXT("gt.Greybox.EndedTimeout"), 0.0f,
		TEXT("Ground Truth greybox: seconds before a finished run restarts by itself (0 = wait for a button)."), ECVF_Default);
	TAutoConsoleVariable<float> GTGBCVarSnapKm(TEXT("gt.Greybox.SnapGeoreferenceKm"), 20.0f,
		TEXT("Ground Truth greybox: move the level's Cesium georeference origin to the mission anchor when it is farther than this many km."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarFlow(TEXT("gt.Flow.Enabled"), 1, TEXT("Ground Truth: 1 = run the booth loop, 0 = the bare greybox."), ECVF_Default);
	// Default LANTERN,PETREL,HALCYON (2026-11-17, first complete draft): one real mission per aircraft (Zion, Waimea, Wadi Rum; HALCYON moved to Lauterbrunnen 2026-11-28).
	TAutoConsoleVariable<FString> GTGBCVarFinished(TEXT("gt.Flow.Finished"), TEXT("LANTERN,PETREL,HALCYON,WREN,NIGHTJAR"),
		TEXT("Ground Truth: comma list of finished aircraft offered on Choose your aircraft (LANTERN,PETREL,HALCYON). One entry skips the Choose screen."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarFloorInFlight(TEXT("gt.Flow.FloorInFlight"), 0,
		TEXT("Ground Truth: 1 = keep the translucent radar-floor mesh visible while flying (also -GTFloorInFlight). Default 0: the floor is shown on the Brief only (Y toggles it), where it is explained; in flight the HUD margin says hidden or seen."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarRadarRules(TEXT("gt.Flow.RadarRules"), 1,
		TEXT("Ground Truth: 0 = radar rules off (2026-11-19 freeze): the run is given no radar floor, so the aircraft is never seen or locked and no exposure is scored. Default 1 (rules on)."), ECVF_Default);
	TAutoConsoleVariable<float> GTGBCVarWallAuto(TEXT("gt.Flow.WallAutoSeconds"), 0.0f, TEXT("Ground Truth: seconds before the Wall starts a flight by itself (0 = wait for a button)."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarOverlay(TEXT("gt.Flow.Overlay"), 1, TEXT("Ground Truth: 1 = draw the developer flow overlay (until the real UI is wired)."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarPreferSynthetic(TEXT("gt.Greybox.PreferSynthetic"), 0, TEXT("Ground Truth: 1 = prefer the synthetic mission over a real one in missions.json."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarStartHidden(TEXT("gt.Greybox.StartHidden"), 1, TEXT("Ground Truth greybox: 1 = lower the start height when the mission would start above the radar floor."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarOverlayDebug(TEXT("gt.Flow.OverlayDebug"), 0, TEXT("Ground Truth: 1 = draw the developer overlay even while the real UI is attached."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarShots(TEXT("gt.Flow.Shots"), 0, TEXT("Ground Truth: 1 = write a screenshot per flow state (also -GTFlowShots)."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarAutopilot(TEXT("gt.Flow.Autopilot"), 0, TEXT("Ground Truth: 1 = scripted buttons and pilot walk the whole loop (also -GTFlowAutopilot)."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarQuit(TEXT("gt.Flow.Quit"), 0, TEXT("Ground Truth: 1 = quit when the first session returns to the Wall (also -GTFlowQuit)."), ECVF_Default);
	TAutoConsoleVariable<float> GTGBCVarAutoHug(TEXT("gt.Flow.AutopilotHug"), 20.0f, TEXT("Ground Truth: the autopilot's height above ground in metres."), ECVF_Default);
	TAutoConsoleVariable<float> GTGBCVarAutoSpeed(TEXT("gt.Flow.AutopilotSpeed"), 1.5f, TEXT("Ground Truth: the autopilot's speed as a fraction of cruise."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarKiosk(TEXT("gt.Booth.Kiosk"), 0, TEXT("Ground Truth: 1 = kiosk (booth) mode: neither the gamepad nor Esc exits the game; only the staff chord does. 0 = development (Esc exits)."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarClickThrough(TEXT("gt.Flow.ClickThrough"), 0, TEXT("Ground Truth: 1 = the autopilot walks the loop through the UI's pointer targets (mouse path); also -GTFlowClickThrough."), ECVF_Default);
	TAutoConsoleVariable<int32> GTGBCVarHud(TEXT("gt.Greybox.Hud"), 1, TEXT("Ground Truth greybox: 1 = draw the HUD."), ECVF_Default);
}

FGTGreyboxSettings GTGreyboxReadSettings()
{
	FGTGreyboxSettings Settings;
	Settings.Aircraft = GTGBCVarAircraft.GetValueOnGameThread();
	Settings.MissionId = GTGBCVarMission.GetValueOnGameThread();
	Settings.bAssist = GTGBCVarAssist.GetValueOnGameThread() != 0;
	Settings.bWallAssist = GTGBCVarWallAssist.GetValueOnGameThread() != 0;
	{
		FString ModeText = GTGBCVarFlightAssist.GetValueOnGameThread();
		FString Flag;
		if (FParse::Value(FCommandLine::Get(), TEXT("GTAssist="), Flag) && !Flag.IsEmpty()) { ModeText = Flag; }
		EGTAssistMode Mode = EGTAssistMode::Auto;
		if (GTAssistModeFromString(TCHAR_TO_UTF8(*ModeText), Mode)) { Settings.AssistMode = Mode; }
		if (!Settings.bAssist) { Settings.AssistMode = EGTAssistMode::Off; }
		if (Settings.AssistMode == EGTAssistMode::Off) { Settings.bAssist = false; }
	}
	Settings.bCrash = GTGBCVarCrash.GetValueOnGameThread() != 0 && !FParse::Param(FCommandLine::Get(), TEXT("GTNoCrash"));
	Settings.bPullUp = GTGBCVarPullUp.GetValueOnGameThread() != 0 || FParse::Param(FCommandLine::Get(), TEXT("GTPullUp"));
	Settings.BoostSeconds = GTGBCVarBoostSeconds.GetValueOnGameThread();
	Settings.BoostRefillSeconds = GTGBCVarBoostRefill.GetValueOnGameThread();
	Settings.bGates = GTGBCVarGates.GetValueOnGameThread() != 0 && !FParse::Param(FCommandLine::Get(), TEXT("GTNoGates"));
	Settings.bGateRings = GTGBCVarGateRings.GetValueOnGameThread() != 0 && !FParse::Param(FCommandLine::Get(), TEXT("GTNoGateRings"));
	Settings.bMarkers = GTGBCVarMarkers.GetValueOnGameThread() != 0 || FParse::Param(FCommandLine::Get(), TEXT("GTMarkers"));
	Settings.ReadyTimeoutSeconds =GTGBCVarReadyTimeout.GetValueOnGameThread();
	Settings.EndedTimeoutSeconds = GTGBCVarEndedTimeout.GetValueOnGameThread();
	Settings.SnapGeoreferenceKm = GTGBCVarSnapKm.GetValueOnGameThread();
	Settings.bHud = GTGBCVarHud.GetValueOnGameThread() != 0;
	Settings.bFlowEnabled = GTGBCVarFlow.GetValueOnGameThread() != 0;
	Settings.FinishedAircraft = GTGBCVarFinished.GetValueOnGameThread();
	Settings.FlowWallAutoSeconds = GTGBCVarWallAuto.GetValueOnGameThread();
	Settings.bFlowOverlay = GTGBCVarOverlay.GetValueOnGameThread() != 0;
	Settings.bPreferSynthetic = GTGBCVarPreferSynthetic.GetValueOnGameThread() != 0;
	Settings.bStartHidden = GTGBCVarStartHidden.GetValueOnGameThread() != 0;
	Settings.bOverlayDebug = GTGBCVarOverlayDebug.GetValueOnGameThread() != 0;
	Settings.bFlowShots = GTGBCVarShots.GetValueOnGameThread() != 0 || FParse::Param(FCommandLine::Get(), TEXT("GTFlowShots"));
	Settings.bFlowAutopilot = GTGBCVarAutopilot.GetValueOnGameThread() != 0 || FParse::Param(FCommandLine::Get(), TEXT("GTFlowAutopilot"));
	Settings.bFlowQuit = GTGBCVarQuit.GetValueOnGameThread() != 0 || FParse::Param(FCommandLine::Get(), TEXT("GTFlowQuit"));
	// Kiosk: the console variable, -GTKiosk, or DefaultGame.ini [/Script/GroundTruth.GTBooth] bKiosk=True; -GTNoKiosk forces development mode.
	bool bIniKiosk = false;
	if (GConfig) { GConfig->GetBool(TEXT("/Script/GroundTruth.GTBooth"), TEXT("bKiosk"), bIniKiosk, GGameIni); }
	Settings.bKiosk = (GTGBCVarKiosk.GetValueOnGameThread() != 0 || FParse::Param(FCommandLine::Get(), TEXT("GTKiosk")) || bIniKiosk) && !FParse::Param(FCommandLine::Get(), TEXT("GTNoKiosk"));
	Settings.bFloorInFlight = GTGBCVarFloorInFlight.GetValueOnGameThread() != 0 || FParse::Param(FCommandLine::Get(), TEXT("GTFloorInFlight"));
	Settings.bRadarRules = GTGBCVarRadarRules.GetValueOnGameThread() != 0;
	GTRadarRules() = Settings.bRadarRules;   // the UI and the scoring read this one switch
	Settings.bClickThrough =GTGBCVarClickThrough.GetValueOnGameThread() != 0 || FParse::Param(FCommandLine::Get(), TEXT("GTFlowClickThrough"));
	if (Settings.bClickThrough) { Settings.bFlowAutopilot = true; }   // click-through is a way of running the autopilot
	Settings.AutopilotHugM = GTGBCVarAutoHug.GetValueOnGameThread();
	Settings.AutopilotSpeed = GTGBCVarAutoSpeed.GetValueOnGameThread();
	// Command-line forms (-ExecCmds run after the first BeginPlay, too late for these, which are read once at startup): -GTMission=<mission_id>,
	// -GTFinished=<AIRCRAFT[,..]>, -GTAutopilotHug=<m>, -GTAutopilotSpeed=<fraction of cruise>. They override the console variables.
	FString Text;
	if (FParse::Value(FCommandLine::Get(), TEXT("GTMission="), Text) && !Text.IsEmpty()) { Settings.MissionId = Text; }
	if (FParse::Value(FCommandLine::Get(), TEXT("GTFinished="), Text, false) && !Text.IsEmpty()) { Settings.FinishedAircraft = Text; }   // false: keep the commas of a list (the default stops the value at the first one, so "PETREL,NIGHTJAR" read as PETREL)
	{
		int32 Visits = 1;
		if (FParse::Value(FCommandLine::Get(), TEXT("GTFlowVisits="), Visits)) { Settings.FlowVisits = FMath::Clamp(Visits, 1, 12); }
	}
	float Value = 0.0f;
	if (FParse::Value(FCommandLine::Get(), TEXT("GTAutopilotHug="), Value) && Value > 0.0f) { Settings.AutopilotHugM = Value; }
	if (FParse::Value(FCommandLine::Get(), TEXT("GTAutopilotSpeed="), Value) && Value > 0.0f) { Settings.AutopilotSpeed = Value; }
	return Settings;
}

bool GTInputInvertPitch()
{
	const int32 Forced = GTGBCVarInvertPitch.GetValueOnGameThread();
	return Forced < 0 ? GTPlayerSettings().bInvertPitch : Forced != 0;
}
