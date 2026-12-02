#include "Radar/GTRadar.h"

FGTRadarSample GTSampleRadar(const IGTFloorQuery* Floor, double EastM, double NorthM, double AltitudeM)
{
	FGTRadarSample S;
	S.AltitudeM = AltitudeM;
	double FloorM = 0.0;
	if (Floor && Floor->GetFloorHeightM(EastM, NorthM, FloorM) && GT::IsFinite(FloorM))
	{
		S.bFloorKnown = true;
		S.FloorM = FloorM;
		S.MarginM = AltitudeM - FloorM;
		S.HiddenMarginM = FloorM - AltitudeM;
		S.bSeen = S.MarginM > 0.0;
	}
	return S;
}

void FGTExposureTracker::Reset(const FGTLockConfig& InConfig)
{
	*this = FGTExposureTracker();
	Config = InConfig;
}

bool FGTExposureTracker::Tick(double Dt, const FGTRadarSample& Sample)
{
	if (Dt <= 0.0) { return false; }
	ElapsedSeconds += Dt;
	const bool bWasSeen = bSeenNow;
	bSeenNow = Sample.bSeen;
	bool bNewLock = false;
	if (!Sample.bFloorKnown)
	{
		NoDataSeconds += Dt;
		// No data: hold the timer where it is, neither punish nor reward.
		if (bWasSeen) { CurrentSegmentSeconds = 0.0; }
		return false;
	}
	if (Sample.bSeen)
	{
		if (!bWasSeen) { ++SeenSegments; CurrentSegmentSeconds = 0.0; }
		CurrentSegmentSeconds += Dt;
		LongestSegmentSeconds = std::max(LongestSegmentSeconds, CurrentSegmentSeconds);
		ExposureSeconds += Dt;
		LockTimerSeconds += Dt;
		PeakLockTimerSeconds = std::max(PeakLockTimerSeconds, LockTimerSeconds);
		if (!bLocked && LockTimerSeconds >= Config.LockSeconds - 1.e-9)
		{
			bLocked = true;
			bNewLock = true;
		}
	}
	else
	{
		CurrentSegmentSeconds = 0.0;
		HiddenSeconds += Dt;
		LockTimerSeconds = std::max(0.0, LockTimerSeconds - Config.DecayPerSecond * Dt);
		if (!bHasClosestCall || Sample.HiddenMarginM < ClosestCallM)
		{
			bHasClosestCall = true;
			ClosestCallM = Sample.HiddenMarginM;
			ClosestCallTimeSeconds = ElapsedSeconds;
		}
	}
	return bNewLock;
}
