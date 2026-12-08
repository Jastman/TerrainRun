#pragma once

// TERRAIN RUN ARCADE: guest aircraft (2026-12-07, Jake's fourth aircraft: WREN, the Cesium camera quad). Plain C++ and header-only like GTArcadeModes.h, no Unreal types,
// tested in GroundTruthTests/Test_Wren.cpp.
//
// Config/missions.json gives every mission ONE aircraft and the Choose list shows one aircraft per row. WREN has no mission of its own: it flies an existing mission as a
// GUEST (the table below). The host mission's route, gates, radar floor, relay, lighting, music and scan are used as they are, so missions.json and everything baked from it
// stay untouched and any later change to the host mission reaches the guest for free. Only the aircraft changes: the flight model, the model on screen, the camera, the
// sound and the HUD all follow FGTMissionSpec::Aircraft, which ApplyGuestAircraft sets right after the mission has loaded (Greybox/GTGreyboxPawn.cpp LoadMission).
//
// On the Choose list a guest is one more row after the others ("ZION NATIONAL PARK, UTAH / WREN / EASY"); the rows before it keep their order. The two rows of one site
// share one marker on the globe (IsShadowedPin) and one board on the Wall (IsRepeatMission): the high scores are per mission, so a guest ranks on its host mission's board.
//
// To give WREN a mission of its own later: add it to missions.json with "aircraft_id": "WREN" and delete its row here. Nothing else needs to change.

#include <cstddef>
#include <string>

#include "Flight/GTAircraft.h"

namespace GTArcade
{
	struct FGuestFlight
	{
		EGTAircraftId Aircraft;
		const char* HostMissionId;   // a mission_id of Config/missions.json that belongs to another aircraft
	};

	inline constexpr int kGuestCount = 1;

	inline const FGuestFlight& GuestFlight(int Index)
	{
		static const FGuestFlight Table[kGuestCount] = {
			{EGTAircraftId::Wren, "real_lantern_zion"},   // Zion National Park, Utah: LANTERN's slot canyon, the other easy multirotor run
		};
		return Table[Index < 0 ? 0 : (Index >= kGuestCount ? kGuestCount - 1 : Index)];
	}

	/** The mission a guest aircraft flies; "" for an aircraft that is not a guest (its missions are its own entries in missions.json). */
	inline const char* GuestMissionOf(EGTAircraftId Aircraft)
	{
		for (int I = 0; I < kGuestCount; ++I) { if (GuestFlight(I).Aircraft == Aircraft) { return GuestFlight(I).HostMissionId; } }
		return "";
	}

	/** True when Aircraft flies MissionId as a guest. */
	inline bool IsGuestOf(EGTAircraftId Aircraft, const std::string& MissionId)
	{
		const char* Host = GuestMissionOf(Aircraft);
		return Host[0] != '\0' && MissionId == Host;
	}

	/** The mission id to load for a request "this aircraft, this mission id": the request's own id when it has one; for a guest aircraft asked for by name alone, its host
	 *  mission; otherwise "" (the loader then picks the aircraft's own mission, as before). */
	inline std::string MissionIdToLoad(const std::string& AircraftName, const std::string& MissionId)
	{
		if (!MissionId.empty()) { return MissionId; }
		EGTAircraftId Id = EGTAircraftId::Petrel;
		return GTAircraftFromString(AircraftName.c_str(), Id) ? std::string(GuestMissionOf(Id)) : std::string();
	}

	/** Call after a mission has loaded, with the aircraft that was asked for. When that aircraft is a guest of the loaded mission the flight becomes the guest's: the
	 *  mission's aircraft is replaced, and a per-mission tuning block ("aircraft_tuning", written for the host aircraft) is dropped so the guest flies its own numbers.
	 *  Returns true when it changed anything. Any other request (the host itself, an unknown name, a guest asked for on a mission it does not fly) leaves all three alone. */
	inline bool ApplyGuestAircraft(const std::string& WantedAircraftName, const std::string& LoadedMissionId, EGTAircraftId& InOutAircraft, FGTAircraftSpec& InOutTuning, bool& bInOutHasTuning)
	{
		EGTAircraftId Wanted = EGTAircraftId::Petrel;
		if (!GTAircraftFromString(WantedAircraftName.c_str(), Wanted) || Wanted == InOutAircraft || !IsGuestOf(Wanted, LoadedMissionId)) { return false; }
		InOutAircraft = Wanted;
		InOutTuning = GTGetAircraftSpec(Wanted);
		bInOutHasTuning = false;
		return true;
	}

	/** The Wall lists one board per mission: true for a card whose mission an earlier card in the list already flies (a guest's card after its host's). TCards is any
	 *  indexable list of cards with a std::string MissionId (FGTFlowSnapshot::Aircraft). */
	template <typename TCards>
	bool IsRepeatMission(const TCards& Cards, size_t Index)
	{
		if (Index >= Cards.size() || Cards[Index].MissionId.empty()) { return false; }
		for (size_t I = 0; I < Index; ++I) { if (Cards[I].MissionId == Cards[Index].MissionId) { return true; } }
		return false;
	}

	/** The Choose globe draws one marker per site: true for a pin that must NOT draw its marker because another row of the same mission draws it. The highlighted row
	 *  (Cursor, -1 = none) always keeps its own marker; without it the first row of the site does. TPins is any indexable list of pins with a std::string MissionId
	 *  (FGTGlobeState::Pins). The list rows are not affected: every row stays in the list. */
	template <typename TPins>
	bool IsShadowedPin(const TPins& Pins, int Index, int Cursor)
	{
		const int Count = static_cast<int>(Pins.size());
		if (Index < 0 || Index >= Count || Index == Cursor) { return false; }
		const std::string& Mission = Pins[static_cast<size_t>(Index)].MissionId;
		if (Mission.empty()) { return false; }
		if (Cursor >= 0 && Cursor < Count && Pins[static_cast<size_t>(Cursor)].MissionId == Mission) { return true; }
		for (int I = 0; I < Index; ++I) { if (Pins[static_cast<size_t>(I)].MissionId == Mission) { return true; } }
		return false;
	}
}
