#pragma once

// TERRAIN RUN ARCADE: the status beacon and the quit request that let the cabinet update itself overnight without a player ever seeing it (the contract is written down in
// Docs/GroundTruth/ARCADE_RELEASE.md, "Never mid-play"). Plain C++, header-only, no Unreal types, tested in GroundTruthTests/Test_ArcadeStatus.cpp. The Unreal side (the files,
// the clock, the input events and the exit) is Arcade/GTArcadeStatusSubsystem.*.
//
// The game writes Saved/arcade_status.json a few times a minute (the state, the seconds since anybody touched it, the UTC time). The launcher's updater reads it inside its night
// window; when it says nobody has used the cabinet for long enough, the updater writes Saved/arcade_quit.flag. The game looks for that file only while it is UNATTENDED (on the
// Wall, or flying the attract demo that the Wall starts by itself), checks the request against its own state at that instant, and then leaves by itself, and ONLY ON THE WALL: a
// request that arrives during an attract flight is held until that flight has landed back on the Wall. Any touch in between cancels it. The game is never killed for an update, so
// a player who walks up in the last second always wins.
//
// Why the attract flight counts (measured in this PC's game logs, 2026-12-07): after a visitor's session the Wall waits 5 minutes and then starts an attract flight, and after an
// attract flight the next one starts within a tenth of a second (192 of 192 cases). An unattended cabinet is therefore on the Wall for one frame every minute or two, and a rule
// that looked only at a resting Wall would never update it.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace GTArcade
{
	inline constexpr const char* kStatusFileName = "arcade_status.json";   // in the game's Saved folder
	inline constexpr const char* kQuitFlagFileName = "arcade_quit.flag";   // in the game's Saved folder, written by the launcher
	inline constexpr int kStatusSchema = 1;
	/** "A few times a minute": the status is rewritten this often, and at once whenever the state changes. */
	inline constexpr double kStatusWriteSeconds = 10.0;
	/** How often the unattended game looks for the quit flag. A visitor's session never looks at all. */
	inline constexpr double kQuitPollSeconds = 1.0;
	/** The game never accepts a request sooner than this after the last touch, whatever the flag asks for ("nobody has touched it for a few minutes"). */
	inline constexpr double kQuitMinIdleFloorSeconds = 120.0;
	/** A request older (or newer) than this against the game's own clock is stale: a launcher that died after writing it must not close a later game. */
	inline constexpr double kQuitFlagMaxAgeSeconds = 120.0;
	/** An accepted request waits at most this long for the attract flight to land on the Wall; then it lapses (the launcher asks again on another night). */
	inline constexpr double kQuitArmedMaxSeconds = 900.0;
	/** Trackball and mouse: this many pixels of travel between two beacon ticks count as a touch; less is a resting ball on a shaking cabinet. */
	inline constexpr double kPointerTravelPixels = 8.0;
	/** A stick or trigger pushed past this is a touch (a worn stick that rests off-centre is not). */
	inline constexpr double kAnalogActivity = 0.5;

	/** "2026-12-08T03:15:02Z" from seconds since 1970 (UTC). Own arithmetic, so it does not depend on the C runtime's time zone state. */
	inline std::string FormatUtcIso8601(long long UtcUnix)
	{
		long long Days = UtcUnix / 86400;
		long long Rem = UtcUnix % 86400;
		if (Rem < 0) { Rem += 86400; --Days; }
		// Civil date from a day count (the well-known era arithmetic; day 0 is 1970-01-01).
		const long long Z = Days + 719468;
		const long long Era = (Z >= 0 ? Z : Z - 146096) / 146097;
		const long long Doe = Z - Era * 146097;
		const long long Yoe = (Doe - Doe / 1460 + Doe / 36524 - Doe / 146096) / 365;
		const long long Doy = Doe - (365 * Yoe + Yoe / 4 - Yoe / 100);
		const long long Mp = (5 * Doy + 2) / 153;
		const long long Day = Doy - (153 * Mp + 2) / 5 + 1;
		const long long Month = Mp < 10 ? Mp + 3 : Mp - 9;
		const long long Year = Yoe + Era * 400 + (Month <= 2 ? 1 : 0);
		char Buf[40];
		std::snprintf(Buf, sizeof(Buf), "%04lld-%02lld-%02lldT%02lld:%02lld:%02lldZ", Year, Month, Day, Rem / 3600, (Rem % 3600) / 60, Rem % 60);
		return Buf;
	}

	/** What one status file says. */
	struct FStatus
	{
		int Schema = kStatusSchema;
		long long Pid = 0;
		long long UtcUnix = 0;
		/** The flow state's own name ("Wall", "Choose", "Drop", "Brief", "Launch", "Fly", "Acquire", "Scan", "Debrief", "Recap"), "Starting" before the flow exists and
		 *  "Exiting" in the last file of an orderly exit. */
		std::string State = "Starting";
		bool bOnWall = false;
		bool bAttract = false;       // the idle attract flight: it plays by itself, nobody is flying
		bool bSession = false;       // a visitor's session: every state but the Wall, unless it is the attract flight
		bool bLoading = false;       // the loading screen is up
		double IdleSeconds = 0.0;    // since the last touch (a key, a button, a stick, the trackball) or the last moment of a visitor's session, whichever is later
		double UptimeSeconds = 0.0;
		bool bQuitPoll = false;      // the game is looking for the quit flag now (unattended only)
		bool bQuitArmed = false;     // a request was accepted: the game leaves the next time it is on the Wall, unless somebody touches it first
		std::string LastQuit = "none";   // what became of the last quit request this process saw: "armed", "honoured" or "declined-..."
		double FNameMb = 0.0;        // 2026-12-15: size of the engine's FName string table (it is never freed); 0 = not measured, then the field is left out of the file
		bool bRestartNeeded = false; // the FName table passed its limit and the game is leaving on its own so the launcher can start a fresh one
	};

	inline std::string JsonEscape(const std::string& In)
	{
		std::string Out;
		Out.reserve(In.size() + 2);
		for (const char C : In)
		{
			const unsigned char U = static_cast<unsigned char>(C);
			if (C == '"' || C == '\\') { Out.push_back('\\'); Out.push_back(C); }
			else if (U < 0x20) { char Buf[8]; std::snprintf(Buf, sizeof(Buf), "\\u%04x", static_cast<unsigned>(U)); Out += Buf; }
			else { Out.push_back(C); }
		}
		return Out;
	}

	/** One line of JSON and a line feed. Whole seconds: nobody needs more, and the file then changes only when something did. */
	inline std::string FormatStatusJson(const FStatus& S)
	{
		const long long Idle = S.IdleSeconds > 0.0 ? static_cast<long long>(S.IdleSeconds) : 0;
		const long long Up = S.UptimeSeconds > 0.0 ? static_cast<long long>(S.UptimeSeconds) : 0;
		std::string Out = "{";
		Out += "\"schema\":" + std::to_string(S.Schema);
		Out += ",\"pid\":" + std::to_string(S.Pid);
		Out += ",\"utc\":\"" + FormatUtcIso8601(S.UtcUnix) + "\"";
		Out += ",\"utc_unix\":" + std::to_string(S.UtcUnix);
		Out += ",\"state\":\"" + JsonEscape(S.State) + "\"";
		Out += std::string(",\"on_wall\":") + (S.bOnWall ? "true" : "false");
		Out += std::string(",\"attract\":") + (S.bAttract ? "true" : "false");
		Out += std::string(",\"session\":") + (S.bSession ? "true" : "false");
		Out += std::string(",\"loading\":") + (S.bLoading ? "true" : "false");
		Out += ",\"idle_seconds\":" + std::to_string(Idle);
		Out += ",\"uptime_seconds\":" + std::to_string(Up);
		Out += std::string(",\"quit_poll\":") + (S.bQuitPoll ? "true" : "false");
		Out += std::string(",\"quit_armed\":") + (S.bQuitArmed ? "true" : "false");
		Out += ",\"last_quit\":\"" + JsonEscape(S.LastQuit) + "\"";
		if (S.FNameMb > 0.0) { char Buf[32]; std::snprintf(Buf, sizeof(Buf), "%.1f", S.FNameMb); Out += std::string(",\"fname_mb\":") + Buf; }
		if (S.bRestartNeeded) { Out += ",\"restart_needed\":true"; }
		Out += "}\n";
		return Out;
	}

	/** The launcher's request, one line of text: "quit reason=update min_idle=600 utc=1796699702". The first word is the verb; the rest are key=value in any order; keys this
	 *  build does not know are ignored. utc (seconds since 1970, the launcher's clock, which is this PC's clock) is required, so a request can always be aged. */
	struct FQuitRequest
	{
		bool bValid = false;
		std::string Reason;
		double MinIdleSeconds = 0.0;   // the launcher's own rule (600 s by default); the game applies the larger of this and its floor
		long long UtcUnix = 0;
	};

	namespace StatusDetail
	{
		inline bool ParseWholeNumber(const std::string& Text, long long& Out)
		{
			if (Text.empty() || Text.size() > 18) { return false; }
			long long V = 0;
			for (const char C : Text)
			{
				if (C < '0' || C > '9') { return false; }
				V = V * 10 + (C - '0');
			}
			Out = V;
			return true;
		}
	}

	inline FQuitRequest ParseQuitFlag(const std::string& TextIn)
	{
		FQuitRequest R;
		std::string Text = TextIn.substr(0, 512);   // a request is one short line; anything longer is not one
		if (Text.size() >= 3 && static_cast<unsigned char>(Text[0]) == 0xEF && static_cast<unsigned char>(Text[1]) == 0xBB && static_cast<unsigned char>(Text[2]) == 0xBF) { Text.erase(0, 3); }
		const size_t Eol = Text.find_first_of("\r\n");
		if (Eol != std::string::npos) { Text.erase(Eol); }
		bool bVerb = false, bUtc = false, bBad = false;
		size_t I = 0;
		int Word = 0;
		while (I < Text.size())
		{
			while (I < Text.size() && (Text[I] == ' ' || Text[I] == '\t')) { ++I; }
			size_t J = I;
			while (J < Text.size() && Text[J] != ' ' && Text[J] != '\t') { ++J; }
			if (J == I) { break; }
			const std::string Token = Text.substr(I, J - I);
			I = J;
			if (Word++ == 0) { bVerb = Token == "quit"; continue; }
			const size_t Eq = Token.find('=');
			if (Eq == std::string::npos) { continue; }
			const std::string Key = Token.substr(0, Eq);
			const std::string Value = Token.substr(Eq + 1);
			long long N = 0;
			if (Key == "reason") { R.Reason = Value; }
			else if (Key == "min_idle") { if (StatusDetail::ParseWholeNumber(Value, N)) { R.MinIdleSeconds = static_cast<double>(N); } else { bBad = true; } }
			else if (Key == "utc") { if (StatusDetail::ParseWholeNumber(Value, N)) { R.UtcUnix = N; bUtc = true; } else { bBad = true; } }
		}
		R.bValid = bVerb && bUtc && !bBad;
		return R;
	}

	/** The line the launcher writes (the PowerShell updater writes the same text; this copy is what the tests round-trip). */
	inline std::string FormatQuitFlag(const std::string& Reason, long long MinIdleSeconds, long long UtcUnix)
	{
		return "quit reason=" + Reason + " min_idle=" + std::to_string(MinIdleSeconds) + " utc=" + std::to_string(UtcUnix) + "\n";
	}

	enum class EQuitDecision : uint8_t { Accept, Session, Busy, Stale, Malformed };

	inline const char* QuitDecisionName(EQuitDecision D)
	{
		switch (D)
		{
		case EQuitDecision::Accept: return "armed";
		case EQuitDecision::Session: return "declined-session";
		case EQuitDecision::Busy: return "declined-busy";
		case EQuitDecision::Stale: return "declined-stale";
		default: return "declined-malformed";
		}
	}

	/** The game's own answer to a request, from its state at this instant. Accept only when it is unattended (the Wall, or the attract flight), nobody has touched anything for
	 *  the longer of the request's own idle time and the game's floor, and the request is fresh. Accepting is not leaving: FStatusBeacon leaves on the Wall. */
	inline EQuitDecision DecideQuit(const FQuitRequest& R, bool bUnattended, double IdleSeconds, long long NowUnix, double FloorSeconds = kQuitMinIdleFloorSeconds)
	{
		if (!R.bValid) { return EQuitDecision::Malformed; }
		const double Age = static_cast<double>(NowUnix - R.UtcUnix);
		if (Age > kQuitFlagMaxAgeSeconds || Age < -kQuitFlagMaxAgeSeconds) { return EQuitDecision::Stale; }
		if (!bUnattended) { return EQuitDecision::Session; }
		const double Need = R.MinIdleSeconds > FloorSeconds ? R.MinIdleSeconds : FloorSeconds;
		if (IdleSeconds < Need) { return EQuitDecision::Busy; }
		return EQuitDecision::Accept;
	}

	/** The beacon's clockwork: when to write the status, when to look for the flag, how long the cabinet has been left alone, and when an accepted request may end the game.
	 *  The host (the Unreal subsystem, or a test) calls Tick EVERY FRAME with a steady real-time clock and does the file work it is told to: between two attract flights the
	 *  Wall lasts a single frame, and that frame is where the game leaves. */
	class FStatusBeacon
	{
	public:
		struct FIn
		{
			double NowSeconds = 0.0;          // a steady real-time clock (never game time: a paused or slowed game is still being played)
			bool bHaveFlow = false;           // the flow exists (false while the game starts)
			const char* State = "Starting";   // the flow state's name; ignored without a flow
			bool bOnWall = false;
			bool bAttract = false;
			bool bLoading = false;
			bool bInputActivity = false;      // somebody touched a control since the last tick
		};
		struct FOut
		{
			bool bWriteStatus = false;
			bool bPollQuitFlag = false;
			bool bExitNow = false;            // an accepted request met the Wall: write MakeExitStatus and leave through the engine's orderly exit
		};

		double QuitFloorSeconds = kQuitMinIdleFloorSeconds;   // tests of the whole cycle may lower it (-GTArcadeQuitFloor); the cabinet never does

		FOut Tick(const FIn& In)
		{
			FOut Out;
			if (!bStarted)
			{
				bStarted = true;
				StartSeconds = In.NowSeconds;
				LastTouchSeconds = In.NowSeconds;
			}
			Now = In.NowSeconds;
			const std::string NewState = In.bHaveFlow && In.State ? In.State : "Starting";
			const bool bNewOnWall = In.bHaveFlow && In.bOnWall;
			const bool bNewAttract = In.bHaveFlow && !In.bOnWall && In.bAttract;
			const bool bNewSession = In.bHaveFlow && !In.bOnWall && !In.bAttract;
			const bool bNewLoading = In.bHaveFlow && In.bLoading;
			// A touch, or a visitor's session in progress, restarts the idle clock. The attract flight does not: it plays by itself.
			const bool bTouched = In.bInputActivity || bNewSession;
			if (bTouched) { LastTouchSeconds = Now; }
			const bool bChanged = NewState != State || bNewOnWall != bOnWall || bNewAttract != bAttract || bNewSession != bSession || bNewLoading != bLoading;
			State = NewState;
			bOnWall = bNewOnWall;
			bAttract = bNewAttract;
			bSession = bNewSession;
			bLoading = bNewLoading;
			if (bArmed)
			{
				if (bTouched) { bArmed = false; LastQuit = "declined-touched"; bWritePending = true; }                                   // somebody came: they win
				else if (Now - ArmedSeconds > kQuitArmedMaxSeconds) { bArmed = false; LastQuit = "declined-timeout"; bWritePending = true; }
				else if (bOnWall) { bArmed = false; LastQuit = "honoured"; Out.bExitNow = true; }                                         // the only place the game leaves from
			}
			if (!bWritten || bChanged || bWritePending || Now - LastWriteSeconds >= kStatusWriteSeconds)
			{
				Out.bWriteStatus = true;
				bWritten = true;
				bWritePending = false;
				LastWriteSeconds = Now;
			}
			if (IsUnattended() && !bArmed && !Out.bExitNow && (!bPolled || Now - LastPollSeconds >= kQuitPollSeconds))
			{
				Out.bPollQuitFlag = true;
				bPolled = true;
				LastPollSeconds = Now;
			}
			return Out;
		}

		/** The poll found the flag: decide. The host deletes the file whatever the answer. Accept arms the request; the game then leaves from Tick, on the Wall. */
		EQuitDecision OnQuitFlag(const std::string& Text, long long NowUnix)
		{
			const EQuitDecision D = DecideQuit(ParseQuitFlag(Text), IsUnattended(), IdleSeconds(), NowUnix, QuitFloorSeconds);
			LastQuit = QuitDecisionName(D);
			if (D == EQuitDecision::Accept) { bArmed = true; ArmedSeconds = Now; }
			bWritePending = true;
			return D;
		}

		double IdleSeconds() const { return bStarted ? Now - LastTouchSeconds : 0.0; }
		double UptimeSeconds() const { return bStarted ? Now - StartSeconds : 0.0; }
		bool IsOnWall() const { return bOnWall; }
		bool IsSession() const { return bSession; }
		bool IsAttract() const { return bAttract; }
		/** Nobody is playing: the Wall, or the attract flight the Wall started by itself. */
		bool IsUnattended() const { return bOnWall || bAttract; }
		bool IsArmed() const { return bArmed; }
		const std::string& GetLastQuit() const { return LastQuit; }

		FStatus MakeStatus(long long Pid, long long NowUnix) const
		{
			FStatus S;
			S.Pid = Pid;
			S.UtcUnix = NowUnix;
			S.State = State;
			S.bOnWall = bOnWall;
			S.bAttract = bAttract;
			S.bSession = bSession;
			S.bLoading = bLoading;
			S.IdleSeconds = IdleSeconds();
			S.UptimeSeconds = UptimeSeconds();
			S.bQuitPoll = IsUnattended() && !bArmed;
			S.bQuitArmed = bArmed;
			S.LastQuit = LastQuit;
			return S;
		}

		/** The last file of an orderly exit: the launcher can tell "left on purpose" from "crashed". */
		FStatus MakeExitStatus(long long Pid, long long NowUnix) const
		{
			FStatus S = MakeStatus(Pid, NowUnix);
			S.State = "Exiting";
			S.bOnWall = false;
			S.bAttract = false;
			S.bSession = false;
			S.bQuitPoll = false;
			S.bQuitArmed = false;
			return S;
		}

	private:
		bool bStarted = false;
		bool bWritten = false;
		bool bPolled = false;
		bool bWritePending = false;
		bool bArmed = false;
		double Now = 0.0;
		double StartSeconds = 0.0;
		double LastTouchSeconds = 0.0;
		double LastWriteSeconds = 0.0;
		double LastPollSeconds = 0.0;
		double ArmedSeconds = 0.0;
		std::string State = "Starting";
		bool bOnWall = false;
		bool bAttract = false;
		bool bSession = false;
		bool bLoading = false;
		std::string LastQuit = "none";
	};

	/** What the input processor collects between two beacon ticks, and the one answer the beacon needs. A held key repeats: only its first press is a touch, so a stuck
	 *  button cannot keep the cabinet "busy" for ever. */
	struct FActivityTally
	{
		bool bPress = false;          // a key, a pad button or a mouse button went down, or the wheel turned
		double PointerTravel = 0.0;   // pixels the pointer moved (|dx| + |dy|)
		double AnalogPeak = 0.0;      // the largest stick or trigger value seen
		double WindowStart = -1.0;    // when the pointer travel being summed began

		void Press(bool bRepeat = false) { if (!bRepeat) { bPress = true; } }
		void Pointer(double Dx, double Dy) { PointerTravel += (Dx < 0.0 ? -Dx : Dx) + (Dy < 0.0 ? -Dy : Dy); }
		void Analog(double Value) { const double A = Value < 0.0 ? -Value : Value; if (A > AnalogPeak) { AnalogPeak = A; } }

		/** True when anything since the last call was a touch. The beacon ticks every frame, and a hand rolling the ball slowly moves a pixel or two a frame, so pointer travel
		 *  is summed over a quarter of a second before it is judged (and dropped when it was too little). */
		bool Consume(double NowSeconds)
		{
			if (WindowStart < 0.0) { WindowStart = NowSeconds; }
			bool bTouched = bPress || AnalogPeak > kAnalogActivity;
			bPress = false;
			AnalogPeak = 0.0;
			if (PointerTravel >= kPointerTravelPixels) { bTouched = true; PointerTravel = 0.0; WindowStart = NowSeconds; }
			else if (NowSeconds - WindowStart >= 0.25) { PointerTravel = 0.0; WindowStart = NowSeconds; }
			return bTouched;
		}
	};
}
