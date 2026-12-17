#include "UI/GTUILogic.h"
#include "Arcade/GTArcadeProfile.h"
#include "Scoring/GTScoring.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <utility>

namespace GTUI
{
	namespace
	{
		bool GTUIFinite(double V) { return std::isfinite(V); }

		std::string GTUIPrintf1(const char* Format, double V)
		{
			char Buf[64];
			std::snprintf(Buf, sizeof(Buf), Format, V);
			return Buf;
		}

		std::string GTUIUpper(std::string InText)
		{
			for (char& C : InText) { C = static_cast<char>(std::toupper(static_cast<unsigned char>(C))); }
			return InText;
		}

		std::string GTUILower(const std::string& S)
		{
			std::string Out = S;
			for (char& C : Out) { C = static_cast<char>(std::tolower(static_cast<unsigned char>(C))); }
			return Out;
		}
	}

	std::string FormatClock(double Seconds)
	{
		if (!GTUIFinite(Seconds) || Seconds < 0.0) { Seconds = 0.0; }
		const long Whole = static_cast<long>(std::floor(Seconds));
		char Buf[32];
		std::snprintf(Buf, sizeof(Buf), "%ld:%02ld", Whole / 60, Whole % 60);
		return Buf;
	}

	std::string FormatClockTenths(double Seconds)
	{
		if (!GTUIFinite(Seconds) || Seconds < 0.0) { Seconds = 0.0; }
		// Floor to tenths so 59.96 does not read 0:60.0.
		const long Tenths = static_cast<long>(std::floor(Seconds * 10.0 + 1e-9));
		const long Whole = Tenths / 10;
		char Buf[32];
		std::snprintf(Buf, sizeof(Buf), "%ld:%02ld.%ld", Whole / 60, Whole % 60, Tenths % 10);
		return Buf;
	}

	std::string FormatMargin(double HiddenMarginM)
	{
		if (!GTUIFinite(HiddenMarginM)) { return "-- m"; }
		const bool bHidden = HiddenMarginM >= 0.0;
		const double Abs = std::fabs(HiddenMarginM);
		std::string Number = Abs < 1.0 ? GTUIPrintf1("%.1f", Abs) : GTUIPrintf1("%.0f", Abs);
		return std::string(bHidden ? "+" : kMinus) + Number + " m";
	}

	std::string FormatSeconds1(double Seconds)
	{
		if (!GTUIFinite(Seconds) || Seconds < 0.0) { Seconds = 0.0; }
		return GTUIPrintf1("%.1f", Seconds) + " s";
	}

	std::string FormatKm(double Meters)
	{
		if (!GTUIFinite(Meters) || Meters < 0.0) { Meters = 0.0; }
		if (Meters >= 9950.0) { return GTUIPrintf1("%.0f", Meters / 1000.0) + " km"; }   // "12 km", not "12.0 km"
		return GTUIPrintf1("%.1f", Meters / 1000.0) + " km";
	}

	std::string FormatDistance(double Meters)
	{
		if (!GTUIFinite(Meters) || Meters < 0.0) { Meters = 0.0; }
		if (Meters < 1000.0) { return GTUIPrintf1("%.0f", Meters) + " m"; }
		return FormatKm(Meters);
	}

	std::string FormatCount(int64_t Value)
	{
		const bool bNegative = Value < 0;
		std::string Digits = std::to_string(bNegative ? -Value : Value);
		std::string Out;
		int Count = 0;
		for (size_t I = Digits.size(); I > 0; --I)
		{
			Out.insert(Out.begin(), Digits[I - 1]);
			if (++Count % 3 == 0 && I > 1) { Out.insert(Out.begin(), ','); }
		}
		return bNegative ? "-" + Out : Out;
	}

	std::string FormatPar(double Seconds)
	{
		return FormatClock(Seconds);
	}

	std::string FormatAltitude(double Meters)
	{
		if (!GTUIFinite(Meters) || Meters < 0.0) { Meters = 0.0; }
		if (Meters >= 1000000.0) { return FormatCount(static_cast<int64_t>(std::llround(Meters / 1000.0))) + " km"; }
		if (Meters >= 10000.0) { return GTUIPrintf1("%.0f", Meters / 1000.0) + " km"; }
		if (Meters >= 1000.0) { return GTUIPrintf1("%.1f", Meters / 1000.0) + " km"; }
		return GTUIPrintf1("%.0f", Meters) + " m";
	}

	EMarginState ClassifyMargin(bool bFloorKnown, bool bSeen)
	{
		if (!bFloorKnown) { return EMarginState::NoFloor; }
		return bSeen ? EMarginState::Seen : EMarginState::Hidden;
	}

	const char* MarginWord(EMarginState State)
	{
		switch (State)
		{
		case EMarginState::Hidden: return "HIDDEN BY TERRAIN";
		case EMarginState::Seen: return "SEEN BY RADAR";
		case EMarginState::NoFloor: return "NO FLOOR DATA";
		}
		return "";
	}

	const char* MarginShortWord(EMarginState State)
	{
		switch (State)
		{
		case EMarginState::Hidden: return "HIDDEN";
		case EMarginState::Seen: return "SEEN";
		case EMarginState::NoFloor: return "NO DATA";
		}
		return "";
	}

	FRgba MarginColor(EMarginState State)
	{
		switch (State)
		{
		case EMarginState::Hidden: return Cyan;
		case EMarginState::Seen: return Red;
		case EMarginState::NoFloor: return Label;
		}
		return Label;
	}

	double GaugeHalfRangeM(EGTAircraftId Aircraft)
	{
		switch (Aircraft)
		{
		case EGTAircraftId::Lantern:
		case EGTAircraftId::Wren:
		case EGTAircraftId::Moth: return 40.0;
		case EGTAircraftId::Nightjar:   // ARCADE: the unlock jet reads on the jet's scale
		case EGTAircraftId::Halcyon: return 300.0;
		case EGTAircraftId::Petrel:
		default: return 100.0;
		}
	}

	float GaugeFraction(double HiddenMarginM, double HalfRangeM)
	{
		if (!GTUIFinite(HiddenMarginM) || !GTUIFinite(HalfRangeM) || HalfRangeM <= 0.0) { return 0.0f; }
		return static_cast<float>(std::max(-1.0, std::min(1.0, HiddenMarginM / HalfRangeM)));
	}

	bool IsMultirotor(EGTAircraftId Aircraft)
	{
		return Aircraft == EGTAircraftId::Lantern || Aircraft == EGTAircraftId::Moth || Aircraft == EGTAircraftId::Wren;
	}

	EGTAircraftId ResolveAircraft(const FGTFlowSnapshot& Snapshot)
	{
		if (Snapshot.State == EGTFlowState::Choose && Snapshot.SelectedIndex >= 0 && Snapshot.SelectedIndex < static_cast<int>(Snapshot.Aircraft.size()))
		{
			return Snapshot.Aircraft[static_cast<size_t>(Snapshot.SelectedIndex)].Id;
		}
		EGTAircraftId Id = EGTAircraftId::Petrel;
		if (!Snapshot.Mission.AircraftName.empty() && GTAircraftFromString(Snapshot.Mission.AircraftName.c_str(), Id))
		{
			return Id;
		}
		if (Snapshot.SelectedIndex >= 0 && Snapshot.SelectedIndex < static_cast<int>(Snapshot.Aircraft.size()))
		{
			return Snapshot.Aircraft[static_cast<size_t>(Snapshot.SelectedIndex)].Id;
		}
		return EGTAircraftId::Petrel;
	}

	namespace
	{
		bool GCabinetPrompts = false;
		std::string CabinetButton(int Index0) { return Index0 < 0 ? std::string() : std::string(1, static_cast<char>('A' + (Index0 > 7 ? 7 : Index0))); }   // the cabinet's buttons wear the letters A to H (2026-12-09, Jake: stickers on the panel)
	}

	bool CabinetPrompts() { return GCabinetPrompts; }
	void SetCabinetPrompts(bool bOn) { GCabinetPrompts = bOn; }

	std::string CabinetFace(const std::string& PadGlyph)
	{
		const FGTArcadeProfile& Pr = GTArcade::Profile();
		if (PadGlyph == "LS") { return "STICK"; }
		static const struct { const char* Glyph; EGTArcadePad Pad; } Pads[] = {
			{ "A", EGTArcadePad::A }, { "B", EGTArcadePad::B }, { "X", EGTArcadePad::X }, { "Y", EGTArcadePad::Y },
			{ "LB", EGTArcadePad::LB }, { "RB", EGTArcadePad::RB }, { "LT", EGTArcadePad::LT }, { "RT", EGTArcadePad::RT } };
		for (const auto& E : Pads) { if (PadGlyph == E.Glyph) { const std::string B = CabinetButton(GTArcade::ButtonForPad(Pr, E.Pad)); return B.empty() ? PadGlyph : B; } }
		return PadGlyph;
	}

	std::vector<FPrompt> FlyPrompts(EGTAircraftId Aircraft, const std::vector<std::string>& LiveLabels)
	{
		(void)LiveLabels;
		const bool bMultiBoost = GTGetAircraftSpec(Aircraft).HasMultirotorBoost();
		if (GCabinetPrompts)
		{
			// ARCADE cabinet: one row per mapped flight button.
			const FGTArcadeProfile& Pr = GTArcade::Profile();
			const std::string Faster = CabinetButton(GTArcade::ButtonForFlight(Pr, EGTArcadeFlight::Faster));
			const std::string Slower = CabinetButton(GTArcade::ButtonForFlight(Pr, EGTArcadeFlight::Slower));
			const std::string Left = CabinetButton(GTArcade::ButtonForFlight(Pr, EGTArcadeFlight::Left));
			const std::string Right = CabinetButton(GTArcade::ButtonForFlight(Pr, EGTArcadeFlight::Right));
			const std::string View = CabinetFace("Y");
			const bool bMulti = IsMultirotor(Aircraft);
			std::vector<FPrompt> Out;
			auto Add = [&Out](const std::string& Cap, const char* Words) { if (!Cap.empty()) { Out.push_back({ Cap, Cap, Words, "", "" }); } };
			Add("STICK", bMulti ? (Pr.bMultirotorStickTurns ? "Turn" : "Move & strafe") : "Steer & pitch");
			Add(Faster, bMulti ? "Up" : "Boost");
			Add(Slower, bMulti ? "Down" : "Brake");
			if (bMultiBoost) { Add(CabinetButton(GTArcade::ButtonForFlight(Pr, EGTArcadeFlight::MultirotorBoost)), "Hold to boost"); }
			Add(Left, bMulti ? (Pr.bMultirotorStickTurns ? "Strafe left" : "Turn left") : "Rudder left");
			Add(Right, bMulti ? (Pr.bMultirotorStickTurns ? "Strafe right" : "Turn right") : "Rudder right");
			Add(View, "Camera view");
			return Out;
		}
		// [Gemini GEM-UI] Synced to new Ace Combat / Xbox control scheme (LS flies/moves, RS looks/turns, LB/RB rudder or glance, RT/LT boost/brake or up/down).
		if (IsMultirotor(Aircraft))
		{
			std::vector<FPrompt> Out = {
				{ "LS", "WASD", "Move & strafe", "WASD or arrows" },
				{ "RS", "Q E", "Turn & look", "Q E turn", "Turn" },
				{ "RT LT", "SPACE CTRL", "Up & down", "Space up, Ctrl down" },
				{ "LB RB", "IJKL", "Glance", "I J K L look", "Look" },
				{ "Y", "V", "Camera view", "V key" }
			};
			if (bMultiBoost) { Out.insert(Out.begin() + 3, FPrompt{ "X", "X", "Hold to boost", "Hold X" }); }
			return Out;
		}
		return {
			{ "LS", "WASD", "Steer & pitch", "WASD or arrows" },
			{ "RS", "IJKL", "Look around", "I J K L" },
			{ "LB RB", "Q E", "Rudder", "Q E" },
			{ "RT LT", "SHIFT CTRL", "Boost, brake", "Shift, Ctrl" },
			{ "Y", "V", "Camera view", "V key" }
		};
	}

	FPrompt ActionPrompt(const std::string& Action)
	{
		if (Action == "confirm") { return { "A", "ENTER", "", "Enter or Space" }; }
		if (Action == "lens") { return { "X", "X", "", "X key" }; }
		if (Action == "floor") { return { "Y", "T", "", "T key" }; }   // the keyboard key is T (Flow/GTInputLayer.h); a Y key never toggled it
		if (Action == "back") { return { "B", "ESC", "", "Esc" }; }
		if (Action == "choose") { return { "LS", "ARROWS", "", "Left and right, or click" }; }
		if (Action == "letters") { return { "LS", "ARROWS", "", "Arrows, or click" }; }
		return { "", "", "", "" };
	}

	void PromptFaces(const FPrompt& Prompt, bool bKeyboardActive, std::string& OutGlyph, std::string& OutSecondLine)
	{
		if (GCabinetPrompts && !Prompt.Glyph.empty()) { OutGlyph = CabinetFace(Prompt.Glyph); OutSecondLine.clear(); return; }   // ARCADE cabinet: its own words, nothing under them
		if (bKeyboardActive && !Prompt.KeyGlyph.empty())
		{
			OutGlyph = Prompt.KeyGlyph;
			OutSecondLine = "Pad " + Prompt.Glyph;
		}
		else
		{
			OutGlyph = Prompt.Glyph;
			OutSecondLine = Prompt.KeyHint;
		}
	}

	std::string StripTags(std::string Name)
	{
		// Remove every "(...)" part (an unclosed one to the end), and an "AIRCRAFT:" prefix.
		for (size_t Open = Name.find('('); Open != std::string::npos; Open = Name.find('('))
		{
			const size_t Close = Name.find(')', Open);
			Name.erase(Open, Close == std::string::npos ? std::string::npos : Close - Open + 1);
		}
		const size_t Colon = Name.find(':');
		if (Colon != std::string::npos && Colon < 12) { Name.erase(0, Colon + 1); }
		while (!Name.empty() && (Name.back() == ' ' || Name.back() == '-')) { Name.pop_back(); }
		while (!Name.empty() && Name.front() == ' ') { Name.erase(0, 1); }
		return Name;
	}

	std::string VisitorMissionName(const FGTFlowSnapshot& S)
	{
		// The short place name first: the mission's display_name ("Hells Canyon, Snake River"), never the long terrain description.
		if (!StripTags(S.Mission.DisplayName).empty()) { return StripTags(S.Mission.DisplayName); }
		const EGTAircraftId Id = ResolveAircraft(S);
		for (const FGTAircraftChoice& A : S.Aircraft)
		{
			if (A.Id == Id && !StripTags(A.PlaceName).empty()) { return StripTags(A.PlaceName); }
		}
		// Older data without a display name: the terrain type of the card, then the mission name.
		for (const FGTAircraftChoice& A : S.Aircraft)
		{
			if (A.Id == Id && !StripTags(A.TerrainText).empty()) { return StripTags(A.TerrainText); }   // a tag in the card text is stripped too
		}
		const std::string Name = StripTags(S.Mission.MissionName);
		return Name.empty() ? std::string("Mission") : Name;
	}

	std::string MissionTerrainSubline(const FGTFlowSnapshot& S)
	{
		const EGTAircraftId Id = ResolveAircraft(S);
		auto FormatSub = [&](const FGTAircraftChoice& A) -> std::string
		{
			std::string Long = StripTags(A.TerrainText);
			if (Long.empty() || GTUILower(Long) == GTUILower(VisitorMissionName(S))) { return std::string(); }
			if (Long[0] >= 'a' && Long[0] <= 'z') { Long[0] = static_cast<char>(Long[0] - 32); }
			return Long;
		};
		// [Gemini GEM-UI] Prefer exact MissionId match when multiple missions share an aircraft (e.g. LANTERN Manhattan vs Zion).
		if (!S.Mission.MissionId.empty())
		{
			for (const FGTAircraftChoice& A : S.Aircraft) { if (A.MissionId == S.Mission.MissionId) { return FormatSub(A); } }
		}
		for (const FGTAircraftChoice& A : S.Aircraft)
		{
			if (A.Id == Id) { return FormatSub(A); }
		}
		return std::string();
	}

	std::string BriefRouteLine(const FGTFlowSnapshot& S)
	{
		std::string Line;
		for (const std::string& Claim : S.Mission.RouteClaims)
		{
			if (Claim.empty()) { continue; }
			if (!Line.empty()) { Line += std::string(" ") + kMiddleDot + " "; }
			Line += Claim;
		}
		if (!Line.empty() && Line[0] >= 'a' && Line[0] <= 'z') { Line[0] = static_cast<char>(Line[0] - 32); }
		return Line;
	}

	double RadarToRouteMiddleM(const std::vector<FGTMapPoint>& Route, const FGTMapPoint& Radar)
	{
		if (Route.size() < 2) { return 0.0; }
		double Total = 0.0;
		for (size_t I = 1; I < Route.size(); ++I) { Total += std::hypot(Route[I].EastM - Route[I - 1].EastM, Route[I].NorthM - Route[I - 1].NorthM); }
		if (!(Total > 0.0)) { return 0.0; }
		const double Half = 0.5 * Total;
		double Run = 0.0;
		for (size_t I = 1; I < Route.size(); ++I)
		{
			const double Seg = std::hypot(Route[I].EastM - Route[I - 1].EastM, Route[I].NorthM - Route[I - 1].NorthM);
			if (Run + Seg >= Half)
			{
				const double T = Seg > 0.0 ? (Half - Run) / Seg : 0.0;
				const double E = Route[I - 1].EastM + T * (Route[I].EastM - Route[I - 1].EastM);
				const double N = Route[I - 1].NorthM + T * (Route[I].NorthM - Route[I - 1].NorthM);
				return std::hypot(E - Radar.EastM, N - Radar.NorthM);
			}
			Run += Seg;
		}
		return 0.0;
	}

	std::string KioskSecondLine(const std::string& SecondLine, bool bKeyboardActive, bool bHideSecondaryHints)
	{
		return (bHideSecondaryHints && !bKeyboardActive) ? std::string() : SecondLine;
	}

	EThumbStyle ThumbStyleFor(const std::string& TerrainText)
	{
		const std::string T = GTUILower(TerrainText);
		auto Has = [&T](const char* Word) { return T.find(Word) != std::string::npos; };
		if (Has("slot") || Has("desert canyon")) { return EThumbStyle::Slot; }
		if (Has("gorge") || Has("river") || Has("gully")) { return EThumbStyle::Gorge; }
		if (Has("fjord") || Has("coast")) { return EThumbStyle::Coast; }
		return EThumbStyle::Valley;
	}

	std::vector<float> ThumbRidge(EThumbStyle Style, int Layer, int Columns)
	{
		std::vector<float> Out;
		if (Columns <= 0) { return Out; }
		Layer = std::clamp(Layer, 0, 2);
		Out.reserve(static_cast<size_t>(Columns));
		// A few fixed sine terms stand in for noise, so the picture is always the same and needs no random numbers.
		auto Wobble = [Layer](float U) { return 0.5f * std::sin(U * 17.0f + 1.3f * static_cast<float>(Layer)) + 0.3f * std::sin(U * 41.0f + 2.1f) + 0.2f * std::sin(U * 83.0f + 0.7f * static_cast<float>(Layer)); };
		for (int I = 0; I < Columns; ++I)
		{
			const float U = Columns > 1 ? static_cast<float>(I) / static_cast<float>(Columns - 1) : 0.5f;   // 0..1 across the box
			const float Off = std::fabs(U - 0.5f) * 2.0f;                                                   // 0 centre, 1 edge
			float H = 0.0f;
			switch (Style)
			{
			case EThumbStyle::Slot:
			{
				// Two tall walls with a narrow gap. The gap is wider and lower on the near layers and higher on the far ones, so the slot recedes.
				const float Gap = Layer == 0 ? 0.08f : (Layer == 1 ? 0.12f : 0.17f);
				const float Floor = Layer == 0 ? 0.52f : (Layer == 1 ? 0.30f : 0.08f);
				const float Wall = 0.70f + 0.22f * std::min(1.0f, Off) + 0.04f * Wobble(U) + 0.03f * static_cast<float>(Layer);
				H = Off < Gap ? Floor : std::min(0.97f, Wall);
				break;
			}
			case EThumbStyle::Gorge:
			{
				// A wide V valley with a river at the bottom: ridges fall to the centre, steeper on the near layers.
				const float Depth = Layer == 0 ? 0.55f : (Layer == 1 ? 0.40f : 0.24f);
				H = Depth + (0.86f - Depth) * std::pow(Off, Layer == 2 ? 0.8f : 1.1f) + 0.05f * Wobble(U);
				break;
			}
			case EThumbStyle::Coast:
				H = (Layer == 0 ? 0.62f : (Layer == 1 ? 0.48f : 0.30f)) + 0.22f * Off * Off + 0.05f * Wobble(U);
				break;
			case EThumbStyle::Valley:
			default:
				H = (Layer == 0 ? 0.60f : (Layer == 1 ? 0.44f : 0.28f)) + 0.30f * std::pow(Off, 1.4f) + 0.05f * Wobble(U);
				break;
			}
			Out.push_back(std::clamp(H, 0.04f, 0.98f));
		}
		return Out;
	}

	std::string HonestDetail(const std::string& Id, const std::string& Detail)
	{
		std::string Out = Detail;
		if (Id == "tiles")
		{
			// The flow's count is a proxy (visible tile components, sampled once a second; bytes are not measured), so it is not "tiles loaded".
			const std::string Old = " tiles loaded at peak";
			const size_t At = Out.find(Old);
			if (At != std::string::npos) { Out.replace(At, Old.size(), " tiles in view at peak"); }
		}
		return Out;
	}

	void SeparateLabels(std::vector<FLabelBox>& L, float Gap, float MinY, float MaxY, const std::vector<FLabelBox>& Fixed)
	{
		auto Overlaps = [&](const FLabelBox& A, const FLabelBox& B)
		{
			return A.X < B.X + B.W + Gap && B.X < A.X + A.W + Gap && A.Y < B.Y + B.H + Gap && B.Y < A.Y + A.H + Gap;
		};
		for (size_t I = 0; I < L.size(); ++I)
		{
			for (int Attempt = 0; Attempt < 24; ++Attempt)
			{
				bool bHit = false;
				for (size_t J = 0; J < I; ++J)
				{
					if (Overlaps(L[I], L[J]))
					{
						bHit = true;
						L[I].Y = L[J].Y + L[J].H + Gap;   // slide below the one it hit
						break;
					}
				}
				if (!bHit)
				{
					for (const FLabelBox& F : Fixed)
					{
						if (Overlaps(L[I], F)) { bHit = true; L[I].Y = F.Y + F.H + Gap; break; }
					}
				}
				if (!bHit) { break; }
			}
			if (L[I].Y + L[I].H > MaxY)
			{
				// No room below: try above everything it conflicts with.
				L[I].Y = std::max(MinY, MaxY - L[I].H);
				for (int Attempt = 0; Attempt < 24; ++Attempt)
				{
					bool bHit = false;
					for (size_t J = 0; J < I; ++J)
					{
						if (Overlaps(L[I], L[J])) { bHit = true; L[I].Y = L[J].Y - L[I].H - Gap; break; }
					}
					if (!bHit || L[I].Y < MinY) { break; }
				}
				L[I].Y = std::max(L[I].Y, MinY);
			}
		}
	}

	bool DebriefMapBounds(const FGTFlowSnapshot& S, double& MinE, double& MaxE, double& MinN, double& MaxN, bool& bRadarInside)
	{
		bRadarInside = false;
		bool bAny = false;
		auto Add = [&](double E, double N)
		{
			if (!GTUIFinite(E) || !GTUIFinite(N)) { return; }
			if (!bAny) { MinE = MaxE = E; MinN = MaxN = N; bAny = true; return; }
			MinE = std::min(MinE, E); MaxE = std::max(MaxE, E); MinN = std::min(MinN, N); MaxN = std::max(MaxN, N);
		};
		// Map pass 2026-11-12 (Jake): the map is zoomed on the action, the track, route and relay plus the coverage band; the radar site
		// no longer joins the fit and is not drawn (bRadarInside stays false for older callers).
		for (const FGTTrackPoint& P : S.Debrief.Track) { Add(P.EastM, P.NorthM); }
		if (S.Mission.bValid)
		{
			Add(S.Mission.Relay.EastM, S.Mission.Relay.NorthM);
			for (const FGTMapPoint& P : S.Mission.Route) { Add(P.EastM, P.NorthM); }
		}
		if (!bAny) { return false; }
		MinE -= kMapBandPadM; MaxE += kMapBandPadM; MinN -= kMapBandPadM; MaxN += kMapBandPadM;
		return MaxE > MinE && MaxN > MinN;
	}

	bool BriefMapBounds(const FGTMissionBrief& M, double& MinE, double& MaxE, double& MinN, double& MaxN)
	{
		bool bAny = false;
		auto Add = [&](double E, double N)
		{
			if (!GTUIFinite(E) || !GTUIFinite(N)) { return; }
			if (!bAny) { MinE = MaxE = E; MinN = MaxN = N; bAny = true; return; }
			MinE = std::min(MinE, E); MaxE = std::max(MaxE, E); MinN = std::min(MinN, N); MaxN = std::max(MaxN, N);
		};
		if (!M.bValid) { return false; }
		for (const FGTMapPoint& P : M.Route) { Add(P.EastM, P.NorthM); }
		for (const FGTMapPoint& P : M.Gates) { Add(P.EastM, P.NorthM); }
		if (!M.Route.empty()) { Add(M.Start.EastM, M.Start.NorthM); }
		Add(M.Relay.EastM, M.Relay.NorthM);
		if (!bAny) { return false; }
		MinE -= kMapBandPadM; MaxE += kMapBandPadM; MinN -= kMapBandPadM; MaxN += kMapBandPadM;
		return MaxE > MinE && MaxN > MinN;
	}

	void FillMapBox(double& MinE, double& MaxE, double& MinN, double& MaxN, float BoxW, float BoxH, const double* Outer)
	{
		if (!(BoxW > 0.0f) || !(BoxH > 0.0f) || !(MaxE > MinE) || !(MaxN > MinN)) { return; }
		const double Aspect = static_cast<double>(BoxW) / static_cast<double>(BoxH);
		double W = MaxE - MinE, H = MaxN - MinN;
		if (W / H < Aspect) { W = H * Aspect; } else { H = W / Aspect; }
		const double Ce = 0.5 * (MinE + MaxE), Cn = 0.5 * (MinN + MaxN);
		MinE = Ce - 0.5 * W; MaxE = Ce + 0.5 * W; MinN = Cn - 0.5 * H; MaxN = Cn + 0.5 * H;
		if (!Outer) { return; }
		// Slide (never shrink) the view inside Outer {MinE, MaxE, MinN, MaxN} where it fits, so the picture has no empty edge.
		auto Slide = [](double& Lo, double& Hi, double OLo, double OHi)
		{
			if (Hi - Lo > OHi - OLo) { return; }
			if (Lo < OLo) { Hi += OLo - Lo; Lo = OLo; }
			if (Hi > OHi) { Lo -= Hi - OHi; Hi = OHi; }
		};
		Slide(MinE, MaxE, Outer[0], Outer[1]);
		Slide(MinN, MaxN, Outer[2], Outer[3]);
	}

	bool IsSplatEntry(const FGTCapabilityEntry& Entry)
	{
		const std::string Id = GTUILower(Entry.Id);
		const std::string Name = GTUILower(Entry.Name);
		return Id == "splat" || Id == "splats" || Id.find("splat") != std::string::npos || Name.find("splat") != std::string::npos;
	}

	std::vector<FCapabilityCard> BuildCapabilityCards(const std::vector<FGTCapabilityEntry>& Entries)
	{
		std::vector<FCapabilityCard> Cards;
		for (const FGTCapabilityEntry& E : Entries)
		{
			if (!E.bRendered) { continue; }
			if (kSplatCardsParked && IsSplatEntry(E)) { continue; }
			if (Cards.size() >= 4) { break; }
			FCapabilityCard Card;
			Card.Id = E.Id;
			Card.Name = E.Name;
			Card.Sentence = E.Sentence;
			Card.Detail = HonestDetail(E.Id, E.Detail);
			Card.bTechnologyPreview = E.bTechnologyPreview || GTUILower(E.Id) == "vector";
			// The window on the FLIGHT clock when the flow has one (0 at launch, clipped to the flight), else the session clock.
			if (E.bSeenInFlight)
			{
				Card.SeenText = "In flight " + FormatClock(E.FlightFirstSeconds) + " " + kEnDash + " " + FormatClock(E.FlightLastSeconds);
			}
			else if (E.LastSeenSeconds > E.FirstSeenSeconds)
			{
				Card.SeenText = "Session " + FormatClock(E.FirstSeenSeconds) + " " + kEnDash + " " + FormatClock(E.LastSeenSeconds);
			}
			else if (E.FirstSeenSeconds > 0.0)
			{
				Card.SeenText = "Session " + FormatClock(E.FirstSeenSeconds);
			}
			Cards.push_back(std::move(Card));
		}
		for (size_t I = 0; I < Cards.size(); ++I)
		{
			char Buf[8];
			std::snprintf(Buf, sizeof(Buf), "%02zu", I + 1);
			Cards[I].Number = Buf;
		}
		return Cards;
	}

	FRows StackRows(int N, float Available, float MaxRow, float Gap)
	{
		FRows Out;
		if (N <= 0 || Available <= 0.0f) { return Out; }
		const float Fit = (Available - Gap * static_cast<float>(N - 1)) / static_cast<float>(N);
		Out.RowHeight = std::max(0.0f, std::min(MaxRow, Fit));
		Out.Gap = Gap;
		Out.Total = Out.RowHeight * static_cast<float>(N) + Gap * static_cast<float>(N - 1);
		return Out;
	}

	FMapFit FitMap(double MinEast, double MaxEast, double MinNorth, double MaxNorth, float BoxWidth, float BoxHeight)
	{
		FMapFit Fit;
		const double W = MaxEast - MinEast;
		const double H = MaxNorth - MinNorth;
		if (!(W > 0.0) || !(H > 0.0) || !GTUIFinite(W) || !GTUIFinite(H) || BoxWidth <= 0.0f || BoxHeight <= 0.0f)
		{
			Fit.Scale = 1.0f;
			Fit.Width = BoxWidth;
			Fit.Height = BoxHeight;
			return Fit;
		}
		const double Scale = std::min(static_cast<double>(BoxWidth) / W, static_cast<double>(BoxHeight) / H);
		Fit.Scale = static_cast<float>(Scale);
		Fit.Width = static_cast<float>(W * Scale);
		Fit.Height = static_cast<float>(H * Scale);
		Fit.OffsetX = 0.5f * (BoxWidth - Fit.Width);
		Fit.OffsetY = 0.5f * (BoxHeight - Fit.Height);
		return Fit;
	}

	FDropStage DropStageAt(double StateSeconds, double LimitSeconds)
	{
		FDropStage Out;
		if (!(LimitSeconds > 0.0) || !GTUIFinite(StateSeconds)) { return Out; }
		const double T = std::max(0.0, std::min(0.9999, StateSeconds / LimitSeconds)) * 3.0;
		Out.Index = static_cast<int>(std::floor(T));
		Out.Fraction = static_cast<float>(T - std::floor(T));
		return Out;
	}

	const char* DropStageName(int Index)
	{
		switch (Index)
		{
		case 0: return "Orbit";
		case 1: return "Region";
		default: return "Arrival";
		}
	}

	const char* OutcomeHeadline(EGTRunOutcome Outcome)
	{
		switch (Outcome)
		{
		case EGTRunOutcome::Complete: return "RELAY REACHED";
		case EGTRunOutcome::Locked: return "RADAR LOCK";
		case EGTRunOutcome::TimedOut: return "OUT OF TIME";
		case EGTRunOutcome::Crashed: return "CRASHED";
		case EGTRunOutcome::Faulted:
		case EGTRunOutcome::None: break;
		}
		return "RUN ENDED";
	}

	const char* OutcomeLine(EGTRunOutcome Outcome)
	{
		switch (Outcome)
		{
		case EGTRunOutcome::Complete: return GTRadarRules() ? "You reached the relay. Here is where the radar could see you." : "You reached the relay.";
		case EGTRunOutcome::Locked: return "The radar held you for the full lock time. Stay below the floor to break it.";
		case EGTRunOutcome::TimedOut: return "The clock ran out before the relay. Keep moving toward it and stay under the radar floor.";
		case EGTRunOutcome::Crashed: return "You hit the ground or a canyon wall. The cross on the map marks the impact.";
		case EGTRunOutcome::Faulted:
		case EGTRunOutcome::None: break;
		}
		return "The run ended.";
	}

	float Clamp01(float V)
	{
		if (!(V > 0.0f)) { return 0.0f; }  // also catches NaN
		return V > 1.0f ? 1.0f : V;
	}

	float EaseOutCubic(float T)
	{
		const float U = 1.0f - Clamp01(T);
		return 1.0f - U * U * U;
	}

	float EaseInOutCubic(float T)
	{
		T = Clamp01(T);
		if (T < 0.5f) { return 4.0f * T * T * T; }
		const float U = -2.0f * T + 2.0f;
		return 1.0f - U * U * U * 0.5f;
	}

	float SmoothStep(float T)
	{
		T = Clamp01(T);
		return T * T * (3.0f - 2.0f * T);
	}

	float Approach(float Current, float Target, float HalfLifeSeconds, float DeltaSeconds)
	{
		if (!(HalfLifeSeconds > 0.0f) || !(DeltaSeconds > 0.0f)) { return HalfLifeSeconds > 0.0f ? Current : Target; }
		const float K = 1.0f - std::pow(0.5f, DeltaSeconds / HalfLifeSeconds);
		return Current + (Target - Current) * K;
	}

	float EnterProgress(float EnterSeconds, int Group)
	{
		const float Start = kEnterStagger * static_cast<float>(Group < 0 ? 0 : Group);
		return EaseOutCubic((EnterSeconds - Start) / kEnterSeconds);
	}

	float Pulse(float Seconds, float PeriodSeconds)
	{
		if (!(PeriodSeconds > 0.0f)) { return 1.0f; }
		const float Phase = std::fmod(Seconds, PeriodSeconds) / PeriodSeconds;  // 0..1
		return 0.5f - 0.5f * std::cos(Phase * 6.2831853f);
	}

	// ---- valley-run score and gates ------------------------------------------------------------------------------------------
	namespace
	{
		std::string SignedPoints(int Points)
		{
			if (Points < 0) { return std::string(kMinus) + FormatCount(-static_cast<int64_t>(Points)); }
			return "+" + FormatCount(Points);
		}
	}

	std::vector<FScoreCell> DebriefScoreCells(const FGTDebriefData& D)
	{
		std::vector<FScoreCell> Out;
		if (!D.bScore) { return Out; }
		const bool bComplete = D.Outcome == EGTRunOutcome::Complete;
		Out.push_back(bComplete ? FScoreCell{"RELAY", SignedPoints(D.CompletionPoints), false} : FScoreCell{"RELAY NOT REACHED", "", false});
		// [Gemini GEM-UI] Include Acquisition points cell when attempted so displayed score cells sum accurately to ScorePoints.
		// 2026-12-02 (Jake): the bonus is the highlighted row on a full success (a gold band in the Debrief). The label stays "ACQUISITION" so the cell fits its half column at 22 px.
		if (D.bAcquisitionAttempted)
		{
			FScoreCell Cell{"ACQUISITION", SignedPoints(D.AcquisitionPoints), false};
			Cell.bHighlight = D.bAcquisitionSuccess;
			Out.push_back(Cell);
		}
		if (D.bGates) { Out.push_back({"GATES " + std::to_string(D.GatesPassed) + "/" + std::to_string(D.GatesTotal), SignedPoints(D.LinePoints), false}); }
		if (GTRadarRules())
		{
			Out.push_back({"CLOSE " + GTUIPrintf1("%.1f", D.ScoreCloseHiddenSeconds) + " S", SignedPoints(D.CloseHiddenPoints), false});
			Out.push_back({"SEEN " + GTUIPrintf1("%.1f", D.ExposureSeconds) + " S", SignedPoints(-D.ExposurePenaltyPoints), D.ExposurePenaltyPoints > 0});
			if (bComplete) { Out.push_back({"HIDDEN BONUS", SignedPoints(D.HiddenBonusPoints), false}); }
		}
		if (bComplete) { Out.push_back({"TIME " + FormatClock(D.FlightSeconds), SignedPoints(D.TimePoints), false}); }
		const int BeforeFloor = D.CompletionPoints + D.AcquisitionPoints + D.LinePoints + D.CloseHiddenPoints + D.TimePoints + D.HiddenBonusPoints - D.ExposurePenaltyPoints;
		if (BeforeFloor < 0) { Out.push_back({"ZERO FLOOR", SignedPoints(-BeforeFloor), false}); }
		return Out;
	}

	std::string DebriefScoreTotal(const FGTDebriefData& D)
	{
		if (!D.bScore) { return std::string(); }
		std::string Total = FormatCount(D.ScorePoints);
		if (!D.ScoreGrade.empty()) { Total += " " + D.ScoreGrade; }
		return Total;
	}

	std::string GateCounterText(const FGTLiveFlight& L)
	{
		if (!L.bGates || L.GatesTotal <= 0) { return std::string(); }
		return std::to_string(L.GatesPassed) + "/" + std::to_string(L.GatesTotal);
	}

	std::string GateStreakText(const FGTLiveFlight& L)
	{
		if (!L.bGates || L.GateStreak < 2) { return std::string(); }
		return "STREAK X" + std::to_string(L.GateStreak);
	}

	FRadarWarningView BuildRadarWarningView(const FGTFlowSnapshot& S)
	{
		FRadarWarningView V;
		const FGTLiveFlight& L = S.Live;
		const bool bLatched = L.LockFraction >= 0.999 || (L.LockSeconds > 0.0 && L.LockTimerSeconds >= L.LockSeconds - 1.e-9);
		const GTCue::FRadarWarning W = GTCue::BuildRadarWarning(L.bFloorKnown, L.bSeen, L.HiddenMarginM, L.bAglKnown, L.AglM, L.MinAglM, L.bCoverAhead, L.CoverAheadM,
			L.LockTimerSeconds, L.LockSeconds, bLatched);
		if (W.Title.empty()) { return V; }
		V.bShow = true;
		V.bSeen = W.bSeen;
		V.bLocked = W.Title == "RADAR LOCK";
		V.bFading = W.Title == "LOCK FADING";
		V.Title = W.Title;
		V.Action = W.Action;
		V.Sub = W.Sub;
		const double Limit = L.LockSeconds > 0.0 ? L.LockSeconds : 3.0;
		V.LockFraction = static_cast<float>(GTCue::LockFraction(L.LockTimerSeconds, Limit));
		V.LockText = GTUIPrintf1("%.1f", V.bFading ? L.LockTimerSeconds : GTCue::LockRemainingSeconds(L.LockTimerSeconds, Limit));
		if (S.Mission.bHasRadar)
		{
			V.bHasRadar = true;
			V.RadarBearingDegrees = GTCue::RelativeBearingDegrees(L.HeadingDegrees, L.Position.EastM, L.Position.NorthM, S.Mission.Radar.EastM, S.Mission.Radar.NorthM);
			const double Distance = std::hypot(S.Mission.Radar.EastM - L.Position.EastM, S.Mission.Radar.NorthM - L.Position.NorthM);
			V.RadarText = "RADAR " + (Distance < 1000.0 ? std::to_string(static_cast<int>(std::lround(Distance / 10.0)) * 10) + " M" : GTUIUpper(FormatKm(Distance)));
		}
		return V;
	}

	// The top-centre strip (2026-12-02). Widths 246 + 312 + 246 and two 8 px gaps = 820, centred: x 550..1370. The score panel is the tallest (190), the wings 160.
	namespace
	{
		constexpr float kStripWing = 246.0f, kStripCentre = 312.0f, kStripGap = 8.0f;
		constexpr float kStripX = 0.5f * (kDesignWidth - (2.0f * kStripWing + kStripCentre + 2.0f * kStripGap));
	}

	FPanelRect ClockPanelRect() { return FPanelRect{kStripX, kMargin, kStripWing, 160.0f}; }
	FPanelRect ScorePanelRect() { return FPanelRect{kStripX + kStripWing + kStripGap, kMargin, kStripCentre, 190.0f}; }
	FPanelRect GatesPanelRect() { return FPanelRect{kStripX + kStripWing + kStripGap + kStripCentre + kStripGap, kMargin, kStripWing, 160.0f}; }

	FPanelRect RadarWarningRect(bool /*bHasGates*/)
	{
		const float W = 480.0f;
		return FPanelRect{kDesignWidth - kMargin - W, kMargin, W, 204.0f};
	}

	FPanelRect MiniMapPodRect()
	{
		// 20 px credit line, the 300 px circle, the relay pill over its lower rim (52 px tall, centred on the rim), the 34 px altitude and speed pill: 386 px, ending on kContentBottom.
		constexpr float H = 386.0f;
		return FPanelRect{kDesignWidth - kMargin - kMiniMapDiameter, kContentBottom - H, kMiniMapDiameter, H};
	}

	FPanelRect MarginIndicatorRect()
	{
		const FPanelRect Pod = MiniMapPodRect();
		constexpr float H = 96.0f, Gap = 12.0f;
		return FPanelRect{Pod.X, Pod.Y - Gap - H, Pod.W, H};
	}

	FPanelRect ControlsCardRect(bool bGamepad)
	{
		const float W = bGamepad ? 700.0f : 440.0f, H = bGamepad ? 300.0f : 260.0f;   // keyboard: 5 rows ~254 px tall, ~425 px wide with the caps
		return FPanelRect{kMargin, kContentBottom - H, W, H};
	}

	std::vector<FPanelRect> FlyFixedPanels()
	{
		std::vector<FPanelRect> Out;
		Out.push_back(ClockPanelRect());
		Out.push_back(ScorePanelRect());
		Out.push_back(GatesPanelRect());
		Out.push_back(FPanelRect{kMargin, 470.0f, 240.0f, 62.0f});                   // boost bar (fixed wing; GTUIFlightFx.cpp, unchanged: left column, y 470)
		Out.push_back(MarginIndicatorRect());                                         // radar margin (radar rules only), above the minimap
		Out.push_back(MiniMapPodRect());
		Out.push_back(ControlsCardRect(true));                                        // the larger of the two cards (first 14 s)
		return Out;
	}

	float ScoreDeltaAlpha(double AgeSeconds)
	{
		const float Age = static_cast<float>(AgeSeconds);
		if (!(Age >= 0.0f) || Age >= static_cast<float>(kScoreDeltaSeconds)) { return 0.0f; }
		return Clamp01(Age / 0.12f) * Clamp01((static_cast<float>(kScoreDeltaSeconds) - Age) / 0.4f);
	}

	float ScoreDeltaDrift(double AgeSeconds)
	{
		const float Age = static_cast<float>(std::max(0.0, AgeSeconds));
		if (Age < 0.12f) { return -14.0f * (1.0f - EaseOutCubic(Age / 0.12f)); }
		return 16.0f * Clamp01((Age - 0.12f) / (static_cast<float>(kScoreDeltaSeconds) - 0.12f));
	}

	bool ScoreDeltaIsLoss(const FGTScorePop& Pop) { return Pop.Kind != EGTScorePopKind::GatePass; }

	// BEGIN generated gamepad outline (Tools/gamepad_outline/svg_to_cpp.py from Jake's Xbox controller outline SVG; do not edit by hand)
	// The controller box is 360 x 250.2 card units; origin = the body's top left.
	static const FGamepadPoint kBodyPts[] = {{308.5f, 31.0f}, {301.0f, 24.9f}, {293.1f, 19.9f}, {284.9f, 16.0f}, {276.7f, 13.1f}, {268.6f, 11.0f}, {261.0f, 9.5f}, {253.9f, 8.7f}, {247.6f, 8.2f}, {242.4f, 8.1f}, {238.4f, 8.2f}, {235.8f, 8.3f}, {234.9f, 8.4f}, {180.1f, 6.9f}, {125.1f, 8.4f}, {124.2f, 8.3f}, {121.6f, 8.2f}, {117.6f, 8.1f}, {112.4f, 8.2f}, {106.1f, 8.7f}, {99.0f, 9.5f}, {91.4f, 11.0f}, {83.3f, 13.1f}, {75.1f, 16.0f}, {66.9f, 19.9f}, {59.0f, 24.9f}, {51.5f, 31.0f}, {50.4f, 33.4f}, {47.4f, 40.3f}, {42.9f, 50.9f}, {37.3f, 64.5f}, {30.9f, 80.5f}, {24.3f, 98.2f}, {17.7f, 116.9f}, {11.6f, 135.9f}, {6.4f, 154.6f}, {2.4f, 172.3f}, {0.2f, 188.2f}, {0.0f, 201.7f}, {0.0f, 202.5f}, {0.0f, 204.7f}, {0.3f, 208.1f}, {0.9f, 212.3f}, {2.0f, 217.3f}, {3.8f, 222.6f}, {6.3f, 228.2f}, {9.8f, 233.7f}, {14.3f, 238.9f}, {20.1f, 243.5f}, {27.2f, 247.4f}, {35.9f, 250.2f}, {36.3f, 250.0f}, {37.5f, 249.2f}, {39.5f, 247.8f}, {42.2f, 245.7f}, {45.6f, 242.9f}, {49.7f, 239.2f}, {54.5f, 234.7f}, {59.8f, 229.3f}, {65.7f, 223.0f}, {72.2f, 215.5f}, {79.1f, 207.0f}, {86.6f, 197.3f}, {86.9f, 196.9f}, {87.7f, 195.8f}, {89.2f, 194.2f}, {91.1f, 192.3f}, {93.6f, 190.1f}, {96.6f, 187.7f}, {100.0f, 185.4f}, {103.9f, 183.3f}, {108.2f, 181.5f}, {113.0f, 180.2f}, {118.2f, 179.5f}, {123.7f, 179.5f}, {179.9f, 179.7f}, {236.3f, 179.5f}, {241.8f, 179.5f}, {247.0f, 180.2f}, {251.8f, 181.5f}, {256.1f, 183.3f}, {260.0f, 185.4f}, {263.4f, 187.7f}, {266.4f, 190.1f}, {268.9f, 192.3f}, {270.8f, 194.2f}, {272.3f, 195.8f}, {273.1f, 196.9f}, {273.4f, 197.3f}, {280.9f, 207.0f}, {287.8f, 215.5f}, {294.3f, 223.0f}, {300.2f, 229.3f}, {305.5f, 234.7f}, {310.3f, 239.2f}, {314.4f, 242.9f}, {317.8f, 245.7f}, {320.5f, 247.8f}, {322.5f, 249.2f}, {323.7f, 250.0f}, {324.1f, 250.2f}, {332.8f, 247.4f}, {339.9f, 243.5f}, {345.7f, 238.9f}, {350.2f, 233.7f}, {353.7f, 228.2f}, {356.2f, 222.6f}, {358.0f, 217.3f}, {359.1f, 212.3f}, {359.7f, 208.1f}, {360.0f, 204.7f}, {360.0f, 202.5f}, {360.0f, 201.7f}, {359.8f, 188.2f}, {357.6f, 172.3f}, {353.6f, 154.6f}, {348.4f, 135.9f}, {342.3f, 116.9f}, {335.7f, 98.2f}, {329.1f, 80.5f}, {322.7f, 64.5f}, {317.1f, 50.9f}, {312.6f, 40.3f}, {309.6f, 33.4f}};
	static const FGamepadPoint kShoulderLPts[] = {{53.2f, 29.5f}, {53.3f, 29.1f}, {53.8f, 27.9f}, {54.8f, 26.1f}, {56.1f, 23.7f}, {58.1f, 21.0f}, {60.6f, 18.1f}, {63.9f, 15.0f}, {67.8f, 11.9f}, {72.6f, 8.9f}, {78.3f, 6.1f}, {84.9f, 3.7f}, {92.6f, 1.8f}, {101.3f, 0.6f}, {111.2f, 0.0f}, {111.6f, 0.1f}, {112.0f, 0.1f}, {112.3f, 0.2f}, {112.7f, 0.3f}, {113.2f, 0.4f}, {113.6f, 0.5f}, {114.1f, 0.6f}, {114.5f, 0.7f}, {114.9f, 0.9f}, {115.3f, 1.0f}, {115.7f, 1.2f}, {115.9f, 1.4f}, {116.3f, 1.7f}, {116.7f, 2.1f}, {117.3f, 2.7f}, {118.0f, 3.3f}, {118.7f, 3.9f}, {119.6f, 4.6f}, {120.5f, 5.3f}, {121.5f, 6.0f}, {122.4f, 6.7f}, {123.4f, 7.3f}, {124.4f, 7.8f}, {125.3f, 8.1f}, {126.2f, 8.4f}, {125.6f, 8.3f}, {123.7f, 8.2f}, {120.7f, 8.1f}, {116.8f, 8.0f}, {112.1f, 8.2f}, {106.7f, 8.5f}, {100.6f, 9.2f}, {94.2f, 10.3f}, {87.4f, 11.9f}, {80.4f, 14.0f}, {73.4f, 16.7f}, {66.4f, 20.2f}, {59.7f, 24.4f}};
	static const FGamepadPoint kShoulderRPts[] = {{306.6f, 29.5f}, {306.5f, 29.1f}, {306.0f, 27.9f}, {305.1f, 26.1f}, {303.7f, 23.7f}, {301.8f, 21.0f}, {299.2f, 18.1f}, {296.0f, 15.0f}, {292.0f, 11.9f}, {287.2f, 8.9f}, {281.5f, 6.1f}, {274.9f, 3.7f}, {267.2f, 1.8f}, {258.5f, 0.6f}, {248.6f, 0.0f}, {248.2f, 0.1f}, {247.9f, 0.1f}, {247.5f, 0.2f}, {247.1f, 0.3f}, {246.7f, 0.4f}, {246.2f, 0.5f}, {245.8f, 0.6f}, {245.3f, 0.7f}, {244.9f, 0.9f}, {244.5f, 1.0f}, {244.2f, 1.2f}, {243.9f, 1.4f}, {243.5f, 1.7f}, {243.1f, 2.1f}, {242.5f, 2.7f}, {241.9f, 3.3f}, {241.1f, 3.9f}, {240.2f, 4.6f}, {239.3f, 5.3f}, {238.4f, 6.0f}, {237.4f, 6.7f}, {236.4f, 7.3f}, {235.4f, 7.8f}, {234.5f, 8.1f}, {233.6f, 8.4f}, {234.3f, 8.3f}, {236.1f, 8.2f}, {239.1f, 8.1f}, {243.0f, 8.0f}, {247.7f, 8.2f}, {253.2f, 8.5f}, {259.2f, 9.2f}, {265.7f, 10.3f}, {272.4f, 11.9f}, {279.4f, 14.0f}, {286.4f, 16.7f}, {293.4f, 20.2f}, {300.2f, 24.4f}};
	static const FGamepadPoint kDpadCrossPts[] = {{157.4f, 119.6f}, {157.1f, 119.2f}, {156.8f, 118.9f}, {156.3f, 118.5f}, {155.6f, 118.1f}, {154.7f, 118.0f}, {141.1f, 118.0f}, {141.1f, 104.4f}, {140.9f, 103.4f}, {140.6f, 102.7f}, {140.2f, 102.2f}, {139.8f, 101.9f}, {139.5f, 101.7f}, {138.3f, 101.3f}, {136.7f, 101.1f}, {135.0f, 100.9f}, {133.3f, 100.8f}, {132.1f, 100.8f}, {131.7f, 100.8f}, {131.2f, 100.8f}, {129.9f, 100.8f}, {128.1f, 100.9f}, {126.3f, 101.1f}, {124.6f, 101.3f}, {123.5f, 101.7f}, {123.1f, 101.9f}, {122.7f, 102.2f}, {122.3f, 102.7f}, {122.0f, 103.4f}, {121.8f, 104.4f}, {121.8f, 118.0f}, {108.2f, 118.0f}, {107.3f, 118.1f}, {106.6f, 118.5f}, {106.1f, 118.9f}, {105.8f, 119.2f}, {105.6f, 119.5f}, {105.2f, 120.7f}, {104.9f, 122.3f}, {104.8f, 124.1f}, {104.7f, 125.7f}, {104.7f, 126.9f}, {104.7f, 127.4f}, {104.7f, 127.9f}, {104.7f, 129.2f}, {104.8f, 130.9f}, {104.9f, 132.8f}, {105.2f, 134.4f}, {105.5f, 135.5f}, {105.8f, 135.9f}, {106.1f, 136.3f}, {106.6f, 136.7f}, {107.3f, 137.0f}, {108.2f, 137.2f}, {121.8f, 137.2f}, {121.8f, 150.8f}, {122.0f, 151.7f}, {122.3f, 152.4f}, {122.7f, 152.9f}, {123.1f, 153.3f}, {123.4f, 153.5f}, {124.6f, 153.9f}, {126.2f, 154.1f}, {127.9f, 154.3f}, {129.6f, 154.3f}, {130.8f, 154.4f}, {131.3f, 154.4f}, {131.8f, 154.4f}, {133.0f, 154.3f}, {134.8f, 154.3f}, {136.6f, 154.1f}, {138.3f, 153.9f}, {139.4f, 153.5f}, {139.8f, 153.3f}, {140.2f, 152.9f}, {140.6f, 152.4f}, {140.9f, 151.7f}, {141.1f, 150.8f}, {141.1f, 137.2f}, {154.7f, 137.2f}, {155.6f, 137.0f}, {156.3f, 136.7f}, {156.8f, 136.3f}, {157.1f, 135.9f}, {157.3f, 135.7f}, {157.7f, 134.5f}, {158.0f, 132.9f}, {158.1f, 131.1f}, {158.2f, 129.5f}, {158.2f, 128.3f}, {158.2f, 127.8f}, {158.2f, 127.3f}, {158.2f, 126.0f}, {158.1f, 124.3f}, {158.0f, 122.4f}, {157.7f, 120.8f}};
	static const FGamepadPoint kSharePts[] = {{174.8f, 93.6f}, {173.5f, 93.5f}, {172.2f, 92.9f}, {171.2f, 92.1f}, {170.3f, 91.0f}, {169.8f, 89.8f}, {169.6f, 88.4f}, {169.8f, 87.1f}, {170.3f, 85.8f}, {171.2f, 84.7f}, {172.2f, 83.9f}, {173.5f, 83.4f}, {174.8f, 83.2f}, {184.3f, 83.2f}, {185.7f, 83.4f}, {186.9f, 83.9f}, {188.0f, 84.7f}, {188.8f, 85.8f}, {189.4f, 87.1f}, {189.5f, 88.4f}, {189.4f, 89.8f}, {188.8f, 91.0f}, {188.0f, 92.1f}, {186.9f, 92.9f}, {185.7f, 93.5f}, {184.3f, 93.6f}};
	static const struct { const char* Role; float X, Y, R; } kPadCircles[] = {
		{"X", 248.6f, 68.6f, 12.1f},
		{"B", 296.7f, 68.7f, 12.1f},
		{"A", 272.6f, 92.7f, 12.1f},
		{"Y", 272.6f, 44.6f, 12.1f},
		{"RS", 227.6f, 123.7f, 13.4f},
		{"RS_OUTER", 227.6f, 123.7f, 19.9f},
		{"DPAD", 131.4f, 127.5f, 29.3f},
		{"LS", 86.5f, 69.8f, 13.4f},
		{"VIEW", 153.5f, 68.2f, 8.4f},
		{"MENU", 206.1f, 68.2f, 8.4f},
		{"LS_OUTER", 86.5f, 69.8f, 19.9f},
		{"XBOX", 180.0f, 32.3f, 13.8f},
	};
	static const float kPadBoxHeight = 250.2f;
	// anchors: LT (73.5, 8.5); LB (107.0, 8.5); RT (286.5, 8.5); RB (253.0, 8.5); LS (86.5, 69.8); RS (227.6, 123.7); Y (272.6, 44.6)
	// END generated gamepad outline

	std::vector<FGamepadPoint> GamepadOutline() { return std::vector<FGamepadPoint>(std::begin(kBodyPts), std::end(kBodyPts)); }

	std::vector<FGamepadShape> GamepadShapes()
	{
		auto Make = [](const char* Role, const FGamepadPoint* Pts, size_t Count)
		{
			FGamepadShape Shape;
			Shape.Role = Role;
			Shape.Points.assign(Pts, Pts + Count);
			return Shape;
		};
		std::vector<FGamepadShape> Out;
		Out.push_back(Make("BODY", kBodyPts, std::size(kBodyPts)));
		Out.push_back(Make("SHOULDER_L", kShoulderLPts, std::size(kShoulderLPts)));
		Out.push_back(Make("SHOULDER_R", kShoulderRPts, std::size(kShoulderRPts)));
		Out.push_back(Make("DPAD_CROSS", kDpadCrossPts, std::size(kDpadCrossPts)));
		Out.push_back(Make("SHARE", kSharePts, std::size(kSharePts)));
		return Out;
	}

	std::vector<FGamepadCircle> GamepadCircles()
	{
		std::vector<FGamepadCircle> Out;
		for (const auto& C : kPadCircles)
		{
			FGamepadCircle Circle;
			Circle.Role = C.Role; Circle.X = C.X; Circle.Y = C.Y; Circle.R = C.R;
			Out.push_back(Circle);
		}
		return Out;
	}

	float GamepadBoxHeight() { return kPadBoxHeight; }

	std::vector<FGamepadCallout> GamepadCallouts(EGTAircraftId Aircraft)
	{
		// The same five actions as FlyPrompts, cut to one word each (Jake: minimal text). Every physical control that does something gets its own word, so the two bumpers
		// each say theirs. Multirotor: LS moves and strafes, RS turns, RT climbs, LT descends, the bumpers glance, Y changes the view. Fixed wing: LS steers and pitches,
		// RS looks, the bumpers are rudder, RT boosts, LT brakes, Y changes the view. Anchors are on the real outline (the trigger on the upper edge of the shoulder bump,
		// the bumper on its lower edge, nearer the middle); the label rows are 36 px apart, in the order of the anchors from the top, so no two leader lines cross.
		const bool bMulti = IsMultirotor(Aircraft);
		auto Make = [](const char* Control, bool bLeft, float LabelY, float AnchorX, float AnchorY, const char* Word)
		{
			FGamepadCallout C;
			C.Control = Control; C.bLeft = bLeft; C.LabelY = LabelY; C.Anchor = FGamepadPoint{AnchorX, AnchorY}; C.Label = Word;
			return C;
		};
		std::vector<FGamepadCallout> Out;
		Out.push_back(Make("LT", true, 20.0f, 73.5f, 8.5f, bMulti ? "DOWN" : "BRAKE"));
		Out.push_back(Make("LB", true, 56.0f, 107.0f, 8.5f, bMulti ? "LOOK" : "RUDDER"));
		Out.push_back(Make("LS", true, 92.0f, 86.5f, 69.8f, bMulti ? "MOVE" : "STEER"));
		Out.push_back(Make("RT", false, 20.0f, 286.5f, 8.5f, bMulti ? "UP" : "BOOST"));
		Out.push_back(Make("RB", false, 56.0f, 253.0f, 8.5f, bMulti ? "LOOK" : "RUDDER"));
		Out.push_back(Make("Y", false, 92.0f, 272.6f, 44.6f, "CAMERA"));
		if (GTGetAircraftSpec(Aircraft).HasMultirotorBoost()) { Out.push_back(Make("X", false, 140.0f, 248.6f, 68.6f, "BOOST")); }
		Out.push_back(Make("RS", false, 190.0f, 227.6f, 123.7f, bMulti ? "TURN" : "LOOK"));
		return Out;
	}

	bool ClipSegmentToCircle(float Ax, float Ay, float Bx, float By, float Cx, float Cy, float Radius, float& T0, float& T1)
	{
		// |A + T (B - A) - C|^2 = R^2 is a quadratic in T; the inside part is between its roots, limited to 0..1.
		const float Dx = Bx - Ax, Dy = By - Ay, Fx = Ax - Cx, Fy = Ay - Cy;
		const float A = Dx * Dx + Dy * Dy;
		const float C = Fx * Fx + Fy * Fy - Radius * Radius;
		if (A < 1.e-9f)
		{
			T0 = 0.0f; T1 = 1.0f;
			return C <= 0.0f;
		}
		const float B = 2.0f * (Fx * Dx + Fy * Dy);
		const float Disc = B * B - 4.0f * A * C;
		if (Disc < 0.0f) { return false; }
		const float Root = std::sqrt(Disc);
		const float Lo = (-B - Root) / (2.0f * A), Hi = (-B + Root) / (2.0f * A);
		T0 = std::max(0.0f, Lo);
		T1 = std::min(1.0f, Hi);
		return T0 < T1 || (T0 == T1 && C <= 0.0f);
	}

	std::vector<GTCue::EPip> GatePipStates(const FGTLiveFlight& L)
	{
		if (!L.bGates || L.GatesTotal <= 0) { return std::vector<GTCue::EPip>(); }
		std::vector<uint8_t> States = L.GateStates;
		if (static_cast<int>(States.size()) != L.GatesTotal)
		{
			// The snapshot has only counts (an older source): passed first, then the rest open. Never more passed pips than the count says.
			States.assign(static_cast<size_t>(L.GatesTotal), GTCue::kGateOpen);
			for (int I = 0; I < L.GatesPassed && I < L.GatesTotal; ++I) { States[static_cast<size_t>(I)] = GTCue::kGatePassed; }
		}
		return GTCue::GatePips(States);
	}

	std::string NextGateText(const FGTLiveFlight& L)
	{
		if (!L.bGates || L.GatesTotal <= 0 || !(L.NextGateDistanceM > 0.0)) { return std::string(); }
		return "NEXT " + GTUIUpper(FormatDistance(L.NextGateDistanceM));
	}

	int GateStreakTier(const FGTLiveFlight& L) { return L.bGates ? GTCue::StreakTier(L.GateStreak) : 0; }

	std::string GateFlashText(const FGTLiveFlight& L, double FlashSeconds)
	{
		if (!L.bGates || L.LastGateEvent == 0 || !(L.LastGateEventAgeSeconds <= FlashSeconds)) { return std::string(); }
		if (L.LastGateEvent < 0) { return "MISSED"; }
		return (L.bLastGateBullseye ? std::string("BULLSEYE ") : std::string()) + "+" + FormatCount(L.LastGatePoints);
	}

	// ---- the live score, the combo and the score pops (2026-12-02) ----------------------------------------------------------------

	std::string LiveScoreText(int Points) { return FormatCount(std::max(0, Points)); }

	std::string MultiplierText(double Multiplier)
	{
		if (!GTUIFinite(Multiplier) || Multiplier < 1.0) { Multiplier = 1.0; }
		if (std::fabs(Multiplier - std::round(Multiplier)) < 0.05) { return "X" + std::to_string(static_cast<int>(std::lround(Multiplier))); }
		return "X" + GTUIPrintf1("%.1f", Multiplier);
	}

	std::string ComboText(const FGTLiveFlight& L)
	{
		if (!L.bGates || L.GateStreak < 1) { return std::string(); }
		return "COMBO " + MultiplierText(L.GateMultiplier);
	}

	std::string ComboStreakText(const FGTLiveFlight& L)
	{
		if (!L.bGates || L.GateStreak < 1) { return std::string(); }
		return std::to_string(L.GateStreak) + " IN A ROW";
	}

	std::string CloseHiddenText(const FGTLiveFlight& L)
	{
		if (!L.bCloseHiddenNow || !GTRadarRules()) { return std::string(); }
		return "CLOSE +" + FormatCount(static_cast<int64_t>(std::lround(100.0 * std::max(1.0, L.CloseHiddenMultiplier)))) + "/S";
	}

	std::string SeenPenaltyText(const FGTLiveFlight& L)
	{
		if (!L.bClockRunning || L.bCrashed || !L.bFloorKnown || !L.bSeen || !GTRadarRules()) { return std::string(); }
		return "SEEN -" + FormatCount(GTScoringConstants::ExposurePenaltyPerSecond) + "/S";
	}

	FScorePopText ScorePopText(const FGTScorePop& Pop)
	{
		const std::string Dot = " \xC2\xB7 ";
		FScorePopText T;
		switch (Pop.Kind)
		{
		case EGTScorePopKind::GatePass:
			T.Title = "+" + FormatCount(Pop.Points);
			T.Sub = Pop.bBullseye ? "BULLSEYE" : "GATE";
			T.Sub += Dot + "COMBO " + MultiplierText(Pop.NextMultiplier);
			T.Sub += Pop.Streak >= 2 ? Dot + std::to_string(Pop.Streak) + " IN A ROW" : std::string(" NEXT");
			break;
		case EGTScorePopKind::GateMiss:
			T.Title = "GATE MISSED";
			T.Sub = Pop.Streak >= 1 ? "COMBO " + MultiplierText(Pop.Multiplier) + " LOST" : std::string("NO POINTS");
			break;
		case EGTScorePopKind::ComboLost:
			T.Title = "COMBO LOST";
			T.Sub = std::string(Pop.bBySeen ? "SEEN BY RADAR" : "STREAK ENDED") + Dot + MultiplierText(Pop.Multiplier) + " LOST";
			break;
		}
		return T;
	}

	float ScorePopScale(double AgeSeconds)
	{
		const float Age = static_cast<float>(std::max(0.0, AgeSeconds));
		if (Age < 0.16f) { return 0.55f + 0.65f * EaseOutCubic(Age / 0.16f); }
		if (Age < 0.30f) { return 1.2f - 0.2f * SmoothStep((Age - 0.16f) / 0.14f); }
		return 1.0f;
	}

	float ScorePopAlpha(const FGTScorePop& Pop)
	{
		const float Age = static_cast<float>(std::max(0.0, Pop.AgeSeconds));
		const float Life = static_cast<float>(FGTScoreFeed::Lifetime(Pop.Kind));
		return Clamp01(Age / 0.06f) * Clamp01((Life - Age) / 0.45f);
	}

	std::string AcquirePopText(int Points) { return Points > 0 ? "+" + FormatCount(Points) + " FAST" : std::string(); }

	std::string AcquireMissedText(int BonusPoints)
	{
		return BonusPoints > 0 ? FormatCount(BonusPoints) + " BONUS NOT EARNED" : std::string();
	}

	int AcquireCountUp(int Target, double AgeSeconds, double DurationSeconds)
	{
		if (Target <= 0 || !(AgeSeconds > 0.0)) { return 0; }
		if (!(DurationSeconds > 0.0) || AgeSeconds >= DurationSeconds) { return Target; }
		const double T = AgeSeconds / DurationSeconds;
		const double Eased = 1.0 - (1.0 - T) * (1.0 - T) * (1.0 - T);
		return static_cast<int>(std::lround(static_cast<double>(Target) * Eased));
	}

}
