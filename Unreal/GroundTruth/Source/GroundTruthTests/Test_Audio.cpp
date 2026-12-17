// Sound logic (Audio/GTAudioLogic.h, 2026-11-28): music bed per state, snapshot cue edges, drive curves, WAV parse, loop player.
// Mechanics only: nothing here says how anything sounds; Jake's ears are the judge.
#include "GTTestHarness.h"
#include "Audio/GTAudioLogic.h"

#include <cstring>

using namespace GTTest;

GT_TEST(audio_bed_follows_flow_state)
{
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Wall) == GTAudio::EBed::Calm);
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Brief) == GTAudio::EBed::Calm);
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Launch) == GTAudio::EBed::Flight);
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Acquire) == GTAudio::EBed::Flight);
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Debrief) == GTAudio::EBed::Outro);
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Recap) == GTAudio::EBed::Outro);
	GT_CHECK(GTAudio::EngineRuns(EGTFlowState::Fly, false));
	GT_CHECK(!GTAudio::EngineRuns(EGTFlowState::Fly, true));
	GT_CHECK(!GTAudio::EngineRuns(EGTFlowState::Debrief, false));
}

GT_TEST(audio_drive_curves_are_bounded)
{
	GT_CHECK(GTAudio::EngineDrive(2.f, -1.f, 0.f) == 1.f);
	GT_CHECK(GTAudio::EngineDrive(0.f, 1.f, 1.f) == 1.f);
	GT_CHECK(std::abs(GTAudio::EngineDrive(0.f, 1.f, 0.25f) - 0.25f) < 1e-6f);
	GT_CHECK(GTAudio::WindLevel(0.5f) == 0.25f);
	GT_CHECK(GTAudio::WindLevel(3.f) == 1.f);
	GTAudio::FRange R{0.8f, 1.4f};
	GT_CHECK(R.At(-1.f) == 0.8f && R.At(2.f) == 1.4f);
	GT_CHECK(GTAudio::Smooth(0.f, 1.f, 1.f, 0.f) == 1.f);
	const float S = GTAudio::Smooth(0.f, 1.f, 0.1f, 0.1f);
	GT_CHECK(S > 0.6f && S < 0.65f);
}

GT_TEST(audio_fixed_wing_brake_tracks_analog_input_and_airflow_without_retriggering)
{
	GTAudio::FBrakeEnvelope Brake;
	GT_CHECK_EQ(Brake.Step(true, -0.02f, 90.f, 0.1, 0.1f), 0.f);
	const float Partial = Brake.Step(true, -0.5f, 90.f, 0.2, 0.1f);
	const float Full = Brake.Step(true, -1.f, 80.f, 0.3, 0.1f);
	const float Held = Brake.Step(true, -1.f, 70.f, 0.8, 0.5f);
	GT_CHECK(Partial > 0.2f && Partial < 0.5f);
	GT_CHECK(Full > Partial && Full < Held && Held > 0.95f);
	const auto Fast = GTAudio::BrakeSoundFor(EGTAircraftId::Halcyon, Held, 1.f);
	const auto Slow = GTAudio::BrakeSoundFor(EGTAircraftId::Halcyon, Held, 0.5f);
	const auto Antipode = GTAudio::BrakeSoundFor(EGTAircraftId::Nightjar, Held, 1.f);
	GT_CHECK(Fast.RushGain > 3.f * Slow.RushGain && Fast.PitchScale < 1.f);
	GT_CHECK(Antipode.RushHz < Fast.RushHz && Antipode.RushGain > Fast.RushGain);
	const float Tail = Brake.Step(true, 0.f, 70.f, 0.9, 0.1f);
	GT_CHECK(Tail > 0.f && Tail < Held);
	GT_CHECK(Brake.Step(true, 0.f, 70.f, 2.4, 1.5f) < 0.01f);
}

GT_TEST(audio_multirotor_brake_follows_horizontal_deceleration_not_reverse_stick)
{
	GTAudio::FBrakeEnvelope Brake;
	GT_CHECK_EQ(Brake.Step(false, -1.f, 10.f, 0.1, 0.1f), 0.f);
	GT_CHECK_EQ(Brake.Step(false, -1.f, 11.f, 0.2, 0.1f), 0.f);
	const float Braking = Brake.Step(false, 0.f, 10.4f, 0.3, 0.1f);
	const auto Lantern = GTAudio::BrakeSoundFor(EGTAircraftId::Lantern, Braking, 1.f);
	const auto Moth = GTAudio::BrakeSoundFor(EGTAircraftId::Moth, Braking, 1.f);
	GT_CHECK(Lantern.PitchScale > 1.05f && Lantern.PitchScale < Moth.PitchScale);
	GT_CHECK_EQ(Brake.Step(false, 0.f, 0.5f, 0.0, 0.1f), 0.f); // retry: no false deceleration
	GT_CHECK_EQ(Brake.Step(false, 0.f, 0.f, 0.1, 0.1f), 0.f); // hover jitter is too slow to count
}

GT_TEST(audio_cue_tracker_fires_each_edge_once)
{
	GTAudio::FCueTracker T;
	FGTFlowSnapshot S;
	S.State = EGTFlowState::Brief;
	GT_CHECK(T.Update(S) == 0u);   // baseline
	S.State = EGTFlowState::Launch;
	S.Launch.Count = 0;
	GT_CHECK(T.Update(S) == 0u);   // takeoff beat: no tick yet
	S.Launch.Count = 3;
	GT_CHECK(T.Update(S) == GTAudio::CueCountTick);
	GT_CHECK(T.Update(S) == 0u);
	S.Launch.Count = 2;
	GT_CHECK(T.Update(S) == GTAudio::CueCountTick);
	S.State = EGTFlowState::Fly;
	GT_CHECK(T.Update(S) == GTAudio::CueCountGo);
	S.Live.GatesPassed = 1;
	GT_CHECK(T.Update(S) == GTAudio::CueGatePass);
	S.Live.GatesPassed = 2;
	S.Live.bLastGateBullseye = true;
	GT_CHECK(T.Update(S) == GTAudio::CueGateBullseye);
	S.Live.GatesMissed = 1;
	GT_CHECK(T.Update(S) == GTAudio::CueGateMiss);
	S.State = EGTFlowState::Acquire;
	GT_CHECK(T.Update(S) == GTAudio::CueFinish);
	S.State = EGTFlowState::Debrief;
	S.Debrief.Outcome = EGTRunOutcome::Complete;
	GT_CHECK(T.Update(S) == 0u);   // the finish already played at the relay
	// Next visitor crashes.
	S.State = EGTFlowState::Launch;
	S.Live = FGTLiveFlight();
	S.Launch.Count = 0;
	T.Update(S);
	S.State = EGTFlowState::Fly;
	T.Update(S);
	S.Live.bCrashed = true;
	GT_CHECK(T.Update(S) == GTAudio::CueCrash);
	GT_CHECK(T.Update(S) == 0u);
}

namespace
{
	void PutU16(std::vector<uint8_t>& B, uint32_t V) { B.push_back(static_cast<uint8_t>(V)); B.push_back(static_cast<uint8_t>(V >> 8)); }
	void PutU32(std::vector<uint8_t>& B, uint32_t V) { PutU16(B, V & 0xFFFFu); PutU16(B, V >> 16); }
	std::vector<uint8_t> MakeWav16(int Channels, int Rate, const std::vector<int16_t>& Samples)
	{
		std::vector<uint8_t> B;
		const uint32_t DataBytes = static_cast<uint32_t>(Samples.size() * 2);
		B.insert(B.end(), {'R', 'I', 'F', 'F'}); PutU32(B, 36 + DataBytes + 10); B.insert(B.end(), {'W', 'A', 'V', 'E'});
		B.insert(B.end(), {'f', 'm', 't', ' '}); PutU32(B, 16); PutU16(B, 1); PutU16(B, static_cast<uint32_t>(Channels));
		PutU32(B, static_cast<uint32_t>(Rate)); PutU32(B, static_cast<uint32_t>(Rate * Channels * 2)); PutU16(B, static_cast<uint32_t>(Channels * 2)); PutU16(B, 16);
		B.insert(B.end(), {'L', 'I', 'S', 'T'}); PutU32(B, 2); B.push_back(0); B.push_back(0);   // a chunk the reader must skip
		B.insert(B.end(), {'d', 'a', 't', 'a'}); PutU32(B, DataBytes);
		for (int16_t S : Samples) { PutU16(B, static_cast<uint16_t>(S)); }
		return B;
	}
}

GT_TEST(audio_wav_reader_reads_pcm16_and_rejects_junk)
{
	const std::vector<uint8_t> W = MakeWav16(2, 48000, {16384, -16384, 0, 32767});
	GTAudio::FPcm P;
	GT_CHECK(GTAudio::ParseWav(W.data(), W.size(), P));
	GT_CHECK(P.Channels == 2 && P.SampleRate == 48000 && P.Frames() == 2);
	GT_CHECK(P.Samples[0] == 16384 && P.Samples[1] == -16384 && P.Samples[3] == 32767);
	const char Junk[] = "RIFF....WAVEjunkjunk";
	GT_CHECK(!GTAudio::ParseWav(reinterpret_cast<const uint8_t*>(Junk), sizeof(Junk), P));
	GT_CHECK(!GTAudio::ParseWav(nullptr, 0, P));
}

GT_TEST(audio_loop_player_wraps_without_a_jump_and_one_shot_ends)
{
	GTAudio::FPcm P;
	P.Channels = 1;
	P.SampleRate = 48000;
	for (int I = 0; I < 4800; ++I) { P.Samples.push_back(static_cast<int16_t>(std::sin(static_cast<float>(I) * 0.01f) * 16000.f)); }
	GTAudio::FLoopPlayer L;
	L.Init(&P, true);
	std::vector<float> Out(20000);
	GT_CHECK(L.Render(Out.data(), static_cast<int>(Out.size()), 1.3) == static_cast<int>(Out.size()));
	float MaxStep = 0.f;
	for (size_t I = 1; I < Out.size(); ++I) { MaxStep = std::max(MaxStep, std::abs(Out[I] - Out[I - 1])); }
	GT_CHECK(MaxStep < 0.05f);   // no click at the seams (a plain wrap of this sine jumps ~0.5)
	GTAudio::FLoopPlayer O;
	O.Init(&P, false);
	GT_CHECK(O.Render(Out.data(), 10000, 1.0) == 4800 && O.IsDone());
	GT_CHECK(O.Render(Out.data(), 100, 1.0) == 0 && Out[0] == 0.f);
}

GT_TEST(audio_mixer_ramps_loops_spreads_mono_and_frees_one_shots)
{
	auto Dc = std::make_shared<GTAudio::FPcm>();
	Dc->Channels = 1;
	Dc->SampleRate = 24000;   // half the output rate: the mixer resamples
	Dc->Samples.assign(2400, 16384);   // 0.5
	GTAudio::FMixer M;
	std::vector<float> Out(2 * 480);
	M.SetLoop(0, Dc, 1.f, 1.f);
	M.Render(Out.data(), 480, 48000);
	GT_CHECK(std::abs(Out[0]) < 1e-3f);                        // ramps up from silence
	GT_CHECK(std::abs(Out[2 * 479] - 0.5f) < 0.01f);          // reaches the target by the end of the buffer
	GT_CHECK(Out[2 * 479] == Out[2 * 479 + 1]);               // mono to both channels
	M.Render(Out.data(), 480, 48000);
	GT_CHECK(std::abs(Out[0] - 0.5f) < 1e-3f && std::abs(Out[2 * 479] - 0.5f) < 1e-3f);
	M.SetLoop(0, Dc, 0.f, 1.f);
	M.Render(Out.data(), 480, 48000);
	M.Render(Out.data(), 480, 48000);
	GT_CHECK(Out[2 * 100] == 0.f);                            // faded out and parked
	// One-shot of 2400 frames at 24 kHz lasts 4800 output frames, then frees its voice.
	M.Trigger(Dc, 4.f, 1.f);
	GT_CHECK(M.ActiveShots() == 1);
	M.Render(Out.data(), 480, 48000);
	GT_CHECK(Out[0] == 1.f);                                  // clipped to full scale, never beyond
	for (int I = 0; I < 9; ++I) { M.Render(Out.data(), 480, 48000); }
	GT_CHECK(M.ActiveShots() == 1);
	M.Render(Out.data(), 480, 48000);
	GT_CHECK(M.ActiveShots() == 0);
	for (int I = 0; I < 20; ++I) { M.Trigger(Dc, 0.1f, 1.f); }
	GT_CHECK(M.ActiveShots() == GTAudio::FMixer::kShots);    // steals, never grows
}

// ---------------------------------------------------------------------------------------------------------------------
// Title screen, low-pass sweep and long loop blend (2026-11-29). Mechanics only: whether the muffle sounds right is for Jake's ears.
// ---------------------------------------------------------------------------------------------------------------------
namespace
{
	constexpr double kTwoPi = 6.283185307179586;

	/** Steady-state gain (output RMS over input RMS) of a sine through the low-pass, measured after the filter has settled. */
	double LowPassGain(double Hz, float CutoffHz)
	{
		constexpr int Rate = 48000;
		GTAudio::FStereoLowPass Filter;
		const GTAudio::FStereoLowPass::FCoeffs Co = GTAudio::FStereoLowPass::Prepare(CutoffHz, Rate);
		double Sum = 0.0;
		int Count = 0;
		for (int I = 0; I < Rate; ++I)
		{
			float Left = static_cast<float>(std::sin(kTwoPi * Hz * I / Rate));
			float Right = Left;
			Filter.Process(Left, Right, Co);
			if (I >= Rate / 2) { Sum += static_cast<double>(Left) * Left; ++Count; }
		}
		return std::sqrt(Sum / Count) / std::sqrt(0.5);
	}

	double BufferRms(const std::vector<float>& Buf)
	{
		double Sum = 0.0;
		for (float V : Buf) { Sum += static_cast<double>(V) * V; }
		return std::sqrt(Sum / static_cast<double>(Buf.size()));
	}
}

GT_TEST(audio_title_plays_mission_track_muffled_until_launch)
{
	// Default: the Wall is a menu state. The title option puts the mission track on it instead; loading and the other menus stay on the menu bed.
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Wall) == GTAudio::EBed::Calm);
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Wall, true) == GTAudio::EBed::Flight);
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Choose, true) == GTAudio::EBed::Calm);
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Drop, true) == GTAudio::EBed::Calm);
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Brief, true) == GTAudio::EBed::Calm);
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Launch, true) == GTAudio::EBed::Flight);
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Scan, true) == GTAudio::EBed::Flight);
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Debrief, true) == GTAudio::EBed::Outro);
	GT_CHECK(GTAudio::BedFor(EGTFlowState::Recap, true) == GTAudio::EBed::Outro);
	// The low-pass is closed until the launch, then open for the flight and everything after it.
	for (EGTFlowState S : {EGTFlowState::Wall, EGTFlowState::Choose, EGTFlowState::Drop, EGTFlowState::Brief}) { GT_CHECK(GTAudio::MissionMuffled(S)); }
	for (EGTFlowState S : {EGTFlowState::Launch, EGTFlowState::Fly, EGTFlowState::Acquire, EGTFlowState::Scan, EGTFlowState::Debrief, EGTFlowState::Recap}) { GT_CHECK(!GTAudio::MissionMuffled(S)); }
}

GT_TEST(audio_low_pass_passes_lows_and_cuts_highs)
{
	GT_CHECK_NEAR(LowPassGain(100.0, 800.f), 1.0, 0.03);      // the passband is untouched
	GT_CHECK_NEAR(LowPassGain(800.0, 800.f), 0.5, 0.02);      // two Butterworth sections: -6 dB at the cutoff
	GT_CHECK(LowPassGain(1600.0, 800.f) < 0.07);              // one octave up: about -24 dB
	GT_CHECK(LowPassGain(3200.0, 800.f) < 0.007);             // two octaves up: about -48 dB
	GT_CHECK(LowPassGain(12000.0, 800.f) < 0.0002);
	GT_CHECK(LowPassGain(100.0, 20.f) < 0.05);                // the cutoff floor is 20 Hz: a lower request cannot go below it or blow up
}

GT_TEST(audio_sweep_opens_in_its_time_and_reverses_continuously)
{
	GTAudio::FLowPassSweep Sweep;
	Sweep.Configure(800.f, 20000.f, 2.f, 1.f);
	GT_CHECK(Sweep.IsClosed());
	GT_CHECK_NEAR(Sweep.CutoffHz(), 800.0, 0.01);
	Sweep.SetTarget(true);
	float Prev = Sweep.CutoffHz();
	bool bRising = true;
	for (int I = 0; I < 100; ++I)
	{
		Sweep.Tick(0.01f);
		const float Now = Sweep.CutoffHz();
		bRising = bRising && Now >= Prev;
		Prev = Now;
	}
	GT_CHECK(bRising);
	GT_CHECK_NEAR(Sweep.CutoffHz(), std::sqrt(800.0 * 20000.0), 40.0);   // half the opening time: halfway up the octaves (the log axis)
	const float Mid = Sweep.CutoffHz();
	Sweep.SetTarget(false);
	Sweep.Tick(0.01f);
	GT_CHECK(Sweep.CutoffHz() < Mid && Sweep.CutoffHz() > Mid * 0.9f);    // a reversal turns round from where it is: no jump
	for (int I = 0; I < 200; ++I) { Sweep.Tick(0.01f); }
	GT_CHECK(Sweep.IsClosed());
	Sweep.SetTarget(true);
	for (int I = 0; I < 250; ++I) { Sweep.Tick(0.01f); }
	GT_CHECK(Sweep.IsOpen());
	GT_CHECK(Sweep.CutoffHz() == 0.f);                                    // fully open means no filter at all
	Sweep.Snap(false);
	GT_CHECK(Sweep.IsClosed() && Sweep.CutoffHz() > 700.f);
	GTAudio::FLowPassSweep Instant;
	Instant.Configure(800.f, 20000.f, 0.f, 0.f);
	Instant.SetTarget(true);
	Instant.Tick(0.016f);
	GT_CHECK(Instant.IsOpen());
}

namespace
{
	/** Runs a whole visitor flow through the same bed and low-pass rules the audio subsystem uses and records the mission track's cutoff and level. */
	struct FFlowRun
	{
		bool bTitleIsMission = true;
		GTAudio::FLowPassSweep Sweep;
		float FlightLevel = 0.f;
		float Cutoff = 0.f;
		EGTFlowState Last = EGTFlowState::Wall;
		// Optional: a mixer slot that plays Clip through the same gain and cutoff rules, to hear where the track starts. Clicks counts the buffers in which anything was heard.
		GTAudio::FMixer* Mixer = nullptr;
		GTAudio::FPcmPtr Clip;
		int Clicks = 0;

		/** Seconds of State (a loading screen up or not), stepped at 60 fps with the 2.5 s bed crossfade; returns the cutoff after each step to the callback. */
		template <typename TProbe>
		void Run(EGTFlowState State, bool bLoading, float Seconds, TProbe Probe)
		{
			constexpr float Dt = 1.f / 60.f;
			const GTAudio::EBed Bed = GTAudio::BedFor(State, bTitleIsMission && !bLoading);
			for (float T = 0.f; T < Seconds; T += Dt)
			{
				FlightLevel = GTAudio::Smooth(FlightLevel, Bed == GTAudio::EBed::Flight ? 1.f : 0.f, Dt, 2.5f / 3.f);
				Cutoff = GTAudio::MissionLowPassTick(Sweep, State, Bed, FlightLevel, Dt);
				if (Mixer)
				{
					std::vector<float> Out(2 * 800);   // 800 frames = one 60 fps tick of audio
					Mixer->SetLoop(0, Clip, GTAudio::ParkedGain(FlightLevel, Bed == GTAudio::EBed::Flight, 0.4f), 1.f, Cutoff);
					Mixer->Render(Out.data(), 800, 48000);
					float Peak = 0.f;
					for (float V : Out) { Peak = std::max(Peak, std::abs(V)); }
					if (Peak > 1e-6f) { ++Clicks; }
				}
				Probe(T, Cutoff, FlightLevel);
			}
			Last = State;
		}
		void Run(EGTFlowState State, bool bLoading, float Seconds) { Run(State, bLoading, Seconds, [](float, float, float) {}); }
	};
}

GT_TEST(audio_visitor_flow_muffles_title_and_opens_at_launch)
{
	FFlowRun F;
	F.Sweep.Configure(800.f, 22000.f, 3.5f, 1.5f);
	float Lowest = 1e9f, Highest = 0.f;
	auto Track = [&](float, float Hz, float) { Lowest = std::min(Lowest, Hz); Highest = std::max(Highest, Hz); };

	// App start: the loading screen is up over the Wall: the menu bed plays, the mission track is silent and parked closed.
	F.Run(EGTFlowState::Wall, true, 2.f);
	GT_CHECK(F.FlightLevel < 0.01f);
	GT_CHECK_NEAR(F.Cutoff, 800.0, 1.0);
	// The title screen: the mission track fades in and stays muffled the whole time.
	F.Run(EGTFlowState::Wall, false, 8.f, Track);
	GT_CHECK(F.FlightLevel > 0.95f);
	GT_CHECK_NEAR(Lowest, 800.0, 1.0);
	GT_CHECK_NEAR(Highest, 800.0, 1.0);
	// Press A: Drop (loading, then the dive), Brief: the menu bed again, the mission track fades out still muffled and parks closed.
	Lowest = 1e9f; Highest = 0.f;
	F.Run(EGTFlowState::Drop, false, 10.f, Track);
	F.Run(EGTFlowState::Brief, false, 12.f, Track);
	GT_CHECK(F.FlightLevel < 0.01f);
	GT_CHECK_NEAR(Lowest, 800.0, 1.0);
	GT_CHECK_NEAR(Highest, 800.0, 1.0);
	// Launch: the track enters muffled and sweeps open in 3.5 s; by the end of the 5.2 s takeoff beat and count it is fully open (no filter).
	float AtStart = -1.f, AtHalf = -1.f, AtEnd = -1.f;
	F.Run(EGTFlowState::Launch, false, 5.2f, [&](float T, float Hz, float) {
		if (AtStart < 0.f) { AtStart = Hz; }
		if (AtHalf < 0.f && T >= 1.75f) { AtHalf = Hz; }
		AtEnd = Hz;
	});
	GT_CHECK(AtStart < 810.f);
	GT_CHECK_NEAR(AtHalf, std::sqrt(800.0 * 22000.0), 300.0);   // half the sweep time: halfway up the octaves
	GT_CHECK(AtEnd == 0.f);
	GT_CHECK(F.FlightLevel > 0.95f);
	// The flight and the Scan stay open.
	Lowest = 1e9f; Highest = 0.f;
	F.Run(EGTFlowState::Fly, false, 60.f, Track);
	F.Run(EGTFlowState::Scan, false, 6.f, Track);
	GT_CHECK(Lowest == 0.f && Highest == 0.f);
	// Debrief: the mission track fades out with the filter open (full clarity until it is gone), then parks closed for the next title.
	float WorstOnTheWayOut = 0.f;
	F.Run(EGTFlowState::Debrief, false, 2.f, [&](float, float Hz, float) { WorstOnTheWayOut = std::max(WorstOnTheWayOut, Hz); });
	GT_CHECK(WorstOnTheWayOut == 0.f);
	F.Run(EGTFlowState::Recap, false, 10.f);
	GT_CHECK(F.FlightLevel < 0.01f);
	GT_CHECK_NEAR(F.Cutoff, 800.0, 1.0);
	// Back at the title: the track fades in muffled again (it did not start clear and close).
	float FirstSecond = 0.f;
	F.Run(EGTFlowState::Wall, false, 1.f, [&](float, float Hz, float) { FirstSecond = std::max(FirstSecond, Hz); });
	GT_CHECK_NEAR(FirstSecond, 800.0, 1.0);

	// The other title setting ("menu"): the title plays the menu bed, so the mission track is silent and parked until the launch, which enters muffled.
	FFlowRun M;
	M.bTitleIsMission = false;
	M.Sweep.Configure(800.f, 22000.f, 3.5f, 1.5f);
	M.Run(EGTFlowState::Wall, false, 5.f);
	GT_CHECK(M.FlightLevel < 0.01f);
	float MenuStart = -1.f, MenuEnd = -1.f;
	M.Run(EGTFlowState::Launch, false, 5.2f, [&](float, float Hz, float) { if (MenuStart < 0.f) { MenuStart = Hz; } MenuEnd = Hz; });
	GT_CHECK(MenuStart < 810.f && MenuEnd == 0.f);
}

GT_TEST(audio_mission_track_restarts_from_its_intro_each_time_it_comes_in)
{
	GT_CHECK(GTAudio::ParkedGain(0.0005f, false, 0.4f) == 0.f);        // quiet and not playing: exactly zero, so the mixer rewinds it
	GT_CHECK_NEAR(GTAudio::ParkedGain(0.0005f, true, 0.4f), 0.0002, 1e-9);   // the bed that plays is never parked
	GT_CHECK_NEAR(GTAudio::ParkedGain(0.5f, false, 0.4f), 0.2, 1e-6);  // still fading out: untouched

	// A 60 s clip that opens with a 100-frame click and is silent after it: hearing the click means the track came in from its beginning.
	auto Clip = std::make_shared<GTAudio::FPcm>();
	Clip->Channels = 1;
	Clip->SampleRate = 48000;
	Clip->Samples.assign(static_cast<size_t>(48000) * 60, 0);
	for (size_t I = 0; I < 100; ++I) { Clip->Samples[I] = 16000; }
	GTAudio::FMixer Mixer;
	FFlowRun F;
	F.Sweep.Configure(800.f, 22000.f, 3.5f, 1.5f);
	F.Mixer = &Mixer;
	F.Clip = Clip;
	F.Run(EGTFlowState::Wall, true, 2.f);       // the loading screen: the track is parked, nothing plays
	GT_CHECK_EQ(F.Clicks, 0);
	F.Run(EGTFlowState::Wall, false, 8.f);      // the title: it comes in from its beginning
	GT_CHECK_EQ(F.Clicks, 1);
	F.Run(EGTFlowState::Drop, false, 10.f);     // the menu music takes over; the track fades out and parks
	F.Run(EGTFlowState::Brief, false, 12.f);
	GT_CHECK_EQ(F.Clicks, 1);                   // nothing new was heard on the way out
	F.Run(EGTFlowState::Launch, false, 5.2f);   // the launch: it comes in from its beginning again, not from wherever it had run on to
	GT_CHECK_EQ(F.Clicks, 2);
}

GT_TEST(audio_mixer_low_pass_muffles_a_slot_and_a_zero_cutoff_is_bit_exact)
{
	auto Tone = std::make_shared<GTAudio::FPcm>();
	Tone->Channels = 1;
	Tone->SampleRate = 48000;
	for (int I = 0; I < 48000; ++I) { Tone->Samples.push_back(static_cast<int16_t>(std::sin(kTwoPi * 8000.0 * I / 48000.0) * 16000.0)); }   // 8 kHz
	GTAudio::FMixer Plain, Zero, Muffled;
	std::vector<float> A(2 * 480), B(2 * 480), C(2 * 480);
	for (int Buf = 0; Buf < 10; ++Buf)
	{
		Plain.SetLoop(0, Tone, 1.f, 1.f);
		Zero.SetLoop(0, Tone, 1.f, 1.f, 0.f);
		Muffled.SetLoop(0, Tone, 1.f, 1.f, 800.f);
		Plain.Render(A.data(), 480, 48000);
		Zero.Render(B.data(), 480, 48000);
		Muffled.Render(C.data(), 480, 48000);
		GT_CHECK(std::memcmp(A.data(), B.data(), A.size() * sizeof(float)) == 0);   // no cutoff: the very same samples as a mixer with no filter
	}
	GT_CHECK(BufferRms(A) > 0.3);
	GT_CHECK(BufferRms(C) < BufferRms(A) * 0.001);   // 8 kHz is 3.3 octaves over an 800 Hz cutoff
	for (int Buf = 0; Buf < 4; ++Buf)               // open it: the cutoff glides to nothing and the tone comes back
	{
		Muffled.SetLoop(0, Tone, 1.f, 1.f, 0.f);
		Muffled.Render(C.data(), 480, 48000);
	}
	GT_CHECK(BufferRms(C) > BufferRms(A) * 0.9);
}

GT_TEST(audio_long_loop_blend_keeps_power_steady_across_the_seam)
{
	// Noise has no correlation between its tail and its head, like two different passages of music: an equal-power blend keeps the level steady
	// (a straight linear blend would dip 3 dB in the middle of a seam this long).
	GTAudio::FPcm P;
	P.Channels = 1;
	P.SampleRate = 48000;
	P.LoopFade = 4000;
	uint32_t Seed = 12345u;
	for (int I = 0; I < 20000; ++I)
	{
		Seed = Seed * 1664525u + 1013904223u;
		P.Samples.push_back(static_cast<int16_t>((static_cast<int>(Seed >> 16) & 0x7FFF) - 16384));
	}
	GTAudio::FLoopPlayer Loop;
	Loop.Init(&P, true);
	std::vector<float> Out(32000);   // the blend sits at frames 16000..20000, then the loop resumes after the head's first 4000 frames
	GT_CHECK(Loop.Render(Out.data(), static_cast<int>(Out.size()), 1.0) == static_cast<int>(Out.size()));
	double Lowest = 1e9, Highest = 0.0;
	for (size_t Start = 0; Start + 800 <= Out.size(); Start += 800)
	{
		double Sum = 0.0;
		for (size_t I = Start; I < Start + 800; ++I) { Sum += static_cast<double>(Out[I]) * Out[I]; }
		const double Level = std::sqrt(Sum / 800.0);
		Lowest = std::min(Lowest, Level);
		Highest = std::max(Highest, Level);
	}
	GT_CHECK_MSG(Highest / Lowest < 1.2, "level ratio %g", Highest / Lowest);
}

GT_TEST(audio_extended_cue_tracker_fires_boost_gpws_ui_acquire_scan_and_debrief)
{
	// [Gemini GEM-AUDIO] Extended 2-arg FCueTracker::Update(S, In) fires all Phase 2 cues cleanly with edge hysteresis and pulsing timers.
	GTAudio::FCueTracker T;
	FGTFlowSnapshot S;
	GTAudio::FCueInput In;
	In.Dt = 0.05f;
	S.State = EGTFlowState::Wall;
	GT_CHECK_EQ(T.Update(S, In), 0u);                                    // baseline

	// Menu confirm + Choose selection move + Back navigation.
	S.State = EGTFlowState::Choose;
	GT_CHECK((T.Update(S, In) & GTAudio::CueUiConfirm) != 0u);
	S.SelectedIndex = 1;
	GT_CHECK((T.Update(S, In) & GTAudio::CueUiMove) != 0u);
	GT_CHECK_EQ(T.Update(S, In), 0u);
	S.State = EGTFlowState::Wall;
	GT_CHECK((T.Update(S, In) & GTAudio::CueUiBack) != 0u);

	// Enter Fly -> Boost ignition with hysteresis + Airbrake entry + GPWS terrain pulse.
	S.State = EGTFlowState::Fly;
	T.Update(S, In);
	In.BoostAmount = 0.25f;
	GT_CHECK((T.Update(S, In) & GTAudio::CueBoost) != 0u);
	GT_CHECK_EQ(T.Update(S, In) & GTAudio::CueBoost, 0u);                // held: no re-trigger
	In.BoostAmount = 0.10f; T.Update(S, In);                             // still above 0.05 hysteresis release
	In.BoostAmount = 0.30f; GT_CHECK_EQ(T.Update(S, In) & GTAudio::CueBoost, 0u);
	In.BoostAmount = 0.0f; T.Update(S, In);                              // below 0.05 resets latch
	In.BoostAmount = 0.20f; GT_CHECK((T.Update(S, In) & GTAudio::CueBoost) != 0u);
	In.BoostAmount = 0.0f;

	// GPWS pulsing: immediate fire on entry, then faster pulse at high ImpactIntensity (0.11 s at 1.0 vs 0.45 s at 0.0).
	S.Live.bImpactWarning = true;
	S.Live.ImpactIntensity = 1.0;
	GT_CHECK((T.Update(S, In) & GTAudio::CueTerrainWarn) != 0u);
	In.Dt = 0.06f; GT_CHECK_EQ(T.Update(S, In) & GTAudio::CueTerrainWarn, 0u);
	In.Dt = 0.06f; GT_CHECK((T.Update(S, In) & GTAudio::CueTerrainWarn) != 0u);   // 0.12 s >= 0.11 s interval
	S.Live.bImpactWarning = false;

	// Acquire -> InputOk -> Success -> ScanWave -> DataTagPop -> DebriefTick.
	S.State = EGTFlowState::Acquire;
	const uint32_t AcqEnter = T.Update(S, In);
	GT_CHECK((AcqEnter & GTAudio::CueFinish) != 0u && (AcqEnter & GTAudio::CueAcquireStart) != 0u);
	S.Acquisition.Attempted = 1; S.Acquisition.Entered = 1;
	GT_CHECK((T.Update(S, In) & GTAudio::CueAcquireInputOk) != 0u);
	S.Acquisition.Attempted = 2; S.Acquisition.Entered = 1;              // wrong press
	GT_CHECK((T.Update(S, In) & GTAudio::CueAcquireFail) != 0u);
	S.Acquisition.bFinished = true; S.Acquisition.bFullSuccess = true;
	GT_CHECK((T.Update(S, In) & GTAudio::CueAcquireSuccess) != 0u);

	S.State = EGTFlowState::Scan;
	GT_CHECK((T.Update(S, In) & GTAudio::CueScanWave) != 0u);
	S.Scan.StructuresRead = 1;
	GT_CHECK((T.Update(S, In) & GTAudio::CueDataTagPop) != 0u);

	S.State = EGTFlowState::Debrief;
	S.Debrief.Outcome = EGTRunOutcome::Complete;
	S.Debrief.ScorePoints = 12000;
	GT_CHECK((T.Update(S, In) & GTAudio::CueDebriefTick) != 0u);
	In.Dt = 0.11f;
	GT_CHECK((T.Update(S, In) & GTAudio::CueDebriefTick) != 0u);
}
