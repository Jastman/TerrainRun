#include "Flight/GTAircraft.h"

#include <cctype>
#include <cstring>
#include <string>

namespace
{
	using EAirframe = FGTFlightModel::EAirframe;
	using FParams = FGTFlightModel::FAirframeParams;

	FGTAircraftSpec MakeMoth()
	{
		FGTAircraftSpec S;
		S.Id = EGTAircraftId::Moth;
		S.Name = "MOTH";
		S.ClassText = "HANDHELD QUAD  /  0.9 KG";
		S.Description = "Palm-launched quad. Agile and twitchy; hovers and strafes.";
		S.Kind = EAirframe::Multirotor;
		FParams& P = S.Params;
		P.MassKg = 0.9;
		P.InertiaKgM2 = FGTVec3(0.004, 0.004, 0.007);
		P.MaxThrustToWeight = 3.2;
		P.ThrustLagSeconds = 0.05;
		P.DragAreaM2 = 0.006;
		P.VelocityResponse = 2.6;
		P.MaxLateralAccel = GT::Gravity * 1.2;
		P.MaxClimbAccel = 8.0;
		P.MaxDescentAccel = 5.0;
		P.AttitudeStiffness = 70.0;
		P.AttitudeDamping = 16.0;
		P.MaxTorqueNm = 0.35;
		S.MaxSpeedMps = 18.0;
		S.MaxClimbMps = 6.0;
		S.TurnRateDegPerSec = 160.0;
		S.ContactClearanceM = 0.18;
		S.CrashMinSpeedMps = 4.0;
		S.StartAglM = 2.0;
		S.Assist = FGTAssistProfile();
		S.Assist.MinAglM = 2.0;
		S.Assist.PreferredAglM = 6.0;
		S.Assist.MaxAglM = 40.0;
		S.Assist.LookaheadSeconds = 1.5;
		S.Assist.LookaheadMinM = 6.0;
		S.Assist.ProbeHalfWidthM = 2.0;
		S.Assist.PreferredAglRateMps = 4.0;
		return S;
	}

	FGTAircraftSpec MakeLantern()
	{
		FGTAircraftSpec S;
		S.Id = EGTAircraftId::Lantern;
		S.Name = "LANTERN";
		S.ClassText = "SURVEY HEXACOPTER  /  6 KG";
		S.Description = "Stable camera hex. Heavier, smoother and forgiving; hovers and strafes.";
		S.Kind = EAirframe::Multirotor;
		FParams& P = S.Params;
		P.MassKg = 6.0;
		P.InertiaKgM2 = FGTVec3(0.25, 0.25, 0.42);
		P.MaxThrustToWeight = 2.2;
		P.ThrustLagSeconds = 0.12;
		P.DragAreaM2 = 0.03;
		P.VelocityResponse = 1.4;
		P.MaxLateralAccel = GT::Gravity * 0.7;
		P.MaxClimbAccel = 4.5;
		P.MaxDescentAccel = 3.0;
		P.AttitudeStiffness = 25.0;
		P.AttitudeDamping = 10.0;
		P.MaxTorqueNm = 6.0;
		S.MaxSpeedMps = 14.0;
		S.MaxClimbMps = 4.0;
		S.TurnRateDegPerSec = 80.0;
		S.ContactClearanceM = 0.55;
		S.CrashMinSpeedMps = 5.0;   // a multirotor touching down gently settles; a hit at 5 m/s or more is a crash
		S.StartAglM = 3.0;
		S.Assist = FGTAssistProfile();
		S.Assist.MinAglM = 3.0;
		S.Assist.PreferredAglM = 9.0;
		S.Assist.MaxAglM = 45.0;
		S.Assist.LookaheadSeconds = 2.0;
		S.Assist.LookaheadMinM = 10.0;
		S.Assist.ProbeHalfWidthM = 4.0;
		S.Assist.PreferredAglRateMps = 3.0;
		S.Assist.VerticalGain = 0.9;
		return S;
	}

	FGTAircraftSpec MakePetrel()
	{
		FGTAircraftSpec S;
		S.Id = EGTAircraftId::Petrel;
		S.Name = "PETREL";
		S.ClassText = "SURVEY FIXED WING  /  7 KG";
		S.Description = "Pusher-prop survey wing. Bank to turn, manage energy, no hovering.";
		S.Kind = EAirframe::FixedWing;
		FParams& P = S.Params;
		// FAirframeParams::Defaults(FixedWing) of the old model, then the PETREL overrides.
		P.MassKg = 7.0;
		P.InertiaKgM2 = FGTVec3(0.65, 0.85, 1.2);
		P.MaxThrustToWeight = 0.65;
		P.DragAreaM2 = 0.045 * 0.65;
		P.MaxTorqueNm = 4.0;
		P.MaxBankRadians = 0.85;
		P.BankPerHeadingError = 1.5;
		P.MaxClimbRate = 6.0;
		// The old survey preset left this off and the old racer turned it on: without it the attitude trails a steady turn
		// and the wing turns 2 to 3 times wider than its estimate. The booth mission wants the racer behaviour.
		P.bFollowTargetRate = true;
		S.MinSpeedMps = 17.0;
		// 28 m/s since 2026-11-09 (was 25): 1.5 km in about 53 s. The bank limit (0.85 rad, 48.7 deg) still holds the tightest held bends: a 74 m
		// bend needs atan(28^2 / (9.81 * 74)) = 47.2 deg; full stick turns on a 70 m radius at 1.51 G (FLIGHT.md 2026-11-09).
		S.CruiseSpeedMps = 28.0;
		S.MaxSpeedMps = 38.0;
		// The trigger range (2026-11-10): 0.75 x to 1.25 x cruise, 21 to 35 m/s. The slow end is 4 m/s over the 17 m/s minimum and far over the model's
		// level stall (about 12 m/s), so a held left trigger never stalls or hovers; the boost end leaves 3 m/s under the setpoint ceiling.
		S.SlowSpeedMps = 21.0;
		S.BoostSpeedMps = 35.0;
		S.MaxClimbMps = 6.0;
		S.TurnRateDegPerSec = 30.0;
		S.StickRollInSeconds = 0.5;
		S.ContactClearanceM = 0.9;
		S.HullRadiusM = 1.2;   // data (2026-11-10): the crash hull; the authored model spans about 2.4 m, the hull is deliberately smaller
		S.StartAglM = 70.0;
		S.Assist = FGTAssistProfile();
		S.Assist.MinAglM = 20.0;
		S.Assist.PreferredAglM = 45.0;
		S.Assist.MaxAglM = 140.0;
		S.Assist.LookaheadSeconds = 6.0;
		S.Assist.LookaheadMinM = 90.0;
		S.Assist.ClimbPlanFraction = 0.55;
		S.Assist.ProbeHalfWidthM = 25.0;
		S.Assist.PreferredAglRateMps = 6.0;
		// 2026-11-10 (Jake's Waimea playtest): no hidden save. The default is no height assist; the ground guard and the terrain hug stay available
		// (gt.Flight.Assist Guard or Hug) and a terrain-proximity warning replaces the save (FGTFlightRun::GetImpactWarning).
		S.Assist.DefaultMode = EGTAssistMode::Off;
		return S;
	}

	FGTAircraftSpec MakeHalcyonLegacy()
	{
		FGTAircraftSpec S;
		S.Id = EGTAircraftId::Halcyon;
		S.Name = "HALCYON";
		S.ClassText = "JET UNCREWED AIRCRAFT  /  2,500 KG";
		S.Description = "Pre-retune jet: fast, heavy, slow to spool.";
		S.Kind = EAirframe::FixedWing;
		FParams& P = S.Params;
		P.MassKg = 2500.0;
		P.InertiaKgM2 = FGTVec3(6000.0, 15000.0, 20000.0);
		P.MaxThrustToWeight = 0.6;
		P.ThrustLagSeconds = 1.5;
		P.DragAreaM2 = 0.45;
		P.WingAreaM2 = 9.0;
		P.MaxBankRadians = 1.05;
		P.BankPerHeadingError = 1.5;
		P.MaxClimbRate = 40.0;
		P.AttitudeStiffness = 8.0;
		P.AttitudeDamping = 6.0;
		P.MaxTorqueNm = 90000.0;
		S.MinSpeedMps = 90.0;
		S.CruiseSpeedMps = 160.0;
		S.MaxSpeedMps = 215.0;
		S.SlowSpeedMps = 120.0;    // 0.75 x and 1.25 x cruise (2026-11-10), inside 90 .. 215
		S.BoostSpeedMps = 200.0;
		S.MaxClimbMps = 40.0;
		S.TurnRateDegPerSec = 8.0;
		S.ContactClearanceM = 4.0;
		S.StartAglM = 350.0;
		S.Assist = FGTAssistProfile();
		S.Assist.MinAglM = 60.0;
		S.Assist.PreferredAglM = 150.0;
		S.Assist.MaxAglM = 500.0;
		S.Assist.LookaheadSeconds = 8.0;
		S.Assist.LookaheadMinM = 600.0;
		S.Assist.ProbeHalfWidthM = 120.0;
		S.Assist.PreferredAglRateMps = 25.0;
		return S;
	}

	/** HALCYON after the retune. Values are the candidate targets of AIRCRAFT_CHOICE.md as adjusted by the tests; see
	 *  FLIGHT.md for what held and what was changed. */
	FGTAircraftSpec MakeHalcyon()
	{
		FGTAircraftSpec S = MakeHalcyonLegacy();
		S.Description = "Fast, agile jet. Banks hard to turn and never hovers.";
		FParams& P = S.Params;
		P.MaxThrustToWeight = 1.0;
		P.ThrustLagSeconds = 0.5;
		P.WingAreaM2 = 12.0;
		P.MaxBankRadians = 1.396;     // 80 deg
		P.MaxClimbRate = 80.0;
		// The candidate attitude loop (30 and 12, rate cap 3.5 to 4.4) rolled to 70 deg in 0.79 s; the 0.5 s target needs a
		// stiffer loop and more control torque (see FLIGHT.md, "HALCYON retune").
		P.AttitudeStiffness = 100.0;
		P.AttitudeDamping = 22.0;
		P.MaxTorqueNm = 250000.0;
		P.MaxAngularRate = 4.0;       // rad/s (about 230 deg/s)
		P.bFollowTargetRate = true;
		// Three additions over the old model (see FGTFlightModel::FAirframeParams): an 80 m/s climb needs a path angle of about
		// 30 deg at cruise (the old 0.35 rad clamp capped it near 55 m/s); a 6 G cap on lift; and a bank limit that follows the lift
		// available at low speed.
		P.MaxFlightPathRadians = 0.55;
		P.MaxLoadFactor = 6.0;
		P.bLiftLimitedBank = true;
		S.MaxClimbMps = 80.0;
		S.TurnRateDegPerSec = 25.0;
		S.StickRollInSeconds = 0.25;
		S.bScaleVerticalByBank = true;
		return S;
	}

	const FGTAircraftSpec* Specs()
	{
		static const FGTAircraftSpec Table[static_cast<int>(EGTAircraftId::Count)] = {MakeLantern(), MakePetrel(), MakeHalcyon(), MakeMoth()};
		return Table;
	}
}

double FGTAircraftSpec::EstimatedTurnRadiusM() const
{
	if (!IsFixedWing() || CruiseSpeedMps <= 0.0) { return 0.0; }
	const double BankRate = GT::Gravity * std::tan(GT::Clamp(Params.MaxBankRadians, 0.05, 1.4)) / CruiseSpeedMps;
	const double Rate = std::min(GT::DegToRad(std::max(TurnRateDegPerSec, 1.0)), BankRate);
	return CruiseSpeedMps / Rate;
}

double FGTAircraftSpec::EstimatedTurnRateDegPerSec() const
{
	const double Radius = EstimatedTurnRadiusM();
	return Radius > 0.0 ? GT::RadToDeg(CruiseSpeedMps / Radius) : 0.0;
}

const FGTAircraftSpec& GTGetAircraftSpec(EGTAircraftId Id)
{
	const int Index = static_cast<int>(Id);
	return Specs()[Index < 0 || Index >= static_cast<int>(EGTAircraftId::Count) ? 1 : Index];
}

FGTAircraftSpec GTMakeHalcyonLegacySpec() { return MakeHalcyonLegacy(); }

FGTAircraftSpec GTMakeLanternResponsiveSpec()
{
	FGTAircraftSpec S = MakeLantern();
	S.Description = "Stable camera hex, livelier tune (proposal).";
	S.Params.VelocityResponse = 2.0;
	S.Params.MaxLateralAccel = GT::Gravity * 0.9;
	S.Params.AttitudeStiffness = 35.0;
	S.Params.AttitudeDamping = 12.0;
	S.Params.MaxTorqueNm = 8.0;
	return S;
}

const char* GTAircraftName(EGTAircraftId Id) { return GTGetAircraftSpec(Id).Name; }

const char* GTAssistModeName(EGTAssistMode Mode)
{
	switch (Mode)
	{
	case EGTAssistMode::Auto: return "Auto";
	case EGTAssistMode::Guard: return "Guard";
	case EGTAssistMode::Hug: return "Hug";
	case EGTAssistMode::Off: return "Off";
	}
	return "Auto";
}

bool GTAssistModeFromString(const char* Text, EGTAssistMode& OutMode)
{
	if (!Text) { return false; }
	std::string Lower;
	for (const char* C = Text; *C; ++C) { if (!std::isspace(static_cast<unsigned char>(*C))) { Lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*C)))); } }
	if (Lower == "auto" || Lower == "default" || Lower == "1" || Lower.empty()) { OutMode = EGTAssistMode::Auto; return true; }
	if (Lower == "guard") { OutMode = EGTAssistMode::Guard; return true; }
	if (Lower == "hug") { OutMode = EGTAssistMode::Hug; return true; }
	if (Lower == "off" || Lower == "0" || Lower == "none") { OutMode = EGTAssistMode::Off; return true; }
	return false;
}

bool GTAircraftFromString(const char* Text, EGTAircraftId& OutId)
{
	if (!Text) { return false; }
	for (int I = 0; I < static_cast<int>(EGTAircraftId::Count); ++I)
	{
		const char* Name = Specs()[I].Name;
		size_t N = std::strlen(Name);
		if (std::strlen(Text) != N) { continue; }
		bool bMatch = true;
		for (size_t K = 0; K < N; ++K)
		{
			if (std::toupper(static_cast<unsigned char>(Text[K])) != std::toupper(static_cast<unsigned char>(Name[K]))) { bMatch = false; break; }
		}
		if (bMatch) { OutId = Specs()[I].Id; return true; }
	}
	return false;
}
