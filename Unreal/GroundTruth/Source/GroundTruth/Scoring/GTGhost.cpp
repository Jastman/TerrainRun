#include "Scoring/GTGhost.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
	FGTRoutePilotConfig MakeConfig(const FGTGhostSettings& S)
	{
		FGTRoutePilotConfig C;
		C.Seed = S.Seed;
		C.LateralWanderM = S.LateralWanderM;
		C.SpeedWanderFraction = S.SpeedWanderFraction;
		C.SpeedFraction = S.SpeedFraction;
		return C;
	}
}

FGTTrack GTGenerateGhost(const FGTMissionSpec& Mission, const IGTGroundQuery* Ground, const IGTFloorQuery* Floor, const FGTGhostSettings& Settings)
{
	FGTFlightRun Run;
	Run.Start(Mission, Ground, Floor, Settings.Seed, true);
	FGTRoutePilot Pilot(Mission.Route, MakeConfig(Settings));
	while (Run.IsRunning()) { Run.StepTick(Pilot.GetInput(Run)); }
	return Run.GetTrack();
}

FGTTrack GTGenerateGhostRealtime(const FGTMissionSpec& Mission, const IGTGroundQuery* Ground, const IGTFloorQuery* Floor,
	const FGTGhostSettings& Settings, const double* FrameSeconds, int NumFrameSeconds)
{
	FGTFlightRun Run;
	Run.Start(Mission, Ground, Floor, Settings.Seed, true);
	FGTRoutePilot Pilot(Mission.Route, MakeConfig(Settings));
	int I = 0;
	while (Run.IsRunning()) { Run.Advance(FrameSeconds[I++ % NumFrameSeconds], Pilot); }
	return Run.GetTrack();
}

// ---------------------------------------------------------------------------------------------------------------------------------------------------
// Ghost racing (TERRAIN RUN ARCADE, 2026-12-07): the slot key and its file, the own and cabinet bests, and the playback. See the header.
// ---------------------------------------------------------------------------------------------------------------------------------------------------

namespace
{
	std::string GTGhostSafeField(const std::string& In)
	{
		std::string Out;
		Out.reserve(In.size());
		for (const char C : In)
		{
			const bool bKeep = (C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || (C >= '0' && C <= '9') || C == '_' || C == '-';
			Out.push_back(bKeep ? C : '_');
		}
		if (Out.empty()) { Out = "_"; }
		if (Out.size() > 80) { Out.resize(80); }
		return Out;
	}

	constexpr char GTGhostMagic[8] = {'G', 'T', 'G', 'H', 'O', 'S', 'T', '1'};
	constexpr uint32_t GTGhostContainerVersion = 1;
	constexpr uint32_t GTGhostMaxDifficultyChars = 64;

	void GTGhostPutU32(std::vector<uint8_t>& Out, uint32_t V) { for (int K = 0; K < 4; ++K) { Out.push_back(static_cast<uint8_t>(V >> (8 * K))); } }
	void GTGhostPutU64(std::vector<uint8_t>& Out, uint64_t V) { for (int K = 0; K < 8; ++K) { Out.push_back(static_cast<uint8_t>(V >> (8 * K))); } }

	/** Bounds-checked little-endian reader: after a short read every later read returns zero and bOk stays false. */
	struct FGTGhostReader
	{
		const uint8_t* Data = nullptr;
		size_t Size = 0;
		size_t At = 0;
		bool bOk = true;

		bool Need(size_t Count)
		{
			if (!bOk || Size - At < Count) { bOk = false; }
			return bOk;
		}
		uint32_t U32()
		{
			if (!Need(4)) { return 0; }
			uint32_t V = 0;
			for (int K = 0; K < 4; ++K) { V |= static_cast<uint32_t>(Data[At + K]) << (8 * K); }
			At += 4;
			return V;
		}
		uint64_t U64()
		{
			if (!Need(8)) { return 0; }
			uint64_t V = 0;
			for (int K = 0; K < 8; ++K) { V |= static_cast<uint64_t>(Data[At + K]) << (8 * K); }
			At += 8;
			return V;
		}
	};
}

std::string FGTGhostKey::FileName() const
{
	return GTGhostSafeField(MissionId) + "." + GTGhostSafeField(AircraftId) + "." + GTGhostSafeField(Difficulty) + ".gtghost";
}

uint64_t GTGhostMissionFingerprint(const FGTMissionSpec& Mission)
{
	uint64_t Hash = 1469598103934665603ull;   // FNV-1a, 64 bit
	const auto Byte = [&Hash](uint8_t B) { Hash ^= B; Hash *= 1099511628211ull; };
	const auto I64 = [&Byte](int64_t V) { for (int K = 0; K < 8; ++K) { Byte(static_cast<uint8_t>(static_cast<uint64_t>(V) >> (8 * K))); } };
	const auto Dm = [&I64](double V) { I64(GT::IsFinite(V) ? static_cast<int64_t>(std::llround(V * 10.0)) : 0); };   // decimetres: the generator rounds positions to 0.1 m
	for (const char C : Mission.MissionId) { Byte(static_cast<uint8_t>(C)); }
	Byte(0);
	I64(static_cast<int64_t>(Mission.Aircraft));
	Dm(Mission.StartEastM);
	Dm(Mission.StartNorthM);
	Dm(Mission.GoalEastM);
	Dm(Mission.GoalNorthM);
	Dm(Mission.GoalRadiusM);
	I64(static_cast<int64_t>(Mission.Route.size()));
	for (const FGTRoutePoint& P : Mission.Route) { Dm(P.EastM); Dm(P.NorthM); }
	I64(static_cast<int64_t>(Mission.Gates.size()));
	for (const FGTGate& G : Mission.Gates) { Dm(G.CentreM.X); Dm(G.CentreM.Y); Dm(G.CentreM.Z); Dm(G.RadiusM); }
	return Hash;
}

bool GTGhostEligible(const FGTGhostKey& Key, const FGTTrack& Track, const char** OutReason)
{
	const char* Reason = nullptr;
	if (!Key.IsValid()) { Reason = "no ghost slot"; }
	else if (Track.bGhost) { Reason = "a computer ghost is not a run"; }
	else if (Track.Summary.Outcome != EGTRunOutcome::Complete) { Reason = "the run did not reach the goal"; }
	else if (Track.MissionId != Key.MissionId) { Reason = "the track is of another mission"; }
	else if (Track.AircraftId != Key.AircraftId) { Reason = "the track is of another aircraft"; }
	else if (Track.Samples.size() < 2 || !GT::IsFinite(Track.Summary.FlightSeconds) || !(Track.Summary.FlightSeconds > 0.0)) { Reason = "the track is empty"; }
	else
	{
		double Last = -1.e300;
		for (const FGTTrackSample& S : Track.Samples)
		{
			const bool bFinite = GT::IsFinite(S.TimeSeconds) && GT::IsFinite(S.EastM) && GT::IsFinite(S.NorthM) && GT::IsFinite(S.AltitudeM);
			if (!bFinite || S.TimeSeconds < Last) { Reason = "the track is damaged"; break; }
			Last = S.TimeSeconds;
		}
	}
	if (OutReason) { *OutReason = Reason ? Reason : ""; }
	return Reason == nullptr;
}

std::vector<uint8_t> GTSerializeGhostFile(const FGTGhostKey& Key, uint64_t Fingerprint, const FGTTrack& Track)
{
	const std::vector<uint8_t> TrackBytes = Track.Serialize();
	const std::string Difficulty = Key.Difficulty.size() > GTGhostMaxDifficultyChars ? Key.Difficulty.substr(0, GTGhostMaxDifficultyChars) : Key.Difficulty;
	std::vector<uint8_t> Out;
	Out.reserve(8 + 4 + 8 + 4 + Difficulty.size() + 4 + TrackBytes.size());
	Out.insert(Out.end(), GTGhostMagic, GTGhostMagic + 8);
	GTGhostPutU32(Out, GTGhostContainerVersion);
	GTGhostPutU64(Out, Fingerprint);
	GTGhostPutU32(Out, static_cast<uint32_t>(Difficulty.size()));
	Out.insert(Out.end(), Difficulty.begin(), Difficulty.end());
	GTGhostPutU32(Out, static_cast<uint32_t>(TrackBytes.size()));
	Out.insert(Out.end(), TrackBytes.begin(), TrackBytes.end());
	return Out;
}

bool GTDeserializeGhostFile(const uint8_t* Data, size_t Size, std::string& OutDifficulty, uint64_t& OutFingerprint, FGTTrack& OutTrack, std::string* OutError)
{
	const auto Fail = [OutError](const char* Why) { if (OutError) { *OutError = Why; } return false; };
	if (!Data || Size < 8 || std::memcmp(Data, GTGhostMagic, 8) != 0) { return Fail("not a GTGHOST1 file"); }
	FGTGhostReader R;
	R.Data = Data;
	R.Size = Size;
	R.At = 8;
	const uint32_t Version = R.U32();
	if (!R.bOk || Version != GTGhostContainerVersion) { return Fail("unsupported ghost file version"); }
	const uint64_t Fingerprint = R.U64();
	const uint32_t DifficultyChars = R.U32();
	if (!R.bOk || DifficultyChars > GTGhostMaxDifficultyChars || !R.Need(DifficultyChars)) { return Fail("truncated ghost file"); }
	const std::string Difficulty(reinterpret_cast<const char*>(Data + R.At), DifficultyChars);
	R.At += DifficultyChars;
	const uint32_t TrackBytes = R.U32();
	if (!R.bOk || TrackBytes == 0 || Size - R.At != TrackBytes) { return Fail("truncated ghost file"); }
	FGTTrack Track;
	if (!FGTTrack::Deserialize(Data + R.At, TrackBytes, Track, OutError)) { return false; }
	OutDifficulty = Difficulty;
	OutFingerprint = Fingerprint;
	OutTrack = std::move(Track);
	return true;
}

std::shared_ptr<const FGTTrack> FGTGhostStore::GetCabinetBest(const FGTGhostKey& Key, uint64_t Fingerprint)
{
	if (!Key.IsValid()) { return nullptr; }
	FSlot& Slot = Cabinet[Key];
	if (!Slot.bLoaded || Slot.Fingerprint != Fingerprint)
	{
		Slot = FSlot();
		Slot.bLoaded = true;
		Slot.Fingerprint = Fingerprint;
		std::vector<uint8_t> Bytes;
		if (IO.Read && IO.Read(Key.FileName(), Bytes) && !Bytes.empty())
		{
			std::string Difficulty;
			uint64_t FileFingerprint = 0;
			FGTTrack Track;
			if (GTDeserializeGhostFile(Bytes.data(), Bytes.size(), Difficulty, FileFingerprint, Track) && FileFingerprint == Fingerprint && Difficulty == Key.Difficulty
				&& GTGhostEligible(Key, Track))
			{
				Slot.Track = std::make_shared<const FGTTrack>(std::move(Track));
			}
		}
	}
	return Slot.Track;
}

std::shared_ptr<const FGTTrack> FGTGhostStore::GetOwnBest(const FGTGhostKey& Key, uint64_t Fingerprint) const
{
	const auto It = Own.find(Key);
	return (It != Own.end() && It->second.Fingerprint == Fingerprint) ? It->second.Track : nullptr;
}

FGTGhostOffer FGTGhostStore::Offer(const FGTGhostKey& Key, uint64_t Fingerprint, const FGTTrack& Track)
{
	FGTGhostOffer Result;
	const char* Reason = "";
	if (!GTGhostEligible(Key, Track, &Reason)) { Result.Reason = Reason; return Result; }
	Result.bEligible = true;
	const double Seconds = Track.Summary.FlightSeconds;
	std::shared_ptr<const FGTTrack> Shared;

	FSlot& Mine = Own[Key];
	if (Mine.Fingerprint != Fingerprint) { Mine = FSlot(); Mine.Fingerprint = Fingerprint; }
	Mine.bLoaded = true;
	if (Mine.Track) { Result.PreviousOwnSeconds = Mine.Track->Summary.FlightSeconds; }
	if (!Mine.Track || Seconds < Mine.Track->Summary.FlightSeconds)
	{
		Shared = std::make_shared<const FGTTrack>(Track);
		Mine.Track = Shared;
		Result.bOwnBest = true;
	}

	const std::shared_ptr<const FGTTrack> Best = GetCabinetBest(Key, Fingerprint);
	if (Best) { Result.PreviousCabinetSeconds = Best->Summary.FlightSeconds; }
	if (!Best || Seconds < Best->Summary.FlightSeconds)
	{
		if (!Shared) { Shared = std::make_shared<const FGTTrack>(Track); }
		Cabinet[Key].Track = Shared;
		Result.bCabinetBest = true;
		Result.bSaved = IO.Write && IO.Write(Key.FileName(), GTSerializeGhostFile(Key, Fingerprint, *Shared));
	}
	return Result;
}

FGTGhostSelection FGTGhostStore::Select(const FGTGhostKey& Key, uint64_t Fingerprint, EGTGhostChoice Choice)
{
	FGTGhostSelection Selection;
	if (Choice == EGTGhostChoice::Off || !Key.IsValid()) { return Selection; }
	const std::shared_ptr<const FGTTrack> Mine = GetOwnBest(Key, Fingerprint);
	const std::shared_ptr<const FGTTrack> Best = GetCabinetBest(Key, Fingerprint);
	Selection.bOwnIsCabinetBest = Mine && Best && Mine->Summary.FlightSeconds <= Best->Summary.FlightSeconds;
	if (Choice != EGTGhostChoice::Cabinet && Mine) { Selection.Kind = EGTGhostKind::Own; Selection.Track = Mine; }
	else if (Choice != EGTGhostChoice::Own && Best) { Selection.Kind = EGTGhostKind::Cabinet; Selection.Track = Best; }
	if (Selection.Track) { Selection.Seconds = Selection.Track->Summary.FlightSeconds; }
	return Selection;
}

FGTVec3 FGTGhostPose::Forward() const
{
	const double Cp = std::cos(PitchRadians);
	return FGTVec3(std::sin(HeadingRadians) * Cp, std::cos(HeadingRadians) * Cp, std::sin(PitchRadians));
}

FGTVec3 FGTGhostPose::Up() const
{
	const double Sh = std::sin(HeadingRadians), Ch = std::cos(HeadingRadians), Sp = std::sin(PitchRadians), Cp = std::cos(PitchRadians);
	const FGTVec3 LevelUp(-Sh * Sp, -Ch * Sp, Cp);   // up of the aircraft before the bank
	const FGTVec3 Right(Ch, -Sh, 0.0);                // its right wing (east when heading north)
	return LevelUp * std::cos(BankRadians) + Right * std::sin(BankRadians);   // banked right, the up vector leans to the right
}

void FGTGhostPlayback::SetTrack(std::shared_ptr<const FGTTrack> InTrack, const FGTGhostPlaybackConfig& InConfig)
{
	Track = std::move(InTrack);
	Config = InConfig;
	Restart();
}

void FGTGhostPlayback::Restart()
{
	Cursor = 0;
	NearSegment = 0;
	LastReacquireSeconds = -1.e9;
	LastHeadingRadians = 0.0;
	bHaveHeading = false;
	if (!HasTrack()) { return; }
	// A ghost that starts in the hover (a multirotor) has no direction yet: it faces the way it first moves.
	const std::vector<FGTTrackSample>& S = Track->Samples;
	for (size_t I = 1; I < S.size(); ++I)
	{
		const double Dx = S[I].EastM - S[0].EastM, Dy = S[I].NorthM - S[0].NorthM;
		if (Dx * Dx + Dy * Dy >= 1.0) { LastHeadingRadians = std::atan2(Dx, Dy); bHaveHeading = true; break; }
	}
}

size_t FGTGhostPlayback::IndexAt(double T, size_t Hint) const
{
	const std::vector<FGTTrackSample>& S = Track->Samples;
	const size_t Last = S.size() - 1;
	size_t I = Hint > Last ? Last : Hint;
	const size_t Probe = I + 16 > Last ? Last : I + 16;
	if (S[I].TimeSeconds > T || (Probe > I && S[Probe].TimeSeconds <= T))
	{
		// Behind the hint or far ahead of it (a seek): the last sample at or before T by bisection.
		size_t Lo = 0, Hi = Last;
		while (Lo < Hi)
		{
			const size_t Mid = (Lo + Hi + 1) / 2;
			if (S[Mid].TimeSeconds <= T) { Lo = Mid; } else { Hi = Mid - 1; }
		}
		return Lo;
	}
	while (I < Last && S[I + 1].TimeSeconds <= T) { ++I; }
	return I;
}

FGTVec3 FGTGhostPlayback::PositionAt(double T, size_t Hint) const
{
	const std::vector<FGTTrackSample>& S = Track->Samples;
	const size_t I = IndexAt(T, Hint);
	const FGTTrackSample& A = S[I];
	if (I + 1 >= S.size() || T <= A.TimeSeconds) { return FGTVec3(A.EastM, A.NorthM, A.AltitudeM); }
	const FGTTrackSample& B = S[I + 1];
	const double Span = B.TimeSeconds - A.TimeSeconds;
	const double F = Span > 0.0 ? GT::Clamp((T - A.TimeSeconds) / Span, 0.0, 1.0) : 0.0;
	return FGTVec3(A.EastM + (B.EastM - A.EastM) * F, A.NorthM + (B.NorthM - A.NorthM) * F, A.AltitudeM + (B.AltitudeM - A.AltitudeM) * F);
}

FGTGhostPlayback::FDirection FGTGhostPlayback::DirectionAt(double T, size_t Hint) const
{
	FDirection D;
	const std::vector<FGTTrackSample>& S = Track->Samples;
	const double Ta = std::max(S.front().TimeSeconds, T - Config.DirectionHalfWindowSeconds);
	const double Tb = std::min(S.back().TimeSeconds, T + Config.DirectionHalfWindowSeconds);
	const double Dt = Tb - Ta;
	if (!(Dt > 1.e-6)) { return D; }
	const FGTVec3 A = PositionAt(Ta, Hint), B = PositionAt(Tb, Hint);
	const double Dx = B.X - A.X, Dy = B.Y - A.Y, Dz = B.Z - A.Z;
	const double Horizontal = std::sqrt(Dx * Dx + Dy * Dy);
	D.HorizontalSpeedMps = Horizontal / Dt;
	D.SpeedMps = std::sqrt(Horizontal * Horizontal + Dz * Dz) / Dt;
	if (D.HorizontalSpeedMps < Config.MinSpeedMps) { return D; }
	D.bMoving = true;
	D.HeadingRadians = std::atan2(Dx, Dy);
	D.PitchRadians = std::atan2(Dz, Horizontal);
	return D;
}

FGTGhostPose FGTGhostPlayback::PoseAt(double TimeSeconds)
{
	FGTGhostPose Pose;
	if (!HasTrack() || !GT::IsFinite(TimeSeconds)) { return Pose; }
	const std::vector<FGTTrackSample>& S = Track->Samples;
	const double T0 = S.front().TimeSeconds, T1 = S.back().TimeSeconds;
	const double T = GT::Clamp(TimeSeconds, T0, T1);
	Cursor = IndexAt(T, Cursor);
	Pose.bValid = true;
	Pose.bFinished = TimeSeconds >= T1;
	Pose.TimeSeconds = T;
	Pose.PositionM = PositionAt(T, Cursor);
	const FDirection Here = DirectionAt(T, Cursor);
	Pose.SpeedMps = Here.SpeedMps;
	if (!Here.bMoving)
	{
		Pose.HeadingRadians = bHaveHeading ? LastHeadingRadians : 0.0;   // hovering or climbing straight up: keep the last heading, level
		return Pose;
	}
	Pose.HeadingRadians = Here.HeadingRadians;
	Pose.PitchRadians = GT::Clamp(Here.PitchRadians, -Config.MaxPitchRadians, Config.MaxPitchRadians);
	LastHeadingRadians = Here.HeadingRadians;
	bHaveHeading = true;
	// The bank of a coordinated turn at the turn rate measured between the directions either side: tan(bank) = speed x rate / g.
	const double Ta = std::max(T0, T - Config.BankHalfWindowSeconds), Tb = std::min(T1, T + Config.BankHalfWindowSeconds);
	if (Tb - Ta > 1.e-6)
	{
		const FDirection Before = DirectionAt(Ta, Cursor), After = DirectionAt(Tb, Cursor);
		if (Before.bMoving && After.bMoving)
		{
			const double Rate = GT::UnwindRadians(After.HeadingRadians - Before.HeadingRadians) / (Tb - Ta);
			Pose.BankRadians = GT::Clamp(std::atan(Here.HorizontalSpeedMps * Rate / GT::Gravity), -Config.MaxBankRadians, Config.MaxBankRadians);
		}
	}
	return Pose;
}

bool FGTGhostPlayback::UpdateDelta(const FGTVec3& PlayerPositionM, double RunTimeSeconds, double MaxOffTrackM, double& OutDeltaSeconds)
{
	if (!Track || Track->Samples.size() < 2 || !GT::IsFinite(RunTimeSeconds)) { return false; }
	const std::vector<FGTTrackSample>& S = Track->Samples;
	const size_t LastSegment = S.size() - 2;
	if (NearSegment > LastSegment) { NearSegment = LastSegment; }
	double BestD2 = 1.e300, BestTime = 0.0;
	size_t BestSegment = NearSegment;
	const auto Scan = [&](size_t From, size_t To)
	{
		for (size_t I = From; I <= To; ++I)
		{
			const FGTTrackSample& A = S[I];
			const FGTTrackSample& B = S[I + 1];
			const double Dx = B.EastM - A.EastM, Dy = B.NorthM - A.NorthM;
			const double Len2 = Dx * Dx + Dy * Dy;
			const double F = Len2 > 1.e-12 ? GT::Clamp(((PlayerPositionM.X - A.EastM) * Dx + (PlayerPositionM.Y - A.NorthM) * Dy) / Len2, 0.0, 1.0) : 0.0;
			const double D2 = GT::Square(A.EastM + Dx * F - PlayerPositionM.X) + GT::Square(A.NorthM + Dy * F - PlayerPositionM.Y);
			if (D2 < BestD2) { BestD2 = D2; BestSegment = I; BestTime = A.TimeSeconds + (B.TimeSeconds - A.TimeSeconds) * F; }
		}
	};
	const size_t Window = static_cast<size_t>(Config.DeltaWindowSamples > 1 ? Config.DeltaWindowSamples : 1);
	Scan(NearSegment, std::min(LastSegment, NearSegment + Window));
	const double Limit2 = MaxOffTrackM > 0.0 ? MaxOffTrackM * MaxOffTrackM : 1.e300;
	if (BestD2 > Limit2)
	{
		// Lost (a short cut, or far off the line): once a second look further ahead for where the player has rejoined the ghost's path.
		if (RunTimeSeconds < LastReacquireSeconds || RunTimeSeconds - LastReacquireSeconds >= 1.0)
		{
			LastReacquireSeconds = RunTimeSeconds;
			const size_t Far = static_cast<size_t>(Config.ReacquireWindowSamples > 1 ? Config.ReacquireWindowSamples : 1);
			Scan(NearSegment, std::min(LastSegment, NearSegment + Far));
		}
		if (BestD2 > Limit2) { return false; }
	}
	NearSegment = BestSegment;
	OutDeltaSeconds = RunTimeSeconds - BestTime;
	return true;
}
