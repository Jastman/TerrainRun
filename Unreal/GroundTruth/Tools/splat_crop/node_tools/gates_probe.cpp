// Probe: which gates does the headless route pilot pass or miss on a mission? (engine-free, built with MSVC against the game's core sources)
#include <cstdio>
#include <cstring>
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "Flight/GTFlightRun.h"
#include "Flight/GTRoutePilot.h"
#include "Greybox/GTGreyboxMission.h"
#include "Scoring/GTScoring.h"

static std::string Root;
static bool ReadBytes(const std::string& Path, std::vector<uint8_t>& Out)
{
	std::ifstream In(Path, std::ios::binary);
	if (!In) { return false; }
	Out.assign(std::istreambuf_iterator<char>(In), std::istreambuf_iterator<char>());
	return true;
}

int main(int argc, char** argv)
{
	if (argc < 4) { std::printf("usage: gates_probe <project dir> <AIRCRAFT> <mission id> [agl] \n"); return 2; }
	Root = argv[1];
	const double Agl = argc > 4 ? std::atof(argv[4]) : 22.0;
	std::vector<uint8_t> Json;
	if (!ReadBytes(Root + "/Config/missions.json", Json)) { std::printf("cannot read missions.json\n"); return 2; }
	const std::string Text(Json.begin(), Json.end());
	FGTReadProjectFile Reader = [](const std::string& Relative, std::vector<uint8_t>& Out) { return ReadBytes(Root + "/" + Relative, Out); };
	FGTGreyboxMission M;
	std::string Error;
	if (!GTLoadGreyboxMission(Text, Reader, argv[2], argv[3], M, Error)) { std::printf("load failed: %s\n", Error.c_str()); return 2; }
	std::printf("%s: route %.0f m, %zu gates, corridor %s\n", argv[3], M.RouteLengthM, M.Spec.Gates.size(), M.bHasCorridor ? "yes" : "no");
	for (size_t I = 0; I < M.Spec.Gates.size(); ++I)
	{
		const FGTGate& G = M.Spec.Gates[I];
		std::printf("  gate %zu: s=%.0f offset=%.0f centre E%.1f N%.1f alt %.1f radius %.0f\n", I + 1, G.SM, G.OffsetM, G.CentreM.X, G.CentreM.Y, G.CentreM.Z, G.RadiusM);
	}
	FGTGridGroundQuery Ground(&M.Ground);
	FGTGridFloorQuery Floor(&M.Floor);
	for (double Speed : {1.0, 1.5})
	{
		FGTMissionSpec Spec = M.Spec;
		GTAdjustStartHeight(Spec, Ground, Floor, 5.0, 0.6, nullptr);
		FGTFlightRun Run;
		Run.SetCorridor(M.bHasCorridor ? &M.Corridor : nullptr);
		Run.Start(Spec, &Ground, &Floor, 1, false);
		FGTRoutePilotConfig C;
		C.PreferredAglM = Agl;
		C.SpeedFraction = Speed;
		C.bFlyGates = true;
		C.Ceiling = &Floor;
		FGTRoutePilot Pilot(Spec.Route, C);
		int LastIndex = -2; double LastTime = -1.0;
		std::printf("--- pilot %.1fx at %.0f m AGL\n", Speed, Agl);
		while (Run.IsRunning())
		{
			Run.StepTick(Pilot.GetInput(Run));
			FGTGateEvent E;
			if (Run.GetGateTracker().GetLastEvent(E) && (E.Index != LastIndex || E.TimeSeconds != LastTime))
			{
				LastIndex = E.Index; LastTime = E.TimeSeconds;
				std::printf("   t=%.1f s gate %d %s (miss/closest %.1f m, precision %.2f)\n", E.TimeSeconds, E.Index + 1, E.bPassed ? "PASSED" : "MISSED", E.MissM, E.Precision);
			}
		}
		const FGTRunSummary S = Run.GetSummary();
		std::printf("   outcome %s in %.1f s, gates %d of %d, contacts %d, seen %.2f s\n", GTOutcomeText(S.Outcome), S.FlightSeconds, S.GatesPassed, S.GatesTotal, S.Contacts, S.ExposureSeconds);
	}
	return 0;
}
