#pragma once

// TERRAIN RUN ARCADE, loading cutscenes (Docs/GroundTruth/ARCADE_CUTSCENES.md section 4): what the loading screen shows while a place (or, later, a mission) has a clip.
// Plain C++, header-only, no Unreal types; tested in GroundTruthTests/Test_ArcadeLoadingClip.cpp. The player (UI/GTWallMovie.*) and the screen (UI/GTUIScreensLoading.cpp) only
// feed it facts and obey its answer; the Flow director holds the reveal while it says Playing (Flow/GTFlowDirector.cpp).
//
// The rules: the clip plays only as long as the load needs. The moment the load is Ready the reveal starts (no waiting for the clip's end): the clip keeps playing under the loading
// screen's own eased 1 s fade into the flight view (Revealing). A clip shorter than the load ends first: the screen fades to the picture + percentage + fun lines until the load is Ready. ANY button skips the clip (the same any-button rule as PRESS START). The clip is never shown, and
// never holds the flow, when it is missing, switched off, failed to open, or no frame arrived within kFirstFrameTimeoutS.
//
//   Starting        file present, no frame yet: the picture shows (never black); the reveal is held for at most kFirstFrameTimeoutS
//   Playing         frames are arriving and the clip has not ended: the clip shows full screen, no bar, no percentage; the reveal is held
//   WaitingForLoad  the clip is over (ended, skipped, failed or timed out) but the load is not Ready: the picture, bar and lines show
//   Revealing       the load is Ready while the clip is still playing: the clip stays on screen and the reveal (the eased crossfade to the flight view) runs under it
//   Done            the clip is over and the load is Ready: the reveal runs as it always did
//   NoClip          there is no clip for this load (missing file, switched off)

namespace GTArcade
{
	namespace LoadingClip
	{
		inline constexpr double kFirstFrameTimeoutS = 3.0;
		inline constexpr double kFadeOutSeconds = 0.45;   // the clip's alpha when it gives way to the picture (the screen's own fade)
		inline constexpr double kFadeInSeconds = 0.30;    // and when it appears

		enum class EPhase : int { NoClip, Starting, Playing, WaitingForLoad, Revealing, Done };

		struct FInput
		{
			bool bSwitchedOn = true;        // gt.Arcade.LoadingClips 1 and no -GTNoLoadingClips
			bool bFilePresent = false;
			bool bPlayerFailed = false;     // the media player reported an error or could not open the file
			bool bFramesArrived = false;    // decoded frames are on the brush
			bool bClipEnded = false;        // the player played to the end
			bool bSkipPressed = false;      // any button since this load began
			bool bLoadReady = false;        // the load gate is Ready (reveal started or about to)
			double SecondsSinceOpen = 0.0;  // real seconds since the clip was opened
		};

		struct FDecision
		{
			EPhase Phase = EPhase::NoClip;
			bool bShowClip = false;         // draw the clip full screen (Playing only)
			bool bHoldReveal = false;       // the director must not start the reveal / release the Drop
			bool bShowSkipHint = false;
			bool bClipOver = false;         // the clip will not show again for this load
		};

		inline FDecision Decide(const FInput& In)
		{
			FDecision D;
			if (!In.bSwitchedOn || !In.bFilePresent) { D.Phase = EPhase::NoClip; D.bClipOver = true; return D; }
			const bool bTimedOut = !In.bFramesArrived && In.SecondsSinceOpen >= kFirstFrameTimeoutS;
			D.bClipOver = In.bPlayerFailed || bTimedOut || In.bSkipPressed || In.bClipEnded;
			if (D.bClipOver)
			{
				D.Phase = In.bLoadReady ? EPhase::Done : EPhase::WaitingForLoad;
				return D;
			}
			if (!In.bFramesArrived)
			{
				D.Phase = EPhase::Starting;
				D.bHoldReveal = !In.bLoadReady;
				return D;
			}
			if (In.bLoadReady)
			{
				D.Phase = EPhase::Revealing;   // the clip is cut short by the load: it stays on screen while the loading screen eases away over the flight view
				D.bShowClip = true;
				return D;
			}
			D.Phase = EPhase::Playing;
			D.bShowClip = true;
			D.bHoldReveal = true;
			D.bShowSkipHint = true;
			return D;
		}

		/** One step of the clip's on-screen alpha: eased linearly toward 1 (shown) or 0 (gone) at the fade-in / fade-out rate. */
		inline double StepAlpha(double Alpha, bool bShow, double DeltaS)
		{
			if (bShow) { const double A = Alpha + DeltaS / kFadeInSeconds; return A > 1.0 ? 1.0 : A; }
			const double A = Alpha - DeltaS / kFadeOutSeconds;
			return A < 0.0 ? 0.0 : A;
		}

		/** The clip file of a load: a Free Fly place ("freefly_matterhorn" -> "matterhorn"), or a mission's aircraft ("PETREL" -> "petrel_rollout"). Empty when there is none to ask for. */
		inline bool IsFreeFlyMissionId(const char* MissionId)
		{
			const char P[] = "freefly_";
			for (int I = 0; P[I]; ++I) { if (!MissionId[I] || MissionId[I] != P[I]) { return false; } }
			return true;
		}
	}
}
