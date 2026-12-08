#pragma once

// TERRAIN RUN ARCADE, Free Fly (Jake, 2026-12-07: "Free Fly > whole Cesium globe, user spins trackball to choose from a list of pre-set locations > then aircraft selection screen
// (which looks like a character selection menu from an arcade fighting game. each aircraft is sitting in a hangar or on the tarmac, its stats showing on the right hand side)").
//
// Two more STAGES of the Choose state, after the mode cards (Arcade/GTArcadeModes.h): the globe with the list of preset places (Arcade/GTArcadeLocations.h) and the aircraft select.
// Like the cards they are stages, not flow states: the state serial and the state clock run on, so input scripts, the autopilot, the menu music and the idle return see one visit to Choose.
// Plain C++ and header-only, no Unreal types; FGTFlowController owns one FFreeFlyStage and asks it what to do. Tested in GroundTruthTests/Test_ArcadeFreeFly.cpp.
//
// THE ROSTER IS DATA: one row per aircraft in Detail::RosterTable() below. To add an aircraft (the fast jet), add its row and drop its pictures in
// Content/GroundTruthData/UI/Hangar/<ArtKey>.jpg (the aircraft parked in the hangar, 16:9) and <ArtKey>_locked.jpg (the same picture with the aircraft as a silhouette), both made by
// Tools/hangar_art (a row without pictures still works: the stage and the tile draw the aircraft's icon). The name, the class line and the speed bar come from the flight model's
// own spec (Flight/GTAircraft.cpp), so they cannot drift from what flies.
// A row with bLockedAtStart is LOCKED (silhouette, padlock, confirm only shakes) until the host unlocks it: FGTFlowController::SetRosterLocked(Id, false). How long an unlock lasts
// is the host's rule: the controller never locks a row again by itself (only FGTFlowController::Reset() puts the table's locks back), so call SetRosterLocked(Id, true) to end it.
//
// TWO PLAYERS LATER: FFreeFlyStage holds one cursor (RosterIndex). A second player's pick is a second cursor on the same roster; the screen (UI/GTUIScreensArcade.cpp) already draws
// the cursor frame and the stats panel per player slot, so the second one is data, not a new layout.

#include <array>
#include <cmath>
#include <cstdint>

#include "Arcade/GTArcadeLocations.h"
#include "Flight/GTAircraft.h"
#include "Look/GTGlobePicker.h"

namespace GTArcade
{
	// ---- the roster ------------------------------------------------------------------------------------------------------------------------

	struct FRosterEntry
	{
		EGTAircraftId Id;        // the flight model; its spec gives the name, the class line and the top speed
		const char* ArtKey;      // lower case: Content/GroundTruthData/UI/Hangar/<ArtKey>.jpg and <ArtKey>_locked.jpg
		float Agility;           // 0..1, the Agility bar (how nimble it feels: hover and strafe, quick roll; not a performance claim). The same figures as the mission list's card
		const char* Handling;    // the one-line handling note, short enough for one line of the stats panel
		bool bLockedAtStart;     // LOCKED until the session unlocks it
		const char* LockedHint;  // a locked tile's one line under LOCKED: how it is earned, as short as it can be said ("" for an aircraft that is never locked)
	};

	/** Snapshot arrays and the tile row are sized for this many aircraft. */
	inline constexpr int kMaxRoster = 8;

	namespace Detail
	{
		inline const FRosterEntry* RosterTable(int& OutCount)
		{
			static const FRosterEntry Table[] = {
				// Left to right, slow to fast (by top speed): the row reads as a climb from the multirotors to the jets. A locked aircraft goes last.
				// Id                       art key     agility  handling note                       locked at start, its hint
				{EGTAircraftId::Lantern,    "lantern",  0.85f,   "Hovers and strafes. Steady.",      false, ""},
				{EGTAircraftId::Wren,       "wren",     0.92f,   "Hovers and strafes. Quick.",       false, ""},
				{EGTAircraftId::Petrel,     "petrel",   0.55f,   "Banks to turn. Never hovers.",     false, ""},
				{EGTAircraftId::Halcyon,    "halcyon",  0.80f,   "Fast jet. Banks hard to turn.",    false, ""},
				{EGTAircraftId::Nightjar,   "antipode", 0.30f,   "Supersonic. Wide, fast turns.",    true,  "ACE RUN UNLOCKS"},   // the session unlock (Arcade/GTArcadeUnlocks.h)
			};
			OutCount = static_cast<int>(sizeof(Table) / sizeof(Table[0]));
			return Table;
		}
	}

	inline int RosterCount()
	{
		int Count = 0;
		Detail::RosterTable(Count);
		return Count < kMaxRoster ? Count : kMaxRoster;
	}

	inline const FRosterEntry& RosterEntry(int Index)
	{
		int Count = 0;
		const FRosterEntry* Table = Detail::RosterTable(Count);
		const int Last = RosterCount() - 1;
		return Table[Index < 0 ? 0 : (Index > Last ? Last : Index)];
	}

	/** The row of an aircraft, or -1 when it is not in the roster. */
	inline int RosterIndexOf(EGTAircraftId Id)
	{
		for (int I = 0; I < RosterCount(); ++I) { if (RosterEntry(I).Id == Id) { return I; } }
		return -1;
	}

	/** The tile the cursor starts on: PETREL (the game's default aircraft) when it is in the roster, else the first row. */
	inline int RosterDefaultIndex()
	{
		const int Petrel = RosterIndexOf(EGTAircraftId::Petrel);
		return Petrel >= 0 ? Petrel : 0;
	}

	/** The top speed the Speed bar calls full: the fastest aircraft in the roster, and at least the mission list card's own 215 m/s. */
	inline double RosterTopSpeedMps()
	{
		double Top = 215.0;
		for (int I = 0; I < RosterCount(); ++I)
		{
			const double V = GTGetAircraftSpec(RosterEntry(I).Id).MaxSpeedMps;
			if (V > Top) { Top = V; }
		}
		return Top;
	}

	/** The Speed bar: the log scale of the mission list's card (a 16 m/s quad reads about half), full at the roster's fastest aircraft so a faster jet added later still reads faster. */
	inline float RosterSpeedBar(double MaxSpeedMps)
	{
		const double V = std::log(1.0 + (MaxSpeedMps > 0.0 ? MaxSpeedMps : 0.0)) / std::log(1.0 + RosterTopSpeedMps());
		return static_cast<float>(V < 0.0 ? 0.0 : (V > 1.0 ? 1.0 : V));
	}

	/** The next tile (Delta +1) or the one before (-1); the row wraps. The cursor may rest on a locked tile (it shows the silhouette), it just cannot be flown. */
	inline int StepRoster(int Current, int Delta)
	{
		const int Count = RosterCount();
		const int Base = (Current < 0 || Current >= Count) ? 0 : Current;
		if (Delta == 0 || Count <= 0) { return Base; }
		return (Base + (Delta > 0 ? 1 : Count - 1)) % Count;
	}

	// ---- the flight ------------------------------------------------------------------------------------------------------------------------

	/** A free flight has no score and no clock, but a cabinet left flying must still come back to the Wall (Jake: "if any part of game is left running, it reverts back to the wall
	 *  after 5 minutes"). Two rules, both in FGTFlowController: nobody touching a control for FGTFlowConfig::IdleReturnSeconds (the same 5 minutes as the menus) ends the flight, and so
	 *  does this hard limit, the safety net for a control that is stuck or leaned on (it reads as a pilot for ever). Back ends a flight at any time and returns to the aircraft select. */
	inline constexpr double kFreeFlyMaxSeconds = 900.0;
	/** In the last seconds before either rule ends the flight the snapshot carries a countdown (FGTFreeFlyState::ReturnSecondsRemaining). */
	inline constexpr double kFreeFlyWarnSeconds = 10.0;

	// ---- the trackball ---------------------------------------------------------------------------------------------------------------------

	/** Globe turn per design pixel of ball (mouse) travel: at the globe's centre the surface moves with the ball, like a hand on a real globe. */
	inline constexpr double kBallDegPerPixel = 0.08;
	/** The ball has been still this long: the globe settles on the highlighted place. */
	inline constexpr double kBallRestSeconds = 0.45;
	/** The view centre never passes this latitude (the poles have no places and the east-west glide does not cross them). */
	inline constexpr double kBallMaxLatDeg = 72.0;
	/** Another place must be nearer than the highlighted one by this much before the highlight moves, so two places at a like distance do not flicker. */
	inline constexpr double kBallSwitchMarginDeg = 2.0;
	/** The globe's glide to the highlighted place: quicker than the mission list's (1.5 s, 38 deg/s), because a step down this list is often a third of the way round the world. */
	inline constexpr double kGlobeGlideSeconds = 1.0;
	inline constexpr double kGlobeGlideDegPerS = 60.0;
	/** A press this soon after a stage opens is ignored (the press that opened it, still held). */
	inline constexpr double kStageGuardSeconds = 0.3;

	enum class EFreeFlyStage : uint8_t { None = 0, Globe = 1, Aircraft = 2 };

	struct FFreeFlyStage
	{
		EFreeFlyStage Stage = EFreeFlyStage::None;
		int LocationIndex = 0;                    // the highlighted (then chosen) place
		int RosterIndex = 0;                      // the highlighted (then chosen) aircraft tile
		GTGlobePicker::FSpin View;                // the globe's view centre: follows the ball, glides to the highlighted place when the ball rests or the stick steps
		bool bBallSpinning = false;               // the ball moved inside the last kBallRestSeconds
		double BallStillSeconds = 0.0;
		std::array<double, kMaxRoster> Focus{};   // each tile's eased 0..1 highlight (border, glow and dimming only: the layout never moves)
		double ShakeAge = -1.0;                   // seconds since a confirm on a locked tile; -1 = not shaking
		uint32_t LockedMask = 0;                  // bit N: roster row N is locked now

		FFreeFlyStage()
		{
			View.SmoothSeconds = kGlobeGlideSeconds;
			View.MaxDegPerS = kGlobeGlideDegPerS;
			ResetLocks();
			ResetSession();
		}

		bool IsActive() const { return Stage != EFreeFlyStage::None; }
		bool IsGlobe() const { return Stage == EFreeFlyStage::Globe; }
		bool IsAircraft() const { return Stage == EFreeFlyStage::Aircraft; }
		bool IsLocked(int Index) const { return Index >= 0 && Index < RosterCount() && ((LockedMask >> Index) & 1u) != 0; }
		void SetLocked(int Index, bool bLocked)
		{
			if (Index < 0 || Index >= RosterCount()) { return; }
			if (bLocked) { LockedMask |= (1u << Index); } else { LockedMask &= ~(1u << Index); }
		}
		EGTAircraftId Aircraft() const { return RosterEntry(RosterIndex).Id; }
		const FLocation& Place() const { return Location(LocationIndex); }
		double ViewLatDeg() const { return View.LatDeg(); }
		double ViewLonDeg() const { return View.LonDeg(); }

		/** Every lock back as the table has it (the app starting). */
		void ResetLocks()
		{
			LockedMask = 0;
			for (int I = 0; I < RosterCount(); ++I) { if (RosterEntry(I).bLockedAtStart) { LockedMask |= (1u << I); } }
		}

		/** A new visitor: no stage, the first place and the default aircraft. The locks stay as they are (their lifetime is the host's rule). */
		void ResetSession()
		{
			Stage = EFreeFlyStage::None;
			LocationIndex = 0;
			RosterIndex = RosterDefaultIndex();
			bBallSpinning = false;
			BallStillSeconds = 0.0;
			ShakeAge = -1.0;
			for (int I = 0; I < kMaxRoster; ++I) { Focus[static_cast<size_t>(I)] = I == RosterIndex ? 1.0 : 0.0; }
			View.Snap(Place().LatDeg, Place().LonDeg);
		}

		/** Opens the globe. bViewKnown: where the globe on screen is centred now (the host's camera), so it turns to the highlighted place from there instead of jumping. */
		void EnterGlobe(bool bViewKnown, double ViewLat, double ViewLon)
		{
			Stage = EFreeFlyStage::Globe;
			bBallSpinning = false;
			BallStillSeconds = 0.0;
			if (bViewKnown) { View.Snap(ClampLat(ViewLat), ViewLon); }
		}

		void EnterAircraft()
		{
			Stage = EFreeFlyStage::Aircraft;
			ShakeAge = -1.0;
			bBallSpinning = false;
			for (int I = 0; I < kMaxRoster; ++I) { Focus[static_cast<size_t>(I)] = I == RosterIndex ? 1.0 : 0.0; }
		}

		void Leave() { Stage = EFreeFlyStage::None; bBallSpinning = false; }

		/** Every tick while a stage is up: the tiles' easing, the shake, and the globe's glide to the highlighted place when the ball is not turning it. */
		void Advance(double Dt)
		{
			if (Dt <= 0.0) { return; }
			if (ShakeAge >= 0.0) { ShakeAge += Dt; if (ShakeAge > 0.5) { ShakeAge = -1.0; } }
			if (Stage == EFreeFlyStage::Aircraft)
			{
				const double Ease = 1.0 - std::exp(-14.0 * Dt);
				for (int I = 0; I < kMaxRoster; ++I) { Focus[static_cast<size_t>(I)] += ((I == RosterIndex ? 1.0 : 0.0) - Focus[static_cast<size_t>(I)]) * Ease; }
			}
			if (Stage == EFreeFlyStage::Globe)
			{
				if (bBallSpinning)
				{
					BallStillSeconds += Dt;
					if (BallStillSeconds >= kBallRestSeconds) { bBallSpinning = false; View.VelocityRadPerS = 0.0; }
				}
				if (!bBallSpinning) { View.Step(Place().LatDeg, Place().LonDeg, Dt); }
			}
		}

		/** The globe stage's input for one frame. StepDelta: +1 the next place, -1 the one before (stick, d-pad or arrow keys). PointerRow: the list row under the pointer, or -1.
		 *  BallX, BallY: the trackball's travel this frame in design pixels (right and down positive, as a mouse reports it). Returns true when the highlighted place changed. */
		bool GlobeInput(int StepDelta, int PointerRow, double BallX, double BallY)
		{
			if (Stage != EFreeFlyStage::Globe) { return false; }
			const int Before = LocationIndex;
			if (PointerRow >= 0 && PointerRow < kLocationCount) { LocationIndex = PointerRow; bBallSpinning = false; }
			if (StepDelta != 0) { LocationIndex = StepLocation(LocationIndex, StepDelta); bBallSpinning = false; }   // the list always wins: the stick works with or without a ball
			else if (BallX != 0.0 || BallY != 0.0)
			{
				// The surface under the ball moves with it: rolling right carries the globe's face to the right, so the view centre moves WEST; rolling down brings the north into view.
				const double CosLat = std::cos(View.LatDeg() * GTGlobe::kDeg);
				const double Lat = ClampLat(View.LatDeg() + BallY * kBallDegPerPixel);
				const double Lon = View.LonDeg() - BallX * kBallDegPerPixel / (CosLat > 0.3 ? CosLat : 0.3);
				View.Snap(Lat, Lon);
				bBallSpinning = true;
				BallStillSeconds = 0.0;
				// The highlight follows the place nearest the centre of the view, with a margin so it does not flicker between two.
				const int Nearest = NearestLocation(View.LatDeg(), View.LonDeg());
				if (Nearest != LocationIndex)
				{
					const double Now = GlobeAngleDeg(View.LatDeg(), View.LonDeg(), Place().LatDeg, Place().LonDeg);
					const double Other = GlobeAngleDeg(View.LatDeg(), View.LonDeg(), Location(Nearest).LatDeg, Location(Nearest).LonDeg);
					if (Other + kBallSwitchMarginDeg < Now) { LocationIndex = Nearest; }
				}
			}
			return LocationIndex != Before;
		}

		/** The aircraft select's input for one frame. StepDelta: +1 the next tile, -1 the one before. PointerTile: the tile under the pointer, or -1. Returns true when the cursor moved. */
		bool AircraftInput(int StepDelta, int PointerTile)
		{
			if (Stage != EFreeFlyStage::Aircraft) { return false; }
			const int Before = RosterIndex;
			if (PointerTile >= 0 && PointerTile < RosterCount()) { RosterIndex = PointerTile; }
			if (StepDelta != 0) { RosterIndex = StepRoster(RosterIndex, StepDelta); }
			return RosterIndex != Before;
		}

		/** Confirm on the aircraft select: true = fly the highlighted aircraft; false = it is locked (the tile shakes). */
		bool ConfirmAircraft()
		{
			if (IsLocked(RosterIndex)) { ShakeAge = 0.0; return false; }
			return true;
		}

	private:
		static double ClampLat(double LatDeg) { return LatDeg < -kBallMaxLatDeg ? -kBallMaxLatDeg : (LatDeg > kBallMaxLatDeg ? kBallMaxLatDeg : LatDeg); }
	};
}
