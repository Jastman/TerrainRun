#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"

#include "Cameras/GTChaseCamera.h"
#include "Flight/GTFlightRun.h"
#include "Flow/GTGreyboxFlow.h"
#include "Flow/GTInputLayer.h"
#include "Flow/GTPlayerSettings.h"
#include "Greybox/GTGeoMapper.h"
#include "Look/GTGlobeMath.h"
#include "Flight/GTWallAssist.h"
#include "Greybox/GTGreyboxMission.h"
#include "Greybox/GTFreeFlyObstacles.h"
#include "Greybox/GTGreyboxSettings.h"
#include "Look/GTBoostLook.h"
#include "Arcade/GTArcadeHypersonic.h"
#include "Camera/CameraComponent.h"   // SetSplitAspect below touches Camera->bConstrainAspectRatio inline

#include "GTGreyboxPawn.generated.h"

class AGTGateRingsActor;
class UGTAircraftVisualComponent;
class UGTHypersonicFxComponent;
class UGTCueMeshComponent;
class UCameraComponent;
class UStaticMeshComponent;
class USceneComponent;

/**
 * Gate 1 greybox: a thin Unreal shell around the pure flight core (FGTFlightRun). It loads one mission from
 * Config/missions.json (its floor and ground rasters become the core's ground and floor queries, so nothing here ever
 * touches Cesium or Google geometry for flight), runs the core at its own fixed 120 Hz step, converts the core's local ENU
 * metres to Unreal world space through the level's ACesiumGeoreference, draws a stand-in aircraft built from engine
 * basic shapes, and drives a chase camera. The HUD (AGTGreyboxHUD) reads its state.
 *
 * Input is polled from the player controller: gamepad first, keyboard as fallback. All aircraft behaviour is fictional and
 * illustrative; the synthetic radar floor is illustrative and is not a real radar.
 */
UCLASS()
class GROUNDTRUTH_API AGTGreyboxPawn : public APawn
{
	GENERATED_BODY()

public:
	AGTGreyboxPawn();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

	/** Loads the mission for this aircraft (or MissionId when not empty) and returns to Ready. False with GetStatusMessage() on failure. */
	bool LoadMission(const FString& AircraftName, const FString& MissionId);
	/** ARCADE Free Fly (Arcade/GTArcadeFreeFlyMission.h): flies a mission built in memory instead of one read from missions.json. Everything after the read is LoadMission's own. */
	bool LoadBuiltMission(const TSharedRef<FGTGreyboxMission>& Built);
	/** Selects an aircraft (ignored while flying). */
	void SelectAircraft(EGTAircraftId Id);

	bool HasMission() const { return Mission.IsValid(); }
	const FGTGreyboxMission* GetMission() const { return Mission.Get(); }
	const FGTFlightRun& GetRun() const { return Run; }
	EGTGreyboxPhase GetPhase() const { return Flow.GetPhase(); }
	double GetEndedSecondsRemaining() const { return Flow.GetEndedSecondsRemaining(); }
	double GetPhaseSeconds() const { return Flow.GetPhaseSeconds(); }
	const FString& GetStatusMessage() const { return StatusMessage; }
	const FString& GetMapperDescription() const { return MapperDescription; }
	const FGTPilotInput& GetHeldInput() const { return HeldInput; }
	bool IsAssistOn() const { return Settings.bAssist; }
	/** The height assist mode of the current run (Guard, Hug or Off; resolved per aircraft from gt.Flight.Assist). */
	EGTAssistMode GetAssistMode() const { return Run.GetAssistMode(); }
	/** The soft corridor wall assist: on by gt.Greybox.WallAssist, and only does anything where the mission has a corridor. */
	bool IsWallAssistOn() const { return Settings.bWallAssist && Mission.IsValid() && Mission->bHasCorridor; }
	double GetWallAssistAuthority() const { return WallAssist.GetWeight(); }
	/** Two short control hints for the current aircraft (gamepad line, keyboard line). */
	void GetControlHints(FString& OutGamepad, FString& OutKeyboard) const;

	// --- Booth loop control (AGTFlowDirector). When external, the pawn runs no flow of its own: it flies only while told to. ---
	void SetExternalFlow(bool bExternal) { bExternalFlow = bExternal; }
	/** ARCADE: the trackball's free-look gimbal (Arcade/GTArcadeCamera.h FBallLook), -1..1 each, added to the stick's look in the chase and cockpit cameras. 0, 0 = off. */
	void SetBallLook(double X, double Y) { BallLookX = X; BallLookY = Y; }
	bool IsExternalFlow() const { return bExternalFlow; }
	/** Restarts the core at the mission start and begins advancing it (the Fly state). */
	void LaunchRun();
	/** Re-arms the run at the mission start WITHOUT advancing it (Fly again after a crash: the Brief shows the start, Fly then calls LaunchRun). */
	void ResetRun();
	/** The last run ended in a crash (the aircraft is hidden and an impact effect played). */
	bool DidCrash() const { return Run.GetOutcome() == EGTRunOutcome::Crashed; }
	/** External mode: whether the core is advanced (false stops the flight clock, as in the Scan). */
	void SetFlightActive(bool bActive) { bFlightActive = bActive; }
	bool IsFlightActive() const { return bFlightActive; }
	/** ARCADE Versus Battle: which cabinet side steers this aircraft (0 = P1, 1 = P2; -1, the default, either side). */
	void SetArcadePlayer(int Player) { FlightMapper.ArcadePlayer = Player; }
	/** ARCADE Versus lives (Arcade/GTArcadeVersus.h): a crash freezes the aircraft (the run goes on) instead of ending the run; VersusRespawn puts it back on the route, blinking. */
	void SetRespawnOnCrash(bool bOn) { Run.SetRespawnOnCrash(bOn); }
	void VersusRespawn(const FGTVec3& Pos, const FGTVec3& Forward, double SpeedMps);
	void VersusEnd(EGTRunOutcome Outcome) { Run.SetRespawnOnCrash(false); Run.ForceEnd(Outcome); }
	void SetBlinkHidden(bool bOff) { if (bBlinkHidden != bOff) { bBlinkHidden = bOff; ApplyAircraftVisibility(); } }
	bool bBlinkHidden = false;
	/** ARCADE Versus results: pilot 1 won, so the aircraft stays drawn (no crash effect) while the win camera orbits it. */
	void SetVersusWinner(bool bWon);
	bool IsVersusWinner() const { return bVersusWinner; }
	bool bVersusWinner = false;
	/** ARCADE Versus split screen: this camera fills a view of this width over height (0 = the normal 16:9 constrained view); the field of view is converted to keep the vertical one. */
	void SetSplitAspect(double Aspect) { SplitAspect = Aspect; if (Camera) { Camera->bConstrainAspectRatio = Aspect <= 0.0; } }
	double SplitAspect = 0.0;
	/** Places the camera from a cinematic pose (flight-core ENU frame) instead of the chase camera; null returns to the chase camera. */
	void SetCinematicPose(const FGTChaseCameraPose* Pose);
	void SetAircraftVisible(bool bVisible);
	/** The longest side of the aircraft model, metres (ARCADE ghost intro framing). */
	double GetAircraftSizeM() const;
	/** [Gemini GEM-35] First-person / third-person camera view toggle (PadY / KeyV during Fly & Launch). */
	void SetFirstPerson(bool bEnable);
	void ToggleFirstPerson();
	bool IsFirstPerson() const { return bFirstPerson; }
	void SetFpvAllowsHide(bool bAllows);
	const FGTChaseCameraPose& GetActiveFlightPose() const { return bFirstPerson ? FpvPose : ChasePose; }
	/** Hides or shows the finale marker at the relay (the flow hides it once the Scan of a real-building target starts). Survives a gate-ring rebuild. */
	void SetFinaleSuppressed(bool bSuppressed);
	/** A scripted pilot (the autopilot) flies the run instead of the player; null returns to the player. Must outlive its use. */
	void SetInputSource(IGTInputSource* Source) { ScriptedInput = Source; }
	const FGTGeoMapper& GetMapper() const { return Mapper; }
	AGTGateRingsActor* GetGateRings() const { return GateRings; }
	/** ARCADE Versus: the race is cut to its first Max gates (0 = the whole course); rings, run and every later run of this mission follow. */
	void SetVersusGateLimit(int32 Max);
	const IGTGroundQuery* GetGroundQuery() const { return GroundQuery.Get(); }
	/** ARCADE Free Fly: the aircraft cannot pass through the real terrain (Cesium World Terrain) or the buildings (OSM Buildings): a swept check each frame ends the run in a CRASH
	 *  (Arcade/GTArcadeFreeFlyCollision.h, Greybox/GTFreeFlyObstacles.h). Off outside a free flight. */
	void SetFreeFlyCollision(bool bOn, bool bBuildings);
	bool HasFreeFlyCollision() const { return FreeFlyObstacles.IsValid() && FreeFlyObstacles->IsEnabled(); }
	TOptional<float> FreeFlyCopterSpawnLoadProgress() const;
	bool ResolveFreeFlyCopterStart(double FallbackHeightM);
	const IGTFloorQuery* GetFloorQuery() const { return FloorQuery.Get(); }
	const FGTChaseCameraPose& GetLastCameraPose() const { return LastCameraPose; }
	/** Where the stateful chase camera is now, whether or not a cinematic pose is being shown (the LAUNCH beat blends to it). */
	const FGTChaseCameraPose& GetChasePose() const { return ChasePose; }
	/** The view camera (the globe scene drives its exposure) and its height above the ellipsoid in metres. */
	UCameraComponent* GetCameraComponent() const { return Camera; }
	/** Boost energy and whether boost is applied now (2026-11-28): for the HUD, the engine sound and anything else that reacts to boosting. */
	FGTBoostState GetBoost() const { return Run.GetBoost(); }
	/** 0..1, the smoothed boost look amount (eases in and out; FGTBoostLook). */
	float GetBoostLookAmount() const { return BoostLook.Amount; }
	/** ANTIPODE hypersonic look (2026-12-08, Arcade/GTArcadeHypersonic.h): the smoothed intensities and one-shot counters the engine sound reads. Inactive for other aircraft. */
	const GTArcade::FHyperOutput& GetHyper() const { return HyperDriver.Get(); }
	/** Height above the sphere (the Earth's centre sits at (0, 0, -R) in the mission frame). The old tangent-plane value (pose Z) went negative once the Choose view
	 *  spun to a far-side city, which read as "on the ground" to the globe scene and filled the screen with fog and sky. Across a 10 km map the two differ by under 10 m. */
	double GetCameraAltitudeM() const
	{
		const FGTVec3& P = LastCameraPose.PositionM;
		const double Zc = P.Z + GTGlobe::kEarthRadiusM;
		return std::sqrt(P.X * P.X + P.Y * P.Y + Zc * Zc) - GTGlobe::kEarthRadiusM + Mapper.GetHeightOffsetM();
	}
	/** Hook points for the engine sound and speed cues (2026-11-10): 0..1 across the aircraft's speed range (fixed wing: slow 0, cruise about 0.5,
	 *  boost 1), the throttle the pilot asks for (-1 slow .. +1 boost, 0 cruise; multirotor: climb), and 0..1 of peak thrust (engine load). */
	double GetSpeedFraction() const { return Run.GetSpeedFraction(); }
	double GetThrottleInput() const { return HeldInput.Forward; }
	double GetThrustFraction() const { return Run.GetThrustFraction(); }

private:
	void BuildStandIn();
	void ApplyStandIn(EGTAircraftId Id);
	void TintStandIn();
	/** The second half of LoadMission and LoadBuiltMission: binds the queries, the mapper, the look, the model and the run to the mission just set. */
	void AdoptMission();
	/** Starts the core at the mission start (time zero). Does not advance it. */
	void PrepareRun();
	void SampleInput(const APlayerController* Controller, float DeltaSeconds, bool bFixedWing);
	/** Spawns the impact effect once when the run has just ended in a crash and hides the aircraft. */
	void CheckCrash();
	void UpdateVisuals(float DeltaSeconds);
	void ApplyAircraftVisibility();

	UPROPERTY(VisibleAnywhere, Category = "Greybox")
	TObjectPtr<USceneComponent> Root;
	UPROPERTY(VisibleAnywhere, Category = "Greybox")
	TObjectPtr<UCameraComponent> Camera;
	/** Stand-in aircraft parts (engine basic shapes): 0 body or fuselage, 1 to 3 wing, tail plane and fin or hex arms, 4 nose marker, 5 to 10 rotor discs. */
	UPROPERTY(VisibleAnywhere, Category = "Greybox")
	TArray<TObjectPtr<UStaticMeshComponent>> Parts;
	/** The authored aircraft model (gt-assets, Aircraft/GTAircraftVisual.h); when it is active the stand-in parts are hidden. */
	UPROPERTY(VisibleAnywhere, Category = "Greybox")
	TObjectPtr<UGTAircraftVisualComponent> AircraftVisual;
	/** First-person props (2026-11-30): copies of the multirotor's two front rotors fixed to the camera, so in first person their inner tips show
	 *  at the left and right screen edges whatever the (gimbal-levelled) camera does. They turn with the real rotors. None on a fixed wing. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> FpvProps;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UGTCueMeshComponent>> FpvBlur;
	struct FFpvProp { int32 Rotor = 0; float Side = 1.0f; double RadiusCm = 20.0; FQuat Basis = FQuat::Identity; FVector CentreCm = FVector::ZeroVector; };   // CentreCm: the blade disc centre in the copy frame (scaled), the mesh pivot is not at the blades
	TArray<FFpvProp> FpvPropInfo;
	void BuildFpvProps();
	void UpdateFpvProps();
	/** Gate rings (only when the mission has gates and gt.Flight.Gates and gt.Flight.GateRings are on). */
	UPROPERTY(Transient)
	TObjectPtr<AGTGateRingsActor> GateRings;
	void RebuildGateRings();
	bool bFinaleSuppressed = false;
	int32 VersusGateLimit = 0;
	/** Hides the map's baked greybox marker actors in game (route dots, start sphere, ...) unless gt.Flight.Markers is 1. */
	void HideBakedMarkers();

	TSharedPtr<FGTGreyboxMission> Mission;
	TUniquePtr<FGTGridGroundQuery> GroundQuery;
	TUniquePtr<FGTGridFloorQuery> FloorQuery;
	TUniquePtr<FGTFreeFlyObstacles> FreeFlyObstacles;
	/** One frame's swept check from FrameStart to where the run is now (no-op without the collision layers or outside a free flight). */
	void CheckFreeFlyCollision(const FGTVec3& FrameStart);
	FGTFlightRun Run;
	/** The soft wall assist (a no-op without a corridor) and the stick state it wraps. */
	FGTWallAssist WallAssist;
	FGTHeldInputSource HeldSource;
	FGTGreyboxFlow Flow;
	FGTChaseCamera ChaseCamera;
	FGTBoostLook BoostLook;
	GTArcade::FHyperDriver HyperDriver;
	UPROPERTY(Transient)
	TObjectPtr<UGTHypersonicFxComponent> HyperFx;
	FGTGeoMapper Mapper;
	FGTGreyboxSettings Settings;
	FGTPilotInput HeldInput;
	/** Gamepad and keyboard to stick axes (the input layer). */
	FGTFlightInputMapper FlightMapper;
	float InputLogSeconds = 0.0f;
	uint32 RunCounter = 0;
	IGTInputSource* ScriptedInput = nullptr;
	bool bExternalFlow = false;
	double BallLookX = 0.0, BallLookY = 0.0;
	bool bFlightActive = false;
	bool bCrashFxSpawned = false;
	bool bHasCinematicPose = false;
	bool bFirstPerson = false;
	bool bFlowAircraftVisible = true;
	bool bFpvAllowsHide = true;
	/** Last frame's model rotation, for the body rates that move the control surfaces (2026-11-28). */
	FQuat LastVisualRotation = FQuat::Identity;
	bool bHaveLastVisualRotation = false;
	FGTChaseCameraPose CinematicPose;
	FGTChaseCameraPose LastCameraPose;
	FGTChaseCameraPose ChasePose;
	FGTChaseCameraPose FpvPose;
	FString StatusMessage;
	FString MapperDescription;
};
