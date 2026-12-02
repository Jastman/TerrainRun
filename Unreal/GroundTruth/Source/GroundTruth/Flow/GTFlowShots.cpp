#include "Flow/GTFlowShots.h"

#include "Flow/GTFlowSnapshot.h"
#include "GroundTruth.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

#include "Camera/PlayerCameraManager.h"
#include "Cesium3DTileset.h"
#include "Components/PrimitiveComponent.h"
#include "Components/LightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "Engine/Engine.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "PrimitiveSceneProxy.h"
#include "UObject/UObjectIterator.h"

namespace
{
	// -GTVisDump (read-only diagnostic, 2026-11-18): at each Fly shot, log every primitive that is registered, visible and has a render proxy, with its material and where it is
	// relative to the camera. Cesium tile meshes are only counted per tileset. Answers "what is drawing that amber / cyan / black thing" from the log.
	void GTFSDumpVisible(const TCHAR* Tag)
	{
		UWorld* W = GWorld;
		if (!W) { return; }
		FVector CamLoc = FVector::ZeroVector;
		if (APlayerController* PC = W->GetFirstPlayerController()) { if (PC->PlayerCameraManager) { CamLoc = PC->PlayerCameraManager->GetCameraLocation(); } }
		UE_LOG(LogGroundTruth, Display, TEXT("GTVISDUMP ==== %s cam=(%.0f,%.0f,%.0f)"), Tag, CamLoc.X, CamLoc.Y, CamLoc.Z);
		TMap<FString, int32> TileCounts;
		for (TObjectIterator<UPrimitiveComponent> It; It; ++It)
		{
			UPrimitiveComponent* C = *It;
			if (C->GetWorld() != W || !C->IsRegistered() || !C->IsVisible() || !C->SceneProxy) { continue; }
			const AActor* Owner = C->GetOwner();
			if (Owner && Owner->IsHidden()) { continue; }
			if (Owner && Owner->IsA<ACesium3DTileset>()) { TileCounts.FindOrAdd(Owner->GetName())++; continue; }
			FString Mats;
			for (int32 M = 0; M < FMath::Min(C->GetNumMaterials(), 3); ++M) { const UMaterialInterface* MI = C->GetMaterial(M); Mats += (MI ? MI->GetName() : FString(TEXT("none"))) + TEXT(" "); }
			const FBoxSphereBounds B = C->Bounds;
			UE_LOG(LogGroundTruth, Display, TEXT("GTVISDUMP prim owner=%s(%s) comp=%s class=%s mats=[%s] dist=%.0f radius=%.0f loc=(%.0f,%.0f,%.0f)"),
				Owner ? *Owner->GetName() : TEXT("-"), Owner ? *Owner->GetClass()->GetName() : TEXT("-"), *C->GetName(), *C->GetClass()->GetName(), *Mats,
				FVector::Dist(B.Origin, CamLoc), B.SphereRadius, B.Origin.X, B.Origin.Y, B.Origin.Z);
		}
		for (const TPair<FString, int32>& P : TileCounts) { UE_LOG(LogGroundTruth, Display, TEXT("GTVISDUMP tileset %s visible tile primitives=%d"), *P.Key, P.Value); }
	}

		void GTFSLogPostProcess(const TCHAR* Who, const FPostProcessSettings& S, float Weight)
		{
			UE_LOG(LogGroundTruth, Display, TEXT("GTLOOK pp %s weight=%.2f exposure: method=%d(ov=%d) bias=%.2f(ov=%d) min=%.3f(ov=%d) max=%.3f(ov=%d) | whiteTemp=%.0f(ov=%d) tint=%.2f(ov=%d) | saturation=(%.2f,%.2f,%.2f,%.2f)(ov=%d) gain=(%.2f,%.2f,%.2f,%.2f)(ov=%d) gamma=(%.2f,%.2f,%.2f,%.2f)(ov=%d) | film slope=%.2f toe=%.2f shoulder=%.2f(ov=%d,%d,%d) | bloom=%.2f(ov=%d) vignette=%.2f(ov=%d)"),
				Who, Weight, (int32)S.AutoExposureMethod, (int32)S.bOverride_AutoExposureMethod, S.AutoExposureBias, (int32)S.bOverride_AutoExposureBias,
				S.AutoExposureMinBrightness, (int32)S.bOverride_AutoExposureMinBrightness, S.AutoExposureMaxBrightness, (int32)S.bOverride_AutoExposureMaxBrightness,
				S.WhiteTemp, (int32)S.bOverride_WhiteTemp, S.WhiteTint, (int32)S.bOverride_WhiteTint,
				S.ColorSaturation.X, S.ColorSaturation.Y, S.ColorSaturation.Z, S.ColorSaturation.W, (int32)S.bOverride_ColorSaturation,
				S.ColorGain.X, S.ColorGain.Y, S.ColorGain.Z, S.ColorGain.W, (int32)S.bOverride_ColorGain,
				S.ColorGamma.X, S.ColorGamma.Y, S.ColorGamma.Z, S.ColorGamma.W, (int32)S.bOverride_ColorGamma,
				S.FilmSlope, S.FilmToe, S.FilmShoulder, (int32)S.bOverride_FilmSlope, (int32)S.bOverride_FilmToe, (int32)S.bOverride_FilmShoulder,
				S.BloomIntensity, (int32)S.bOverride_BloomIntensity, S.VignetteIntensity, (int32)S.bOverride_VignetteIntensity);
		}

		void GTFSLogMaterialParams(const TCHAR* Tag, UMaterialInterface* MI)
		{
			if (!MI) { return; }
			const UMaterial* Base = MI->GetMaterial();
			UE_LOG(LogGroundTruth, Display, TEXT("GTLOOK mat %s %s base=%s blend=%d unlit=%d twoSided=%d"), Tag, *MI->GetName(), Base ? *Base->GetName() : TEXT("-"),
				(int32)MI->GetBlendMode(), MI->GetShadingModels().HasOnlyShadingModel(MSM_Unlit) ? 1 : 0, MI->IsTwoSided() ? 1 : 0);
			TArray<FMaterialParameterInfo> Infos;
			TArray<FGuid> Ids;
			MI->GetAllScalarParameterInfo(Infos, Ids);
			for (const FMaterialParameterInfo& Info : Infos) { float V = 0.f; if (MI->GetScalarParameterValue(Info, V)) { UE_LOG(LogGroundTruth, Display, TEXT("GTLOOK   scalar %s=%.3f"), *Info.Name.ToString(), V); } }
			Infos.Reset(); Ids.Reset();
			MI->GetAllVectorParameterInfo(Infos, Ids);
			for (const FMaterialParameterInfo& Info : Infos) { FLinearColor V; if (MI->GetVectorParameterValue(Info, V)) { UE_LOG(LogGroundTruth, Display, TEXT("GTLOOK   vector %s=(%.3f,%.3f,%.3f,%.3f)"), *Info.Name.ToString(), V.R, V.G, V.B, V.A); } }
		}

		// -GTLookDump (read-only diagnostic, 2026-11-19): post-process, lights, the Google tile material and the radar ceiling actor, at Fly shot time.
		void GTFSDumpLook(const TCHAR* Tag)
		{
			UWorld* W = GWorld;
			if (!W) { return; }
			UE_LOG(LogGroundTruth, Display, TEXT("GTLOOK ==== %s"), Tag);
			FVector CamLoc = FVector::ZeroVector;
			FRotator CamRot = FRotator::ZeroRotator;
			double CamFov = 90.0, CamAspect = 16.0 / 9.0;
			if (APlayerController* PC = W->GetFirstPlayerController())
			{
				if (PC->PlayerCameraManager)
				{
					const FMinimalViewInfo& POV = PC->PlayerCameraManager->GetCameraCacheView();
					CamLoc = POV.Location; CamRot = POV.Rotation; CamFov = POV.FOV; CamAspect = POV.AspectRatio;
					UE_LOG(LogGroundTruth, Display, TEXT("GTLOOK camera loc=(%.0f,%.0f,%.0f) rot=(%.1f,%.1f,%.1f) fov=%.1f"), CamLoc.X, CamLoc.Y, CamLoc.Z, POV.Rotation.Pitch, POV.Rotation.Yaw, POV.Rotation.Roll, POV.FOV);
					GTFSLogPostProcess(TEXT("camera"), POV.PostProcessSettings, POV.PostProcessBlendWeight);
				}
			}
			for (TObjectIterator<APostProcessVolume> It; It; ++It)
			{
				if (It->GetWorld() != W) { continue; }
				UE_LOG(LogGroundTruth, Display, TEXT("GTLOOK ppvolume %s unbound=%d enabled=%d priority=%.1f"), *It->GetName(), It->bUnbound ? 1 : 0, It->bEnabled ? 1 : 0, It->Priority);
				GTFSLogPostProcess(*It->GetName(), It->Settings, It->BlendWeight);
			}
			for (TObjectIterator<ULightComponentBase> It; It; ++It)
			{
				if (It->GetWorld() != W || !It->IsRegistered()) { continue; }
				const FLinearColor Col = It->GetLightColor();
				const ULightComponent* LC = Cast<ULightComponent>(*It);
				UE_LOG(LogGroundTruth, Display, TEXT("GTLOOK light %s/%s class=%s visible=%d intensity=%.3f color=(%.3f,%.3f,%.3f) temp=%.0f useTemp=%d"), It->GetOwner() ? *It->GetOwner()->GetName() : TEXT("-"), *It->GetName(), *It->GetClass()->GetName(),
					It->IsVisible() ? 1 : 0, It->Intensity, Col.R, Col.G, Col.B, LC ? LC->Temperature : 0.f, (LC && LC->bUseTemperature) ? 1 : 0);
			}
			bool bTileLogged = false;
			for (TObjectIterator<UPrimitiveComponent> It; It; ++It)
			{
				UPrimitiveComponent* C = *It;
				if (C->GetWorld() != W || !C->IsRegistered()) { continue; }
				const AActor* Owner = C->GetOwner();
				if (Owner && Owner->IsA<ACesium3DTileset>())
				{
					if (bTileLogged || !C->IsVisible() || !C->SceneProxy) { continue; }
					bTileLogged = true;
					UE_LOG(LogGroundTruth, Display, TEXT("GTLOOK tile sample owner=%s comp=%s class=%s materials=%d"), *Owner->GetName(), *C->GetName(), *C->GetClass()->GetName(), C->GetNumMaterials());
					if (FObjectProperty* MatProp = FindFProperty<FObjectProperty>(Owner->GetClass(), TEXT("Material")))
					{
						const UObject* Set = MatProp->GetObjectPropertyValue_InContainer(Owner);
						UE_LOG(LogGroundTruth, Display, TEXT("GTLOOK tileset Material property=%s"), Set ? *Set->GetPathName() : TEXT("(none, plugin default)"));
					}
					for (int32 M = 0; M < FMath::Min(C->GetNumMaterials(), 2); ++M) { GTFSLogMaterialParams(TEXT("tile"), C->GetMaterial(M)); }
					continue;
				}
				UMaterialInterface* M0 = C->GetNumMaterials() > 0 ? C->GetMaterial(0) : nullptr;
				if (!M0 || !M0->GetName().Contains(TEXT("FloorGreybox"))) { continue; }
				const FBoxSphereBounds B = C->Bounds;
				const FVector Ext = B.BoxExtent;
				UE_LOG(LogGroundTruth, Display, TEXT("GTLOOK ceiling owner=%s comp=%s visible=%d ownerHidden=%d hiddenInGame=%d renderInMainPass=%d proxy=%d sortPriority=%d sortOffset=%.1f bounds origin=(%.0f,%.0f,%.0f) extent=(%.0f,%.0f,%.0f) cam-dZ=%.0f camInsideXY=%d"),
					Owner ? *Owner->GetName() : TEXT("-"), *C->GetName(), C->IsVisible() ? 1 : 0, (Owner && Owner->IsHidden()) ? 1 : 0, C->bHiddenInGame ? 1 : 0, C->bRenderInMainPass ? 1 : 0, C->SceneProxy ? 1 : 0,
					(int32)C->TranslucencySortPriority, C->TranslucencySortDistanceOffset, B.Origin.X, B.Origin.Y, B.Origin.Z, Ext.X, Ext.Y, Ext.Z, CamLoc.Z - B.Origin.Z,
					(FMath::Abs(CamLoc.X - B.Origin.X) < Ext.X && FMath::Abs(CamLoc.Y - B.Origin.Y) < Ext.Y) ? 1 : 0);
				GTFSLogMaterialParams(TEXT("ceiling"), M0);
				// where the ceiling surface is relative to the view: vertices through the camera frustum (read-only; needs CPU copy of the vertex buffer, logs if absent)
				if (const UStaticMeshComponent* SMC = Cast<UStaticMeshComponent>(C))
				{
					const FStaticMeshRenderData* RD = SMC->GetStaticMesh() ? SMC->GetStaticMesh()->GetRenderData() : nullptr;
					if (!RD || RD->LODResources.Num() == 0 || RD->LODResources[0].VertexBuffers.PositionVertexBuffer.GetNumVertices() == 0) { UE_LOG(LogGroundTruth, Display, TEXT("GTLOOK ceiling geometry: no CPU vertex data")); }
					else
					{
						const FPositionVertexBuffer& PB = RD->LODResources[0].VertexBuffers.PositionVertexBuffer;
						const FTransform Xf = SMC->GetComponentTransform();
						const FRotationMatrix CamM(CamRot);
						const FVector Fwd = CamM.GetUnitAxis(EAxis::X), Rgt = CamM.GetUnitAxis(EAxis::Y), Up = CamM.GetUnitAxis(EAxis::Z);
						const double TanH = FMath::Tan(FMath::DegreesToRadians(CamFov * 0.5)), TanV = TanH / FMath::Max(CamAspect, 0.5);
						int32 InView = 0, Near = 0; double NearZSum = 0, ZMin = 1e18, ZMax = -1e18, InViewZMin = 1e18, InViewZMax = -1e18, InViewDMin = 1e18, InViewDMax = 0, NearZMin = 1e18, NearZMax = -1e18;
						for (uint32 V = 0; V < PB.GetNumVertices(); ++V)
						{
							const FVector P = Xf.TransformPosition(FVector(PB.VertexPosition(V)));
							ZMin = FMath::Min(ZMin, P.Z); ZMax = FMath::Max(ZMax, P.Z);
							const FVector D = P - CamLoc;
							if (FVector2D(D.X, D.Y).Size() < 15000.0) { ++Near; NearZSum += P.Z; NearZMin = FMath::Min(NearZMin, P.Z); NearZMax = FMath::Max(NearZMax, P.Z); }
							const double Xc = FVector::DotProduct(D, Fwd);
							if (Xc > 100.0 && FMath::Abs(FVector::DotProduct(D, Rgt)) < Xc * TanH && FMath::Abs(FVector::DotProduct(D, Up)) < Xc * TanV)
							{ ++InView; InViewZMin = FMath::Min(InViewZMin, P.Z); InViewZMax = FMath::Max(InViewZMax, P.Z); InViewDMin = FMath::Min(InViewDMin, D.Size()); InViewDMax = FMath::Max(InViewDMax, D.Size()); }
						}
						UE_LOG(LogGroundTruth, Display, TEXT("GTLOOK ceiling geometry: vertices=%u z=[%.0f..%.0f] | within 150 m of camera XY: n=%d z mean=%.0f min=%.0f max=%.0f (camera z=%.0f) | inside view frustum: n=%d z=[%.0f..%.0f] dist=[%.0f..%.0f]"),
							PB.GetNumVertices(), ZMin, ZMax, Near, Near ? NearZSum / Near : 0.0, NearZMin, NearZMax, CamLoc.Z, InView, InViewZMin, InViewZMax, InViewDMin, InViewDMax);
					}
				}
			}
		}
}

namespace
{
	FString GTFSJsonString(const FString& In)
	{
		FString Out = In;
		Out.ReplaceInline(TEXT("\\"), TEXT("\\\\"));
		Out.ReplaceInline(TEXT("\""), TEXT("\\\""));
		return TEXT("\"") + Out + TEXT("\"");
	}
}

void FGTFlowShots::Begin()
{
	Stamp = FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"));
	OutputDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), TEXT("FlowShots"), Stamp));
	IFileManager::Get().MakeDirectory(*OutputDir, true);
	Planner = FGTFlowShotPlanner();
	FParse::Value(FCommandLine::Get(), TEXT("GTShotEvery="), Planner.FlyEverySeconds);
	FParse::Value(FCommandLine::Get(), TEXT("GTDropShotEvery="), Planner.DropEverySeconds);   // capture only: periodic Drop (dive) shots, off by default
	FParse::Value(FCommandLine::Get(), TEXT("GTBriefShotEvery="), Planner.BriefEverySeconds);   // capture only: periodic Brief shots (off by default)   // capture only: periodic Fly shots (off by default)
	Counter = 0;
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW shots: pictures go to %s"), *OutputDir);
}

void FGTFlowShots::LogState(const TCHAR* StateName, uint32 Serial, double ElapsedSeconds)
{
	FStateLog Log;
	Log.State = StateName;
	Log.Serial = Serial;
	Log.Elapsed = ElapsedSeconds;
	States.Add(Log);
}

bool FGTFlowShots::IsIdle() const
{
	return Queue.IsEmpty() && !Planner.HasPending() && !bInFlight && !FScreenshotRequest::IsScreenshotRequested();
}

void FGTFlowShots::Update(double RealDt, const FGTFlowSnapshot& Snapshot, double FlyProgress, const FString& MissionId, const FString& AircraftId)
{
	Mission = MissionId;
	Aircraft = AircraftId;
	if (!Snapshot.ShortCode.empty()) { SessionCode = UTF8_TO_TCHAR(Snapshot.ShortCode.c_str()); }
	for (const FGTShotOrder& Order : Planner.Update(RealDt, Snapshot.State, Snapshot.StateSerial, Snapshot.StateSeconds, FlyProgress, Snapshot.Mission.Lens))
	{
		FEntry Entry;
		Entry.Name = UTF8_TO_TCHAR(Order.Name.c_str());
		Entry.State = UTF8_TO_TCHAR(GTFlowStateName(Order.State));
		Entry.Serial = Order.Serial;
		Entry.StateSeconds = Snapshot.StateSeconds;
		Entry.FlightClock = Snapshot.Live.ClockSeconds;
		Entry.Utc = FDateTime::UtcNow().ToString();
		Queue.Add(TPair<FGTShotOrder, FEntry>(Order, Entry));
	}
	// One request at a time; wait until the previous picture has been taken, and at least MinGapSeconds after it was requested: the request
	// flag clears before the render thread has finished reading the frame back, and a second request on the very next frame crashed the Metal
	// readback (2026-11-10, two shots one frame apart: the scripted pilot's and the planner's).
	SinceLastRequest += RealDt > 0.0 ? RealDt : 0.0;
	if (bInFlight && !FScreenshotRequest::IsScreenshotRequested() && SinceLastRequest >= MinGapSeconds) { bInFlight = false; }
	if (!bInFlight && !Queue.IsEmpty() && !FScreenshotRequest::IsScreenshotRequested())
	{
		TPair<FGTShotOrder, FEntry> Next = Queue[0];
		Queue.RemoveAt(0);
		++Counter;
		Next.Value.File = FString::Printf(TEXT("%02d_%s.png"), Counter, *Next.Value.Name);
		const FString Path = FPaths::Combine(OutputDir, Next.Value.File);
		FScreenshotRequest::RequestScreenshot(Path, true, false);
		if (FParse::Param(FCommandLine::Get(), TEXT("GTVisDump")) && Next.Value.State == TEXT("Fly")) { GTFSDumpVisible(*Next.Value.Name); }
			if (FParse::Param(FCommandLine::Get(), TEXT("GTLookDump")) && Next.Value.State == TEXT("Fly")) { GTFSDumpLook(*Next.Value.Name); }
		bInFlight = true;
		SinceLastRequest = 0.0;
		Written.Add(Next.Value);
		WriteManifest(false, FString());
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW shot %02d requested: %s (state %s, serial %u, mission %s)"), Counter, *Path, *Next.Value.State, Next.Value.Serial, *Mission);
	}
}

void FGTFlowShots::RequestNamed(const FString& Name, const FGTFlowSnapshot& Snapshot)
{
	FGTShotOrder Order;
	Order.Name = TCHAR_TO_UTF8(*Name);
	Order.State = Snapshot.State;
	Order.Serial = Snapshot.StateSerial;
	FEntry Entry;
	Entry.Name = Name;
	Entry.State = UTF8_TO_TCHAR(GTFlowStateName(Snapshot.State));
	Entry.Serial = Snapshot.StateSerial;
	Entry.StateSeconds = Snapshot.StateSeconds;
	Entry.FlightClock = Snapshot.Live.ClockSeconds;
	Entry.Utc = FDateTime::UtcNow().ToString();
	Queue.Add(TPair<FGTShotOrder, FEntry>(Order, Entry));
}

void FGTFlowShots::Finish(bool bCompleted, const FString& Note)
{
	WriteManifest(bCompleted, Note);
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW shots: %d pictures in %s (%s)"), Written.Num(), *OutputDir, bCompleted ? TEXT("loop completed") : TEXT("stopped early"));
}

void FGTFlowShots::WriteManifest(bool bCompleted, const FString& Note) const
{
	FString Json = TEXT("{\n");
	Json += FString::Printf(TEXT("  \"schema\": \"groundtruth.flow_shots/1\",\n  \"stamp\": %s,\n  \"mission_id\": %s,\n  \"aircraft_id\": %s,\n  \"session_code\": %s,\n  \"completed\": %s,\n  \"note\": %s,\n"),
		*GTFSJsonString(Stamp), *GTFSJsonString(Mission), *GTFSJsonString(Aircraft), *GTFSJsonString(SessionCode), bCompleted ? TEXT("true") : TEXT("false"), *GTFSJsonString(Note));
	Json += TEXT("  \"shots\": [\n");
	for (int32 I = 0; I < Written.Num(); ++I)
	{
		const FEntry& E = Written[I];
		Json += FString::Printf(TEXT("    {\"file\": %s, \"name\": %s, \"state\": %s, \"state_serial\": %u, \"state_seconds\": %.2f, \"flight_clock\": %.2f, \"utc\": %s}%s\n"),
			*GTFSJsonString(E.File), *GTFSJsonString(E.Name), *GTFSJsonString(E.State), E.Serial, E.StateSeconds, E.FlightClock, *GTFSJsonString(E.Utc), I + 1 < Written.Num() ? TEXT(",") : TEXT(""));
	}
	Json += TEXT("  ],\n  \"state_log\": [\n");
	for (int32 I = 0; I < States.Num(); ++I)
	{
		Json += FString::Printf(TEXT("    {\"state\": %s, \"serial\": %u, \"elapsed_s\": %.2f}%s\n"), *GTFSJsonString(States[I].State), States[I].Serial, States[I].Elapsed, I + 1 < States.Num() ? TEXT(",") : TEXT(""));
	}
	Json += TEXT("  ]\n}\n");
	FFileHelper::SaveStringToFile(Json, *FPaths::Combine(OutputDir, TEXT("manifest.json")));
}
