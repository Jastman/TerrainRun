#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>

#include "Arcade/GTArcadeSkim.h"
#include "Flight/GTBoost.h"
#include "Flight/GTCorridor.h"
#include "Flight/GTMission.h"
#include "Flight/GTPilot.h"
#include "Flight/GTQueries.h"
#include "Flight/GTTerrainAssist.h"
#include "Radar/GTRadar.h"
#include "Scoring/GTCloseHidden.h"
#include "Scoring/GTGates.h"
#include "Scoring/GTRunSummary.h"
#include "Scoring/GTTrack.h"

class FGTFlightRun;

/** The terrain-proximity warning (2026-11-10): the straight line along the velocity vector, marched forward, hits the ground raster or a corridor wall
 *  (with the aircraft's hull radius) within FGTAircraftSpec::ImpactWarnSeconds. Refreshed at 20 Hz. The HUD shows a compact text and a screen-edge pulse. */
struct FGTImpactWarning
{
	bool bActive = false;
	/** Seconds to the predicted impact (a large number when none inside the look-ahead of twice the warning time, at most 3 s). */
	double TimeToImpactSeconds = 99.0;
	bool bWall = false;
	/** 0..1: how close the impact is inside the warning time (the pulse strength). */
	double Intensity = 0.0;
	/** Where the line meets the terrain or the wall (valid while bActive). */
	double ImpactEastM = 0.0, ImpactNorthM = 0.0, ImpactAltitudeM = 0.0;
};

/** Where and how a run ended in a crash (valid when GetOutcome() is Crashed). */
struct FGTCrashInfo
{
	bool bCrashed = false;
	bool bWall = false;
	double EastM = 0.0, NorthM = 0.0, AltitudeM = 0.0;
	double AglM = 0.0;
	double SpeedMps = 0.0;
	double TimeSeconds = 0.0;
};

/** Supplies the stick state for one fixed tick. Humans: return the latest sampled state (held across ticks of a frame).
 *  Ghosts and scripted pilots: return a pure function of the run state and sim time, never of the frame. */
class IGTInputSource
{
public:
	virtual ~IGTInputSource() = default;
	virtual FGTPilotInput GetInput(const FGTFlightRun& Run) = 0;
};

/**
 * The pure fixed-step run core: one aircraft flying one mission at 120 Hz, with the terrain-hug assist, radar margin,
 * exposure accumulator, lock timer, closest call and track recorder. No Unreal types. The editor feeds it frame times and
 * stick input and reads state back; tests run it headless. The simulation depends only on the tick index and the input
 * returned for each tick, never on frame time, so a run is replayable at any frame rate.
 *
 * Fictional and illustrative: the aircraft, the synthetic radar floor and the detection model are not real.
 */
class FGTFlightRun
{
public:
	static constexpr double StepSeconds = FGTFlightModel::StepSeconds;
	/** Upper bound on ticks per Advance call, so a long hitch cannot stall the game thread; leftover time carries over. */
	static constexpr int MaxTicksPerAdvance = 1200;

	enum class EPhase : uint8_t { Idle, Running, Finished };

	/** SpecOverride (must outlive the run) replaces the table spec for this run: tuning experiments and the legacy-jet comparison.
	 *  Ground and Floor may be null (no assist or contact without Ground; nothing is ever seen without Floor). They must
	 *  outlive the run. Seed and bGhost go into the track header. */
	void Start(const FGTMissionSpec& InMission, const IGTGroundQuery* InGround, const IGTFloorQuery* InFloor, uint32_t Seed = 0, bool bGhost = false,
		const FGTAircraftSpec* SpecOverride = nullptr);

	/** Real-time feed: accumulates FrameSeconds and runs whole fixed ticks. */
	void Advance(double FrameSeconds, IGTInputSource& Source);
	void Advance(double FrameSeconds, const FGTPilotInput& HeldInput);
	/** Exactly one fixed tick (tests, ghost generation). */
	void StepTick(const FGTPilotInput& Input);

	/**
	 * Optional canyon corridor (Flight/GTCorridor.h), from the mission's own data. Set before Start; it survives Start and must outlive the run.
	 * With one, the run answers a wall contact with a bounce (no teleport), keeps the wall-proximity cues and the close-and-hidden statistics, and
	 * flags them in the track. Without one (null) nothing changes.
	 */
	void SetCorridor(const FGTCorridor* InCorridor) { Corridor = InCorridor; }
	const FGTCorridor* GetCorridor() const { return Corridor; }
	const FGTWallCueState& GetWallCues() const { return Cues.GetState(); }
	/** Terrain-proximity warning and the crash record (2026-11-10). */
	const FGTImpactWarning& GetImpactWarning() const { return ImpactWarning; }
	const FGTCrashInfo& GetCrash() const { return Crash; }
	/** Seconds the warning was active in this run (tests, logs). */
	double GetWarningSeconds() const { return WarningTicks * StepSeconds; }
	/** The hull (a small sphere, FGTAircraftSpec::GetHullRadiusM) of the aircraft at P intersects the ground raster. Public for tests and the HUD. */
	bool HullHitsTerrain(const FGTVec3& P, double HullRadiusM) const;
	/** ARCADE Free Fly: the host's swept check against the real terrain and the buildings (Arcade/GTArcadeFreeFlyCollision.h) found a contact at At: the run ends in a CRASH there (no-op unless running). */
	void ExternalCrash(const FGTVec3& At, bool bWall);
	const FGTCorridorStats& GetCorridorStats() const { return CorridorStats; }

	EPhase GetPhase() const { return Phase; }
	bool IsRunning() const { return Phase == EPhase::Running; }
	/** ARCADE Versus lives: with this on a crash does NOT end the run. The aircraft stays where it hit (frozen, IsDowned) until Respawn() puts it back on the route. */
	void SetRespawnOnCrash(bool bOn) { bRespawnOnCrash = bOn; }
	bool IsDowned() const { return bDowned; }
	/** ARCADE Versus: cut the course to its first Max gates (before the run flies). */
	void LimitGates(size_t Max) { if (Mission.Gates.size() > Max) { Mission.Gates.resize(Max); GateTracker.Reset(Mission.Gates); } }
	int GetCrashCount() const { return CrashCount; }
	/** Puts a downed (or any running) aircraft at Pos flying along Forward (level, horizontal part used) at SpeedMps; the gates, the clock and the score go on. */
	void Respawn(const FGTVec3& Pos, const FGTVec3& Forward, double SpeedMps);
	/** Ends a running run now with this outcome (Versus: the other pilot lost every life). */
	void ForceEnd(EGTRunOutcome InOutcome) { if (Phase == EPhase::Running) { bDowned = false; Finish(InOutcome); } }
	bool IsFinished() const { return Phase == EPhase::Finished; }
	EGTRunOutcome GetOutcome() const { return Outcome; }
	uint64_t GetTickIndex() const { return TickIndex; }
	double GetElapsedSeconds() const { return static_cast<double>(TickIndex) * StepSeconds; }
	/** Leftover fraction of a tick, 0..1, for render interpolation. */
	double GetRenderAlpha() const { return Accumulator / StepSeconds; }
	FGTVec3 GetRenderPosition() const;
	FGTQuat GetRenderAttitude() const;

	const FGTMissionSpec& GetMission() const { return Mission; }
	const FGTAircraftSpec& GetSpec() const { return *Spec; }
	const FGTFlightModel& GetModel() const { return Model; }
	const FGTPilot& GetPilot() const { return Pilot; }
	FGTPilot& GetPilotMutable() { return Pilot; }
	/** Debug (-GTStartAltFt=): lifts the aircraft to this altitude (metres) right after the start, level, so a still can be taken at 150,000 ft. */
	void DebugRaiseTo(double AltitudeM) { Model.PositionM.Z = AltitudeM; Pilot.AltitudeTargetM = AltitudeM; }
	const FGTTerrainAssist& GetAssist() const { return Assist; }
	/** The height assist this run uses (resolved from the mission and the aircraft at Start; never Auto). */
	EGTAssistMode GetAssistMode() const { return AssistMode; }
	/** Optional gates (the mission's, in route order) and their pass, miss and streak state. */
	const std::vector<FGTGate>& GetGates() const { return Mission.Gates; }
	const FGTGateTracker& GetGateTracker() const { return GateTracker; }
	/** Close and hidden, for every mission (walls only where there is a corridor; the ceiling wherever the floor is known). */
	const FGTCloseHiddenTracker& GetCloseHidden() const { return CloseHidden; }
	const FGTAssistOutput& GetAssistOutput() const { return AssistOut; }
	const FGTExposureTracker& GetExposure() const { return Exposure; }
	const FGTRadarSample& GetRadar() const { return Radar; }
	const FGTTrack& GetTrack() const { return Recorder.GetTrack(); }
	FGTRunSummary GetSummary() const;

	FGTVec3 GetPositionM() const { return Model.PositionM; }
	FGTVec3 GetVelocityMps() const { return Model.VelocityMps; }
	double GetAltitudeM() const { return Model.PositionM.Z; }
	double GetSpeedMps() const { return Model.VelocityMps.Size(); }
	/** [Gemini GEM-32] Current pilot nose heading in radians clockwise from North. */
	double GetHeadingRadians() const { return Pilot.GetHeadingRadians(); }
	/** 0..1 across the aircraft's speed range (fixed wing: slow to boost, cruise about 0.5; multirotor: hover to top speed). The clean value for the
	 *  engine sound's pitch and volume and any speed cue (2026-11-10; FGTAircraftSpec::SpeedFraction). */
	double GetSpeedFraction() const { return Spec ? Spec->SpeedFraction(GetSpeedMps()) : 0.0; }
	/** Boost energy, lockout and whether boost is applied this tick (HUD bar, camera feel, engine sound). */
	FGTBoostState GetBoost() const
	{
		FGTBoostState B;
		B.bEnabled = Boost.IsEnabled() && Spec && (Spec->IsFixedWing() || Spec->HasMultirotorBoost());
		B.Energy = Boost.Energy;
		B.bLocked = Boost.bLocked;
		B.bActive = Boost.IsActive();
		B.Intensity = Boost.Intensity;
		return B;
	}
	/** ARCADE terrain skim (Arcade/GTArcadeSkim.h): level 0..1 and what it pays now (the HUD chip shows Multiplier while IsActive). Level stays 0 unless FGTMissionSpec::bSkim. */
	const GTArcade::Skim::FState& GetSkim() const { return Skim; }
	/** ARCADE power-ups (Arcade/GTArcadePowerUps.h): which are taken, the DOUBLE timer, the last pickup (HUD toast, pickup drawing). Empty unless FGTMissionSpec::PowerUps. */
	const GTArcade::PowerUps::FTracker& GetPowerUps() const { return PowerUps; }
	const std::vector<GTArcade::PowerUps::FPickup>& GetPickups() const { return Mission.PowerUps; }
	/** 0..1 of the aircraft's peak thrust (engine load), for the engine sound. */
	double GetThrustFraction() const
	{
		const double Peak = Spec ? Spec->Params.MassKg * GT::Gravity * Spec->Params.MaxThrustToWeight : 0.0;
		return Peak > 0.0 ? GT::Clamp(Model.ThrustNewtons / Peak, 0.0, 1.0) : 0.0;
	}
	/** Radians clockwise from north of the velocity (ground track). */
	double GetTrackRadians() const;
	/** Height above ground, or false when the ground is unknown here. */
	bool GetAglM(double& OutAglM) const;
	/** Ground height at a point (false when unknown or there is no ground query). */
	bool GetGroundAtM(double East, double North, double& OutGroundM) const { return Ground && Ground->GetGroundHeightM(East, North, OutGroundM); }
	double GetDistanceToGoalM() const;
	int GetContacts() const { return Contacts; }
	double GetDistanceFlownM() const { return DistanceFlownM; }
	/** TERRAIN RUN ARCADE, longer missions (FGTMissionSpec::Checkpoints, ClockSeconds): the checkpoints passed so far (the next live one is that index), whether the goal
	 *  counts yet (always, without checkpoints), and the countdown clock: its limit so far (the start clock plus the bonuses earned), the seconds left, and the last
	 *  checkpoint's time and bonus for a "+N s" flash (-1 before the first). Without a clock (the booth) HasClock is false and the seconds left read 0. */
	int GetCheckpointCount() const { return static_cast<int>(Mission.Checkpoints.size()); }
	int GetCheckpointsPassed() const { return CheckpointsPassed; }
	bool IsGoalArmed() const { return CheckpointsPassed >= GetCheckpointCount(); }
	bool HasClock() const { return Mission.ClockSeconds > 0.0; }
	double GetClockLimitSeconds() const { return ClockLimitSeconds; }
	double GetClockRemainingSeconds() const { return HasClock() ? std::max(0.0, ClockLimitSeconds - GetElapsedSeconds()) : 0.0; }
	double GetLastCheckpointSeconds() const { return LastCheckpointSeconds; }
	double GetLastCheckpointBonusSeconds() const { return LastCheckpointBonusSeconds; }
	/** Fraction of the aircraft's turn rate currently used is not exposed; use the model's load factor instead. */
	double GetLoadFactor() const { return Model.GetLoadFactor(); }
	/** [Gemini GEM-FLIGHT] Flight telemetry getters for HUD, audio and haptics. */
	double GetAngleOfAttackDegrees() const { return GT::RadToDeg(Model.GetLastAngleOfAttack()); }
	double GetVerticalSpeedMps() const { return Model.VelocityMps.Z; }

private:
	void Finish(EGTRunOutcome InOutcome);
	void HandleContact(double GroundM);
	void HandleWallContact(const FGTWallContact& Contact);
	void UpdateCorridorCues(bool bWallContact, int ContactSide);
	void UpdateImpactWarning();
	void HandleCrash(bool bWall, int WallSide);
	FGTTrackSample MakeSample(bool bContact) const;
	FGTFlightFrame MakeFrame() const;

	FGTMissionSpec Mission;
	const FGTAircraftSpec* Spec = nullptr;
	const IGTGroundQuery* Ground = nullptr;
	const IGTFloorQuery* Floor = nullptr;
	FGTFlightModel Model;
	FGTPilot Pilot;
	FGTBoostMeter Boost;
	GTArcade::Skim::FState Skim;
	GTArcade::PowerUps::FTracker PowerUps;
	FGTTerrainAssist Assist;
	FGTAssistOutput AssistOut;
	EGTAssistMode AssistMode = EGTAssistMode::Off;
	FGTGateTracker GateTracker;
	FGTCloseHiddenTracker CloseHidden;
	FGTExposureTracker Exposure;
	FGTRadarSample Radar;
	FGTTrackRecorder Recorder;
	EPhase Phase = EPhase::Idle;
	EGTRunOutcome Outcome = EGTRunOutcome::None;
	uint64_t TickIndex = 0;
	double Accumulator = 0.0;
	int Contacts = 0;
	double DistanceFlownM = 0.0;
	int CheckpointsPassed = 0;
	double ClockLimitSeconds = 0.0;
	double LastCheckpointSeconds = -1.0;
	double LastCheckpointBonusSeconds = 0.0;
	double LastVerticalCommandMps = std::numeric_limits<double>::quiet_NaN();   // after bank scaling; slew-limited by Spec.MaxVerticalAccelMps2
	bool bContactThisTick = false;
	const FGTCorridor* Corridor = nullptr;
	FGTWallCueTracker Cues;
	FGTCorridorStats CorridorStats;
	bool bWallContactThisTick = false;
	bool bCrashThisTick = false;
	FGTImpactWarning ImpactWarning;
	FGTCrashInfo Crash;
	bool bRespawnOnCrash = false;
	bool bDowned = false;
	int CrashCount = 0;
	int WarningTicks = 0;
};
