// TERRAIN RUN ARCADE ghost racing (ARCADE.md feature 9): the slot key and its file, the own best of a sitting and the cabinet's all-time best, which ghost
// is raced, and the playback of a recorded track as a pose and a split (Scoring/GTGhost.h, Arcade/GTArcadeGhost.h). Synthetic and illustrative.
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Arcade/GTArcadeGhost.h"
#include "GTTestHarness.h"
#include "GTTestSupport.h"
#include "Scoring/GTGhost.h"

using namespace GTTest;

namespace
{
	/** A pretend disk: file name -> bytes. */
	struct FGTAGDisk
	{
		std::map<std::string, std::vector<uint8_t>> Files;
		int Reads = 0;
		int Writes = 0;
		bool bFailWrites = false;

		FGTGhostIO IO()
		{
			FGTGhostIO X;
			X.Read = [this](const std::string& Name, std::vector<uint8_t>& Out)
			{
				++Reads;
				const auto It = Files.find(Name);
				if (It == Files.end()) { return false; }
				Out = It->second;
				return true;
			};
			X.Write = [this](const std::string& Name, const std::vector<uint8_t>& Bytes)
			{
				++Writes;
				if (bFailWrites) { return false; }
				Files[Name] = Bytes;
				return true;
			};
			return X;
		}
	};

	FGTGhostKey GTAGKey(const std::string& Mission = "vr_petrel_kauai_waimea", const std::string& Aircraft = "PETREL")
	{
		FGTGhostKey K;
		K.MissionId = Mission;
		K.AircraftId = Aircraft;
		return K;
	}

	/** A completed run by a person: due east at SpeedMps from (0, 0), 100 m up, sampled at 10 Hz for Seconds. */
	FGTTrack GTAGStraight(double Seconds, double SpeedMps = 25.0, const std::string& Mission = "vr_petrel_kauai_waimea", const std::string& Aircraft = "PETREL")
	{
		FGTTrack T;
		T.MissionId = Mission;
		T.AircraftId = Aircraft;
		T.Summary.MissionId = Mission;
		T.Summary.AircraftId = Aircraft;
		T.Summary.Outcome = EGTRunOutcome::Complete;
		T.Summary.FlightSeconds = Seconds;
		const int Count = static_cast<int>(std::lround(Seconds * 10.0));
		for (int I = 0; I <= Count; ++I)
		{
			FGTTrackSample S;
			S.TimeSeconds = I * 0.1;
			S.EastM = SpeedMps * S.TimeSeconds;
			S.AltitudeM = 100.0;
			T.Samples.push_back(S);
		}
		return T;
	}

	/** A circle of RadiusM about the origin at SpeedMps, starting due north of the centre: clockwise (a right-hand turn, heading east at first) or the mirror image. */
	FGTTrack GTAGCircle(double RadiusM, double SpeedMps, double Seconds, bool bClockwise = true)
	{
		FGTTrack T = GTAGStraight(Seconds, SpeedMps);
		for (FGTTrackSample& S : T.Samples)
		{
			const double Theta = SpeedMps * S.TimeSeconds / RadiusM * (bClockwise ? 1.0 : -1.0);
			S.EastM = RadiusM * std::sin(Theta);
			S.NorthM = RadiusM * std::cos(Theta);
		}
		return T;
	}

	std::shared_ptr<const FGTTrack> GTAGShare(const FGTTrack& T) { return std::make_shared<const FGTTrack>(T); }
}

GT_TEST(arcade_ghost_is_on_in_single_player_and_off_in_versus_and_free_fly)
{
	GT_CHECK(GTArcade::kGhostRacing);
	GT_CHECK(GTArcade::GhostAllowed(EGTPlayMode::SinglePlayer));
	GT_CHECK(!GTArcade::GhostAllowed(EGTPlayMode::VersusBattle));     // the other player is the opponent
	GT_CHECK(!GTArcade::GhostAllowed(EGTPlayMode::FreeFly));          // no run to race
	GT_CHECK(std::string(GTArcade::kGhostDefaultDifficulty) == "normal");
	GT_CHECK(FGTGhostKey().Difficulty == GTArcade::kGhostDefaultDifficulty);
	GT_CHECK(GTArcade::kGhostOpacity > 0.05f && GTArcade::kGhostOpacity < 0.6f);   // translucent, and still there
	// The status a screen reads starts empty.
	const FGTGhostRaceStatus Fresh;
	GT_CHECK(Fresh.Kind == EGTGhostKind::None && !Fresh.bVisible && !Fresh.bDeltaValid && !Fresh.bNewOwnBest && !Fresh.bNewCabinetBest);
}

GT_TEST(arcade_ghost_options_default_to_auto_and_key_the_slot_with_the_difficulty)
{
	GTArcade::FGhostOptions& Options = GTArcade::GhostOptions();
	const GTArcade::FGhostOptions Before = Options;
	Options = GTArcade::FGhostOptions();
	GT_CHECK(Options.Choice == EGTGhostChoice::Auto);
	GT_CHECK(Options.Difficulty.empty());
	const FGTGhostKey Normal = GTArcade::GhostKey("vr_petrel_kauai_waimea", "PETREL");
	GT_CHECK(Normal.IsValid());
	GT_CHECK(Normal.Difficulty == GTArcade::kGhostDefaultDifficulty);
	GT_CHECK(Normal.FileName() == "vr_petrel_kauai_waimea.PETREL.normal.gtghost");
	Options.Difficulty = "hard";
	const FGTGhostKey Hard = GTArcade::GhostKey("vr_petrel_kauai_waimea", "PETREL");
	GT_CHECK(Hard.Difficulty == "hard");
	GT_CHECK(!(Hard == Normal) && Hard.FileName() != Normal.FileName());
	Options = Before;
}

GT_TEST(arcade_ghost_slot_file_names_are_safe_and_one_per_mission_aircraft_difficulty)
{
	const FGTGhostKey K = GTAGKey();
	GT_CHECK(K.IsValid());
	GT_CHECK(K.FileName() == "vr_petrel_kauai_waimea.PETREL.normal.gtghost");
	FGTGhostKey Hard = K;
	Hard.Difficulty = "hard";
	FGTGhostKey Lantern = K;
	Lantern.AircraftId = "LANTERN";
	FGTGhostKey Zion = K;
	Zion.MissionId = "real_lantern_zion";
	GT_CHECK(Hard.FileName() != K.FileName() && Lantern.FileName() != K.FileName() && Zion.FileName() != K.FileName());
	GT_CHECK(!(Hard == K) && (Hard < K || K < Hard));
	// Nothing that could leave the folder or upset a file system gets through; the three fields stay three.
	FGTGhostKey Nasty;
	Nasty.MissionId = "../..\\evil:mission?*";
	Nasty.AircraftId = "PET REL";
	Nasty.Difficulty = "nor.mal";
	const std::string Name = Nasty.FileName();
	GT_INFO("nasty key -> %s", Name.c_str());
	int Dots = 0;
	for (const char C : Name)
	{
		const bool bSafe = (C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || (C >= '0' && C <= '9') || C == '_' || C == '-' || C == '.';
		GT_CHECK(bSafe);
		if (C == '.') { ++Dots; }
	}
	GT_CHECK_EQ(Dots, 3);
	GT_CHECK(Name.find("..") == std::string::npos);
	GT_CHECK(!FGTGhostKey().IsValid());
	FGTGhostKey Empty;
	GT_CHECK(Empty.FileName() == "_._.normal.gtghost");
}

GT_TEST(arcade_ghost_course_fingerprint_follows_the_geometry_not_the_tuning)
{
	FGTMissionSpec M;
	M.MissionId = "vr_petrel_kauai_waimea";
	M.Aircraft = EGTAircraftId::Petrel;
	M.StartEastM = 687.5;
	M.StartNorthM = -23.0;
	M.GoalEastM = -127.9;
	M.GoalNorthM = -386.9;
	M.Route = {{687.5, -23.0}, {300.0, -200.0}, {-127.9, -386.9}};
	FGTGate G;
	G.CentreM = FGTVec3(300.0, -200.0, 420.0);
	M.Gates.push_back(G);
	const uint64_t Base = GTGhostMissionFingerprint(M);
	GT_CHECK(Base == GTGhostMissionFingerprint(M));
	FGTMissionSpec Tuned = M;
	Tuned.ParSeconds = 270.0;
	Tuned.RunLimitSeconds = 420.0;
	Tuned.bCrashOnImpact = true;
	GT_CHECK(GTGhostMissionFingerprint(Tuned) == Base);            // tuning does not orphan a ghost
	FGTMissionSpec Longer = M;
	Longer.Route.insert(Longer.Route.begin(), FGTRoutePoint{1200.0, 400.0});
	GT_CHECK(GTGhostMissionFingerprint(Longer) != Base);           // a longer course is another course
	FGTMissionSpec Moved = M;
	Moved.StartEastM += 5.0;
	GT_CHECK(GTGhostMissionFingerprint(Moved) != Base);
	FGTMissionSpec Gates = M;
	Gates.Gates[0].CentreM.Z += 3.0;
	GT_CHECK(GTGhostMissionFingerprint(Gates) != Base);
	FGTMissionSpec Other = M;
	Other.Aircraft = EGTAircraftId::Lantern;
	GT_CHECK(GTGhostMissionFingerprint(Other) != Base);
	FGTMissionSpec Hair = M;
	Hair.GoalNorthM += 0.004;                                      // under the 0.1 m the data is rounded to
	GT_CHECK(GTGhostMissionFingerprint(Hair) == Base);
}

GT_TEST(arcade_ghost_file_round_trips_and_refuses_damage)
{
	const FGTGhostKey K = GTAGKey();
	const FGTTrack T = GTAGStraight(41.3);
	const std::vector<uint8_t> Bytes = GTSerializeGhostFile(K, 0x1234567890abcdefull, T);
	GT_CHECK(Bytes.size() > T.Serialize().size());
	std::string Difficulty;
	uint64_t Fingerprint = 0;
	FGTTrack Back;
	std::string Error;
	GT_CHECK(GTDeserializeGhostFile(Bytes.data(), Bytes.size(), Difficulty, Fingerprint, Back, &Error));
	GT_CHECK(Difficulty == "normal");
	GT_CHECK(Fingerprint == 0x1234567890abcdefull);
	GT_CHECK(Back == T);
	// Every truncation is refused without touching the outputs, and so is a plain track, garbage and trailing bytes.
	int Refused = 0;
	for (size_t Cut = 0; Cut < Bytes.size(); Cut += (Cut < 64 ? 1 : 97))
	{
		FGTTrack Out;
		std::string D = "untouched";
		uint64_t F = 7;
		if (!GTDeserializeGhostFile(Bytes.data(), Cut, D, F, Out) && D == "untouched" && F == 7 && Out.Samples.empty()) { ++Refused; }
		else { GT_CHECK_MSG(false, "a file cut to %zu bytes was accepted", Cut); }
	}
	GT_CHECK(Refused > 64);
	const std::vector<uint8_t> Plain = T.Serialize();
	GT_CHECK(!GTDeserializeGhostFile(Plain.data(), Plain.size(), Difficulty, Fingerprint, Back, &Error));
	GT_INFO("a bare track is refused: %s", Error.c_str());
	std::vector<uint8_t> Longer = Bytes;
	Longer.push_back(0);
	GT_CHECK(!GTDeserializeGhostFile(Longer.data(), Longer.size(), Difficulty, Fingerprint, Back));
	std::vector<uint8_t> Flipped = Bytes;
	Flipped[9] ^= 0x40;                                            // the container version
	GT_CHECK(!GTDeserializeGhostFile(Flipped.data(), Flipped.size(), Difficulty, Fingerprint, Back));
	GT_CHECK(!GTDeserializeGhostFile(nullptr, 0, Difficulty, Fingerprint, Back));
}

GT_TEST(arcade_ghost_only_a_completed_run_by_a_person_on_this_slot_is_eligible)
{
	const FGTGhostKey K = GTAGKey();
	const char* Why = nullptr;
	GT_CHECK(GTGhostEligible(K, GTAGStraight(40.0), &Why));
	GT_CHECK(std::string(Why).empty());
	for (const EGTRunOutcome Outcome : {EGTRunOutcome::None, EGTRunOutcome::Locked, EGTRunOutcome::TimedOut, EGTRunOutcome::Faulted, EGTRunOutcome::Crashed})
	{
		FGTTrack T = GTAGStraight(40.0);
		T.Summary.Outcome = Outcome;
		GT_CHECK(!GTGhostEligible(K, T, &Why));
		GT_CHECK(!std::string(Why).empty());
	}
	FGTTrack Computer = GTAGStraight(40.0);
	Computer.bGhost = true;
	GT_CHECK(!GTGhostEligible(K, Computer, &Why));
	GT_INFO("computer ghost: %s", Why);
	GT_CHECK(!GTGhostEligible(K, GTAGStraight(40.0, 25.0, "real_lantern_zion"), &Why));
	GT_CHECK(!GTGhostEligible(K, GTAGStraight(40.0, 25.0, "vr_petrel_kauai_waimea", "HALCYON"), &Why));
	FGTTrack Empty = GTAGStraight(40.0);
	Empty.Samples.resize(1);
	GT_CHECK(!GTGhostEligible(K, Empty, &Why));
	FGTTrack Backwards = GTAGStraight(40.0);
	Backwards.Samples[10].TimeSeconds = 0.2;
	GT_CHECK(!GTGhostEligible(K, Backwards, &Why));
	FGTTrack NotFinite = GTAGStraight(40.0);
	NotFinite.Samples[5].EastM = std::nan("");
	GT_CHECK(!GTGhostEligible(K, NotFinite, &Why));
	GT_CHECK(!GTGhostEligible(FGTGhostKey(), GTAGStraight(40.0), &Why));
}

GT_TEST(arcade_ghost_store_keeps_the_own_best_and_the_cabinet_best)
{
	FGTAGDisk Disk;
	FGTGhostStore Store;
	Store.SetIO(Disk.IO());
	const FGTGhostKey K = GTAGKey();
	const uint64_t Course = 42;
	GT_CHECK(!Store.GetCabinetBest(K, Course) && !Store.GetOwnBest(K, Course));
	GT_CHECK(Store.Select(K, Course).Kind == EGTGhostKind::None);

	// The first completed run is both bests, and the cabinet file is written.
	FGTGhostOffer A = Store.Offer(K, Course, GTAGStraight(50.0));
	GT_CHECK(A.bEligible && A.bOwnBest && A.bCabinetBest && A.bSaved);
	GT_CHECK_NEAR(A.PreviousOwnSeconds, 0.0, 0.0);
	GT_CHECK_EQ(Disk.Files.size(), 1);
	GT_CHECK(Disk.Files.count("vr_petrel_kauai_waimea.PETREL.normal.gtghost") == 1);
	// A slower run changes nothing and writes nothing.
	const int WritesBefore = Disk.Writes;
	FGTGhostOffer B = Store.Offer(K, Course, GTAGStraight(55.0));
	GT_CHECK(B.bEligible && !B.bOwnBest && !B.bCabinetBest && !B.bSaved);
	GT_CHECK_NEAR(B.PreviousOwnSeconds, 50.0, 1e-9);
	GT_CHECK_NEAR(B.PreviousCabinetSeconds, 50.0, 1e-9);
	GT_CHECK_EQ(Disk.Writes, WritesBefore);
	// A tie keeps the older run.
	FGTGhostOffer Tie = Store.Offer(K, Course, GTAGStraight(50.0));
	GT_CHECK(Tie.bEligible && !Tie.bOwnBest && !Tie.bCabinetBest);
	// A faster run takes both.
	FGTGhostOffer C = Store.Offer(K, Course, GTAGStraight(44.0));
	GT_CHECK(C.bOwnBest && C.bCabinetBest && C.bSaved);
	GT_CHECK_NEAR(Store.GetOwnBest(K, Course)->Summary.FlightSeconds, 44.0, 1e-9);
	GT_CHECK_NEAR(Store.GetCabinetBest(K, Course)->Summary.FlightSeconds, 44.0, 1e-9);
	// A crash, a computer ghost and a run of another mission are refused and change nothing.
	FGTTrack Crash = GTAGStraight(10.0);
	Crash.Summary.Outcome = EGTRunOutcome::Crashed;
	FGTGhostOffer D = Store.Offer(K, Course, Crash);
	GT_CHECK(!D.bEligible && !D.bOwnBest && !D.bCabinetBest && std::string(D.Reason).size() > 4);
	FGTTrack Computer = GTAGStraight(10.0);
	Computer.bGhost = true;
	GT_CHECK(!Store.Offer(K, Course, Computer).bEligible);
	GT_CHECK(!Store.Offer(K, Course, GTAGStraight(10.0, 25.0, "real_lantern_zion")).bEligible);
	GT_CHECK_NEAR(Store.GetCabinetBest(K, Course)->Summary.FlightSeconds, 44.0, 1e-9);
	// Slots do not mix: another aircraft, another mission and another difficulty each have their own bests and their own file.
	FGTGhostKey Hard = K;
	Hard.Difficulty = "hard";
	GT_CHECK(!Store.GetCabinetBest(Hard, Course) && !Store.GetOwnBest(Hard, Course));
	GT_CHECK(Store.Offer(Hard, Course, GTAGStraight(70.0)).bCabinetBest);
	const FGTGhostKey Zion = GTAGKey("real_lantern_zion", "LANTERN");
	GT_CHECK(Store.Offer(Zion, 7, GTAGStraight(200.0, 10.0, "real_lantern_zion", "LANTERN")).bCabinetBest);
	GT_CHECK_EQ(Disk.Files.size(), 3);
	GT_CHECK_NEAR(Store.GetCabinetBest(K, Course)->Summary.FlightSeconds, 44.0, 1e-9);
	// A disk that cannot be written: the run is still the best for as long as the game runs, and the caller is told it was not saved.
	Disk.bFailWrites = true;
	FGTGhostOffer E = Store.Offer(K, Course, GTAGStraight(40.0));
	GT_CHECK(E.bCabinetBest && !E.bSaved);
	GT_CHECK_NEAR(Store.GetCabinetBest(K, Course)->Summary.FlightSeconds, 40.0, 1e-9);
	// No reader or writer at all: everything still works in memory.
	FGTGhostStore Bare;
	FGTGhostOffer F = Bare.Offer(K, Course, GTAGStraight(60.0));
	GT_CHECK(F.bOwnBest && F.bCabinetBest && !F.bSaved);
	GT_CHECK(Bare.Select(K, Course).Kind == EGTGhostKind::Own);
}

GT_TEST(arcade_ghost_cabinet_best_survives_a_restart_and_a_new_sitting_forgets_the_own_best)
{
	FGTAGDisk Disk;
	const FGTGhostKey K = GTAGKey();
	const uint64_t Course = 42;
	{
		FGTGhostStore Store;
		Store.SetIO(Disk.IO());
		GT_CHECK(Store.Offer(K, Course, GTAGStraight(48.0)).bSaved);
	}
	// A new process: the cabinet best comes back from its file (read once, then cached), and there is no own best yet.
	FGTGhostStore Store;
	Store.SetIO(Disk.IO());
	GT_CHECK(!Store.GetOwnBest(K, Course));
	const std::shared_ptr<const FGTTrack> Best = Store.GetCabinetBest(K, Course);
	GT_CHECK(Best != nullptr);
	GT_CHECK(Best && *Best == GTAGStraight(48.0));
	const int Reads = Disk.Reads;
	Store.GetCabinetBest(K, Course);
	Store.Select(K, Course);
	GT_CHECK_EQ(Disk.Reads, Reads);
	GT_CHECK(Store.Select(K, Course).Kind == EGTGhostKind::Cabinet);
	// This sitting's player flies 52 s: slower than the cabinet, but their own best, and that is the ghost they race next.
	const FGTGhostOffer Mine = Store.Offer(K, Course, GTAGStraight(52.0));
	GT_CHECK(Mine.bOwnBest && !Mine.bCabinetBest);
	FGTGhostSelection Sel = Store.Select(K, Course);
	GT_CHECK(Sel.Kind == EGTGhostKind::Own && !Sel.bOwnIsCabinetBest);
	GT_CHECK_NEAR(Sel.Seconds, 52.0, 1e-9);
	// The cabinet goes back to the Wall and sits idle: a new sitting. The own best is gone, the cabinet best is not.
	Store.ResetOwn();
	GT_CHECK_EQ(Store.GetOwnCount(), 0);
	GT_CHECK(!Store.GetOwnBest(K, Course));
	Sel = Store.Select(K, Course);
	GT_CHECK(Sel.Kind == EGTGhostKind::Cabinet);
	GT_CHECK_NEAR(Sel.Seconds, 48.0, 1e-9);
}

GT_TEST(arcade_ghost_file_of_another_course_is_ignored_and_then_replaced)
{
	FGTAGDisk Disk;
	const FGTGhostKey K = GTAGKey();
	{
		FGTGhostStore Old;
		Old.SetIO(Disk.IO());
		GT_CHECK(Old.Offer(K, 1001, GTAGStraight(33.0)).bSaved);       // the short course: a 33 s best
	}
	// The mission was lengthened (another fingerprint): the 33 s ghost of the old course must not be raced, and must not block a new best.
	FGTGhostStore Store;
	Store.SetIO(Disk.IO());
	GT_CHECK(!Store.GetCabinetBest(K, 2002));
	GT_CHECK(Store.Select(K, 2002).Kind == EGTGhostKind::None);
	const FGTGhostOffer First = Store.Offer(K, 2002, GTAGStraight(270.0));
	GT_CHECK(First.bCabinetBest && First.bSaved);
	GT_CHECK_NEAR(First.PreviousCabinetSeconds, 0.0, 0.0);
	GT_CHECK_EQ(Disk.Files.size(), 1);                                // the same file, now of the new course
	FGTGhostStore Again;
	Again.SetIO(Disk.IO());
	GT_CHECK(!Again.GetCabinetBest(K, 1001));
	GT_CHECK(Again.GetCabinetBest(K, 2002) != nullptr);
	// A file of another difficulty or mission under this name (copied by hand) is ignored too, and so is rubbish.
	FGTGhostKey Hard = K;
	Hard.Difficulty = "hard";
	Disk.Files[K.FileName()] = GTSerializeGhostFile(Hard, 2002, GTAGStraight(100.0));
	FGTGhostStore Copy;
	Copy.SetIO(Disk.IO());
	GT_CHECK(!Copy.GetCabinetBest(K, 2002));
	Disk.Files[K.FileName()] = GTSerializeGhostFile(K, 2002, GTAGStraight(100.0, 25.0, "real_lantern_zion"));
	Copy.SetIO(Disk.IO());
	GT_CHECK(!Copy.GetCabinetBest(K, 2002));
	Disk.Files[K.FileName()] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
	Copy.SetIO(Disk.IO());
	GT_CHECK(!Copy.GetCabinetBest(K, 2002));
	Disk.Files[K.FileName()].clear();
	Copy.SetIO(Disk.IO());
	GT_CHECK(!Copy.GetCabinetBest(K, 2002));
}

GT_TEST(arcade_ghost_selection_prefers_the_own_best_and_honours_the_choice)
{
	FGTAGDisk Disk;
	const FGTGhostKey K = GTAGKey();
	const uint64_t Course = 9;
	{
		FGTGhostStore Earlier;
		Earlier.SetIO(Disk.IO());
		Earlier.Offer(K, Course, GTAGStraight(45.0));
	}
	FGTGhostStore Store;
	Store.SetIO(Disk.IO());
	// Only a cabinet best: Auto and Cabinet show it, Own shows nothing, Off shows nothing.
	GT_CHECK(Store.Select(K, Course, EGTGhostChoice::Auto).Kind == EGTGhostKind::Cabinet);
	GT_CHECK(Store.Select(K, Course, EGTGhostChoice::Cabinet).Kind == EGTGhostKind::Cabinet);
	GT_CHECK(Store.Select(K, Course, EGTGhostChoice::Own).Kind == EGTGhostKind::None);
	GT_CHECK(Store.Select(K, Course, EGTGhostChoice::Off).Kind == EGTGhostKind::None);
	GT_CHECK(!Store.Select(K, Course, EGTGhostChoice::Off).Track);
	// With an own best too: Auto and Own race it, Cabinet still shows the cabinet's.
	Store.Offer(K, Course, GTAGStraight(47.0));
	FGTGhostSelection Auto = Store.Select(K, Course);
	GT_CHECK(Auto.Kind == EGTGhostKind::Own && Auto.Track && !Auto.bOwnIsCabinetBest);
	GT_CHECK_NEAR(Auto.Seconds, 47.0, 1e-9);
	GT_CHECK(Store.Select(K, Course, EGTGhostChoice::Own).Kind == EGTGhostKind::Own);
	FGTGhostSelection Cab = Store.Select(K, Course, EGTGhostChoice::Cabinet);
	GT_CHECK(Cab.Kind == EGTGhostKind::Cabinet);
	GT_CHECK_NEAR(Cab.Seconds, 45.0, 1e-9);
	// The player takes the record: the own best IS the cabinet best.
	GT_CHECK(Store.Offer(K, Course, GTAGStraight(43.0)).bCabinetBest);
	Auto = Store.Select(K, Course);
	GT_CHECK(Auto.Kind == EGTGhostKind::Own && Auto.bOwnIsCabinetBest);
	GT_CHECK_NEAR(Store.Select(K, Course, EGTGhostChoice::Cabinet).Seconds, 43.0, 1e-9);
	// A selection handed out stays valid when a later run replaces the best (the playback holds it).
	const std::shared_ptr<const FGTTrack> Held = Auto.Track;
	Store.Offer(K, Course, GTAGStraight(41.0));
	GT_CHECK_NEAR(Held->Summary.FlightSeconds, 43.0, 1e-9);
	GT_CHECK_NEAR(Store.Select(K, Course).Seconds, 41.0, 1e-9);
}

GT_TEST(arcade_ghost_is_veiled_on_the_players_aircraft_and_at_the_camera_but_shown_in_a_close_race)
{
	const double Body = 4.8;     // PETREL's span
	const double Chase = 12.0;   // the chase camera sits about this far behind the aircraft
	GTArcade::FGhostVeil Veil;
	GT_CHECK(Veil.bHidden);
	// The start: the ghost sits on the player's own aircraft. It stays hidden until it is clear of it, then it is drawn, and a close race keeps it drawn.
	GT_CHECK(Veil.Update(0.0, Chase, Chase, Body));
	GT_CHECK(Veil.Update(3.0, Chase + 3.0, Chase, Body));
	GT_CHECK(!Veil.Update(4.0, Chase + 4.0, Chase, Body));
	GT_CHECK(!Veil.Update(3.2, Chase + 3.2, Chase, Body));                         // no flicker at the edge
	GT_CHECK(!Veil.Update(5.0, std::sqrt(Chase * Chase + 25.0), Chase, Body));     // level, 5 m to the side
	GT_CHECK(Veil.Update(2.5, Chase + 2.5, Chase, Body));                          // back onto the aircraft
	// Dropping back between the chase camera and the aircraft it would fill the screen: hidden, until it draws level again.
	Veil.Reset();
	GT_CHECK(!Veil.Update(6.0, Chase + 6.0, Chase, Body));
	GT_CHECK(Veil.Update(5.0, Chase - 5.0, Chase, Body));
	GT_CHECK(Veil.Update(5.0, Chase - 1.0, Chase, Body));
	GT_CHECK(!Veil.Update(5.0, Chase + 0.5, Chase, Body));
	// Cockpit view: the camera is in the aircraft, and the ghost is hidden within a body length of it.
	Veil.Reset();
	GT_CHECK(Veil.Update(4.0, 4.0, 0.0, Body));
	GT_CHECK(!Veil.Update(7.0, 7.0, 0.0, Body));
	GT_CHECK(!Veil.Update(5.0, 5.0, 0.0, Body));
	GT_CHECK(Veil.Update(4.5, 4.5, 0.0, Body));
	// A small aircraft keeps the floors in metres.
	Veil.Reset();
	GT_CHECK(!Veil.Update(10.0, 10.0, 2.0, 1.0));
	GT_CHECK(!Veil.Update(2.2, 5.0, 2.0, 1.0));
	GT_CHECK(Veil.Update(1.9, 5.0, 2.0, 1.0));
	GT_CHECK(Veil.Update(2.5, 5.0, 2.0, 1.0));
	GT_CHECK(!Veil.Update(2.7, 5.0, 2.0, 1.0));
	GT_CHECK(Veil.Update(2.7, 2.9, 2.0, 1.0));
}

GT_TEST(arcade_ghost_sitting_ends_after_the_wall_sat_idle)
{
	FGTGhostSitting Sitting;
	Sitting.IdleSeconds = GTArcade::kGhostSittingIdleSeconds;
	GT_CHECK(GTArcade::kGhostSittingIdleSeconds >= 20.0 && GTArcade::kGhostSittingIdleSeconds <= 120.0);
	// Before anyone has played, an idle Wall ends nothing.
	int Ended = 0;
	for (int I = 0; I < 6000; ++I) { if (Sitting.Tick(true, 1.0 / 60.0)) { ++Ended; } }
	GT_CHECK_EQ(Ended, 0);
	// Someone plays, comes back to the Wall and starts again within the idle time: the same sitting.
	for (int I = 0; I < 600; ++I) { if (Sitting.Tick(false, 1.0 / 60.0)) { ++Ended; } }
	for (int I = 0; I < 60 * 20; ++I) { if (Sitting.Tick(true, 1.0 / 60.0)) { ++Ended; } }
	for (int I = 0; I < 600; ++I) { if (Sitting.Tick(false, 1.0 / 60.0)) { ++Ended; } }
	GT_CHECK_EQ(Ended, 0);
	// They walk away: the Wall sits idle past the limit, and the sitting ends exactly once.
	double Seconds = 0.0, EndedAt = -1.0;
	for (int I = 0; I < 60 * 300; ++I)
	{
		Seconds += 1.0 / 60.0;
		if (Sitting.Tick(true, 1.0 / 60.0)) { ++Ended; EndedAt = Seconds; }
	}
	GT_CHECK_EQ(Ended, 1);
	GT_CHECK_NEAR(EndedAt, GTArcade::kGhostSittingIdleSeconds, 0.05);
	// A bad frame time never ends a sitting early.
	FGTGhostSitting Odd;
	Odd.Tick(false, 0.016);
	GT_CHECK(!Odd.Tick(true, -5.0));
	GT_CHECK(!Odd.Tick(true, 0.0));
}

GT_TEST(arcade_ghost_playback_follows_the_track_and_holds_the_end)
{
	FGTGhostPlayback Play;
	GT_CHECK(!Play.HasTrack());
	GT_CHECK(!Play.PoseAt(1.0).bValid);
	double Delta = 0.0;
	GT_CHECK(!Play.UpdateDelta(FGTVec3(), 1.0, 100.0, Delta));
	Play.SetTrack(GTAGShare(GTAGStraight(40.0, 25.0)));
	GT_CHECK(Play.HasTrack());
	GT_CHECK_NEAR(Play.GetDurationSeconds(), 40.0, 1e-9);
	// Before the start it waits at the start; then it is where the run was at that time, between samples too.
	FGTGhostPose P = Play.PoseAt(-3.0);
	GT_CHECK(P.bValid && !P.bFinished);
	GT_CHECK_NEAR(P.PositionM.X, 0.0, 1e-9);
	P = Play.PoseAt(12.34);
	GT_CHECK(P.bValid && !P.bFinished);
	GT_CHECK_NEAR(P.PositionM.X, 25.0 * 12.34, 1e-6);
	GT_CHECK_NEAR(P.PositionM.Y, 0.0, 1e-9);
	GT_CHECK_NEAR(P.PositionM.Z, 100.0, 1e-9);
	GT_CHECK_NEAR(P.SpeedMps, 25.0, 1e-6);
	GT_CHECK_NEAR(P.HeadingRadians, GT::Pi / 2.0, 1e-9);          // due east
	GT_CHECK_NEAR(P.PitchRadians, 0.0, 1e-9);
	GT_CHECK_NEAR(P.BankRadians, 0.0, 1e-9);                      // a straight line: wings level
	// The pose as vectors: forward east, up straight up.
	GT_CHECK_NEAR(P.Forward().X, 1.0, 1e-9);
	GT_CHECK_NEAR(P.Up().Z, 1.0, 1e-9);
	// At and after its finishing time it has finished and stays at the goal, still pointing the way it arrived.
	P = Play.PoseAt(40.0);
	GT_CHECK(P.bValid && P.bFinished);
	P = Play.PoseAt(75.0);
	GT_CHECK(P.bValid && P.bFinished);
	GT_CHECK_NEAR(P.PositionM.X, 1000.0, 1e-6);
	GT_CHECK_NEAR(P.HeadingRadians, GT::Pi / 2.0, 1e-9);
	GT_CHECK(!Play.PoseAt(std::nan("")).bValid);
	// A climb shows as nose up, a steep one only up to the limit.
	FGTTrack Climb = GTAGStraight(20.0, 20.0);
	for (FGTTrackSample& S : Climb.Samples) { S.AltitudeM = 100.0 + 5.0 * S.TimeSeconds; }
	Play.SetTrack(GTAGShare(Climb));
	GT_CHECK_NEAR(Play.PoseAt(10.0).PitchRadians, std::atan2(5.0, 20.0), 1e-6);
	for (FGTTrackSample& S : Climb.Samples) { S.AltitudeM = 100.0 + 200.0 * S.TimeSeconds; }
	Play.SetTrack(GTAGShare(Climb));
	GT_CHECK_NEAR(Play.PoseAt(10.0).PitchRadians, FGTGhostPlaybackConfig().MaxPitchRadians, 1e-9);
	// A multirotor that starts in the hover and later stops: it faces the way it first moves, and keeps its heading while it hovers.
	FGTTrack Hover = GTAGStraight(30.0, 10.0);
	for (FGTTrackSample& S : Hover.Samples)
	{
		const double Moving = GT::Clamp(S.TimeSeconds - 5.0, 0.0, 10.0);   // hover 5 s, fly north 10 s, hover again
		S.EastM = 0.0;
		S.NorthM = 10.0 * Moving;
	}
	Play.SetTrack(GTAGShare(Hover));
	P = Play.PoseAt(2.0);
	GT_CHECK(P.bValid);
	GT_CHECK_NEAR(P.HeadingRadians, 0.0, 1e-9);                   // north, the way it will go
	GT_CHECK_NEAR(P.BankRadians, 0.0, 1e-9);
	GT_CHECK_NEAR(Play.PoseAt(10.0).HeadingRadians, 0.0, 1e-9);
	P = Play.PoseAt(25.0);
	GT_CHECK_NEAR(P.HeadingRadians, 0.0, 1e-9);
	GT_CHECK_NEAR(P.SpeedMps, 0.0, 1e-9);
	Play.Clear();
	GT_CHECK(!Play.HasTrack() && !Play.PoseAt(1.0).bValid);
}

GT_TEST(arcade_ghost_playback_banks_into_a_turn_and_flies_level_on_a_straight)
{
	const double Radius = 120.0, Speed = 28.0;
	const double Expected = std::atan(Speed * Speed / (Radius * GT::Gravity));
	FGTGhostPlayback Play;
	Play.SetTrack(GTAGShare(GTAGCircle(Radius, Speed, 40.0)));
	// Clockwise: the heading grows, the right wing is down, and the up vector leans to the right of travel.
	const FGTGhostPose A = Play.PoseAt(10.0);
	const double Theta = Speed * 10.0 / Radius;
	GT_INFO("right turn of %.0f m at %.0f m/s: bank %.1f deg (coordinated turn %.1f deg), heading %.1f deg", Radius, Speed, GT::RadToDeg(A.BankRadians), GT::RadToDeg(Expected),
		GT::RadToDeg(A.HeadingRadians));
	GT_CHECK_NEAR(GT::UnwindRadians(A.HeadingRadians - (GT::Pi / 2.0 + Theta)), 0.0, 0.01);
	GT_CHECK_NEAR(A.BankRadians, Expected, GT::DegToRad(1.0));
	const FGTVec3 Fwd = A.Forward(), Up = A.Up();
	GT_CHECK_NEAR(Fwd.Dot(Up), 0.0, 1e-9);
	GT_CHECK_NEAR(Up.Size(), 1.0, 1e-9);
	const FGTVec3 Right = Fwd.Cross(FGTVec3(0.0, 0.0, 1.0));      // the right of travel in the plan view
	GT_CHECK(Up.Dot(Right) > 0.3);
	// Towards the centre of the circle, which a right turn keeps on the right.
	const FGTVec3 ToCentre = (FGTVec3(0.0, 0.0, A.PositionM.Z) - A.PositionM).GetSafeNormal();
	GT_CHECK(Up.Dot(ToCentre) > 0.3);
	// The mirror turn banks the other way by the same amount.
	Play.SetTrack(GTAGShare(GTAGCircle(Radius, Speed, 40.0, false)));
	const FGTGhostPose B = Play.PoseAt(10.0);
	GT_CHECK_NEAR(B.BankRadians, -Expected, GT::DegToRad(1.0));
	// A turn tighter than any aircraft flies is drawn at the limit, not on its side.
	Play.SetTrack(GTAGShare(GTAGCircle(20.0, 60.0, 20.0)));
	GT_CHECK_NEAR(Play.PoseAt(5.0).BankRadians, FGTGhostPlaybackConfig().MaxBankRadians, 1e-9);
	FGTGhostPlaybackConfig Rotor;
	Rotor.MaxBankRadians = GT::DegToRad(25.0);
	Play.SetTrack(GTAGShare(GTAGCircle(20.0, 60.0, 20.0)), Rotor);
	GT_CHECK_NEAR(Play.PoseAt(5.0).BankRadians, GT::DegToRad(25.0), 1e-9);
}

GT_TEST(arcade_ghost_playback_is_a_function_of_time_not_of_the_calls_before)
{
	// A six-minute track (3,600 samples): the pose at a time is the same whether the playback got there frame by frame at 60 Hz, at 24 Hz, by a jump
	// forward, by a jump back or from a fresh playback, so a hitch or another frame rate never moves the ghost.
	FGTTrack Long = GTAGStraight(360.0, 28.0);
	for (FGTTrackSample& S : Long.Samples)
	{
		S.EastM = 400.0 * std::sin(S.TimeSeconds * 0.07) + 12.0 * S.TimeSeconds;
		S.NorthM = 300.0 * std::cos(S.TimeSeconds * 0.05) + 9.0 * S.TimeSeconds;
		S.AltitudeM = 500.0 + 40.0 * std::sin(S.TimeSeconds * 0.11);
	}
	const std::shared_ptr<const FGTTrack> Track = GTAGShare(Long);
	GT_CHECK_EQ(Track->Samples.size(), 3601);
	const auto Same = [](const FGTGhostPose& A, const FGTGhostPose& B)
	{
		return A.bValid == B.bValid && A.bFinished == B.bFinished && A.PositionM.X == B.PositionM.X && A.PositionM.Y == B.PositionM.Y && A.PositionM.Z == B.PositionM.Z
			&& A.HeadingRadians == B.HeadingRadians && A.PitchRadians == B.PitchRadians && A.BankRadians == B.BankRadians && A.SpeedMps == B.SpeedMps;
	};
	const double Checks[] = {0.0, 0.05, 3.21, 59.99, 123.456, 200.0, 359.95, 360.0, 400.0};
	FGTGhostPlayback At60, At24, Jumpy;
	At60.SetTrack(Track);
	At24.SetTrack(Track);
	Jumpy.SetTrack(Track);
	int Mismatches = 0;
	for (const double T : Checks)
	{
		FGTGhostPlayback Fresh;
		Fresh.SetTrack(Track);
		const FGTGhostPose Reference = Fresh.PoseAt(T);
		GT_CHECK(Reference.bValid);
		for (double F = 0.0; F < T; F += 1.0 / 60.0) { At60.PoseAt(F); }
		for (double F = 0.0; F < T; F += 1.0 / 24.0) { At24.PoseAt(F); }
		Jumpy.PoseAt(350.0);
		Jumpy.PoseAt(1.0);
		if (!Same(At60.PoseAt(T), Reference) || !Same(At24.PoseAt(T), Reference) || !Same(Jumpy.PoseAt(T), Reference)) { ++Mismatches; }
		At60.Restart();
		At24.Restart();
	}
	GT_CHECK_EQ(Mismatches, 0);
	// And it agrees with the track's own interpolation.
	FGTGhostPlayback Check;
	Check.SetTrack(Track);
	for (const double T : {7.77, 188.03, 301.5})
	{
		FGTTrackSample S;
		GT_CHECK(Track->SampleAt(T, S));
		const FGTGhostPose P = Check.PoseAt(T);
		GT_CHECK_NEAR(P.PositionM.X, S.EastM, 1e-9);
		GT_CHECK_NEAR(P.PositionM.Y, S.NorthM, 1e-9);
		GT_CHECK_NEAR(P.PositionM.Z, S.AltitudeM, 1e-9);
	}
	// A track with a forced extra sample at the same time as a regular one (a wall contact) plays without a hiccup.
	FGTTrack Doubled = GTAGStraight(10.0, 25.0);
	Doubled.Samples.insert(Doubled.Samples.begin() + 50, Doubled.Samples[50]);
	Check.SetTrack(GTAGShare(Doubled));
	GT_CHECK_NEAR(Check.PoseAt(5.0).PositionM.X, 125.0, 1e-6);
	GT_CHECK_NEAR(Check.PoseAt(5.05).PositionM.X, 126.25, 1e-6);
	GT_CHECK_NEAR(Check.PoseAt(4.95).PositionM.X, 123.75, 1e-6);
}

GT_TEST(arcade_ghost_split_says_seconds_behind_and_ahead)
{
	// The ghost flew due east at 25 m/s. A player doing 20 m/s falls behind by a fifth of the clock; one doing 30 m/s pulls ahead.
	FGTGhostPlayback Play;
	Play.SetTrack(GTAGShare(GTAGStraight(40.0, 25.0)));
	double Delta = 99.0;
	GT_CHECK(Play.UpdateDelta(FGTVec3(0.0, 0.0, 100.0), 0.0, 80.0, Delta));
	GT_CHECK_NEAR(Delta, 0.0, 1e-9);
	for (int Frame = 1; Frame <= 60 * 20; ++Frame)
	{
		const double T = Frame / 60.0;
		GT_CHECK(Play.UpdateDelta(FGTVec3(20.0 * T, 6.0, 80.0), T, 80.0, Delta));   // 6 m to the side and lower: still the same place along the course
	}
	GT_INFO("slower player after 20 s: %.2f s behind the ghost", Delta);
	GT_CHECK_NEAR(Delta, 20.0 - 20.0 * 20.0 / 25.0, 1e-6);                          // the ghost was at 400 m after 16 s: 4 s behind
	Play.Restart();
	for (int Frame = 1; Frame <= 60 * 20; ++Frame)
	{
		const double T = Frame / 60.0;
		GT_CHECK(Play.UpdateDelta(FGTVec3(30.0 * T, -4.0, 120.0), T, 80.0, Delta));
	}
	GT_INFO("faster player after 20 s: %.2f s (negative = ahead)", Delta);
	GT_CHECK_NEAR(Delta, 20.0 - 30.0 * 20.0 / 25.0, 1e-6);                          // the ghost reaches 600 m at 24 s: 4 s ahead
	// The ghost has finished (40 s, 1,000 m); the player is still short of the goal and keeps losing time against it.
	Play.Restart();
	for (int Frame = 1; Frame <= 60 * 50; ++Frame)
	{
		const double T = Frame / 60.0;
		GT_CHECK(Play.UpdateDelta(FGTVec3(std::min(1000.0, 18.0 * T), 0.0, 100.0), T, 80.0, Delta));
	}
	GT_CHECK_NEAR(Delta, 50.0 - 900.0 / 25.0, 1e-6);
	// A course that comes back over itself (out and back): the split stays on the outbound pass while the player is on it.
	FGTTrack OutBack = GTAGStraight(40.0, 25.0);
	for (FGTTrackSample& S : OutBack.Samples) { S.EastM = S.TimeSeconds <= 20.0 ? 25.0 * S.TimeSeconds : 25.0 * (40.0 - S.TimeSeconds); }
	Play.SetTrack(GTAGShare(OutBack));
	for (int Frame = 1; Frame <= 60 * 10; ++Frame)
	{
		const double T = Frame / 60.0;
		GT_CHECK(Play.UpdateDelta(FGTVec3(25.0 * T, 0.0, 100.0), T, 80.0, Delta));
		if (std::fabs(Delta) > 1e-6) { GT_CHECK_MSG(false, "at %.2f s the split jumped to %.2f s (the return pass)", T, Delta); break; }
	}
}

GT_TEST(arcade_ghost_split_is_lost_off_the_line_and_found_again)
{
	FGTGhostPlayback Play;
	Play.SetTrack(GTAGShare(GTAGStraight(120.0, 25.0)));
	double Delta = -123.0;
	// On the line for 5 s.
	for (int Frame = 0; Frame <= 300; ++Frame) { GT_CHECK(Play.UpdateDelta(FGTVec3(25.0 * Frame / 60.0, 0.0, 100.0), Frame / 60.0, 80.0, Delta)); }
	GT_CHECK_NEAR(Delta, 0.0, 1e-6);
	// 300 m off to the side: no split is offered and the last value is left alone.
	Delta = -123.0;
	for (int Frame = 301; Frame <= 600; ++Frame) { GT_CHECK(!Play.UpdateDelta(FGTVec3(25.0 * Frame / 60.0, 300.0, 100.0), Frame / 60.0, 80.0, Delta)); }
	GT_CHECK_NEAR(Delta, -123.0, 0.0);
	// The player cut a corner and rejoins far along the course (1,500 m at 12 s: the ghost gets there at 60 s): found again within about a second.
	int FoundFrame = -1;
	for (int Frame = 601; Frame <= 780; ++Frame)
	{
		const double T = 10.0 + (Frame - 600) / 60.0;
		if (Play.UpdateDelta(FGTVec3(1450.0 + 25.0 * (T - 10.0), 0.0, 100.0), T, 80.0, Delta)) { FoundFrame = Frame; break; }
	}
	GT_CHECK(FoundFrame > 0 && FoundFrame <= 665);
	GT_INFO("rejoined after %d frames, split %.1f s", FoundFrame - 600, Delta);
	GT_CHECK(Delta < -40.0);
	// No limit given: always a split.
	FGTGhostPlayback Free;
	Free.SetTrack(GTAGShare(GTAGStraight(40.0, 25.0)));
	GT_CHECK(Free.UpdateDelta(FGTVec3(50.0, 5000.0, 0.0), 2.0, 0.0, Delta));
	GT_CHECK_NEAR(Delta, 0.0, 1e-6);
}

GT_TEST(arcade_ghost_a_flown_run_becomes_the_ghost_and_plays_back_to_the_goal)
{
	// The whole loop on the flight core: a run flown through FGTFlightRun (the scripted pilot standing in for a person) reaches the goal, is offered, becomes
	// both bests, is written, read back by a new store and replayed. The computer ghost of the same mission is refused.
	static const FValley V = [] { FValleySpec S; S.LengthM = 900.0; S.CellM = 6.0; return MakeValley(S); }();
	FGTGridGroundQuery Ground(&V.Ground);
	FGTMissionSpec M = V.MakeMission(EGTAircraftId::Petrel);
	M.StartAglM = 30.0;
	M.GoalRadiusM = 40.0;
	M.RunLimitSeconds = 200.0;
	const auto Fly = [&](double SpeedFraction)
	{
		FGTFlightRun Run;
		Run.Start(M, &Ground, nullptr, 7, false);
		FGTRoutePilotConfig C;
		C.SpeedFraction = SpeedFraction;
		FGTRoutePilot Pilot(M.Route, C);
		while (Run.IsRunning()) { Run.StepTick(Pilot.GetInput(Run)); }
		return Run.GetTrack();
	};
	const FGTTrack Slow = Fly(0.85), Fast = Fly(1.0);
	GT_INFO("flown runs: %s in %.2f s (%zu samples), %s in %.2f s", GTOutcomeText(Slow.Summary.Outcome), Slow.Summary.FlightSeconds, Slow.Samples.size(),
		GTOutcomeText(Fast.Summary.Outcome), Fast.Summary.FlightSeconds);
	GT_CHECK(Slow.Summary.Outcome == EGTRunOutcome::Complete && Fast.Summary.Outcome == EGTRunOutcome::Complete);
	GT_CHECK(Fast.Summary.FlightSeconds < Slow.Summary.FlightSeconds);

	FGTGhostKey K;
	K.MissionId = M.MissionId;
	K.AircraftId = GTAircraftName(M.Aircraft);
	GT_CHECK(Slow.AircraftId == K.AircraftId && Slow.MissionId == K.MissionId);
	const uint64_t Course = GTGhostMissionFingerprint(M);
	FGTAGDisk Disk;
	FGTGhostStore Store;
	Store.SetIO(Disk.IO());
	GT_CHECK(!Store.Offer(K, Course, GTGenerateGhost(M, &Ground, nullptr, FGTGhostSettings())).bEligible);   // bGhost
	const FGTGhostOffer First = Store.Offer(K, Course, Slow);
	GT_CHECK(First.bOwnBest && First.bCabinetBest && First.bSaved);
	const FGTGhostOffer Second = Store.Offer(K, Course, Fast);
	GT_CHECK(Second.bOwnBest && Second.bCabinetBest && Second.bSaved);
	GT_CHECK_NEAR(Second.PreviousCabinetSeconds, Slow.Summary.FlightSeconds, 1e-9);

	FGTGhostStore Restarted;
	Restarted.SetIO(Disk.IO());
	const FGTGhostSelection Sel = Restarted.Select(K, Course);
	GT_CHECK(Sel.Kind == EGTGhostKind::Cabinet && Sel.Track && *Sel.Track == Fast);
	FGTGhostPlayback Play;
	Play.SetTrack(Sel.Track);
	GT_CHECK_NEAR(Play.GetDurationSeconds(), Fast.Summary.FlightSeconds, 1e-9);
	// It starts at the mission start heading down the route, flies banked within the aircraft's limits, and ends inside the goal.
	const FGTGhostPose Start = Play.PoseAt(0.0);
	GT_CHECK_NEAR(Start.PositionM.X, M.StartEastM, 1e-6);
	GT_CHECK_NEAR(Start.PositionM.Y, M.StartNorthM, 1e-6);
	GT_CHECK_NEAR(GT::UnwindRadians(Start.HeadingRadians - M.StartHeadingRadians), 0.0, GT::DegToRad(12.0));
	double MaxBank = 0.0, MaxStep = 0.0, MaxTurn = 0.0;
	FGTGhostPose Previous = Start;
	for (double T = 1.0 / 60.0; T <= Play.GetDurationSeconds(); T += 1.0 / 60.0)
	{
		const FGTGhostPose P = Play.PoseAt(T);
		GT_CHECK(P.bValid);
		MaxBank = std::max(MaxBank, std::fabs(P.BankRadians));
		MaxStep = std::max(MaxStep, (P.PositionM - Previous.PositionM).Size());
		MaxTurn = std::max(MaxTurn, std::fabs(GT::UnwindRadians(P.HeadingRadians - Previous.HeadingRadians)));
		Previous = P;
	}
	GT_INFO("playback at 60 Hz: steepest bank %.1f deg, largest step %.2f m, largest heading change in a frame %.2f deg", GT::RadToDeg(MaxBank), MaxStep, GT::RadToDeg(MaxTurn));
	GT_CHECK(MaxBank > GT::DegToRad(3.0) && MaxBank <= GT::DegToRad(60.0) + 1e-9);   // the valley bends, so it banks
	GT_CHECK(MaxStep < 1.5);                                                         // no jumps: under 90 m/s frame to frame
	GT_CHECK(MaxTurn < GT::DegToRad(3.0));                                           // no snapping of the nose
	const FGTGhostPose End = Play.PoseAt(Play.GetDurationSeconds() + 5.0);
	GT_CHECK(End.bFinished);
	GT_CHECK(std::hypot(End.PositionM.X - M.GoalEastM, End.PositionM.Y - M.GoalNorthM) <= M.GoalRadiusM + 1.0);
	// Racing the slow run against the fast ghost: behind by the difference of the two times at the goal.
	double Delta = 0.0;
	bool bHave = false;
	for (const FGTTrackSample& S : Slow.Samples) { bHave = Play.UpdateDelta(FGTVec3(S.EastM, S.NorthM, S.AltitudeM), S.TimeSeconds, 120.0, Delta) || bHave; }
	GT_INFO("slow run against the fast ghost: %.2f s behind at the goal (times differ by %.2f s)", Delta, Slow.Summary.FlightSeconds - Fast.Summary.FlightSeconds);
	GT_CHECK(bHave);
	GT_CHECK_NEAR(Delta, Slow.Summary.FlightSeconds - Fast.Summary.FlightSeconds, 1.5);
}
