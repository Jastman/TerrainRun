// TERRAIN RUN ARCADE: the status beacon and the quit request behind the overnight self-update (Arcade/GTArcadeStatus.h; the contract is in Docs/GroundTruth/ARCADE_RELEASE.md).
// The rule under test: the game leaves for an update only by itself, only on the Wall, and only when nobody has touched it for minutes. A player never sees an update.
#include "Arcade/GTArcadeStatus.h"
#include "Flow/GTFlowController.h"
#include "GTTestHarness.h"

#include <string>

namespace
{
	using GTArcade::EQuitDecision;
	using GTArcade::FStatusBeacon;

	FStatusBeacon::FIn GTASIn(double Now, const char* State, bool bInput = false, bool bAttract = false)
	{
		FStatusBeacon::FIn In;
		In.NowSeconds = Now;
		In.bHaveFlow = true;
		In.State = State;
		In.bOnWall = std::string(State) == "Wall";
		In.bAttract = bAttract;
		In.bInputActivity = bInput;
		return In;
	}

	/** Ticks the beacon four times a second from From to To in one state (a quarter is exact in binary, so the 1 s and 10 s periods land on a tick); returns how many status
	 *  writes, flag polls and exits it asked for. */
	struct FGTASCount { int Writes = 0; int Polls = 0; int Exits = 0; };
	FGTASCount GTASRun(FStatusBeacon& B, double From, double To, const char* State, bool bAttract = false)
	{
		FGTASCount N;
		for (double T = From; T < To - 1e-9; T += 0.25)
		{
			const FStatusBeacon::FOut Out = B.Tick(GTASIn(T, State, false, bAttract));
			N.Writes += Out.bWriteStatus ? 1 : 0;
			N.Polls += Out.bPollQuitFlag ? 1 : 0;
			N.Exits += Out.bExitNow ? 1 : 0;
		}
		return N;
	}

	const long long kNow = 1796699702;   // 2026-12-08T03:15:02Z, 22:15 Eastern the evening before

	std::string GTASFlag(long long MinIdle = 600, long long Utc = kNow) { return GTArcade::FormatQuitFlag("update", MinIdle, Utc); }
}

GT_TEST(arcade_status_constants_match_the_written_contract)
{
	GT_CHECK(std::string(GTArcade::kStatusFileName) == "arcade_status.json");
	GT_CHECK(std::string(GTArcade::kQuitFlagFileName) == "arcade_quit.flag");
	GT_CHECK(GTArcade::kStatusWriteSeconds == 10.0);          // a few times a minute
	GT_CHECK(GTArcade::kQuitPollSeconds == 1.0);
	GT_CHECK(GTArcade::kQuitMinIdleFloorSeconds == 120.0);    // "nobody has touched it for a few minutes", whatever the flag says
	GT_CHECK(GTArcade::kQuitFlagMaxAgeSeconds == 120.0);
	GT_CHECK(GTArcade::kQuitArmedMaxSeconds == 900.0);
}

GT_TEST(arcade_status_utc_text_is_iso_8601_for_known_instants)
{
	GT_CHECK(GTArcade::FormatUtcIso8601(0) == "1970-01-01T00:00:00Z");
	GT_CHECK(GTArcade::FormatUtcIso8601(-1) == "1969-12-31T23:59:59Z");
	GT_CHECK(GTArcade::FormatUtcIso8601(951782400) == "2000-02-29T00:00:00Z");      // a leap day in a century year
	GT_CHECK(GTArcade::FormatUtcIso8601(1709251199) == "2024-02-29T23:59:59Z");
	GT_CHECK(GTArcade::FormatUtcIso8601(1796699702) == "2026-12-08T03:15:02Z");
	GT_CHECK(GTArcade::FormatUtcIso8601(1798761599) == "2026-12-31T23:59:59Z");
	GT_CHECK(GTArcade::FormatUtcIso8601(1798761600) == "2027-01-01T00:00:00Z");
	GT_CHECK(GTArcade::FormatUtcIso8601(4107585600LL) == "2100-03-01T12:00:00Z");   // 2100 is not a leap year
}

GT_TEST(arcade_status_json_is_one_line_with_every_field_the_launcher_reads)
{
	GTArcade::FStatus S;
	S.Pid = 4242;
	S.UtcUnix = kNow;
	S.State = "Wall";
	S.bOnWall = true;
	S.IdleSeconds = 734.9;
	S.UptimeSeconds = 3600.2;
	S.bQuitPoll = true;
	const std::string Json = GTArcade::FormatStatusJson(S);
	GT_CHECK(Json == "{\"schema\":1,\"pid\":4242,\"utc\":\"2026-12-08T03:15:02Z\",\"utc_unix\":1796699702,\"state\":\"Wall\",\"on_wall\":true,\"attract\":false,\"session\":false,"
		"\"loading\":false,\"idle_seconds\":734,\"uptime_seconds\":3600,\"quit_poll\":true,\"quit_armed\":false,\"last_quit\":\"none\"}\n");
	GT_CHECK(Json.find('\n') == Json.size() - 1);   // one line
	// Text that could break the JSON is escaped, never passed through.
	S.State = "Wa\"ll\\\x01";
	S.LastQuit = "x\ny";
	const std::string Odd = GTArcade::FormatStatusJson(S);
	GT_CHECK(Odd.find("\"state\":\"Wa\\\"ll\\\\\\u0001\"") != std::string::npos);
	GT_CHECK(Odd.find("\"last_quit\":\"x\\u000ay\"") != std::string::npos);
	// Negative clocks (a host that ticked backwards) are written as 0, never as a negative idle time.
	S.IdleSeconds = -5.0;
	GT_CHECK(GTArcade::FormatStatusJson(S).find("\"idle_seconds\":0,") != std::string::npos);
}

GT_TEST(arcade_quit_flag_parses_the_launchers_line_and_round_trips)
{
	const GTArcade::FQuitRequest R = GTArcade::ParseQuitFlag(GTASFlag());
	GT_CHECK(R.bValid);
	GT_CHECK(R.Reason == "update");
	GT_CHECK(R.MinIdleSeconds == 600.0);
	GT_CHECK(R.UtcUnix == kNow);
	// Any order, tabs, a UTF-8 byte-order mark, Windows line ends, a second line and unknown keys are all tolerated.
	const GTArcade::FQuitRequest R2 = GTArcade::ParseQuitFlag("\xEF\xBB\xBFquit\tutc=1796699702   future_key=1 min_idle=900 reason=update \r\nsecond line utc=1");
	GT_CHECK(R2.bValid);
	GT_CHECK(R2.MinIdleSeconds == 900.0);
	GT_CHECK(R2.UtcUnix == kNow);
	// No min_idle: valid, and the game's own floor applies (DecideQuit).
	GT_CHECK(GTArcade::ParseQuitFlag("quit utc=1796699702").bValid);
	GT_CHECK(GTArcade::ParseQuitFlag("quit utc=1796699702").MinIdleSeconds == 0.0);
}

GT_TEST(arcade_quit_flag_rejects_anything_that_is_not_a_clear_request)
{
	GT_CHECK(!GTArcade::ParseQuitFlag("").bValid);
	GT_CHECK(!GTArcade::ParseQuitFlag("\n").bValid);
	GT_CHECK(!GTArcade::ParseQuitFlag("utc=1796699702 min_idle=600").bValid);            // no verb
	GT_CHECK(!GTArcade::ParseQuitFlag("stop utc=1796699702").bValid);                    // another verb
	GT_CHECK(!GTArcade::ParseQuitFlag("QUIT utc=1796699702").bValid);                    // the verb is exact
	GT_CHECK(!GTArcade::ParseQuitFlag("quit min_idle=600").bValid);                      // no time: it could not be aged
	GT_CHECK(!GTArcade::ParseQuitFlag("quit utc=soon").bValid);
	GT_CHECK(!GTArcade::ParseQuitFlag("quit utc=-5").bValid);
	GT_CHECK(!GTArcade::ParseQuitFlag("quit utc=1796699702 min_idle=1e9").bValid);       // a number that is not a plain whole number
	GT_CHECK(!GTArcade::ParseQuitFlag("quit utc=1796699702 min_idle=").bValid);
	GT_CHECK(!GTArcade::ParseQuitFlag("quit utc=99999999999999999999999").bValid);       // too long to be a time
	GT_CHECK(!GTArcade::ParseQuitFlag("{\"quit\":true,\"utc\":1796699702}").bValid);     // not our format
	GT_CHECK(!GTArcade::ParseQuitFlag(std::string(600, ' ') + "quit utc=1796699702").bValid);   // nothing past the first 512 bytes is read
	GT_CHECK(!GTArcade::ParseQuitFlag("\r\nquit utc=1796699702").bValid);                // the request is the FIRST line
}

GT_TEST(arcade_quit_is_accepted_only_unattended_untouched_and_fresh)
{
	const GTArcade::FQuitRequest R = GTArcade::ParseQuitFlag(GTASFlag());
	GT_CHECK(GTArcade::DecideQuit(R, true, 600.0, kNow) == EQuitDecision::Accept);
	GT_CHECK(GTArcade::DecideQuit(R, true, 5000.0, kNow + 30) == EQuitDecision::Accept);
	// A visitor's session: never, however long ago the last button was (a mission, a menu, a result screen).
	GT_CHECK(GTArcade::DecideQuit(R, false, 5000.0, kNow) == EQuitDecision::Session);
	// Touched too recently for the launcher's rule.
	GT_CHECK(GTArcade::DecideQuit(R, true, 599.0, kNow) == EQuitDecision::Busy);
	GT_CHECK(GTArcade::DecideQuit(R, true, 0.0, kNow) == EQuitDecision::Busy);
	// A request written long ago (a launcher that died) or dated in the future (a clock that jumped) is stale.
	GT_CHECK(GTArcade::DecideQuit(R, true, 5000.0, kNow + 121) == EQuitDecision::Stale);
	GT_CHECK(GTArcade::DecideQuit(R, true, 5000.0, kNow - 121) == EQuitDecision::Stale);
	GT_CHECK(GTArcade::DecideQuit(R, true, 5000.0, kNow + 120) == EQuitDecision::Accept);
	// Rubbish is refused before anything else.
	GT_CHECK(GTArcade::DecideQuit(GTArcade::ParseQuitFlag("please quit"), true, 5000.0, kNow) == EQuitDecision::Malformed);
	GT_CHECK(std::string(GTArcade::QuitDecisionName(EQuitDecision::Accept)) == "armed");
	GT_CHECK(std::string(GTArcade::QuitDecisionName(EQuitDecision::Session)) == "declined-session");
	GT_CHECK(std::string(GTArcade::QuitDecisionName(EQuitDecision::Busy)) == "declined-busy");
	GT_CHECK(std::string(GTArcade::QuitDecisionName(EQuitDecision::Stale)) == "declined-stale");
	GT_CHECK(std::string(GTArcade::QuitDecisionName(EQuitDecision::Malformed)) == "declined-malformed");
}

GT_TEST(arcade_quit_floor_holds_even_when_the_flag_asks_for_less)
{
	// A flag that asks for no idle time at all (a bug, or somebody's test) still cannot close a game that was touched two minutes ago or less.
	const GTArcade::FQuitRequest Zero = GTArcade::ParseQuitFlag(GTASFlag(0));
	GT_CHECK(Zero.bValid);
	GT_CHECK(GTArcade::DecideQuit(Zero, true, 0.0, kNow) == EQuitDecision::Busy);
	GT_CHECK(GTArcade::DecideQuit(Zero, true, 119.9, kNow) == EQuitDecision::Busy);
	GT_CHECK(GTArcade::DecideQuit(Zero, true, 120.0, kNow) == EQuitDecision::Accept);
	// A larger request wins over the floor.
	const GTArcade::FQuitRequest Long = GTArcade::ParseQuitFlag(GTASFlag(900));
	GT_CHECK(GTArcade::DecideQuit(Long, true, 899.0, kNow) == EQuitDecision::Busy);
	GT_CHECK(GTArcade::DecideQuit(Long, true, 900.0, kNow) == EQuitDecision::Accept);
}

GT_TEST(arcade_status_is_written_at_once_then_every_ten_seconds_and_on_every_change)
{
	FStatusBeacon B;
	FStatusBeacon::FIn Start;
	Start.NowSeconds = 100.0;                                  // the flow does not exist yet
	GT_CHECK(B.Tick(Start).bWriteStatus);                      // the first tick writes: the launcher sees the process is alive
	GT_CHECK(B.MakeStatus(1, kNow).State == "Starting");
	GT_CHECK(!B.MakeStatus(1, kNow).bOnWall);
	GT_CHECK(B.Tick(GTASIn(100.25, "Wall")).bWriteStatus);     // the flow appeared: a change, written at once
	const FGTASCount Minute = GTASRun(B, 100.5, 160.5, "Wall");
	GT_CHECK_EQ(Minute.Writes, 6);                             // six a minute while nothing changes
	GT_CHECK(B.Tick(GTASIn(160.5, "Choose")).bWriteStatus);    // Start was pressed: the launcher knows within one tick
	GT_CHECK(!B.Tick(GTASIn(160.75, "Choose")).bWriteStatus);
	FStatusBeacon::FIn Loading = GTASIn(161.0, "Choose");
	Loading.bLoading = true;
	GT_CHECK(B.Tick(Loading).bWriteStatus);                    // so is the loading screen
}

GT_TEST(arcade_quit_flag_is_looked_for_once_a_second_while_unattended_and_never_in_a_session)
{
	FStatusBeacon B;
	FStatusBeacon::FIn Start;
	Start.NowSeconds = 0.0;
	GT_CHECK(!B.Tick(Start).bPollQuitFlag);                    // starting: no flow, no look
	const FGTASCount Wall = GTASRun(B, 0.25, 60.25, "Wall");
	GT_CHECK_EQ(Wall.Polls, 60);                               // once a second on the Wall
	GT_CHECK(B.MakeStatus(1, kNow).bQuitPoll);
	// The attract flight (the Wall's own demo, nobody flying) is looked at too: an unattended cabinet is in one almost all night.
	for (const char* State : {"Drop", "Launch", "Fly", "Scan", "Debrief"})
	{
		FStatusBeacon Attract;
		const FGTASCount N = GTASRun(Attract, 0.0, 30.0, State, true);
		GT_CHECK_MSG(N.Polls == 30, "attract %s polled %d time(s)", State, N.Polls);
		GT_CHECK(Attract.MakeStatus(1, kNow).bAttract && !Attract.MakeStatus(1, kNow).bSession);
	}
	// A visitor's session never looks, in any state.
	for (const char* State : {"Choose", "Drop", "Brief", "Launch", "Fly", "Acquire", "Scan", "Debrief", "Recap"})
	{
		FStatusBeacon Other;
		const FGTASCount N = GTASRun(Other, 0.0, 30.0, State);
		GT_CHECK_MSG(N.Polls == 0, "%s polled %d time(s)", State, N.Polls);
		GT_CHECK(!Other.MakeStatus(1, kNow).bQuitPoll);
		GT_CHECK(Other.MakeStatus(1, kNow).bSession);
	}
}

GT_TEST(arcade_idle_clock_counts_from_the_last_touch_and_a_session_holds_it_at_zero)
{
	FStatusBeacon B;
	GTASRun(B, 0.0, 400.0, "Wall");
	GT_CHECK_NEAR(B.IdleSeconds(), 399.75, 1e-6);              // untouched since the game started
	B.Tick(GTASIn(400.0, "Wall", true));                       // somebody nudged the stick
	GT_CHECK_NEAR(B.IdleSeconds(), 0.0, 1e-9);
	GTASRun(B, 400.25, 430.0, "Wall");
	GT_CHECK_NEAR(B.IdleSeconds(), 29.75, 1e-6);
	// A visitor's session: the clock stays at zero for all of it, with or without input (a hands-off stretch of a flight is still a visitor's flight).
	for (const char* State : {"Choose", "Brief", "Drop", "Launch", "Fly", "Acquire", "Scan", "Debrief", "Recap"})
	{
		B.Tick(GTASIn(431.0, State));
		GT_CHECK_MSG(B.IdleSeconds() == 0.0, "idle %.1f in %s", B.IdleSeconds(), State);
		GT_CHECK(B.IsSession());
	}
	GTASRun(B, 431.25, 700.0, "Fly");
	GT_CHECK_NEAR(B.IdleSeconds(), 0.0, 1e-9);
	// Back on the Wall the count starts from the moment the session ended, not from the last button.
	GTASRun(B, 700.0, 760.0, "Wall");
	GT_CHECK_NEAR(B.IdleSeconds(), 60.0, 1e-6);
	GT_CHECK(!B.IsSession());
}

GT_TEST(arcade_idle_clock_runs_on_through_the_attract_flight)
{
	// Nobody is there: the Wall waits 5 minutes, flies a demo by itself and comes back. That must not look like a visitor, or the cabinet would never be idle for 10 minutes.
	FStatusBeacon B;
	GTASRun(B, 0.0, 300.0, "Wall");
	GTASRun(B, 300.0, 480.0, "Fly", true);
	GT_CHECK_NEAR(B.IdleSeconds(), 479.75, 1e-6);
	GT_CHECK(!B.IsSession());
	GT_CHECK(B.IsUnattended());
	GT_CHECK(B.MakeStatus(1, kNow).bAttract);
	GTASRun(B, 480.0, 620.0, "Wall");
	GT_CHECK(B.IdleSeconds() > 600.0);
	// A visitor who interrupts the demo touched a control: the clock restarts.
	B.Tick(GTASIn(620.0, "Fly", true, true));
	GT_CHECK_NEAR(B.IdleSeconds(), 0.0, 1e-9);
}

GT_TEST(arcade_quit_request_on_a_resting_wall_is_accepted_and_the_game_leaves_on_the_next_tick)
{
	// The attract demo switched off (AUTOPLAY AFTER = 0): the Wall rests, the flag is seen there and the game leaves at once.
	FStatusBeacon B;
	GTASRun(B, 0.0, 700.0, "Wall");
	GT_CHECK(B.OnQuitFlag(GTASFlag(), kNow + 1) == EQuitDecision::Accept);
	GT_CHECK(B.IsArmed());
	GT_CHECK(B.MakeStatus(7, kNow + 1).bQuitArmed);
	GT_CHECK(B.MakeStatus(7, kNow + 1).LastQuit == "armed");
	const FStatusBeacon::FOut Out = B.Tick(GTASIn(700.0, "Wall"));
	GT_CHECK(Out.bExitNow);
	GT_CHECK(!Out.bPollQuitFlag);
	GT_CHECK(!B.IsArmed());
	const GTArcade::FStatus Exit = B.MakeExitStatus(7, kNow + 2);
	GT_CHECK(Exit.State == "Exiting");
	GT_CHECK(!Exit.bOnWall && !Exit.bQuitPoll && !Exit.bQuitArmed);
	GT_CHECK(Exit.LastQuit == "honoured");
	GT_CHECK(GTArcade::FormatStatusJson(Exit).find("\"state\":\"Exiting\"") != std::string::npos);
	GT_CHECK(!B.Tick(GTASIn(700.25, "Wall")).bExitNow);        // once
}

GT_TEST(arcade_quit_request_during_an_attract_flight_waits_for_the_wall)
{
	// The usual night: the request arrives while the demo is in the air. The game takes it, flies on, and leaves on the single Wall frame between two demos.
	FStatusBeacon B;
	GTASRun(B, 0.0, 300.0, "Wall");
	GTASRun(B, 300.0, 700.0, "Fly", true);
	GT_CHECK(B.OnQuitFlag(GTASFlag(), kNow) == EQuitDecision::Accept);
	const FGTASCount Air = GTASRun(B, 700.0, 760.0, "Fly", true);
	GT_CHECK_EQ(Air.Exits, 0);                                 // never out of the air
	GT_CHECK_EQ(Air.Polls, 0);                                 // and it stops looking: the answer is given
	GT_CHECK_EQ(GTASRun(B, 760.0, 768.0, "Scan", true).Exits, 0);
	GT_CHECK_EQ(GTASRun(B, 768.0, 773.0, "Debrief", true).Exits, 0);
	GT_CHECK(B.IsArmed());
	GT_CHECK(B.Tick(GTASIn(773.0, "Wall")).bExitNow);          // one frame of Wall is enough
	GT_CHECK(B.GetLastQuit() == "honoured");
}

GT_TEST(arcade_quit_request_is_dropped_the_moment_somebody_touches_the_cabinet)
{
	// Accepted during the demo; then a visitor walks up and moves the stick (which also ends the demo). They never see the game close.
	FStatusBeacon B;
	GTASRun(B, 0.0, 300.0, "Wall");
	GTASRun(B, 300.0, 700.0, "Fly", true);
	GT_CHECK(B.OnQuitFlag(GTASFlag(), kNow) == EQuitDecision::Accept);
	const FStatusBeacon::FOut Touch = B.Tick(GTASIn(701.0, "Fly", true, true));
	GT_CHECK(!Touch.bExitNow);
	GT_CHECK(Touch.bWriteStatus);                              // the launcher is told at once
	GT_CHECK(!B.IsArmed());
	GT_CHECK(B.GetLastQuit() == "declined-touched");
	GT_CHECK_EQ(GTASRun(B, 701.25, 705.0, "Choose").Exits, 0);
	GT_CHECK_EQ(GTASRun(B, 705.0, 1400.0, "Wall").Exits, 0);   // not later either: a new request is needed
	// A session that starts without a counted touch (the pointer, a script) drops it just the same.
	FStatusBeacon B2;
	GTASRun(B2, 0.0, 700.0, "Wall");
	GT_CHECK(B2.OnQuitFlag(GTASFlag(), kNow) == EQuitDecision::Accept);
	GT_CHECK(!B2.Tick(GTASIn(700.0, "Choose")).bExitNow);
	GT_CHECK(B2.GetLastQuit() == "declined-touched");
	GT_CHECK(!B2.Tick(GTASIn(700.25, "Wall")).bExitNow);
}

GT_TEST(arcade_quit_request_lapses_when_no_wall_comes_within_fifteen_minutes)
{
	FStatusBeacon B;
	GTASRun(B, 0.0, 300.0, "Wall");
	GTASRun(B, 300.0, 700.0, "Fly", true);
	GT_CHECK(B.OnQuitFlag(GTASFlag(), kNow) == EQuitDecision::Accept);
	GT_CHECK_EQ(GTASRun(B, 700.0, 1599.0, "Fly", true).Exits, 0);
	GT_CHECK(B.IsArmed());
	GTASRun(B, 1599.0, 1602.0, "Fly", true);
	GT_CHECK(!B.IsArmed());
	GT_CHECK(B.GetLastQuit() == "declined-timeout");
	GT_CHECK(!B.Tick(GTASIn(1602.0, "Wall")).bExitNow);
}

GT_TEST(arcade_quit_request_loses_to_a_player_who_touched_the_cabinet_a_moment_ago)
{
	// The launcher read "Wall, idle 11 minutes" and wrote the flag; in the same second somebody walked up and moved the stick. The game's own check is the one that counts.
	FStatusBeacon B;
	GTASRun(B, 0.0, 700.0, "Wall");
	B.Tick(GTASIn(700.0, "Wall", true));
	const FStatusBeacon::FOut Out = B.Tick(GTASIn(701.0, "Wall"));
	GT_CHECK(Out.bPollQuitFlag);
	GT_CHECK(B.OnQuitFlag(GTASFlag(), kNow) == EQuitDecision::Busy);
	GT_CHECK(!B.IsArmed());
	GT_CHECK(B.MakeStatus(7, kNow).LastQuit == "declined-busy");
	GT_CHECK(B.Tick(GTASIn(701.25, "Wall")).bWriteStatus);     // the refusal is written at once, so the launcher backs off without waiting
	// And if they pressed Start instead, the game is in their session: it does not even look, and a flag handed to it anyway is refused.
	B.Tick(GTASIn(702.0, "Choose", true));
	GT_CHECK(!B.Tick(GTASIn(703.25, "Choose")).bPollQuitFlag);
	GT_CHECK(B.OnQuitFlag(GTASFlag(), kNow) == EQuitDecision::Session);
	GT_CHECK_EQ(GTASRun(B, 703.5, 720.0, "Choose").Exits, 0);
}

GT_TEST(arcade_quit_floor_can_only_be_lowered_by_the_host_never_by_the_flag)
{
	FStatusBeacon B;
	GTASRun(B, 0.0, 40.0, "Wall");
	GT_CHECK(B.OnQuitFlag(GTASFlag(0), kNow) == EQuitDecision::Busy);      // 40 s idle, the floor is 120 s
	B.QuitFloorSeconds = 30.0;                                             // -GTArcadeQuitFloor (tests of the whole cycle only)
	GT_CHECK(B.OnQuitFlag(GTASFlag(600), kNow) == EQuitDecision::Busy);    // the launcher's own rule still holds
	GT_CHECK(B.OnQuitFlag(GTASFlag(0), kNow) == EQuitDecision::Accept);
}

GT_TEST(arcade_activity_ignores_a_stuck_button_a_resting_trackball_and_a_worn_stick)
{
	GTArcade::FActivityTally T;
	double Now = 0.0;
	GT_CHECK(!T.Consume(Now));
	T.Press();
	GT_CHECK(T.Consume(Now += 0.016));
	GT_CHECK(!T.Consume(Now += 0.016));                        // each frame starts clean
	for (int I = 0; I < 50; ++I) { T.Press(true); }            // a held (or stuck) button repeating
	GT_CHECK(!T.Consume(Now += 0.016));
	// A resting ball on a shaking cabinet: a pixel now and then never adds up, because the sum is dropped every quarter of a second.
	bool bJitter = false;
	for (int Frame = 0; Frame < 600; ++Frame)
	{
		if (Frame % 20 == 0) { T.Pointer(1.0, 0.0); }
		bJitter = T.Consume(Now += 0.016) || bJitter;
	}
	GT_CHECK(!bJitter);
	// A hand on the ball: two or three pixels a frame add up to a touch within a few frames.
	bool bHand = false;
	for (int Frame = 0; Frame < 8; ++Frame)
	{
		T.Pointer(2.0, -1.0);
		bHand = T.Consume(Now += 0.016) || bHand;
	}
	GT_CHECK(bHand);
	T.Analog(-0.3);                                            // a worn stick resting off-centre
	GT_CHECK(!T.Consume(Now += 0.016));
	T.Analog(-0.8);
	GT_CHECK(T.Consume(Now += 0.016));
}

GT_TEST(arcade_status_follows_the_real_flow_and_the_game_leaves_only_on_the_wall)
{
	// The real state machine drives the beacon exactly as the subsystem does (state name, Wall or not, attract flight or not), through a visitor's session, the 5 minute wait,
	// and attract flights that follow each other with a single tick of Wall between them, as in the cabinet's logs.
	FGTFlowController C;
	C.Config.bWallAnyButtonStarts = true;
	C.Config.bModeSelect = true;
	C.Config.IdleReturnSeconds = 300.0;
	C.Config.IdleAttractSeconds = 300.0;
	C.SetFinishedAircraft({EGTAircraftId::Petrel, EGTAircraftId::Halcyon});
	C.Reset();
	FStatusBeacon B;
	double Now = 0.0;
	bool bFlagOnDisk = false, bPolledInSession = false, bExited = false;
	int AttractFlights = 0, WallTicksBetweenFlights = 0, ExitTick = -1, Tick = 0;
	EGTFlowState ExitState = EGTFlowState::Fly, Prev = EGTFlowState::Wall;
	EQuitDecision LastDecision = EQuitDecision::Malformed;
	const auto Step = [&](const FGTFlowInput& In, bool bTouch)
	{
		FGTFlowHostStatus Host;
		Host.bMissionReady = true;                              // the attract mission loads; its flight ends at the flow's own hard cap
		C.Tick(1.0, In, Host);
		Now += 1.0;
		++Tick;
		const EGTFlowState S = C.GetState();
		if (S != Prev && Prev == EGTFlowState::Wall && C.IsAttractDemo()) { ++AttractFlights; }
		if (S == EGTFlowState::Wall && AttractFlights > 0) { ++WallTicksBetweenFlights; }
		Prev = S;
		FStatusBeacon::FIn BIn;
		BIn.NowSeconds = Now;
		BIn.bHaveFlow = true;
		BIn.State = GTFlowStateName(S);
		BIn.bOnWall = S == EGTFlowState::Wall;
		BIn.bAttract = C.IsAttractDemo();
		BIn.bInputActivity = bTouch;
		const FStatusBeacon::FOut Out = B.Tick(BIn);
		if (Out.bPollQuitFlag)
		{
			if (B.IsSession()) { bPolledInSession = true; }
			if (bFlagOnDisk) { bFlagOnDisk = false; LastDecision = B.OnQuitFlag(GTASFlag(), kNow); }
		}
		if (Out.bExitNow && !bExited) { bExited = true; ExitState = S; ExitTick = Tick; }
	};
	// A visitor presses Start, looks at the mode cards and walks away; the screen returns to the Wall after 5 minutes.
	Step(FGTFlowInput(), false);
	FGTFlowInput Start;
	Start.bStartPress = true;
	Step(Start, true);
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	GT_CHECK(B.IsSession());
	bFlagOnDisk = true;                                         // a flag written during their session lies there unread
	for (int I = 0; I < 310 && C.GetState() != EGTFlowState::Wall; ++I) { Step(FGTFlowInput(), false); }
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	GT_CHECK(!bPolledInSession);
	GT_CHECK(B.IdleSeconds() <= 1.0);                           // the walk-away itself was still their session
	Step(FGTFlowInput(), false);                                // on the Wall the flag is read: too soon after the visitor
	GT_CHECK(!bFlagOnDisk);
	GT_CHECK(LastDecision == EQuitDecision::Busy);
	// Nobody comes. The launcher's rule: unattended and untouched for 600 s, then it writes the flag.
	int ArmedTick = -1;
	for (int I = 0; I < 3000 && !bExited; ++I)
	{
		if (ArmedTick < 0 && !bFlagOnDisk && !B.IsArmed() && B.IsUnattended() && B.IdleSeconds() >= 600.0) { bFlagOnDisk = true; }
		Step(FGTFlowInput(), false);
		if (ArmedTick < 0 && B.IsArmed()) { ArmedTick = Tick; GT_CHECK(LastDecision == EQuitDecision::Accept); }
		if (C.GetState() != EGTFlowState::Wall) { GT_CHECK(C.IsAttractDemo()); }   // the only way off the Wall without a touch
	}
	GT_CHECK(bExited);
	GT_CHECK(ExitState == EGTFlowState::Wall);                  // the game left on the Wall, and nowhere else
	GT_CHECK(AttractFlights >= 2);                              // by then the Wall had started its demo flights
	GT_CHECK(ArmedTick > 0 && ExitTick >= ArmedTick);
	GT_CHECK(ExitTick - ArmedTick <= static_cast<int>(GTArcade::kQuitArmedMaxSeconds));
	GT_CHECK(!bPolledInSession);
	GT_CHECK(B.GetLastQuit() == "honoured");
	GT_INFO("attract flights before the exit: %d, Wall ticks between them: %d, request accepted at tick %d, game left at tick %d on %s", AttractFlights, WallTicksBetweenFlights, ArmedTick, ExitTick, GTFlowStateName(ExitState));
}
