#include "UI/GTUILogic.h"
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
		case EGTAircraftId::Moth: return 40.0;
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
		return Aircraft == EGTAircraftId::Lantern || Aircraft == EGTAircraftId::Moth;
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

	std::vector<FPrompt> FlyPrompts(EGTAircraftId Aircraft, const std::vector<std::string>& LiveLabels)
	{
		(void)LiveLabels;
		// [Gemini GEM-UI] Synced to new Ace Combat / Xbox control scheme (LS flies/moves, RS looks/turns, LB/RB rudder or glance, RT/LT boost/brake or up/down).
		if (IsMultirotor(Aircraft))
		{
			return {
				{ "LS", "WASD", "Move & strafe", "WASD or arrows" },
				{ "RS", "Q E", "Turn & look", "Q E turn", "Turn" },
				{ "RT LT", "SPACE CTRL", "Up & down", "Space up, Ctrl down" },
				{ "LB RB", "IJKL", "Glance", "I J K L look", "Look" },
				{ "Y", "V", "Camera view", "V key" }
			};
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
		Out.push_back({bComplete ? "RELAY" : "RELAY NOT REACHED", SignedPoints(D.CompletionPoints), false});
		// [Gemini GEM-UI] Include Acquisition points cell when attempted so displayed score cells sum accurately to ScorePoints.
		// 2026-12-02 (Jake): the bonus is the highlighted row on a full success (a gold band in the Debrief). The label stays "ACQUISITION" so the cell fits its half column at 22 px.
		if (D.bAcquisitionAttempted)
		{
			FScoreCell Cell{"ACQUISITION", SignedPoints(D.AcquisitionPoints), false};
			Cell.bHighlight = D.bAcquisitionSuccess;
			Out.push_back(Cell);
		}
		if (D.bGates) { Out.push_back({"GATES " + std::to_string(D.GatesPassed) + "/" + std::to_string(D.GatesTotal), SignedPoints(D.LinePoints), false}); }
		if (GTRadarRules()) { Out.push_back({"CLOSE " + GTUIPrintf1("%.1f", D.ScoreCloseHiddenSeconds) + " S", SignedPoints(D.CloseHiddenPoints), false}); }
		Out.push_back({"TIME " + FormatClock(D.FlightSeconds), SignedPoints(D.TimePoints), false});
		const int Seen = D.HiddenBonusPoints - D.ExposurePenaltyPoints;
		if (GTRadarRules()) Out.push_back({"SEEN " + GTUIPrintf1("%.1f", D.ExposureSeconds) + " S", SignedPoints(Seen), Seen < 0});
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

	FPanelRect GatesPanelRect() { return FPanelRect{kDesignWidth - kMargin - 300.0f, kMargin, 300.0f, 200.0f}; }

	FPanelRect ScorePanelRect()
	{
		const float X = kMargin + 310.0f + 24.0f;               // right of the objective panel (310 wide)
		const float ClockX = 0.5f * (kDesignWidth - 430.0f);    // the clock panel (430 wide, centred)
		return FPanelRect{X, kMargin, ClockX - 24.0f - X, 200.0f};
	}

	FPanelRect RadarWarningRect(bool bHasGates)
	{
		const float W = 480.0f;
		return FPanelRect{kDesignWidth - kMargin - W, kMargin + (bHasGates ? GatesPanelRect().H + 24.0f : 0.0f), W, 204.0f};
	}

	FPanelRect MarginIndicatorRect()
	{
		constexpr float MapW = 460.0f, MapH = 260.0f, Gap = 10.0f, H = 84.0f;
		return FPanelRect{kDesignWidth - kMargin - MapW, kContentBottom - MapH - Gap - H, MapW, H};
	}

	std::vector<FPanelRect> FlyFixedPanels()
	{
		// [Gemini GEM-UI] Collision-free left-column HUD stack: Alt AGL (240..388), Speed (398..460), Boost (470..532) clear of prompts (650+) & NextGateMarker (430+).
		std::vector<FPanelRect> Out;
		Out.push_back(FPanelRect{kMargin, kMargin, 310.0f, 164.0f});                                                  // objective
		Out.push_back(FPanelRect{0.5f * (kDesignWidth - 430.0f), kMargin, 430.0f, 168.0f});                           // clock
		Out.push_back(ScorePanelRect());                                                                              // live score (between the objective and the clock)
		Out.push_back(FPanelRect{kMargin, 240.0f, 240.0f, 148.0f});                                                   // height above ground (Alt AGL)
		Out.push_back(FPanelRect{kMargin, 398.0f, 240.0f, 62.0f});                                                    // speed readout
		Out.push_back(FPanelRect{kMargin, 470.0f, 240.0f, 62.0f});                                                    // boost bar
		Out.push_back(MarginIndicatorRect());                                                                         // margin indicator (above the mini-map)
		Out.push_back(FPanelRect{kDesignWidth - kMargin - 460.0f, kContentBottom - 260.0f, 460.0f, 260.0f});          // mini-map (460 x 260, map pass 2026-11-12)
		Out.push_back(FPanelRect{kMargin, kContentBottom - 260.0f, 440.0f, 260.0f});                                  // controls card (first 14 s; 5 rows ~254 px tall, ~425 px wide with keyboard caps)
		return Out;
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

	bool FinaleStandby(const FGTLiveFlight& L)
	{
		return GTCue::AcquireStandby(L.bGates, L.GatesTotal, L.NextGateIndex, L.DistanceToGoalM, L.bClockRunning, L.bCrashed);
	}

	std::string AcquireBonusText(int BonusPoints)
	{
		return BonusPoints > 0 ? "BONUS +" + FormatCount(BonusPoints) : std::string();   // short: the Objective label has about 262 px (flown 2026-12-02: the long form was clipped)
	}

	std::string StandbyRadioLine() { return "Approaching target. Stand by to acquire."; }

	float StandbyRadioAlpha(float S)
	{
		if (!(S > 0.0f) || S >= 6.0f) { return 0.0f; }
		if (S < 0.3f) { return S / 0.3f; }
		if (S <= 5.0f) { return 1.0f; }
		return 6.0f - S;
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
