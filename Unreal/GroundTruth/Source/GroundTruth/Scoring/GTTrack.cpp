#include "Scoring/GTTrack.h"

#include <cstdio>
#include <cstring>
#include <utility>

namespace
{
	constexpr char Magic[6] = {'G', 'T', 'T', 'R', 'K', '1'};
	constexpr size_t MaxStringBytes = 256;
	constexpr size_t MaxSamples = 1u << 22;  // far above any run; guards against a corrupted count
	constexpr size_t SampleBytes = 5 * 8 + 1;

	struct FWriter
	{
		std::vector<uint8_t>& Out;
		void U8(uint8_t V) { Out.push_back(V); }
		void U32(uint32_t V) { for (int I = 0; I < 4; ++I) { Out.push_back(static_cast<uint8_t>(V >> (8 * I))); } }
		void U64(uint64_t V) { for (int I = 0; I < 8; ++I) { Out.push_back(static_cast<uint8_t>(V >> (8 * I))); } }
		void F64(double V) { uint64_t Bits; std::memcpy(&Bits, &V, 8); U64(Bits); }
		void Str(const std::string& S) { U32(static_cast<uint32_t>(S.size())); Out.insert(Out.end(), S.begin(), S.end()); }
	};

	struct FReader
	{
		const uint8_t* Data;
		size_t Size;
		size_t Pos = 0;
		bool bOk = true;

		bool Need(size_t N) { if (!bOk || Size - Pos < N) { bOk = false; } return bOk; }
		uint8_t U8() { if (!Need(1)) { return 0; } return Data[Pos++]; }
		uint32_t U32() { if (!Need(4)) { return 0; } uint32_t V = 0; for (int I = 0; I < 4; ++I) { V |= static_cast<uint32_t>(Data[Pos++]) << (8 * I); } return V; }
		uint64_t U64() { if (!Need(8)) { return 0; } uint64_t V = 0; for (int I = 0; I < 8; ++I) { V |= static_cast<uint64_t>(Data[Pos++]) << (8 * I); } return V; }
		double F64() { const uint64_t Bits = U64(); double V; std::memcpy(&V, &Bits, 8); return V; }
		std::string Str()
		{
			const uint32_t N = U32();
			if (!bOk || N > MaxStringBytes || !Need(N)) { bOk = false; return std::string(); }
			std::string S(reinterpret_cast<const char*>(Data + Pos), N);
			Pos += N;
			return S;
		}
	};
}

std::vector<uint8_t> FGTTrack::Serialize() const
{
	std::vector<uint8_t> Out;
	Out.reserve(128 + Samples.size() * SampleBytes);
	Out.insert(Out.end(), Magic, Magic + 6);
	FWriter W{Out};
	W.U32(FormatVersion);
	W.Str(AircraftId);
	W.Str(MissionId);
	W.U32(Seed);
	W.U32(SampleIntervalTicks);
	W.U8(bGhost ? 1 : 0);
	W.Str(Summary.AircraftId);
	W.Str(Summary.MissionId);
	W.U8(static_cast<uint8_t>(Summary.Outcome));
	W.F64(Summary.FlightSeconds);
	W.F64(Summary.ExposureSeconds);
	W.F64(Summary.HiddenSeconds);
	W.U32(static_cast<uint32_t>(Summary.SeenSegments));
	W.F64(Summary.LongestSeenSegmentSeconds);
	W.F64(Summary.PeakLockSeconds);
	W.U8(Summary.bHasClosestCall ? 1 : 0);
	W.F64(Summary.ClosestCallM);
	W.F64(Summary.ClosestCallTimeSeconds);
	W.U32(static_cast<uint32_t>(Summary.Contacts));
	W.F64(Summary.DistanceFlownM);
	W.F64(Summary.ParSeconds);
	W.U32(static_cast<uint32_t>(Summary.GatesTotal));
	W.U32(static_cast<uint32_t>(Summary.GatesPassed));
	W.U32(static_cast<uint32_t>(Summary.GatesMissed));
	W.U32(static_cast<uint32_t>(Summary.GateBestStreak));
	W.U32(static_cast<uint32_t>(Summary.GateBullseyes));
	W.U32(static_cast<uint32_t>(Summary.LinePoints));
	W.F64(Summary.GatePrecision);
	W.F64(Summary.CloseHiddenSeconds);
	W.F64(Summary.CloseHiddenBestStreakSeconds);
	W.U32(static_cast<uint32_t>(Summary.CloseHiddenPoints));
	W.U8(Summary.bAcquisitionAttempted ? 1 : 0);
	W.U8(Summary.bAcquisitionSuccess ? 1 : 0);
	W.U32(static_cast<uint32_t>(Summary.AcquisitionPoints));
	W.U32(static_cast<uint32_t>(Summary.AcquisitionEntered));
	W.U64(Summary.AcquisitionSeed);
	W.U8(Summary.AcquisitionDevice);
	W.U8(Summary.AcquisitionMode);
	for (const uint8_t V : Summary.AcquisitionSequence) { W.U8(V); }
	W.U32(static_cast<uint32_t>(Samples.size()));
	for (const FGTTrackSample& S : Samples)
	{
		W.F64(S.TimeSeconds); W.F64(S.EastM); W.F64(S.NorthM); W.F64(S.AltitudeM); W.F64(S.MarginM); W.U8(S.Flags);
	}
	return Out;
}

bool FGTTrack::Deserialize(const uint8_t* Data, size_t Size, FGTTrack& OutTrack, std::string* OutError)
{
	auto Fail = [&](const char* Why) { if (OutError) { *OutError = Why; } return false; };
	if (!Data || Size < 6 + 4 || std::memcmp(Data, Magic, 6) != 0) { return Fail("not a GTTRK1 track"); }
	FReader R{Data, Size};
	R.Pos = 6;
	const uint32_t Version = R.U32();
	if (Version < 1 || Version > FormatVersion) { return Fail("unsupported track version"); }
	FGTTrack T;
	T.AircraftId = R.Str();
	T.MissionId = R.Str();
	T.Seed = R.U32();
	T.SampleIntervalTicks = R.U32();
	T.bGhost = R.U8() != 0;
	T.Summary.AircraftId = R.Str();
	T.Summary.MissionId = R.Str();
	const uint8_t Outcome = R.U8();
	if (Outcome > static_cast<uint8_t>(EGTRunOutcome::Crashed)) { return Fail("bad outcome"); }
	T.Summary.Outcome = static_cast<EGTRunOutcome>(Outcome);
	T.Summary.FlightSeconds = R.F64();
	T.Summary.ExposureSeconds = R.F64();
	T.Summary.HiddenSeconds = R.F64();
	T.Summary.SeenSegments = static_cast<int32_t>(R.U32());
	T.Summary.LongestSeenSegmentSeconds = R.F64();
	T.Summary.PeakLockSeconds = R.F64();
	T.Summary.bHasClosestCall = R.U8() != 0;
	T.Summary.ClosestCallM = R.F64();
	T.Summary.ClosestCallTimeSeconds = R.F64();
	T.Summary.Contacts = static_cast<int32_t>(R.U32());
	T.Summary.DistanceFlownM = R.F64();
	T.Summary.ParSeconds = R.F64();
	if (Version >= 2)
	{
		T.Summary.GatesTotal = static_cast<int32_t>(R.U32());
		T.Summary.GatesPassed = static_cast<int32_t>(R.U32());
		T.Summary.GatesMissed = static_cast<int32_t>(R.U32());
		T.Summary.GateBestStreak = static_cast<int32_t>(R.U32());
		T.Summary.GateBullseyes = static_cast<int32_t>(R.U32());
		T.Summary.LinePoints = static_cast<int32_t>(R.U32());
		T.Summary.GatePrecision = R.F64();
		T.Summary.CloseHiddenSeconds = R.F64();
		T.Summary.CloseHiddenBestStreakSeconds = R.F64();
		T.Summary.CloseHiddenPoints = static_cast<int32_t>(R.U32());
	}
	if (Version >= 3)
	{
		T.Summary.bAcquisitionAttempted = R.U8() != 0;
		T.Summary.bAcquisitionSuccess = R.U8() != 0;
		T.Summary.AcquisitionPoints = static_cast<int32_t>(R.U32());
		T.Summary.AcquisitionEntered = static_cast<int32_t>(R.U32());
		T.Summary.AcquisitionSeed = R.U64();
		T.Summary.AcquisitionDevice = R.U8();
		T.Summary.AcquisitionMode = R.U8();
		for (uint8_t& V : T.Summary.AcquisitionSequence) { V = R.U8(); }
	}
	const uint32_t Count = R.U32();
	if (!R.bOk) { return Fail("truncated header"); }
	if (Count > MaxSamples || static_cast<size_t>(Count) * SampleBytes > Size - R.Pos) { return Fail("sample count does not fit the data"); }
	T.Samples.resize(Count);
	for (FGTTrackSample& S : T.Samples)
	{
		S.TimeSeconds = R.F64(); S.EastM = R.F64(); S.NorthM = R.F64(); S.AltitudeM = R.F64(); S.MarginM = R.F64(); S.Flags = R.U8();
	}
	if (!R.bOk) { return Fail("truncated samples"); }
	if (R.Pos != Size) { return Fail("trailing bytes"); }
	OutTrack = std::move(T);
	return true;
}

bool FGTTrack::operator==(const FGTTrack& O) const
{
	return AircraftId == O.AircraftId && MissionId == O.MissionId && Seed == O.Seed && SampleIntervalTicks == O.SampleIntervalTicks
		&& bGhost == O.bGhost && Summary == O.Summary && Samples == O.Samples;
}

bool FGTTrack::SampleAt(double T, FGTTrackSample& Out) const
{
	if (Samples.empty()) { return false; }
	if (T <= Samples.front().TimeSeconds) { Out = Samples.front(); return true; }
	if (T >= Samples.back().TimeSeconds) { Out = Samples.back(); return true; }
	// Binary search for the first sample at or after T.
	size_t Lo = 0, Hi = Samples.size() - 1;
	while (Hi - Lo > 1)
	{
		const size_t Mid = (Lo + Hi) / 2;
		if (Samples[Mid].TimeSeconds <= T) { Lo = Mid; } else { Hi = Mid; }
	}
	const FGTTrackSample& A = Samples[Lo];
	const FGTTrackSample& B = Samples[Hi];
	const double Span = B.TimeSeconds - A.TimeSeconds;
	const double F = Span > 0.0 ? (T - A.TimeSeconds) / Span : 0.0;
	Out.TimeSeconds = T;
	Out.EastM = A.EastM + (B.EastM - A.EastM) * F;
	Out.NorthM = A.NorthM + (B.NorthM - A.NorthM) * F;
	Out.AltitudeM = A.AltitudeM + (B.AltitudeM - A.AltitudeM) * F;
	Out.MarginM = A.MarginM + (B.MarginM - A.MarginM) * F;
	Out.Flags = A.Flags;
	return true;
}

std::string FGTTrack::ToCsv() const
{
	std::string Out = "t,east,north,alt,margin,seen\n";
	char Line[160];
	for (const FGTTrackSample& S : Samples)
	{
		std::snprintf(Line, sizeof(Line), "%.4f,%.3f,%.3f,%.3f,%.3f,%d\n", S.TimeSeconds, S.EastM, S.NorthM, S.AltitudeM, S.MarginM, S.IsSeen() ? 1 : 0);
		Out += Line;
	}
	return Out;
}

void FGTTrackRecorder::Reset(const std::string& AircraftId, const std::string& MissionId, uint32_t Seed, uint32_t SampleIntervalTicks, bool bGhost)
{
	Track = FGTTrack();
	Track.AircraftId = AircraftId;
	Track.MissionId = MissionId;
	Track.Seed = Seed;
	Track.SampleIntervalTicks = SampleIntervalTicks == 0 ? 1 : SampleIntervalTicks;
	Track.bGhost = bGhost;
}

void FGTTrackRecorder::OnTick(uint64_t TickIndex, const FGTTrackSample& Sample)
{
	if (TickIndex % Track.SampleIntervalTicks == 0) { Track.Samples.push_back(Sample); }
}

void FGTTrackRecorder::ForceRecord(const FGTTrackSample& Sample)
{
	if (Track.Samples.empty() || Track.Samples.back().TimeSeconds != Sample.TimeSeconds) { Track.Samples.push_back(Sample); }
}
