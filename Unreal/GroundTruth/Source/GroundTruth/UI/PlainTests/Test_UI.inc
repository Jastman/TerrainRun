// Ground Truth UI (WS6, gt-ui): plain-C++ tests for UI/GTUILogic, GTUITokens, GTUIImage and GTUIGallerySamples. This file has the
// extension .inc on purpose: UnrealBuildTool compiles every .cpp under the module, and this one must only be built by
// run_ui_tests.sh (which uses the harness in Source/GroundTruthTests, read only).

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <limits>
#include <set>
#include <string>
#include <vector>

#include "GTTestHarness.h"
#include "Flow/GTDebriefBuilder.h"
#include "UI/GTBingTiles.h"
#include "UI/GTUIAnim.h"
#include "UI/GTUIGallerySamples.h"
#include "UI/GTUIImage.h"
#include "UI/GTUILogic.h"
#include "UI/GTUITokens.h"

namespace
{
	bool GTUIContains(const std::string& Haystack, const std::string& Needle) { return Haystack.find(Needle) != std::string::npos; }

	std::string GTUISourceDir()
	{
		std::string Here = __FILE__;
		const size_t Slash = Here.find_last_of('/');
		return (Slash == std::string::npos ? std::string(".") : Here.substr(0, Slash)) + "/..";
	}

	bool GTUIReadText(const std::string& Path, std::string& Out)
	{
		std::ifstream In(Path, std::ios::binary);
		if (!In) { return false; }
		Out.assign(std::istreambuf_iterator<char>(In), std::istreambuf_iterator<char>());
		return true;
	}

	std::string GTUILowerCase(std::string S)
	{
		for (char& C : S) { C = static_cast<char>(std::tolower(static_cast<unsigned char>(C))); }
		return S;
	}
}

GT_TEST(ui_tokens_match_the_storyboard_hex_values)
{
	using namespace GTUI;
	GT_CHECK_NEAR(Night.R * 255.0f, 0x07, 0.01); GT_CHECK_NEAR(Night.G * 255.0f, 0x0B, 0.01); GT_CHECK_NEAR(Night.B * 255.0f, 0x10, 0.01);
	GT_CHECK_NEAR(Amber.R * 255.0f, 0xFF, 0.01); GT_CHECK_NEAR(Amber.G * 255.0f, 0xB1, 0.01); GT_CHECK_NEAR(Amber.B * 255.0f, 0x3B, 0.01);
	GT_CHECK_NEAR(Cyan.R * 255.0f, 0x3F, 0.01); GT_CHECK_NEAR(Cyan.G * 255.0f, 0xE0, 0.01); GT_CHECK_NEAR(Cyan.B * 255.0f, 0xD2, 0.01);
	GT_CHECK_NEAR(Red.R * 255.0f, 0xFF, 0.01); GT_CHECK_NEAR(Red.G * 255.0f, 0x4A, 0.01); GT_CHECK_NEAR(Red.B * 255.0f, 0x57, 0.01);
	GT_CHECK_NEAR(GlassFill.A, 0.64, 1e-6);
	GT_CHECK_NEAR(kGlassBlurStrength, 6.0, 1e-6);
	GT_CHECK_EQ(kNightHex, 0x070B10);
	GT_CHECK_EQ(kAmberHex, 0xFFB13B);
	GT_CHECK_EQ(kCyanHex, 0x3FE0D2);
	GT_CHECK_EQ(kRedHex, 0xFF4A57);
	GT_CHECK(kMinTextPx >= 22.0f);
	GT_CHECK(kBodyPx >= kMinTextPx);
	GT_CHECK(kCreditKeepOutPx >= 48.0f);
}

GT_TEST(ui_format_clock_and_tenths)
{
	using namespace GTUI;
	GT_CHECK(FormatClock(47.9) == "0:47");
	GT_CHECK(FormatClock(0.0) == "0:00");
	GT_CHECK(FormatClock(107.0) == "1:47");
	GT_CHECK(FormatClock(-3.0) == "0:00");
	GT_CHECK(FormatClock(std::numeric_limits<double>::quiet_NaN()) == "0:00");
	GT_CHECK(FormatClockTenths(45.2) == "0:45.2");
	GT_CHECK(FormatClockTenths(59.96) == "0:59.9");   // floors, never reads 0:60.0
	GT_CHECK(FormatClockTenths(60.0) == "1:00.0");
	GT_CHECK(FormatPar(50.0) == "0:50");
	GT_CHECK(FormatSeconds1(1.84) == "1.8 s");
}

GT_TEST(ui_margin_text_has_the_hidden_positive_convention)
{
	using namespace GTUI;
	GT_CHECK(FormatMargin(38.0) == "+38 m");
	GT_CHECK(FormatMargin(-12.0) == std::string(kMinus) + "12 m");
	GT_CHECK(FormatMargin(0.0) == "+0.0 m");
	GT_CHECK(FormatMargin(0.4) == "+0.4 m");
	GT_CHECK(FormatMargin(-0.4) == std::string(kMinus) + "0.4 m");
	GT_CHECK(FormatMargin(std::numeric_limits<double>::infinity()) == "-- m");
	// A seen (negative) margin never prints an ASCII hyphen as its sign: the real minus sign is U+2212.
	GT_CHECK(FormatMargin(-12.0).find('-') == std::string::npos);
	GT_CHECK(std::string(kMinus).size() == 3);
	GT_CHECK(FormatMargin(-12.0).rfind(kMinus, 0) == 0);
	GT_CHECK(FormatMargin(12.0).rfind("+", 0) == 0);
}

GT_TEST(ui_margin_state_gauge_and_colour_agree)
{
	using namespace GTUI;
	GT_CHECK(ClassifyMargin(true, false) == EMarginState::Hidden);
	GT_CHECK(ClassifyMargin(true, true) == EMarginState::Seen);
	GT_CHECK(ClassifyMargin(false, true) == EMarginState::NoFloor);
	GT_CHECK(std::string(MarginWord(EMarginState::Hidden)) == "HIDDEN BY TERRAIN");
	GT_CHECK(std::string(MarginWord(EMarginState::Seen)) == "SEEN BY RADAR");
	GT_CHECK(std::string(MarginShortWord(EMarginState::Hidden)) == "HIDDEN");
	// Sign, colour and word all say the same thing.
	GT_CHECK(MarginColor(EMarginState::Hidden).G > MarginColor(EMarginState::Hidden).R);   // cyan
	GT_CHECK(MarginColor(EMarginState::Seen).R > MarginColor(EMarginState::Seen).G);        // red
	GT_CHECK_NEAR(GaugeFraction(50.0, 100.0), 0.5, 1e-6);
	GT_CHECK_NEAR(GaugeFraction(-50.0, 100.0), -0.5, 1e-6);
	GT_CHECK_NEAR(GaugeFraction(500.0, 100.0), 1.0, 1e-6);
	GT_CHECK_NEAR(GaugeFraction(-500.0, 100.0), -1.0, 1e-6);
	GT_CHECK_NEAR(GaugeFraction(std::numeric_limits<double>::quiet_NaN(), 100.0), 0.0, 1e-9);
	GT_CHECK_NEAR(GaugeFraction(10.0, 0.0), 0.0, 1e-9);
	for (double M = -300.0; M <= 300.0; M += 7.0)
	{
		const float F = GaugeFraction(M, 100.0);
		GT_CHECK((M > 0.0) == (F > 0.0) || F == 0.0f);   // hidden is always the positive (right) side
	}
	// The same half ranges as the greybox HUD.
	GT_CHECK_NEAR(GaugeHalfRangeM(EGTAircraftId::Lantern), 40.0, 1e-9);
	GT_CHECK_NEAR(GaugeHalfRangeM(EGTAircraftId::Petrel), 100.0, 1e-9);
	GT_CHECK_NEAR(GaugeHalfRangeM(EGTAircraftId::Halcyon), 300.0, 1e-9);
}

GT_TEST(ui_distance_and_count_formats)
{
	using namespace GTUI;
	GT_CHECK(FormatKm(8200.0) == "8.2 km");
	GT_CHECK(FormatKm(700.0) == "0.7 km");
	GT_CHECK(FormatKm(12000.0) == "12 km");
	GT_CHECK(FormatKm(9900.0) == "9.9 km");
	GT_CHECK(FormatDistance(640.0) == "640 m");
	GT_CHECK(FormatDistance(2700.0) == "2.7 km");
	GT_CHECK(FormatCount(14880) == "14,880");
	GT_CHECK(FormatCount(999) == "999");
	GT_CHECK(FormatCount(1000000) == "1,000,000");
	GT_CHECK(FormatCount(0) == "0");
	GT_CHECK(FormatAltitude(8000000.0) == "8,000 km");
	GT_CHECK(FormatAltitude(118000.0) == "118 km");
	GT_CHECK(FormatAltitude(2400.0) == "2.4 km");
	GT_CHECK(FormatAltitude(600.0) == "600 m");
	GT_CHECK(FormatAltitude(-5.0) == "0 m");
}

GT_TEST(ui_capability_cards_show_only_rendered_entries)
{
	using namespace GTUI;
	std::vector<FGTCapabilityEntry> E(4);
	E[0].Id = "tiles"; E[0].Name = "Streaming 3D Tiles"; E[0].bRendered = true; E[0].FirstSeenSeconds = 0.0; E[0].LastSeenSeconds = 87.0;
	E[1].Id = "vector"; E[1].Name = "Vector tiles"; E[1].bRendered = false;
	E[2].Id = "styling"; E[2].Name = "Metadata styling"; E[2].bRendered = true; E[2].FirstSeenSeconds = 24.0; E[2].LastSeenSeconds = 87.0;
	E[3].Id = "splats"; E[3].Name = "Gaussian splats"; E[3].bRendered = true;
	std::vector<FCapabilityCard> Cards = BuildCapabilityCards(E);
	GT_CHECK_EQ(Cards.size(), 3);                      // vector not rendered; tiles, styling and splats show
	GT_CHECK(Cards.size() == 3 && Cards[0].Id == "tiles" && Cards[1].Id == "styling" && Cards[2].Id == "splats");
	GT_CHECK(Cards.size() == 3 && Cards[0].Number == "01" && Cards[1].Number == "02" && Cards[2].Number == "03");   // no gap where a card was removed
	GT_CHECK(Cards.size() == 3 && Cards[0].SeenText == std::string("Session 0:00 ") + kEnDash + " 1:27");   // no flight window: the session clock, labelled
	// All off: no cards at all.
	for (FGTCapabilityEntry& X : E) { X.bRendered = false; }
	GT_CHECK_EQ(BuildCapabilityCards(E).size(), 0);
	GT_CHECK_EQ(BuildCapabilityCards({}).size(), 0);
}

GT_TEST(ui_splat_cards_show_only_when_the_entry_rendered)
{
	using namespace GTUI;
	GT_CHECK(!kSplatCardsParked);
	for (const char* Id : { "splats", "splat", "SPLATS", "gaussian_splats" })
	{
		FGTCapabilityEntry S;
		S.Id = Id; S.Name = "Anything"; S.bRendered = true;
		GT_CHECK_MSG(IsSplatEntry(S), "id %s", Id);
		GT_CHECK_MSG(BuildCapabilityCards({ S }).size() == 1, "id %s built no card", Id);
		S.bRendered = false;
		GT_CHECK_MSG(BuildCapabilityCards({ S }).empty(), "id %s built a card without rendering", Id);
	}
	FGTCapabilityEntry ByName;
	ByName.Id = "scan"; ByName.Name = "Gaussian splats with LOD"; ByName.bRendered = true;
	GT_CHECK(BuildCapabilityCards({ ByName }).size() == 1);
}

GT_TEST(ui_vector_card_always_says_technology_preview)
{
	using namespace GTUI;
	FGTCapabilityEntry V;
	V.Id = "vector"; V.Name = "Vector tiles"; V.bRendered = true; V.bTechnologyPreview = false;   // even if the flow forgot the flag
	std::vector<FCapabilityCard> Cards = BuildCapabilityCards({ V });
	GT_CHECK_EQ(Cards.size(), 1);
	GT_CHECK(Cards.size() == 1 && Cards[0].bTechnologyPreview);
	GT_CHECK(std::string(kTechnologyPreview) == "technology preview");
	FGTCapabilityEntry T;
	T.Id = "tiles"; T.Name = "Streaming 3D Tiles"; T.bRendered = true;
	GT_CHECK(!BuildCapabilityCards({ T })[0].bTechnologyPreview);
}

GT_TEST(ui_capability_cards_cap_at_four)
{
	using namespace GTUI;
	std::vector<FGTCapabilityEntry> E;
	for (int I = 0; I < 7; ++I)
	{
		FGTCapabilityEntry X;
		X.Id = "cap" + std::to_string(I); X.Name = "Cap " + std::to_string(I); X.bRendered = true;
		E.push_back(X);
	}
	GT_CHECK_EQ(BuildCapabilityCards(E).size(), 4);
}

GT_TEST(ui_prompts_follow_the_aircraft_and_the_device)
{
	using namespace GTUI;
	auto Joined = [](const std::vector<FPrompt>& P) { std::string S; for (const FPrompt& X : P) { S += GTUILowerCase(X.Label) + "|" + GTUILowerCase(X.KeyHint) + "|"; } return S; };
	const std::vector<FPrompt> Wing = FlyPrompts(EGTAircraftId::Petrel, {});
	const std::vector<FPrompt> Jet = FlyPrompts(EGTAircraftId::Halcyon, {});
	const std::vector<FPrompt> Hex = FlyPrompts(EGTAircraftId::Lantern, {});
	GT_CHECK_EQ(Wing.size(), 3); GT_CHECK_EQ(Jet.size(), 3); GT_CHECK_EQ(Hex.size(), 3);
	GT_CHECK(!GTUIContains(Joined(Wing), "hover") && !GTUIContains(Joined(Wing), "strafe"));   // fixed wing never hovers or strafes
	GT_CHECK(!GTUIContains(Joined(Jet), "hover") && !GTUIContains(Joined(Jet), "strafe"));
	GT_CHECK(GTUIContains(Joined(Hex), "strafe"));
	GT_CHECK(IsMultirotor(EGTAircraftId::Lantern) && IsMultirotor(EGTAircraftId::Moth) && !IsMultirotor(EGTAircraftId::Petrel));
	// The short storyboard labels, always: the flow's long strings ("STEER: LEFT STICK") are ignored because they overflow the pills.
	// 2026-11-10 (gt-input): one pill per control and no stick shown twice (Jake saw LS listed for steer AND for climb and took it for a conflict).
	GT_CHECK(Wing[0].Label == "Steer, climb" && Wing[1].Label == "Faster" && Wing[2].Label == "Slower");
	GT_CHECK(Wing[0].Glyph == "LS" && Wing[1].Glyph == "RT" && Wing[2].Glyph == "LT");
	GT_CHECK(Hex[0].Glyph == "LS" && Hex[1].Glyph == "RS" && Hex[2].Glyph == "RT LT");
	for (const std::vector<FPrompt>* Set : { &Wing, &Jet, &Hex })
	{
		for (size_t I = 0; I < Set->size(); ++I)
		{
			for (size_t J = I + 1; J < Set->size(); ++J) { GT_CHECK((*Set)[I].Glyph != (*Set)[J].Glyph && (*Set)[I].KeyGlyph != (*Set)[J].KeyGlyph); }
		}
	}
	// The keyboard words match the input layer: W S climb on a wing, Shift or E faster, Ctrl or Q slower; a multirotor's Ctrl goes down.
	GT_CHECK(GTUIContains(GTUILowerCase(Wing[0].KeyHint), "w s climb") && GTUIContains(GTUILowerCase(Wing[1].KeyHint), "shift") && GTUIContains(GTUILowerCase(Wing[2].KeyHint), "ctrl"));
	GT_CHECK(GTUIContains(GTUILowerCase(Hex[2].KeyHint), "ctrl down"));
	const std::vector<FPrompt> Live = FlyPrompts(EGTAircraftId::Petrel, { "STEER: LEFT STICK", "SPEED: TRIGGERS", "HUG TERRAIN: STICK UP AND DOWN" });
	GT_CHECK(Live[0].Label == "Steer, climb" && Live[2].Label == "Slower");
	for (const FPrompt& P : Wing) { GT_CHECK(P.Label.size() <= 12 && !P.KeyHint.empty() && !P.KeyGlyph.empty()); }
	// The pill faces follow the device: pad glyph and keyboard words, or key and pad button.
	std::string Glyph, Second;
	PromptFaces(Wing[0], false, Glyph, Second);
	GT_CHECK(Glyph == "LS" && Second == Wing[0].KeyHint);
	PromptFaces(Wing[0], true, Glyph, Second);
	GT_CHECK(Glyph == "WASD" && Second == "Pad LS");
	// Every gamepad action of the booth has a keyboard equivalent shown.
	for (const char* Action : { "confirm", "lens", "floor", "back", "choose", "letters" })
	{
		const FPrompt P = ActionPrompt(Action);
		GT_CHECK_MSG(!P.Glyph.empty() && !P.KeyGlyph.empty() && !P.KeyHint.empty(), "action %s", Action);
	}
	GT_CHECK(ActionPrompt("confirm").KeyHint == "Enter or Space");
	GT_CHECK(ActionPrompt("back").KeyGlyph == "ESC");
	GT_CHECK(ActionPrompt("floor").KeyGlyph == "T" && ActionPrompt("lens").KeyGlyph == "X");   // the keys the input layer maps (T toggles the floor; there is no Y key)
}

GT_TEST(ui_hit_list_finds_the_topmost_target_and_scrub_values)
{
	FGTUIHitList H;
	H.Add(GTUIMakeTarget(EGTUITargetKind::WallStart), 0, 0, 1920, 1080);
	H.Add(GTUIMakeTarget(EGTUITargetKind::PromptA), 58, 830, 300, 80);
	H.Add(GTUIMakeTarget(EGTUITargetKind::ReplayScrub), 100, 800, 1000, 40);
	H.Add(GTUIMakeTarget(EGTUITargetKind::None), 0, 0, 10, 10);       // a None target is never stored
	H.Add(GTUIMakeTarget(EGTUITargetKind::PromptX), 0, 0, 0, 50);     // an empty rectangle is never stored
	GT_CHECK_EQ(H.Count(), 3);
	GT_CHECK(H.Resolve(100, 100).Kind == EGTUITargetKind::WallStart);   // the fallback underneath
	GT_CHECK(H.Resolve(200, 850).Kind == EGTUITargetKind::PromptA);     // later entries sit on top
	GT_CHECK(H.Resolve(357.9f, 909.9f).Kind == EGTUITargetKind::PromptA);
	GT_CHECK(H.Resolve(358.1f, 850).Kind == EGTUITargetKind::WallStart);  // the rectangle is half open
	const FGTUITarget Scrub = H.Resolve(600, 820);
	GT_CHECK(Scrub.Kind == EGTUITargetKind::ReplayScrub);
	GT_CHECK_NEAR(Scrub.Value, 0.5, 1e-4);
	GT_CHECK_NEAR(H.Resolve(100, 820).Value, 0.0, 1e-4);
	GT_CHECK_NEAR(H.Resolve(1099.9f, 820).Value, 1.0, 1e-2);
	GT_CHECK(FGTUIHitList().Resolve(5, 5).IsNone());                     // an empty list finds nothing
	H.Reset();
	GT_CHECK_EQ(H.Count(), 0);
	// Target identity ignores Value; letters differ by slot and direction.
	FGTUITarget A = GTUIMakeTarget(EGTUITargetKind::InitialLetter, 1, 1), B = A;
	B.Value = 0.7f;
	GT_CHECK(A.Same(B));
	GT_CHECK(!A.Same(GTUIMakeTarget(EGTUITargetKind::InitialLetter, 1, -1)));
	GT_CHECK(!A.Same(GTUIMakeTarget(EGTUITargetKind::InitialLetter, 2, 1)));
}

GT_TEST(ui_visitor_mission_name_is_short_and_never_a_developer_label)
{
	using namespace GTUI;
	FGTFlowSnapshot S;
	S.Mission.MissionName = "PETREL: MILFORD SOUND HEAD (REAL TERRAIN)";
	S.Mission.AircraftName = "PETREL";
	GT_CHECK(VisitorMissionName(S) == "MILFORD SOUND HEAD");                 // no tag, no prefix
	FGTAircraftChoice C;
	C.Id = EGTAircraftId::Petrel; C.TerrainText = "Fjord coast";
	S.Aircraft = { C };
	GT_CHECK(VisitorMissionName(S) == "Fjord coast");                         // the terrain type wins
	S.Aircraft[0].TerrainText.clear();
	S.Mission.MissionName = "(REAL TERRAIN)";
	GT_CHECK(VisitorMissionName(S) == "Mission");
	S.Mission.MissionName = "Relay recon (synthetic) ";
	GT_CHECK(VisitorMissionName(S) == "Relay recon");
	GT_CHECK(GTUIContains(GTUILowerCase(VisitorMissionName(S)), "real terrain") == false);
}

GT_TEST(ui_label_separation_moves_colliding_labels_apart)
{
	using namespace GTUI;
	std::vector<FLabelBox> L = { { 100, 100, 150, 26 }, { 110, 108, 190, 26 }, { 105, 112, 120, 26 }, { 400, 100, 90, 26 } };
	SeparateLabels(L, 4.0f, 0.0f, 400.0f);
	for (size_t I = 0; I < L.size(); ++I)
	{
		for (size_t J = I + 1; J < L.size(); ++J)
		{
			const bool bOverlap = L[I].X < L[J].X + L[J].W && L[J].X < L[I].X + L[I].W && L[I].Y < L[J].Y + L[J].H && L[J].Y < L[I].Y + L[I].H;
			GT_CHECK_MSG(!bOverlap, "labels %zu and %zu still overlap", I, J);
		}
		GT_CHECK(L[I].Y >= 0.0f && L[I].Y + L[I].H <= 400.0f);
	}
	GT_CHECK_NEAR(L[0].Y, 100.0, 1e-6);   // the first label never moves
	GT_CHECK_NEAR(L[3].X, 400.0, 1e-6);   // x never changes
	// No room below: pushed up instead, still inside the box.
	std::vector<FLabelBox> Tight = { { 0, 170, 100, 26 }, { 0, 175, 100, 26 } };
	SeparateLabels(Tight, 4.0f, 0.0f, 200.0f);
	GT_CHECK(Tight[1].Y + Tight[1].H <= 200.0f + 0.01f && Tight[1].Y >= 0.0f);
}

GT_TEST(ui_debrief_map_fits_the_track_and_keeps_a_far_radar_off_the_fit)
{
	using namespace GTUI;
	FGTFlowSnapshot S;
	S.Mission.bValid = true;
	S.Mission.Relay = { 900.0, 300.0 };
	S.Mission.bHasRadar = true;
	S.Mission.Radar = { 200.0, 400.0 };
	// A track 900 m wide and 300 m high, in the middle of a mission extent that is 8 km wide.
	S.Mission.MapMinEastM = -4000.0; S.Mission.MapMaxEastM = 4000.0; S.Mission.MapMinNorthM = -3000.0; S.Mission.MapMaxNorthM = 3000.0;
	for (int I = 0; I <= 20; ++I)
	{
		FGTTrackPoint P;
		P.EastM = 0.0 + 45.0 * I; P.NorthM = 150.0 + 15.0 * I;
		S.Debrief.Track.push_back(P);
	}
	double E0, E1, N0, N1;
	bool bRadar = false;
	GT_CHECK(DebriefMapBounds(S, E0, E1, N0, N1, bRadar));
	GT_CHECK(!bRadar);   // map pass 2026-11-12: the radar site never joins the fit; the map is zoomed on the track, route and band
	GT_CHECK((E1 - E0) < 1600.0);   // not the 8 km extent
	// The track fills the map: at least 55 percent of the width.
	const FMapFit Fit = FitMap(E0, E1, N0, N1, 1156.0f, 646.0f);
	GT_CHECK_MSG(900.0 * Fit.Scale / 1156.0 > 0.55, "track fills %.2f of the width", 900.0 * Fit.Scale / 1156.0);
	GT_INFO("track fills %.0f percent of the map width", 100.0 * 900.0 * Fit.Scale / 1156.0);
	// A radar 12 km away stays out of the fit too.
	S.Mission.Radar = { 9000.0, 7000.0 };
	GT_CHECK(DebriefMapBounds(S, E0, E1, N0, N1, bRadar));
	GT_CHECK(!bRadar);
	GT_CHECK((E1 - E0) < 1600.0);
	// FillMapBox grows the bounds to the box aspect (no letterbox) and slides them inside an outer extent.
	{
		double A0 = -100.0, A1 = 100.0, B0 = -900.0, B1 = -880.0;
		const double Outer[4] = { -1000.0, 1000.0, -1000.0, 1000.0 };
		FillMapBox(A0, A1, B0, B1, 400.0f, 200.0f, Outer);
		GT_CHECK(std::fabs((A1 - A0) / (B1 - B0) - 2.0) < 1e-6);
		GT_CHECK(B0 >= -1000.0 - 1e-6);
		const FMapFit Full = FitMap(A0, A1, B0, B1, 400.0f, 200.0f);
		GT_CHECK(std::fabs(Full.OffsetX) < 0.5f && std::fabs(Full.OffsetY) < 0.5f);
	}
	// Nothing to fit: false.
	FGTFlowSnapshot Empty;
	GT_CHECK(!DebriefMapBounds(Empty, E0, E1, N0, N1, bRadar));
}

GT_TEST(ui_footer_geometry_leaves_room_and_the_credit_band_is_reserved)
{
	using namespace GTUI;
	// From the bottom: the credit band, then the one disclaimer line, then up to three small attribution lines, then the content.
	GT_CHECK(kDesignHeight - kCreditKeepOutPx >= kDisclaimerY + 26.0f);
	const float AttributionTop = kDisclaimerY - 4.0f - kFooterLine * static_cast<float>(kFooterMaxLines);
	GT_CHECK_MSG(kContentBottom <= AttributionTop, "content bottom %.0f vs attribution top %.0f", kContentBottom, AttributionTop);
	GT_CHECK(kFooterPx >= 12.0f && kFooterPx < kMinTextPx);   // the credit text is the only text allowed under the 22 px floor
	GT_CHECK(kCreditKeepOutPx >= 64.0f);
}

GT_TEST(ui_resolve_aircraft_from_the_snapshot)
{
	using namespace GTUI;
	FGTFlowSnapshot S;
	GT_CHECK(ResolveAircraft(S) == EGTAircraftId::Petrel);   // nothing known: PETREL
	FGTAircraftChoice A, B;
	A.Id = EGTAircraftId::Lantern; B.Id = EGTAircraftId::Halcyon;
	S.Aircraft = { A, B };
	S.State = EGTFlowState::Choose;
	S.SelectedIndex = 1;
	GT_CHECK(ResolveAircraft(S) == EGTAircraftId::Halcyon);
	S.SelectedIndex = 0;
	GT_CHECK(ResolveAircraft(S) == EGTAircraftId::Lantern);
	S.State = EGTFlowState::Fly;
	S.Mission.AircraftName = "HALCYON";
	GT_CHECK(ResolveAircraft(S) == EGTAircraftId::Halcyon);   // the mission names the aircraft once the run starts
	S.Mission.AircraftName = "NOT AN AIRCRAFT";
	S.SelectedIndex = 7;                                      // out of range: no crash, PETREL
	GT_CHECK(ResolveAircraft(S) == EGTAircraftId::Petrel);
}

GT_TEST(ui_stack_rows_reflow_when_cards_are_removed)
{
	using namespace GTUI;
	const FRows Four = StackRows(4, 800.0f, 260.0f, 20.0f);
	GT_CHECK_NEAR(Four.RowHeight, 185.0, 1e-3);
	GT_CHECK_NEAR(Four.Total, 800.0, 1e-3);
	const FRows Three = StackRows(3, 800.0f, 260.0f, 20.0f);
	GT_CHECK_NEAR(Three.RowHeight, 253.333, 1e-2);
	const FRows One = StackRows(1, 800.0f, 260.0f, 20.0f);
	GT_CHECK_NEAR(One.RowHeight, 260.0, 1e-6);                // capped: one card does not balloon
	GT_CHECK_NEAR(One.Total, 260.0, 1e-6);
	GT_CHECK_NEAR(StackRows(0, 800.0f, 260.0f, 20.0f).Total, 0.0, 1e-9);
	GT_CHECK_NEAR(StackRows(3, 0.0f, 260.0f, 20.0f).Total, 0.0, 1e-9);
}

GT_TEST(ui_map_fit_is_north_up_and_centred)
{
	using namespace GTUI;
	const FMapFit Fit = FitMap(-1200.0, 1200.0, -700.0, 1000.0, 480.0f, 480.0f);
	GT_CHECK_NEAR(Fit.Scale, 0.2, 1e-6);
	GT_CHECK_NEAR(Fit.Width, 480.0, 1e-3);
	GT_CHECK_NEAR(Fit.Height, 340.0, 1e-3);
	GT_CHECK_NEAR(Fit.OffsetY, 70.0, 1e-3);
	// North is up: more north means a smaller y.
	GT_CHECK(MapY(Fit, 900.0, 1000.0) < MapY(Fit, 0.0, 1000.0));
	GT_CHECK_NEAR(MapX(Fit, -1200.0, -1200.0), 0.0, 1e-4);
	GT_CHECK_NEAR(MapX(Fit, 1200.0, -1200.0), 480.0, 1e-3);
	GT_CHECK_NEAR(MapY(Fit, 1000.0, 1000.0), 70.0, 1e-3);
	GT_CHECK_NEAR(FitMap(0.0, 0.0, 0.0, 0.0, 100.0f, 100.0f).Scale, 1.0, 1e-9);   // degenerate bounds do not divide by zero
	GT_CHECK_NEAR(FitMap(0.0, 10.0, 0.0, 10.0, 0.0f, 100.0f).Scale, 1.0, 1e-9);
}

GT_TEST(ui_drop_stage_is_thirds)
{
	using namespace GTUI;
	GT_CHECK_EQ(DropStageAt(0.0, 8.0).Index, 0);
	GT_CHECK_EQ(DropStageAt(2.6, 8.0).Index, 0);
	GT_CHECK_EQ(DropStageAt(2.7, 8.0).Index, 1);
	GT_CHECK_EQ(DropStageAt(5.4, 8.0).Index, 2);
	GT_CHECK_EQ(DropStageAt(8.0, 8.0).Index, 2);
	GT_CHECK_EQ(DropStageAt(99.0, 8.0).Index, 2);
	GT_CHECK_EQ(DropStageAt(1.0, 0.0).Index, 0);
	GT_CHECK_RANGE(DropStageAt(4.0, 8.0).Fraction, 0.0, 1.0);
	GT_CHECK(std::string(DropStageName(0)) == "Orbit" && std::string(DropStageName(1)) == "Region" && std::string(DropStageName(2)) == "Arrival");
}

GT_TEST(ui_easing_and_smoothing)
{
	using namespace GTUI;
	GT_CHECK_NEAR(EaseOutCubic(0.0f), 0.0, 1e-6); GT_CHECK_NEAR(EaseOutCubic(1.0f), 1.0, 1e-6);
	GT_CHECK_NEAR(EaseInOutCubic(0.0f), 0.0, 1e-6); GT_CHECK_NEAR(EaseInOutCubic(0.5f), 0.5, 1e-6); GT_CHECK_NEAR(EaseInOutCubic(1.0f), 1.0, 1e-6);
	GT_CHECK_NEAR(SmoothStep(0.5f), 0.5, 1e-6);
	float Prev = -1.0f;
	for (int I = 0; I <= 100; ++I)
	{
		const float T = static_cast<float>(I) / 100.0f;
		const float V = EaseOutCubic(T);
		GT_CHECK(V >= Prev - 1e-6f);
		Prev = V;
	}
	GT_CHECK_NEAR(EaseOutCubic(-4.0f), 0.0, 1e-6);
	GT_CHECK_NEAR(EaseOutCubic(9.0f), 1.0, 1e-6);
	GT_CHECK_NEAR(Clamp01(std::numeric_limits<float>::quiet_NaN()), 0.0, 1e-9);
	// Approach: frame-rate independent (ten 0.01 s steps equal one 0.1 s step), converges, and a zero half life snaps.
	float A = 0.0f;
	for (int I = 0; I < 10; ++I) { A = Approach(A, 1.0f, 0.05f, 0.01f); }
	const float B = Approach(0.0f, 1.0f, 0.05f, 0.1f);
	GT_CHECK_NEAR(A, B, 1e-4);
	GT_CHECK_NEAR(B, 0.75, 1e-4);                              // two half lives
	GT_CHECK_NEAR(Approach(0.3f, 1.0f, 0.0f, 0.016f), 1.0, 1e-6);
	GT_CHECK_NEAR(Approach(0.3f, 1.0f, 0.05f, 0.0f), 0.3, 1e-6);
	float C = 0.0f;
	for (int I = 0; I < 600; ++I) { C = Approach(C, -1.0f, 0.12f, 1.0f / 60.0f); }
	GT_CHECK_NEAR(C, -1.0, 1e-3);
	// Entrance groups start later one after another and all finish.
	GT_CHECK(EnterProgress(0.2f, 0) > EnterProgress(0.2f, 3));
	GT_CHECK_NEAR(EnterProgress(0.0f, 0), 0.0, 1e-6);
	GT_CHECK_NEAR(EnterProgress(3.0f, 5), 1.0, 1e-6);
	GT_CHECK_NEAR(Pulse(0.0f, 2.2f), 0.0, 1e-5);
	GT_CHECK_NEAR(Pulse(1.1f, 2.2f), 1.0, 1e-5);
}

GT_TEST(ui_outcome_text_has_no_difficulty_words)
{
	using namespace GTUI;
	GT_CHECK(std::string(OutcomeHeadline(EGTRunOutcome::Complete)) == "RELAY REACHED");
	GT_CHECK(std::string(OutcomeHeadline(EGTRunOutcome::Locked)) == "RADAR LOCK");
	GT_CHECK(std::string(OutcomeHeadline(EGTRunOutcome::TimedOut)) == "OUT OF TIME");
	GT_CHECK(std::string(OutcomeHeadline(EGTRunOutcome::Faulted)) == "RUN ENDED");
	GT_CHECK(std::string(OutcomeHeadline(EGTRunOutcome::Crashed)) == "CRASHED");   // 2026-11-10
	for (EGTRunOutcome O : { EGTRunOutcome::None, EGTRunOutcome::Complete, EGTRunOutcome::Locked, EGTRunOutcome::TimedOut, EGTRunOutcome::Faulted, EGTRunOutcome::Crashed })
	{
		const std::string Line = GTUILowerCase(OutcomeLine(O));
		GT_CHECK(Line.size() > 10);
		GT_CHECK(!GTUIContains(Line, "easy") && !GTUIContains(Line, "hard "));
	}
}

GT_TEST(ui_gallery_frames_cover_every_screen_with_honest_sample_data)
{
	using namespace GTUI;
	const std::vector<FGalleryFrame> Frames = BuildGalleryFrames();
	GT_CHECK(Frames.size() >= 22);
	std::set<std::string> Names;
	std::set<int> States;
	for (const FGalleryFrame& F : Frames)
	{
		GT_CHECK_MSG(Names.insert(F.Name).second, "duplicate frame name %s", F.Name.c_str());
		GT_CHECK(!F.Name.empty() && F.Name.find(' ') == std::string::npos && F.Name.find('/') == std::string::npos);
		if (!F.Extras.bGallerySwatches) { States.insert(static_cast<int>(F.Snapshot.State)); }
		GT_CHECK(F.SettleSeconds > 0.0f);
		// Every frame is tagged as sample data by name.
		GT_CHECK(F.Extras.GalleryTag == F.Name);
		// The Choose lists only finished aircraft (the card struct has no easy or hard field), and the sample must not pretend
		// that vector layers exist: none do yet.
		int Unfinished = 0;
		for (const FGTAircraftChoice& C : F.Snapshot.Aircraft)
		{
			if (!C.bFinished) { ++Unfinished; }
			GT_CHECK(!C.bVectorLayersReady);
		}
		// HALCYON is not built: it sits in the data as unfinished in every frame that has aircraft, and the screen must not list it.
		GT_CHECK_MSG(Unfinished == (F.Snapshot.Aircraft.empty() ? 0 : 1), "frame %s has %d unfinished aircraft", F.Name.c_str(), Unfinished);
		for (const FGTAircraftChoice& C : F.Snapshot.Aircraft) { GT_CHECK(C.bFinished == (C.Id != EGTAircraftId::Halcyon)); }
		for (const FGTUILeaderPage& Pg : F.Extras.LeaderPages) { for (const FGTUILeaderEntry& E : Pg.Rows) { GT_CHECK(E.Aircraft != EGTAircraftId::Halcyon); } }
		// A seen sample has a negative margin and a hidden sample a positive one.
		if (F.Snapshot.State == EGTFlowState::Fly)
		{
			const FGTLiveFlight& L = F.Snapshot.Live;
			GT_CHECK_MSG(L.bSeen == (L.HiddenMarginM < 0.0), "frame %s", F.Name.c_str());
		}
	}
	for (int S = 0; S <= static_cast<int>(EGTFlowState::Recap); ++S) { GT_CHECK_MSG(States.count(S) == 1, "no gallery frame for state %d", S); }
	GT_CHECK(Names.count("00_swatches") == 1 && Names.count("05b_fly_seen_lock") == 1 && Names.count("06b_recap_tiles_only") == 1);
	GT_INFO("%zu gallery frames", Frames.size());
}

GT_TEST(ui_gallery_recap_proves_the_splat_and_unrendered_gates)
{
	using namespace GTUI;
	for (const FGalleryFrame& F : BuildGalleryFrames())
	{
		if (F.Snapshot.State != EGTFlowState::Recap) { continue; }
		const std::vector<FCapabilityCard> Cards = BuildCapabilityCards(F.Snapshot.Capabilities);
		for (const FCapabilityCard& C : Cards)
		{
			GT_CHECK(GTUILowerCase(C.Sentence).find("never appear") == std::string::npos);
		}
		if (F.Name == "06b_recap")
		{
			GT_CHECK_EQ(Cards.size(), 4);   // four rendered entries: four cards
			GT_INFO("06b_recap builds %zu cards from %zu entries", Cards.size(), F.Snapshot.Capabilities.size());
			bool bVector = false;
			for (const FCapabilityCard& C : Cards) { if (C.Id == "vector") { bVector = C.bTechnologyPreview; } }
			GT_CHECK(bVector);
		}
		if (F.Name == "06b_recap_tiles_only") { GT_CHECK_EQ(Cards.size(), 1); }
	}
}

GT_TEST(ui_downscale_keeps_colour_and_does_not_bleed_through_transparency)
{
	using namespace GTUI;
	int W = 0, H = 0;
	FitWidth(2000, 428, 800, W, H);
	GT_CHECK_EQ(W, 800); GT_CHECK_EQ(H, 171);
	FitWidth(518, 125, 800, W, H);
	GT_CHECK_EQ(W, 518); GT_CHECK_EQ(H, 125);     // never enlarges
	// 4x4: the left two columns opaque white, the right two transparent black. The result must stay white where it has coverage.
	std::vector<uint8_t> Src(4 * 4 * 4, 0);
	for (int Y = 0; Y < 4; ++Y)
	{
		for (int X = 0; X < 2; ++X)
		{
			uint8_t* P = &Src[(static_cast<size_t>(Y) * 4 + static_cast<size_t>(X)) * 4];
			P[0] = 255; P[1] = 255; P[2] = 255; P[3] = 255;
		}
	}
	std::vector<uint8_t> Out;
	GT_CHECK(DownscaleBox4(Src.data(), 4, 4, 2, 2, Out));
	GT_CHECK_EQ(Out.size(), 16);
	if (Out.size() == 16)
	{
		GT_CHECK_EQ(Out[0], 255); GT_CHECK_EQ(Out[1], 255); GT_CHECK_EQ(Out[2], 255); GT_CHECK_EQ(Out[3], 255);   // left block: opaque white
		GT_CHECK_EQ(Out[7], 0);                                                                                 // right block: transparent
	}
	// A half-covered block keeps white colour at half alpha (no grey fringe from the transparent black neighbour).
	std::vector<uint8_t> Edge(2 * 1 * 4, 0);
	Edge[0] = 255; Edge[1] = 255; Edge[2] = 255; Edge[3] = 255;
	std::vector<uint8_t> One;
	GT_CHECK(DownscaleBox4(Edge.data(), 2, 1, 1, 1, One));
	GT_CHECK_EQ(One.size(), 4);
	if (One.size() == 4) { GT_CHECK_EQ(One[0], 255); GT_CHECK_NEAR(One[3], 128, 1.0); }
	GT_CHECK(!DownscaleBox4(Src.data(), 4, 4, 8, 8, Out));      // refuses to enlarge
	GT_CHECK(!DownscaleBox4(nullptr, 4, 4, 2, 2, Out));
}

GT_TEST(ui_source_text_has_no_forbidden_visitor_words)
{
	// Scans the TEXT("...") literals of the files that draw visitor-facing text: no "coming soon", nothing from a film, no easy or
	// hard labels, no splat wording on a screen. The detection code in GTUILogic.cpp and the gallery data are deliberately not scanned.
	const std::string Dir = GTUISourceDir();
	const char* Files[] = { "/GTUIScreens.cpp", "/GTUIScreensFlight.cpp", "/GTUIRoot.cpp", "/GTUIPainter.cpp", "/GTUIHost.cpp", "/GTUISubsystem.cpp", "/GTUIGallery.cpp" };
	int Scanned = 0;
	int Literals = 0;
	for (const char* File : Files)
	{
		std::string Text;
		if (!GTUIReadText(Dir + File, Text)) { continue; }
		++Scanned;
		const std::string Lower = GTUILowerCase(Text);
		size_t Pos = 0;
		while ((Pos = Lower.find("text(\"", Pos)) != std::string::npos)
		{
			const size_t Start = Pos + 6;
			const size_t End = Lower.find('"', Start);
			if (End == std::string::npos) { break; }
			const std::string Lit = Lower.substr(Start, End - Start);
			++Literals;
			GT_CHECK_MSG(!GTUIContains(Lit, "coming soon"), "%s: %s", File, Lit.c_str());
			GT_CHECK_MSG(!GTUIContains(Lit, "trench"), "%s: %s", File, Lit.c_str());
			GT_CHECK_MSG(!GTUIContains(Lit, "splat"), "%s: %s", File, Lit.c_str());
			GT_CHECK_MSG(Lit != "easy" && Lit != "hard" && !GTUIContains(Lit, " easy") && !GTUIContains(Lit, "easy ") && !GTUIContains(Lit, "hard mode"), "%s: %s", File, Lit.c_str());
			Pos = End + 1;
		}
	}
	GT_INFO("scanned %d source files, %d text literals", Scanned, Literals);
	GT_CHECK(Scanned >= 6);        // the screen, painter, root, host, subsystem and gallery files all exist and were read
	GT_CHECK(Literals >= 150);     // and the scan really found the visitor-facing strings
}

GT_TEST(ui_anim_state_enters_once_per_state_and_keeps_the_margin_sign)
{
	FGTFlowSnapshot S;
	S.State = EGTFlowState::Fly;
	S.StateSerial = 5;
	S.Live.bFloorKnown = true;
	S.Live.bSeen = false;
	S.Live.HiddenMarginM = 38.0;
	FGTUIAnimState A;
	A.Update(S, 1.0f / 60.0f);
	GT_CHECK(A.bInit);
	GT_CHECK_NEAR(A.Margin, 38.0, 1e-3);
	A.Advance(S, 1.0f);
	GT_CHECK_NEAR(A.EnterSeconds, 1.0, 0.06);   // one frame from the first Update plus up to one from Advance
	GT_CHECK_NEAR(A.SeenBlend, 0.0, 1e-6);
	// A new serial restarts the entrance exactly once.
	S.StateSerial = 6;
	A.Update(S, 1.0f / 60.0f);
	GT_CHECK_NEAR(A.EnterSeconds, 1.0f / 60.0f, 1e-6);
	A.Update(S, 1.0f / 60.0f);
	GT_CHECK_NEAR(A.EnterSeconds, 2.0f / 60.0f, 1e-6);
	// Crossing into the seen side: the smoothed margin passes through zero on its way down, never flips sign early, and the seen blend rises.
	S.Live.HiddenMarginM = -12.0;
	S.Live.bSeen = true;
	float Last = A.Margin;
	bool bMonotonic = true;
	for (int I = 0; I < 120; ++I)
	{
		A.Update(S, 1.0f / 60.0f);
		bMonotonic = bMonotonic && A.Margin <= Last + 1e-4f;
		Last = A.Margin;
	}
	GT_CHECK(bMonotonic);
	GT_CHECK_NEAR(A.Margin, -12.0, 0.05);
	GT_CHECK(A.SeenBlend > 0.99f);
	// Back to hidden: the red edge fades out.
	S.Live.HiddenMarginM = 20.0;
	S.Live.bSeen = false;
	A.Advance(S, 2.0f);
	GT_CHECK(A.SeenBlend < 0.01f);
	GT_CHECK_NEAR(A.Margin, 20.0, 0.05);
	// The seen blend is only for Fly: the Debrief never shows the red edge.
	S.State = EGTFlowState::Debrief;
	S.Live.bSeen = true;
	A.Advance(S, 2.0f);
	GT_CHECK_NEAR(A.SeenBlend, 0.0, 1e-3);
	// A long hitch is clamped so an entrance is not skipped.
	FGTUIAnimState B;
	B.Update(S, 5.0f);
	GT_CHECK(B.EnterSeconds <= 0.26f);
}

GT_TEST(ui_anim_selection_glides_to_the_chosen_card)
{
	FGTFlowSnapshot S;
	S.State = EGTFlowState::Choose;
	S.StateSerial = 1;
	S.SelectedIndex = 1;
	FGTUIAnimState A;
	A.Snap(S);
	GT_CHECK_NEAR(A.SelectPos, 1.0, 1e-6);
	S.SelectedIndex = 2;
	A.Update(S, 1.0f / 60.0f);
	GT_CHECK(A.SelectPos > 1.0f && A.SelectPos < 2.0f);   // in between, not a jump
	A.Advance(S, 1.0f);
	GT_CHECK_NEAR(A.SelectPos, 2.0, 0.01);
}

GT_TEST(ui_card_window_uses_the_flight_clock_and_the_detail_is_not_overclaimed)
{
	using namespace GTUI;
	FGTCapabilityEntry E;
	E.Id = "tiles"; E.Name = "Streaming 3D Tiles"; E.bRendered = true;
	E.FirstSeenSeconds = 0.0; E.LastSeenSeconds = 61.0;          // the session clock: a 61 s session
	E.bSeenInFlight = true; E.FlightFirstSeconds = 0.0; E.FlightLastSeconds = 32.0;   // a 32 s flight
	E.Detail = "926 tiles loaded at peak";
	std::vector<FCapabilityCard> Cards = BuildCapabilityCards({ E });
	GT_CHECK_EQ(Cards.size(), 1);
	GT_CHECK(Cards.size() == 1 && Cards[0].SeenText == std::string("In flight 0:00 ") + kEnDash + " 0:32");
	GT_CHECK(Cards.size() == 1 && Cards[0].SeenText.find("1:01") == std::string::npos);
	GT_CHECK(Cards.size() == 1 && Cards[0].Detail == "926 tiles in view at peak");   // a proxy count, never "loaded"
	GT_CHECK(HonestDetail("tiles", "926 tiles loaded at peak, 12 MB streamed") == "926 tiles in view at peak, 12 MB streamed");
	GT_CHECK(HonestDetail("vector", "6 layers, 2 tiles loaded at peak") == "6 layers, 2 tiles loaded at peak");   // only the tiles card is reworded
	E.bSeenInFlight = false;                                       // no flight fields: the session clock, labelled as such
	Cards = BuildCapabilityCards({ E });
	GT_CHECK(Cards.size() == 1 && Cards[0].SeenText == std::string("Session 0:00 ") + kEnDash + " 1:01");
}

GT_TEST(ui_visitor_name_strips_every_parenthesised_part)
{
	using namespace GTUI;
	GT_CHECK(StripTags("Fjord head with open bends (Cesium World Terrain)") == "Fjord head with open bends");
	GT_CHECK(StripTags("Fjord (a) coast (Cesium World Terrain) (real terrain)") == "Fjord  coast");
	GT_CHECK(StripTags("Fjord coast (unclosed") == "Fjord coast");
	FGTFlowSnapshot S;
	FGTAircraftChoice C;
	C.Id = EGTAircraftId::Petrel; C.TerrainText = "Fjord head with open bends (Cesium World Terrain)";
	S.Aircraft = { C };
	GT_CHECK(VisitorMissionName(S) == "Fjord head with open bends");
	GT_CHECK(GTUILowerCase(VisitorMissionName(S)).find("cesium") == std::string::npos);
}

// ---- 2026-11-09 round 2: place names, the Brief sub-line and radar tile, kiosk hints, Choose thumbnails ---------------------------------

GT_TEST(ui_title_is_the_display_name_and_the_long_terrain_text_is_a_subline)
{
	using namespace GTUI;
	FGTFlowSnapshot S;
	FGTAircraftChoice C;
	C.Id = EGTAircraftId::Lantern;
	C.TerrainText = "slot canyon with walls close on both sides (Cesium World Terrain)";
	C.PlaceName = "Zion canyon country";
	S.Aircraft = { C };
	S.Mission.AircraftName = "LANTERN";
	S.Mission.MissionName = "LANTERN: Zion canyon country, slot canyon (real terrain)";   // the developer label must never be the title
	// With a display name on the mission it is the title; without it, the card's place name; never the long terrain text.
	S.Mission.DisplayName = "Zion canyon country";
	GT_CHECK(VisitorMissionName(S) == "Zion canyon country");
	S.Mission.DisplayName.clear();
	GT_CHECK(VisitorMissionName(S) == "Zion canyon country");
	// The sub-line is the long text without the tag, first letter capitalised.
	GT_CHECK(MissionTerrainSubline(S) == "Slot canyon with walls close on both sides");
	// It is not repeated when it is the title already, and it is empty without a card.
	S.Aircraft[0].PlaceName = "Slot canyon with walls close on both sides";
	GT_CHECK(MissionTerrainSubline(S).empty());
	S.Aircraft.clear();
	GT_CHECK(MissionTerrainSubline(S).empty());
	// A real mission pair from the generator: the two titles are short enough for one line.
	GT_CHECK(std::string("Hells Canyon, Snake River").size() <= 26 && std::string("Zion canyon country").size() <= 26);
}

GT_TEST(ui_radar_to_route_middle_is_computed_from_the_route)
{
	using namespace GTUI;
	// A straight 1000 m route along north from (0,0): the middle is (0,500). A radar 300 m east of it is 300 m away.
	std::vector<FGTMapPoint> Route;
	for (int I = 0; I <= 10; ++I) { FGTMapPoint P; P.EastM = 0.0; P.NorthM = 100.0 * I; Route.push_back(P); }
	FGTMapPoint Radar; Radar.EastM = 300.0; Radar.NorthM = 500.0;
	GT_CHECK_NEAR(RadarToRouteMiddleM(Route, Radar), 300.0, 1e-6);
	Radar.NorthM = 1100.0;   // 600 m north of the middle, 300 m east: 670.8 m
	GT_CHECK_NEAR(RadarToRouteMiddleM(Route, Radar), std::sqrt(300.0 * 300.0 + 600.0 * 600.0), 1e-6);
	// An L-shaped route: the halfway point is on the second leg (arc length, not the middle index).
	std::vector<FGTMapPoint> L;
	{ FGTMapPoint A; L.push_back(A); FGTMapPoint B; B.NorthM = 100.0; L.push_back(B); FGTMapPoint C; C.NorthM = 100.0; C.EastM = 300.0; L.push_back(C); }
	FGTMapPoint R0;   // radar at the origin; the middle of a 400 m route is 200 m along: (100, 100) on the second leg
	GT_CHECK_NEAR(RadarToRouteMiddleM(L, R0), std::sqrt(100.0 * 100.0 + 100.0 * 100.0), 1e-6);
	// Degenerate routes give 0 (the tile is then not drawn).
	GT_CHECK(RadarToRouteMiddleM(std::vector<FGTMapPoint>(), Radar) == 0.0);
	GT_CHECK(RadarToRouteMiddleM(std::vector<FGTMapPoint>(2, FGTMapPoint()), Radar) == 0.0);
}

GT_TEST(ui_kiosk_hides_the_keyboard_second_line_but_not_in_development)
{
	using namespace GTUI;
	const FPrompt Confirm = ActionPrompt("confirm");
	std::string Glyph, Second;
	PromptFaces(Confirm, false, Glyph, Second);
	GT_CHECK(!Second.empty());                                      // the pad glyph carries the keyboard words in development
	GT_CHECK(KioskSecondLine(Second, false, false) == Second);      // development: unchanged
	GT_CHECK(KioskSecondLine(Second, false, true).empty());         // kiosk, gamepad active: no keyboard words
	GT_CHECK(KioskSecondLine("Pad A", true, true) == "Pad A");      // keyboard in use (a staff member): the pad hint stays
}

GT_TEST(ui_choose_thumbnails_are_generated_per_terrain_and_deterministic)
{
	using namespace GTUI;
	GT_CHECK(ThumbStyleFor("slot canyon with walls close on both sides (Cesium World Terrain)") == EThumbStyle::Slot);
	GT_CHECK(ThumbStyleFor("River gorge with a gentle bend") == EThumbStyle::Gorge);
	GT_CHECK(ThumbStyleFor("fjord coast with open bends") == EThumbStyle::Coast);
	GT_CHECK(ThumbStyleFor("alpine valley, bends wider than about 500 m") == EThumbStyle::Valley);
	GT_CHECK(ThumbStyleFor("") == EThumbStyle::Valley);
	for (EThumbStyle Style : { EThumbStyle::Gorge, EThumbStyle::Slot, EThumbStyle::Valley, EThumbStyle::Coast })
	{
		for (int Layer = -1; Layer <= 3; ++Layer)
		{
			const std::vector<float> A = ThumbRidge(Style, Layer, 73), B = ThumbRidge(Style, Layer, 73);
			GT_CHECK(A.size() == 73u && A == B);
			for (float H : A) { GT_CHECK(H >= 0.0f && H <= 1.0f); }
		}
	}
	GT_CHECK(ThumbRidge(EThumbStyle::Slot, 2, 0).empty());
	// A slot has a gap in the middle (lower than its walls); a gorge is lowest in the middle too, and the near layer is lower than the far one.
	const std::vector<float> Slot = ThumbRidge(EThumbStyle::Slot, 2, 101);
	GT_CHECK(Slot[50] < 0.3f && Slot[5] > 0.6f && Slot[95] > 0.6f);
	const std::vector<float> GorgeNear = ThumbRidge(EThumbStyle::Gorge, 2, 101), GorgeFar = ThumbRidge(EThumbStyle::Gorge, 0, 101);
	GT_CHECK(GorgeNear[50] < GorgeNear[0] && GorgeNear[50] < GorgeFar[50]);
}

// 2026-11-09 (gt-flow2): the valley-run score lines on the Debrief and the gate counter on the Fly HUD.
GT_TEST(ui_debrief_score_cells_add_up_and_hide_the_gates_line_without_gates)
{
	using namespace GTUI;
	FGTDebriefData D;
	GT_CHECK(DebriefScoreCells(D).empty());          // no score yet: nothing drawn
	GT_CHECK(DebriefScoreTotal(D).empty());
	D.bScore = true;
	D.Outcome = EGTRunOutcome::Complete;
	D.FlightSeconds = 51.0;
	D.ExposureSeconds = 1.2;
	D.ScoreCloseHiddenSeconds = 12.34;
	D.CompletionPoints = 10000; D.LinePoints = 5900; D.CloseHiddenPoints = 2460; D.TimePoints = 5600; D.HiddenBonusPoints = 3000; D.ExposurePenaltyPoints = 1200;
	D.ScorePoints = 10000 + 5900 + 2460 + 5600 + 3000 - 1200;
	D.ScoreGrade = "A";
	D.bGates = true; D.GatesPassed = 5; D.GatesTotal = 6;
	const std::vector<FScoreCell> Cells = DebriefScoreCells(D);
	GT_CHECK_EQ(Cells.size(), 6);
	GT_CHECK(Cells[0].Text == "RELAY" && Cells[0].Points == "+10,000");
	GT_CHECK(Cells[1].Text == "GATES 5/6" && Cells[1].Points == "+5,900");
	GT_CHECK(Cells[2].Text == "CLOSE 12.3 S" && Cells[2].Points == "+2,460");
	GT_CHECK(Cells[3].Text == "SEEN 1.2 S" && Cells[3].Points == std::string(kMinus) + "1,200" && Cells[3].bPenalty);
	GT_CHECK(Cells[4].Text == "HIDDEN BONUS" && Cells[4].Points == "+3,000");
	GT_CHECK(Cells[5].Text == "TIME 0:51" && Cells[5].Points == "+5,600");
	GT_CHECK(DebriefScoreTotal(D) == "25,760 A");
	// No gates on the mission: no gates line.
	D.bGates = false; D.LinePoints = 0;
	const std::vector<FScoreCell> NoGates = DebriefScoreCells(D);
	GT_CHECK_EQ(NoGates.size(), 5);
	for (const FScoreCell& C : NoGates) { GT_CHECK(C.Text.find("GATES") == std::string::npos); }
	// A run that did not complete shows no grade.
	D.Outcome = EGTRunOutcome::Locked; D.ScoreGrade.clear(); D.ScorePoints = 0;
	GT_CHECK(DebriefScoreTotal(D) == "0");
	GT_CHECK(DebriefScoreCells(D)[0].Text == "RELAY NOT REACHED");
	// Every cell fits one half of the right column at the 22 px minimum (mono, about 0.62 em per character, 273 px).
	for (const FScoreCell& C : Cells) { GT_CHECK_MSG((C.Text.size() + C.Points.size() + 2) * 0.62 * kMinTextPx <= 273.0, "%s %s", C.Text.c_str(), C.Points.c_str()); }
}

GT_TEST(ui_debrief_score_keeps_the_hud_breakdown_without_finishing)
{
	using namespace GTUI;
	struct FRadarGuard
	{
		bool bPrev = GTRadarRules();
		~FRadarGuard() { GTRadarRules() = bPrev; }
	} RadarGuard;
	FGTRunSummary Run;
	Run.GatesTotal = 6;
	Run.GatesPassed = 1;
	Run.LinePoints = 549;
	Run.CloseHiddenPoints = 200;
	Run.CloseHiddenSeconds = 2.0;
	Run.ExposureSeconds = 1.0;
	Run.ParSeconds = Run.FlightSeconds = 60.0;
	FGTDebriefData D;
	GTRadarRules() = false;
	for (const EGTRunOutcome Outcome : {EGTRunOutcome::None, EGTRunOutcome::TimedOut, EGTRunOutcome::Locked, EGTRunOutcome::Faulted, EGTRunOutcome::Crashed})
	{
		Run.Outcome = Outcome;
		GTBuildDebrief(Run, FGTTrack{}, {}, D);
		GT_CHECK(DebriefScoreTotal(D) == "549");
		const auto Cells = DebriefScoreCells(D);
		GT_CHECK_EQ(Cells.size(), 2);
		GT_CHECK(Cells[0].Text == "RELAY NOT REACHED" && Cells[0].Points.empty());
		GT_CHECK(Cells[1].Text == "GATES 1/6" && Cells[1].Points == "+549");
	}

	GTRadarRules() = true;
	Run.Outcome = EGTRunOutcome::TimedOut;
	Run.ExposureSeconds = 0.2;
	GTBuildDebrief(Run, FGTTrack{}, {}, D);
	GT_CHECK(DebriefScoreTotal(D) == "549");
	const auto Partial = DebriefScoreCells(D);
	GT_CHECK_EQ(Partial.size(), 4);
	GT_CHECK(Partial[2].Text == "CLOSE 2.0 S" && Partial[2].Points == "+200");
	GT_CHECK(Partial[3].Text == "SEEN 0.2 S" && Partial[3].Points == std::string(kMinus) + "200" && Partial[3].bPenalty);

	Run.ExposureSeconds = 1.0;
	GTBuildDebrief(Run, FGTTrack{}, {}, D);
	GT_CHECK(DebriefScoreTotal(D) == "0");
	const auto Floored = DebriefScoreCells(D);
	GT_CHECK(Floored.back().Text == "ZERO FLOOR" && Floored.back().Points == "+251");
}

GT_TEST(ui_crashed_debrief_data_and_proximity_snapshot_fields)
{
	using namespace GTUI;
	// A crash (2026-11-10): the Debrief data carries the point of impact from the last track sample and a partial score; no grade, no relay points.
	FGTRunSummary Sum;
	Sum.Outcome = EGTRunOutcome::Crashed; Sum.FlightSeconds = 31.2; Sum.GatesTotal = 6; Sum.GatesPassed = 3; Sum.LinePoints = 1800; Sum.CloseHiddenPoints = 400;
	FGTTrack Track;
	for (int I = 0; I < 10; ++I) { FGTTrackSample S; S.TimeSeconds = I * 0.1; S.EastM = 10.0 * I; S.NorthM = 20.0 * I; S.AltitudeM = 700.0 - I; Track.Samples.push_back(S); }
	Track.Samples.back().Flags = GTTrackFlags::Contact | GTTrackWallFlags::WallContact;
	FGTDebriefData D;
	GTBuildDebrief(Sum, Track, {}, D);
	GT_CHECK(D.bCrashed && D.bCrashWall && D.CrashEastM == 90.0 && D.CrashNorthM == 180.0 && D.CrashAltitudeM == 691.0);
	GT_CHECK(D.ScorePoints == 2200 && D.CompletionPoints == 0 && D.TimePoints == 0 && D.HiddenBonusPoints == 0 && D.ScoreGrade.empty());
	GT_CHECK(DebriefScoreTotal(D) == "2,200");
	GT_CHECK(DebriefScoreCells(D)[0].Text == "RELAY NOT REACHED");
	FGTRunSummary Done = Sum; Done.Outcome = EGTRunOutcome::Complete;
	FGTDebriefData E;
	GTBuildDebrief(Done, Track, {}, E);
	GT_CHECK(!E.bCrashed);
	FGTLiveFlight L;
	GT_CHECK(!L.bImpactWarning && !L.bCrashed && L.ImpactIntensity == 0.0);   // quiet by default
}

GT_TEST(ui_gate_counter_streak_and_flash)
{
	using namespace GTUI;
	FGTLiveFlight L;
	GT_CHECK(GateCounterText(L).empty() && GateStreakText(L).empty() && GateFlashText(L).empty());   // no gates: nothing
	L.bGates = true; L.GatesTotal = 6; L.GatesPassed = 3; L.GateStreak = 1;
	GT_CHECK(GateCounterText(L) == "3/6");
	GT_CHECK(GateStreakText(L).empty());
	L.GateStreak = 3;
	GT_CHECK(GateStreakText(L) == "STREAK X3");
	L.LastGateEvent = 1; L.LastGatePoints = 1125; L.LastGateEventAgeSeconds = 0.4; L.bLastGateBullseye = true;
	GT_CHECK(GateFlashText(L) == "BULLSEYE +1,125");
	L.bLastGateBullseye = false;
	GT_CHECK(GateFlashText(L) == "+1,125");
	L.LastGateEventAgeSeconds = 2.0;
	GT_CHECK(GateFlashText(L).empty());
	L.LastGateEvent = -1; L.LastGateEventAgeSeconds = 0.1;
	GT_CHECK(GateFlashText(L) == "MISSED");
}

GT_TEST(ui_radar_warning_is_compact_and_says_how_to_get_out)
{
	using namespace GTUI;
	FGTFlowSnapshot S;
	S.State = EGTFlowState::Fly;
	S.Mission.bHasRadar = true;
	S.Mission.Radar = {1000.0, 0.0};
	S.Live.bFloorKnown = true;
	S.Live.Position = {0.0, 0.0};
	S.Live.HeadingDegrees = 0.0;
	S.Live.bAglKnown = true;
	S.Live.AglM = 60.0;
	S.Live.MinAglM = 20.0;
	S.Live.LockSeconds = 5.0;
	// Hidden, timer empty: no warning.
	S.Live.bSeen = false; S.Live.HiddenMarginM = 14.0; S.Live.LockTimerSeconds = 0.0;
	GT_CHECK(!BuildRadarWarningView(S).bShow);
	// Seen 6 m above the floor with 1.2 s on a 5 s timer: DESCEND 8 M, 3.8 s left, ring 24 percent, the radar 1,000 m to the right.
	S.Live.bSeen = true; S.Live.HiddenMarginM = -6.0; S.Live.LockTimerSeconds = 1.2; S.Live.LockFraction = 0.24;
	FRadarWarningView V = BuildRadarWarningView(S);
	GT_CHECK(V.bShow && V.bSeen && !V.bFading && !V.bLocked);
	GT_CHECK(V.Title == "SEEN BY RADAR" && V.Action == "DESCEND 8 M" && V.Sub == "TO BREAK LOCK");
	GT_CHECK_NEAR(V.LockFraction, 0.24, 1e-4);
	GT_CHECK(V.LockText == "3.8");
	GT_CHECK(V.bHasRadar && std::fabs(V.RadarBearingDegrees - 90.0) < 1e-6);
	GT_CHECK(V.RadarText == "RADAR 1.0 KM");
	// Cover ahead is offered as the other way out.
	S.Live.bCoverAhead = true; S.Live.CoverAheadM = 180.0;
	GT_CHECK(BuildRadarWarningView(S).Sub == "OR COVER IN 180 M");
	// Too close to the ground to descend: no descend advice, the ground reason is said.
	S.Live.AglM = 24.0; S.Live.bCoverAhead = false;
	V = BuildRadarWarningView(S);
	GT_CHECK(V.Action == "TURN AWAY" && V.Sub == "TOO LOW TO DESCEND");
	// Hidden again with time still on the timer: fading, the number counts the timer down, amber not red.
	S.Live.bSeen = false; S.Live.HiddenMarginM = 5.0; S.Live.LockTimerSeconds = 0.8; S.Live.LockFraction = 0.16; S.Live.AglM = 60.0;
	V = BuildRadarWarningView(S);
	GT_CHECK(V.bShow && V.bFading && !V.bSeen && V.Title == "LOCK FADING" && V.Action == "STAY HIDDEN" && V.LockText == "0.8");
	// Locked.
	S.Live.bSeen = true; S.Live.HiddenMarginM = -3.0; S.Live.LockTimerSeconds = 5.0; S.Live.LockFraction = 1.0;
	V = BuildRadarWarningView(S);
	GT_CHECK(V.bLocked && V.Title == "RADAR LOCK" && V.Action.empty());
	// A mission without a radar position shows no bearing, and a radar 640 m away reads in metres.
	S.Mission.bHasRadar = false;
	GT_CHECK(!BuildRadarWarningView(S).bHasRadar && BuildRadarWarningView(S).RadarText.empty());
	S.Mission.bHasRadar = true; S.Mission.Radar = {0.0, 640.0};
	GT_CHECK(BuildRadarWarningView(S).RadarText == "RADAR 640 M");
}

GT_TEST(ui_radar_warning_and_gates_panels_stay_off_the_middle_of_the_screen)
{
	using namespace GTUI;
	// The middle third of the picture (where the chase camera puts the aircraft) must stay clear in both layouts.
	const FPanelRect Middle{kDesignWidth / 3.0f, kDesignHeight / 3.0f, kDesignWidth / 3.0f, kDesignHeight / 3.0f};
	const FPanelRect Gates = GatesPanelRect();
	for (bool bGates : {true, false})
	{
		const FPanelRect Warning = RadarWarningRect(bGates);
		GT_CHECK(!Warning.Overlaps(Middle));
		GT_CHECK(Warning.X + Warning.W <= kDesignWidth - kMargin + 0.5f);        // hugs the right edge
		GT_CHECK(Warning.X > 0.7f * kDesignWidth - 100.0f);                       // in the right quarter
		GT_CHECK(Warning.W <= 500.0f && Warning.H <= 210.0f);                     // compact
		GT_CHECK(Warning.Y + Warning.H <= kContentBottom);
		for (const FPanelRect& Other : FlyFixedPanels()) { GT_CHECK(!Warning.Overlaps(Other)); }
		if (bGates) { GT_CHECK(!Warning.Overlaps(Gates)); }
	}
	GT_CHECK(!Gates.Overlaps(Middle));
	int Self = 0;   // the gate count is one of the fixed panels now (the top strip), so it is skipped once
	for (const FPanelRect& Other : FlyFixedPanels()) { if (Other.X == Gates.X && Other.Y == Gates.Y && Other.W == Gates.W && Other.H == Gates.H) { ++Self; } else { GT_CHECK(!Gates.Overlaps(Other)); } }
	GT_CHECK_EQ(Self, 1);
}

GT_TEST(ui_gate_pips_and_streak_tiers_on_the_fly_panel)
{
	using namespace GTUI;
	FGTLiveFlight L;
	GT_CHECK(GatePipStates(L).empty() && NextGateText(L).empty() && GateStreakTier(L) == 0);   // no gates: nothing
	L.bGates = true; L.GatesTotal = 7; L.GatesPassed = 2; L.GatesMissed = 1; L.GateStreak = 0; L.NextGateDistanceM = 243.0;
	L.GateStates = {GTCue::kGatePassed, GTCue::kGatePassed, GTCue::kGateMissed, GTCue::kGateOpen, GTCue::kGateOpen, GTCue::kGateOpen, GTCue::kGateOpen};
	L.NextGateIndex = 3;
	std::vector<GTCue::EPip> Pips = GatePipStates(L);
	GT_CHECK_EQ(Pips.size(), 7);
	int Passed = 0, Current = 0, Missed = 0, Upcoming = 0;
	for (GTCue::EPip P : Pips) { Passed += P == GTCue::EPip::Passed; Current += P == GTCue::EPip::Current; Missed += P == GTCue::EPip::Missed; Upcoming += P == GTCue::EPip::Upcoming; }
	GT_CHECK_EQ(Passed, 2); GT_CHECK_EQ(Current, 1); GT_CHECK_EQ(Missed, 1); GT_CHECK_EQ(Upcoming, 3);
	GT_CHECK(Pips[3] == GTCue::EPip::Current);
	GT_CHECK(NextGateText(L) == "NEXT 243 M");
	// An older source with counts only: passed first, never more passed pips than the count.
	L.GateStates.clear();
	Pips = GatePipStates(L);
	GT_CHECK_EQ(Pips.size(), 7);
	GT_CHECK(Pips[0] == GTCue::EPip::Passed && Pips[1] == GTCue::EPip::Passed && Pips[2] == GTCue::EPip::Current);
	// The counter agrees with the pips' filled count.
	GT_CHECK(GateCounterText(L) == "2/7");
	// Streak tiers: x2, x3 and x5.
	L.GateStreak = 1; GT_CHECK_EQ(GateStreakTier(L), 0);
	L.GateStreak = 2; GT_CHECK_EQ(GateStreakTier(L), 1);
	L.GateStreak = 3; GT_CHECK_EQ(GateStreakTier(L), 2);
	L.GateStreak = 5; GT_CHECK_EQ(GateStreakTier(L), 3);
	// No next gate left: no NEXT line.
	L.NextGateDistanceM = 0.0;
	GT_CHECK(NextGateText(L).empty());
	// Far gates read in kilometres, capitals only.
	L.NextGateDistanceM = 1480.0;
	GT_CHECK(NextGateText(L) == "NEXT 1.5 KM");
}

GT_TEST(ui_brief_route_line_shows_only_the_measured_claims)
{
	using namespace GTUI;
	FGTFlowSnapshot S;
	GT_CHECK(BriefRouteLine(S).empty());                     // nothing measured: no line
	S.Mission.RouteClaims = {"6 bends", "a 30 m crest", "6 optional gates"};
	GT_CHECK(BriefRouteLine(S) == std::string("6 bends ") + kMiddleDot + " a 30 m crest " + kMiddleDot + " 6 optional gates");
	S.Mission.RouteClaims = {"6 optional gates"};
	GT_CHECK(BriefRouteLine(S) == "6 optional gates");
	S.Mission.RouteClaims = {"a 237 m drop"};
	GT_CHECK(BriefRouteLine(S) == "A 237 m drop");            // capitalised, nothing added
}

GT_TEST(ui_margin_indicator_sits_above_the_minimap_and_clear_of_every_panel)
{
	using namespace GTUI;
	const FPanelRect M = MarginIndicatorRect();
	GT_CHECK(M.W <= 500.0f && M.H <= 100.0f);                 // small: a readout, not a panel
	GT_CHECK(M.X >= 0.0f && M.X + M.W <= kDesignWidth && M.Y >= 0.0f && M.Y + M.H <= kContentBottom);
	bool bFound = false;
	for (const FPanelRect& Other : FlyFixedPanels()) { if (Other.X == M.X && Other.Y == M.Y) { bFound = true; } else { GT_CHECK(!M.Overlaps(Other)); } }
	GT_CHECK(bFound);                                          // it is one of the fixed Fly panels
}

GT_TEST(ui_bing_quadkey_and_mercator_match_the_published_examples)
{
	// Microsoft's documented example: tile (3, 5) at level 3 is "213".
	GT_CHECK(GTBing::QuadKey(3, 5, 3) == "213");
	GT_CHECK(GTBing::QuadKey(0, 0, 1) == "0" && GTBing::QuadKey(1, 1, 1) == "3" && GTBing::QuadKey(0, 0, 0).empty());
	GT_CHECK(std::abs(GTBing::PixelX(-180.0, 1) - 0.0) < 1e-9 && std::abs(GTBing::PixelX(180.0, 1) - 512.0) < 1e-9);
	GT_CHECK(std::abs(GTBing::PixelY(0.0, 1) - 256.0) < 1e-6);                       // the equator is the middle row
	GT_CHECK(GTBing::PixelY(60.0, 5) < GTBing::PixelY(10.0, 5));                    // north is smaller y
	GT_CHECK(std::abs(GTBing::MetresPerPixel(0.0, 0) - 156543.03) < 0.1);           // the standard level-0 resolution
}

GT_TEST(ui_bing_level_choice_respects_resolution_and_tile_cap)
{
	// A 2 km square near Waimea (about 22 N): 1536 px across is 1.3 m/px, so level 17 or 18, never beyond the cap.
	const double Lat = 22.0, Lon = -159.7, Half = 0.0092;   // about 1 km in degrees
	const int L = GTBing::ChooseLevel(Lat, 2000.0 / 1536.0, Lon - Half, Lon + Half, Lat - Half, Lat + Half, 10, 18, 100);
	GT_CHECK(L >= 16 && L <= 18);
	GT_CHECK(GTBing::TilesCovering(Lon - Half, Lon + Half, Lat - Half, Lat + Half, L).Count() <= 100);
	const int Coarse = GTBing::ChooseLevel(Lat, 0.05, Lon - 0.5, Lon + 0.5, Lat - 0.5, Lat + 0.5, 10, 18, 100);   // 100 km at 5 cm/px would be thousands of tiles
	GT_CHECK(Coarse < 18 && GTBing::TilesCovering(Lon - 0.5, Lon + 0.5, Lat - 0.5, Lat + 0.5, Coarse).Count() <= 100);
}

GT_TEST(ui_acquire_bonus_words_count_up_and_debrief_row)
{
	using namespace GTUI;
	// The words come from the scoring data, and are empty when the number is unknown.
	GT_CHECK(AcquirePopText(250) == "+250 FAST" && AcquirePopText(0).empty());
	GT_CHECK(AcquireMissedText(4000) == "4,000 BONUS NOT EARNED" && AcquireMissedText(0).empty());
	// The bonus counts up from 0 to the target, never backwards, never past it, and lands exactly.
	GT_CHECK_EQ(AcquireCountUp(4000, 0.0), 0);
	GT_CHECK_EQ(AcquireCountUp(4000, -1.0), 0);
	GT_CHECK_EQ(AcquireCountUp(4000, 0.9), 4000);
	GT_CHECK_EQ(AcquireCountUp(4000, 30.0), 4000);
	GT_CHECK_EQ(AcquireCountUp(0, 0.5), 0);
	int Prev = 0;
	for (double T = 0.0; T <= 1.2; T += 0.01) { const int V = AcquireCountUp(4000, T); GT_CHECK(V >= Prev && V <= 4000); Prev = V; }
	GT_CHECK(AcquireCountUp(4000, 0.2) > 1000);   // eased out: most of the number shows early
	// The Debrief row: a full success is the gold highlighted row; a partial or a miss is the same label without it.
	FGTDebriefData D;
	D.bScore = true; D.Outcome = EGTRunOutcome::Complete; D.bAcquisitionAttempted = true; D.bAcquisitionSuccess = true; D.AcquisitionPoints = 4750;
	std::vector<FScoreCell> Cells = DebriefScoreCells(D);
	bool bFound = false;
	for (const FScoreCell& C : Cells) { if (C.Text == "ACQUISITION") { bFound = true; GT_CHECK(C.bHighlight && C.Points == "+4,750"); } else { GT_CHECK(!C.bHighlight); } }
	GT_CHECK(bFound);
	D.bAcquisitionSuccess = false; D.AcquisitionPoints = 500;
	Cells = DebriefScoreCells(D);
	for (const FScoreCell& C : Cells) { GT_CHECK(!C.bHighlight); }
}

// ---- the live score, the combo and the score pops (2026-12-02, Jake) -----------------------------------------------------------------------------------

GT_TEST(ui_live_score_text_combo_and_penalty_lines)
{
	using namespace GTUI;
	FGTLiveFlight L;
	GT_CHECK(LiveScoreText(0) == "0" && LiveScoreText(12450) == "12,450" && LiveScoreText(-30) == "0");
	GT_CHECK(MultiplierText(1.0) == "X1" && MultiplierText(2.0) == "X2" && MultiplierText(2.5) == "X2.5" && MultiplierText(3.0) == "X3" && MultiplierText(0.2) == "X1");
	// The combo is written as the multiplier the NEXT gate pays (streak 3 is X2.5, not X3), and only while a streak runs.
	GT_CHECK(ComboText(L).empty() && ComboStreakText(L).empty());
	L.bGates = true; L.GateStreak = 0; L.GateMultiplier = 1.0;
	GT_CHECK(ComboText(L).empty() && ComboStreakText(L).empty());
	L.GateStreak = 1; L.GateMultiplier = 1.5;
	GT_CHECK(ComboText(L) == "COMBO X1.5" && ComboStreakText(L) == "1 IN A ROW");
	L.GateStreak = 3; L.GateMultiplier = 2.5;
	GT_CHECK(ComboText(L) == "COMBO X2.5" && ComboStreakText(L) == "3 IN A ROW");
	L.bGates = false;
	GT_CHECK(ComboText(L).empty());
	// Close-and-hidden pays 100 a second times its multiplier; the radar penalty is 1,000 a second while seen (and only while the clock runs).
	GT_CHECK(CloseHiddenText(L).empty());
	L.bCloseHiddenNow = true; L.CloseHiddenMultiplier = 1.5;
	GT_CHECK(CloseHiddenText(L) == "CLOSE +150/S");
	L.CloseHiddenMultiplier = 1.0;
	GT_CHECK(CloseHiddenText(L) == "CLOSE +100/S");
	GT_CHECK(SeenPenaltyText(L).empty());
	L.bClockRunning = true; L.bFloorKnown = true; L.bSeen = true;
	GT_CHECK(SeenPenaltyText(L) == "SEEN -1,000/S");
	L.bCrashed = true;
	GT_CHECK(SeenPenaltyText(L).empty());
	L.bCrashed = false; L.bClockRunning = false;
	GT_CHECK(SeenPenaltyText(L).empty());
}

GT_TEST(ui_score_pop_text_scale_and_fade)
{
	using namespace GTUI;
	FGTScorePop Pass;
	Pass.Kind = EGTScorePopKind::GatePass; Pass.Points = 1125; Pass.bBullseye = true; Pass.NextMultiplier = 2.5; Pass.Streak = 3;
	FScorePopText T = ScorePopText(Pass);
	GT_CHECK(T.Title == "+1,125");
	GT_CHECK(T.Sub == "BULLSEYE \xC2\xB7 COMBO X2.5 \xC2\xB7 3 IN A ROW");
	Pass.bBullseye = false; Pass.Streak = 1; Pass.NextMultiplier = 1.5; Pass.Points = 750;
	T = ScorePopText(Pass);
	GT_CHECK(T.Title == "+750" && T.Sub == "GATE \xC2\xB7 COMBO X1.5 NEXT");
	FGTScorePop Miss;
	Miss.Kind = EGTScorePopKind::GateMiss; Miss.Streak = 2; Miss.Multiplier = 2.0;
	T = ScorePopText(Miss);
	GT_CHECK(T.Title == "GATE MISSED" && T.Sub == "COMBO X2 LOST");
	Miss.Streak = 0; Miss.Multiplier = 1.0;
	GT_CHECK(ScorePopText(Miss).Sub == "NO POINTS");
	FGTScorePop Lost;
	Lost.Kind = EGTScorePopKind::ComboLost; Lost.bBySeen = true; Lost.Streak = 3; Lost.Multiplier = 2.5;
	T = ScorePopText(Lost);
	GT_CHECK(T.Title == "COMBO LOST" && T.Sub == "SEEN BY RADAR \xC2\xB7 X2.5 LOST");
	// The pop springs up past full size and settles on 1 (never below 0.5, never past 1.2), then holds.
	GT_CHECK(ScorePopScale(0.0) < 0.6f);
	GT_CHECK_NEAR(ScorePopScale(0.16), 1.2, 1e-4);
	GT_CHECK_NEAR(ScorePopScale(0.30), 1.0, 1e-4);
	GT_CHECK_NEAR(ScorePopScale(1.5), 1.0, 1e-6);
	for (double Age = 0.0; Age <= 2.0; Age += 0.01) { const float Sc = ScorePopScale(Age); GT_CHECK(Sc >= 0.5f && Sc <= 1.2001f); }
	// Fades in over 0.06 s and out over the last 0.45 s of its own lifetime (a loss lives longer than a pass).
	Pass.AgeSeconds = 0.0; GT_CHECK_NEAR(ScorePopAlpha(Pass), 0.0, 1e-6);
	Pass.AgeSeconds = 0.5; GT_CHECK_NEAR(ScorePopAlpha(Pass), 1.0, 1e-6);
	Pass.AgeSeconds = FGTScoreFeed::PassSeconds; GT_CHECK_NEAR(ScorePopAlpha(Pass), 0.0, 1e-6);
	Miss.AgeSeconds = FGTScoreFeed::PassSeconds; GT_CHECK_NEAR(ScorePopAlpha(Miss), 1.0, 1e-6);
	Miss.AgeSeconds = FGTScoreFeed::LossSeconds; GT_CHECK_NEAR(ScorePopAlpha(Miss), 0.0, 1e-6);
}

GT_TEST(ui_score_panel_stays_clear_of_every_other_fly_panel)
{
	using namespace GTUI;
	const FPanelRect Score = ScorePanelRect();
	const FPanelRect Middle{kDesignWidth / 3.0f, kDesignHeight / 3.0f, kDesignWidth / 3.0f, kDesignHeight / 3.0f};
	GT_CHECK(Score.W >= 300.0f && Score.H >= 180.0f);                           // big enough for the number and two rows
	GT_CHECK(Score.X >= kMargin && Score.Y >= kMargin && Score.Y + Score.H <= kContentBottom);
	GT_CHECK(!Score.Overlaps(Middle));
	GT_CHECK(!Score.Overlaps(GatesPanelRect()));
	for (bool bGates : {true, false}) { GT_CHECK(!Score.Overlaps(RadarWarningRect(bGates))); }
	int Self = 0;
	for (const FPanelRect& Other : FlyFixedPanels()) { if (Other.X == Score.X && Other.Y == Score.Y && Other.W == Score.W && Other.H == Score.H) { ++Self; } else { GT_CHECK(!Score.Overlaps(Other)); } }
	GT_CHECK_EQ(Self, 1);   // it is in the fixed list exactly once, so every other panel test covers it
}

GT_TEST(ui_banked_score_counts_toward_the_live_score)
{
	FGTFlowSnapshot S;
	S.State = EGTFlowState::Fly;
	S.StateSerial = 7;
	S.Live.ScorePoints = 1000;
	FGTUIAnimState A;
	A.Update(S, 1.0f / 60.0f);
	GT_CHECK_NEAR(A.ScoreShown, 1000.0, 1e-3);   // the first frame shows the real figure (no count-up from zero)
	S.Live.ScorePoints = 2125;                    // a gate paid 1,125
	A.Update(S, 1.0f / 60.0f);
	GT_CHECK(A.ScoreShown > 1000.0f && A.ScoreShown < 2125.0f);   // on its way
	A.Advance(S, 2.0f);
	GT_CHECK_NEAR(A.ScoreShown, 2125.0, 1e-3);   // and it lands exactly
	S.Live.ScorePoints = 1125;                    // the radar penalty: it counts down too
	A.Update(S, 1.0f / 60.0f);
	GT_CHECK(A.ScoreShown < 2125.0f && A.ScoreShown > 1125.0f);
	A.Advance(S, 2.0f);
	GT_CHECK_NEAR(A.ScoreShown, 1125.0, 1e-3);
	// A new state (a new run) snaps instead of counting.
	S.StateSerial = 8; S.Live.ScorePoints = 0;
	A.Update(S, 1.0f / 60.0f);
	GT_CHECK_NEAR(A.ScoreShown, 0.0, 1e-3);
}

// ---- the in-flight layout of 2026-12-02 (Jake: one strip at the top centre, a circular minimap, point deltas, a controller silhouette) ------------------------------------

GT_TEST(ui_top_strip_is_centred_tall_in_the_middle_and_clear_of_the_aircraft_and_every_other_panel)
{
	using namespace GTUI;
	const FPanelRect Clock = ClockPanelRect(), Score = ScorePanelRect(), Gates = GatesPanelRect();
	// Centred on the screen, one top edge, the score panel the tallest, eight pixels apart.
	GT_CHECK_NEAR(Clock.X + 0.5f * (Gates.X + Gates.W - Clock.X), 0.5f * kDesignWidth, 0.01);
	GT_CHECK_NEAR(Clock.Y, kMargin, 1e-4); GT_CHECK_NEAR(Score.Y, kMargin, 1e-4); GT_CHECK_NEAR(Gates.Y, kMargin, 1e-4);
	GT_CHECK(Score.H > Clock.H && Score.H > Gates.H);
	GT_CHECK_NEAR(Score.X - (Clock.X + Clock.W), 8.0, 1e-3); GT_CHECK_NEAR(Gates.X - (Score.X + Score.W), 8.0, 1e-3);
	GT_CHECK(Score.W >= 300.0f && Score.H >= 180.0f);    // the number is the biggest on screen: room for 96 px numerals and the combo chip
	GT_CHECK(Clock.X >= kMargin && Gates.X + Gates.W <= kDesignWidth - kMargin);
	// No two fixed Fly panels overlap, all of them end above the footer, and none sits on the aircraft (the chase camera puts it at the centre: about 400 x 250 px).
	const FPanelRect Aircraft{770.0f, 420.0f, 400.0f, 250.0f};
	const std::vector<FPanelRect> Panels = FlyFixedPanels();
	GT_CHECK(Panels.size() >= 7);
	for (size_t I = 0; I < Panels.size(); ++I)
	{
		GT_CHECK(Panels[I].X >= 0.0f && Panels[I].Y >= 0.0f && Panels[I].X + Panels[I].W <= kDesignWidth && Panels[I].Y + Panels[I].H <= kContentBottom + 0.01f);
		GT_CHECK(!Panels[I].Overlaps(Aircraft));
		for (size_t J = I + 1; J < Panels.size(); ++J) { GT_CHECK(!Panels[I].Overlaps(Panels[J])); }
	}
	// The radar warning (top right) stays clear of the strip.
	GT_CHECK(!RadarWarningRect(true).Overlaps(Gates) && !RadarWarningRect(false).Overlaps(Gates));
	GT_CHECK_NEAR(RadarWarningRect(true).Y, RadarWarningRect(false).Y, 1e-4);   // it no longer moves down for a gates panel
}

GT_TEST(ui_minimap_block_is_a_circle_with_its_pill_and_margin_gauge_and_ends_on_the_content_bottom)
{
	using namespace GTUI;
	const FPanelRect Pod = MiniMapPodRect();
	GT_CHECK_NEAR(Pod.Y + Pod.H, kContentBottom, 1e-3);                                   // the telemetry pill ends on the content bottom
	GT_CHECK_NEAR(Pod.X + Pod.W, kDesignWidth - kMargin, 1e-3);                           // right margin
	GT_CHECK(Pod.W >= kMiniMapDiameter);
	GT_CHECK(Pod.H >= 20.0f + kMiniMapDiameter + 26.0f + 34.0f);                          // credit, circle, half the relay pill below the rim, the telemetry pill
	const FPanelRect Margin = MarginIndicatorRect();
	GT_CHECK(Margin.X == Pod.X && Margin.W == Pod.W && Margin.Y + Margin.H < Pod.Y);     // the radar margin sits right above, same width
	GT_CHECK(ControlsCardRect(true).W > ControlsCardRect(false).W);
	GT_CHECK_NEAR(ControlsCardRect(true).Y + ControlsCardRect(true).H, kContentBottom, 1e-3);
}

GT_TEST(ui_point_deltas_fade_in_then_out_and_are_gone_after_one_second)
{
	using namespace GTUI;
	GT_CHECK_NEAR(kScoreDeltaSeconds, 1.0, 1e-9);
	GT_CHECK_NEAR(ScoreDeltaAlpha(-0.1), 0.0, 1e-6);
	GT_CHECK_NEAR(ScoreDeltaAlpha(0.0), 0.0, 1e-6);
	GT_CHECK_NEAR(ScoreDeltaAlpha(0.06), 0.5, 1e-4);                                       // in over 0.12 s
	GT_CHECK_NEAR(ScoreDeltaAlpha(0.12), 1.0, 1e-4);
	GT_CHECK_NEAR(ScoreDeltaAlpha(0.5), 1.0, 1e-6);                                        // held
	GT_CHECK_NEAR(ScoreDeltaAlpha(0.8), 0.5, 1e-4);                                        // out over the last 0.4 s
	GT_CHECK_NEAR(ScoreDeltaAlpha(1.0), 0.0, 1e-6);
	GT_CHECK_NEAR(ScoreDeltaAlpha(1.5), 0.0, 1e-6);
	for (double Age = 0.0; Age <= 1.2; Age += 0.01) { const float A = ScoreDeltaAlpha(Age); GT_CHECK(A >= 0.0f && A <= 1.0f); }
	// It starts 14 px above its slot, is in place at 0.12 s and has drifted 16 px by the end.
	GT_CHECK_NEAR(ScoreDeltaDrift(0.0), -14.0, 1e-4);
	GT_CHECK_NEAR(ScoreDeltaDrift(0.12), 0.0, 1e-4);
	GT_CHECK_NEAR(ScoreDeltaDrift(1.0), 16.0, 1e-4);
	// A gate pass is the cyan gain; a missed gate and a lost combo are the red ones.
	FGTScorePop Pop;
	Pop.Kind = EGTScorePopKind::GatePass;  GT_CHECK(!ScoreDeltaIsLoss(Pop));
	Pop.Kind = EGTScorePopKind::GateMiss;  GT_CHECK(ScoreDeltaIsLoss(Pop));
	Pop.Kind = EGTScorePopKind::ComboLost; GT_CHECK(ScoreDeltaIsLoss(Pop));
}

GT_TEST(ui_copter_boost_prompts_match_the_cabinet_keyboard_and_gamepad)
{
	using namespace GTUI;
	for (EGTAircraftId Id : {EGTAircraftId::Lantern, EGTAircraftId::Wren, EGTAircraftId::Moth, EGTAircraftId::Petrel})
	{
		const bool bBoost = Id == EGTAircraftId::Lantern || Id == EGTAircraftId::Wren;
		for (bool bCabinet : {false, true})
		{
			SetCabinetPrompts(bCabinet);
			const auto Prompts = FlyPrompts(Id, {});
			SetCabinetPrompts(false);
			const auto Match = std::find_if(Prompts.begin(), Prompts.end(), [](const FPrompt& P) { return P.Label == "Hold to boost"; });
			GT_CHECK((Match != Prompts.end()) == bBoost);
			if (Match != Prompts.end()) { GT_CHECK(Match->Glyph == (bCabinet ? "C" : "X") && Match->KeyGlyph == Match->Glyph); }
		}
		const auto Calls = GamepadCallouts(Id);
		GT_CHECK(std::any_of(Calls.begin(), Calls.end(), [](const FGamepadCallout& C) { return C.Control == "X" && C.Label == "BOOST"; }) == bBoost);
	}
}

GT_TEST(ui_gamepad_card_outline_is_a_symmetric_controller_and_each_callout_is_one_word)
{
	using namespace GTUI;
	const std::vector<FGamepadPoint> Outline = GamepadOutline();
	GT_CHECK(Outline.size() > 40);
	float MinX = 1e9f, MaxX = -1e9f, MinY = 1e9f, MaxY = -1e9f;
	for (const FGamepadPoint& Pt : Outline) { MinX = std::min(MinX, Pt.X); MaxX = std::max(MaxX, Pt.X); MinY = std::min(MinY, Pt.Y); MaxY = std::max(MaxY, Pt.Y); }
	GT_CHECK(MinX >= 0.0f && MaxX <= 360.01f && MinY >= 0.0f && MaxY <= GamepadBoxHeight() + 0.01f);   // inside the 360 x ~250 box (the shoulders reach the top edge)
	GT_CHECK_NEAR(MinX + MaxX, 360.0, 1.0);                                               // symmetric about the middle (a drawn outline: within a unit)
	// Every point has a mirror image on the other side (within 1.5 units: the artwork is hand drawn).
	for (const FGamepadPoint& Pt : Outline)
	{
		bool bMirror = false;
		for (const FGamepadPoint& Q : Outline) { if (std::fabs(Q.X - (360.0f - Pt.X)) < 1.5f && std::fabs(Q.Y - Pt.Y) < 1.5f) { bMirror = true; break; } }
		GT_CHECK(bMirror);
	}
	for (EGTAircraftId Aircraft : {EGTAircraftId::Lantern, EGTAircraftId::Petrel})
	{
		const std::vector<FGamepadCallout> Calls = GamepadCallouts(Aircraft);
		GT_CHECK_EQ(Calls.size(), Aircraft == EGTAircraftId::Lantern ? 8u : 7u);
		float LastLeft = -1e9f, LastRight = -1e9f;
		for (const FGamepadCallout& C : Calls)
		{
			GT_CHECK(!C.Label.empty() && C.Label.size() <= 6);                            // one short word
			for (char Ch : C.Label) { GT_CHECK(Ch >= 0x41 && Ch <= 0x5A); }               // capitals only
			GT_CHECK(C.Anchor.X > 0.0f && C.Anchor.X < 360.0f && C.Anchor.Y > 0.0f && C.Anchor.Y < GamepadBoxHeight());
			// Labels on one side are at least 36 px apart (24 px type), and the text fits the 700 px card: left words end at x 150, right words start at x 560.
			float& Last = C.bLeft ? LastLeft : LastRight;
			GT_CHECK(C.LabelY - Last >= 36.0f);
			Last = C.LabelY;
			GT_CHECK(C.LabelY >= 14.0f && C.LabelY <= 280.0f);
			const float TextW = 17.0f * static_cast<float>(C.Label.size());               // 24 px mono with its tracking
			GT_CHECK(C.bLeft ? 150.0f - TextW >= 8.0f : 560.0f + TextW <= 692.0f);
		}
	}
	// The real artwork: the shape and circle sets are there, the sticks and Y callouts sit on their circles, and the shoulder callouts sit inside the shoulder bumps.
	{
		const std::vector<FGamepadShape> Shapes = GamepadShapes();
		const std::vector<FGamepadCircle> Circles = GamepadCircles();
		auto HasShape = [&](const char* Role) { for (const FGamepadShape& Shape : Shapes) { if (Shape.Role == Role && Shape.Points.size() >= 12) { return true; } } return false; };
		GT_CHECK(HasShape("BODY") && HasShape("SHOULDER_L") && HasShape("SHOULDER_R") && HasShape("DPAD_CROSS") && HasShape("SHARE"));
		GT_CHECK_EQ(Circles.size(), 12);
		auto CircleOf = [&](const char* Role) { for (const FGamepadCircle& C : Circles) { if (C.Role == Role) { return C; } } return FGamepadCircle(); };
		const std::vector<FGamepadCallout> Calls = GamepadCallouts(EGTAircraftId::Lantern);
		for (const FGamepadCallout& C : Calls)
		{
			if (C.Control == "LS" || C.Control == "RS" || C.Control == "Y" || C.Control == "X")
			{
				const FGamepadCircle Ring = CircleOf(C.Control.c_str());
				GT_CHECK(Ring.R > 5.0f && std::hypot(C.Anchor.X - Ring.X, C.Anchor.Y - Ring.Y) < 0.5f);
			}
		}
		// The left stick is left of the right stick and above it; Y is the top button of the cluster.
		GT_CHECK(CircleOf("LS").X < CircleOf("RS").X && CircleOf("LS").Y < CircleOf("RS").Y);
		GT_CHECK(CircleOf("Y").Y < CircleOf("A").Y && CircleOf("X").X < CircleOf("B").X);
		// Shoulder callouts: the left ones inside the left bump's bounds, the right ones inside the right bump's.
		auto Bounds = [&](const char* Role, float& X0, float& X1, float& Y0, float& Y1)
		{
			X0 = Y0 = 1e9f; X1 = Y1 = -1e9f;
			for (const FGamepadShape& Shape : Shapes) { if (Shape.Role == Role) { for (const FGamepadPoint& Pt : Shape.Points) { X0 = std::min(X0, Pt.X); X1 = std::max(X1, Pt.X); Y0 = std::min(Y0, Pt.Y); Y1 = std::max(Y1, Pt.Y); } } }
		};
		float LX0, LX1, LY0, LY1, RX0, RX1, RY0, RY1;
		Bounds("SHOULDER_L", LX0, LX1, LY0, LY1); Bounds("SHOULDER_R", RX0, RX1, RY0, RY1);
		for (const FGamepadCallout& C : Calls)
		{
			if (C.Control == "LT" || C.Control == "LB") { GT_CHECK(C.Anchor.X >= LX0 && C.Anchor.X <= LX1 && C.Anchor.Y >= LY0 - 0.5f && C.Anchor.Y <= LY1 + 0.5f); }
			if (C.Control == "RT" || C.Control == "RB") { GT_CHECK(C.Anchor.X >= RX0 && C.Anchor.X <= RX1 && C.Anchor.Y >= RY0 - 0.5f && C.Anchor.Y <= RY1 + 0.5f); }
		}
	}
	// The wording follows the aircraft (the same actions as FlyPrompts): the multirotor climbs on RT and descends on LT, the fixed wing boosts and brakes.
	auto Word = [](const std::vector<FGamepadCallout>& Calls, const char* Control) { for (const FGamepadCallout& C : Calls) { if (C.Control == Control) { return C.Label; } } return std::string(); };
	const std::vector<FGamepadCallout> Quad = GamepadCallouts(EGTAircraftId::Lantern), Wing = GamepadCallouts(EGTAircraftId::Petrel);
	GT_CHECK(Word(Quad, "RT") == "UP" && Word(Quad, "LT") == "DOWN" && Word(Quad, "LS") == "MOVE" && Word(Quad, "RS") == "TURN");
	GT_CHECK(Word(Wing, "RT") == "BOOST" && Word(Wing, "LT") == "BRAKE" && Word(Wing, "LS") == "STEER" && Word(Wing, "LB") == "RUDDER" && Word(Wing, "RB") == "RUDDER");
	GT_CHECK(Word(Quad, "Y") == "CAMERA" && Word(Wing, "Y") == "CAMERA");
}

GT_TEST(ui_circle_clip_keeps_only_the_inside_of_a_segment)
{
	using namespace GTUI;
	float T0 = -1.0f, T1 = -1.0f;
	// Fully inside: the whole segment.
	GT_CHECK(ClipSegmentToCircle(-10.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 50.0f, T0, T1));
	GT_CHECK_NEAR(T0, 0.0, 1e-6); GT_CHECK_NEAR(T1, 1.0, 1e-6);
	// Fully outside, on either side or missing the circle.
	GT_CHECK(!ClipSegmentToCircle(100.0f, 0.0f, 200.0f, 0.0f, 0.0f, 0.0f, 50.0f, T0, T1));
	GT_CHECK(!ClipSegmentToCircle(-100.0f, 80.0f, 100.0f, 80.0f, 0.0f, 0.0f, 50.0f, T0, T1));
	// Straight through: the ends are where it meets the circle, and those points are ON the circle.
	GT_CHECK(ClipSegmentToCircle(-100.0f, 0.0f, 100.0f, 0.0f, 0.0f, 0.0f, 50.0f, T0, T1));
	GT_CHECK_NEAR(-100.0f + 200.0f * T0, -50.0, 1e-3); GT_CHECK_NEAR(-100.0f + 200.0f * T1, 50.0, 1e-3);
	// Leaving the circle: starts inside, ends outside.
	GT_CHECK(ClipSegmentToCircle(0.0f, 0.0f, 100.0f, 0.0f, 0.0f, 0.0f, 50.0f, T0, T1));
	GT_CHECK_NEAR(T0, 0.0, 1e-6); GT_CHECK_NEAR(100.0f * T1, 50.0, 1e-3);
	// Off-centre circle and a slanted segment: the clipped end lies on the circle.
	GT_CHECK(ClipSegmentToCircle(300.0f, 300.0f, 500.0f, 380.0f, 400.0f, 340.0f, 30.0f, T0, T1));
	const float Ex = 300.0f + 200.0f * T1, Ey = 300.0f + 80.0f * T1;
	GT_CHECK(std::fabs(std::hypot(Ex - 400.0f, Ey - 340.0f) - 30.0f) < 0.01f || T1 >= 1.0f);
	// A zero-length segment is inside or outside.
	GT_CHECK(ClipSegmentToCircle(1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 5.0f, T0, T1));
	GT_CHECK(!ClipSegmentToCircle(9.0f, 9.0f, 9.0f, 9.0f, 0.0f, 0.0f, 5.0f, T0, T1));
}
