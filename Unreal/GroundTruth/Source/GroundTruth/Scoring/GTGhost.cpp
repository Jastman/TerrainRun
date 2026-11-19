#include "Scoring/GTGhost.h"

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
