#include "UI/GTUIGallerySamples.h"

#include <cmath>
#include <utility>

namespace GTUI
{
	namespace
	{
		FGTAircraftChoice GTUIChoice(EGTAircraftId Id, const char* Name, const char* ClassText, const char* Handling, const char* Terrain, double LengthM, double Par,
			float Control, float Speed, bool bHover, const char* Place = "")
		{
			FGTAircraftChoice C;
			C.PlaceName = Place;
			C.Id = Id;
			C.Name = Name;
			C.ClassText = ClassText;
			C.HandlingText = Handling;
			C.TerrainText = Terrain;
			C.MissionLengthM = LengthM;
			C.ParSeconds = Par;
			C.ControlBar = Control;
			C.SpeedBar = Speed;
			C.bHoversAndStrafes = bHover;
			C.bFinished = true;
			C.bTerrainReady = true;
			C.bFacilitiesReady = true;
			C.bRelayReady = true;
			C.bVectorLayersReady = false;   // none exist yet: the chip must not appear
			return C;
		}

		std::vector<FGTAircraftChoice> GTUIThreeAircraft(int Selected, bool bDefaultFlag)
		{
			std::vector<FGTAircraftChoice> V;
			// Bar values and handling sentences are the ones gt-flow's director produces (Flow/GTFlowDirector.cpp): Agility is how nimble the aircraft
		// feels, Speed is log(1 + max speed) / log(216). Neither ranks the aircraft as easy or hard.
		V.push_back(GTUIChoice(EGTAircraftId::Lantern, "LANTERN", "SURVEY HEX / 6 KG", "Hovers and strafes. Turns on the spot.",
			"slot canyon (Cesium World Terrain)", 605.0, 50.0, 0.85f, 0.50f, true, "Zion canyon country"));
		V.push_back(GTUIChoice(EGTAircraftId::Petrel, "PETREL", "SURVEY WING", "Banks to turn. Never hovers.",
			"river gorge (Cesium World Terrain)", 1250.0, 50.0, 0.55f, 0.68f, false, "Hells Canyon, Snake River"));
		V.push_back(GTUIChoice(EGTAircraftId::Halcyon, "HALCYON", "JET UAS", "Banks to turn. Never hovers.", "alpine valley, bends wider than about 500 m", 8200.0, 50.0, 0.80f, 1.00f, false, "Alpine valley"));
			V[2].bFinished = false;   // HALCYON is a stretch aircraft that is not built yet: it is in the data but never offered or drawn
			V[1].bIsDefault = bDefaultFlag;
			for (size_t I = 0; I < V.size(); ++I) { V[I].bSelected = static_cast<int>(I) == Selected; }
			return V;
		}

		/** A gently winding fictional route inside a 2.4 km box (local metres, x east, y north). */
		std::vector<FGTMapPoint> GTUIRoute()
		{
			std::vector<FGTMapPoint> R;
			for (int I = 0; I <= 24; ++I)
			{
				const double T = static_cast<double>(I) / 24.0;
				FGTMapPoint P;
				P.EastM = -1000.0 + 2000.0 * T;
				P.NorthM = -250.0 + 520.0 * T + 260.0 * std::sin(T * 6.2831853 * 1.15);
				R.push_back(P);
			}
			return R;
		}

		FGTMissionBrief GTUIBrief(const char* Aircraft, double LengthM, double Par)
		{
			FGTMissionBrief B;
			B.bValid = true;
			B.MissionId = "sample_mission";
			B.MissionName = "Relay recon";
			B.Label = "Sample mission.";
			B.ObjectiveText = "Reach the relay and scan the site.";
			B.AircraftName = Aircraft;
			B.bSynthetic = true;
			B.RouteLengthM = LengthM;
			B.ParSeconds = Par;
			B.RadarMaxRangeM = 12000.0;
			B.bHasRadar = true;
			B.Radar = { 150.0, 780.0 };
			B.Route = GTUIRoute();
			B.Start = B.Route.front();
			B.Goal = B.Route.back();
			B.Relay = B.Route.back();
			for (int I = 4; I <= 20; I += 4) { B.Gates.push_back(B.Route[I]); }   // five gates along the line, numbered on the Brief map
			B.MapMinEastM = -1200.0; B.MapMaxEastM = 1200.0; B.MapMinNorthM = -700.0; B.MapMaxNorthM = 1000.0;
			auto Add = [&B](const char* Name, EGTStructureCategory Cat, double H, double E, double N, double Margin, const char* Note)
			{
				FGTStructureInfo S;
				S.Name = Name; S.Category = Cat; S.HeightM = H; S.EastM = E; S.NorthM = N;
				S.HiddenMarginM = Margin; S.bFloorKnown = true; S.bSeen = Margin < 0.0; S.Note = Note;
				B.Structures.push_back(S);
			};
			// Close together on purpose, so the label placement has real collisions to resolve.
			Add("Relay mast", EGTStructureCategory::Comms, 26.0, 1000.0, 270.0, 31.0, "Solar + battery");
			Add("Generator", EGTStructureCategory::Power, 4.0, 1012.0, 262.0, 44.0, "Diesel");
			Add("Store", EGTStructureCategory::Storage, 5.0, 985.0, 276.0, -6.0, "");
			Add("Equipment shed", EGTStructureCategory::Shelter, 3.5, 1004.0, 252.0, 52.0, "");
			B.AutoLaunchSecondsRemaining = 8.0;
			return B;
		}

		FGTFlowSnapshot GTUIBase(EGTFlowState State, double Seconds, double Limit)
		{
			FGTFlowSnapshot S;
			S.State = State;
			S.StateSeconds = Seconds;
			S.StateLimitSeconds = Limit;
			S.StateSecondsRemaining = Limit > 0.0 ? Limit - Seconds : 0.0;
			S.StateSerial = 1;
			S.Aircraft = GTUIThreeAircraft(1, true);
			S.SelectedIndex = 1;
			S.SessionId = "sample-session";
			S.ShortCode = "K7Q2-X9";
			return S;
		}

		FGTFlowSnapshot GTUIFly(EGTAircraftId Id, bool bSeen)
		{
			const char* Name = GTAircraftName(Id);
			FGTFlowSnapshot S = GTUIBase(EGTFlowState::Fly, 31.4, 47.0);
			S.Mission = GTUIBrief(Name, 1500.0, 50.0);
			S.SelectedIndex = Id == EGTAircraftId::Lantern ? 0 : (Id == EGTAircraftId::Halcyon ? 2 : 1);
			for (size_t I = 0; I < S.Aircraft.size(); ++I) { S.Aircraft[I].bSelected = static_cast<int>(I) == S.SelectedIndex; }
			FGTLiveFlight& L = S.Live;
			L.ClockSeconds = bSeen ? 45.2 : 31.4;
			L.bClockRunning = true;
			L.ParSeconds = 50.0;
			L.SpeedMps = Id == EGTAircraftId::Lantern ? 12.0 : (Id == EGTAircraftId::Halcyon ? 168.0 : 26.0);
			L.bAglKnown = true;
			L.AglM = bSeen ? 118.0 : 42.0;
			L.AltitudeM = 230.0;
			L.bFloorKnown = true;
			L.bSeen = bSeen;
			const double Scale = Id == EGTAircraftId::Lantern ? 0.4 : (Id == EGTAircraftId::Halcyon ? 3.0 : 1.0);
			L.HiddenMarginM = (bSeen ? -12.0 : 38.0) * Scale;
			L.ExposureSeconds = bSeen ? 1.8 : 0.0;
			L.LockSeconds = 3.0;
			L.LockTimerSeconds = bSeen ? 1.8 : 0.0;
			L.LockFraction = bSeen ? 0.6 : 0.0;
			L.DistanceToGoalM = bSeen ? 400.0 : 2700.0;
			L.bAssistOn = true;
			const size_t K = bSeen ? 20 : 12;
			L.Position = S.Mission.Route[K];
			L.HeadingDegrees = 70.0;
			return S;
		}

		FGTFlowSnapshot GTUIDebrief(bool bComplete)
		{
			FGTFlowSnapshot S = GTUIBase(EGTFlowState::Debrief, 6.0, 20.0);
			S.Mission = GTUIBrief("PETREL", 1500.0, 50.0);
			FGTDebriefData& D = S.Debrief;
			D.bValid = true;
			D.Outcome = bComplete ? EGTRunOutcome::Complete : EGTRunOutcome::Locked;
			D.FlightSeconds = bComplete ? 47.0 : 21.6;
			D.ParSeconds = 50.0;
			D.ExposureSeconds = bComplete ? 1.8 : 3.0;
			D.HiddenSeconds = D.FlightSeconds - D.ExposureSeconds;
			D.bHasClosestCall = true;
			D.ClosestCallM = 4.0;
			D.ClosestCallTimeSeconds = 22.0;
			D.SeenSegmentCount = 1;
			D.DistanceFlownM = bComplete ? 1510.0 : 700.0;
			D.bRankKnown = bComplete;
			D.Rank = 2;
			const size_t Count = 160;
			const double Total = D.FlightSeconds;
			const size_t RouteEnd = bComplete ? S.Mission.Route.size() - 1 : 14;
			for (size_t I = 0; I < Count; ++I)
			{
				const double T = static_cast<double>(I) / static_cast<double>(Count - 1);
				const double F = T * static_cast<double>(RouteEnd);
				const size_t A = static_cast<size_t>(F);
				const size_t B = A + 1 <= RouteEnd ? A + 1 : A;
				const double U = F - static_cast<double>(A);
				FGTTrackPoint P;
				P.TimeSeconds = T * Total;
				P.EastM = S.Mission.Route[A].EastM * (1.0 - U) + S.Mission.Route[B].EastM * U;
				P.NorthM = S.Mission.Route[A].NorthM * (1.0 - U) + S.Mission.Route[B].NorthM * U;
				P.AltitudeM = 150.0;
				P.bSeen = bComplete ? (P.TimeSeconds >= 0.52 * Total && P.TimeSeconds <= 0.52 * Total + 1.8) : (T > 0.86);
				D.Track.push_back(P);
			}
			if (bComplete) { D.SeenSegments.push_back({ 0.52 * Total, 0.52 * Total + 1.8 }); }
			else { D.SeenSegments.push_back({ 0.86 * Total, Total }); }
			D.FacilitiesHidden = 3;
			D.FacilitiesSeen = 1;
			D.ReplayTimeSeconds = 0.62 * Total;
			D.ReplayRate = 2;
			D.bReplayPlaying = true;
			D.Initials[0] = 'J'; D.Initials[1] = 'R'; D.Initials[2] = 'S'; D.Initials[3] = 0;
			D.InitialsCursor = 1;
			return S;
		}

		FGTCapabilityEntry GTUICap(const char* Id, const char* Name, const char* Sentence, const char* Detail, bool bRendered, bool bPreview, double First, double Last)
		{
			FGTCapabilityEntry E;
			E.Id = Id; E.Name = Name; E.Sentence = Sentence; E.Detail = Detail;
			E.bRendered = bRendered; E.bTechnologyPreview = bPreview; E.FirstSeenSeconds = First; E.LastSeenSeconds = Last;
			return E;
		}
	}

	std::vector<FGalleryFrame> BuildGalleryFrames()
	{
		std::vector<FGalleryFrame> Frames;
		auto Push = [&Frames](const char* Name, FGTFlowSnapshot Snapshot, float Settle = 1.6f)
		{
			FGalleryFrame F;
			F.Name = Name;
			F.Snapshot = std::move(Snapshot);
			F.Extras.GalleryTag = Name;
			F.SettleSeconds = Settle;
			Frames.push_back(std::move(F));
		};

		// 00 colour swatches: the only frame that is not a screen.
		{
			FGalleryFrame F;
			F.Name = "00_swatches";
			F.Extras.bGallerySwatches = true;
			F.Extras.GalleryTag = F.Name;
			F.SettleSeconds = 0.8f;
			Frames.push_back(std::move(F));
		}

		// 01 Wall, with sample leaderboard rows so the panel can be judged (the game shows real rows or nothing).
		{
			FGTFlowSnapshot S = GTUIBase(EGTFlowState::Wall, 2.0, 0.0);
			S.Aircraft.clear();
			FGalleryFrame F;
			F.Name = "01_wall";
			F.Snapshot = S;
			F.Extras.LeaderPages = {
				{ "All Time Top 10, New York City, Easy", { { EGTAircraftId::Lantern, "KDM", 49.6, 0.0, 31250 }, { EGTAircraftId::Lantern, "LMH", 46.1, 0.9, 28900 } } },
				{ "All Time Top 10, New York City, Easy", { { EGTAircraftId::Lantern, "KDM", 49.6, 0.0, 31250 } } } };
			F.Extras.GalleryTag = F.Name;
			Frames.push_back(std::move(F));
		}
		// 02 Choose: default selected with the countdown running, then LANTERN chosen (no countdown).
		{
			FGTFlowSnapshot S = GTUIBase(EGTFlowState::Choose, 2.0, 7.0);
			S.AutoPickSecondsRemaining = 4.0;
			S.ChooseStartSecondsRemaining = 4.0;
			Push("02_choose_default", S);
			FGTFlowSnapshot L = GTUIBase(EGTFlowState::Choose, 3.2, 7.0);
			L.Aircraft = GTUIThreeAircraft(0, true);
			L.SelectedIndex = 0;
			L.AutoPickSecondsRemaining = -1.0;
			L.ChooseStartSecondsRemaining = 5.0;   // touched: the timed start still counts down (refills on every list move)
			L.ChooseStartTotalSeconds = 8.0;
			Push("02_choose_lantern", L);
			// HALCYON is not finished (its retune is pending): it is in the data but must not be listed, and the two cards reflow.
			FGTFlowSnapshot Two = GTUIBase(EGTFlowState::Choose, 2.0, 7.0);
			Two.Aircraft[2].bFinished = false;   // (already so in every frame now; kept to say what this frame is about)
			Two.AutoPickSecondsRemaining = 4.0;
			Two.ChooseStartSecondsRemaining = 4.0;
			Push("02_choose_two_finished", Two);
		}
		// 03 Drop: mid-way, with a sample camera altitude and tile count (the game shows only real numbers).
		{
			FGalleryFrame F;
			F.Name = "03_drop";
			F.Snapshot = GTUIBase(EGTFlowState::Drop, 5.6, 8.0);
			F.Snapshot.Mission = GTUIBrief("PETREL", 1500.0, 50.0);
			F.Snapshot.TilesLoadedPeak = 14880;
			F.Extras.bHasDropCamera = true;
			F.Extras.DropCameraAltitudeM = 118000.0;
			F.Extras.GalleryTag = F.Name;
			Frames.push_back(std::move(F));
		}
		// 04 Brief.
		{
			FGTFlowSnapshot S = GTUIBase(EGTFlowState::Brief, 4.0, 12.0);
			S.Mission = GTUIBrief("PETREL", 1500.0, 50.0);
			// A real-mission style brief: the short display name is the title, the long terrain text (tag removed) is the sub-line, and there is no
			// radar max range (the real missions have none), so the tile reads the distance from the radar to the middle of the route.
			S.Mission.DisplayName = "Hells Canyon, Snake River";
			S.Mission.MissionName = S.Mission.DisplayName;
			S.Mission.RadarMaxRangeM = 0.0;
			S.Mission.Attribution = "Sample credit line for real terrain: data from Cesium World Terrain and its sources.";
			Push("04_brief", S);
			FGTFlowSnapshot Z = GTUIBase(EGTFlowState::Brief, 4.0, 12.0);
			Z.Mission = GTUIBrief("LANTERN", 605.0, 50.0);
			Z.SelectedIndex = 0;
			for (size_t I = 0; I < Z.Aircraft.size(); ++I) { Z.Aircraft[I].bSelected = static_cast<int>(I) == Z.SelectedIndex; }
			Z.Mission.DisplayName = "Zion canyon country";
			Z.Mission.MissionName = Z.Mission.DisplayName;
			Z.Mission.RadarMaxRangeM = 0.0;
			Z.Mission.Attribution = "Sample credit line for real terrain: data from Cesium World Terrain and its sources.";
			Push("04_brief_lantern", Z);
		}
		// 04B Launch: the pre-flight beat, then the 3-2-1 (Flow/GTFlowController.h Launch).
		{
			FGTFlowSnapshot S = GTUIBase(EGTFlowState::Launch, 1.4, 5.2);
			S.Mission = GTUIBrief("PETREL", 1500.0, 50.0);
			S.Mission.DisplayName = "Hells Canyon, Snake River";
			S.Mission.MissionName = S.Mission.DisplayName;
			S.Launch.Phase = 0;
			S.Launch.PreflightSeconds = 2.2;
			S.Launch.CountSeconds = 3.0;
			S.Launch.Count = 0;
			S.Launch.Readiness = 0.64;
			Push("04b_launch_preflight", S);
			FGTFlowSnapshot Q = GTUIBase(EGTFlowState::Launch, 3.9, 5.2);
			Q.Mission = S.Mission;
			Q.Launch = S.Launch;
			Q.Launch.Phase = 1;
			Q.Launch.Count = 2;
			Q.Launch.CountPhase = 0.35;
			Q.Launch.Readiness = 1.0;
			Push("04c_launch_count", Q, 0.6f);
		}
		// 04D Loading (the overlay over any state): app start, a mission, and the fade-out.
		{
			FGTFlowSnapshot S = GTUIBase(EGTFlowState::Wall, 2.0, 0.0);
			S.Loading.bActive = true;
			S.Loading.bLaunch = true;
			S.Loading.Stage = 1;
			S.Loading.Progress = 0.42;
			S.Loading.ElapsedSeconds = 3.2;
			Push("04d_loading_launch", S);
			FGTFlowSnapshot M = GTUIBase(EGTFlowState::Drop, 4.0, 8.0);
			M.Mission = GTUIBrief("PETREL", 1500.0, 50.0);
			M.Loading.bActive = true;
			M.Loading.Stage = 2;
			M.Loading.Progress = 0.86;
			M.Loading.ElapsedSeconds = 7.5;
			M.Loading.MissionName = "Hells Canyon, Snake River";
			Push("04e_loading_mission", M);
			FGTFlowSnapshot R = M;
			R.Loading.Stage = 3;
			R.Loading.Progress = 0.99;
			R.Loading.RevealSeconds = 0.5 * GTLoadRevealSeconds;
			Push("04f_loading_reveal", R);
		}
		// 05A, 05B and the multirotor prompts.
		Push("05a_fly_hidden", GTUIFly(EGTAircraftId::Petrel, false), 2.0f);
		Push("05b_fly_seen_lock", GTUIFly(EGTAircraftId::Petrel, true), 2.0f);
		Push("05a_fly_lantern", GTUIFly(EGTAircraftId::Lantern, false), 2.0f);
		// 05B Acquire (illustrative: a fixed sequence, not a real run).
		// Mode 0 preview, 1 entering (slot 1 right, slot 2 wrong, slot 3 active in yellow), 2 finished with 2 of 4 correct (partial credit).
		for (int Mode = 0; Mode < 3; ++Mode)
		{
			FGTFlowSnapshot S = GTUIBase(EGTFlowState::Acquire, Mode == 0 ? 1.0 : 4.0, 9.5);
			S.Mission = GTUIBrief("PETREL", 1500.0, 50.0);
			S.Live.ClockSeconds = 47.1;
			S.Live.bClockRunning = false;
			S.bAcquisitionAttempted = true;
			S.AcquisitionLabels = {"A", "UP", "LEFT", "LB"};
			S.AcquisitionBonusPoints = 4000;
			S.AcquisitionTimingPerInput = 250;
			S.AcquisitionTimingWindowSeconds = 1.2;
			S.Acquisition.State = Mode == 0 ? EGTAcqState::Showing : (Mode == 1 ? EGTAcqState::Entering : EGTAcqState::Failed);
			S.Acquisition.ShowFraction = Mode == 0 ? 0.6 : 1.0;
			S.Acquisition.SlotOutcome = Mode == 0 ? std::array<int8_t, 4>{0, 0, 0, 0} : (Mode == 1 ? std::array<int8_t, 4>{1, -1, 0, 0} : std::array<int8_t, 4>{1, -1, 1, -1});
			S.Acquisition.Attempted = Mode == 0 ? 0 : (Mode == 1 ? 2 : 4);
			S.Acquisition.Entered = Mode == 0 ? 0 : (Mode == 1 ? 1 : 2);
			S.Acquisition.Active = Mode == 1 ? 2 : -1;
			S.Acquisition.WindowRemaining = Mode == 1 ? 3.4 : 0.0;
			S.Acquisition.bFinished = Mode == 2;
			if (Mode == 2)
			{
				S.AcquisitionResult.bFinished = true;
				S.AcquisitionResult.Fail = EGTAcqFail::WrongInput;
				S.AcquisitionResult.Entered = 2;
				S.AcquisitionResult.Attempted = 4;
				S.AcquisitionResult.SlotOutcome = S.Acquisition.SlotOutcome;
				S.AcquisitionResult.Points = 500;
			}
			Push(Mode == 0 ? "05b_acquire_show" : (Mode == 1 ? "05b_acquire_enter" : "05b_acquire_partial"), S, 2.0f);
		}
		// 05C Scan.
		{
			FGTFlowSnapshot S = GTUIBase(EGTFlowState::Scan, 4.4, 8.0);
			S.Mission = GTUIBrief("PETREL", 1500.0, 50.0);
			S.Live.ClockSeconds = 47.1;
			S.Live.bClockRunning = false;
			S.Scan.Progress = 0.55;
			S.Scan.StructuresRead = 3;
			S.Scan.StructuresTotal = 4;
			S.Scan.bPicked = true;
			S.Scan.PickedIndex = 0;
			S.Scan.CameraDistanceM = 64.0;
			S.Scan.Stage = "Arc";
			S.Scan.Components = { { "Backhaul dish", "Link to the next relay", "3.2 m, 8 GHz", 23.5 }, { "Antenna array", "Local radio coverage", "3 sectors, 120 deg", 20.0 }, { "Solar panel", "Charges the battery", "1.2 kW", 3.0 }, { "Battery cabinet", "Night and cloud reserve", "14 kWh", 0.9 } };
			S.Scan.ComponentIndex = 1;
			S.Scan.ObjectiveClockSeconds = 47.1;
			Push("05c_scan", S);
		}
		// 06 Debrief: complete, and locked (rank not known: nothing is shown as a rank).
		Push("06_debrief", GTUIDebrief(true), 2.0f);
		Push("06_debrief_locked", GTUIDebrief(false), 2.0f);
		// 06B Recap: tiles, vector (preview) and styling, plus a rendered splat entry.
		{
			FGTFlowSnapshot S = GTUIBase(EGTFlowState::Recap, 3.0, 15.0);
			S.Mission = GTUIBrief("PETREL", 1500.0, 50.0);
			S.Debrief = GTUIDebrief(true).Debrief;
			S.Capabilities.push_back(GTUICap("tiles", "Streaming 3D Tiles", "The whole place streamed live as you flew.", "926 tiles loaded at peak", true, false, 0.0, 61.0));
			// A 32 s flight inside a 61 s session: the card must read the flight window, not the session one.
			S.Capabilities.back().bSeenInFlight = true;
			S.Capabilities.back().FlightFirstSeconds = 0.0;
			S.Capabilities.back().FlightLastSeconds = 32.0;
			S.Capabilities.push_back(GTUICap("vector", "Vector tiles", "Map data draped on the terrain.", "6 layers, 2,114 features", true, true, 14.0, 87.0));
			S.Capabilities.push_back(GTUICap("splats", "Gaussian splats", "A photoreal scan that sharpens as you close in.", "", true, false, 79.0, 87.0));
			S.Capabilities.push_back(GTUICap("styling", "Metadata styling", "Structures coloured by their data.", "4 structures, 3 lenses, 0 re-tiles", true, false, 24.0, 87.0));
			Push("06b_recap", S, 2.4f);
			FGTFlowSnapshot One = S;
			One.Capabilities.clear();
			One.Capabilities.push_back(GTUICap("tiles", "Streaming 3D Tiles", "The whole place streamed live as you flew.", "", true, false, 0.0, 87.0));
			One.Capabilities.push_back(GTUICap("vector", "Vector tiles", "Did not run in this flight.", "", false, true, 0.0, 0.0));
			One.Capabilities.push_back(GTUICap("styling", "Metadata styling", "Did not run in this flight.", "", false, false, 0.0, 0.0));
			One.Debrief.bRankKnown = false;
			Push("06b_recap_tiles_only", One, 2.4f);
		}
		// Mouse and keyboard variants: hover states with a drawn cursor, the keyboard-active prompt faces, the development quit hint, and the
		// long real-terrain data credit in the footer (sample text) so the credit strip can be judged against every layout.
		const std::string LongCredit = "Cesium ion. Data available from the U.S. Geological Survey, (c) CGIAR-CSI, Produced using Copernicus data and information funded by the European Union - EU-DEM layers, Data available from Land Information New Zealand, Data available from data.gov.uk, Data courtesy Geoscience Australia";
		auto Find = [&Frames](const char* Name) -> const FGalleryFrame*
		{
			for (const FGalleryFrame& F : Frames) { if (F.Name == Name) { return &F; } }
			return nullptr;
		};
		auto Variant = [&Frames, &Find](const char* From, const char* Name, auto&& Edit)
		{
			if (const FGalleryFrame* Src = Find(From))
			{
				FGalleryFrame F = *Src;
				F.Name = Name;
				F.Extras.GalleryTag = Name;
				Edit(F);
				Frames.push_back(std::move(F));
			}
		};
		auto Hover = [](FGalleryFrame& F, EGTUITargetKind Kind, int Index, int Direction, float Cx, float Cy)
		{
			F.Extras.GalleryHover = GTUIMakeTarget(Kind, Index, Direction);
			F.Extras.bGalleryCursor = true;
			F.Extras.GalleryCursorX = Cx;
			F.Extras.GalleryCursorY = Cy;
		};
		for (FGalleryFrame& F : Frames)
		{
			if (F.Snapshot.State == EGTFlowState::Fly || F.Snapshot.State == EGTFlowState::Brief) { F.Snapshot.Mission.Attribution = LongCredit; }
		}
		Variant("01_wall", "01_wall_hover", [&](FGalleryFrame& F) { Hover(F, EGTUITargetKind::PromptA, 0, 0, 190.0f, 868.0f); F.Extras.bShowQuitHint = true; F.Extras.bShowSettingsHint = true; });
		Variant("02_choose_default", "02_choose_hover_card", [&](FGalleryFrame& F) { Hover(F, EGTUITargetKind::ChooseCard, 2, 0, 1500.0f, 620.0f); });
		Variant("04_brief", "04_brief_hover_prompt", [&](FGalleryFrame& F) { Hover(F, EGTUITargetKind::PromptA, 0, 0, 150.0f, 860.0f); });
		Variant("05a_fly_hidden", "05a_fly_keyboard", [&](FGalleryFrame& F) { F.Extras.bKeyboardActive = true; });
		Variant("06_debrief", "06_debrief_hover_letter", [&](FGalleryFrame& F) { Hover(F, EGTUITargetKind::InitialLetter, 1, 1, 1411.0f, 694.0f); });
		Variant("06b_recap", "06b_recap_hover", [&](FGalleryFrame& F) { Hover(F, EGTUITargetKind::PromptA, 0, 0, 1340.0f, 785.0f); });
		return Frames;
	}
}
