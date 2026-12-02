// WS5 (gt-flow): the capability log (Flow/GTCapabilityLog.h): a card exists only for what rendered.
#include <set>
#include <string>

#include "Flow/GTCapabilityLog.h"
#include "GTTestHarness.h"
#include "Greybox/GTGreyboxMission.h"

GT_TEST(capability_log_lists_only_what_rendered_and_never_splats)
{
	FGTCapabilityLog Log;
	Log.BeginSession(12345, "synthetic_petrel", "PETREL", true);
	// Nothing recorded: no card at all, and each entry says why where it can.
	for (const FGTCapabilityEntry& E : Log.Entries()) { GT_CHECK_MSG(!E.bRendered, "%s rendered with no evidence", E.Id.c_str()); }
	GT_CHECK_EQ(Log.Entries().size(), 8);
	// Tiles streamed: only the tiles card appears.
	Log.Advance(3.0);
	Log.RecordTiles(0);
	GT_CHECK(!Log.TilesRendered());
	Log.RecordTiles(240);
	Log.Advance(80.0);
	Log.RecordTiles(312);
	Log.RecordTiles(100);
	auto E = Log.Entries();
	GT_CHECK(E[0].Id == "tiles" && E[0].bRendered && E[0].Detail == "312 tiles in view at peak");
	GT_CHECK_NEAR(E[0].FirstSeenSeconds, 3.0, 1e-9);
	GT_CHECK_NEAR(E[0].LastSeenSeconds, 83.0, 1e-9);
	GT_CHECK(!E[1].bRendered && !E[2].bRendered && !E[3].bRendered);
	// Bytes are quoted only once measured.
	GT_CHECK(E[0].Detail.find("MB") == std::string::npos);
	Log.RecordBytesStreamed(5ll * 1024 * 1024);
	GT_CHECK(Log.Entries()[0].Detail == "312 tiles in view at peak, 5 MB streamed");
	// Vector: needs an overlay ready and features on screen for a cumulative 2 s; always a technology preview.
	Log.RecordVectorFrame(1.0, false, 50, 3);
	GT_CHECK(!Log.VectorRendered());
	Log.RecordVectorFrame(1.0, true, 50, 3);
	GT_CHECK(!Log.VectorRendered());                       // 1 s is not enough
	Log.RecordVectorFrame(1.1, true, 80, 3);
	E = Log.Entries();
	GT_CHECK(E[1].bRendered && E[1].bTechnologyPreview && Log.VectorRendered());
	GT_CHECK(E[1].Detail == "3 layers, 80 features on screen at peak");
	// Splats render only after 2 s of the splat target really showing.
	GT_CHECK(!Log.SplatsRendered() && !E[2].bRendered && E[2].Detail == "not in this flight");
	Log.RecordSplatFrame(5.0, false);
	GT_CHECK(!Log.SplatsRendered());
	Log.RecordSplatFrame(1.0, true);
	GT_CHECK(!Log.SplatsRendered());
	Log.RecordSplatFrame(1.5, true);
	E = Log.Entries();
	GT_CHECK(Log.SplatsRendered() && E[2].bRendered && E[2].Detail == "captured scan streamed from Cesium ion, 2 s on screen");
}

GT_TEST(capability_log_imagery_sunsky_and_georef_render_only_on_their_own_evidence)
{
	FGTCapabilityLog Log;
	Log.BeginSession(11, "synthetic_petrel", "PETREL", true);
	Log.RecordImagery(0);                                   // no active overlay: nothing
	GT_CHECK(!Log.ImageryRendered() && !Log.SunSkyRendered() && !Log.GeorefRendered());
	Log.Advance(2.0);
	Log.RecordImagery(1);
	Log.RecordSunSky(14.5);
	Log.RecordGeoreference(44.6, -167.9 + 0.0);
	auto E = Log.Entries();
	GT_CHECK(E[4].Id == "imagery" && E[4].bRendered && E[4].Detail == "1 imagery overlay on the terrain tileset");
	GT_CHECK(E[5].Id == "sunsky" && E[5].bRendered && E[5].Detail == "solar time 14.5 h at the site");
	GT_CHECK(E[6].Id == "georef" && E[6].bRendered);
	GT_CHECK(!E[0].bRendered && !E[3].bRendered);           // tiles and styling still need their own evidence
	GT_CHECK_NEAR(E[4].FirstSeenSeconds, 2.0, 1e-9);
	// Clipping: needs a live clip (radius > 0) while the scan shows, for 2 s.
	Log.RecordTerrainClipFrame(5.0, 0.0);
	GT_CHECK(!Log.ClippingRendered());
	Log.RecordTerrainClipFrame(2.5, 70.0);
	GT_CHECK(Log.ClippingRendered() && Log.Entries()[7].Detail == "70 m radius clip under the scan");
}

GT_TEST(capability_log_placeholder_colouring_never_claims_cesium_styling)
{
	FGTCapabilityLog Log;
	Log.BeginSession(7, "synthetic_petrel", "PETREL", true);
	// The relay compound is coloured by the project's own code from the floor query: record that as the placeholder.
	Log.RecordPlaceholderColouring(4);
	Log.RecordPlaceholderLensChange();
	Log.RecordPlaceholderLensChange();
	Log.RecordPlaceholderPick();
	GT_CHECK(!Log.StylingRendered() && !Log.Entries()[3].bRendered);
	GT_CHECK(Log.Entries()[3].Detail == "no Cesium style class in this build");
	GT_CHECK_EQ(Log.GetEvidence().PlaceholderLensChanges, 2);
	// A style class that ran but read no property is still not a card; reading one makes it a card.
	Log.RecordCesiumStyling(5, 5, false);
	GT_CHECK(!Log.StylingRendered());
	Log.RecordCesiumStyling(5, 3, true);
	Log.RecordCesiumLensChange();
	Log.RecordCesiumPick();
	GT_CHECK(Log.StylingRendered() && Log.Entries()[3].Detail == "8 structures styled, 1 lens changes, 1 picks");
}

GT_TEST(capability_log_session_id_short_code_and_json_round_trip)
{
	GT_CHECK(GTMakeSessionId(1) != GTMakeSessionId(2));
	GT_CHECK(GTMakeSessionId(99) == GTMakeSessionId(99));
	GT_CHECK_EQ(GTMakeSessionId(5).size(), 16);
	std::set<std::string> Codes;
	for (uint64_t Seed = 0; Seed < 2000; ++Seed)
	{
		const std::string Code = GTShortCodeFromSessionId(GTMakeSessionId(Seed));
		GT_CHECK_EQ(Code.size(), 6);
		GT_CHECK(Code.find_first_of("0O1IL") == std::string::npos);
		Codes.insert(Code);
	}
	GT_CHECK_MSG(Codes.size() >= 1998, "short code collisions: %zu distinct of 2000", Codes.size());
	GT_INFO("2000 sessions gave %zu distinct short codes (example %s)", Codes.size(), Codes.begin()->c_str());

	FGTCapabilityLog Log;
	Log.BeginSession(42, "synthetic_petrel", "PETREL", true);
	Log.Advance(10.0);
	Log.RecordTiles(150);
	Log.RecordPlaceholderColouring(4);
	const std::string Json = Log.ToJson();
	FGTJsonValue Doc;
	std::string Error;
	GT_CHECK_MSG(GTParseJson(Json, Doc, Error), "own JSON did not parse: %s", Error.c_str());
	std::string S;
	GT_CHECK(Doc.GetString("schema", S) && S == "groundtruth.capability_log/1");
	GT_CHECK(Doc.GetString("session_id", S) && S == Log.GetSessionId());
	GT_CHECK(Doc.GetString("short_code", S) && S == Log.GetShortCode());
	const FGTJsonValue* Caps = Doc.Find("capabilities");
	GT_CHECK(Caps && Caps->Items.size() == 8);
	if (Caps && Caps->Items.size() == 8)
	{
		bool b = false;
		GT_CHECK(Caps->Items[0].GetBool("rendered", b) && b);
		GT_CHECK(Caps->Items[1].GetBool("rendered", b) && !b);
		GT_CHECK(Caps->Items[1].GetBool("technology_preview", b) && b);
		GT_CHECK(Caps->Items[2].GetBool("rendered", b) && !b);
		GT_CHECK(Caps->Items[3].GetBool("rendered", b) && !b);
	}
	double N = 0;
	GT_CHECK(Doc.FindPath({"evidence", "tiles_loaded_peak"}) && Doc.FindPath({"evidence", "tiles_loaded_peak"})->NumberValue == 150.0);
	GT_CHECK(Doc.FindPath({"placeholder", "structures_coloured"}) && Doc.FindPath({"placeholder", "structures_coloured"})->NumberValue == 4.0);
	(void)N;
}

GT_TEST(capability_log_windows_come_from_recorded_times_on_the_session_and_flight_clocks)
{
	// A session like the one in the first autopilot run: tiles are streaming from the start, the flight launches at 22 s and lasts 32 s.
	FGTCapabilityLog Log;
	Log.BeginSession(5, "real_petrel_milford_r2", "PETREL", false);
	for (int Second = 0; Second < 80; ++Second)
	{
		if (Second == 22) { Log.MarkFlightStart(); }
		if (Second == 54) { Log.MarkFlightEnd(); }
		Log.Advance(1.0);
		Log.RecordTiles(200 + Second);
	}
	const FGTCapabilityEntry Tiles = Log.Entries()[0];
	GT_CHECK(Tiles.bRendered);
	GT_CHECK_NEAR(Tiles.FirstSeenSeconds, 1.0, 1e-9);          // the first sample, not a script value
	GT_CHECK_NEAR(Tiles.LastSeenSeconds, 80.0, 1e-9);          // the last sample of the session
	GT_CHECK(Tiles.bSeenInFlight);
	GT_CHECK_NEAR(Tiles.FlightFirstSeconds, 0.0, 1e-9);        // rendering from launch...
	GT_CHECK_NEAR(Tiles.FlightLastSeconds, 32.0, 1e-9);        // ...to the end of the 32 s flight, not past it
	GT_CHECK_NEAR(Log.GetFlightStartSeconds(), 22.0, 1e-9);
	GT_CHECK_NEAR(Log.GetFlightEndSeconds(), 54.0, 1e-9);
	// A capability that never rendered has no window; one that stopped before the flight is not "seen in flight".
	GT_CHECK(!Log.Entries()[1].bSeenInFlight && !Log.Entries()[3].bSeenInFlight);
	FGTCapabilityLog Early;
	Early.BeginSession(6, "m", "PETREL", true);
	Early.Advance(1.0); Early.RecordTiles(10);
	Early.Advance(1.0); Early.RecordTiles(10);
	Early.Advance(10.0);
	Early.MarkFlightStart();
	Early.Advance(5.0);
	Early.MarkFlightEnd();
	GT_CHECK(Early.Entries()[0].bRendered && !Early.Entries()[0].bSeenInFlight);
	// A flight still running: the window ends at the latest sample.
	FGTCapabilityLog Live;
	Live.BeginSession(7, "m", "PETREL", true);
	Live.Advance(3.0); Live.RecordTiles(5);
	Live.MarkFlightStart();
	Live.Advance(4.0); Live.RecordTiles(5);
	GT_CHECK_NEAR(Live.Entries()[0].FlightLastSeconds, 4.0, 1e-9);
	// The JSON carries them and parses.
	FGTJsonValue Doc;
	std::string Error;
	GT_CHECK_MSG(GTParseJson(Log.ToJson(), Doc, Error), "%s", Error.c_str());
	double N = 0.0;
	GT_CHECK(Doc.GetNumber("flight_start_s", N) && N == 22.0 && Doc.GetNumber("flight_end_s", N) && N == 54.0);
	const FGTJsonValue* Caps = Doc.Find("capabilities");
	GT_CHECK(Caps && Caps->Items[0].GetNumber("flight_last_s", N) && N == 32.0);
}

GT_TEST(capability_log_records_corridor_evidence_without_making_a_card)
{
	FGTCapabilityLog Log;
	Log.BeginSession(777, "real_lantern_zion", "LANTERN", false);
	Log.RecordCorridor(true, true, 900.0, 3, 1, 4.2, 12.5, 6.0, 600);
	GT_CHECK_EQ(Log.Entries().size(), 8);                                         // still the eight Cesium capabilities
	for (const FGTCapabilityEntry& E : Log.Entries()) { GT_CHECK_MSG(!E.bRendered, "%s rendered from corridor evidence alone", E.Id.c_str()); }
	const std::string Json = Log.ToJson();
	GT_CHECK(Json.find("\"project_corridor\"") != std::string::npos);
	Log.RecordAcquisition(true, 2, 500);                                          // 2 of 4 keypad slots right
	FGTJsonValue AcqDoc;
	std::string AcqError;
	GT_CHECK_MSG(GTParseJson(Log.ToJson(), AcqDoc, AcqError), "%s", AcqError.c_str());
	const FGTJsonValue* Correct = AcqDoc.FindPath({"acquisition", "correct_of_4"});
	GT_CHECK(Correct && Correct->NumberValue == 2.0);
	GT_CHECK(Json.find("never Google geometry") != std::string::npos);
	GT_CHECK(Json.find("\"near_misses\":3") != std::string::npos && Json.find("\"wall_contacts\":1") != std::string::npos && Json.find("\"close_points\":600") != std::string::npos);
	FGTJsonValue Doc;
	std::string Error;
	GT_CHECK_MSG(GTParseJson(Json, Doc, Error), "%s", Error.c_str());
	GT_INFO("capability log corridor block: %s", Json.substr(Json.find("\"project_corridor\"")).c_str());
}
