#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Flight/GTRoutePilot.h"
#include "Scoring/GTTrack.h"

/**
 * Deterministic ghost: a computer-flown run of the same mission by the same aircraft through the same fixed-step core,
 * steered by the route pilot with a seeded wander. The result is a function of (mission, terrain, seed) only; it does not
 * depend on any frame rate, because the wander is a function of sim time and the core steps at a fixed 120 Hz. The ghost is
 * a good-but-not-perfect reference line for the visitor, not a scoring opponent, and is labelled illustrative.
 *
 * Bit-identical results are guaranteed on one platform and build; across platforms they can differ in the last bits because
 * the physics uses libm (sin, cos, exp, atan2). Ship the recorded track (not the seed) if a cross-platform ghost matters.
 */
struct FGTGhostSettings
{
	uint32_t Seed = 1;
	double LateralWanderM = 12.0;
	double SpeedWanderFraction = 0.04;
	double SpeedFraction = 0.97;
};

/** Runs the ghost to its end with exact fixed ticks and returns its track (bGhost set). */
FGTTrack GTGenerateGhost(const FGTMissionSpec& Mission, const IGTGroundQuery* Ground, const IGTFloorQuery* Floor, const FGTGhostSettings& Settings);

/** The same ghost, but driven through the real-time Advance path with the given frame durations (cycled), to prove that
 *  frame rate does not change the result. Returns the track. */
FGTTrack GTGenerateGhostRealtime(const FGTMissionSpec& Mission, const IGTGroundQuery* Ground, const IGTFloorQuery* Floor,
	const FGTGhostSettings& Settings, const double* FrameSeconds, int NumFrameSeconds);

// ---------------------------------------------------------------------------------------------------------------------------------------------------
// Ghost RACING (TERRAIN RUN ARCADE, ARCADE.md feature 9, 2026-12-07). Plain C++, no Unreal types; Arcade/GTArcadeGhostSubsystem.* is the Unreal side.
//
// A racing ghost is the RECORDED track of a completed run by a person, replayed beside the player as a translucent aircraft. (The deterministic computer
// ghost above is a reference line and is never raced.) Two bests are kept per slot (mission, aircraft, difficulty):
//   CABINET  the all-time best on this machine: one file per slot (FGTGhostKey::FileName), written through FGTGhostIO, so it outlives a restart.
//   OWN      the best of the current SITTING, in memory only. Nobody has typed initials before a run, so "you" is whoever has been playing since the
//            cabinet last sat idle on the Wall (FGTGhostSitting); ResetOwn() starts a new sitting.
// "Best" is a run that reached the goal (EGTRunOutcome::Complete) in the fewest flight seconds. A crash, a time-out or a computer ghost is never a best.
// A file belongs to one COURSE: it carries a fingerprint of the mission's geometry (start, goal, route, gates), and a file whose fingerprint is not the
// loaded mission's is ignored (and overwritten by the next completed run), so a re-laid route never shows a ghost flying through a wall.
// ---------------------------------------------------------------------------------------------------------------------------------------------------

/** One ghost slot. */
struct FGTGhostKey
{
	std::string MissionId;
	/** GTAircraftName of the aircraft (PETREL, LANTERN, HALCYON, ...): the same text the track header carries. */
	std::string AircraftId;
	/** Difficulty is not built yet (ARCADE.md feature 7): every caller passes "normal" until it is. */
	std::string Difficulty = "normal";

	bool IsValid() const { return !MissionId.empty() && !AircraftId.empty() && !Difficulty.empty(); }
	/** "<mission>.<AIRCRAFT>.<difficulty>.gtghost". Each field keeps letters, digits, '_' and '-' only (anything else becomes '_'), so the dots always
	 *  separate the three fields and the name is safe on any file system. */
	std::string FileName() const;
	bool operator==(const FGTGhostKey& O) const { return MissionId == O.MissionId && AircraftId == O.AircraftId && Difficulty == O.Difficulty; }
	bool operator<(const FGTGhostKey& O) const
	{
		if (MissionId != O.MissionId) { return MissionId < O.MissionId; }
		if (AircraftId != O.AircraftId) { return AircraftId < O.AircraftId; }
		return Difficulty < O.Difficulty;
	}
};

/** Fingerprint of a mission's course (FNV-1a over the ids, start, goal, route and gates, positions rounded to 0.1 m). Par, the run limit and tuning are not in it. */
uint64_t GTGhostMissionFingerprint(const FGTMissionSpec& Mission);

/** Whether a finished run can be a racing ghost for this slot: Complete, flown by a person (not bGhost), at least two samples with a positive flight
 *  time, and the track's mission and aircraft are the slot's. OutReason gets a short static text when it cannot. */
bool GTGhostEligible(const FGTGhostKey& Key, const FGTTrack& Track, const char** OutReason = nullptr);

/** The ghost file: magic "GTGHOST1", container version, course fingerprint, difficulty, then the track exactly as FGTTrack::Serialize writes it. */
std::vector<uint8_t> GTSerializeGhostFile(const FGTGhostKey& Key, uint64_t Fingerprint, const FGTTrack& Track);
/** False (outputs untouched, reason in OutError) for anything truncated, malformed or not a ghost file. Never reads out of range. */
bool GTDeserializeGhostFile(const uint8_t* Data, size_t Size, std::string& OutDifficulty, uint64_t& OutFingerprint, FGTTrack& OutTrack, std::string* OutError = nullptr);

/** File access by bare file name (FGTGhostKey::FileName); the host decides the folder. Tests use memory. Either may be empty (nothing is read or saved). */
struct FGTGhostIO
{
	std::function<bool(const std::string& FileName, std::vector<uint8_t>& OutBytes)> Read;
	std::function<bool(const std::string& FileName, const std::vector<uint8_t>& Bytes)> Write;
};

enum class EGTGhostKind : uint8_t { None = 0, Own = 1, Cabinet = 2 };
/** Which ghost the player asked for (a later UI; Auto until then): Auto = the own best when there is one, else the cabinet best. */
enum class EGTGhostChoice : uint8_t { Auto = 0, Own = 1, Cabinet = 2, Off = 3 };

struct FGTGhostOffer
{
	/** False: the run cannot be a ghost (Reason says why) and nothing changed. */
	bool bEligible = false;
	bool bOwnBest = false;
	bool bCabinetBest = false;
	/** The cabinet file was written (only meaningful with bCabinetBest; false when there is no writer or the write failed: the best then lives until the process ends). */
	bool bSaved = false;
	const char* Reason = "";
	/** The bests this run was measured against, 0 when there was none. */
	double PreviousOwnSeconds = 0.0;
	double PreviousCabinetSeconds = 0.0;
};

struct FGTGhostSelection
{
	EGTGhostKind Kind = EGTGhostKind::None;
	std::shared_ptr<const FGTTrack> Track;
	/** The ghost's finishing time (its FlightSeconds), 0 without a ghost. */
	double Seconds = 0.0;
	/** The own best is also the cabinet best (the player holds the record). */
	bool bOwnIsCabinetBest = false;
};

class FGTGhostStore
{
public:
	void SetIO(FGTGhostIO InIO) { IO = std::move(InIO); Cabinet.clear(); }
	/** The cabinet's best for the slot on this course (read from its file on first use and cached), or null. */
	std::shared_ptr<const FGTTrack> GetCabinetBest(const FGTGhostKey& Key, uint64_t Fingerprint);
	/** The best of the current sitting for the slot on this course, or null. */
	std::shared_ptr<const FGTTrack> GetOwnBest(const FGTGhostKey& Key, uint64_t Fingerprint) const;
	/** A finished run: becomes the own best and/or the cabinet best when it is eligible and faster (a tie keeps the older one). Saves a new cabinet best. */
	FGTGhostOffer Offer(const FGTGhostKey& Key, uint64_t Fingerprint, const FGTTrack& Track);
	/** The ghost to race for the slot. */
	FGTGhostSelection Select(const FGTGhostKey& Key, uint64_t Fingerprint, EGTGhostChoice Choice = EGTGhostChoice::Auto);
	/** A new sitting: forgets every own best. Cabinet bests stay. */
	void ResetOwn() { Own.clear(); }
	int GetOwnCount() const { return static_cast<int>(Own.size()); }

private:
	struct FSlot
	{
		uint64_t Fingerprint = 0;
		bool bLoaded = false;
		std::shared_ptr<const FGTTrack> Track;
	};
	FGTGhostIO IO;
	std::map<FGTGhostKey, FSlot> Cabinet;
	std::map<FGTGhostKey, FSlot> Own;
};

/** When a sitting ends: the cabinet has shown the Wall (or its attract demo) for IdleSeconds without anyone starting. */
struct FGTGhostSitting
{
	double IdleSeconds = 45.0;
	double WallSeconds = 0.0;
	/** True until somebody leaves the Wall (nothing to end yet). */
	bool bEnded = true;
	/** Call every frame. True ONCE, at the moment the sitting ends (the caller then calls FGTGhostStore::ResetOwn). */
	bool Tick(bool bOnWall, double DeltaSeconds)
	{
		if (!bOnWall) { WallSeconds = 0.0; bEnded = false; return false; }
		if (DeltaSeconds > 0.0) { WallSeconds += DeltaSeconds; }
		if (!bEnded && WallSeconds >= IdleSeconds) { bEnded = true; return true; }
		return false;
	}
};

/** Where the ghost aircraft is at one moment, in the flight core's frame (local ENU metres, absolute height). */
struct FGTGhostPose
{
	bool bValid = false;
	/** The ghost has reached the end of its run; it stays at its last position. */
	bool bFinished = false;
	double TimeSeconds = 0.0;
	FGTVec3 PositionM;
	/** Radians clockwise from north, nose up positive, right wing down positive. */
	double HeadingRadians = 0.0;
	double PitchRadians = 0.0;
	double BankRadians = 0.0;
	double SpeedMps = 0.0;

	FGTVec3 Forward() const;
	FGTVec3 Up() const;
};

struct FGTGhostPlaybackConfig
{
	/** The model never banks or pitches more than this (a fixed wing; pass less for a multirotor). */
	double MaxBankRadians = 1.0471975511965976;    // 60 degrees
	double MaxPitchRadians = 0.7853981633974483;   // 45 degrees
	/** The direction of travel is taken over this much track either side of the moment (the track has no attitude, only 10 Hz positions). */
	double DirectionHalfWindowSeconds = 0.2;
	/** The turn rate (hence the bank) is taken between the directions this far either side. */
	double BankHalfWindowSeconds = 0.3;
	/** Slower than this over the window the ghost keeps its last heading (a multirotor that hovers or climbs straight up). */
	double MinSpeedMps = 0.5;
	/** The split (UpdateDelta) looks this many track samples ahead of where the player was last found, and this many when the player was lost. */
	int DeltaWindowSamples = 30;
	int ReacquireWindowSamples = 600;
};

/**
 * Replays one ghost track against the run clock. PoseAt is a function of the time it is given (the bank and heading come from the track around that
 * time, not from the calls before), so the ghost does not depend on the frame rate; a cursor makes consecutive calls O(1) on a 4 to 6 minute track.
 */
class FGTGhostPlayback
{
public:
	void SetTrack(std::shared_ptr<const FGTTrack> InTrack, const FGTGhostPlaybackConfig& InConfig = FGTGhostPlaybackConfig());
	void Clear() { SetTrack(nullptr); }
	/** Back to the start of the same track (a new run against the same ghost). */
	void Restart();
	bool HasTrack() const { return Track && !Track->Samples.empty(); }
	const FGTTrack* GetTrack() const { return Track.get(); }
	/** Time of the last sample: when the ghost reaches the goal. */
	double GetDurationSeconds() const { return HasTrack() ? Track->Samples.back().TimeSeconds : 0.0; }

	/** The ghost at run time TimeSeconds (clamped to the track). bValid is false without a track. */
	FGTGhostPose PoseAt(double TimeSeconds);

	/**
	 * The racing split: how many seconds the player is BEHIND the ghost at the place the player is now (negative: ahead). It is the run time minus the
	 * time at which the ghost passed the point of its own path nearest the player, searched forward from where the player was last found, so a course
	 * that crosses itself cannot jump to a later pass. False (OutDeltaSeconds untouched) while the player is further than MaxOffTrackM from the ghost's
	 * path, in the plan view.
	 */
	bool UpdateDelta(const FGTVec3& PlayerPositionM, double RunTimeSeconds, double MaxOffTrackM, double& OutDeltaSeconds);

private:
	struct FDirection
	{
		bool bMoving = false;
		double HeadingRadians = 0.0;
		double PitchRadians = 0.0;
		double SpeedMps = 0.0;
		double HorizontalSpeedMps = 0.0;
	};
	/** Index of the last sample at or before T, searched from Hint. */
	size_t IndexAt(double T, size_t Hint) const;
	FGTVec3 PositionAt(double T, size_t Hint) const;
	FDirection DirectionAt(double T, size_t Hint) const;

	std::shared_ptr<const FGTTrack> Track;
	FGTGhostPlaybackConfig Config;
	size_t Cursor = 0;
	size_t NearSegment = 0;
	double LastReacquireSeconds = -1.e9;
	double LastHeadingRadians = 0.0;
	bool bHaveHeading = false;
};

/** What a screen may show about the ghost race. The Unreal subsystem fills one every frame (GTArcade::GhostStatus(), Arcade/GTArcadeGhost.h). */
struct FGTGhostRaceStatus
{
	/** The ghost option is available (false in 2P Versus, or when it is switched off). */
	bool bAllowed = true;
	/** The ghost loaded for the run in progress (None: no best exists yet for this mission and aircraft, or the option is off). */
	EGTGhostKind Kind = EGTGhostKind::None;
	/** The ghost aircraft is drawn this frame. */
	bool bVisible = false;
	/** The loaded ghost's finishing time, 0 without one, and whether it has reached the goal in this run. */
	double GhostSeconds = 0.0;
	bool bGhostFinished = false;
	/** Where the ghost is now (the flight core's frame, metres) and how far that is from the player's aircraft, drawn or not; read only while
	 *  bGhostPlaced. For a marker that points at a ghost too far ahead to see. */
	bool bGhostPlaced = false;
	FGTVec3 GhostPositionM;
	double GhostDistanceM = 0.0;
	/** Seconds the player is BEHIND the ghost at the place the player is now (negative: ahead). Read only while bDeltaValid. */
	bool bDeltaValid = false;
	double DeltaSeconds = 0.0;
	/** The bests known for the loaded mission and aircraft, 0 when none. */
	double OwnBestSeconds = 0.0;
	double CabinetBestSeconds = 0.0;
	/** What the last finished run did (cleared when the next run starts). */
	bool bNewOwnBest = false;
	bool bNewCabinetBest = false;
};
