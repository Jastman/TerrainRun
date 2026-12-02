#pragma once

// Capability log (WS5, gt-flow; WS15 later owns the booth client that uploads it): what ACTUALLY rendered in a visitor's flight.
// The recap, the QR page and the email may name only the capabilities whose entry says bRendered, with numbers read from here.
// Plain C++, header-only, tested without the editor.
//
// Rules (storyboard v8 "capability log", PLAN.md 9.5):
//   3D Tiles  rendered when at least one tile was loaded during the session (peak loaded tiles > 0). Bytes are only quoted if measured.
//   Vector    rendered when an overlay was ready and at least one feature was on screen for a cumulative 2 s. None exists yet, so it is
//             never rendered in this build, and it is always "technology preview".
//   Splats    rendered when the splat target was really on screen for a cumulative 2 s (the director's showing signal; 2026-11-28).
//   Styling   Cesium metadata styling: rendered only when a Cesium style class ran on at least one tile and read at least one property.
//             The placeholder compound is coloured by this project's own code from the floor query, NOT by a Cesium style class, so it is
//             recorded separately (Placeholder) and never makes the Cesium styling card appear.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "Flow/GTFlowSnapshot.h"

struct FGTCapabilityEvidence
{
	// 3D Tiles
	int TilesLoadedPeak = 0;
	double TilesFirstSeconds = -1.0;
	double TilesLastSeconds = 0.0;
	/** Bytes streamed, only meaningful when bBytesMeasured; the host has no byte counter yet. */
	int64_t BytesStreamed = 0;
	bool bBytesMeasured = false;
	// Vector tiles
	bool bVectorOverlayReady = false;
	int VectorFeaturesOnScreenPeak = 0;
	int VectorLayers = 0;
	double VectorOnScreenSeconds = 0.0;
	double VectorFirstSeconds = -1.0;
	double VectorLastSeconds = 0.0;
	// Cesium metadata styling (a real style class)
	int StyleEvaluations = 0;
	int StructuresStyled = 0;
	int LensChanges = 0;
	int Picks = 0;
	bool bStyleClassRan = false;
	bool bPropertyRead = false;
	double StyleFirstSeconds = -1.0;
	double StyleLastSeconds = 0.0;
	// Imagery: a Cesium raster overlay (ion/Bing) draped on a streaming tileset that has tiles on screen
	int ImageryOverlaysPeak = 0;
	double ImageryFirstSeconds = -1.0;
	double ImageryLastSeconds = 0.0;
	// Cesium sun and sky (ACesiumSunSky) present in the level during the session
	bool bSunSkySeen = false;
	double SunSolarTimeHours = 0.0;
	double SunSkyFirstSeconds = -1.0;
	double SunSkyLastSeconds = 0.0;
	// Cesium georeference (WGS84 to Unreal placement) resolved while tiles were on screen
	bool bGeorefSeen = false;
	double GeorefLatitudeDeg = 0.0;
	double GeorefLongitudeDeg = 0.0;
	double GeorefFirstSeconds = -1.0;
	double GeorefLastSeconds = 0.0;
	// Gaussian splats: the captured scan streamed from Cesium ion was really on screen (the splat actor's showing signal)
	double SplatOnScreenSeconds = 0.0;
	double SplatFirstSeconds = -1.0;
	double SplatLastSeconds = 0.0;
	// Terrain clipping: a UCesiumPolygonRasterOverlay hole in Cesium World Terrain under the scan, while the scan was on screen
	double ClipOnScreenSeconds = 0.0;
	double ClipRadiusM = 0.0;
	double ClipFirstSeconds = -1.0;
	double ClipLastSeconds = 0.0;
	// Placeholder compound colouring (not Cesium styling)
	int PlaceholderStructuresColoured = 0;
	int PlaceholderLensChanges = 0;
	int PlaceholderPicks = 0;
	// Project corridor data (our own; not a Cesium capability and never a card)
	bool bCorridorLoaded = false;
	bool bWallAssistOn = false;
	double CorridorLengthM = 0.0;
	int WallNearMisses = 0;
	int WallContacts = 0;
	double MinWallClearanceM = 0.0;
	double WallWarningSeconds = 0.0;
	double CloseHiddenSeconds = 0.0;
	int ClosePoints = 0;
	// TARGET ACQUISITION at the relay (game result, not a Cesium capability): correct slots of 4 (partial credit) and the points they earned
	bool bAcquisitionAttempted = false;
	int AcquisitionCorrect = 0;
	int AcquisitionPoints = 0;
};

inline std::string GTMakeSessionId(uint64_t Seed)
{
	// splitmix64, so nearby seeds (such as consecutive times) give unrelated ids.
	uint64_t Z = Seed + 0x9E3779B97F4A7C15ull;
	Z = (Z ^ (Z >> 30)) * 0xBF58476D1CE4E5B9ull;
	Z = (Z ^ (Z >> 27)) * 0x94D049BB133111EBull;
	Z = Z ^ (Z >> 31);
	char Buffer[17];
	std::snprintf(Buffer, sizeof(Buffer), "%016llx", static_cast<unsigned long long>(Z));
	return Buffer;
}

/** Six characters, no 0 O 1 I L: easy to read aloud and type. 32^6 is about a billion, so a collision is unlikely but possible. */
inline std::string GTShortCodeFromSessionId(const std::string& SessionId)
{
	static const char Alphabet[] = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";   // 31 characters
	uint64_t H = 1469598103934665603ull;                                // FNV-1a
	for (char C : SessionId) { H ^= static_cast<uint8_t>(C); H *= 1099511628211ull; }
	std::string Code;
	for (int I = 0; I < 6; ++I) { Code += Alphabet[H % 31u]; H /= 31u; }
	return Code;
}

class FGTCapabilityLog
{
public:
	void BeginSession(uint64_t Seed, const std::string& InMissionId, const std::string& InAircraft, bool bInSynthetic)
	{
		Evidence = FGTCapabilityEvidence();
		SessionId = GTMakeSessionId(Seed);
		ShortCode = GTShortCodeFromSessionId(SessionId);
		MissionId = InMissionId;
		Aircraft = InAircraft;
		bSynthetic = bInSynthetic;
		SessionSeconds = 0.0;
		FlightStartSeconds = FlightEndSeconds = -1.0;
	}
	/** The mission is only known after Choose; call this when the Drop loads it. */
	void SetMission(const std::string& InMissionId, const std::string& InAircraft, bool bInSynthetic) { MissionId = InMissionId; Aircraft = InAircraft; bSynthetic = bInSynthetic; }
	void Advance(double DeltaSeconds) { if (DeltaSeconds > 0.0) { SessionSeconds += DeltaSeconds; } }
	double GetSessionSeconds() const { return SessionSeconds; }
	/** The flight clock's zero and end on the session clock: call when the run launches and when it ends (complete, lock, time-out). */
	void MarkFlightStart() { FlightStartSeconds = SessionSeconds; FlightEndSeconds = -1.0; }
	void MarkFlightEnd() { if (FlightStartSeconds >= 0.0 && FlightEndSeconds < 0.0) { FlightEndSeconds = SessionSeconds; } }
	double GetFlightStartSeconds() const { return FlightStartSeconds; }
	double GetFlightEndSeconds() const { return FlightEndSeconds; }

	/** Tiles currently loaded by the streaming tilesets in the level (0 when none). Call every frame or every second. */
	void RecordTiles(int LoadedNow)
	{
		if (LoadedNow <= 0) { return; }
		if (Evidence.TilesFirstSeconds < 0.0) { Evidence.TilesFirstSeconds = SessionSeconds; }
		Evidence.TilesLastSeconds = SessionSeconds;
		if (LoadedNow > Evidence.TilesLoadedPeak) { Evidence.TilesLoadedPeak = LoadedNow; }
	}
	/** Call only when tiles are on screen: how many Cesium raster overlays are active on the streaming tilesets. */
	void RecordImagery(int ActiveOverlays)
	{
		if (ActiveOverlays <= 0) { return; }
		if (ActiveOverlays > Evidence.ImageryOverlaysPeak) { Evidence.ImageryOverlaysPeak = ActiveOverlays; }
		if (Evidence.ImageryFirstSeconds < 0.0) { Evidence.ImageryFirstSeconds = SessionSeconds; }
		Evidence.ImageryLastSeconds = SessionSeconds;
	}
	/** Call when an ACesiumSunSky actor exists in the level (visible, not hidden). */
	void RecordSunSky(double SolarTimeHours)
	{
		Evidence.bSunSkySeen = true;
		Evidence.SunSolarTimeHours = SolarTimeHours;
		if (Evidence.SunSkyFirstSeconds < 0.0) { Evidence.SunSkyFirstSeconds = SessionSeconds; }
		Evidence.SunSkyLastSeconds = SessionSeconds;
	}
	/** Call when the level's ACesiumGeoreference resolved and tiles are on screen. */
	void RecordGeoreference(double LatitudeDeg, double LongitudeDeg)
	{
		Evidence.bGeorefSeen = true;
		Evidence.GeorefLatitudeDeg = LatitudeDeg;
		Evidence.GeorefLongitudeDeg = LongitudeDeg;
		if (Evidence.GeorefFirstSeconds < 0.0) { Evidence.GeorefFirstSeconds = SessionSeconds; }
		Evidence.GeorefLastSeconds = SessionSeconds;
	}
	/** One frame/tick of splat evidence: bShowing is true only while the splat target is really on screen (out of range or failed load = false). */
	void RecordSplatFrame(double DeltaSeconds, bool bShowing)
	{
		if (!bShowing || DeltaSeconds <= 0.0) { return; }
		Evidence.SplatOnScreenSeconds += DeltaSeconds;
		if (Evidence.SplatFirstSeconds < 0.0) { Evidence.SplatFirstSeconds = SessionSeconds; }
		Evidence.SplatLastSeconds = SessionSeconds;
	}
	/** While the scan is on screen: the radius of the live polygon-overlay clip in the terrain (0 = no clip exists). */
	void RecordTerrainClipFrame(double DeltaSeconds, double ClipRadiusM)
	{
		if (ClipRadiusM <= 0.0 || DeltaSeconds <= 0.0) { return; }
		Evidence.ClipOnScreenSeconds += DeltaSeconds;
		Evidence.ClipRadiusM = ClipRadiusM;
		if (Evidence.ClipFirstSeconds < 0.0) { Evidence.ClipFirstSeconds = SessionSeconds; }
		Evidence.ClipLastSeconds = SessionSeconds;
	}
	void RecordBytesStreamed(int64_t Bytes) { Evidence.BytesStreamed = Bytes; Evidence.bBytesMeasured = true; }

	/** Vector overlay evidence for one frame: whether it is ready and how many features are on screen. (No vector layer exists yet.) */
	void RecordVectorFrame(double DeltaSeconds, bool bReady, int FeaturesOnScreen, int Layers)
	{
		Evidence.bVectorOverlayReady = Evidence.bVectorOverlayReady || bReady;
		if (Layers > Evidence.VectorLayers) { Evidence.VectorLayers = Layers; }
		if (bReady && FeaturesOnScreen > 0)
		{
			Evidence.VectorOnScreenSeconds += DeltaSeconds > 0.0 ? DeltaSeconds : 0.0;
			if (FeaturesOnScreen > Evidence.VectorFeaturesOnScreenPeak) { Evidence.VectorFeaturesOnScreenPeak = FeaturesOnScreen; }
			if (Evidence.VectorFirstSeconds < 0.0) { Evidence.VectorFirstSeconds = SessionSeconds; }
			Evidence.VectorLastSeconds = SessionSeconds;
		}
	}

	/** A REAL Cesium style class evaluated tiles (ICesium3DTilesStylingProvider). Not called by the placeholder compound. */
	void RecordCesiumStyling(int Evaluations, int StructuresStyled, bool bReadAProperty)
	{
		if (Evaluations <= 0) { return; }
		Evidence.bStyleClassRan = true;
		Evidence.StyleEvaluations += Evaluations;
		Evidence.StructuresStyled += StructuresStyled;
		Evidence.bPropertyRead = Evidence.bPropertyRead || bReadAProperty;
		if (Evidence.StyleFirstSeconds < 0.0) { Evidence.StyleFirstSeconds = SessionSeconds; }
		Evidence.StyleLastSeconds = SessionSeconds;
	}
	void RecordCesiumLensChange() { ++Evidence.LensChanges; }
	void RecordCesiumPick() { ++Evidence.Picks; }

	/** The placeholder compound was coloured from the floor query by this project's own code. NOT a Cesium capability. */
	void RecordPlaceholderColouring(int StructuresColoured) { if (StructuresColoured > Evidence.PlaceholderStructuresColoured) { Evidence.PlaceholderStructuresColoured = StructuresColoured; } }
	void RecordPlaceholderLensChange() { ++Evidence.PlaceholderLensChanges; }
	void RecordPlaceholderPick() { ++Evidence.PlaceholderPicks; }

	/** The mission flew a corridor from the project's own data. Evidence for the log only: it is not a Cesium capability and no card is ever made from it. */
	void RecordCorridor(bool bLoaded, bool bAssistOn, double LengthM, int NearMisses, int WallContacts, double MinClearanceM, double WarningSeconds, double CloseHiddenSeconds, int ClosePoints)
	{
		Evidence.bCorridorLoaded = bLoaded; Evidence.bWallAssistOn = bAssistOn; Evidence.CorridorLengthM = LengthM;
		Evidence.WallNearMisses = NearMisses; Evidence.WallContacts = WallContacts; Evidence.MinWallClearanceM = MinClearanceM;
		Evidence.WallWarningSeconds = WarningSeconds; Evidence.CloseHiddenSeconds = CloseHiddenSeconds; Evidence.ClosePoints = ClosePoints;
	}

	/** The TARGET ACQUISITION result (Jake, 2026-11-28: partial credit counts here too). Evidence for the log only, never a card. */
	void RecordAcquisition(bool bAttempted, int Correct, int Points) { Evidence.bAcquisitionAttempted = bAttempted; Evidence.AcquisitionCorrect = bAttempted ? Correct : 0; Evidence.AcquisitionPoints = bAttempted ? Points : 0; }

	bool TilesRendered() const { return Evidence.TilesLoadedPeak > 0; }
	bool VectorRendered() const { return Evidence.bVectorOverlayReady && Evidence.VectorFeaturesOnScreenPeak > 0 && Evidence.VectorOnScreenSeconds >= 2.0; }
	bool SplatsRendered() const { return Evidence.SplatOnScreenSeconds >= 2.0; }   // on screen for a cumulative 2 s, like vector
	bool ImageryRendered() const { return Evidence.ImageryOverlaysPeak > 0; }
	bool SunSkyRendered() const { return Evidence.bSunSkySeen; }
	bool GeorefRendered() const { return Evidence.bGeorefSeen; }
	bool ClippingRendered() const { return Evidence.ClipOnScreenSeconds >= 2.0; }
	bool StylingRendered() const { return Evidence.bStyleClassRan && Evidence.bPropertyRead; }

	/** The four capability entries in the order the visitor meets them (storyboard 06B). */
	std::vector<FGTCapabilityEntry> Entries() const
	{
		std::vector<FGTCapabilityEntry> Out;
		FGTCapabilityEntry Tiles;
		Tiles.Id = "tiles";
		Tiles.Name = "Streaming 3D Tiles";
		Tiles.Sentence = "The whole place streamed live as you flew.";
		Tiles.bRendered = TilesRendered();
		if (Tiles.bRendered)
		{
			Tiles.Detail = std::to_string(Evidence.TilesLoadedPeak) + " tiles in view at peak";
			if (Evidence.bBytesMeasured) { Tiles.Detail += ", " + std::to_string(Evidence.BytesStreamed / (1024 * 1024)) + " MB streamed"; }
			Tiles.FirstSeenSeconds = Evidence.TilesFirstSeconds;
			Tiles.LastSeenSeconds = Evidence.TilesLastSeconds;
		}
		Out.push_back(Tiles);

		FGTCapabilityEntry Vector;
		Vector.Id = "vector";
		Vector.Name = "Vector tiles";
		Vector.Sentence = "Map data draped on the terrain.";
		Vector.bTechnologyPreview = true;
		Vector.bRendered = VectorRendered();
		if (Vector.bRendered)
		{
			Vector.Detail = std::to_string(Evidence.VectorLayers) + " layers, " + std::to_string(Evidence.VectorFeaturesOnScreenPeak) + " features on screen at peak";
			Vector.FirstSeenSeconds = Evidence.VectorFirstSeconds;
			Vector.LastSeenSeconds = Evidence.VectorLastSeconds;
		}
		Out.push_back(Vector);

		FGTCapabilityEntry Splats;
		Splats.Id = "splats";
		Splats.Name = "Gaussian splats";
		Splats.Sentence = "A photoreal scan that sharpens as you close in.";
		Splats.bRendered = SplatsRendered();
		if (Splats.bRendered)
		{
			Splats.Detail = "captured scan streamed from Cesium ion, " + std::to_string(static_cast<int>(Evidence.SplatOnScreenSeconds)) + " s on screen";
			Splats.FirstSeenSeconds = Evidence.SplatFirstSeconds;
			Splats.LastSeenSeconds = Evidence.SplatLastSeconds;
		}
		else { Splats.Detail = "not in this flight"; }
		Out.push_back(Splats);

		FGTCapabilityEntry Styling;
		Styling.Id = "styling";
		Styling.Name = "Metadata styling";
		Styling.Sentence = "Structures coloured by their data.";
		Styling.bRendered = StylingRendered();
		if (Styling.bRendered)
		{
			Styling.Detail = std::to_string(Evidence.StructuresStyled) + " structures styled, " + std::to_string(Evidence.LensChanges) + " lens changes, " + std::to_string(Evidence.Picks) + " picks";
			Styling.FirstSeenSeconds = Evidence.StyleFirstSeconds;
			Styling.LastSeenSeconds = Evidence.StyleLastSeconds;
		}
		else
		{
			Styling.Detail = "no Cesium style class in this build";
		}
		Out.push_back(Styling);

		// Real Cesium capabilities that run in every flight, each gated on its own recorded evidence (never on the mission name).
		FGTCapabilityEntry Imagery;
		Imagery.Id = "imagery";
		Imagery.Name = "Satellite imagery";
		Imagery.Sentence = "Real imagery draped over the terrain.";
		Imagery.bRendered = ImageryRendered();
		if (Imagery.bRendered)
		{
			Imagery.Detail = std::to_string(Evidence.ImageryOverlaysPeak) + (Evidence.ImageryOverlaysPeak == 1 ? " imagery overlay" : " imagery overlays") + " on the terrain tileset";
			Imagery.FirstSeenSeconds = Evidence.ImageryFirstSeconds;
			Imagery.LastSeenSeconds = Evidence.ImageryLastSeconds;
		}
		Out.push_back(Imagery);

		FGTCapabilityEntry Sun;
		Sun.Id = "sunsky";
		Sun.Name = "Cesium for Unreal";
		Sun.Sentence = "The real world, streamed live into Unreal Engine.";
		Sun.bRendered = SunSkyRendered();
		if (Sun.bRendered)
		{
			char B[48]; std::snprintf(B, sizeof(B), "solar time %.1f h at the site", Evidence.SunSolarTimeHours);
			Sun.Detail = B;
			Sun.FirstSeenSeconds = Evidence.SunSkyFirstSeconds;
			Sun.LastSeenSeconds = Evidence.SunSkyLastSeconds;
		}
		Out.push_back(Sun);

		FGTCapabilityEntry Geo;
		Geo.Id = "georef";
		Geo.Name = "True-to-earth position";
		Geo.Sentence = "Flown on real-world coordinates.";
		Geo.bRendered = GeorefRendered();
		if (Geo.bRendered)
		{
			char B[64]; std::snprintf(B, sizeof(B), "origin %.4f, %.4f", Evidence.GeorefLatitudeDeg, Evidence.GeorefLongitudeDeg);
			Geo.Detail = B;
			Geo.FirstSeenSeconds = Evidence.GeorefFirstSeconds;
			Geo.LastSeenSeconds = Evidence.GeorefLastSeconds;
		}
		Out.push_back(Geo);
		FGTCapabilityEntry Clip;
		Clip.Id = "clipping";
		Clip.Name = "Terrain clipping";
		Clip.Sentence = "A hole cut in the terrain to show the scan.";
		Clip.bRendered = ClippingRendered();
		if (Clip.bRendered)
		{
			Clip.Detail = std::to_string(static_cast<int>(Evidence.ClipRadiusM)) + " m radius clip under the scan";
			Clip.FirstSeenSeconds = Evidence.ClipFirstSeconds;
			Clip.LastSeenSeconds = Evidence.ClipLastSeconds;
		}
		Out.push_back(Clip);
		for (FGTCapabilityEntry& E : Out) { ApplyFlightWindow(E); }
		return Out;
	}

	const std::string& GetSessionId() const { return SessionId; }
	const std::string& GetShortCode() const { return ShortCode; }
	const FGTCapabilityEvidence& GetEvidence() const { return Evidence; }

	/** JSON for the flight record (schema groundtruth.capability_log/1). The upload client is WS15's. */
	std::string ToJson() const
	{
		auto Quote = [](const std::string& S)
		{
			std::string Out = "\"";
			for (char C : S)
			{
				if (C == '"' || C == '\\') { Out += '\\'; Out += C; }
				else if (static_cast<unsigned char>(C) < 0x20) { Out += ' '; }
				else { Out += C; }
			}
			return Out + "\"";
		};
		auto Num = [](double V) { char B[48]; std::snprintf(B, sizeof(B), "%.3f", V); return std::string(B); };
		std::string J = "{\"schema\":\"groundtruth.capability_log/1\",\"session_id\":" + Quote(SessionId) + ",\"short_code\":" + Quote(ShortCode) +
			",\"mission_id\":" + Quote(MissionId) + ",\"aircraft_id\":" + Quote(Aircraft) + ",\"synthetic\":" + (bSynthetic ? "true" : "false") +
			",\"session_seconds\":" + Num(SessionSeconds) + ",\"flight_start_s\":" + Num(FlightStartSeconds) + ",\"flight_end_s\":" + Num(FlightEndSeconds) + ",\"capabilities\":[";
		const std::vector<FGTCapabilityEntry> E = Entries();
		for (size_t I = 0; I < E.size(); ++I)
		{
			J += std::string(I ? "," : "") + "{\"id\":" + Quote(E[I].Id) + ",\"rendered\":" + (E[I].bRendered ? "true" : "false") + ",\"technology_preview\":" + (E[I].bTechnologyPreview ? "true" : "false") +
				",\"first_seen_s\":" + Num(E[I].FirstSeenSeconds) + ",\"last_seen_s\":" + Num(E[I].LastSeenSeconds) + ",\"seen_in_flight\":" + (E[I].bSeenInFlight ? "true" : "false") + ",\"flight_first_s\":" + Num(E[I].FlightFirstSeconds) + ",\"flight_last_s\":" + Num(E[I].FlightLastSeconds) + ",\"detail\":" + Quote(E[I].Detail) + "}";
		}
		J += "],\"evidence\":{\"tiles_loaded_peak\":" + std::to_string(Evidence.TilesLoadedPeak) + ",\"bytes_measured\":" + (Evidence.bBytesMeasured ? "true" : "false") +
			",\"bytes_streamed\":" + std::to_string(Evidence.BytesStreamed) + ",\"vector_features_peak\":" + std::to_string(Evidence.VectorFeaturesOnScreenPeak) +
			",\"vector_seconds\":" + Num(Evidence.VectorOnScreenSeconds) + ",\"style_evaluations\":" + std::to_string(Evidence.StyleEvaluations) +
			",\"cesium_structures_styled\":" + std::to_string(Evidence.StructuresStyled) + ",\"cesium_lens_changes\":" + std::to_string(Evidence.LensChanges) +
			",\"cesium_picks\":" + std::to_string(Evidence.Picks) + "},\"placeholder\":{\"note\":\"compound coloured by project code from the floor query; not Cesium styling and never a card\",\"structures_coloured\":" +
			std::to_string(Evidence.PlaceholderStructuresColoured) + ",\"lens_changes\":" + std::to_string(Evidence.PlaceholderLensChanges) + ",\"picks\":" + std::to_string(Evidence.PlaceholderPicks) + "},\"project_corridor\":{\"note\":\"the project's own corridor data (centreline, width and wall height profiles from the radar-floor generator), never Google geometry; not a Cesium capability and never a card\",\"loaded\":" +
			(Evidence.bCorridorLoaded ? "true" : "false") + ",\"wall_assist\":" + (Evidence.bWallAssistOn ? "true" : "false") + ",\"length_m\":" + Num(Evidence.CorridorLengthM) + ",\"near_misses\":" + std::to_string(Evidence.WallNearMisses) +
			",\"wall_contacts\":" + std::to_string(Evidence.WallContacts) + ",\"min_clearance_m\":" + Num(Evidence.MinWallClearanceM) + ",\"warning_seconds\":" + Num(Evidence.WallWarningSeconds) +
			",\"close_hidden_seconds\":" + Num(Evidence.CloseHiddenSeconds) + ",\"close_points\":" + std::to_string(Evidence.ClosePoints) + "},\"acquisition\":{\"attempted\":" + (Evidence.bAcquisitionAttempted ? "true" : "false") +
			",\"correct_of_4\":" + std::to_string(Evidence.AcquisitionCorrect) + ",\"points\":" + std::to_string(Evidence.AcquisitionPoints) + "}}";
		return J;
	}

private:
	/** Clips the entry's session-clock window to the flight and converts it to the flight clock. Only for entries that rendered. */
	void ApplyFlightWindow(FGTCapabilityEntry& E) const
	{
		E.bSeenInFlight = false;
		if (!E.bRendered || FlightStartSeconds < 0.0) { return; }
		const double End = FlightEndSeconds >= 0.0 ? FlightEndSeconds : SessionSeconds;
		const double From = std::max(E.FirstSeenSeconds, FlightStartSeconds);
		const double To = std::min(E.LastSeenSeconds, End);
		if (To < From) { return; }
		E.bSeenInFlight = true;
		E.FlightFirstSeconds = From - FlightStartSeconds;
		E.FlightLastSeconds = To - FlightStartSeconds;
	}

	FGTCapabilityEvidence Evidence;
	std::string SessionId;
	std::string ShortCode;
	std::string MissionId;
	std::string Aircraft;
	bool bSynthetic = true;
	double SessionSeconds = 0.0;
	double FlightStartSeconds = -1.0;
	double FlightEndSeconds = -1.0;
};
