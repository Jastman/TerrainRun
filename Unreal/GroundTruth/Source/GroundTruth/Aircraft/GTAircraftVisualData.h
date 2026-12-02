#pragma once

// Ground Truth aircraft visuals as data (gt-assets). Plain C++ and header-only: no Unreal types, so the parsing and the
// prop-speed rules are tested without the editor (Aircraft/PlainTests, run_aircraft_tests.sh).
//
// The data file is Content/GroundTruthData/Aircraft/aircraft_visuals.json (schema "groundtruth.aircraft_visuals/1"). It names,
// per aircraft (PETREL, LANTERN, HALCYON, MOTH), the body mesh, the spinning rotors (mesh, placement, spin direction), the optional
// ground parts (skids, landing gear), per-slot material overrides and how fast the props turn on screen.
//
// All aircraft are fictional and illustrative. The prop speeds here are DISPLAY speeds chosen to read well on a screen; they are
// not rotor speeds of any real aircraft.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "Greybox/GTGreyboxMission.h"   // FGTJsonValue and GTParseJson only (plain C++)

/** One mesh placed on the aircraft. Locations are Unreal centimetres in the aircraft frame (X forward, Y right, Z up, the origin of the body mesh). */
struct FGTVisualPart
{
	/** Static mesh object path, for example /Game/GroundTruth/Aircraft/Meshes/SM_Drone_FlightWing.SM_Drone_FlightWing. */
	std::string MeshPath;
	double LocationCm[3] = { 0.0, 0.0, 0.0 };
	/** Unit quaternion x, y, z, w in Unreal space. A rotor spins about its own local up axis after this rotation. */
	double RotationXYZW[4] = { 0.0, 0.0, 0.0, 1.0 };
	double Scale = 1.0;
	/** Rotors only: +1 or -1 (the sign of the rotation about the rotor's local up axis, Unreal convention); 0 for a fixed part. */
	int Spin = 0;
	/** Optional: material slot name to material object path. Empty means keep the materials the imported mesh carries. */
	std::vector<std::pair<std::string, std::string>> MaterialOverrides;
};

/** How the props turn on screen. */
struct FGTPropSpinSpec
{
	/** Displayed speed at a speed fraction of zero and of one, revolutions per minute. */
	double IdleRpm = 0.0;
	double MaxRpm = 0.0;
	/** Shape of the rise between the two (1 is linear). */
	double Exponent = 1.0;
	/** Blades per prop. Only used to limit how far a prop turns between two frames. */
	int Blades = 2;
	/** Seconds for the displayed speed to close about 63 percent of a change (the props spool, they do not jump). */
	double SpoolSeconds = 0.25;
	/** The most a prop may turn in one frame, as a fraction of the angle between two blades. Below one half it never looks like it turns backwards. */
	double MaxStepFraction = 0.4;
};

/**
 * A moving control surface (elevon, rudder; 2026-11-28, boost session): its own mesh, turned about a hinge line in the aircraft frame (Unreal cm,
 * the body's origin) by a deflection mixed from the pitch, roll and yaw demand. Positive deflection is a turn of +angle about the unit axis
 * HingeA -> HingeB (FQuat(Axis, +Angle)); the data orders the two points so that positive is trailing edge up (elevons) or trailing edge right (rudders).
 */
struct FGTControlSurface
{
	FGTVisualPart Part;
	double HingeACm[3] = { 0.0, 0.0, 0.0 };
	double HingeBCm[3] = { 0.0, 0.0, 0.0 };
	/** Degrees of deflection per unit demand (demand is -1..1: pitch up, roll right, yaw right positive). */
	double PitchDeg = 0.0;
	double RollDeg = 0.0;
	double YawDeg = 0.0;
	/** The deflection never exceeds this, degrees. */
	double MaxDeg = 20.0;
};

/** Pitch, roll and yaw demand for the control surfaces, each -1..1 (pitch up, roll right, yaw right positive). */
struct FGTSurfaceDemand
{
	double Pitch = 0.0;
	double Roll = 0.0;
	double Yaw = 0.0;
};

struct FGTAircraftVisualSpec
{
	std::string Name;
	/** The authored model this aircraft uses, for the notes only (for example SM_Drone_FlightWing). */
	std::string SourceModel;
	/** Plain-language provenance or stand-in note shown in the docs and the showcase log. Empty when nothing needs saying. */
	std::string Note;
	/** Uniform scale applied to the whole assembly. 1 is the authored size. */
	double VisualScale = 1.0;
	/** The size the authored model is meant to have, metres (0 when not stated). The showcase checks the imported mesh against these. */
	double DeclaredSpanM = 0.0;
	double DeclaredLengthM = 0.0;
	FGTVisualPart Body;
	std::vector<FGTVisualPart> Rotors;
	/** Shown only while the gear is down (skids, landing gear). */
	std::vector<FGTVisualPart> GroundParts;
	FGTPropSpinSpec Spin;
	/** Moving control surfaces. When present, Body is the model with the surfaces cut out; if any surface mesh is missing, BodyWithoutSurfaces
	 *  (the uncut model) is shown instead and nothing moves. */
	std::vector<FGTControlSurface> Surfaces;
	FGTVisualPart BodyWithoutSurfaces;
	bool bHasBodyWithoutSurfaces = false;
	/** Seconds for a surface to close about 63 percent of a change in deflection (servo lag on screen). */
	double SurfaceSeconds = 0.08;
};

struct FGTAircraftVisualTable
{
	std::vector<FGTAircraftVisualSpec> Aircraft;

	/** Case-insensitive by aircraft name; null when there is no entry. */
	const FGTAircraftVisualSpec* Find(const std::string& Name) const
	{
		for (const FGTAircraftVisualSpec& Spec : Aircraft)
		{
			if (Spec.Name.size() != Name.size()) { continue; }
			bool bSame = true;
			for (size_t I = 0; I < Name.size() && bSame; ++I)
			{
				bSame = std::tolower(static_cast<unsigned char>(Spec.Name[I])) == std::tolower(static_cast<unsigned char>(Name[I]));
			}
			if (bSame) { return &Spec; }
		}
		return nullptr;
	}
};

// ---------------------------------------------------------------------------------------------------------------------
// Prop speed rules
// ---------------------------------------------------------------------------------------------------------------------

/** The displayed speed the props spool toward for a speed fraction (0 idle, 1 full). A NaN or out-of-range fraction is clamped. */
inline double GTPropTargetRpm(const FGTPropSpinSpec& Spin, double SpeedFraction)
{
	double F = std::isfinite(SpeedFraction) ? SpeedFraction : 0.0;
	F = std::min(1.0, std::max(0.0, F));
	const double Shaped = Spin.Exponent > 0.0 ? std::pow(F, Spin.Exponent) : F;
	const double Lo = std::max(0.0, Spin.IdleRpm);
	const double Hi = std::max(Lo, Spin.MaxRpm);
	return Lo + (Hi - Lo) * Shaped;
}

/** One frame of spool: the displayed speed closes on the target exponentially. Never overshoots, never goes negative, ignores a bad time step. */
inline double GTPropSpoolRpm(double CurrentRpm, double TargetRpm, double DeltaSeconds, double SpoolSeconds)
{
	const double Current = std::isfinite(CurrentRpm) ? std::max(0.0, CurrentRpm) : 0.0;
	const double Target = std::isfinite(TargetRpm) ? std::max(0.0, TargetRpm) : 0.0;
	if (!std::isfinite(DeltaSeconds) || DeltaSeconds <= 0.0) { return Current; }
	if (!std::isfinite(SpoolSeconds) || SpoolSeconds <= 1.0e-6) { return Target; }
	const double Alpha = 1.0 - std::exp(-DeltaSeconds / SpoolSeconds);
	return Current + (Target - Current) * Alpha;
}

/** How far a prop turns this frame, degrees: rpm times time, but never more than MaxStepFraction of the angle between two blades (no wagon-wheel). */
inline double GTPropStepDegrees(double Rpm, double DeltaSeconds, int Blades, double MaxStepFraction)
{
	if (!std::isfinite(Rpm) || !std::isfinite(DeltaSeconds) || Rpm <= 0.0 || DeltaSeconds <= 0.0) { return 0.0; }
	const int B = std::max(1, Blades);
	const double Cap = std::max(0.0, MaxStepFraction) * 360.0 / static_cast<double>(B);
	return std::min(Rpm * 6.0 * DeltaSeconds, Cap);
}

/** Wraps an angle to [0, 360). */
inline double GTWrapDegrees(double Degrees)
{
	if (!std::isfinite(Degrees)) { return 0.0; }
	double R = std::fmod(Degrees, 360.0);
	if (R < 0.0) { R += 360.0; }
	return R;
}

// ---------------------------------------------------------------------------------------------------------------------
// Control surface rules
// ---------------------------------------------------------------------------------------------------------------------

inline double GTClampUnit(double V) { return std::isfinite(V) ? std::min(1.0, std::max(-1.0, V)) : 0.0; }

/**
 * The surface demand from the stick and the aircraft's body rates, so the surfaces lead with the stick (the player) and also follow what the aircraft
 * actually does (scripted pilots, the autopilot, the attract loop, where the stick is zero). Rates are radians per second in the body frame,
 * pitch up, roll right and yaw right positive. Presentation only.
 */
inline FGTSurfaceDemand GTSurfaceDemandFrom(double StickPitch, double StickRoll, double StickYaw, double PitchRate, double RollRate, double YawRate)
{
	const double Stick = 0.55;
	auto Rate = [](double R, double Ref) { return std::isfinite(R) ? R / Ref : 0.0; };
	FGTSurfaceDemand D;
	D.Pitch = GTClampUnit(Stick * GTClampUnit(StickPitch) + Rate(PitchRate, 0.35));
	D.Roll = GTClampUnit(Stick * GTClampUnit(StickRoll) + Rate(RollRate, 1.2));
	// A little rudder with the roll stick (an aileron-rudder interconnect): a bank-to-turn aircraft still shows its rudders in a turn.
	D.Yaw = GTClampUnit(Stick * GTClampUnit(StickYaw) + 0.3 * GTClampUnit(StickRoll) + Rate(YawRate, 0.4));
	return D;
}

/** The deflection a surface goes to for a demand, degrees, within +-MaxDeg. */
inline double GTSurfaceTargetDeg(const FGTControlSurface& S, const FGTSurfaceDemand& D)
{
	const double Raw = S.PitchDeg * GTClampUnit(D.Pitch) + S.RollDeg * GTClampUnit(D.Roll) + S.YawDeg * GTClampUnit(D.Yaw);
	const double Max = std::max(0.0, S.MaxDeg);
	return std::isfinite(Raw) ? std::min(Max, std::max(-Max, Raw)) : 0.0;
}

// ---------------------------------------------------------------------------------------------------------------------
// Parsing
// ---------------------------------------------------------------------------------------------------------------------

namespace GTAircraftVisualDetail
{
	inline bool Fail(std::string& Error, const std::string& Where, const std::string& What)
	{
		Error = Where + ": " + What;
		return false;
	}

	inline bool Finite(double V) { return std::isfinite(V); }

	/** Reads an array of exactly Count finite numbers. */
	inline bool ReadNumbers(const FGTJsonValue& Node, const char* Key, size_t Count, double* Out, bool& bFound)
	{
		const FGTJsonValue* V = Node.Find(Key);
		bFound = V != nullptr;
		if (!V) { return true; }
		if (!V->IsArray() || V->Items.size() != Count) { return false; }
		for (size_t I = 0; I < Count; ++I)
		{
			if (!V->Items[I].IsNumber() || !Finite(V->Items[I].NumberValue)) { return false; }
			Out[I] = V->Items[I].NumberValue;
		}
		return true;
	}

	inline bool ValidObjectPath(const std::string& Path)
	{
		if (Path.rfind("/Game/", 0) != 0 && Path.rfind("/Engine/", 0) != 0) { return false; }
		if (Path.find("..") != std::string::npos || Path.find('\\') != std::string::npos) { return false; }
		return Path.find('.') != std::string::npos && Path.back() != '.';
	}

	inline bool ReadPart(const FGTJsonValue& Node, const std::string& Where, bool bRotor, FGTVisualPart& Out, std::string& Error)
	{
		if (!Node.IsObject()) { return Fail(Error, Where, "part is not an object"); }
		if (!Node.GetString("mesh", Out.MeshPath) || !ValidObjectPath(Out.MeshPath))
		{
			return Fail(Error, Where, "mesh is missing or is not a /Game or /Engine object path");
		}
		bool bFound = false;
		if (!ReadNumbers(Node, "location_cm", 3, Out.LocationCm, bFound)) { return Fail(Error, Where, "location_cm must be three finite numbers"); }
		double Quat[4] = { 0.0, 0.0, 0.0, 1.0 };
		if (!ReadNumbers(Node, "rotation_xyzw", 4, Quat, bFound)) { return Fail(Error, Where, "rotation_xyzw must be four finite numbers"); }
		if (bFound)
		{
			const double Len = std::sqrt(Quat[0] * Quat[0] + Quat[1] * Quat[1] + Quat[2] * Quat[2] + Quat[3] * Quat[3]);
			if (Len < 0.99 || Len > 1.01) { return Fail(Error, Where, "rotation_xyzw is not a unit quaternion"); }
			for (int I = 0; I < 4; ++I) { Out.RotationXYZW[I] = Quat[I] / Len; }
		}
		if (const FGTJsonValue* S = Node.Find("scale"))
		{
			if (!S->IsNumber() || !Finite(S->NumberValue) || S->NumberValue <= 0.0 || S->NumberValue > 100.0) { return Fail(Error, Where, "scale must be a number in (0, 100]"); }
			Out.Scale = S->NumberValue;
		}
		if (bRotor)
		{
			double Spin = 0.0;
			if (!Node.GetNumber("spin", Spin) || (Spin != 1.0 && Spin != -1.0)) { return Fail(Error, Where, "rotor spin must be 1 or -1"); }
			Out.Spin = static_cast<int>(Spin);
		}
		if (const FGTJsonValue* M = Node.Find("materials"))
		{
			if (!M->IsObject()) { return Fail(Error, Where, "materials must be an object of slot name to material path"); }
			for (size_t I = 0; I < M->Keys.size(); ++I)
			{
				if (!M->Items[I].IsString() || M->Keys[I].empty() || !ValidObjectPath(M->Items[I].StringValue))
				{
					return Fail(Error, Where, "material override '" + M->Keys[I] + "' is not a /Game or /Engine object path");
				}
				Out.MaterialOverrides.emplace_back(M->Keys[I], M->Items[I].StringValue);
			}
		}
		return true;
	}

	inline bool ReadSpin(const FGTJsonValue& Node, const std::string& Where, FGTPropSpinSpec& Out, std::string& Error)
	{
		if (!Node.IsObject()) { return Fail(Error, Where, "prop_spin must be an object"); }
		double V = 0.0;
		if (!Node.GetNumber("idle_rpm", Out.IdleRpm) || !Finite(Out.IdleRpm) || Out.IdleRpm < 0.0) { return Fail(Error, Where, "idle_rpm must be a number >= 0"); }
		if (!Node.GetNumber("max_rpm", Out.MaxRpm) || !Finite(Out.MaxRpm) || Out.MaxRpm < Out.IdleRpm) { return Fail(Error, Where, "max_rpm must be a number >= idle_rpm"); }
		if (Node.Find("exponent"))
		{
			if (!Node.GetNumber("exponent", V) || !Finite(V) || V < 0.2 || V > 5.0) { return Fail(Error, Where, "exponent must be in [0.2, 5]"); }
			Out.Exponent = V;
		}
		if (Node.Find("blades"))
		{
			if (!Node.GetNumber("blades", V) || !Finite(V) || V < 1.0 || V > 8.0 || V != std::floor(V)) { return Fail(Error, Where, "blades must be a whole number in [1, 8]"); }
			Out.Blades = static_cast<int>(V);
		}
		if (Node.Find("spool_seconds"))
		{
			if (!Node.GetNumber("spool_seconds", V) || !Finite(V) || V < 0.01 || V > 5.0) { return Fail(Error, Where, "spool_seconds must be in [0.01, 5]"); }
			Out.SpoolSeconds = V;
		}
		if (Node.Find("max_step_fraction"))
		{
			if (!Node.GetNumber("max_step_fraction", V) || !Finite(V) || V < 0.05 || V > 0.5) { return Fail(Error, Where, "max_step_fraction must be in [0.05, 0.5]"); }
			Out.MaxStepFraction = V;
		}
		return true;
	}
}

/**
 * Parses the aircraft visuals document. Strict: any malformed entry fails the whole document with a message that names the aircraft and
 * the field, so a bad edit never half-applies. Unknown keys are ignored (so notes can be added). An empty "aircraft" object is valid.
 */
inline bool GTParseAircraftVisuals(const std::string& Text, FGTAircraftVisualTable& Out, std::string& Error)
{
	using namespace GTAircraftVisualDetail;
	FGTJsonValue Doc;
	std::string JsonError;
	if (!GTParseJson(Text, Doc, JsonError)) { return Fail(Error, "json", JsonError); }
	if (!Doc.IsObject()) { return Fail(Error, "document", "not an object"); }
	std::string Schema;
	if (!Doc.GetString("schema", Schema) || Schema != "groundtruth.aircraft_visuals/1") { return Fail(Error, "document", "schema must be groundtruth.aircraft_visuals/1"); }
	const FGTJsonValue* List = Doc.Find("aircraft");
	if (!List || !List->IsObject()) { return Fail(Error, "document", "aircraft must be an object"); }

	FGTAircraftVisualTable Table;
	for (size_t Index = 0; Index < List->Keys.size(); ++Index)
	{
		const std::string& Name = List->Keys[Index];
		const FGTJsonValue& Node = List->Items[Index];
		if (Name.empty() || !Node.IsObject()) { return Fail(Error, "aircraft", "entry '" + Name + "' is not an object"); }
		if (Table.Find(Name)) { return Fail(Error, Name, "duplicate aircraft entry"); }
		FGTAircraftVisualSpec Spec;
		Spec.Name = Name;
		Node.GetString("source_model", Spec.SourceModel);
		Node.GetString("note", Spec.Note);
		if (Node.Find("visual_scale"))
		{
			double S = 0.0;
			if (!Node.GetNumber("visual_scale", S) || !Finite(S) || S < 0.01 || S > 100.0) { return Fail(Error, Name, "visual_scale must be in [0.01, 100]"); }
			Spec.VisualScale = S;
		}
		for (const char* Key : { "span_m", "length_m" })
		{
			if (Node.Find(Key))
			{
				double V = 0.0;
				if (!Node.GetNumber(Key, V) || !Finite(V) || V <= 0.0 || V > 1000.0) { return Fail(Error, Name, std::string(Key) + " must be in (0, 1000]"); }
				(Key[0] == 's' ? Spec.DeclaredSpanM : Spec.DeclaredLengthM) = V;
			}
		}
		const FGTJsonValue* Body = Node.Find("body");
		if (!Body) { return Fail(Error, Name, "body is missing"); }
		if (!ReadPart(*Body, Name + ".body", false, Spec.Body, Error)) { return false; }
		if (const FGTJsonValue* Rotors = Node.Find("rotors"))
		{
			if (!Rotors->IsArray()) { return Fail(Error, Name, "rotors must be an array"); }
			for (size_t R = 0; R < Rotors->Items.size(); ++R)
			{
				FGTVisualPart Part;
				if (!ReadPart(Rotors->Items[R], Name + ".rotors[" + std::to_string(R) + "]", true, Part, Error)) { return false; }
				Spec.Rotors.push_back(Part);
			}
		}
		if (const FGTJsonValue* Ground = Node.Find("ground_parts"))
		{
			if (!Ground->IsArray()) { return Fail(Error, Name, "ground_parts must be an array"); }
			for (size_t G = 0; G < Ground->Items.size(); ++G)
			{
				FGTVisualPart Part;
				if (!ReadPart(Ground->Items[G], Name + ".ground_parts[" + std::to_string(G) + "]", false, Part, Error)) { return false; }
				Spec.GroundParts.push_back(Part);
			}
		}
		if (const FGTJsonValue* Surfaces = Node.Find("surfaces"))
		{
			if (!Surfaces->IsArray()) { return Fail(Error, Name, "surfaces must be an array"); }
			for (size_t S = 0; S < Surfaces->Items.size(); ++S)
			{
				const std::string Where = Name + ".surfaces[" + std::to_string(S) + "]";
				const FGTJsonValue& SNode = Surfaces->Items[S];
				FGTControlSurface Surface;
				if (!ReadPart(SNode, Where, false, Surface.Part, Error)) { return false; }
				bool bA = false, bB = false;
				if (!ReadNumbers(SNode, "hinge_a_cm", 3, Surface.HingeACm, bA) || !ReadNumbers(SNode, "hinge_b_cm", 3, Surface.HingeBCm, bB) || !bA || !bB)
				{
					return Fail(Error, Where, "hinge_a_cm and hinge_b_cm must each be three finite numbers");
				}
				const double DX = Surface.HingeBCm[0] - Surface.HingeACm[0], DY = Surface.HingeBCm[1] - Surface.HingeACm[1], DZ = Surface.HingeBCm[2] - Surface.HingeACm[2];
				if (std::sqrt(DX * DX + DY * DY + DZ * DZ) < 1.0) { return Fail(Error, Where, "hinge_a_cm and hinge_b_cm must be at least 1 cm apart"); }
				for (const std::pair<const char*, double*>& Gain : { std::pair<const char*, double*>("pitch_deg", &Surface.PitchDeg),
					std::pair<const char*, double*>("roll_deg", &Surface.RollDeg), std::pair<const char*, double*>("yaw_deg", &Surface.YawDeg) })
				{
					if (SNode.Find(Gain.first) && (!SNode.GetNumber(Gain.first, *Gain.second) || !Finite(*Gain.second) || std::fabs(*Gain.second) > 45.0))
					{
						return Fail(Error, Where, std::string(Gain.first) + " must be a number in [-45, 45]");
					}
				}
				if (SNode.Find("max_deg") && (!SNode.GetNumber("max_deg", Surface.MaxDeg) || !Finite(Surface.MaxDeg) || Surface.MaxDeg <= 0.0 || Surface.MaxDeg > 45.0))
				{
					return Fail(Error, Where, "max_deg must be in (0, 45]");
				}
				Spec.Surfaces.push_back(Surface);
			}
		}
		if (const FGTJsonValue* Uncut = Node.Find("body_without_surfaces"))
		{
			if (!ReadPart(*Uncut, Name + ".body_without_surfaces", false, Spec.BodyWithoutSurfaces, Error)) { return false; }
			Spec.bHasBodyWithoutSurfaces = true;
		}
		if (Node.Find("surface_seconds"))
		{
			if (!Node.GetNumber("surface_seconds", Spec.SurfaceSeconds) || !Finite(Spec.SurfaceSeconds) || Spec.SurfaceSeconds < 0.01 || Spec.SurfaceSeconds > 1.0)
			{
				return Fail(Error, Name, "surface_seconds must be in [0.01, 1]");
			}
		}
		if (!Spec.Rotors.empty())
		{
			const FGTJsonValue* SpinNode = Node.Find("prop_spin");
			if (!SpinNode) { return Fail(Error, Name, "prop_spin is required when the aircraft has rotors"); }
			if (!ReadSpin(*SpinNode, Name + ".prop_spin", Spec.Spin, Error)) { return false; }
		}
		Table.Aircraft.push_back(std::move(Spec));
	}
	Out = std::move(Table);
	return true;
}
