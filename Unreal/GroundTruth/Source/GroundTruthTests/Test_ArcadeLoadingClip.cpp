// Loading-cutscene decision (Arcade/GTArcadeLoadingClip.h).
#include "Arcade/GTArcadeLoadingClip.h"
#include "Arcade/GTArcadeLocations.h"
#include "GTTestHarness.h"
#include <string>

using namespace GTArcade::LoadingClip;

namespace
{
	FInput Playing()
	{
		FInput I;
		I.bFilePresent = true;
		I.bFramesArrived = true;
		I.SecondsSinceOpen = 5.0;
		return I;
	}
}

GT_TEST(arcade_loading_clip_plays_while_frames_arrive_and_holds_the_reveal)
{
	const FDecision D = Decide(Playing());
	GT_CHECK(D.Phase == EPhase::Playing && D.bShowClip && D.bHoldReveal && D.bShowSkipHint && !D.bClipOver);
}

GT_TEST(arcade_loading_clip_is_cut_short_by_a_finished_load_and_stays_up_under_the_reveal)
{
	FInput I = Playing();
	I.bLoadReady = true;
	const FDecision D = Decide(I);
	GT_CHECK_MSG(D.Phase == EPhase::Revealing && !D.bHoldReveal && D.bShowClip && !D.bShowSkipHint && !D.bClipOver, "a ready load starts the reveal at once with the clip still showing");
	I.bFramesArrived = false;   // no first frame yet: the reveal must not wait for one either
	GT_CHECK(!Decide(I).bHoldReveal);
	I.bFramesArrived = true;
	I.bClipEnded = true;
	GT_CHECK(Decide(I).Phase == EPhase::Done);
	GT_CHECK(!Decide(I).bHoldReveal);
}

GT_TEST(arcade_loading_clip_ended_before_the_load_falls_back_to_the_picture_until_ready)
{
	FInput I = Playing();
	I.bClipEnded = true;
	const FDecision D = Decide(I);
	GT_CHECK(D.Phase == EPhase::WaitingForLoad && !D.bShowClip && !D.bHoldReveal && D.bClipOver);
	I.bLoadReady = true;
	GT_CHECK(Decide(I).Phase == EPhase::Done);
}

GT_TEST(arcade_loading_clip_any_button_skips_to_the_picture_or_straight_on_when_ready)
{
	FInput I = Playing();
	I.bSkipPressed = true;
	GT_CHECK(Decide(I).Phase == EPhase::WaitingForLoad);
	I.bLoadReady = true;
	GT_CHECK(Decide(I).Phase == EPhase::Done && !Decide(I).bHoldReveal);
	FInput Early;      // a press before the first frame also ends it
	Early.bFilePresent = true;
	Early.bSkipPressed = true;
	GT_CHECK(Decide(Early).bClipOver && !Decide(Early).bShowClip);
}

GT_TEST(arcade_loading_clip_missing_file_or_switched_off_is_no_clip_and_never_holds)
{
	FInput I = Playing();
	I.bFilePresent = false;
	GT_CHECK(Decide(I).Phase == EPhase::NoClip && !Decide(I).bHoldReveal && !Decide(I).bShowClip);
	I = Playing();
	I.bSwitchedOn = false;
	GT_CHECK(Decide(I).Phase == EPhase::NoClip && !Decide(I).bHoldReveal);
}

GT_TEST(arcade_loading_clip_no_frame_in_three_seconds_gives_up_and_a_failed_player_at_once)
{
	FInput I;
	I.bFilePresent = true;
	I.SecondsSinceOpen = 1.0;
	GT_CHECK_MSG(Decide(I).Phase == EPhase::Starting && Decide(I).bHoldReveal && !Decide(I).bShowClip, "the picture shows while the first frame is awaited");
	I.SecondsSinceOpen = kFirstFrameTimeoutS + 0.01;
	GT_CHECK(Decide(I).bClipOver && !Decide(I).bHoldReveal && Decide(I).Phase == EPhase::WaitingForLoad);
	FInput F;
	F.bFilePresent = true;
	F.bPlayerFailed = true;
	GT_CHECK(Decide(F).bClipOver && !Decide(F).bHoldReveal);
}

GT_TEST(arcade_loading_clip_never_holds_longer_than_the_clip_plus_the_first_frame_wait)
{
	// The hold can only be on while Starting (bounded by the timeout) or Playing (bounded by the clip ending).
	for (int Case = 0; Case < 64; ++Case)
	{
		FInput I;
		I.bFilePresent = true;
		I.bFramesArrived = (Case & 1) != 0;
		I.bClipEnded = (Case & 2) != 0;
		I.bSkipPressed = (Case & 4) != 0;
		I.bLoadReady = (Case & 8) != 0;
		I.bPlayerFailed = (Case & 16) != 0;
		I.SecondsSinceOpen = (Case & 32) ? 10.0 : 0.5;
		const FDecision D = Decide(I);
		if (D.bHoldReveal) { GT_CHECK(!I.bClipEnded && !I.bSkipPressed && !I.bPlayerFailed && (I.bFramesArrived || I.SecondsSinceOpen < kFirstFrameTimeoutS)); }
		if (D.bShowClip) { GT_CHECK(D.Phase == EPhase::Playing || D.Phase == EPhase::Revealing); }
		if (D.bHoldReveal) { GT_CHECK(!I.bLoadReady); }   // a ready load is never kept waiting by the clip
	}
}

GT_TEST(arcade_loading_clip_alpha_fades_in_and_out_smoothly_and_the_crossfade_is_under_a_second)
{
	double A = 0.0;
	double Last = 0.0;
	int Frames = 0;
	while (A < 1.0 && Frames < 1000) { A = StepAlpha(A, true, 1.0 / 60.0); GT_CHECK(A >= Last && A - Last <= 1.0 / 60.0 / kFadeInSeconds + 1e-9); Last = A; ++Frames; }
	GT_CHECK_MSG(Frames >= 17 && Frames <= 19, "fade in took %d frames", Frames);
	Frames = 0;
	while (A > 0.0 && Frames < 1000) { const double Next = StepAlpha(A, false, 1.0 / 60.0); GT_CHECK(Next < A); A = Next; ++Frames; }
	GT_CHECK_MSG(Frames >= 27 && Frames <= 28, "fade out took %d frames", Frames);
	GT_CHECK(StepAlpha(0.0, false, 1.0) == 0.0 && StepAlpha(1.0, true, 1.0) == 1.0);
}

GT_TEST(arcade_loading_clip_free_fly_mission_ids_are_recognised)
{
	GT_CHECK(IsFreeFlyMissionId("freefly_matterhorn"));
	GT_CHECK(!IsFreeFlyMissionId("real_halcyon_lauterbrunnen"));
	GT_CHECK(!IsFreeFlyMissionId("free"));
	GT_CHECK(!IsFreeFlyMissionId(""));
}

GT_TEST(arcade_every_free_fly_place_has_a_region_line_for_the_loading_screen)
{
	for (int I = 0; I < GTArcade::kLocationCount; ++I)
	{
		const char* R = GTArcade::Region(I);
		GT_CHECK_MSG(R && R[0] != 0, GTArcade::Location(I).Id);
		GT_CHECK(std::string(GTArcade::RegionForId(GTArcade::Location(I).Id)) == std::string(R));
	}
	GT_CHECK(std::string(GTArcade::RegionForId("not_a_place")).empty());
}
