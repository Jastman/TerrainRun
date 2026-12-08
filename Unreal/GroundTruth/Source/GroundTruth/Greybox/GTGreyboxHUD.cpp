#include "Greybox/GTGreyboxHUD.h"

#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Flow/GTFlowDirector.h"
#include "Flow/GTGreyboxGameMode.h"
#include "Greybox/GTGreyboxPawn.h"
#include "Greybox/GTGreyboxSettings.h"
#include "UI/GTUISubsystem.h"

namespace
{
	const FLinearColor GTGBHiddenColor(0.25f, 0.95f, 0.80f);
	const FLinearColor GTGBSeenColor(1.0f, 0.25f, 0.20f);
	const FLinearColor GTGBWarnColor(1.0f, 0.75f, 0.2f);
	const FLinearColor GTGBTextColor(0.92f, 0.95f, 1.0f);
	const FLinearColor GTGBDimColor(0.62f, 0.68f, 0.76f);
	const FLinearColor GTGBPanelColor(0.02f, 0.03f, 0.05f, 0.62f);

	/** Half range of the margin gauge in metres: a multirotor in a canyon needs a finer scale than the jet in a valley. */
	float GTGBGaugeRangeM(EGTAircraftId Id)
	{
		switch (Id)
		{
		case EGTAircraftId::Lantern:
		case EGTAircraftId::Wren:
		case EGTAircraftId::Moth: return 40.0f;
		case EGTAircraftId::Nightjar:
		case EGTAircraftId::Halcyon: return 300.0f;
		default: return 100.0f;
		}
	}
}

void AGTGreyboxHUD::DrawLabel(const FString& Text, float X, float Y, const FLinearColor& Color, float Scale, bool bCentered)
{
	UFont* Font = GEngine ? GEngine->GetLargeFont() : nullptr;
	float W = 0.0f, H = 0.0f;
	if (bCentered)
	{
		GetTextSize(Text, W, H, Font, Scale * Unit);
		X -= 0.5f * W;
	}
	DrawText(Text, Color, X, Y, Font, Scale * Unit, false);
}

void AGTGreyboxHUD::DrawBar(float X, float Y, float Width, float Height, float Fraction, const FLinearColor& Fill)
{
	DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0.55f), X, Y, Width, Height);
	const float Clamped = FMath::Clamp(Fraction, 0.0f, 1.0f);
	if (Clamped > 0.0f)
	{
		DrawRect(Fill, X + 2.0f * Unit, Y + 2.0f * Unit, (Width - 4.0f * Unit) * Clamped, Height - 4.0f * Unit);
	}
}

void AGTGreyboxHUD::DrawHUD()
{
	Super::DrawHUD();
	if (!Canvas || !GTGreyboxReadSettings().bHud) { return; }
	ScreenW = Canvas->SizeX;
	ScreenH = Canvas->SizeY;
	Unit = FMath::Max(ScreenH / 1080.0f, 0.5f);

	const AGTGreyboxPawn* Pawn = Cast<AGTGreyboxPawn>(GetOwningPawn());
	// With the booth loop running, the director's snapshot decides what is drawn (the real UI reads the same snapshot).
	if (const AGTGreyboxGameMode* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AGTGreyboxGameMode>() : nullptr)
	{
		if (const AGTFlowDirector* Director = Mode->GetFlowDirector())
		{
			// The real UI (WS6) draws the same snapshot: never draw two HUDs, unless gt.Flow.OverlayDebug asks for the overlay as well.
			const FGTGreyboxSettings Settings = GTGreyboxReadSettings();
			const UGTUISubsystem* Ui = GetWorld()->GetSubsystem<UGTUISubsystem>();
			const bool bRealUiShowing = Ui && Ui->IsUIShowing();
			if ((Settings.bFlowOverlay && !bRealUiShowing) || Settings.bOverlayDebug) { DrawFlowOverlay(Director->GetSnapshot(), Pawn); }
			return;
		}
	}
	if (!Pawn)
	{
		DrawLabel(TEXT("GROUND TRUTH greybox: waiting for the aircraft pawn (game mode GTGreyboxGameMode)"), ScreenW * 0.5f, ScreenH * 0.45f, GTGBWarnColor, 0.6f, true);
		return;
	}
	if (!Pawn->HasMission())
	{
		DrawLabel(TEXT("GROUND TRUTH greybox: no mission loaded"), ScreenW * 0.5f, ScreenH * 0.40f, GTGBSeenColor, 0.8f, true);
		DrawLabel(Pawn->GetStatusMessage(), ScreenW * 0.5f, ScreenH * 0.40f + 44.0f * Unit, GTGBTextColor, 0.5f, true);
		DrawLabel(TEXT("1 LANTERN   2 PETREL   3 HALCYON"), ScreenW * 0.5f, ScreenH * 0.40f + 90.0f * Unit, GTGBDimColor, 0.5f, true);
		return;
	}
	switch (Pawn->GetPhase())
	{
	case EGTGreyboxPhase::Ready: DrawReady(*Pawn); break;
	case EGTGreyboxPhase::Flying: DrawFlying(*Pawn); break;
	case EGTGreyboxPhase::Ended: DrawFlying(*Pawn); DrawEnded(*Pawn); break;
	}
	DrawFooter(*Pawn);
}

void AGTGreyboxHUD::DrawFlying(const AGTGreyboxPawn& Pawn)
{
	const FGTFlightRun& Run = Pawn.GetRun();
	const FGTGreyboxMission* Mission = Pawn.GetMission();
	if (!Mission) { return; }
	const FGTRadarSample& Radar = Run.GetRadar();
	const FGTExposureTracker& Exposure = Run.GetExposure();
	const EGTAircraftId Aircraft = Mission->Spec.Aircraft;

	// Left block: aircraft state.
	const float X = 48.0f * Unit;
	float Y = 44.0f * Unit;
	const float Line = 40.0f * Unit;
	DrawRect(GTGBPanelColor, X - 16.0f * Unit, Y - 12.0f * Unit, 410.0f * Unit, 252.0f * Unit);
	DrawLabel(FString::Printf(TEXT("%s"), UTF8_TO_TCHAR(GTAircraftName(Aircraft))), X, Y, GTGBTextColor, 0.75f);
	Y += Line;
	DrawLabel(FString::Printf(TEXT("SPEED   %.0f m/s"), Run.GetSpeedMps()), X, Y, GTGBTextColor, 0.6f);
	Y += Line * 0.8f;
	double Agl = 0.0;
	const bool bAgl = Run.GetAglM(Agl);
	DrawLabel(bAgl ? FString::Printf(TEXT("ABOVE GROUND   %.0f m"), Agl) : FString(TEXT("ABOVE GROUND   --")), X, Y, GTGBTextColor, 0.6f);
	Y += Line * 0.8f;
	DrawLabel(FString::Printf(TEXT("ALTITUDE   %.0f m"), Run.GetAltitudeM()), X, Y, GTGBDimColor, 0.5f);
	Y += Line * 0.7f;
	DrawLabel(FString::Printf(TEXT("TO GOAL   %.0f m"), Run.GetDistanceToGoalM()), X, Y, GTGBDimColor, 0.5f);
	Y += Line * 0.7f;
	DrawLabel(Pawn.IsAssistOn() ? TEXT("TERRAIN ASSIST ON") : TEXT("TERRAIN ASSIST OFF"), X, Y, GTGBDimColor, 0.4f);

	// Top right: clock.
	DrawLabel(FString::Printf(TEXT("TIME  %.1f s   (par %.0f s)"), Run.GetElapsedSeconds(), Mission->Spec.ParSeconds), ScreenW - 48.0f * Unit - 520.0f * Unit, 44.0f * Unit, GTGBTextColor, 0.6f);
	if (Run.GetContacts() > 0)
	{
		DrawLabel(FString::Printf(TEXT("GROUND CONTACTS  %d"), Run.GetContacts()), ScreenW - 48.0f * Unit - 520.0f * Unit, 84.0f * Unit, GTGBWarnColor, 0.5f);
	}

	// Wall proximity (developer view; the real cue is the UI's): only where the mission has a corridor and a wall is near.
	if (Run.GetCorridor() && Run.GetCorridor()->IsValid())
	{
		const FGTWallCueState& Cues = Run.GetWallCues();
		const FGTCorridorStats& Stats = Run.GetCorridorStats();
		if (Cues.bValid && Cues.Worst != EGTWallCue::None)
		{
			const bool bLeft = static_cast<int>(Cues.Left) >= static_cast<int>(Cues.Right);
			const double Seconds = bLeft ? Cues.LeftSeconds : Cues.RightSeconds;
			DrawLabel(FString::Printf(TEXT("WALL %s  %s  %.1f s"), UTF8_TO_TCHAR(GTWallCueName(Cues.Worst)), bLeft ? TEXT("LEFT") : TEXT("RIGHT"), Seconds),
				ScreenW - 48.0f * Unit - 520.0f * Unit, 124.0f * Unit, GTGBWarnColor, 0.5f);
		}
		DrawLabel(FString::Printf(TEXT("WALL near misses %d  contacts %d  close-hidden %d pts%s"), Stats.NearMisses, Stats.WallContacts, Stats.ClosePoints, Pawn.IsWallAssistOn() ? TEXT("  (assist)") : TEXT("")),
			ScreenW - 48.0f * Unit - 520.0f * Unit, 160.0f * Unit, GTGBDimColor, 0.4f);
	}

	// Bottom centre: the radar margin gauge. HiddenMarginM is positive while hidden.
	const float CenterX = ScreenW * 0.5f;
	const float GaugeY = ScreenH - 300.0f * Unit;
	const float GaugeW = 760.0f * Unit;
	FLinearColor StateColor = GTGBDimColor;
	FString StateText = TEXT("NO FLOOR DATA");
	if (Radar.bFloorKnown)
	{
		StateColor = Radar.bSeen ? GTGBSeenColor : GTGBHiddenColor;
		StateText = FString::Printf(TEXT("%s  %+.0f m"), Radar.bSeen ? TEXT("SEEN") : TEXT("HIDDEN"), Radar.HiddenMarginM);
	}
	DrawRect(GTGBPanelColor, CenterX - GaugeW * 0.5f - 24.0f * Unit, GaugeY - 20.0f * Unit, GaugeW + 48.0f * Unit, 236.0f * Unit);
	DrawLabel(StateText, CenterX, GaugeY, StateColor, 1.1f, true);
	const float BarY = GaugeY + 84.0f * Unit;
	DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0.55f), CenterX - GaugeW * 0.5f, BarY, GaugeW, 22.0f * Unit);
	DrawRect(FLinearColor(GTGBSeenColor.R, GTGBSeenColor.G, GTGBSeenColor.B, 0.35f), CenterX - GaugeW * 0.5f, BarY, GaugeW * 0.5f, 22.0f * Unit);
	DrawRect(FLinearColor(GTGBHiddenColor.R, GTGBHiddenColor.G, GTGBHiddenColor.B, 0.35f), CenterX, BarY, GaugeW * 0.5f, 22.0f * Unit);
	if (Radar.bFloorKnown)
	{
		const float Range = GTGBGaugeRangeM(Aircraft);
		const float Fraction = FMath::Clamp(static_cast<float>(Radar.HiddenMarginM) / Range, -1.0f, 1.0f);
		DrawRect(StateColor, CenterX + Fraction * GaugeW * 0.5f - 4.0f * Unit, BarY - 8.0f * Unit, 8.0f * Unit, 38.0f * Unit);
	}
	DrawLabel(TEXT("SEEN"), CenterX - GaugeW * 0.5f, BarY + 28.0f * Unit, GTGBSeenColor, 0.4f);
	DrawLabel(TEXT("HIDDEN"), CenterX + GaugeW * 0.5f - 92.0f * Unit, BarY + 28.0f * Unit, GTGBHiddenColor, 0.4f);

	// Exposure and the lock timer.
	DrawLabel(FString::Printf(TEXT("EXPOSED  %.1f s"), Exposure.ExposureSeconds), CenterX - GaugeW * 0.5f, GaugeY + 150.0f * Unit, GTGBTextColor, 0.5f);
	DrawLabel(FString::Printf(TEXT("LOCK  %.1f / %.1f s"), Exposure.LockTimerSeconds, Exposure.Config.LockSeconds), CenterX + GaugeW * 0.5f - 300.0f * Unit, GaugeY + 150.0f * Unit,
		Exposure.LockTimerSeconds > 0.0 ? GTGBSeenColor : GTGBDimColor, 0.5f);
	DrawBar(CenterX - GaugeW * 0.5f, GaugeY + 190.0f * Unit, GaugeW, 16.0f * Unit, static_cast<float>(Exposure.GetLockFraction()), GTGBSeenColor);
}

void AGTGreyboxHUD::DrawReady(const AGTGreyboxPawn& Pawn)
{
	const FGTGreyboxMission* Mission = Pawn.GetMission();
	if (!Mission) { return; }
	const FGTAircraftSpec& Spec = GTGetAircraftSpec(Mission->Spec.Aircraft);
	const float CenterX = ScreenW * 0.5f;
	float Y = ScreenH * 0.22f;
	DrawRect(GTGBPanelColor, CenterX - 620.0f * Unit, Y - 30.0f * Unit, 1240.0f * Unit, 520.0f * Unit);
	DrawLabel(TEXT("GROUND TRUTH   GREYBOX"), CenterX, Y, GTGBDimColor, 0.6f, true);
	Y += 56.0f * Unit;
	DrawLabel(UTF8_TO_TCHAR(Spec.Name), CenterX, Y, GTGBTextColor, 1.5f, true);
	Y += 100.0f * Unit;
	DrawLabel(UTF8_TO_TCHAR(Spec.ClassText), CenterX, Y, GTGBDimColor, 0.55f, true);
	Y += 44.0f * Unit;
	DrawLabel(UTF8_TO_TCHAR(Spec.Description), CenterX, Y, GTGBDimColor, 0.45f, true);
	Y += 70.0f * Unit;
	DrawLabel(FString::Printf(TEXT("Mission  %s   |   par %.0f s"), UTF8_TO_TCHAR(Mission->MissionId.c_str()), Mission->Spec.ParSeconds), CenterX, Y, GTGBTextColor, 0.5f, true);
	Y += 56.0f * Unit;
	DrawLabel(TEXT("1 LANTERN      2 PETREL      3 HALCYON"), CenterX, Y, GTGBDimColor, 0.5f, true);
	Y += 70.0f * Unit;
	DrawLabel(TEXT("PRESS  A  OR  SPACE  TO  LAUNCH"), CenterX, Y, GTGBHiddenColor, 0.8f, true);
	const double Timeout = GTGreyboxReadSettings().ReadyTimeoutSeconds;
	if (Timeout > 0.0)
	{
		DrawLabel(FString::Printf(TEXT("launching in %.0f s"), FMath::Max(0.0, Timeout - Pawn.GetPhaseSeconds())), CenterX, Y + 50.0f * Unit, GTGBDimColor, 0.4f, true);
	}
}

void AGTGreyboxHUD::DrawEnded(const AGTGreyboxPawn& Pawn)
{
	const FGTRunSummary S = Pawn.GetRun().GetSummary();
	const float CenterX = ScreenW * 0.5f;
	float Y = ScreenH * 0.20f;
	DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0.62f), CenterX - 560.0f * Unit, Y - 30.0f * Unit, 1120.0f * Unit, 560.0f * Unit);
	FLinearColor Color = GTGBHiddenColor;
	FString Headline;
	FString Detail;
	switch (S.Outcome)
	{
	case EGTRunOutcome::Complete:
		Headline = TEXT("RUN COMPLETE");
		Detail = FString::Printf(TEXT("Reached the goal in %.1f s  (par %.0f s)"), S.FlightSeconds, S.ParSeconds);
		break;
	case EGTRunOutcome::Locked:
		Color = GTGBSeenColor;
		Headline = TEXT("RADAR LOCK");
		Detail = TEXT("The radar held you for the full lock time. Stay below the floor.");
		break;
	case EGTRunOutcome::TimedOut:
		Color = GTGBWarnColor;
		Headline = TEXT("OUT OF TIME");
		Detail = TEXT("The run clock ran out before the goal.");
		break;
	default:
		Color = GTGBWarnColor;
		Headline = TEXT("SIMULATION FAULT");
		Detail = TEXT("The flight simulation stopped (this should never happen).");
		break;
	}
	DrawLabel(Headline, CenterX, Y, Color, 1.6f, true);
	Y += 100.0f * Unit;
	DrawLabel(Detail, CenterX, Y, GTGBTextColor, 0.55f, true);
	Y += 80.0f * Unit;
	DrawLabel(FString::Printf(TEXT("Exposed %.1f s   |   hidden %.1f s   |   flight %.1f s   |   flew %.0f m"), S.ExposureSeconds, S.HiddenSeconds, S.FlightSeconds, S.DistanceFlownM), CenterX, Y,
		GTGBTextColor, 0.45f, true);
	Y += 50.0f * Unit;
	if (S.bHasClosestCall)
	{
		DrawLabel(FString::Printf(TEXT("Closest call: %.0f m under the radar floor at %.1f s"), S.ClosestCallM, S.ClosestCallTimeSeconds), CenterX, Y, GTGBDimColor, 0.45f, true);
		Y += 50.0f * Unit;
	}
	if (S.Contacts > 0)
	{
		DrawLabel(FString::Printf(TEXT("Ground contacts: %d"), S.Contacts), CenterX, Y, GTGBWarnColor, 0.45f, true);
		Y += 50.0f * Unit;
	}
	Y += 20.0f * Unit;
	DrawLabel(TEXT("PRESS  A  OR  SPACE  TO  FLY  AGAIN"), CenterX, Y, GTGBHiddenColor, 0.7f, true);
	Y += 56.0f * Unit;
	DrawLabel(TEXT("1 LANTERN      2 PETREL      3 HALCYON"), CenterX, Y, GTGBDimColor, 0.45f, true);
	const double Remaining = Pawn.GetEndedSecondsRemaining();
	if (Remaining >= 0.0)
	{
		DrawLabel(FString::Printf(TEXT("restarting in %.0f s"), Remaining), CenterX, Y + 44.0f * Unit, GTGBDimColor, 0.4f, true);
	}
}

void AGTGreyboxHUD::DrawFooter(const AGTGreyboxPawn& Pawn)
{
	FString Gamepad, Keyboard;
	Pawn.GetControlHints(Gamepad, Keyboard);
	const float Y = ScreenH - 78.0f * Unit;
	DrawLabel(Gamepad, 48.0f * Unit, Y, GTGBDimColor, 0.32f);
	DrawLabel(Keyboard, 48.0f * Unit, Y + 26.0f * Unit, GTGBDimColor, 0.32f);
}

void AGTGreyboxHUD::DrawFlowOverlay(const FGTFlowSnapshot& S, const AGTGreyboxPawn* Pawn)
{
	const float CX = ScreenW * 0.5f;
	// State strip, top right, always.
	DrawLabel(FString::Printf(TEXT("%s   %.0f / %.0f s"), UTF8_TO_TCHAR(GTFlowStateName(S.State)), S.StateSeconds, S.StateLimitSeconds), ScreenW - 420.0f * Unit, 24.0f * Unit, GTGBDimColor, 0.35f);
	auto Panel = [this](float X, float Y, float W, float H) { DrawRect(GTGBPanelColor, X, Y, W, H); };
	switch (S.State)
	{
	case EGTFlowState::Wall:
	{
		Panel(CX - 560.0f * Unit, ScreenH * 0.28f, 1120.0f * Unit, 420.0f * Unit);
		DrawLabel(TEXT("GROUND TRUTH"), CX, ScreenH * 0.30f, GTGBTextColor, 1.6f, true);
		DrawLabel(TEXT("One world. Every simulator."), CX, ScreenH * 0.30f + 100.0f * Unit, GTGBDimColor, 0.7f, true);
		DrawLabel(TEXT("PRESS  A  TO  FLY"), CX, ScreenH * 0.30f + 220.0f * Unit, GTGBHiddenColor, 0.9f, true);
		if (!S.ErrorText.empty()) { DrawLabel(FString(UTF8_TO_TCHAR(S.ErrorText.c_str())), CX, ScreenH * 0.30f + 320.0f * Unit, GTGBSeenColor, 0.45f, true); }
		break;
	}
	case EGTFlowState::Choose:
	{
		DrawLabel(TEXT("Which aircraft?"), CX, ScreenH * 0.12f, GTGBTextColor, 1.0f, true);
		const int32 Count = static_cast<int32>(S.Aircraft.size());
		const float CardW = 430.0f * Unit, Gap = 30.0f * Unit;
		const float X0 = CX - 0.5f * (Count * CardW + (Count - 1) * Gap);
		for (int32 I = 0; I < Count; ++I)
		{
			const FGTAircraftChoice& A = S.Aircraft[static_cast<size_t>(I)];
			const float X = X0 + I * (CardW + Gap), Y = ScreenH * 0.25f;
			DrawRect(A.bSelected ? FLinearColor(0.1f, 0.3f, 0.3f, 0.8f) : GTGBPanelColor, X, Y, CardW, 470.0f * Unit);
			DrawLabel(FString(UTF8_TO_TCHAR(A.Name.c_str())), X + 24.0f * Unit, Y + 20.0f * Unit, GTGBTextColor, 0.9f);
			DrawLabel(FString(UTF8_TO_TCHAR(A.HandlingText.c_str())), X + 24.0f * Unit, Y + 90.0f * Unit, GTGBDimColor, 0.38f);
			DrawLabel(FString::Printf(TEXT("%s  %.1f km"), UTF8_TO_TCHAR(A.TerrainText.c_str()), A.MissionLengthM / 1000.0), X + 24.0f * Unit, Y + 130.0f * Unit, GTGBDimColor, 0.38f);
			DrawLabel(TEXT("Control"), X + 24.0f * Unit, Y + 200.0f * Unit, GTGBDimColor, 0.35f);
			DrawBar(X + 160.0f * Unit, Y + 204.0f * Unit, 240.0f * Unit, 18.0f * Unit, A.ControlBar, GTGBHiddenColor);
			DrawLabel(TEXT("Speed"), X + 24.0f * Unit, Y + 250.0f * Unit, GTGBDimColor, 0.35f);
			DrawBar(X + 160.0f * Unit, Y + 254.0f * Unit, 240.0f * Unit, 18.0f * Unit, A.SpeedBar, GTGBWarnColor);
			DrawLabel(FString::Printf(TEXT("Terrain %s   Relay %s   Vector layers %s"), A.bTerrainReady ? TEXT("ready") : TEXT("-"), A.bRelayReady ? TEXT("ready") : TEXT("-"), A.bVectorLayersReady ? TEXT("ready") : TEXT("none yet")),
				X + 24.0f * Unit, Y + 330.0f * Unit, GTGBDimColor, 0.3f);
			DrawLabel(FString::Printf(TEXT("Mission about %.0f s"), A.ParSeconds), X + 24.0f * Unit, Y + 380.0f * Unit, GTGBTextColor, 0.4f);
		}
		DrawLabel(S.AutoPickSecondsRemaining >= 0.0 ? FString::Printf(TEXT("Left / right to pick, A to fly.  Starting the default in %.0f s"), S.AutoPickSecondsRemaining) : FString(TEXT("A to fly")), CX, ScreenH * 0.82f, GTGBHiddenColor, 0.5f, true);
		break;
	}
	case EGTFlowState::Drop:
	{
		Panel(CX - 380.0f * Unit, ScreenH * 0.70f, 760.0f * Unit, 220.0f * Unit);
		DrawLabel(FString::Printf(TEXT("%s"), UTF8_TO_TCHAR(S.Drop.Stage.c_str())), CX, ScreenH * 0.71f, GTGBTextColor, 0.9f, true);
		DrawLabel(FString::Printf(TEXT("Altitude  %.0f %s"), S.Drop.AltitudeM > 5000.0 ? S.Drop.AltitudeM / 1000.0 : S.Drop.AltitudeM, S.Drop.AltitudeM > 5000.0 ? TEXT("km") : TEXT("m")), CX, ScreenH * 0.71f + 76.0f * Unit, GTGBDimColor, 0.55f, true);
		DrawLabel(FString::Printf(TEXT("Tiles loaded  %d      Vector features  %d"), S.Drop.TilesLoaded, S.Drop.VectorFeatures), CX, ScreenH * 0.71f + 140.0f * Unit, GTGBDimColor, 0.4f, true);
		break;
	}
	case EGTFlowState::Brief:
	{
		const FGTMissionBrief& B = S.Mission;
		Panel(48.0f * Unit, 80.0f * Unit, 640.0f * Unit, 620.0f * Unit);
		DrawLabel(FString::Printf(TEXT("Mission  %s"), UTF8_TO_TCHAR(B.AircraftName.c_str())), 72.0f * Unit, 96.0f * Unit, GTGBTextColor, 0.8f);
		DrawLabel(FString(UTF8_TO_TCHAR(B.ObjectiveText.c_str())), 72.0f * Unit, 160.0f * Unit, GTGBDimColor, 0.42f);
		DrawLabel(FString::Printf(TEXT("Distance %.1f km     Par %.0f s     Radar range %.1f km"), B.RouteLengthM / 1000.0, B.ParSeconds, B.RadarMaxRangeM / 1000.0), 72.0f * Unit, 210.0f * Unit, GTGBTextColor, 0.38f);
		DrawLabel(FString::Printf(TEXT("Y  radar floor %s      X  lens %s"), B.bRadarFloorVisible ? TEXT("on") : TEXT("off"), UTF8_TO_TCHAR(GTLensName(B.Lens))), 72.0f * Unit, 260.0f * Unit, GTGBHiddenColor, 0.38f);
		float Y = 330.0f * Unit;
		DrawLabel(TEXT("Relay site  (placeholder structures)"), 72.0f * Unit, Y, GTGBDimColor, 0.38f);
		for (const FGTStructureInfo& I : B.Structures)
		{
			Y += 46.0f * Unit;
			DrawLabel(FString::Printf(TEXT("%s   %s   %.0f m   %s %+.0f m"), UTF8_TO_TCHAR(I.Name.c_str()), UTF8_TO_TCHAR(GTStructureCategoryName(I.Category)), I.HeightM, I.bSeen ? TEXT("SEEN") : TEXT("hidden"), I.HiddenMarginM),
				72.0f * Unit, Y, I.bFloorKnown ? (I.bSeen ? GTGBSeenColor : GTGBHiddenColor) : GTGBDimColor, 0.34f);
		}
		DrawLabel(FString::Printf(TEXT("A  launch   (auto-launch in %.0f s)"), B.AutoLaunchSecondsRemaining), 72.0f * Unit, 650.0f * Unit, GTGBTextColor, 0.4f);
		break;
	}
	case EGTFlowState::Launch:
	{
		Panel(CX - 380.0f * Unit, ScreenH * 0.40f, 760.0f * Unit, 200.0f * Unit);
		DrawLabel(S.Launch.Phase >= 1 ? FString::Printf(TEXT("%d"), S.Launch.Count) : FString(TEXT("Taking off")), CX, ScreenH * 0.42f, GTGBTextColor, 1.2f, true);
		break;
	}
	case EGTFlowState::Fly:
		if (Pawn) { DrawFlying(*Pawn); }
		break;
	case EGTFlowState::Acquire:
	{
		Panel(CX - 520.0f * Unit, 60.0f * Unit, 1040.0f * Unit, 420.0f * Unit);
		DrawLabel(TEXT("TARGET ACQUISITION"), CX, 76.0f * Unit, GTGBHiddenColor, 0.9f, true);
		FString Seq;
		for (int I = 0; I < 4; ++I) { Seq += (I < S.Acquisition.Entered ? TEXT("[") : TEXT(" ")) + FString(UTF8_TO_TCHAR(S.AcquisitionLabels[static_cast<size_t>(I)].c_str())) + (I < S.Acquisition.Entered ? TEXT("]  ") : TEXT("   ")); }
		DrawLabel(Seq, CX, 170.0f * Unit, GTGBTextColor, 0.9f, true);
		DrawLabel(FString::Printf(TEXT("%d of 4   %.1f s"), S.Acquisition.Entered, S.Acquisition.WindowRemaining), CX, 300.0f * Unit, GTGBDimColor, 0.5f, true);
		if (S.Acquisition.bFinished) { DrawLabel(S.AcquisitionResult.bFullSuccess ? TEXT("TARGET DATA ACQUIRED") : TEXT("RELAY REACHED, DATA NOT ACQUIRED"), CX, 380.0f * Unit, GTGBSeenColor, 0.6f, true); }
		break;
	}
	case EGTFlowState::Scan:
	{
		Panel(CX - 520.0f * Unit, 60.0f * Unit, 1040.0f * Unit, 150.0f * Unit);
		DrawLabel(FString::Printf(TEXT("RELAY REACHED   %.1f s"), S.Scan.ObjectiveClockSeconds), CX, 76.0f * Unit, GTGBHiddenColor, 0.9f, true);
		DrawLabel(FString::Printf(TEXT("%s  %.0f m    %d of %d structures read"), UTF8_TO_TCHAR(S.Scan.Stage.c_str()), S.Scan.CameraDistanceM, S.Scan.StructuresRead, S.Scan.StructuresTotal), CX, 146.0f * Unit, GTGBDimColor, 0.4f, true);
		DrawBar(CX - 500.0f * Unit, 196.0f * Unit, 1000.0f * Unit, 10.0f * Unit, static_cast<float>(S.Scan.Progress), GTGBHiddenColor);
		if (S.Scan.bPicked && S.Scan.PickedIndex >= 0 && static_cast<size_t>(S.Scan.PickedIndex) < S.Mission.Structures.size())
		{
			const FGTStructureInfo& I = S.Mission.Structures[static_cast<size_t>(S.Scan.PickedIndex)];
			Panel(ScreenW - 560.0f * Unit, ScreenH * 0.35f, 500.0f * Unit, 340.0f * Unit);
			DrawLabel(FString::Printf(TEXT("Picked: %s"), UTF8_TO_TCHAR(I.Name.c_str())), ScreenW - 530.0f * Unit, ScreenH * 0.35f + 16.0f * Unit, GTGBTextColor, 0.5f);
			DrawLabel(FString::Printf(TEXT("Category  %s"), UTF8_TO_TCHAR(GTStructureCategoryName(I.Category))), ScreenW - 530.0f * Unit, ScreenH * 0.35f + 80.0f * Unit, GTGBDimColor, 0.38f);
			DrawLabel(FString::Printf(TEXT("Height  %.0f m"), I.HeightM), ScreenW - 530.0f * Unit, ScreenH * 0.35f + 126.0f * Unit, GTGBDimColor, 0.38f);
			DrawLabel(FString::Printf(TEXT("Power  %s"), UTF8_TO_TCHAR(I.Note.c_str())), ScreenW - 530.0f * Unit, ScreenH * 0.35f + 172.0f * Unit, GTGBDimColor, 0.38f);
			DrawLabel(I.bFloorKnown ? FString::Printf(TEXT("Radar  %s  %+.0f m"), I.bSeen ? TEXT("SEEN") : TEXT("hidden by terrain"), I.HiddenMarginM) : FString(TEXT("Radar  no floor data")), ScreenW - 530.0f * Unit, ScreenH * 0.35f + 226.0f * Unit, I.bSeen ? GTGBSeenColor : GTGBHiddenColor, 0.38f);
			DrawLabel(TEXT("Placeholder structure data"), ScreenW - 530.0f * Unit, ScreenH * 0.35f + 290.0f * Unit, GTGBDimColor, 0.28f);
		}
		break;
	}
	case EGTFlowState::Debrief:
	{
		const FGTDebriefData& D = S.Debrief;
		Panel(48.0f * Unit, 80.0f * Unit, 620.0f * Unit, 640.0f * Unit);
		DrawLabel(TEXT("After-action review"), 72.0f * Unit, 96.0f * Unit, GTGBTextColor, 0.7f);
		DrawLabel(FString::Printf(TEXT("%s"), UTF8_TO_TCHAR(GTOutcomeText(D.Outcome))), 72.0f * Unit, 160.0f * Unit, D.Outcome == EGTRunOutcome::Complete ? GTGBHiddenColor : GTGBSeenColor, 0.9f);
		DrawLabel(FString::Printf(TEXT("Flight time  %.1f s   (par %.0f s)"), D.FlightSeconds, D.ParSeconds), 72.0f * Unit, 240.0f * Unit, GTGBTextColor, 0.4f);
		DrawLabel(FString::Printf(TEXT("Seen  %.1f s    hidden  %.1f s"), D.ExposureSeconds, D.HiddenSeconds), 72.0f * Unit, 290.0f * Unit, GTGBTextColor, 0.4f);
		DrawLabel(D.bHasClosestCall ? FString::Printf(TEXT("Closest call  %.0f m under the floor"), D.ClosestCallM) : FString(TEXT("Closest call  none")), 72.0f * Unit, 340.0f * Unit, GTGBTextColor, 0.4f);
		DrawLabel(FString::Printf(TEXT("Facilities  %d hidden   %d seen"), D.FacilitiesHidden, D.FacilitiesSeen), 72.0f * Unit, 390.0f * Unit, GTGBTextColor, 0.4f);
		DrawLabel(TEXT("Rank  not available yet (leaderboard comes later)"), 72.0f * Unit, 440.0f * Unit, GTGBDimColor, 0.32f);
		DrawLabel(FString::Printf(TEXT("Initials  %hs   (stick up and down, left and right)"), D.Initials), 72.0f * Unit, 500.0f * Unit, GTGBWarnColor, 0.4f);
		DrawLabel(FString::Printf(TEXT("Replay %s  %dx   %.1f s"), D.bReplayPlaying ? TEXT("playing") : TEXT("paused"), D.ReplayRate, D.ReplayTimeSeconds), 72.0f * Unit, 560.0f * Unit, GTGBDimColor, 0.34f);
		DrawLabel(TEXT("A  continue"), 72.0f * Unit, 640.0f * Unit, GTGBHiddenColor, 0.4f);
		// Track map: cyan where hidden, red where seen, to the right of the panel.
		const FGTMissionBrief& B = S.Mission;
		const float MapX = 720.0f * Unit, MapY = 80.0f * Unit, MapW = ScreenW - MapX - 48.0f * Unit, MapH = 640.0f * Unit;
		Panel(MapX, MapY, MapW, MapH);
		const double SpanE = FMath::Max(B.MapMaxEastM - B.MapMinEastM, 1.0), SpanN = FMath::Max(B.MapMaxNorthM - B.MapMinNorthM, 1.0);
		const double Scale = FMath::Min(MapW / SpanE, MapH / SpanN) * 0.95;
		auto ToScreen = [&](double E, double N) { return FVector2D(MapX + 0.5f * MapW + (E - 0.5 * (B.MapMinEastM + B.MapMaxEastM)) * Scale, MapY + 0.5f * MapH - (N - 0.5 * (B.MapMinNorthM + B.MapMaxNorthM)) * Scale); };
		for (size_t I = 1; I < D.Track.size(); ++I)
		{
			const FVector2D A = ToScreen(D.Track[I - 1].EastM, D.Track[I - 1].NorthM), C = ToScreen(D.Track[I].EastM, D.Track[I].NorthM);
			DrawLine(A.X, A.Y, C.X, C.Y, D.Track[I].bSeen ? GTGBSeenColor : GTGBHiddenColor, 3.0f * Unit);
		}
		if (B.bHasRadar) { const FVector2D R = ToScreen(B.Radar.EastM, B.Radar.NorthM); DrawRect(GTGBWarnColor, R.X - 6.0f * Unit, R.Y - 6.0f * Unit, 12.0f * Unit, 12.0f * Unit); }
		for (const FGTStructureInfo& I : B.Structures) { const FVector2D P = ToScreen(I.EastM, I.NorthM); DrawRect(I.bSeen ? GTGBSeenColor : GTGBHiddenColor, P.X - 4.0f * Unit, P.Y - 4.0f * Unit, 8.0f * Unit, 8.0f * Unit); }
		break;
	}
	case EGTFlowState::Recap:
	{
		Panel(CX - 700.0f * Unit, 70.0f * Unit, 1400.0f * Unit, 760.0f * Unit);
		DrawLabel(TEXT("What you just saw"), CX, 90.0f * Unit, GTGBTextColor, 1.0f, true);
		float Y = 190.0f * Unit;
		int32 Shown = 0;
		for (const FGTCapabilityEntry& C : S.Capabilities)
		{
			if (!C.bRendered) { continue; }   // a card only for what actually rendered
			++Shown;
			DrawLabel(FString::Printf(TEXT("%s%s"), UTF8_TO_TCHAR(C.Name.c_str()), C.bTechnologyPreview ? TEXT("   (technology preview)") : TEXT("")), CX - 640.0f * Unit, Y, GTGBHiddenColor, 0.55f);
			DrawLabel(FString(UTF8_TO_TCHAR(C.Sentence.c_str())), CX - 640.0f * Unit, Y + 52.0f * Unit, GTGBDimColor, 0.34f);
			DrawLabel(FString(UTF8_TO_TCHAR(C.Detail.c_str())), CX - 640.0f * Unit, Y + 92.0f * Unit, GTGBTextColor, 0.34f);
			Y += 160.0f * Unit;
		}
		if (Shown == 0) { DrawLabel(TEXT("Nothing to report from this flight."), CX, Y, GTGBDimColor, 0.5f, true); }
		DrawLabel(FString::Printf(TEXT("Your code  %s"), UTF8_TO_TCHAR(S.ShortCode.c_str())), CX, 730.0f * Unit, GTGBTextColor, 0.7f, true);
		break;
	}
	}
	DrawLabel(FString(UTF8_TO_TCHAR(S.FooterText.c_str())), CX, ScreenH - 30.0f * Unit, GTGBDimColor, 0.28f, true);
	if (!S.Mission.Attribution.empty()) { DrawLabel(FString(UTF8_TO_TCHAR(S.Mission.Attribution.c_str())), CX, ScreenH - 58.0f * Unit, GTGBDimColor, 0.26f, true); }
}
