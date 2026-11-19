#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "Scoring/GTRunSummary.h"

/** Bit flags of a track sample. */
namespace GTTrackFlags
{
	constexpr uint8_t Seen = 1 << 0;
	constexpr uint8_t FloorKnown = 1 << 1;
	constexpr uint8_t Locked = 1 << 2;
	constexpr uint8_t Contact = 1 << 3;
}

/** One recorded sample: time, position (local ENU metres, absolute height), radar margin (aircraft minus floor, metres) and
 *  the seen flag. The debrief colors the line cyan where hidden and red where seen from these. */
struct FGTTrackSample
{
	double TimeSeconds = 0.0;
	double EastM = 0.0;
	double NorthM = 0.0;
	double AltitudeM = 0.0;
	double MarginM = 0.0;
	uint8_t Flags = 0;

	bool IsSeen() const { return (Flags & GTTrackFlags::Seen) != 0; }
	bool operator==(const FGTTrackSample& O) const
	{
		return TimeSeconds == O.TimeSeconds && EastM == O.EastM && NorthM == O.NorthM && AltitudeM == O.AltitudeM && MarginM == O.MarginM && Flags == O.Flags;
	}
};

/**
 * A recorded run: header (aircraft and mission ids, seed, sample interval, whether it is a ghost), the run summary and the
 * samples. Round-trips losslessly through Serialize/Deserialize (little-endian, doubles stored as their raw 64 bits, magic
 * "GTTRK1"). The format is versioned; Deserialize rejects anything truncated or malformed without reading out of range.
 */
struct FGTTrack
{
	/** 3 (2026-11-12) adds the acquisition fields after CloseHiddenPoints; version 1 and 2 tracks still load (those fields zero, not attempted). */
	/** 2 (2026-11-09) adds the gate and close-and-hidden summary fields after ParSeconds; version 1 tracks still load (those fields zero). */
	static constexpr uint32_t FormatVersion = 3;

	std::string AircraftId;
	std::string MissionId;
	uint32_t Seed = 0;
	/** Fixed ticks (1/120 s) between samples. */
	uint32_t SampleIntervalTicks = 12;
	bool bGhost = false;
	FGTRunSummary Summary;
	std::vector<FGTTrackSample> Samples;

	std::vector<uint8_t> Serialize() const;
	/** On failure returns false, leaves OutTrack unchanged and (if given) writes the reason to OutError. */
	static bool Deserialize(const uint8_t* Data, size_t Size, FGTTrack& OutTrack, std::string* OutError = nullptr);
	bool operator==(const FGTTrack& O) const;

	/** Linear interpolation at TimeSeconds, clamped to the first and last sample. False when empty. Used for ghost playback,
	 *  so playback depends on sim time and never on frame rate. */
	bool SampleAt(double TimeSeconds, FGTTrackSample& Out) const;
	/** "t,east,north,alt,margin,seen" lines, for debugging and the debrief prototype. */
	std::string ToCsv() const;
};

/** Collects samples at a fixed tick interval. The run core owns one. */
class FGTTrackRecorder
{
public:
	void Reset(const std::string& AircraftId, const std::string& MissionId, uint32_t Seed, uint32_t SampleIntervalTicks, bool bGhost);
	/** Call every fixed tick with the 0-based tick index; records when the index hits the interval. */
	void OnTick(uint64_t TickIndex, const FGTTrackSample& Sample);
	/** Always records (used for the final sample). */
	void ForceRecord(const FGTTrackSample& Sample);
	FGTTrack& GetTrack() { return Track; }
	const FGTTrack& GetTrack() const { return Track; }

private:
	FGTTrack Track;
};
