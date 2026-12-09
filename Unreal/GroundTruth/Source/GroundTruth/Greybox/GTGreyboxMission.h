#pragma once

// Mission loading for the Gate 1 greybox: Config/missions.json (schema "groundtruth.missions/1", written by WS4's
// Scripts/world_gen_missions.py) to an FGTMissionSpec plus the ground and floor rasters in the flight core's ENU frame.
//
// Plain C++ and header-only (no Unreal types, no file IO of its own: the caller supplies a file reader), so the loader is
// tested without the editor. A small JSON reader lives here so that the loader can be tested; it handles the JSON subset
// that missions.json uses and rejects anything malformed.
//
// Frames. The rasters and every ENU number in missions.json (start, goal, route, radar) are in the frame F at the floor
// header's mesh_origin ("DataFrame"). A synthetic floor is REHOSTED: translated to the mission's placeholder origin,
// horizontally and vertically (missions.json floor.anchor). "WorldFrame" is the frame at that anchor and
// WorldHeightOffsetM = anchor.height_m - header_mesh_origin.height_m, so a core position (E, N, Z) lands at
//     WorldFrame.CoreToLatLon(E, N, Z + WorldHeightOffsetM)   and ellipsoidal height Z + WorldHeightOffsetM.
// For a native floor the anchor is the header's mesh_origin and the offset is zero.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "Arcade/GTArcadeDifficulty.h"
#include "Arcade/GTArcadeGateSize.h"
#include "Flight/GTAircraft.h"
#include "Flight/GTCorridor.h"
#include "Flight/GTMission.h"
#include "Flight/GTQueries.h"
#include "Greybox/GTFloorShape.h"
#include "Radar/GTHeightGridIO.h"

// ---------------------------------------------------------------------------------------------------------------------
// Minimal JSON
// ---------------------------------------------------------------------------------------------------------------------

class FGTJsonValue
{
public:
	enum class EType : uint8_t { Null, Bool, Number, String, Array, Object };

	EType Type = EType::Null;
	bool BoolValue = false;
	double NumberValue = 0.0;
	std::string StringValue;
	std::vector<FGTJsonValue> Items;       // array elements, or object member values
	std::vector<std::string> Keys;         // object member names, parallel to Items

	bool IsObject() const { return Type == EType::Object; }
	bool IsArray() const { return Type == EType::Array; }
	bool IsNumber() const { return Type == EType::Number; }
	bool IsString() const { return Type == EType::String; }

	/** Object member by name, or null. */
	const FGTJsonValue* Find(const std::string& Key) const
	{
		if (Type != EType::Object) { return nullptr; }
		for (size_t I = 0; I < Keys.size(); ++I)
		{
			if (Keys[I] == Key) { return &Items[I]; }
		}
		return nullptr;
	}
	/** Follows a chain of object keys. */
	const FGTJsonValue* FindPath(std::initializer_list<const char*> Path) const
	{
		const FGTJsonValue* Node = this;
		for (const char* Key : Path)
		{
			Node = Node ? Node->Find(Key) : nullptr;
		}
		return Node;
	}
	bool GetNumber(const std::string& Key, double& Out) const
	{
		const FGTJsonValue* V = Find(Key);
		if (!V || V->Type != EType::Number) { return false; }
		Out = V->NumberValue;
		return true;
	}
	bool GetString(const std::string& Key, std::string& Out) const
	{
		const FGTJsonValue* V = Find(Key);
		if (!V || V->Type != EType::String) { return false; }
		Out = V->StringValue;
		return true;
	}
	bool GetBool(const std::string& Key, bool& Out) const
	{
		const FGTJsonValue* V = Find(Key);
		if (!V || V->Type != EType::Bool) { return false; }
		Out = V->BoolValue;
		return true;
	}
	/** Array of exactly two numbers, such as enu_m. */
	bool AsPair(double& OutA, double& OutB) const
	{
		if (Type != EType::Array || Items.size() < 2 || Items[0].Type != EType::Number || Items[1].Type != EType::Number) { return false; }
		OutA = Items[0].NumberValue;
		OutB = Items[1].NumberValue;
		return true;
	}
};

namespace GTJsonDetail
{
	struct FParser
	{
		const char* P = nullptr;
		const char* End = nullptr;
		const char* Begin = nullptr;
		std::string Error;

		bool Fail(const char* Message)
		{
			if (Error.empty())
			{
				Error = std::string(Message) + " at byte " + std::to_string(static_cast<long long>(P - Begin));
			}
			return false;
		}
		void SkipWhite()
		{
			while (P < End && (*P == ' ' || *P == '\t' || *P == '\n' || *P == '\r')) { ++P; }
		}
		bool Literal(const char* Text)
		{
			const size_t N = std::char_traits<char>::length(Text);
			if (static_cast<size_t>(End - P) < N || std::char_traits<char>::compare(P, Text, N) != 0) { return false; }
			P += N;
			return true;
		}
		static void AppendUtf8(std::string& Out, uint32_t Code)
		{
			if (Code < 0x80) { Out += static_cast<char>(Code); }
			else if (Code < 0x800) { Out += static_cast<char>(0xC0 | (Code >> 6)); Out += static_cast<char>(0x80 | (Code & 0x3F)); }
			else { Out += static_cast<char>(0xE0 | (Code >> 12)); Out += static_cast<char>(0x80 | ((Code >> 6) & 0x3F)); Out += static_cast<char>(0x80 | (Code & 0x3F)); }
		}
		bool ParseString(std::string& Out)
		{
			if (P >= End || *P != '"') { return Fail("expected a string"); }
			++P;
			Out.clear();
			while (P < End)
			{
				const char C = *P++;
				if (C == '"') { return true; }
				if (static_cast<unsigned char>(C) < 0x20) { return Fail("control character in string"); }
				if (C != '\\') { Out += C; continue; }
				if (P >= End) { break; }
				const char E = *P++;
				switch (E)
				{
				case '"': Out += '"'; break;
				case '\\': Out += '\\'; break;
				case '/': Out += '/'; break;
				case 'b': Out += '\b'; break;
				case 'f': Out += '\f'; break;
				case 'n': Out += '\n'; break;
				case 'r': Out += '\r'; break;
				case 't': Out += '\t'; break;
				case 'u':
				{
					if (End - P < 4) { return Fail("short \\u escape"); }
					uint32_t Code = 0;
					for (int I = 0; I < 4; ++I)
					{
						const char H = *P++;
						Code <<= 4;
						if (H >= '0' && H <= '9') { Code |= static_cast<uint32_t>(H - '0'); }
						else if (H >= 'a' && H <= 'f') { Code |= static_cast<uint32_t>(H - 'a' + 10); }
						else if (H >= 'A' && H <= 'F') { Code |= static_cast<uint32_t>(H - 'A' + 10); }
						else { return Fail("bad \\u escape"); }
					}
					AppendUtf8(Out, (Code >= 0xD800 && Code <= 0xDFFF) ? 0xFFFDu : Code);
					break;
				}
				default: return Fail("bad escape");
				}
			}
			return Fail("unterminated string");
		}
		bool ParseNumber(double& Out)
		{
			const char* Start = P;
			while (P < End && ((*P >= '0' && *P <= '9') || *P == '-' || *P == '+' || *P == '.' || *P == 'e' || *P == 'E')) { ++P; }
			if (P == Start) { return Fail("expected a value"); }
			const std::string Text(Start, P);
			char* Stop = nullptr;
			Out = std::strtod(Text.c_str(), &Stop);
			if (Stop != Text.c_str() + Text.size() || !std::isfinite(Out)) { return Fail("bad number"); }
			return true;
		}
		bool ParseValue(FGTJsonValue& Out, int Depth)
		{
			if (Depth > 64) { return Fail("nesting too deep"); }
			SkipWhite();
			if (P >= End) { return Fail("unexpected end of input"); }
			Out = FGTJsonValue();
			const char C = *P;
			if (C == '{')
			{
				++P;
				Out.Type = FGTJsonValue::EType::Object;
				SkipWhite();
				if (P < End && *P == '}') { ++P; return true; }
				for (;;)
				{
					SkipWhite();
					std::string Key;
					if (!ParseString(Key)) { return false; }
					SkipWhite();
					if (P >= End || *P != ':') { return Fail("expected ':'"); }
					++P;
					FGTJsonValue Member;
					if (!ParseValue(Member, Depth + 1)) { return false; }
					Out.Keys.push_back(std::move(Key));
					Out.Items.push_back(std::move(Member));
					SkipWhite();
					if (P < End && *P == ',') { ++P; continue; }
					if (P < End && *P == '}') { ++P; return true; }
					return Fail("expected ',' or '}'");
				}
			}
			if (C == '[')
			{
				++P;
				Out.Type = FGTJsonValue::EType::Array;
				SkipWhite();
				if (P < End && *P == ']') { ++P; return true; }
				for (;;)
				{
					FGTJsonValue Element;
					if (!ParseValue(Element, Depth + 1)) { return false; }
					Out.Items.push_back(std::move(Element));
					SkipWhite();
					if (P < End && *P == ',') { ++P; continue; }
					if (P < End && *P == ']') { ++P; return true; }
					return Fail("expected ',' or ']'");
				}
			}
			if (C == '"') { Out.Type = FGTJsonValue::EType::String; return ParseString(Out.StringValue); }
			if (C == 't') { if (!Literal("true")) { return Fail("bad literal"); } Out.Type = FGTJsonValue::EType::Bool; Out.BoolValue = true; return true; }
			if (C == 'f') { if (!Literal("false")) { return Fail("bad literal"); } Out.Type = FGTJsonValue::EType::Bool; Out.BoolValue = false; return true; }
			if (C == 'n') { if (!Literal("null")) { return Fail("bad literal"); } Out.Type = FGTJsonValue::EType::Null; return true; }
			Out.Type = FGTJsonValue::EType::Number;
			return ParseNumber(Out.NumberValue);
		}
	};
}

/** Parses a complete JSON document. False with Error set on any syntax error or trailing junk. */
inline bool GTParseJson(const std::string& Text, FGTJsonValue& Out, std::string& Error)
{
	GTJsonDetail::FParser Parser;
	Parser.Begin = Text.data();
	Parser.P = Text.data();
	Parser.End = Text.data() + Text.size();
	FGTJsonValue Value;
	if (!Parser.ParseValue(Value, 0))
	{
		Error = Parser.Error;
		return false;
	}
	Parser.SkipWhite();
	if (Parser.P != Parser.End)
	{
		Parser.Fail("unexpected text after the document");
		Error = Parser.Error;
		return false;
	}
	Out = std::move(Value);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Mission
// ---------------------------------------------------------------------------------------------------------------------

/** Reads a file by path relative to the project folder (for example "Content/GroundTruthData/RadarFloor/..."). */
using FGTReadProjectFile = std::function<bool(const std::string& ProjectRelativePath, std::vector<uint8_t>& OutBytes)>;

/**
 * Measured route facts (missions.json "route_facts", written by Scripts/world_gen_missions.py from the baked route profile) and the thresholds above
 * which the visitor screens may claim them (missions.json defaults.route_claims). A fact that is not in the data is negative here and never claimed.
 */
struct FGTRouteFacts
{
	bool bKnown = false;
	double CrestM = -1.0;
	double DropM = -1.0;
	int Bends = -1;
	int ExposedStretches = -1;
};

struct FGTRouteClaimThresholds
{
	double CrestMinM = 15.0;
	double DropMinM = 50.0;
	int BendsMin = 3;
	int ExposedStretchesMin = 1;
	int GatesMin = 1;
};

/** The visitor-facing route claims, in order ("6 bends", "a 30 m crest", "a 237 m drop", "6 optional gates"), each made only
 *  from a measured number at or above its threshold. GateCount is the number of gates actually loaded for the run. */
inline std::vector<std::string> GTRouteClaims(const FGTRouteFacts& F, const FGTRouteClaimThresholds& T, int GateCount)
{
	std::vector<std::string> Out;
	auto Whole = [](double V) { return std::to_string(static_cast<long long>(std::llround(V))); };
	if (F.bKnown && F.Bends >= T.BendsMin) { Out.push_back(std::to_string(F.Bends) + " bends"); }
	if (F.bKnown && F.CrestM >= T.CrestMinM) { Out.push_back("a " + Whole(F.CrestM) + " m crest"); }
	if (F.bKnown && F.DropM >= T.DropMinM) { Out.push_back("a " + Whole(F.DropM) + " m drop"); }
	// Exposed stretches are measured at an assumed 40 m flight height, so they are NOT claimed to a visitor (a pilot at 22 m may never be seen; the
	// orchestrator's decision, 2026-11-09). If they come back, the wording must say "at 40 m". The fact stays in the data (ExposedStretches).
	if (GateCount >= T.GatesMin && GateCount > 0) { Out.push_back(std::to_string(GateCount) + (GateCount == 1 ? " optional gate" : " optional gates")); }
	return Out;
}

/** Mission "lighting" block (missions.json): where and when the sun sits, applied to the level's CesiumSunSky at run time (GTFlyLookSubsystem::ApplyMission). */
struct FGTMissionLighting
{
	bool bPresent = false;
	double TimeZone = 0.0;
	double SolarTime = 12.0;
	int Day = 1;
	int Month = 1;
	int Year = 2026;
	bool bUseDaylightSaving = false;
	/** Optional volumetric cloud layer for this mission (lighting.clouds_bottom_km / clouds_height_km, km above the ellipsoid); bottom <= 0 means no clouds. */
	double CloudBottomKm = -1.0;
	double CloudHeightKm = 3.0;
	/**
	 * WINDOWS-FIX 2026-11-29. Optional lighting.fog_ref_height_m (absolute WGS84 ellipsoidal metres): the height at which the level's exponential height fog has its authored
	 * density. The maps bake that fog (density 0.0008, falloff 0.05: twice as dense every 200 m of descent) for a level whose origin sits near the ground, but the packaged build
	 * snaps the georeference to the mission anchor, so a mission that dives far below its anchor (Lauterbrunnen: 1,235 m) flew the last kilometres in a fog 30 to 60 times denser than
	 * authored. A mission that sets this moves the fog's reference height to it (GTFlyLookSubsystem::SetFogReference); missions that do not keep the map as baked.
	 */
	bool bHasFogRef = false;
	double FogRefHeightM = 0.0;
};

/** Parses the optional "lighting" object of a mission node. Needs time_zone and solar_time; day/month/year/use_daylight_saving_time default as in FGTMissionLighting; clouds_bottom_km / clouds_height_km / fog_ref_height_m are optional. */
inline FGTMissionLighting GTParseMissionLighting(const FGTJsonValue& MissionNode)
{
	FGTMissionLighting L;
	const FGTJsonValue* Node = MissionNode.Find("lighting");
	double V = 0.0;
	if (!Node || !Node->IsObject() || !Node->GetNumber("time_zone", L.TimeZone) || !Node->GetNumber("solar_time", L.SolarTime)) { return L; }
	if (L.SolarTime < 0.0 || L.SolarTime >= 24.0 || L.TimeZone < -12.0 || L.TimeZone > 14.0) { return L; }
	if (Node->GetNumber("day", V) && V >= 1.0 && V <= 31.0) { L.Day = static_cast<int>(V); }
	if (Node->GetNumber("month", V) && V >= 1.0 && V <= 12.0) { L.Month = static_cast<int>(V); }
	if (Node->GetNumber("year", V) && V >= 1900.0 && V <= 2200.0) { L.Year = static_cast<int>(V); }
	Node->GetBool("use_daylight_saving_time", L.bUseDaylightSaving);
	if (Node->GetNumber("clouds_bottom_km", V) && V > 0.0 && V <= 20.0) { L.CloudBottomKm = V; }
	if (Node->GetNumber("clouds_height_km", V) && V >= 0.2 && V <= 10.0) { L.CloudHeightKm = V; }
	if (Node->GetNumber("fog_ref_height_m", V) && std::isfinite(V) && V > -500.0 && V < 9000.0) { L.bHasFogRef = true; L.FogRefHeightM = V; }
	L.bPresent = true;
	return L;
}

struct FGTGreyboxMission
{
	std::string MissionId;
	std::string Name;
	/** The truthful-labelling line from the mission data (synthetic and illustrative, or the real-data equivalent). */
	std::string Label;
	std::string LeaderboardId;
	bool bSynthetic = true;

	/** Frame of the rasters and of every ENU number in the mission (the floor header's mesh_origin). */
	FGTEnuFrame DataFrame;
	/** Frame at floor.anchor, where that mesh_origin sits in the world. */
	FGTEnuFrame WorldFrame;
	double WorldHeightOffsetM = 0.0;
	/** The georeference origin the map is built around (mission "origin"), for a sanity check against the level. */
	bool bHasMapOrigin = false;
	double MapOriginLatDeg = 0.0;
	double MapOriginLonDeg = 0.0;
	double MapOriginHeightM = 0.0;

	FGTHeightGrid Ground;
	FGTHeightGrid Floor;
	/** The floor.shape block (bias and exposed-stretch caps) that was applied to Floor after loading, empty when the mission has none (GTFloorShape.h). */
	FGTFloorShape FloorShape;
	/** Mission "lighting" block; bPresent false when the mission has none. */
	FGTMissionLighting Lighting;
	/** [Gemini GEM-33] Optional per-mission aircraft flight tuning ("aircraft_tuning" JSON block) overriding GTGetAircraftSpec(Aircraft) for this mission only. */
	bool bHasAircraftTuning = false;
	FGTAircraftSpec AircraftTuning;
	const FGTAircraftSpec* GetSpecOverride() const { return bHasAircraftTuning ? &AircraftTuning : nullptr; }
	FGTMissionSpec Spec;

	bool bHasRadar = false;
	double RadarEastM = 0.0;
	double RadarNorthM = 0.0;
	double RadarMaxRangeM = 0.0;

	/** Relay site (the objective): mission "relay.enu_m". Falls back to the goal when the mission has none. */
	bool bHasRelay = false;
	double RelayEastM = 0.0;
	double RelayNorthM = 0.0;
	double RelayPrewarmDistanceM = 0.0;

	/** Canyon corridor from the mission's "corridor" block (Docs/GroundTruth/RADAR_FLOOR.md 15.6), when it has a valid one. Missions without one run as before. */
	bool bHasCorridor = false;
	FGTCorridor Corridor;
	/** Why a present but invalid corridor block was ignored (empty when there is none or it loaded). */
	std::string CorridorError;
	/** Where the corridor came from: "" (none), "inline" (a "corridor" block in missions.json) or the project-relative path of the gt-radar corridor file. */
	std::string CorridorSource;
	/** Flight height above ground whose half widths and wall heights were taken from a gt-radar corridor file (0 for an inline block). */
	double CorridorLevelAglM = 0.0;

	/** Optional gates (Scoring/GTGates.h), copied into Spec.Gates. Source: "" (none), "inline" (a "gates" block in the mission) or the
	 *  project-relative path of the gates file (floor.gates_file, else the sidecar <floor.dir>/<mission_id>_gates.json). Missing gates are not an
	 *  error; an invalid block or file is reported in GatesError and the mission flies without gates. bGatesFixture: the file says it is a test fixture. */
	std::string GatesSource;
	std::string GatesError;
	bool bGatesFixture = false;
	/** Measured route facts and the claim thresholds (see GTRouteClaims). */
	FGTRouteFacts RouteFacts;
	FGTRouteClaimThresholds RouteClaims;
	/** Largest difference between a gate file's own absolute height (height_abs_m, when given) and ground + height_agl_m from our raster, metres. */
	double GatesHeightCheckM = 0.0;

	std::string TerrainText;
	/** Visitor-facing name: mission "display_name", else the terrain type trimmed (GTVisitorMissionName). */
	std::string DisplayName;
	std::string Status;
	double RouteLengthM = 0.0;
	/** Data credit that must stay on screen (Cesium World Terrain and so on) when the mission has one; read from "attribution". */
	std::string Attribution;
};

enum class EGTCorridorLoad : uint8_t { Absent, Loaded, Invalid };

/** Reads an "assist" object ({warn_s, alert_s, near_miss_s, restitution, speed_loss}) into the corridor. False with Error when the times are out of order. */
inline bool GTReadCorridorAssist(const FGTJsonValue& A, FGTCorridor& Built, std::string& Error)
{
	double V = 0.0;
	if (A.GetNumber("warn_s", V) && V > 0.0) { Built.Assist.WarnSeconds = V; }
	if (A.GetNumber("alert_s", V) && V > 0.0) { Built.Assist.AlertSeconds = V; }
	if (A.GetNumber("near_miss_s", V) && V > 0.0) { Built.Assist.NearMissSeconds = V; }
	if (A.GetNumber("restitution", V) && V >= 0.0 && V <= 1.0) { Built.Assist.Restitution = V; }
	if (A.GetNumber("speed_loss", V) && V >= 0.0 && V < 1.0) { Built.Assist.SpeedLoss = V; }
	if (!(Built.Assist.NearMissSeconds < Built.Assist.AlertSeconds && Built.Assist.AlertSeconds < Built.Assist.WarnSeconds)) { Error = "corridor assist times must satisfy near_miss_s < alert_s < warn_s"; return false; }
	return true;
}

/**
 * Reads a mission's optional "corridor" block:
 *   "corridor": { "centreline_enu_m": [[e, n], ...],    (or "centreline" with "frame": "enu" (default) or "lonlat")
 *                 "stations": [ {"s_m", "ground_m", "half_left_m", "half_right_m", "wall_left_m", "wall_right_m", "radius_m"}, ... ],
 *                 "agl_ref_m": 40, "assist": {"warn_s", "alert_s", "near_miss_s", "restitution", "speed_loss"} }
 * All in the mission's local ENU frame (the floor header's mesh_origin), the same frame as the route. Absent block: EGTCorridorLoad::Absent and
 * nothing is written. A block that does not validate: Invalid with Error; the caller flies without a corridor and logs it.
 * DataFrame is only needed for a lon/lat centreline.
 */
inline EGTCorridorLoad GTLoadCorridorBlock(const FGTJsonValue& MissionNode, const FGTEnuFrame& DataFrame, FGTCorridor& Out, std::string& Error)
{
	Error.clear();
	const FGTJsonValue* Block = MissionNode.Find("corridor");
	if (!Block) { return EGTCorridorLoad::Absent; }
	if (!Block->IsObject()) { Error = "corridor is not an object"; return EGTCorridorLoad::Invalid; }
	const FGTJsonValue* Line = Block->Find("centreline_enu_m");
	bool bLonLat = false;
	if (!Line)
	{
		Line = Block->Find("centreline");
		std::string Frame;
		if (Block->GetString("frame", Frame) && Frame == "lonlat") { bLonLat = true; }
	}
	if (!Line || !Line->IsArray()) { Error = "corridor has no centreline_enu_m (or centreline) array"; return EGTCorridorLoad::Invalid; }
	std::vector<FGTRoutePoint> Centreline;
	for (const FGTJsonValue& P : Line->Items)
	{
		double A = 0.0, B = 0.0;
		if (!P.AsPair(A, B)) { Error = "a corridor centreline point is not [a, b]"; return EGTCorridorLoad::Invalid; }
		if (bLonLat)
		{
			double E = 0.0, N = 0.0;
			DataFrame.LlhToCore(B, A, DataFrame.GetHeightM(), E, N);     // [lon, lat]
			Centreline.push_back({E, N});
		}
		else { Centreline.push_back({A, B}); }
	}
	const FGTJsonValue* StationsNode = Block->Find("stations");
	if (!StationsNode || !StationsNode->IsArray()) { Error = "corridor has no stations array"; return EGTCorridorLoad::Invalid; }
	std::vector<FGTCorridorStation> Stations;
	for (const FGTJsonValue& St : StationsNode->Items)
	{
		FGTCorridorStation S;
		if (!St.GetNumber("s_m", S.SM) || !St.GetNumber("half_left_m", S.HalfLeftM) || !St.GetNumber("half_right_m", S.HalfRightM)) { Error = "a corridor station lacks s_m, half_left_m or half_right_m"; return EGTCorridorLoad::Invalid; }
		St.GetNumber("ground_m", S.GroundM);
		St.GetNumber("wall_left_m", S.WallLeftM);
		St.GetNumber("wall_right_m", S.WallRightM);
		St.GetNumber("radius_m", S.RadiusM);
		Stations.push_back(S);
	}
	FGTCorridor Built;
	if (!Built.Build(Centreline, std::move(Stations), Error)) { return EGTCorridorLoad::Invalid; }
	Block->GetNumber("agl_ref_m", Built.AglRefM);
	if (const FGTJsonValue* A = Block->Find("assist"))
	{
		if (!GTReadCorridorAssist(*A, Built, Error)) { return EGTCorridorLoad::Invalid; }
	}
	Out = std::move(Built);
	return EGTCorridorLoad::Loaded;
}

/**
 * Reads gt-radar's corridor file, format "groundtruth.corridor/1" (Docs/GroundTruth/RADAR_FLOOR.md 16.3): one JSON per mission in the same ENU
 * frame as the floor ("stations": parallel arrays s_m, east_m, north_m, ground_m; "levels": one entry per flight height with half_left_m,
 * half_right_m, wall_left_m, wall_right_m arrays). The flight model keeps ONE width per station, so the level whose agl_m is closest to
 * LevelAglM is taken (the flight height the mission is designed around); the centreline is the stations' own east_m/north_m. A side that is
 * open (no wall within reach) has wall height 0 in the file, so it never blocks. Never Google geometry: the file is baked from our own raster.
 */
inline EGTCorridorLoad GTLoadCorridorFile(const FGTJsonValue& Doc, double LevelAglM, FGTCorridor& Out, std::string& Error, double* OutChosenLevelAglM = nullptr)
{
	Error.clear();
	std::string Schema;
	if (!Doc.IsObject() || !Doc.GetString("schema", Schema) || Schema != "groundtruth.corridor/1") { Error = "corridor file: schema is not groundtruth.corridor/1"; return EGTCorridorLoad::Invalid; }
	const FGTJsonValue* StationsNode = Doc.Find("stations");
	const FGTJsonValue* LevelsNode = Doc.Find("levels");
	if (!StationsNode || !StationsNode->IsObject() || !LevelsNode || !LevelsNode->IsArray() || LevelsNode->Items.empty()) { Error = "corridor file: no stations object or no levels"; return EGTCorridorLoad::Invalid; }
	const FGTJsonValue* S = StationsNode->Find("s_m");
	const FGTJsonValue* E = StationsNode->Find("east_m");
	const FGTJsonValue* N = StationsNode->Find("north_m");
	const FGTJsonValue* G = StationsNode->Find("ground_m");
	if (!S || !E || !N || !G || !S->IsArray() || !E->IsArray() || !N->IsArray() || !G->IsArray()) { Error = "corridor file: stations needs the arrays s_m, east_m, north_m, ground_m"; return EGTCorridorLoad::Invalid; }
	const FGTJsonValue* R = StationsNode->Find("radius_m");
	const size_t Count = S->Items.size();
	if (Count < 2 || E->Items.size() != Count || N->Items.size() != Count || G->Items.size() != Count) { Error = "corridor file: the station arrays differ in length (or fewer than two stations)"; return EGTCorridorLoad::Invalid; }

	// The level closest to the wanted flight height (the first of equal distances).
	const FGTJsonValue* Level = nullptr;
	double ChosenAgl = 0.0;
	for (const FGTJsonValue& L : LevelsNode->Items)
	{
		double Agl = 0.0;
		if (!L.IsObject() || !L.GetNumber("agl_m", Agl)) { Error = "corridor file: a level has no agl_m"; return EGTCorridorLoad::Invalid; }
		if (!Level || std::fabs(Agl - LevelAglM) < std::fabs(ChosenAgl - LevelAglM)) { Level = &L; ChosenAgl = Agl; }
	}
	const FGTJsonValue* HL = Level->Find("half_left_m");
	const FGTJsonValue* HR = Level->Find("half_right_m");
	const FGTJsonValue* WL = Level->Find("wall_left_m");
	const FGTJsonValue* WR = Level->Find("wall_right_m");
	if (!HL || !HR || !WL || !WR || HL->Items.size() != Count || HR->Items.size() != Count || WL->Items.size() != Count || WR->Items.size() != Count)
	{
		Error = "corridor file: a level needs half_left_m, half_right_m, wall_left_m and wall_right_m with one value per station";
		return EGTCorridorLoad::Invalid;
	}
	std::vector<FGTRoutePoint> Centreline;
	std::vector<FGTCorridorStation> Stations;
	for (size_t I = 0; I < Count; ++I)
	{
		if (!S->Items[I].IsNumber() || !E->Items[I].IsNumber() || !N->Items[I].IsNumber() || !G->Items[I].IsNumber() ||
			!HL->Items[I].IsNumber() || !HR->Items[I].IsNumber() || !WL->Items[I].IsNumber() || !WR->Items[I].IsNumber())
		{
			Error = "corridor file: a station value is not a number";
			return EGTCorridorLoad::Invalid;
		}
		Centreline.push_back({E->Items[I].NumberValue, N->Items[I].NumberValue});
		FGTCorridorStation St;
		St.SM = S->Items[I].NumberValue;
		St.GroundM = G->Items[I].NumberValue;
		St.HalfLeftM = HL->Items[I].NumberValue;
		St.HalfRightM = HR->Items[I].NumberValue;
		St.WallLeftM = WL->Items[I].NumberValue;
		St.WallRightM = WR->Items[I].NumberValue;
		if (R && R->IsArray() && I < R->Items.size() && R->Items[I].IsNumber()) { St.RadiusM = R->Items[I].NumberValue; }   // null = straight
		Stations.push_back(St);
	}
	FGTCorridor Built;
	if (!Built.Build(Centreline, std::move(Stations), Error)) { return EGTCorridorLoad::Invalid; }
	Built.AglRefM = ChosenAgl;
	if (const FGTJsonValue* A = Doc.Find("assist"))
	{
		if (!GTReadCorridorAssist(*A, Built, Error)) { return EGTCorridorLoad::Invalid; }
	}
	if (OutChosenLevelAglM) { *OutChosenLevelAglM = ChosenAgl; }
	Out = std::move(Built);
	return EGTCorridorLoad::Loaded;
}

// ---------------------------------------------------------------------------------------------------------------------
// Gates (format groundtruth.gates/1, RADAR_FLOOR.md section 18; or an inline mission "gates" block of the same shape)
// ---------------------------------------------------------------------------------------------------------------------

enum class EGTGatesLoad : uint8_t { Absent, Loaded, Invalid };

/**
 * Reads gates from a "groundtruth.gates/1" document ({schema, gates: [...], fixture?}) or from an inline block (an object with a "gates" array,
 * schema optional, or the array itself). Each gate: id (number or string), s_m, offset_m, height_agl_m, radius_m (default 18), position_enu_m
 * [e, n, u] in the mission's mesh frame (e and n are used; u is relative to the frame origin and carries earth curvature, so it is NOT the core's
 * absolute height), forward_unit [e, n, u] (default: along the nearest route segment). The gate centre's height in the flight core is our own
 * ground raster at (e, n) plus height_agl_m, the datum the aircraft flies in. Gates are sorted by s_m. Absent: no "gates" at all, or none listed.
 */
inline EGTGatesLoad GTLoadGates(const FGTJsonValue& Node, const FGTHeightGrid& Ground, const std::vector<FGTRoutePoint>& Route, std::vector<FGTGate>& Out,
	std::string& Error, bool* bOutFixture = nullptr, double* OutHeightCheckM = nullptr)
{
	Out.clear();
	if (bOutFixture) { *bOutFixture = false; }
	if (OutHeightCheckM) { *OutHeightCheckM = 0.0; }
	const FGTJsonValue* List = Node.IsArray() ? &Node : Node.Find("gates");
	if (!List) { return EGTGatesLoad::Absent; }
	if (Node.IsObject())
	{
		std::string Schema;
		if (Node.GetString("schema", Schema) && Schema != "groundtruth.gates/1") { Error = "gates: schema is not groundtruth.gates/1"; return EGTGatesLoad::Invalid; }
		bool bFixture = false;
		if (bOutFixture && Node.GetBool("fixture", bFixture)) { *bOutFixture = bFixture; }
	}
	if (!List->IsArray()) { Error = "gates is not an array"; return EGTGatesLoad::Invalid; }
	std::vector<FGTGate> Gates;
	double WorstCheck = 0.0;
	for (size_t I = 0; I < List->Items.size(); ++I)
	{
		const FGTJsonValue& G = List->Items[I];
		if (!G.IsObject()) { Error = "a gate is not an object"; return EGTGatesLoad::Invalid; }
		FGTGate Gate;
		if (const FGTJsonValue* Id = G.Find("id"))
		{
			if (Id->IsString()) { Gate.Id = Id->StringValue; }
			else if (Id->IsNumber()) { Gate.Id = std::to_string(static_cast<long long>(std::llround(Id->NumberValue))); }
		}
		if (Gate.Id.empty()) { Gate.Id = std::to_string(I + 1); }
		const FGTJsonValue* Pos = G.Find("position_enu_m");
		if (!Pos || !Pos->IsArray() || Pos->Items.size() < 2 || !Pos->Items[0].IsNumber() || !Pos->Items[1].IsNumber())
		{
			Error = "gate " + Gate.Id + ": position_enu_m must be [e, n, u]";
			return EGTGatesLoad::Invalid;
		}
		if (!G.GetNumber("height_agl_m", Gate.HeightAglM)) { Error = "gate " + Gate.Id + ": no height_agl_m"; return EGTGatesLoad::Invalid; }
		G.GetNumber("s_m", Gate.SM);
		G.GetNumber("offset_m", Gate.OffsetM);
		double Radius = 18.0;
		G.GetNumber("radius_m", Radius);
		if (!(Radius > 0.5 && Radius < 1000.0)) { Error = "gate " + Gate.Id + ": radius_m out of range"; return EGTGatesLoad::Invalid; }
		Gate.RadiusM = Radius;
		const double E = Pos->Items[0].NumberValue, N = Pos->Items[1].NumberValue;
		double GroundHere = 0.0;
		if (!std::isfinite(E) || !std::isfinite(N) || !Ground.Sample(E, N, GroundHere)) { Error = "gate " + Gate.Id + ": position is outside the ground raster"; return EGTGatesLoad::Invalid; }
		if (!std::isfinite(Gate.HeightAglM) || Gate.HeightAglM < 0.0) { Error = "gate " + Gate.Id + ": height_agl_m is not a height above ground"; return EGTGatesLoad::Invalid; }
		Gate.CentreM = FGTVec3(E, N, GroundHere + Gate.HeightAglM);
		double Abs = 0.0;
		if (G.GetNumber("height_abs_m", Abs)) { WorstCheck = std::max(WorstCheck, std::fabs(Abs - Gate.CentreM.Z)); }
		FGTVec3 Forward;
		const FGTJsonValue* F = G.Find("forward_unit");
		if (F && F->IsArray() && F->Items.size() >= 2 && F->Items[0].IsNumber() && F->Items[1].IsNumber())
		{
			Forward = FGTVec3(F->Items[0].NumberValue, F->Items[1].NumberValue, F->Items.size() >= 3 && F->Items[2].IsNumber() ? F->Items[2].NumberValue : 0.0);
		}
		else if (Route.size() >= 2)
		{
			double Best = 1.e300;
			for (size_t K = 0; K + 1 < Route.size(); ++K)
			{
				const double Mx = 0.5 * (Route[K].EastM + Route[K + 1].EastM), My = 0.5 * (Route[K].NorthM + Route[K + 1].NorthM);
				const double D2 = (Mx - E) * (Mx - E) + (My - N) * (My - N);
				if (D2 < Best) { Best = D2; Forward = FGTVec3(Route[K + 1].EastM - Route[K].EastM, Route[K + 1].NorthM - Route[K].NorthM, 0.0); }
			}
		}
		if (Forward.ContainsNaN() || Forward.Size() < 1.e-6) { Error = "gate " + Gate.Id + ": no forward_unit and no route to take it from"; return EGTGatesLoad::Invalid; }
		Gate.Forward = Forward.GetSafeNormal();
		Gates.push_back(Gate);
	}
	std::stable_sort(Gates.begin(), Gates.end(), [](const FGTGate& A, const FGTGate& B) { return A.SM < B.SM; });
	Out = std::move(Gates);
	if (OutHeightCheckM) { *OutHeightCheckM = WorstCheck; }
	return Out.empty() ? EGTGatesLoad::Absent : EGTGatesLoad::Loaded;
}

/**
 * Visitor-facing mission name: the mission's own display_name when it has one; otherwise its terrain type with any "(...)" removed and cut
 * at " with " or a comma ("fjord head with open bends (Cesium World Terrain)" gives "Fjord head"), first letter capitalised. Never the
 * developer label.
 */
inline std::string GTVisitorMissionName(const std::string& DisplayName, const std::string& TerrainType)
{
	std::string Name = !DisplayName.empty() ? DisplayName : TerrainType;
	if (DisplayName.empty())
	{
		for (size_t Open = Name.find('('); Open != std::string::npos; Open = Name.find('('))
		{
			const size_t Close = Name.find(')', Open);
			Name.erase(Open, Close == std::string::npos ? std::string::npos : Close - Open + 1);
		}
		for (const char* Cut : {" with ", ","})
		{
			const size_t At = Name.find(Cut);
			if (At != std::string::npos) { Name.erase(At); }
		}
	}
	while (!Name.empty() && Name.back() == ' ') { Name.pop_back(); }
	while (!Name.empty() && Name.front() == ' ') { Name.erase(0, 1); }
	if (!Name.empty() && Name[0] >= 'a' && Name[0] <= 'z') { Name[0] = static_cast<char>(Name[0] - 32); }
	return Name.empty() ? std::string("Mission") : Name;
}

/** One mission as listed in missions.json, without loading its rasters (for the aircraft cards and the mission choice). */
struct FGTMissionListing
{
	std::string MissionId;
	std::string AircraftId;
	std::string Name;
	std::string TerrainText;
	/** Visitor-facing place name: the mission's display_name, else its terrain type trimmed (GTVisitorMissionName). */
	std::string DisplayName;
	std::string Status;
	bool bSynthetic = true;
	double RouteLengthM = 0.0;
	double ParSeconds = 0.0;
	bool bHasRelay = false;
	/** Mission origin (missions.json "origin" lat/lon, degrees): where the globe picker puts this mission's pin. */
	bool bHasOrigin = false;
	double OriginLatDeg = 0.0;
	double OriginLonDeg = 0.0;
	double OriginHeightM = 0.0;   // origin height above the ellipsoid (2026-11-30: the Choose/Brief terrain prestream aims its virtual cameras with it)
	/** missions.json "start" (east/north from the origin, ground height, heading): where the run begins; the prestream looks at it before the mission loads. */
	bool bHasStart = false;
	double StartEastM = 0.0;
	double StartNorthM = 0.0;
	double StartGroundM = 0.0;
	double StartHeadingDeg = 0.0;
	/** Optional "pin_label" (e.g. "TR-02 FJORD SHADOW"); empty = use DisplayName. */
	std::string PinLabel;
	/** Only set when the listing was asked to include hidden missions. */
	bool bHidden = false;
};

namespace GTMissionDetail
{
	inline bool EqualsNoCase(const std::string& A, const char* B)
	{
		const size_t N = std::char_traits<char>::length(B);
		if (A.size() != N) { return false; }
		for (size_t I = 0; I < N; ++I)
		{
			const char X = A[I] >= 'a' && A[I] <= 'z' ? static_cast<char>(A[I] - 32) : A[I];
			const char Y = B[I] >= 'a' && B[I] <= 'z' ? static_cast<char>(B[I] - 32) : B[I];
			if (X != Y) { return false; }
		}
		return true;
	}

	inline bool ReadOrigin(const FGTJsonValue* Node, double& OutLat, double& OutLon, double& OutHeight)
	{
		return Node && Node->IsObject() && Node->GetNumber("lat", OutLat) && Node->GetNumber("lon", OutLon) && Node->GetNumber("height_m", OutHeight);
	}
}

/**
 * TERRAIN RUN ARCADE seam (Arcade/GTArcadeMissions.h): when set, every reader of missions.json (the listing and the loader below) passes the parsed document through this
 * before using it, so the arcade build swaps in its own long missions (same mission ids, from its own data file) and Config/missions.json stays the booth's. Unset (the
 * booth, the tools and the tests that do not install it): nothing changes.
 */
inline std::function<void(FGTJsonValue&)>& GTMissionsDocumentHook()
{
	static std::function<void(FGTJsonValue&)> Hook;
	return Hook;
}

/**
 * Lists the missions in missions.json, in file order. A mission with "hidden": true (a superseded revision kept for comparison) is left out
 * unless bIncludeHidden: it is never offered to a visitor and never chosen by aircraft, but it can still be loaded by its exact mission_id.
 * False with Error on a bad document.
 */
inline bool GTListGreyboxMissions(const std::string& MissionsJsonText, std::vector<FGTMissionListing>& Out, std::string& Error, bool bIncludeHidden = false)
{
	Out.clear();
	FGTJsonValue Doc;
	if (!GTParseJson(MissionsJsonText, Doc, Error)) { Error = "missions.json: " + Error; return false; }
	if (GTMissionsDocumentHook()) { GTMissionsDocumentHook()(Doc); }   // ARCADE: the long missions (see GTMissionsDocumentHook)
	std::string Schema;
	const FGTJsonValue* Missions = Doc.Find("missions");
	if (!Doc.IsObject() || !Doc.GetString("schema", Schema) || Schema != "groundtruth.missions/1" || !Missions || !Missions->IsArray())
	{
		Error = "missions.json: not a groundtruth.missions/1 document";
		return false;
	}
	for (const FGTJsonValue& M : Missions->Items)
	{
		FGTMissionListing L;
		if (!M.GetString("mission_id", L.MissionId) || !M.GetString("aircraft_id", L.AircraftId)) { continue; }
		M.GetBool("hidden", L.bHidden);
		if (L.bHidden && !bIncludeHidden) { continue; }
		M.GetString("name", L.Name);
		M.GetString("terrain_type", L.TerrainText);
		{
			std::string DisplayText;
			M.GetString("display_name", DisplayText);
			L.DisplayName = GTVisitorMissionName(DisplayText, L.TerrainText);
		}
		M.GetString("status", L.Status);
		M.GetBool("synthetic", L.bSynthetic);
		M.GetNumber("route_length_m", L.RouteLengthM);
		M.GetNumber("par_seconds", L.ParSeconds);
		L.bHasRelay = M.Find("relay") != nullptr;
		{
			double Height = 0.0;
			L.bHasOrigin = GTMissionDetail::ReadOrigin(M.Find("origin"), L.OriginLatDeg, L.OriginLonDeg, Height);
			L.OriginHeightM = Height;
			if (const FGTJsonValue* Start = M.Find("start"))
			{
				L.bHasStart = Start->Find("enu_m") && Start->Find("enu_m")->AsPair(L.StartEastM, L.StartNorthM) && Start->GetNumber("heading_deg", L.StartHeadingDeg);
				if (!Start->GetNumber("ground_abs_m", L.StartGroundM)) { L.StartGroundM = Height; }
			}
			M.GetString("pin_label", L.PinLabel);
		}
		Out.push_back(L);
	}
	return true;
}

/** The mission an aircraft flies: with bPreferReal the first non-synthetic mission for it (a real floor on real terrain), else the first
 *  SYNTHETIC one (the flag is what gt.Flow.PreferSynthetic means; since the real missions are listed first in missions.json, "the first one" would
 *  now be a real mission). Either way it falls back to the first mission of the aircraft. Empty string when the aircraft has none. A mission with status "candidate" is never chosen. A hidden mission is
 *  never in the listing (GTListGreyboxMissions), so it is never chosen here. This is how a real mission added to missions.json is picked up without
 *  code changes. */
inline std::string GTChooseMissionIdForAircraft(const std::vector<FGTMissionListing>& Listing, const std::string& AircraftName, bool bPreferReal)
{
	std::string First;
	for (const FGTMissionListing& L : Listing)
	{
		if (!GTMissionDetail::EqualsNoCase(L.AircraftId, AircraftName.c_str())) { continue; }
		if (L.Status == "candidate") { continue; }     // a candidate location has no built map yet: it is a locked pin on the globe, never an aircraft's default
		if (First.empty()) { First = L.MissionId; }
		if (bPreferReal != L.bSynthetic) { return L.MissionId; }     // prefer real: the first real one; else: the first synthetic one
	}
	return First;
}

/**
 * Loads one mission. Selection: MissionId when it is not empty (exact match on "mission_id"), otherwise a mission whose "aircraft_id"
 * equals AircraftName (case-insensitive): the first real (non-synthetic) one when bPreferReal, else the first. Reads the floor and ground rasters through ReadFile.
 * On failure Out is partly filled and must not be used; Error says what is wrong.
 */
inline bool GTLoadGreyboxMission(const std::string& MissionsJsonText, const FGTReadProjectFile& ReadFile, const std::string& AircraftName, const std::string& MissionId,
	FGTGreyboxMission& Out, std::string& Error, bool bPreferReal = true)
{
	Out = FGTGreyboxMission();
	Error.clear();
	FGTJsonValue Doc;
	std::string ParseError;
	if (!GTParseJson(MissionsJsonText, Doc, ParseError)) { Error = "missions.json: " + ParseError; return false; }
	if (GTMissionsDocumentHook()) { GTMissionsDocumentHook()(Doc); }   // ARCADE: the long missions (see GTMissionsDocumentHook)
	std::string Schema;
	if (!Doc.IsObject() || !Doc.GetString("schema", Schema) || Schema != "groundtruth.missions/1")
	{
		Error = "missions.json: schema is not groundtruth.missions/1";
		return false;
	}
	const FGTJsonValue* Missions = Doc.Find("missions");
	if (!Missions || !Missions->IsArray()) { Error = "missions.json: no missions array"; return false; }

	const FGTJsonValue* Found = nullptr;
	std::string ChosenId = MissionId;
	if (ChosenId.empty())
	{
		// By aircraft: a real (non-synthetic) mission wins over a synthetic one when bPreferReal.
		std::vector<FGTMissionListing> Listing;
		std::string ListError;
		if (GTListGreyboxMissions(MissionsJsonText, Listing, ListError)) { ChosenId = GTChooseMissionIdForAircraft(Listing, AircraftName, bPreferReal); }
	}
	for (const FGTJsonValue& M : Missions->Items)
	{
		std::string Id;
		M.GetString("mission_id", Id);
		if (!ChosenId.empty() && Id == ChosenId)
		{
			Found = &M;
			break;
		}
	}
	if (!Found)
	{
		Error = MissionId.empty() ? "missions.json has no mission for aircraft " + AircraftName : "missions.json has no mission with id " + MissionId;
		return false;
	}
	const FGTJsonValue& M = *Found;

	std::string AircraftText;
	if (!M.GetString("mission_id", Out.MissionId) || !M.GetString("aircraft_id", AircraftText)) { Error = "mission has no mission_id or aircraft_id"; return false; }
	EGTAircraftId Aircraft = EGTAircraftId::Petrel;
	if (!GTAircraftFromString(AircraftText.c_str(), Aircraft)) { Error = "unknown aircraft_id " + AircraftText; return false; }
	M.GetString("name", Out.Name);
	M.GetString("label", Out.Label);
	M.GetString("leaderboard_id", Out.LeaderboardId);
	M.GetString("terrain_type", Out.TerrainText);
	{
		std::string DisplayText;
		M.GetString("display_name", DisplayText);
		Out.DisplayName = GTVisitorMissionName(DisplayText, Out.TerrainText);
	}
	M.GetString("status", Out.Status);
	M.GetNumber("route_length_m", Out.RouteLengthM);
	if (!M.GetString("attribution", Out.Attribution)) { if (const FGTJsonValue* FloorNode = M.Find("floor")) { FloorNode->GetString("attribution", Out.Attribution); } }
	M.GetBool("synthetic", Out.bSynthetic);
	if (const FGTJsonValue* Facts = M.Find("route_facts"))
	{
		Out.RouteFacts.bKnown = Facts->IsObject();
		double V = 0.0;
		if (Facts->GetNumber("crest_m", V)) { Out.RouteFacts.CrestM = V; }
		if (Facts->GetNumber("drop_m", V)) { Out.RouteFacts.DropM = V; }
		if (Facts->GetNumber("bends", V)) { Out.RouteFacts.Bends = static_cast<int>(V); }
		if (Facts->GetNumber("exposed_stretches", V)) { Out.RouteFacts.ExposedStretches = static_cast<int>(V); }
	}
	if (const FGTJsonValue* Claims = Doc.FindPath({"defaults", "route_claims"}))
	{
		double V = 0.0;
		if (Claims->GetNumber("crest_min_m", V)) { Out.RouteClaims.CrestMinM = V; }
		if (Claims->GetNumber("drop_min_m", V)) { Out.RouteClaims.DropMinM = V; }
		if (Claims->GetNumber("bends_min", V)) { Out.RouteClaims.BendsMin = static_cast<int>(V); }
		if (Claims->GetNumber("exposed_stretches_min", V)) { Out.RouteClaims.ExposedStretchesMin = static_cast<int>(V); }
		if (Claims->GetNumber("gates_min", V)) { Out.RouteClaims.GatesMin = static_cast<int>(V); }
	}

	// Frames.
	const FGTJsonValue* Floor = M.Find("floor");
	if (!Floor || !Floor->IsObject()) { Error = "mission has no floor section"; return false; }
	double HeaderLat = 0, HeaderLon = 0, HeaderHeight = 0;
	if (!GTMissionDetail::ReadOrigin(Floor->Find("header_mesh_origin"), HeaderLat, HeaderLon, HeaderHeight)) { Error = "floor.header_mesh_origin is missing or incomplete"; return false; }
	double AnchorLat = HeaderLat, AnchorLon = HeaderLon, AnchorHeight = HeaderHeight;
	if (const FGTJsonValue* Anchor = Floor->Find("anchor"))
	{
		if (!GTMissionDetail::ReadOrigin(Anchor, AnchorLat, AnchorLon, AnchorHeight)) { Error = "floor.anchor is incomplete"; return false; }
	}
	double Radius = 6371000.0;
	Floor->GetNumber("earth_radius_m", Radius);
	if (!(Radius > 1.0e6)) { Error = "floor.earth_radius_m is not a plausible earth radius"; return false; }
	Out.DataFrame.SetOrigin(HeaderLat, HeaderLon, HeaderHeight, Radius);
	Out.WorldFrame.SetOrigin(AnchorLat, AnchorLon, AnchorHeight, Radius);
	Out.WorldHeightOffsetM = AnchorHeight - HeaderHeight;
	if (const FGTJsonValue* Origin = M.Find("origin"))
	{
		Out.bHasMapOrigin = GTMissionDetail::ReadOrigin(Origin, Out.MapOriginLatDeg, Out.MapOriginLonDeg, Out.MapOriginHeightM);
	}

	// Rasters: ground decides the layout, the floor is positioned by the ground.
	std::string Dir, FloorFile, GroundFile;
	if (!Floor->GetString("dir", Dir) || !Floor->GetString("floor_raster", FloorFile) || !Floor->GetString("ground_raster", GroundFile)) { Error = "floor.dir, floor_raster or ground_raster missing"; return false; }
	if (Dir.find("..") != std::string::npos || (!Dir.empty() && Dir[0] == '/')) { Error = "floor.dir must be a relative path inside the project"; return false; }
	std::vector<uint8_t> FloorBytes, GroundBytes;
	if (!ReadFile(Dir + "/" + GroundFile, GroundBytes)) { Error = "could not read " + Dir + "/" + GroundFile; return false; }
	if (!ReadFile(Dir + "/" + FloorFile, FloorBytes)) { Error = "could not read " + Dir + "/" + FloorFile; return false; }
	std::string GridError;
	if (!GTBuildFloorAndGroundGrids(FloorBytes.data(), FloorBytes.size(), GroundBytes.data(), GroundBytes.size(), Out.DataFrame, Out.Floor, Out.Ground, GridError))
	{
		Error = "raster: " + GridError;
		return false;
	}

	// Mission spec.
	FGTMissionSpec& Spec = Out.Spec;
	Spec.MissionId = Out.MissionId;
	Spec.Aircraft = Aircraft;
	Out.AircraftTuning = GTGetAircraftSpec(Aircraft);
	if (const FGTJsonValue* Tune = M.Find("aircraft_tuning"); Tune && Tune->IsObject())
	{
		double Tv = 0.0;
		if (Tune->GetNumber("max_speed_mps", Tv) && Tv > 0.0) { Out.AircraftTuning.MaxSpeedMps = Tv; }
		if (Tune->GetNumber("max_climb_mps", Tv) && Tv > 0.0) { Out.AircraftTuning.MaxClimbMps = Tv; }
		if (Tune->GetNumber("turn_rate_deg_s", Tv) && Tv > 0.0) { Out.AircraftTuning.TurnRateDegPerSec = Tv; }
		if (Tune->GetNumber("max_lateral_accel_g", Tv) && Tv > 0.0) { Out.AircraftTuning.Params.MaxLateralAccel = GT::Gravity * Tv; }
		if (Tune->GetNumber("velocity_response", Tv) && Tv > 0.0) { Out.AircraftTuning.Params.VelocityResponse = Tv; }
		if (Tune->GetNumber("max_climb_accel", Tv) && Tv > 0.0) { Out.AircraftTuning.Params.MaxClimbAccel = Tv; }
		if (Tune->GetNumber("max_descent_accel", Tv) && Tv > 0.0) { Out.AircraftTuning.Params.MaxDescentAccel = Tv; }
		if (Tune->GetNumber("max_thrust_to_weight", Tv) && Tv > 1.0) { Out.AircraftTuning.Params.MaxThrustToWeight = Tv; }
		if (Tune->GetNumber("attitude_stiffness", Tv) && Tv > 0.0) { Out.AircraftTuning.Params.AttitudeStiffness = Tv; }
		if (Tune->GetNumber("attitude_damping", Tv) && Tv > 0.0) { Out.AircraftTuning.Params.AttitudeDamping = Tv; }
		Out.bHasAircraftTuning = true;
	}
	const FGTJsonValue* Start = M.Find("start");
	const FGTJsonValue* Goal = M.Find("goal");
	double A = 0, B = 0, Heading = 0;
	if (!Start || !Start->Find("enu_m") || !Start->Find("enu_m")->AsPair(A, B) || !Start->GetNumber("heading_deg", Heading)) { Error = "start.enu_m or start.heading_deg missing"; return false; }
	Spec.StartEastM = A;
	Spec.StartNorthM = B;
	Spec.StartHeadingRadians = GT::DegToRad(Heading);
	double StartAgl = 0.0;
	if (Start->GetNumber("agl_m", StartAgl) && StartAgl > 0.0) { Spec.StartAglM = StartAgl; }
	if (!Goal || !Goal->Find("enu_m") || !Goal->Find("enu_m")->AsPair(A, B)) { Error = "goal.enu_m missing"; return false; }
	Spec.GoalEastM = A;
	Spec.GoalNorthM = B;
	double GoalRadius = 0.0;
	if (Goal->GetNumber("radius_m", GoalRadius)) { Spec.GoalRadiusM = GoalRadius; }
	const FGTJsonValue* Route = M.Find("route_enu_m");
	if (!Route || !Route->IsArray() || Route->Items.size() < 2) { Error = "route_enu_m needs at least two points"; return false; }
	for (const FGTJsonValue& Point : Route->Items)
	{
		if (!Point.AsPair(A, B)) { Error = "route_enu_m has a point that is not [east, north]"; return false; }
		Spec.Route.push_back({A, B});
	}
	// Optional gameplay shaping of the (illustrative) floor: "floor.shape" {bias_m, min_agl_m, caps[{s0_m, s1_m, agl_m, half_width_m, ramp_m}]}.
	if (const FGTJsonValue* ShapeNode = Floor->Find("shape"))
	{
		FGTFloorShape& Shape = Out.FloorShape;
		double V = 0.0;
		if (ShapeNode->GetNumber("bias_m", V)) { Shape.BiasM = V; }
		if (ShapeNode->GetNumber("min_agl_m", V) && V >= 0.0) { Shape.MinAglM = V; }
		if (const FGTJsonValue* Caps = ShapeNode->Find("caps"))
		{
			if (Caps->IsArray())
			{
				for (const FGTJsonValue& C : Caps->Items)
				{
					FGTFloorCap Cap;
					if (!C.GetNumber("s0_m", Cap.S0M) || !C.GetNumber("s1_m", Cap.S1M) || !C.GetNumber("agl_m", Cap.AglM) || !(Cap.S1M > Cap.S0M) || !(Cap.AglM >= 0.0)) { Error = "floor.shape.caps entries need s0_m < s1_m and agl_m"; return false; }
					if (C.GetNumber("half_width_m", V) && V >= 0.0) { Cap.HalfWidthM = V; }
					if (C.GetNumber("ramp_m", V) && V >= 0.0) { Cap.RampM = V; }
					Shape.Caps.push_back(Cap);
				}
			}
		}
		if (ShapeNode->GetNumber("gate_clearance_m", V) && V >= 0.0) { Shape.GateClearanceM = V; }
		if (ShapeNode->GetNumber("gate_reach_m", V) && V >= 0.0) { Shape.GateReachM = V; }
	}   // applied after the gates are loaded, so the floor can keep every gate hideable

	double Value = 0.0;
	if (M.GetNumber("par_seconds", Value) && Value > 0.0) { Spec.ParSeconds = Value; }
	Out.Lighting = GTParseMissionLighting(M);
	// Optional lock tuning per mission (not in missions.json today): "lock": {"seconds": 3.0, "decay_per_second": 0.5}.
	if (const FGTJsonValue* Lock = M.Find("lock"))
	{
		if (Lock->GetNumber("seconds", Value) && Value > 0.0) { Spec.Lock.LockSeconds = Value; }
		if (Lock->GetNumber("decay_per_second", Value) && Value >= 0.0) { Spec.Lock.DecayPerSecond = Value; }
	}
	if (M.GetNumber("run_limit_s", Value) && Value > 0.0) { Spec.RunLimitSeconds = Value; }
	// TERRAIN RUN ARCADE, longer missions (optional; the booth's missions have no such block): "arcade": {"clock_s": seconds on the countdown at the start,
	// "checkpoints": [{"enu_m": [e, n], "radius_m": r, "bonus_s": seconds added to the clock, "s_m": arc length, "gate_index": k, "name": "..."}, ...]} in route order.
	if (const FGTJsonValue* Arcade = M.Find("arcade"))
	{
		if (Arcade->GetNumber("clock_s", Value) && Value > 0.0) { Spec.ClockSeconds = Value; }
		const FGTJsonValue* Points = Arcade->Find("checkpoints");
		for (size_t I = 0; Points && Points->IsArray() && I < Points->Items.size(); ++I)
		{
			const FGTJsonValue& P = Points->Items[I];
			const FGTJsonValue* Enu = P.IsObject() ? P.Find("enu_m") : nullptr;
			FGTCheckpoint C;
			if (!Enu || !Enu->AsPair(C.EastM, C.NorthM)) { Error = "arcade.checkpoints: an entry has no enu_m [east, north]"; return false; }
			if (P.GetNumber("radius_m", Value) && Value > 0.0) { C.RadiusM = Value; }
			if (P.GetNumber("bonus_s", Value) && Value > 0.0) { C.BonusSeconds = Value; }
			if (P.GetNumber("s_m", Value)) { C.SM = Value; }
			if (P.GetNumber("gate_index", Value)) { C.GateIndex = static_cast<int>(std::lround(Value)); }
			P.GetString("name", C.Name);
			Spec.Checkpoints.push_back(C);
		}
	}

	if (const FGTJsonValue* Relay = M.Find("relay"))
	{
		if (const FGTJsonValue* Enu = Relay->Find("enu_m"))
		{
			if (Enu->AsPair(A, B)) { Out.bHasRelay = true; Out.RelayEastM = A; Out.RelayNorthM = B; }
		}
		if (const FGTJsonValue* Prewarm = Relay->Find("prewarm")) { Prewarm->GetNumber("trigger_distance_m", Out.RelayPrewarmDistanceM); }
	}
	if (!Out.bHasRelay) { Out.RelayEastM = Spec.GoalEastM; Out.RelayNorthM = Spec.GoalNorthM; }

	if (const FGTJsonValue* Radar = M.Find("radar"))
	{
		if (const FGTJsonValue* Enu = Radar->Find("enu_m"))
		{
			if (Enu->AsPair(A, B)) { Out.bHasRadar = true; Out.RadarEastM = A; Out.RadarNorthM = B; }
		}
		Radar->GetNumber("max_range_m", Out.RadarMaxRangeM);
	}

	// Optional corridor (canyon missions). Absent: nothing changes. Invalid: the mission still loads, without a corridor.
	// Two sources: an inline "corridor" block in the mission, else gt-radar's corridor file named by floor.corridor_file (a plain file name next
	// to the floor rasters), read at the flight height floor.corridor_level_agl_m (default: the mission's start height).
	{
		const EGTCorridorLoad Result = GTLoadCorridorBlock(M, Out.DataFrame, Out.Corridor, Out.CorridorError);
		Out.bHasCorridor = Result == EGTCorridorLoad::Loaded;
		if (Out.bHasCorridor) { Out.CorridorSource = "inline"; }
		std::string CorridorFile;
		if (Result == EGTCorridorLoad::Absent && Floor->GetString("corridor_file", CorridorFile))
		{
			double LevelAgl = Spec.StartAglM > 0.0 ? Spec.StartAglM : GTGetAircraftSpec(Aircraft).StartAglM;
			Floor->GetNumber("corridor_level_agl_m", LevelAgl);
			const std::string Relative = Dir + "/" + CorridorFile;
			std::vector<uint8_t> Bytes;
			FGTJsonValue CorridorDoc;
			std::string FileError;
			if (CorridorFile.find('/') != std::string::npos || CorridorFile.find("..") != std::string::npos) { Out.CorridorError = "floor.corridor_file must be a plain file name"; }
			else if (!ReadFile(Relative, Bytes)) { Out.CorridorError = "could not read " + Relative; }
			else if (!GTParseJson(std::string(Bytes.begin(), Bytes.end()), CorridorDoc, FileError)) { Out.CorridorError = Relative + ": " + FileError; }
			else
			{
				const EGTCorridorLoad FileResult = GTLoadCorridorFile(CorridorDoc, LevelAgl, Out.Corridor, Out.CorridorError, &Out.CorridorLevelAglM);
				Out.bHasCorridor = FileResult == EGTCorridorLoad::Loaded;
				if (Out.bHasCorridor) { Out.CorridorSource = Relative; }
			}
		}
	}

	// Optional gates. Absent: none (not an error). Invalid: the mission still loads, without gates. First found wins: an inline "gates" block in
	// the mission, the file named by floor.gates_file (a plain file name next to the floor rasters), or the sidecar <floor.dir>/<mission_id>_gates.json
	// (gt-radar's groundtruth.gates/1, RADAR_FLOOR.md section 18).
	{
		EGTGatesLoad Result = EGTGatesLoad::Absent;
		if (const FGTJsonValue* Inline = M.Find("gates"))
		{
			Result = GTLoadGates(*Inline, Out.Ground, Spec.Route, Spec.Gates, Out.GatesError, &Out.bGatesFixture, &Out.GatesHeightCheckM);
			if (Result == EGTGatesLoad::Loaded) { Out.GatesSource = "inline"; }
		}
		if (Result == EGTGatesLoad::Absent && Out.GatesError.empty())
		{
			std::string GatesFile;
			const bool bNamed = Floor->GetString("gates_file", GatesFile);
			if (!bNamed) { GatesFile = Out.MissionId + "_gates.json"; }
			const std::string Relative = Dir + "/" + GatesFile;
			std::vector<uint8_t> Bytes;
			FGTJsonValue GatesDoc;
			std::string FileError;
			if (GatesFile.find('/') != std::string::npos || GatesFile.find("..") != std::string::npos) { Out.GatesError = "floor.gates_file must be a plain file name"; }
			else if (!ReadFile(Relative, Bytes)) { if (bNamed) { Out.GatesError = "could not read " + Relative; } }
			else if (!GTParseJson(std::string(Bytes.begin(), Bytes.end()), GatesDoc, FileError)) { Out.GatesError = Relative + ": " + FileError; }
			else
			{
				Result = GTLoadGates(GatesDoc, Out.Ground, Spec.Route, Spec.Gates, Out.GatesError, &Out.bGatesFixture, &Out.GatesHeightCheckM);
				if (Result == EGTGatesLoad::Loaded) { Out.GatesSource = Relative; }
				else if (Result == EGTGatesLoad::Invalid) { Out.GatesError = Relative + ": " + Out.GatesError; }
			}
		}
		if (Result != EGTGatesLoad::Loaded) { Spec.Gates.clear(); }
		else
		{
			if (GTArcade::GateSize::LoadEnabled()) { GTArcade::GateSize::Apply(Spec.Gates, GTArcade::GateSize::ClassOf(Spec.Aircraft)); }   // ARCADE gate size: class base + per-gate tier (Arcade/GTArcadeGateSize.h)
			GTArcade::ApplyGateDifficulty(Spec.Gates, GTArcade::SessionDifficulty(0));
		}   // ARCADE: Easy widens, Hard tightens (Normal: unchanged)
	}
	GTApplyFloorShape(Out.Floor, Out.Ground, Spec.Route, Out.FloorShape, &Spec.Gates);

	// Everything the core queries must exist where the aircraft starts and ends.
	double Probe = 0.0;
	if (!Out.Ground.Sample(Spec.StartEastM, Spec.StartNorthM, Probe) || !Out.Floor.Sample(Spec.StartEastM, Spec.StartNorthM, Probe)) { Error = "the start is outside the ground or floor raster"; return false; }
	if (!Out.Ground.Sample(Spec.GoalEastM, Spec.GoalNorthM, Probe) || !Out.Floor.Sample(Spec.GoalEastM, Spec.GoalNorthM, Probe)) { Error = "the goal is outside the ground or floor raster"; return false; }
	return true;
}

/**
 * Start-height sanity: a run must not begin already exposed. If the start height above ground would put the aircraft above the radar
 * floor at the start point (or within MarginM of it), lower it to FractionOfFloorAgl of the floor's height above ground, but never
 * below the aircraft's minimum assist height. Returns the height used (Spec.StartAglM or the aircraft default when unchanged).
 * Reason: the lock timer (3 s) ends the run faster than a wing can descend (PETREL 6 m/s), so an exposed start is unplayable.
 * Greybox rule, logged by the caller; the real mission data should start hidden by design.
 */
inline double GTAdjustStartHeight(FGTMissionSpec& Spec, const IGTGroundQuery& Ground, const IGTFloorQuery& Floor, double MarginM = 5.0, double FractionOfFloorAgl = 0.6, bool* bOutChanged = nullptr)
{
	const FGTAircraftSpec& Aircraft = GTGetAircraftSpec(Spec.Aircraft);
	const double Start = Spec.StartAglM > 0.0 ? Spec.StartAglM : Aircraft.StartAglM;
	if (bOutChanged) { *bOutChanged = false; }
	double G = 0.0, F = 0.0;
	if (!Ground.GetGroundHeightM(Spec.StartEastM, Spec.StartNorthM, G) || !Floor.GetFloorHeightM(Spec.StartEastM, Spec.StartNorthM, F)) { return Start; }
	const double FloorAgl = F - G;
	if (Start <= FloorAgl - MarginM) { return Start; }
	const double Lowered = std::max(Aircraft.Assist.MinAglM, FloorAgl * FractionOfFloorAgl);
	if (Lowered >= Start) { return Start; }
	Spec.StartAglM = Lowered;
	if (bOutChanged) { *bOutChanged = true; }
	return Lowered;
}
