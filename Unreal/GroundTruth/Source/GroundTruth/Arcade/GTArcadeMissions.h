#pragma once

// TERRAIN RUN ARCADE, longer missions (ARCADE.md feature 8, 2026-12-07). Plain C++ and header-only, tested in GroundTruthTests/Test_ArcadeMissions.cpp.
//
// The booth's missions last 33 to 102 s at par. The arcade flies the same four places with the same mission ids, goals, relays and scan finales, on routes of 4 to 6
// minutes that begin further out: new legs upstream of the booth route, more gates, and mid-run checkpoints that pay a time bonus into a countdown clock
// (Flight/GTMission.h FGTCheckpoint, FGTMissionSpec::ClockSeconds; the run is FGTFlightRun).
//
// The booth's data is not touched. The long missions are their own data file (kMissionOverlayFile, written by Scripts/world_gen_missions.py --arcade --write from the
// bakes under Content/GroundTruthData/RadarFloor/arcade and the configs under Tools/radar_floor/missions_arcade). At start-up the arcade build installs that file as
// GTMissionsDocumentHook (Greybox/GTGreyboxMission.h): every reader of Config/missions.json then sees the long entry in place of the booth entry with the same
// mission_id. No file: the booth's missions fly (logged). -GTBoothMissions on the command line does the same on purpose (A/B runs, short test flights).
//
// The flow's own Fly cap follows each mission's run_limit_s (GTArcade::FlyHardCapFor in Arcade/GTArcadeNightjar.h), so a long clock needs no change to the flow.

#include <memory>
#include <string>

#include "Greybox/GTGreyboxMission.h"

namespace GTArcade
{
	/** The master switch: false flies the booth's missions in the arcade build. */
	inline constexpr bool kLongMissions = true;
	/** The long missions' data file, relative to the project folder (staged with the rest of Content/GroundTruthData). */
	inline constexpr const char* kMissionOverlayFile = "Content/GroundTruthData/Arcade/missions_arcade.json";
	inline constexpr const char* kMissionOverlaySchema = "groundtruth.missions_arcade/1";
	/** The command-line switch that keeps the booth's missions for one run. */
	inline constexpr const char* kBoothMissionsSwitch = "GTBoothMissions";

	/** The missions the overlay lists, or -1 when it is not a groundtruth.missions_arcade/1 document. */
	inline int MissionOverlayCount(const FGTJsonValue& Overlay)
	{
		std::string Schema;
		const FGTJsonValue* Long = Overlay.Find("missions");
		if (!Overlay.IsObject() || !Overlay.GetString("schema", Schema) || Schema != kMissionOverlaySchema || !Long || !Long->IsArray()) { return -1; }
		return static_cast<int>(Long->Items.size());
	}

	/** In Doc (a parsed groundtruth.missions/1 document) replaces every mission whose mission_id the overlay lists by the overlay's entry, in place (the file order, and so
	 *  the first-mission-of-an-aircraft rule, stays). Missions the overlay does not list are untouched; an overlay mission with no namesake is ignored (the arcade never adds
	 *  a mission this way). Returns the number replaced, or -1 when Overlay is not an overlay document (Doc untouched). */
	inline int ApplyMissionOverlay(FGTJsonValue& Doc, const FGTJsonValue& Overlay)
	{
		if (MissionOverlayCount(Overlay) < 0) { return -1; }
		const FGTJsonValue* Long = Overlay.Find("missions");
		int Replaced = 0;
		for (size_t K = 0; Doc.IsObject() && K < Doc.Keys.size() && K < Doc.Items.size(); ++K)
		{
			if (Doc.Keys[K] != "missions" || !Doc.Items[K].IsArray()) { continue; }
			for (FGTJsonValue& Mission : Doc.Items[K].Items)
			{
				std::string Id;
				if (!Mission.IsObject() || !Mission.GetString("mission_id", Id)) { continue; }
				for (const FGTJsonValue& Entry : Long->Items)
				{
					std::string LongId;
					if (Entry.IsObject() && Entry.GetString("mission_id", LongId) && LongId == Id)
					{
						const FGTJsonValue Copy = Entry;
						Mission = Copy;
						++Replaced;
						break;
					}
				}
			}
		}
		return Replaced;
	}

	/** Parses the overlay file's text and installs it as GTMissionsDocumentHook. False with Error (and nothing installed) on a bad document. OutCount: missions listed. */
	inline bool InstallMissionOverlay(const std::string& OverlayJsonText, std::string& Error, int* OutCount = nullptr)
	{
		const std::shared_ptr<FGTJsonValue> Overlay = std::make_shared<FGTJsonValue>();
		if (!GTParseJson(OverlayJsonText, *Overlay, Error)) { return false; }
		const int Count = MissionOverlayCount(*Overlay);
		if (Count < 0) { Error = std::string("not a ") + kMissionOverlaySchema + " document"; return false; }
		if (OutCount) { *OutCount = Count; }
		GTMissionsDocumentHook() = [Overlay](FGTJsonValue& Doc) { ApplyMissionOverlay(Doc, *Overlay); };
		return true;
	}

	/** Back to the booth's missions (tests; the game at shutdown). */
	inline void RemoveMissionOverlay() { GTMissionsDocumentHook() = nullptr; }
}
