#pragma once

// TERRAIN RUN ARCADE: the result screen and the local high scores (ARCADE.md features 6 and 11). Plain C++ and header-only like GTArcadeFlow.h, no Unreal types, tested in
// GroundTruthTests/Test_ArcadeScores.cpp and Test_ArcadeResult.cpp.
//
// NO RECAP, NO QR, NO UPLOAD. The booth ends a flight on the Recap ("What you just saw": the QR code and the flight code of its follow-up web page). The cabinet uploads nothing, so
// there is nothing to scan: the Debrief is the last screen (FGTFlowConfig::bSkipRecap). From it the session ends and the game returns to the Wall when the player confirms (after the
// initials on a ranked run) or walks away (kResultsIdleSeconds without any input, with the booth's small countdown in the last 30 s). Fly again after a crash stays. The booth's X on a
// crashed Debrief ("Flight video & QR") does nothing. The files the booth writes for its uploader (flights.tsv and one capability log JSON per session) are not written either.
//
// LOCAL HIGH SCORES. One board per mission and per difficulty (Scoring/GTLeaderboard.h OnBoard, TopForBoard, RankOnBoard), kept in the packaged game's own Saved folder
// (<package>\GroundTruth\Saved\GroundTruth\Leaderboard\leaderboard.tsv), which windows\Build-Arcade.ps1 never replaces (robocopy /XD Saved), so the scores survive a rebuild.
// The boards show where the booth shows them: the Wall's leaderboard panel and the Debrief's rank (the rank on that mission's all-time board, the one the Wall lists).
// Easy / Normal / Hard (ARCADE.md feature 7) is not built yet: every row and every board uses kDefaultDifficulty until it is.
//
// INITIALS, the way a cabinet takes them (FGTFlowConfig::bArcadeInitials): the stick's up and down turn the letter (a held stick keeps turning it, FHoldRepeat), the button accepts the
// letter and steps to the next, the button on the third letter finishes; left, right and Back move between letters. Works with a digital stick and one button; no mouse needed.
// Only a ranked (completed) run has initials to enter: after a crash, a lock or a time-out there is nothing to sign, so the entry is not shown and Back leaves for the Wall.

namespace GTArcade
{
	/** The Recap is never entered (FGTFlowConfig::bSkipRecap). False would give the booth's Debrief -> Recap -> Wall back. */
	inline constexpr bool kSkipRecap = true;

	/** ARCADE.md feature 6: "auto-return to attract after idle (30 s menus, 90 s results)". The result screen (the Debrief) left untouched this long ends the session and returns to the
	 *  Wall; any input starts the count again. (The menus follow Jake's later rule instead, 5 minutes: GTArcadeFlow.h kIdleReturnSeconds.) -GTPostMissionReturn=<s> overrides it for a run. */
	inline constexpr double kResultsIdleSeconds = 90.0;

	/** The booth's follow-up feeds (Leaderboard\flights.tsv and CapabilityLog\<code>_<session>.json, read only by its uploader for the QR page) are not written: no upload path runs,
	 *  and an always-on cabinet does not grow a file per session for nobody. */
	inline constexpr bool kWriteFollowUpFeeds = false;

	/** The difficulty every row is saved with and every board is read at, until Easy / Normal / Hard exists. The same word the leaderboard gives a row saved without the column. */
	inline constexpr const char* kDefaultDifficulty = "normal";

	/** The cabinet's initials entry (see the top of the file). False = the booth's: confirm finishes at once, the entry shows on every Debrief. */
	inline constexpr bool kArcadeInitials = true;

	/** Whether the Debrief shows (and takes) the initials entry for a run. The screen and the flow share this one rule. */
	inline constexpr bool ShowsInitials(bool bRunComplete, bool bArcadeInitials = kArcadeInitials) { return !bArcadeInitials || bRunComplete; }

	/** The words on the result screen that differ from the booth's. The pill's label is the same for every letter, so nothing on the screen moves or resizes as the entry steps. */
	inline constexpr const char* kResultConfirmLabel = "OK";
	inline constexpr const char* kRankLabel = "Rank";

	/** A held up or down: nothing for the delay, then one step every interval. One hold stops repeating after kInitialsRepeatMaxSeconds, so a stuck stick (or an elbow on it) cannot spin
	 *  a letter, or keep the result screen from returning to the Wall, for ever. */
	inline constexpr double kInitialsRepeatDelaySeconds = 0.40;
	inline constexpr double kInitialsRepeatIntervalSeconds = 0.11;   // nine letters a second: the whole alphabet in under three
	inline constexpr double kInitialsRepeatMaxSeconds = 12.0;

	/** The repeat of a held direction. The FIRST step of a press is not this struct's (the input layer's own edge gives it): Update returns the steps that follow while the direction
	 *  stays held. A direction already held when the screen opened (Reset) is ignored until it is let go, so a stick still pulled from the flight never turns a letter. */
	struct FHoldRepeat
	{
		int Direction = 0;           // the direction being timed (-1, 0, +1)
		double HeldSeconds = 0.0;
		double NextSeconds = 0.0;    // HeldSeconds at which the next step is due
		bool bArmed = false;         // the stick has been at rest since Reset

		void Reset() { Direction = 0; HeldSeconds = 0.0; NextSeconds = 0.0; bArmed = false; }

		/** Call once per frame with the direction held NOW (+1, -1 or 0). Returns that direction on the frames that step again, otherwise 0. Never more than one step a frame, and
		 *  the steps are at least Interval apart, so a long frame cannot fire a burst. */
		int Update(int HeldDirection, double Dt, double Delay = kInitialsRepeatDelaySeconds, double Interval = kInitialsRepeatIntervalSeconds, double MaxSeconds = kInitialsRepeatMaxSeconds)
		{
			const int Dir = HeldDirection > 0 ? 1 : (HeldDirection < 0 ? -1 : 0);
			if (Dir == 0) { Direction = 0; HeldSeconds = 0.0; bArmed = true; return 0; }
			if (!bArmed) { return 0; }
			if (Dir != Direction) { Direction = Dir; HeldSeconds = 0.0; NextSeconds = Delay; return 0; }
			HeldSeconds += Dt > 0.0 ? Dt : 0.0;
			if (HeldSeconds > MaxSeconds || HeldSeconds < NextSeconds) { return 0; }
			NextSeconds = HeldSeconds + Interval;
			return Dir;
		}
	};
}
