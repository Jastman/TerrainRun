// TERRAIN RUN ARCADE, the flow after the mode cards (Jake, 2026-12-07): Free Fly's globe with the preset places (Arcade/GTArcadeLocations.h), the aircraft select and its roster
// (Arcade/GTArcadeFreeFly.h), the mission a free flight flies (Arcade/GTArcadeFreeFlyMission.h), the routing of all three modes in Flow/GTFlowController.h and the Versus
// Battle preview (FGTFlowConfig::bVersusPreview). The booth loop (the mode screen off) is unchanged.
#include <cctype>
#include <cmath>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include "Arcade/GTArcadeFlow.h"
#include "Arcade/GTArcadeFreeFly.h"
#include "Arcade/GTArcadeFreeFlyMission.h"
#include "Arcade/GTArcadeLocations.h"
#include "Arcade/GTArcadeModes.h"
#include "Flight/GTFlightRun.h"
#include "Flow/GTFlowController.h"
#include "Flow/GTUIInputAdapter.h"
#include "GTTestHarness.h"

namespace
{
	FGTFlowController GTFFMake(bool bModeSelect = true, bool bVersusPreview = false)
	{
		FGTFlowController C;
		C.Config.bWallAnyButtonStarts = true;
		C.Config.bModeSelect = bModeSelect;
		C.Config.bVersusPreview = bVersusPreview;
		C.Config.IdleReturnSeconds = 300.0;
		C.SetFinishedAircraft({EGTAircraftId::Petrel, EGTAircraftId::Halcyon, EGTAircraftId::Lantern});
		C.Reset();
		return C;
	}

	FGTFlowEvents GTFFTick(FGTFlowController& C, const FGTFlowInput& In = FGTFlowInput(), double Dt = 1.0 / 60.0, const FGTFlowHostStatus& Host = FGTFlowHostStatus())
	{
		return C.Tick(Dt, In, Host);
	}

	FGTFlowInput GTFFConfirm() { FGTFlowInput I; I.bConfirm = true; return I; }
	FGTFlowInput GTFFBack() { FGTFlowInput I; I.bBack = true; return I; }
	FGTFlowInput GTFFRight() { FGTFlowInput I; I.MoveX = 1; return I; }
	FGTFlowInput GTFFLeft() { FGTFlowInput I; I.MoveX = -1; return I; }
	FGTFlowInput GTFFDown() { FGTFlowInput I; I.MoveY = -1; return I; }
	FGTFlowInput GTFFUp() { FGTFlowInput I; I.MoveY = 1; return I; }
	FGTFlowInput GTFFBall(double X, double Y) { FGTFlowInput I; I.GlobeSpinX = X; I.GlobeSpinY = Y; return I; }

	FGTFlowSnapshot GTFFSnap(const FGTFlowController& C)
	{
		FGTFlowSnapshot S;
		C.FillSnapshot(S);
		return S;
	}

	int GTFFPlace(const char* Id)
	{
		for (int I = 0; I < GTArcade::kLocationCount; ++I) { if (std::string(GTArcade::Location(I).Id) == Id) { return I; } }
		return -1;
	}

	/** Wall -> the mode cards (past the Wall guard and the cards' own guard). */
	void GTFFToCards(FGTFlowController& C)
	{
		GTFFTick(C, FGTFlowInput(), 1.0);
		GTFFTick(C, GTFFConfirm());
		GTFFTick(C, FGTFlowInput(), 0.5);
	}

	/** ... -> FREE FLY confirmed: the globe, past its guard. */
	void GTFFToGlobe(FGTFlowController& C)
	{
		GTFFToCards(C);
		GTFFTick(C, GTFFRight());
		GTFFTick(C, GTFFRight());
		GTFFTick(C, GTFFConfirm());
		GTFFTick(C, FGTFlowInput(), 0.5);
	}

	/** ... -> the highlighted place confirmed: the aircraft select, past its guard. */
	void GTFFToAircraft(FGTFlowController& C)
	{
		GTFFToGlobe(C);
		GTFFTick(C, GTFFConfirm());
		GTFFTick(C, FGTFlowInput(), 0.5);
	}

	/** ... -> the highlighted aircraft confirmed, the tiles loaded, the countdown done: the flight. */
	void GTFFToFlight(FGTFlowController& C)
	{
		GTFFToAircraft(C);
		GTFFTick(C, GTFFConfirm());
		FGTFlowHostStatus Ready;
		Ready.bMissionReady = true;
		GTFFTick(C, FGTFlowInput(), C.Config.DropSeconds + 0.1, Ready);
		GTFFTick(C, FGTFlowInput(), C.Config.LaunchPreflightSeconds + C.Config.LaunchCountSeconds + 0.1, Ready);
	}
}

// ---- the places --------------------------------------------------------------------------------------------------------------------------

GT_TEST(arcade_freefly_places_are_real_names_with_sane_coordinates_and_heights)
{
	GT_CHECK(GTArcade::kLocationCount >= 12 && GTArcade::kLocationCount <= 17);
	std::set<std::string> Ids, Names;
	int Cities = 0;
	for (int I = 0; I < GTArcade::kLocationCount; ++I)
	{
		const GTArcade::FLocation& L = GTArcade::Location(I);
		const std::string Id = L.Id, Name = L.Name;
		GT_CHECK(!Id.empty() && !Name.empty());
		for (const char Ch : Id) { GT_CHECK((Ch >= 'a' && Ch <= 'z') || Ch == '_'); }                          // lower case: it becomes the mission id and a log key
		for (const char Ch : Name) { GT_CHECK((Ch >= 'A' && Ch <= 'Z') || Ch == ' '); }                        // the one name on screen, in capitals
		GT_CHECK_MSG(Name.size() <= 16, "%s is too long for one row of the list", L.Name);
		GT_CHECK_MSG(Ids.insert(Id).second, "%s is listed twice", L.Id);
		GT_CHECK_MSG(Names.insert(Name).second, "%s is listed twice", L.Name);
		GT_CHECK_RANGE(L.LatDeg, -GTArcade::kBallMaxLatDeg + 2.0, GTArcade::kBallMaxLatDeg - 2.0);             // the trackball can centre every place (its view stops at 72 degrees)
		GT_CHECK_RANGE(L.LonDeg, -180.0, 180.0);
		GT_CHECK(L.HeadingDeg >= 0.0 && L.HeadingDeg < 360.0);
		// Ellipsoidal metres: the Dead Sea shore is near -410, Everest 8849.
		GT_CHECK_RANGE(L.FloorM, -450.0, 6000.0);
		GT_CHECK_MSG(L.GroundM >= L.FloorM - 1.0 && L.TopM > L.GroundM, "%s: the ground under the start is not below the floor, the top is above the ground", L.Name);
		GT_CHECK_MSG(L.Kind != GTArcade::EPlaceKind::City || L.bOsmBuildings, "%s: a city has buildings", L.Name);
		const double Multi = GTArcade::StartHeightM(L, GTArcade::EStartClass::Multirotor), Prop = GTArcade::StartHeightM(L, GTArcade::EStartClass::PropWing);
		const double Jet = GTArcade::StartHeightM(L, GTArcade::EStartClass::Jet), High = GTArcade::StartHeightM(L, GTArcade::EStartClass::HighJet);
		GT_CHECK_MSG(Multi >= L.GroundM + 25.0 && Multi <= L.GroundM + 60.0, "%s: a multirotor must start 25 to 60 m above the ground", L.Name);
		GT_CHECK_MSG(Prop >= L.GroundM + 150.0 && Prop <= L.GroundM + 300.0, "%s: PETREL must start 150 to 300 m above the ground", L.Name);
		GT_CHECK_MSG(Multi > L.FloorM && Prop > Multi && Jet > Prop && High > Jet, "%s: the four start heights must climb and sit above the floor", L.Name);
		GT_CHECK_MSG(High <= 9000.0, "%s: the jet starts above the sky the game draws", L.Name);
		if (L.Kind == GTArcade::EPlaceKind::City)
		{
			GT_CHECK_MSG(Jet >= L.TopM + 50.0 && High >= L.TopM + 1000.0, "%s: the jets must clear the tallest building", L.Name);
			GT_CHECK_MSG(High - L.GroundM >= 1500.0 && High - L.GroundM <= 2500.0, "%s: ANTIPODE over a city is 1.5 to 2.5 km up", L.Name);
		}
		else if (L.Kind != GTArcade::EPlaceKind::Coast)
		{
			GT_CHECK_MSG(High - L.GroundM >= 3000.0, "%s: ANTIPODE over mountains and canyons is a few km up", L.Name);
		}
		if (L.bOsmBuildings) { ++Cities; }
	}
	GT_CHECK(Cities >= 3);
	// Two places are never so close that the trackball's highlight could flicker between them (its margin is kBallSwitchMarginDeg).
	for (int A = 0; A < GTArcade::kLocationCount; ++A)
	{
		for (int B = A + 1; B < GTArcade::kLocationCount; ++B)
		{
			const double Apart = GTArcade::GlobeAngleDeg(GTArcade::Location(A).LatDeg, GTArcade::Location(A).LonDeg, GTArcade::Location(B).LatDeg, GTArcade::Location(B).LonDeg);
			GT_CHECK_MSG(Apart > 2.0 * GTArcade::kBallSwitchMarginDeg, "%s and %s are %.1f degrees apart", GTArcade::Location(A).Name, GTArcade::Location(B).Name, Apart);
		}
	}
	// Out of range reads as the nearest end, never out of the table.
	GT_CHECK(std::string(GTArcade::Location(-3).Id) == GTArcade::Location(0).Id);
	GT_CHECK(std::string(GTArcade::Location(99).Id) == GTArcade::Location(GTArcade::kLocationCount - 1).Id);
	// No conference reference anywhere (Jake, 2026-12-07).
	for (int I = 0; I < GTArcade::kLocationCount; ++I)
	{
		std::string All = std::string(GTArcade::Location(I).Id) + GTArcade::Location(I).Name;
		for (char& Ch : All) { Ch = static_cast<char>(std::tolower(static_cast<unsigned char>(Ch))); }
		GT_CHECK(All.find("itsec") == std::string::npos);
	}
}

GT_TEST(arcade_freefly_the_list_is_one_lap_of_the_world_to_the_east)
{
	// Every step down the list turns the globe east (never more than a degree back west), and the whole list is exactly one lap: the stick turns the globe as the ball does.
	double Lap = 0.0;
	for (int I = 0; I < GTArcade::kLocationCount; ++I)
	{
		const GTArcade::FLocation& A = GTArcade::Location(I);
		const GTArcade::FLocation& B = GTArcade::Location((I + 1) % GTArcade::kLocationCount);
		double East = B.LonDeg - A.LonDeg;
		while (East <= -180.0) { East += 360.0; }
		while (East > 180.0) { East -= 360.0; }
		GT_CHECK_MSG(East > -1.0, "%s to %s turns the globe %.1f degrees west", A.Name, B.Name, -East);
		GT_CHECK_MSG(East < 120.0, "%s to %s is %.0f degrees in one step", A.Name, B.Name, East);
		Lap += East;
	}
	GT_CHECK_NEAR(Lap, 360.0, 1.0e-6);
	GT_CHECK(std::string(GTArcade::Location(0).Id) == "grand_canyon");   // the place a new visitor sees first
}

GT_TEST(arcade_freefly_list_steps_wrap_and_the_nearest_place_is_the_place_itself)
{
	const int N = GTArcade::kLocationCount;
	GT_CHECK(GTArcade::StepLocation(0, 1) == 1);
	GT_CHECK(GTArcade::StepLocation(N - 1, 1) == 0);
	GT_CHECK(GTArcade::StepLocation(0, -1) == N - 1);
	GT_CHECK(GTArcade::StepLocation(5, 0) == 5);
	GT_CHECK(GTArcade::StepLocation(-7, 1) == 1);      // out of range counts from the first place
	GT_CHECK(GTArcade::StepLocation(N + 4, -1) == N - 1);
	for (int I = 0; I < N; ++I)
	{
		GT_CHECK_EQ(GTArcade::NearestLocation(GTArcade::Location(I).LatDeg, GTArcade::Location(I).LonDeg), I);
		GT_CHECK_EQ(GTArcade::NearestLocation(GTArcade::Location(I).LatDeg + 0.5, GTArcade::Location(I).LonDeg - 0.5), I);
	}
	GT_CHECK_NEAR(GTArcade::GlobeAngleDeg(10.0, 20.0, 10.0, 20.0), 0.0, 1.0e-6);
	GT_CHECK_NEAR(GTArcade::GlobeAngleDeg(0.0, 0.0, 0.0, 90.0), 90.0, 1.0e-9);
	GT_CHECK_NEAR(GTArcade::GlobeAngleDeg(0.0, 170.0, 0.0, -170.0), 20.0, 1.0e-9);   // across the date line
	GT_CHECK_NEAR(GTArcade::GlobeAngleDeg(90.0, 0.0, -90.0, 0.0), 180.0, 1.0e-9);
}

GT_TEST(arcade_freefly_petrel_keeps_its_land_starts_and_jets_keep_the_original_starts)
{
	for (int I = 0; I < GTArcade::kSlowStartCount; ++I)
	{
		const GTArcade::FSlowStart& O = GTArcade::SlowStart(I);
		const GTArcade::FLocation* Place = nullptr;
		for (int K = 0; K < GTArcade::kLocationCount; ++K) { if (std::string(GTArcade::Location(K).Id) == O.Id) { Place = &GTArcade::Location(K); } }
		GT_CHECK_MSG(Place != nullptr, "%s: the override names no place", O.Id);
		if (!Place) { continue; }
		GT_CHECK_MSG(O.bOverLand, "%s: a slow start must be over land, not water", O.Id);
		GT_CHECK_MSG(GTArcade::GlobeAngleDeg(O.LatDeg, O.LonDeg, Place->LatDeg, Place->LonDeg) * 111.195 <= GTArcade::kSlowStartRadiusKm, "%s: the slow start is too far from the place", O.Id);
		GT_CHECK_MSG(O.GroundM >= Place->FloorM && O.GroundM < Place->TopM, "%s: the street level is not above the floor", O.Id);
		GT_CHECK(O.HeadingDeg >= 0.0 && O.HeadingDeg < 360.0);
		const GTArcade::FLocation Wing = GTArcade::PlaceFor(*Place, GTArcade::EStartClass::PropWing);
		GT_CHECK(Wing.LatDeg == O.LatDeg && Wing.LonDeg == O.LonDeg && Wing.HeadingDeg == O.HeadingDeg && Wing.GroundM == O.GroundM);
	}
	for (int I = 0; I < GTArcade::kLocationCount; ++I)
	{
		const GTArcade::FLocation& L = GTArcade::Location(I);
		for (const GTArcade::EStartClass Class : {GTArcade::EStartClass::Jet, GTArcade::EStartClass::HighJet})
		{
			const GTArcade::FLocation Jet = GTArcade::PlaceFor(L, Class);
			GT_CHECK(Jet.LatDeg == L.LatDeg && Jet.LonDeg == L.LonDeg && Jet.HeadingDeg == L.HeadingDeg && Jet.GroundM == L.GroundM && Jet.FloorM == L.FloorM);
		}
	}
}

GT_TEST(arcade_freefly_copters_start_downtown_low_and_clear_the_catalogued_skyline_on_fallback)
{
	for (int I = 0; I < GTArcade::kLocationCount; ++I)
	{
		const GTArcade::FLocation& L = GTArcade::Location(I);
		const GTArcade::FLocation Q = GTArcade::PlaceFor(L, GTArcade::EStartClass::Multirotor);
		if (!L.bOsmBuildings)
		{
			GT_CHECK(Q.LatDeg == L.LatDeg && Q.LonDeg == L.LonDeg && Q.HeadingDeg == L.HeadingDeg && Q.GroundM == L.GroundM && Q.FloorM == L.FloorM);
			continue;
		}
		const double DistanceKm = GTArcade::GlobeAngleDeg(Q.LatDeg, Q.LonDeg, L.LatDeg, L.LonDeg) * 111.195;
		GT_CHECK_RANGE(DistanceKm, 0.3, GTArcade::kSlowStartRadiusKm);
		GT_CHECK_RANGE(GTArcade::StartHeightM(Q, GTArcade::EStartClass::Multirotor) - Q.GroundM, 25.0, 50.0);
		GT_CHECK(Q.FloorM < Q.GroundM && Q.HeadingDeg >= 0.0 && Q.HeadingDeg < 360.0);
		GT_CHECK(GTArcade::CopterFallbackHeightM(L) >= L.TopM + GTArcade::kJetCityClearanceM);
	}

	const GTArcade::FLocation& Philly = GTArcade::Location(GTFFPlace("philadelphia"));
	const GTArcade::FLocation Q = GTArcade::PlaceFor(Philly, GTArcade::EStartClass::Multirotor);
	GT_CHECK_RANGE(Q.LonDeg, -75.18, -75.16);   // Center City, not Penn's Landing
	GT_CHECK_RANGE(Q.HeadingDeg, 125.0, 140.0);   // Parkway toward City Hall
	const GTArcade::FLocation& Ny = GTArcade::Location(GTFFPlace("new_york"));
	const GTArcade::FLocation Midtown = GTArcade::PlaceFor(Ny, GTArcade::EStartClass::Multirotor);
	GT_CHECK_RANGE(Midtown.LatDeg, 40.75, 40.77);
	GT_CHECK_RANGE(Midtown.LonDeg, -73.99, -73.98);
	GT_CHECK_RANGE(Midtown.HeadingDeg, 208.0, 210.0);   // Manhattan avenue grid
}

GT_TEST(arcade_freefly_start_height_is_low_for_a_multirotor_higher_for_a_wing_and_highest_for_a_jet)
{
	const GTArcade::FLocation& L = GTArcade::Location(0);
	const double Lo = GTArcade::StartHeightM(L, false, 16.0);
	GT_CHECK(GTArcade::StartHeightM(L, false, 400.0) == Lo);              // a multirotor is low whatever its speed
	GT_CHECK(GTArcade::StartHeightM(L, true, 28.0) == GTArcade::StartHeightM(L, GTArcade::EStartClass::PropWing));
	GT_CHECK(GTArcade::StartHeightM(L, true, 165.0) == GTArcade::StartHeightM(L, GTArcade::EStartClass::Jet));
	GT_CHECK(GTArcade::StartHeightM(L, true, 400.0) == GTArcade::StartHeightM(L, GTArcade::EStartClass::HighJet));
	GT_CHECK(GTArcade::StartHeightM(L, GTArcade::EStartClass::HighJet) - L.GroundM >= 3000.0);
	// The real aircraft land in the class meant for them.
	const FGTAircraftSpec& Lantern = GTGetAircraftSpec(EGTAircraftId::Lantern);
	const FGTAircraftSpec& Petrel = GTGetAircraftSpec(EGTAircraftId::Petrel);
	const FGTAircraftSpec& Halcyon = GTGetAircraftSpec(EGTAircraftId::Halcyon);
	const FGTAircraftSpec& Wren = GTGetAircraftSpec(EGTAircraftId::Wren);
	const FGTAircraftSpec& Antipode = GTGetAircraftSpec(EGTAircraftId::Nightjar);
	GT_CHECK(GTArcade::StartClassOf(Lantern.IsFixedWing(), Lantern.CruiseSpeedMps) == GTArcade::EStartClass::Multirotor);
	GT_CHECK(GTArcade::StartClassOf(Wren.IsFixedWing(), Wren.CruiseSpeedMps) == GTArcade::EStartClass::Multirotor);
	GT_CHECK(GTArcade::StartClassOf(Petrel.IsFixedWing(), Petrel.CruiseSpeedMps) == GTArcade::EStartClass::PropWing);
	GT_CHECK(GTArcade::StartClassOf(Halcyon.IsFixedWing(), Halcyon.CruiseSpeedMps) == GTArcade::EStartClass::Jet);
	GT_CHECK(GTArcade::StartClassOf(Antipode.IsFixedWing(), Antipode.CruiseSpeedMps) == GTArcade::EStartClass::HighJet);
}

// ---- the roster --------------------------------------------------------------------------------------------------------------------------

GT_TEST(arcade_freefly_roster_is_a_table_of_real_aircraft_with_art_keys_and_one_line_notes)
{
	const int N = GTArcade::RosterCount();
	GT_CHECK(N >= 3 && N <= GTArcade::kMaxRoster);
	GT_CHECK(GTArcade::kMaxRoster == kGTMaxRosterTiles);
	std::set<int> Ids;
	std::set<std::string> Keys;
	for (int I = 0; I < N; ++I)
	{
		const GTArcade::FRosterEntry& E = GTArcade::RosterEntry(I);
		GT_CHECK(static_cast<int>(E.Id) < static_cast<int>(EGTAircraftId::Count));
		GT_CHECK_MSG(Ids.insert(static_cast<int>(E.Id)).second, "%s is in the roster twice", GTAircraftName(E.Id));
		const std::string Key = E.ArtKey;
		GT_CHECK(!Key.empty());
		for (const char Ch : Key) { GT_CHECK((Ch >= 'a' && Ch <= 'z') || (Ch >= '0' && Ch <= '9') || Ch == '_'); }   // a file name, lower case
		GT_CHECK(Keys.insert(Key).second);
		GT_CHECK(E.Agility > 0.0f && E.Agility <= 1.0f);
		const std::string Note = E.Handling;
		GT_CHECK_MSG(!Note.empty() && Note.size() <= 32, "%s: the handling note must fit one line of the stats panel", GTAircraftName(E.Id));
		GT_CHECK(E.LockedHint != nullptr);
		GT_CHECK_MSG(!E.bLockedAtStart || std::string(E.LockedHint).size() >= 4, "%s is locked with no word on how to earn it", GTAircraftName(E.Id));
		GT_CHECK(std::string(E.LockedHint).size() <= 24);
		// The name, the class line and the speed come from the flight model's own spec, so the panel cannot drift from what flies.
		const FGTAircraftSpec& Spec = GTGetAircraftSpec(E.Id);
		GT_CHECK(Spec.Id == E.Id);
		GT_CHECK(std::string(Spec.Name).size() >= 3 && std::string(Spec.ClassText).size() >= 3);
		const float Bar = GTArcade::RosterSpeedBar(Spec.MaxSpeedMps);
		GT_CHECK(Bar > 0.2f && Bar <= 1.0f);
		GT_CHECK_EQ(GTArcade::RosterIndexOf(E.Id), I);
	}
	GT_CHECK(GTArcade::RosterIndexOf(EGTAircraftId::Lantern) >= 0);
	GT_CHECK(GTArcade::RosterIndexOf(EGTAircraftId::Petrel) >= 0);
	GT_CHECK(GTArcade::RosterIndexOf(EGTAircraftId::Halcyon) >= 0);
	GT_CHECK(GTArcade::RosterIndexOf(EGTAircraftId::Count) == -1);
	GT_CHECK_EQ(GTArcade::RosterDefaultIndex(), GTArcade::RosterIndexOf(EGTAircraftId::Petrel));   // the cursor starts on the game's default aircraft
	GT_CHECK(!GTArcade::RosterEntry(GTArcade::RosterDefaultIndex()).bLockedAtStart);                // and that one can always be flown
	// The row reads slow to fast, left to right; the Speed bar agrees and is full for the fastest aircraft there is.
	float Fastest = 0.0f;
	for (int I = 0; I + 1 < N; ++I)
	{
		GT_CHECK(GTGetAircraftSpec(GTArcade::RosterEntry(I).Id).MaxSpeedMps <= GTGetAircraftSpec(GTArcade::RosterEntry(I + 1).Id).MaxSpeedMps);
	}
	for (int I = 0; I < N; ++I) { Fastest = std::max(Fastest, GTArcade::RosterSpeedBar(GTGetAircraftSpec(GTArcade::RosterEntry(I).Id).MaxSpeedMps)); }
	GT_CHECK_NEAR(Fastest, 1.0, 1.0e-6);
	GT_CHECK(GTArcade::RosterSpeedBar(16.0) < GTArcade::RosterSpeedBar(38.0) && GTArcade::RosterSpeedBar(38.0) < GTArcade::RosterSpeedBar(215.0));
	GT_CHECK(GTArcade::RosterSpeedBar(0.0) == 0.0f && GTArcade::RosterSpeedBar(-5.0) == 0.0f && GTArcade::RosterSpeedBar(1.0e6) == 1.0f);
	// The cursor wraps, and out of range reads as an end of the row.
	GT_CHECK(GTArcade::StepRoster(0, -1) == N - 1);
	GT_CHECK(GTArcade::StepRoster(N - 1, 1) == 0);
	GT_CHECK(GTArcade::StepRoster(1, 0) == 1);
	GT_CHECK(GTArcade::RosterEntry(-1).Id == GTArcade::RosterEntry(0).Id);
	GT_CHECK(GTArcade::RosterEntry(99).Id == GTArcade::RosterEntry(N - 1).Id);
}

// ---- the stage machine (no flow) ---------------------------------------------------------------------------------------------------------

GT_TEST(arcade_freefly_trackball_turns_the_globe_like_a_hand_on_it_and_stops_short_of_the_poles)
{
	GTArcade::FFreeFlyStage F;
	F.EnterGlobe(false, 0.0, 0.0);
	GT_CHECK(F.IsGlobe());
	const double Lat0 = F.ViewLatDeg(), Lon0 = F.ViewLonDeg();
	GT_CHECK_NEAR(Lat0, GTArcade::Location(0).LatDeg, 1.0e-9);            // a new stage looks at the highlighted place
	F.GlobeInput(0, -1, 50.0, 0.0);                                         // ball rolled right: the face of the globe goes right, so the view centre goes WEST
	GT_CHECK(F.ViewLonDeg() < Lon0);
	GT_CHECK_NEAR(F.ViewLatDeg(), Lat0, 1.0e-9);
	GT_CHECK(F.bBallSpinning);
	F.GlobeInput(0, -1, -50.0, 0.0);
	GT_CHECK_NEAR(F.ViewLonDeg(), Lon0, 1.0e-6);                            // and back again: the same travel the other way
	F.GlobeInput(0, -1, 0.0, 40.0);                                         // ball rolled down (toward the player): the north comes into view
	GT_CHECK(F.ViewLatDeg() > Lat0);
	GT_CHECK_NEAR(F.ViewLatDeg() - Lat0, 40.0 * GTArcade::kBallDegPerPixel, 1.0e-9);
	for (int I = 0; I < 200; ++I) { F.GlobeInput(0, -1, 0.0, 40.0); }
	GT_CHECK_NEAR(F.ViewLatDeg(), GTArcade::kBallMaxLatDeg, 1.0e-9);        // never over the pole
	for (int I = 0; I < 400; ++I) { F.GlobeInput(0, -1, 0.0, -40.0); }
	GT_CHECK_NEAR(F.ViewLatDeg(), -GTArcade::kBallMaxLatDeg, 1.0e-9);
	for (int I = 0; I < 500; ++I) { F.GlobeInput(0, -1, 90.0, 0.0); }      // many turns round: the longitude stays a longitude
	GT_CHECK_RANGE(F.ViewLonDeg(), -180.0, 180.0);
	GT_CHECK_RANGE(F.LocationIndex, 0, GTArcade::kLocationCount - 1);
}

GT_TEST(arcade_freefly_highlight_follows_the_ball_to_the_nearest_place_then_the_globe_settles_on_it)
{
	GTArcade::FFreeFlyStage F;
	F.EnterGlobe(false, 0.0, 0.0);
	GT_CHECK_EQ(F.LocationIndex, GTFFPlace("grand_canyon"));
	F.GlobeInput(0, -1, -4.0, 0.0);                                         // a nudge is not a new place
	GT_CHECK_EQ(F.LocationIndex, GTFFPlace("grand_canyon"));
	// Roll the globe east until New York is under the centre: the highlight has followed.
	int Changes = 0;
	for (int I = 0; I < 400 && F.ViewLonDeg() < GTArcade::Location(GTFFPlace("new_york")).LonDeg; ++I)
	{
		if (F.GlobeInput(0, -1, -6.0, -0.6)) { ++Changes; }
		F.Advance(1.0 / 60.0);
	}
	// New York and Philadelphia are only 1.1 degrees apart: the roll may end on either (the highlight stays on the nearer one by the switch margin).
	GT_CHECK(F.LocationIndex == GTFFPlace("new_york") || F.LocationIndex == GTFFPlace("philadelphia"));
	GT_CHECK(Changes >= 1 && Changes <= 4);                                 // it moved on, without flickering back and forth on the way
	GT_CHECK(F.bBallSpinning);
	// The ball is let go: after the rest time the globe glides onto the highlighted place and stops there.
	for (int I = 0; I < 20; ++I) { F.Advance(1.0 / 60.0); }
	GT_CHECK(F.bBallSpinning);                                              // 0.33 s: still the ball's
	for (int I = 0; I < 20; ++I) { F.Advance(1.0 / 60.0); }
	GT_CHECK(!F.bBallSpinning);
	for (int I = 0; I < 600; ++I) { F.Advance(1.0 / 60.0); }
	GT_CHECK_NEAR(F.ViewLatDeg(), F.Place().LatDeg, 1.0e-3);
	GT_CHECK_NEAR(F.ViewLonDeg(), F.Place().LonDeg, 1.0e-3);
}

GT_TEST(arcade_freefly_the_list_wins_over_the_ball_and_the_pointer_picks_a_row)
{
	GTArcade::FFreeFlyStage F;
	F.EnterGlobe(false, 0.0, 0.0);
	GT_CHECK(F.GlobeInput(1, -1, 0.0, 0.0));
	GT_CHECK_EQ(F.LocationIndex, 1);
	for (int I = 0; I < 600; ++I) { F.Advance(1.0 / 60.0); }               // the globe turns to it and settles
	GT_CHECK_NEAR(F.ViewLonDeg(), GTArcade::Location(1).LonDeg, 1.0e-3);
	F.GlobeInput(0, -1, 30.0, 0.0);
	GT_CHECK(F.bBallSpinning);
	GT_CHECK_EQ(F.LocationIndex, 1);                                        // a short roll stays on the place
	const double LonBefore = F.ViewLonDeg();
	GT_CHECK(F.GlobeInput(1, -1, 500.0, 500.0));                            // stick and ball in one frame: the stick's step counts, the ball's travel does not
	GT_CHECK_EQ(F.LocationIndex, 2);
	GT_CHECK(!F.bBallSpinning);
	GT_CHECK_NEAR(F.ViewLonDeg(), LonBefore, 1.0e-9);
	GT_CHECK(F.GlobeInput(-1, -1, 0.0, 0.0));
	GT_CHECK_EQ(F.LocationIndex, 1);
	GT_CHECK(F.GlobeInput(0, 7, 0.0, 0.0));                                 // the pointer on row 7
	GT_CHECK_EQ(F.LocationIndex, 7);
	GT_CHECK(!F.GlobeInput(0, 7, 0.0, 0.0));                                // the same row again: nothing changed
	GT_CHECK(!F.GlobeInput(0, 99, 0.0, 0.0));                               // a row that does not exist
	GT_CHECK_EQ(F.LocationIndex, 7);
	// A stage that is not the globe ignores globe input.
	F.EnterAircraft();
	GT_CHECK(!F.GlobeInput(1, 3, 10.0, 10.0));
	GT_CHECK_EQ(F.LocationIndex, 7);
}

GT_TEST(arcade_freefly_a_locked_aircraft_can_be_looked_at_but_not_flown_and_locks_outlive_the_visitor)
{
	GTArcade::FFreeFlyStage F;
	const int Halcyon = GTArcade::RosterIndexOf(EGTAircraftId::Halcyon);
	for (int I = 0; I < GTArcade::RosterCount(); ++I) { GT_CHECK(F.IsLocked(I) == GTArcade::RosterEntry(I).bLockedAtStart); }
	F.SetLocked(Halcyon, true);
	F.EnterGlobe(false, 0.0, 0.0);
	F.EnterAircraft();
	GT_CHECK_EQ(F.RosterIndex, GTArcade::RosterDefaultIndex());
	GT_CHECK(F.ConfirmAircraft());                                          // PETREL flies
	GT_CHECK(F.AircraftInput(0, Halcyon));                                  // the cursor may rest on the locked tile (it shows the silhouette)
	GT_CHECK(F.Aircraft() == EGTAircraftId::Halcyon);
	GT_CHECK(!F.ConfirmAircraft());                                         // ... but confirm only shakes it
	GT_CHECK(F.ShakeAge >= 0.0);
	for (int I = 0; I < 40; ++I) { F.Advance(1.0 / 60.0); }
	GT_CHECK(F.ShakeAge < 0.0);                                             // for half a second
	F.ResetSession();                                                       // the next visitor: the first place, the default aircraft ...
	GT_CHECK(!F.IsActive());
	GT_CHECK_EQ(F.LocationIndex, 0);
	GT_CHECK_EQ(F.RosterIndex, GTArcade::RosterDefaultIndex());
	GT_CHECK(F.IsLocked(Halcyon));                                          // ... and the lock as the host left it (the host owns how long an unlock lasts)
	F.SetLocked(Halcyon, false);
	GT_CHECK(!F.IsLocked(Halcyon));
	F.SetLocked(Halcyon, true);
	F.ResetLocks();                                                         // the app starting: the table's own locks
	GT_CHECK(F.IsLocked(Halcyon) == GTArcade::RosterEntry(Halcyon).bLockedAtStart);
	GT_CHECK(!F.IsLocked(-1) && !F.IsLocked(GTArcade::kMaxRoster + 3));
	F.SetLocked(99, true);                                                  // out of range: ignored
	GT_CHECK(!F.IsLocked(99));
}

GT_TEST(arcade_freefly_aircraft_cursor_moves_wraps_and_eases_without_moving_the_layout)
{
	GTArcade::FFreeFlyStage F;
	F.EnterGlobe(false, 0.0, 0.0);
	F.EnterAircraft();
	const int N = GTArcade::RosterCount();
	const int Start = F.RosterIndex;
	GT_CHECK_NEAR(F.Focus[static_cast<size_t>(Start)], 1.0, 1.0e-9);        // the stage opens with the cursor already on its tile
	GT_CHECK(F.AircraftInput(1, -1));
	GT_CHECK_EQ(F.RosterIndex, (Start + 1) % N);
	F.Advance(1.0 / 60.0);
	GT_CHECK(F.Focus[static_cast<size_t>(F.RosterIndex)] > 0.0 && F.Focus[static_cast<size_t>(F.RosterIndex)] < 1.0);   // eased, not snapped
	for (int I = 0; I < 120; ++I) { F.Advance(1.0 / 60.0); }
	GT_CHECK(F.Focus[static_cast<size_t>(F.RosterIndex)] > 0.99 && F.Focus[static_cast<size_t>(Start)] < 0.01);
	for (int I = 0; I < N; ++I) { F.AircraftInput(1, -1); }
	GT_CHECK_EQ(F.RosterIndex, (Start + 1) % N);                            // a full turn of the row
	GT_CHECK(F.AircraftInput(-1, -1));
	GT_CHECK_EQ(F.RosterIndex, Start);
	GT_CHECK(!F.AircraftInput(0, 99));                                      // a tile that does not exist
	F.Leave();
	GT_CHECK(!F.AircraftInput(1, -1));                                      // no stage, no input
}

// ---- routing: Free Fly -------------------------------------------------------------------------------------------------------------------

GT_TEST(arcade_freefly_cards_then_globe_then_aircraft_select_then_the_flight_with_no_brief)
{
	FGTFlowController C = GTFFMake();
	GTFFToCards(C);
	const uint32_t Serial = C.GetSerial();
	GTFFTick(C, GTFFRight());
	GTFFTick(C, GTFFRight());
	GT_CHECK_EQ(C.GetModeIndex(), 2);
	GTFFTick(C, GTFFConfirm());                                             // FREE FLY
	GT_CHECK(C.GetState() == EGTFlowState::Choose && !C.IsModeStage());
	GT_CHECK(C.IsFreeFly() && C.IsFreeFlyGlobe() && !C.IsAircraftSelect());
	GT_CHECK(C.GetSerial() == Serial);                                      // a stage of Choose: scripts, the music and the idle return see one visit
	FGTFlowSnapshot S = GTFFSnap(C);
	GT_CHECK(S.FreeFly.bGlobeActive && !S.FreeFly.bAircraftActive && !S.Mode.bActive);
	GT_CHECK(S.Session.bFreeFly && !S.Session.bVersus && S.Session.NumPlayers == 1);
	GT_CHECK_EQ(S.FreeFly.LocationCount, GTArcade::kLocationCount);
	GT_CHECK_EQ(S.FreeFly.LocationIndex, 0);
	GT_CHECK(S.AutoPickSecondsRemaining < 0.0 && S.ChooseStartSecondsRemaining < 0.0);   // no countdown: the visitor decides
	GTFFTick(C, FGTFlowInput(), 0.5);
	GTFFTick(C, GTFFDown());                                                // the next place
	GTFFTick(C, GTFFDown());
	GTFFTick(C, GTFFUp());
	GT_CHECK_EQ(GTFFSnap(C).FreeFly.LocationIndex, 1);
	GTFFTick(C, GTFFConfirm());                                             // this place
	GT_CHECK(C.IsAircraftSelect() && !C.IsFreeFlyGlobe());
	GT_CHECK(C.GetSerial() == Serial);
	S = GTFFSnap(C);
	GT_CHECK(S.FreeFly.bAircraftActive && !S.FreeFly.bGlobeActive);
	GT_CHECK_EQ(S.FreeFly.RosterCount, GTArcade::RosterCount());
	GT_CHECK_EQ(S.FreeFly.RosterIndex, GTArcade::RosterDefaultIndex());
	GT_CHECK(S.FreeFly.RosterFocus[S.FreeFly.RosterIndex] > 0.99f);
	GTFFTick(C, FGTFlowInput(), 0.5);
	GTFFTick(C, GTFFRight());
	const EGTAircraftId Picked = GTArcade::RosterEntry(GTArcade::StepRoster(GTArcade::RosterDefaultIndex(), 1)).Id;
	GT_CHECK(C.GetSelectedAircraft() == Picked);
	const FGTFlowEvents Go = GTFFTick(C, GTFFConfirm());                    // this aircraft
	GT_CHECK(C.GetState() == EGTFlowState::Drop);
	GT_CHECK(Go.bLoadMission && Go.bStateChanged && Go.From == EGTFlowState::Choose && !Go.bEndSession);
	GT_CHECK(C.IsFreeFly());                                                // the flag reaches the load, and the run after it
	GT_CHECK(C.GetSelectedAircraft() == Picked);                            // the roster's aircraft, not the mission list's
	GT_CHECK_EQ(C.GetFreeFly().LocationIndex, 1);
	GT_CHECK(!C.IsFreeFlyGlobe() && !C.IsAircraftSelect());
	GT_CHECK(GTFFSnap(C).Session.Players[0].bActive && GTFFSnap(C).Session.Players[0].Aircraft == Picked && !GTFFSnap(C).Session.Players[1].bActive);
	FGTFlowHostStatus Ready;
	Ready.bMissionReady = true;
	GTFFTick(C, FGTFlowInput(), C.Config.DropSeconds + 0.1, Ready);
	GT_CHECK(C.GetState() == EGTFlowState::Launch);                         // no Brief: there is no mission to brief
	const FGTFlowEvents Start = GTFFTick(C, FGTFlowInput(), C.Config.LaunchPreflightSeconds + C.Config.LaunchCountSeconds + 0.1, Ready);
	GT_CHECK(C.GetState() == EGTFlowState::Fly && Start.bStartRun);
	GT_CHECK(C.IsFreeFly() && C.GetSelectedAircraft() == Picked);
}

GT_TEST(arcade_freefly_only_confirm_picks_the_place)
{
	FGTFlowController C = GTFFMake();
	GTFFToGlobe(C);
	FGTFlowInput Dir;
	Dir.bStartPress = true;
	Dir.MoveY = -1;
	GTFFTick(C, Dir);
	GT_CHECK(C.IsFreeFlyGlobe());
	GT_CHECK_EQ(C.GetFreeFly().LocationIndex, 1);
	Dir.MoveY = 0;
	Dir.MoveX = 1;                                                          // right is the next place too
	GTFFTick(C, Dir);
	GT_CHECK(C.IsFreeFlyGlobe());
	GT_CHECK_EQ(C.GetFreeFly().LocationIndex, 2);
	FGTFlowInput Leave;
	Leave.bStartPress = true;
	Leave.bBack = true;
	GTFFTick(C, Leave);
	GT_CHECK(C.IsModeStage() && !C.IsFreeFlyGlobe());
	GT_CHECK_EQ(C.GetModeIndex(), 2);                                       // the cards come back on FREE FLY
	GTFFTick(C, FGTFlowInput(), 0.5);
	GTFFTick(C, GTFFConfirm());
	GT_CHECK(C.IsFreeFlyGlobe());
	GT_CHECK_EQ(C.GetFreeFly().LocationIndex, 2);                           // and the globe on the place the visitor left it
	GTFFTick(C, FGTFlowInput(), 0.5);
	FGTFlowInput Any;
	Any.bStartPress = true;
	GTFFTick(C, Any);
	GT_CHECK(C.IsFreeFlyGlobe());
	GTFFTick(C, GTFFConfirm());
	GT_CHECK(C.IsAircraftSelect());
	GTFFTick(C, FGTFlowInput(), 0.5);
	GTFFTick(C, Any);                                                       // the aircraft select takes the confirm button only (X, Y and the triggers must not launch by accident)
	GT_CHECK(C.IsAircraftSelect());
}

GT_TEST(arcade_freefly_each_stage_has_a_guard_so_one_held_press_cannot_run_through_them)
{
	FGTFlowController C = GTFFMake();
	GTFFToCards(C);
	GTFFTick(C, GTFFRight());
	GTFFTick(C, GTFFRight());
	GTFFTick(C, GTFFConfirm());                                             // FREE FLY: the globe
	GTFFTick(C, GTFFConfirm(), 0.1);                                        // the same press, still down
	GT_CHECK(C.IsFreeFlyGlobe());
	GTFFTick(C, FGTFlowInput(), 0.3);
	GTFFTick(C, GTFFConfirm());                                             // the aircraft select
	GT_CHECK(C.IsAircraftSelect());
	GTFFTick(C, GTFFConfirm(), 0.1);
	GT_CHECK(C.IsAircraftSelect() && C.GetState() == EGTFlowState::Choose);
	GTFFTick(C, GTFFBack());                                                // back on the globe: guarded again
	GT_CHECK(C.IsFreeFlyGlobe());
	GTFFTick(C, GTFFConfirm(), 0.1);
	GT_CHECK(C.IsFreeFlyGlobe());
}

GT_TEST(arcade_freefly_back_steps_one_stage_at_a_time_all_the_way_to_the_wall)
{
	FGTFlowController C = GTFFMake();
	GTFFToAircraft(C);
	GTFFTick(C, GTFFRight());
	const int Tile = C.GetFreeFly().RosterIndex;
	GTFFTick(C, GTFFBack());                                                // aircraft select -> globe
	GT_CHECK(C.GetState() == EGTFlowState::Choose && C.IsFreeFlyGlobe());
	GT_CHECK(C.IsFreeFly());
	GTFFTick(C, FGTFlowInput(), 0.5);
	GTFFTick(C, GTFFConfirm());
	GT_CHECK(C.IsAircraftSelect());
	GT_CHECK_EQ(C.GetFreeFly().RosterIndex, Tile);                          // the cursor is where the visitor left it
	GTFFTick(C, GTFFBack());                                                // -> globe
	GTFFTick(C, GTFFBack());                                                // -> mode cards
	GT_CHECK(C.IsModeStage() && !C.IsFreeFly());
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	GT_CHECK(!GTFFSnap(C).FreeFly.bGlobeActive && GTFFSnap(C).Mode.bActive);
	const FGTFlowEvents Left = GTFFTick(C, GTFFBack());                     // -> Wall
	GT_CHECK(C.GetState() == EGTFlowState::Wall && Left.bEndSession);
	// The next visitor starts on the first place and the default aircraft.
	GTFFToAircraft(C);
	GT_CHECK_EQ(C.GetFreeFly().LocationIndex, 0);
	GT_CHECK_EQ(C.GetFreeFly().RosterIndex, GTArcade::RosterDefaultIndex());
}

GT_TEST(arcade_freefly_pointer_highlights_a_row_or_a_tile_on_hover_and_picks_it_on_click)
{
	FGTFlowController C = GTFFMake();
	GTFFToGlobe(C);
	const FGTUIActionResult HoverRow = GTUITargetToAction(GTUIMakeTarget(EGTUITargetKind::ChoosePin, 9), false);
	GT_CHECK(HoverRow.Input.ChoosePin == 9 && !HoverRow.Input.bConfirm);
	GTFFTick(C, HoverRow.Input);
	GT_CHECK(C.IsFreeFlyGlobe());
	GT_CHECK_EQ(C.GetFreeFly().LocationIndex, 9);
	const FGTUIActionResult ClickRow = GTUITargetToAction(GTUIMakeTarget(EGTUITargetKind::ChoosePin, 4), true);
	GT_CHECK(ClickRow.Input.ChoosePin == 4 && ClickRow.Input.bConfirm);
	GTFFTick(C, ClickRow.Input);
	GT_CHECK(C.IsAircraftSelect());
	GT_CHECK_EQ(C.GetFreeFly().LocationIndex, 4);                           // the row under the click, in one click
	GTFFTick(C, FGTFlowInput(), 0.5);
	const int Halcyon = GTArcade::RosterIndexOf(EGTAircraftId::Halcyon);
	const FGTUIActionResult HoverTile = GTUITargetToAction(GTUIMakeTarget(EGTUITargetKind::ChooseCard, Halcyon), false);
	GT_CHECK(HoverTile.Input.SelectIndex == Halcyon && !HoverTile.Input.bConfirm);
	GTFFTick(C, HoverTile.Input);
	GT_CHECK(C.IsAircraftSelect() && C.GetSelectedAircraft() == EGTAircraftId::Halcyon);
	const int Lantern = GTArcade::RosterIndexOf(EGTAircraftId::Lantern);
	const FGTUIActionResult ClickTile = GTUITargetToAction(GTUIMakeTarget(EGTUITargetKind::ChooseCard, Lantern), true);
	const FGTFlowEvents Go = GTFFTick(C, ClickTile.Input);
	GT_CHECK(C.GetState() == EGTFlowState::Drop && Go.bLoadMission);
	GT_CHECK(C.GetSelectedAircraft() == EGTAircraftId::Lantern);
}

GT_TEST(arcade_freefly_a_locked_tile_shakes_and_stays_until_the_host_unlocks_it)
{
	FGTFlowController C = GTFFMake();
	C.SetRosterLocked(EGTAircraftId::Halcyon, true);                        // the host's rule (the fast jet's session unlock uses the same call)
	GTFFToAircraft(C);
	const int Halcyon = GTArcade::RosterIndexOf(EGTAircraftId::Halcyon);
	FGTFlowInput Hover;
	Hover.SelectIndex = Halcyon;
	GTFFTick(C, Hover);
	FGTFlowSnapshot S = GTFFSnap(C);
	GT_CHECK(S.FreeFly.bRosterLocked[Halcyon] && S.FreeFly.RosterIndex == Halcyon);
	GT_CHECK(S.FreeFly.LockedShakeAgeSeconds < 0.0);
	const FGTFlowEvents No = GTFFTick(C, GTFFConfirm());
	GT_CHECK(C.IsAircraftSelect() && !No.bLoadMission);
	GT_CHECK(GTFFSnap(C).FreeFly.LockedShakeAgeSeconds >= 0.0);
	for (int I = 0; I < 40; ++I) { GTFFTick(C); }
	GT_CHECK(GTFFSnap(C).FreeFly.LockedShakeAgeSeconds < 0.0);
	// The lock outlives this visitor's session (back to the Wall) ...
	GTFFTick(C, GTFFBack());
	GTFFTick(C, GTFFBack());
	GTFFTick(C, GTFFBack());
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	GTFFToAircraft(C);
	GT_CHECK(GTFFSnap(C).FreeFly.bRosterLocked[Halcyon]);
	// ... until the host unlocks it: then it flies.
	C.SetRosterLocked(EGTAircraftId::Halcyon, false);
	GTFFTick(C, Hover);
	GT_CHECK(!GTFFSnap(C).FreeFly.bRosterLocked[Halcyon]);
	const FGTFlowEvents Yes = GTFFTick(C, GTFFConfirm());
	GT_CHECK(C.GetState() == EGTFlowState::Drop && Yes.bLoadMission);
	GT_CHECK(C.GetSelectedAircraft() == EGTAircraftId::Halcyon);
	// The app starting again (Reset) puts the table's locks back.
	C.SetRosterLocked(EGTAircraftId::Halcyon, true);
	C.Reset();
	GT_CHECK(C.GetFreeFly().IsLocked(Halcyon) == GTArcade::RosterEntry(Halcyon).bLockedAtStart);
}

GT_TEST(arcade_freefly_globe_starts_its_turn_from_where_the_hosts_globe_is)
{
	FGTFlowController C = GTFFMake();
	GTFFToCards(C);
	GTFFTick(C, GTFFRight());
	GTFFTick(C, GTFFRight());
	FGTFlowHostStatus Host;                                                 // the mode cards' globe was drifting over the Indian Ocean
	Host.bGlobeViewKnown = true;
	Host.GlobeViewLatDeg = -10.0;
	Host.GlobeViewLonDeg = 80.0;
	GTFFTick(C, GTFFConfirm(), 1.0 / 60.0, Host);
	GT_CHECK(C.IsFreeFlyGlobe());
	GT_CHECK_NEAR(C.GetFreeFly().ViewLatDeg(), -10.0, 1.0e-6);              // no jump: the turn to the highlighted place starts from there
	GT_CHECK_NEAR(C.GetFreeFly().ViewLonDeg(), 80.0, 1.0e-6);
	for (int I = 0; I < 1200; ++I) { GTFFTick(C, FGTFlowInput(), 1.0 / 60.0, Host); }
	GT_CHECK_NEAR(C.GetFreeFly().ViewLatDeg(), GTArcade::Location(0).LatDeg, 1.0e-3);
	GT_CHECK_NEAR(C.GetFreeFly().ViewLonDeg(), GTArcade::Location(0).LonDeg, 1.0e-3);
	// The ball reaches the stage through the flow input.
	const double Lon = C.GetFreeFly().ViewLonDeg();
	GTFFTick(C, GTFFBall(-30.0, 0.0), 1.0 / 60.0, Host);
	GT_CHECK(C.GetFreeFly().ViewLonDeg() > Lon);
	GT_CHECK(GTFFSnap(C).FreeFly.bBallSpinning);
}

GT_TEST(arcade_freefly_stages_left_alone_return_to_the_wall_after_five_minutes_and_the_ball_counts_as_a_touch)
{
	GT_CHECK_NEAR(GTArcade::kIdleReturnSeconds, 300.0, 1.0e-9);
	FGTFlowController C = GTFFMake();
	GTFFToGlobe(C);
	for (int I = 0; I < 290; ++I) { GTFFTick(C, FGTFlowInput(), 1.0); }
	GT_CHECK(C.IsFreeFlyGlobe());
	GTFFTick(C, GTFFBall(3.0, 0.0), 1.0);                                   // somebody turns the ball: the clock starts again
	for (int I = 0; I < 290; ++I) { GTFFTick(C, FGTFlowInput(), 1.0); }
	GT_CHECK(C.IsFreeFlyGlobe());
	FGTFlowEvents E;
	for (int I = 0; I < 15 && C.GetState() == EGTFlowState::Choose; ++I) { E = GTFFTick(C, FGTFlowInput(), 1.0); }
	GT_CHECK(C.GetState() == EGTFlowState::Wall && E.bEndSession);
	// The aircraft select the same; the pointer resting on a tile is a touch only while it moves there (the director sends it on hover).
	GTFFToAircraft(C);
	for (int I = 0; I < 299; ++I) { GTFFTick(C, FGTFlowInput(), 1.0); }
	GT_CHECK(C.IsAircraftSelect());
	for (int I = 0; I < 5 && C.GetState() == EGTFlowState::Choose; ++I) { E = GTFFTick(C, FGTFlowInput(), 1.0); }
	GT_CHECK(C.GetState() == EGTFlowState::Wall && E.bEndSession);
	GT_CHECK(!C.IsFreeFly());                                               // the Wall is nobody's session
}

// ---- routing: the free flight ------------------------------------------------------------------------------------------------------------

GT_TEST(arcade_freefly_back_ends_the_flight_and_returns_to_the_aircraft_select_with_nothing_recorded)
{
	FGTFlowController C = GTFFMake();
	GTFFToGlobe(C);
	GTFFTick(C, GTFFDown());
	GTFFTick(C, GTFFDown());
	GTFFTick(C, GTFFConfirm());
	GTFFTick(C, FGTFlowInput(), 0.5);
	GTFFTick(C, GTFFLeft());
	const int Tile = C.GetFreeFly().RosterIndex;
	GTFFTick(C, GTFFConfirm());
	FGTFlowHostStatus Ready;
	Ready.bMissionReady = true;
	Ready.bPilotActive = true;
	GTFFTick(C, FGTFlowInput(), C.Config.DropSeconds + 0.1, Ready);
	GTFFTick(C, FGTFlowInput(), C.Config.LaunchPreflightSeconds + C.Config.LaunchCountSeconds + 0.1, Ready);
	GT_CHECK(C.GetState() == EGTFlowState::Fly);
	for (int I = 0; I < 200; ++I) { GTFFTick(C, FGTFlowInput(), 1.0, Ready); }   // far past the mission flight's 160 s cap: a free flight has its own, longer limit
	GT_CHECK(C.GetState() == EGTFlowState::Fly);
	const FGTFlowEvents End = GTFFTick(C, GTFFBack(), 1.0 / 60.0, Ready);
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	GT_CHECK(End.bEndFreeFlight && !End.bEndSession && !End.bAbortRun && !End.bBeginScan && !End.bBeginAcquire);
	GT_CHECK(C.IsAircraftSelect() && C.IsFreeFly() && !C.IsModeStage());    // the aircraft select, not the mode cards
	GT_CHECK_EQ(C.GetFreeFly().LocationIndex, 2);                           // the same place ...
	GT_CHECK_EQ(C.GetFreeFly().RosterIndex, Tile);                          // ... and the same aircraft under the cursor
	GTFFTick(C, GTFFConfirm(), 0.1);                                        // the press that ended the flight cannot start the next
	GT_CHECK(C.IsAircraftSelect());
	GTFFTick(C, FGTFlowInput(), 0.3);
	const FGTFlowEvents Again = GTFFTick(C, GTFFConfirm());                 // fly again
	GT_CHECK(C.GetState() == EGTFlowState::Drop && Again.bLoadMission);
}

GT_TEST(arcade_freefly_a_flight_nobody_is_flying_returns_to_the_wall_after_five_minutes)
{
	FGTFlowController C = GTFFMake();
	GTFFToFlight(C);
	GT_CHECK(C.GetState() == EGTFlowState::Fly);
	FGTFlowHostStatus Flying;
	Flying.bMissionReady = true;
	Flying.bPilotActive = true;                                             // a stick held over: somebody is flying
	for (int I = 0; I < 400; ++I) { GTFFTick(C, FGTFlowInput(), 1.0, Flying); }
	GT_CHECK(C.GetState() == EGTFlowState::Fly);
	GT_CHECK(GTFFSnap(C).FreeFly.ReturnSecondsRemaining < 0.0);             // nothing on screen while they are
	FGTFlowHostStatus Empty;
	Empty.bMissionReady = true;
	for (int I = 0; I < 280; ++I) { GTFFTick(C, FGTFlowInput(), 1.0, Empty); }
	GT_CHECK(C.GetState() == EGTFlowState::Fly);
	GT_CHECK(GTFFSnap(C).FreeFly.ReturnSecondsRemaining < 0.0);             // 20 s to go: not yet
	for (int I = 0; I < 14; ++I) { GTFFTick(C, FGTFlowInput(), 1.0, Empty); }
	GT_CHECK_NEAR(GTFFSnap(C).FreeFly.ReturnSecondsRemaining, 6.0, 1.0e-6);  // the last ten seconds count down on screen
	FGTFlowInput Touch;                                                     // a button: the pilot is back
	Touch.bAnyButton = true;
	GTFFTick(C, Touch, 1.0, Empty);
	GT_CHECK(GTFFSnap(C).FreeFly.ReturnSecondsRemaining < 0.0);
	FGTFlowEvents E;
	for (int I = 0; I < 310 && C.GetState() == EGTFlowState::Fly; ++I) { E = GTFFTick(C, FGTFlowInput(), 1.0, Empty); }
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	GT_CHECK(E.bEndFreeFlight && E.bEndSession);
	GT_CHECK(!C.IsFreeFly());
}

GT_TEST(arcade_freefly_a_leaned_on_stick_cannot_keep_the_cabinet_for_ever)
{
	GT_CHECK(GTArcade::kFreeFlyMaxSeconds >= 2.0 * GTArcade::kIdleReturnSeconds);
	FGTFlowController C = GTFFMake();
	GT_CHECK_NEAR(C.Config.FreeFlySeconds, GTArcade::kFreeFlyMaxSeconds, 1.0e-9);
	GTFFToFlight(C);
	FGTFlowHostStatus Stuck;
	Stuck.bMissionReady = true;
	Stuck.bPilotActive = true;
	const int Cap = static_cast<int>(GTArcade::kFreeFlyMaxSeconds);
	for (int I = 0; I < Cap - 5; ++I) { GTFFTick(C, FGTFlowInput(), 1.0, Stuck); }
	GT_CHECK(C.GetState() == EGTFlowState::Fly);
	GT_CHECK_NEAR(GTFFSnap(C).FreeFly.ReturnSecondsRemaining, 5.0, 1.0e-6);
	GT_CHECK_NEAR(GTFFSnap(C).StateLimitSeconds, GTArcade::kFreeFlyMaxSeconds, 1.0e-9);
	FGTFlowEvents E;
	for (int I = 0; I < 10 && C.GetState() == EGTFlowState::Fly; ++I) { E = GTFFTick(C, FGTFlowInput(), 1.0, Stuck); }
	GT_CHECK(C.GetState() == EGTFlowState::Wall && E.bEndFreeFlight && E.bEndSession);
	// The limit is a setting: 0 turns it off (the idle rule alone remains).
	FGTFlowController D = GTFFMake();
	D.Config.FreeFlySeconds = 0.0;
	GTFFToFlight(D);
	for (int I = 0; I < 3000; ++I) { GTFFTick(D, FGTFlowInput(), 1.0, Stuck); }
	GT_CHECK(D.GetState() == EGTFlowState::Fly);
}

GT_TEST(arcade_freefly_a_run_that_stops_by_itself_goes_back_to_the_aircraft_select_never_to_a_debrief)
{
	FGTFlowController C = GTFFMake();
	GTFFToFlight(C);
	FGTFlowHostStatus Ended;                                                // not expected (a free flight has no goal, no clock and no crash), but nothing may strand the cabinet
	Ended.bMissionReady = true;
	Ended.bRunFinished = true;
	Ended.Outcome = EGTRunOutcome::Faulted;
	GTFFTick(C, FGTFlowInput(), 0.5, Ended);
	GT_CHECK(C.GetState() == EGTFlowState::Fly);                            // a beat, as a crash has
	const FGTFlowEvents E = GTFFTick(C, FGTFlowInput(), C.Config.CrashBeatSeconds, Ended);
	GT_CHECK(C.GetState() == EGTFlowState::Choose && C.IsAircraftSelect());
	GT_CHECK(E.bEndFreeFlight && !E.bEndSession);
	Ended.Outcome = EGTRunOutcome::Complete;                                // even "complete" starts no target scan and no result screen
	FGTFlowController D = GTFFMake();
	GTFFToFlight(D);
	for (int I = 0; I < 10; ++I)
	{
		const FGTFlowEvents Ev = GTFFTick(D, FGTFlowInput(), 0.5, Ended);
		GT_CHECK(!Ev.bBeginAcquire && !Ev.bBeginScan);
		GT_CHECK(D.GetState() != EGTFlowState::Acquire && D.GetState() != EGTFlowState::Scan && D.GetState() != EGTFlowState::Debrief);
	}
	GT_CHECK(D.IsAircraftSelect());
}

// ---- routing: Single Player and Versus Battle --------------------------------------------------------------------------------------------

GT_TEST(arcade_single_player_is_the_mission_list_as_before_with_one_pilot)
{
	FGTFlowController C = GTFFMake();
	GTFFToCards(C);
	GTFFTick(C, GTFFConfirm());                                             // SINGLE PLAYER
	GT_CHECK(C.GetState() == EGTFlowState::Choose && !C.IsModeStage());
	GT_CHECK(!C.IsFreeFly() && !C.IsFreeFlyGlobe() && !C.IsAircraftSelect());
	FGTFlowSnapshot S = GTFFSnap(C);
	GT_CHECK(S.Session.PlayMode == EGTPlayMode::SinglePlayer && S.Session.NumPlayers == 1 && !S.Session.bVersus && !S.Session.bFreeFly);
	GT_CHECK(S.Session.Players[0].bActive && !S.Session.Players[1].bActive);
	GT_CHECK(!S.FreeFly.bGlobeActive && !S.FreeFly.bAircraftActive);
	GTFFTick(C, FGTFlowInput(), 0.5);
	GTFFTick(C, GTFFRight());                                               // the list moves as the booth's does
	GT_CHECK(C.GetSelectedAircraft() == C.GetFinished()[static_cast<size_t>(C.GetSelectedIndex())]);
	GT_CHECK(GTFFSnap(C).Session.Players[0].Aircraft == C.GetSelectedAircraft());
	GTFFTick(C, GTFFConfirm());
	GT_CHECK(C.GetState() == EGTFlowState::Brief);
	GTFFTick(C, FGTFlowInput(), 1.0);
	const FGTFlowEvents Load = GTFFTick(C, GTFFConfirm());
	GT_CHECK(C.GetState() == EGTFlowState::Drop && Load.bLoadMission);
	GT_CHECK(C.GetNumPlayers() == 1);
}

GT_TEST(arcade_versus_battle_is_open_with_or_without_the_preview_flag)
{
	for (int Preview = 0; Preview < 2; ++Preview)
	{
		FGTFlowController C = GTFFMake(true, Preview == 1);
		GT_CHECK(C.IsModeAvailable(0) && C.IsModeAvailable(1) && C.IsModeAvailable(2));
		GT_CHECK(!C.IsModeAvailable(-1) && !C.IsModeAvailable(3));
		GTFFToCards(C);
		GT_CHECK(GTFFSnap(C).Mode.bAvailable[0] && GTFFSnap(C).Mode.bAvailable[1] && GTFFSnap(C).Mode.bAvailable[2]);
	}
}

GT_TEST(arcade_versus_preview_is_mission_list_then_brief_then_flight_with_two_players_on_one_aircraft)
{
	FGTFlowController C = GTFFMake(true, true);
	C.Config.bSkipRecap = true;
	GTFFToCards(C);
	GT_CHECK(C.GetNumPlayers() == 1);                                       // nothing is chosen while the cards are up
	GTFFTick(C, GTFFRight());
	GTFFTick(C, GTFFConfirm());                                             // VERSUS BATTLE
	GT_CHECK(C.GetState() == EGTFlowState::Choose && !C.IsModeStage());     // the mission list, as Single Player
	GT_CHECK(C.GetPlayMode() == EGTPlayMode::VersusBattle && C.GetNumPlayers() == 2);
	GT_CHECK(!C.IsFreeFly() && !C.IsFreeFlyGlobe());
	FGTFlowSnapshot S = GTFFSnap(C);
	GT_CHECK(S.Session.bVersus && S.Session.NumPlayers == 2 && !S.Session.bFreeFly);
	GT_CHECK(S.Session.Players[0].bActive && S.Session.Players[1].bActive);
	GTFFTick(C, FGTFlowInput(), 0.5);
	GTFFTick(C, GTFFRight());                                               // choose the mission: both players get its aircraft
	S = GTFFSnap(C);
	GT_CHECK(S.Session.Players[0].Aircraft == C.GetSelectedAircraft());
	GT_CHECK(S.Session.Players[1].Aircraft == C.GetSelectedAircraft());
	GTFFTick(C, GTFFConfirm());
	GT_CHECK(C.GetState() == EGTFlowState::Brief && C.GetNumPlayers() == 2);
	GTFFTick(C, GTFFBack());                                                // Brief -> list, still a Versus session
	GT_CHECK(C.GetState() == EGTFlowState::Choose && !C.IsModeStage() && C.GetNumPlayers() == 2);
	GTFFTick(C, FGTFlowInput(), 0.5);
	GTFFTick(C, GTFFConfirm());
	GTFFTick(C, FGTFlowInput(), 1.0);
	const FGTFlowEvents Load = GTFFTick(C, GTFFConfirm());
	GT_CHECK(C.GetState() == EGTFlowState::Drop && Load.bLoadMission);
	FGTFlowHostStatus Ready;
	Ready.bMissionReady = true;
	GTFFTick(C, FGTFlowInput(), C.Config.DropSeconds + 0.1, Ready);
	const FGTFlowEvents Start = GTFFTick(C, FGTFlowInput(), C.Config.LaunchPreflightSeconds + C.Config.LaunchCountSeconds + 0.1, Ready);
	GT_CHECK(C.GetState() == EGTFlowState::Fly && Start.bStartRun);
	S = GTFFSnap(C);
	GT_CHECK(S.Session.bVersus && S.Session.NumPlayers == 2);               // the 2-player flight reads its players from here
	GT_CHECK(S.Session.Players[0].Aircraft == S.Session.Players[1].Aircraft);
	// A mission flight, not a free flight: it ends in the Debrief as Single Player's does.
	Ready.bRunFinished = true;
	Ready.Outcome = EGTRunOutcome::TimedOut;
	GTFFTick(C, FGTFlowInput(), 1.0 / 60.0, Ready);
	GT_CHECK(C.GetState() == EGTFlowState::Debrief && C.GetNumPlayers() == 2);
	GTFFTick(C, {}, C.Config.DebriefGuardSeconds + 0.1, Ready);
	FGTFlowController Exit = C;
	const EGTAircraftId Aircraft = C.GetSelectedAircraft();
	const FGTFlowEvents Rematch = GTFFTick(C, GTFFConfirm(), 0.01, Ready);
	GT_CHECK(Rematch.bFlyAgain && !Rematch.bLoadMission && !Rematch.bEndSession);
	GT_CHECK(C.GetState() == EGTFlowState::Launch && C.GetNumPlayers() == 2 && C.GetSelectedAircraft() == Aircraft);
	const FGTFlowEvents Left = GTFFTick(Exit, GTFFBack(), 0.01, Ready);
	GT_CHECK(Left.bEndSession && !Left.bFlyAgain && Exit.GetState() == EGTFlowState::Wall);
}

GT_TEST(arcade_versus_preview_back_steps_to_the_cards_and_the_wall_and_the_next_visitor_is_one_pilot)
{
	FGTFlowController C = GTFFMake(true, true);
	GTFFToCards(C);
	GTFFTick(C, GTFFRight());
	GTFFTick(C, GTFFConfirm());
	GT_CHECK(C.GetNumPlayers() == 2);
	GTFFTick(C, GTFFBack());                                                // list -> cards
	GT_CHECK(C.IsModeStage() && C.GetNumPlayers() == 1);
	GT_CHECK_EQ(C.GetModeIndex(), 1);                                       // on the card the visitor came back from
	const FGTFlowEvents Left = GTFFTick(C, GTFFBack());
	GT_CHECK(C.GetState() == EGTFlowState::Wall && Left.bEndSession);
	GTFFToCards(C);
	GT_CHECK_EQ(C.GetModeIndex(), 0);
	GT_CHECK(GTFFSnap(C).Session.NumPlayers == 1 && !GTFFSnap(C).Session.bVersus);
}

GT_TEST(booth_loop_has_no_free_fly_and_one_pilot_when_the_mode_screen_is_off)
{
	FGTFlowController C = GTFFMake(false, false);
	GTFFToCards(C);
	GT_CHECK(C.GetState() == EGTFlowState::Choose && !C.IsModeStage());
	GT_CHECK(!C.IsFreeFly() && !C.IsFreeFlyGlobe() && !C.IsAircraftSelect() && C.GetNumPlayers() == 1);
	FGTFlowSnapshot S = GTFFSnap(C);
	GT_CHECK(!S.FreeFly.bGlobeActive && !S.FreeFly.bAircraftActive && S.FreeFly.ReturnSecondsRemaining < 0.0);
	GT_CHECK(S.Session.NumPlayers == 1 && !S.Session.bVersus && !S.Session.bFreeFly);
	GTFFTick(C, GTFFBall(40.0, 40.0));                                      // a mouse moving means nothing to the booth's list
	GT_CHECK(C.GetState() == EGTFlowState::Choose && !C.IsFreeFlyGlobe());
	GTFFTick(C, GTFFConfirm());
	GT_CHECK(C.GetState() == EGTFlowState::Brief);
	// The booth's flight still ends at its own hard cap (the free flight's longer limit is Free Fly's only).
	GTFFTick(C, FGTFlowInput(), 1.0);
	GTFFTick(C, GTFFConfirm());
	FGTFlowHostStatus Ready;
	Ready.bMissionReady = true;
	GTFFTick(C, FGTFlowInput(), C.Config.DropSeconds + 0.1, Ready);
	GTFFTick(C, FGTFlowInput(), C.Config.LaunchPreflightSeconds + C.Config.LaunchCountSeconds + 0.1, Ready);
	GT_CHECK(C.GetState() == EGTFlowState::Fly);
	GT_CHECK_NEAR(GTFFSnap(C).StateLimitSeconds, C.Config.FlyHardCapSeconds, 1.0e-9);
	const FGTFlowEvents Cap = GTFFTick(C, FGTFlowInput(), C.Config.FlyHardCapSeconds + 1.0, Ready);
	GT_CHECK(C.GetState() == EGTFlowState::Debrief && Cap.bAbortRun && !Cap.bEndFreeFlight);
}

// ---- the mission a free flight flies -----------------------------------------------------------------------------------------------------

GT_TEST(arcade_freefly_mission_is_built_for_every_place_and_every_roster_aircraft)
{
	for (int P = 0; P < GTArcade::kLocationCount; ++P)
	{
		const GTArcade::FLocation& L = GTArcade::Location(P);
		for (int R = 0; R < GTArcade::RosterCount(); ++R)
		{
			const EGTAircraftId Id = GTArcade::RosterEntry(R).Id;
			const FGTAircraftSpec& Plane = GTGetAircraftSpec(Id);
			FGTGreyboxMission M;
			M.Spec.Gates.resize(3);                                         // whatever was there before is replaced
			GTArcade::BuildFreeFlyMission(L, Id, M);
			GT_CHECK(M.MissionId == std::string("freefly_") + L.Id && M.Spec.MissionId == M.MissionId);
			GT_CHECK(GTArcade::IsFreeFlyMissionId(M.MissionId));
			GT_CHECK(M.DisplayName == L.Name && !M.bSynthetic && M.LeaderboardId.empty());
			GT_CHECK(M.Spec.bFreeFly && M.Spec.Aircraft == Id);
			GT_CHECK(M.Spec.GoalRadiusM <= 0.0 && M.Spec.RunLimitSeconds <= 0.0 && M.Spec.ParSeconds <= 0.0);   // no goal, no clock, no par
			GT_CHECK(M.Spec.Gates.empty() && !M.Spec.bCrashOnImpact && !M.bHasRadar && !M.bHasRelay && !M.bHasCorridor);
			GT_CHECK(M.Ground.IsValid() && !M.Floor.IsValid());             // a ground to bounce on, and no radar floor at all
			const GTArcade::FLocation S = GTArcade::PlaceFor(L, GTArcade::StartClassOf(Plane.IsFixedWing(), Plane.CruiseSpeedMps));
			double G = 0.0;
			GT_CHECK(M.Ground.Sample(0.0, 0.0, G));
			GT_CHECK_NEAR(G, S.FloorM, 0.01);
			GT_CHECK(M.Ground.Sample(250000.0, -250000.0, G));              // a jet's quarter of an hour away: still the floor
			GT_CHECK_NEAR(G, S.FloorM, 0.01);
			GT_CHECK_NEAR(G + M.Spec.StartAglM, GTArcade::StartHeightM(S, Plane.IsFixedWing(), Plane.CruiseSpeedMps), 1.0e-6);
			GT_CHECK_NEAR(M.Spec.StartSpeedMps, Plane.IsFixedWing() ? Plane.CruiseSpeedMps : 0.0, 1.0e-9);   // a wing starts at cruise   // the absolute start height is the table's
			GT_CHECK_NEAR(M.Spec.StartHeadingRadians, S.HeadingDeg * 3.14159265358979323846 / 180.0, 1.0e-9);
			GT_CHECK_NEAR(M.WorldFrame.GetLatDeg(), S.LatDeg, 1.0e-12);
			GT_CHECK_NEAR(M.WorldFrame.GetLonDeg(), S.LonDeg, 1.0e-12);
			GT_CHECK_NEAR(M.WorldFrame.GetHeightM(), S.FloorM, 1.0e-9);
			GT_CHECK_NEAR(M.DataFrame.GetLatDeg(), S.LatDeg, 1.0e-12);
			GT_CHECK(M.bHasMapOrigin && M.MapOriginLatDeg == S.LatDeg && M.MapOriginLonDeg == S.LonDeg);
			GT_CHECK(M.Spec.Route.size() == 2);
			GT_CHECK(M.Lighting.bPresent && M.Lighting.SolarTime >= 8.0 && M.Lighting.SolarTime <= 17.0);
			GT_CHECK_RANGE(M.Lighting.TimeZone, -12.0, 14.0);
			GT_CHECK(M.Lighting.Month == (L.LatDeg >= 0.0 ? 7 : 1));        // high summer on its own side of the equator: the sun is up in Iceland and the fjords
			GT_CHECK(M.Attribution.find("Google") != std::string::npos);   // Free Fly shows Google Photorealistic 3D Tiles everywhere: the data credit
			GT_CHECK(M.Attribution.find("Cesium World Terrain") != std::string::npos);
		}
	}
	GT_CHECK(!GTArcade::IsFreeFlyMissionId("real_petrel_waimea") && !GTArcade::IsFreeFlyMissionId(""));
	GT_CHECK(!FGTMissionSpec().bFreeFly);                                   // every other mission stays a mission
}

GT_TEST(arcade_freefly_flight_core_flies_the_built_mission_without_a_goal_a_clock_a_lock_or_a_crash)
{
	// A multirotor pushed down for a minute at the lowest start in the table reaches the flat safety floor, rests on it and is still flying.
	{
		const GTArcade::FLocation L = GTArcade::PlaceFor(GTArcade::Location(GTFFPlace("dubai")), GTArcade::EStartClass::Multirotor);
		FGTGreyboxMission M;
		GTArcade::BuildFreeFlyMission(L, EGTAircraftId::Lantern, M);
		const FGTGridGroundQuery Ground(&M.Ground);
		const FGTGridFloorQuery Floor(&M.Floor);
		FGTFlightRun Run;
		Run.Start(M.Spec, &Ground, &Floor, 1);
		GT_CHECK(Run.IsRunning());
		GT_CHECK_NEAR(Run.GetAltitudeM(), GTArcade::StartHeightM(L, GTArcade::EStartClass::Multirotor), 0.01);
		GT_CHECK(Run.GetMission().bFreeFly);                                // the flag reached the run
		FGTPilotInput Down;
		Down.Climb = -1.0;
		const int Ticks = static_cast<int>(60.0 / FGTFlightRun::StepSeconds);
		double Lowest = Run.GetAltitudeM();
		for (int I = 0; I < Ticks; ++I) { Run.StepTick(Down); Lowest = std::min(Lowest, Run.GetAltitudeM()); }
		GT_INFO("LANTERN at Dubai: started at %.0f m, floor %.0f m, lowest %.1f m, after 60 s at %.1f m, outcome %d", GTArcade::StartHeightM(L, GTArcade::EStartClass::Multirotor), L.FloorM, Lowest, Run.GetAltitudeM(), static_cast<int>(Run.GetOutcome()));
		GT_CHECK(Run.IsRunning() && Run.GetOutcome() == EGTRunOutcome::None);
		GT_CHECK(Lowest >= L.FloorM - 0.5);                                 // never through the floor
		GT_CHECK(Run.GetAltitudeM() <= L.FloorM + 15.0);                    // and it did get down to it
		GT_CHECK(!Run.GetRadar().bSeen && !Run.GetRadar().bFloorKnown);     // no radar floor: never seen, never locked
	}
	// A jet flown straight and level for ten minutes (far past any mission's 150 s clock and 60 km beyond the map box) is still flying at its start height.
	{
		const GTArcade::FLocation& L = GTArcade::Location(GTFFPlace("matterhorn"));
		FGTGreyboxMission M;
		GTArcade::BuildFreeFlyMission(L, EGTAircraftId::Halcyon, M);
		const FGTGridGroundQuery Ground(&M.Ground);
		const FGTGridFloorQuery Floor(&M.Floor);
		FGTFlightRun Run;
		Run.Start(M.Spec, &Ground, &Floor, 2);
		const double JetStart = GTArcade::StartHeightM(L, GTArcade::EStartClass::Jet);
		GT_CHECK_NEAR(Run.GetAltitudeM(), JetStart, 0.01);
		const int Ticks = static_cast<int>(600.0 / FGTFlightRun::StepSeconds);
		const FGTPilotInput Level;
		for (int I = 0; I < Ticks && Run.IsRunning(); ++I) { Run.StepTick(Level); }
		const FGTVec3 P = Run.GetPositionM();
		const double Out = std::sqrt(P.X * P.X + P.Y * P.Y);
		GT_INFO("HALCYON at the Matterhorn: 600 s level, %.0f km out, height %.0f m (started %.0f), outcome %d", Out / 1000.0, P.Z, JetStart, static_cast<int>(Run.GetOutcome()));
		GT_CHECK(Run.IsRunning() && Run.GetOutcome() == EGTRunOutcome::None);
		GT_CHECK(Out > 60000.0);
		GT_CHECK_NEAR(P.Z, JetStart, 150.0);
		double G = 0.0;
		GT_CHECK(Ground.GetGroundHeightM(P.X, P.Y, G));                     // the safety floor is still under it
		GT_CHECK_NEAR(G, L.FloorM, 0.01);
	}
	// The same jet dived into the floor bounces and flies on: nothing ends a free flight.
	{
		const GTArcade::FLocation& L = GTArcade::Location(GTFFPlace("dubai"));
		FGTGreyboxMission M;
		GTArcade::BuildFreeFlyMission(L, EGTAircraftId::Halcyon, M);
		const FGTGridGroundQuery Ground(&M.Ground);
		const FGTGridFloorQuery Floor(&M.Floor);
		FGTFlightRun Run;
		Run.Start(M.Spec, &Ground, &Floor, 3);
		FGTPilotInput Dive;
		Dive.Climb = -1.0;
		const int Ticks = static_cast<int>(40.0 / FGTFlightRun::StepSeconds);
		double Lowest = Run.GetAltitudeM();
		for (int I = 0; I < Ticks && Run.IsRunning(); ++I) { Run.StepTick(Dive); Lowest = std::min(Lowest, Run.GetAltitudeM()); }
		GT_INFO("HALCYON dived at Dubai: floor %.0f m, lowest %.1f m, contacts %d, outcome %d", L.FloorM, Lowest, Run.GetContacts(), static_cast<int>(Run.GetOutcome()));
		GT_CHECK(Run.IsRunning() && Run.GetOutcome() == EGTRunOutcome::None);
		GT_CHECK(Run.GetContacts() >= 1);
		GT_CHECK(Lowest >= L.FloorM - 25.0);                                // one tick of a 250 m/s dive is 2 m; the bounce catches it at the floor
	}
}

// The loading screen of a Free Fly place shows UI/Loading/<place id>.jpg (UI/GTUIScreensLoading.cpp strips "freefly_" from the mission id): every preset needs its picture.
GT_TEST(arcade_freefly_every_place_has_a_loading_background_picture)
{
	std::string Root = __FILE__;
	const size_t Slash = Root.find_last_of("/\\");
	Root = (Slash == std::string::npos ? std::string(".") : Root.substr(0, Slash)) + "/../../Content/GroundTruthData/UI/Loading/";
	const std::string LfsHead = "version https://git-lfs";
	for (int I = 0; I < GTArcade::kLocationCount; ++I)
	{
		const std::string Name = std::string(GTArcade::Location(I).Id) + ".jpg";
		std::ifstream In(Root + Name, std::ios::binary);
		GT_CHECK_MSG(static_cast<bool>(In), "no loading picture Content/GroundTruthData/UI/Loading/%s", Name.c_str());
		if (!In) { continue; }
		const std::vector<char> Bytes((std::istreambuf_iterator<char>(In)), std::istreambuf_iterator<char>());
		const bool bPointer = Bytes.size() >= LfsHead.size() && std::string(Bytes.begin(), Bytes.begin() + static_cast<std::ptrdiff_t>(LfsHead.size())) == LfsHead;
		const bool bJpeg = Bytes.size() > 40000 && static_cast<unsigned char>(Bytes[0]) == 0xFF && static_cast<unsigned char>(Bytes[1]) == 0xD8;
		GT_CHECK_MSG(bPointer || bJpeg, "%s is not a JPEG picture (%d bytes)", Name.c_str(), static_cast<int>(Bytes.size()));
	}
}

// The aircraft select shows a hangar picture for every roster row and a second one, the black shape, for a locked row (UI/GTUIScreensArcade.cpp; Tools/hangar_art renders them).
// A row added without its two pictures would show the line icon on a flat backdrop, so the pictures are checked here with the table.
GT_TEST(arcade_freefly_every_roster_row_has_its_hangar_picture_and_its_locked_picture)
{
	std::string Root = __FILE__;
	const size_t Slash = Root.find_last_of("/\\");
	Root = (Slash == std::string::npos ? std::string(".") : Root.substr(0, Slash)) + "/../../Content/GroundTruthData/UI/Hangar/";
	const std::string LfsHead = "version https://git-lfs";   // a checkout without the LFS files has a small text pointer in place of each picture
	for (int I = 0; I < GTArcade::RosterCount(); ++I)
	{
		for (const char* Suffix : {".jpg", "_locked.jpg"})
		{
			const std::string Name = std::string(GTArcade::RosterEntry(I).ArtKey) + Suffix;
			std::ifstream In(Root + Name, std::ios::binary);
			GT_CHECK_MSG(static_cast<bool>(In), "no hangar picture Content/GroundTruthData/UI/Hangar/%s", Name.c_str());
			if (!In) { continue; }
			const std::vector<char> Bytes((std::istreambuf_iterator<char>(In)), std::istreambuf_iterator<char>());
			const bool bPointer = Bytes.size() >= LfsHead.size() && std::string(Bytes.begin(), Bytes.begin() + static_cast<std::ptrdiff_t>(LfsHead.size())) == LfsHead;
			const bool bJpeg = Bytes.size() > 20000 && static_cast<unsigned char>(Bytes[0]) == 0xFF && static_cast<unsigned char>(Bytes[1]) == 0xD8;
			GT_CHECK_MSG(bPointer || bJpeg, "%s is not a JPEG picture (%d bytes)", Name.c_str(), static_cast<int>(Bytes.size()));
		}
	}
}
