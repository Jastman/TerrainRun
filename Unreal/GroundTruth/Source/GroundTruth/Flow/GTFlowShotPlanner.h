#pragma once

// Decides WHEN to take a screenshot during a flow run (WS5): one per state change after a settle time, plus a mid-way shot in Fly, a
// shot after the lens changes in the Brief, and one near the end of the Scan. Plain C++, header-only, tested; the director turns each
// order into a screenshot request. Times are real (unclamped) seconds.

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "Flow/GTFlowSnapshot.h"

struct FGTShotOrder
{
	std::string Name;       // e.g. "brief", "fly_mid"; the file is NN_<name>.png
	EGTFlowState State = EGTFlowState::Wall;
	uint32_t Serial = 0;
};

class FGTFlowShotPlanner
{
public:
	double SettleSeconds = 1.5;
	double ScanSeconds = 8.0;
	double ScanEndLeadSeconds = 0.8;
	double FlyMidProgress = 0.5;
	/** Capture only (-GTShotEvery=<s>, 0 = off, the default): an extra shot every this many seconds in Fly, named fly_tNNN (seconds in Fly). */
	double FlyEverySeconds = 0.0;
	/** Capture only (-GTBriefShotEvery=<s>, 0 = off): an extra shot every this many seconds in the Brief, named brief_tNNN (seconds in the Brief), to judge the hologram's animation. */
	double BriefEverySeconds = 0.0;
	/** Capture only (-GTDropShotEvery=<s>, 0 = off): an extra shot every this many seconds in the Drop dive, named drop_tNNN (tenths of a second in the Drop), to judge the zoom transition. */
	double DropEverySeconds = 0.0;

	/** Advance by RealDt and return the shots due now, in order. StateSeconds is the flow's time in the state; FlyProgress is 0..1. */
	std::vector<FGTShotOrder> Update(double RealDt, EGTFlowState State, uint32_t Serial, double StateSeconds, double FlyProgress, EGTLens Lens)
	{
		Now += RealDt > 0.0 ? RealDt : 0.0;
		if (Serial != LastSerial)
		{
			LastSerial = Serial;
			bFlyMid = bScanEnd = bScanMid = false;
			NextFlyEvery = FlyEverySeconds;
			NextBriefEvery = BriefEverySeconds;
			NextDropEvery = 0.0;
			LastLens = Lens;
			Pending.push_back({{GTFlowStateName(State), State, Serial}, Now + SettleSeconds});
			Lower(Pending.back().Order.Name);
		}
		if (State == EGTFlowState::Fly && !bFlyMid && FlyProgress >= FlyMidProgress)
		{
			bFlyMid = true;
			Pending.push_back({{"fly_mid", State, Serial}, Now});
		}
		if (State == EGTFlowState::Fly && FlyEverySeconds > 0.0 && StateSeconds >= NextFlyEvery)
		{
			char Name[32];
			std::snprintf(Name, sizeof(Name), "fly_t%03d", static_cast<int>(NextFlyEvery + 0.5));
			NextFlyEvery += FlyEverySeconds;
			Pending.push_back({{Name, State, Serial}, Now});
		}
		if (State == EGTFlowState::Drop && DropEverySeconds > 0.0 && StateSeconds >= NextDropEvery)
		{
			char Name[32];
			std::snprintf(Name, sizeof(Name), "drop_t%03d", static_cast<int>(NextDropEvery * 10.0 + 0.5));
			NextDropEvery += DropEverySeconds;
			Pending.push_back({{Name, State, Serial}, Now});
		}
		if (State == EGTFlowState::Brief && BriefEverySeconds > 0.0 && StateSeconds >= NextBriefEvery)
		{
			char Name[32];
			std::snprintf(Name, sizeof(Name), "brief_t%03d", static_cast<int>(NextBriefEvery + 0.5));
			NextBriefEvery += BriefEverySeconds;
			Pending.push_back({{Name, State, Serial}, Now});
		}
		if (State == EGTFlowState::Scan && !bScanMid && StateSeconds >= 0.72 * ScanSeconds)
		{
			bScanMid = true;
			Pending.push_back({{"scan_mid", State, Serial}, Now});
		}
		if (State == EGTFlowState::Scan && !bScanEnd && StateSeconds >= ScanSeconds - ScanEndLeadSeconds)
		{
			bScanEnd = true;
			Pending.push_back({{"scan_end", State, Serial}, Now});
		}
		if (State == EGTFlowState::Brief && Lens != LastLens)
		{
			LastLens = Lens;
			Pending.push_back({{"brief_lens", State, Serial}, Now + SettleSeconds});
		}
		std::vector<FGTShotOrder> Due;
		for (size_t I = 0; I < Pending.size();)
		{
			if (Pending[I].Due <= Now)
			{
				// A shot whose state has already ended would show the wrong screen: drop it.
				if (Pending[I].Order.Serial == Serial) { Due.push_back(Pending[I].Order); }
				else { ++Dropped; }
				Pending.erase(Pending.begin() + static_cast<long>(I));
			}
			else { ++I; }
		}
		return Due;
	}

	bool HasPending() const { return !Pending.empty(); }
	int GetDropped() const { return Dropped; }

private:
	struct FItem { FGTShotOrder Order; double Due; };
	static void Lower(std::string& S) { for (char& C : S) { if (C >= 'A' && C <= 'Z') { C = static_cast<char>(C + 32); } } }

	std::vector<FItem> Pending;
	double Now = 0.0;
	uint32_t LastSerial = 0xFFFFFFFFu;
	EGTLens LastLens = EGTLens::Exposure;
	bool bFlyMid = false;
	double NextFlyEvery = 0.0;
	double NextBriefEvery = 0.0;
	double NextDropEvery = 0.0;
	bool bScanEnd = false;
	bool bScanMid = false;
	int Dropped = 0;
};
