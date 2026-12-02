// Probe: where along the route is a terrain-hugging pilot seen by the (shaped) radar floor? Prints seen intervals by route progress.
#include <cstdio>
#include <cstdlib>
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
	if (argc < 6) { std::printf("usage: exp_probe <project dir> <AIRCRAFT> <mission id> <speed> <pref agl> [more pref values]\n"); return 2; }
	Root = argv[1];
	std::vector<uint8_t> Json;
	if (!ReadBytes(Root + "/Config/missions.json", Json)) { std::printf("cannot read missions.json\n"); return 2; }
	const std::string Text(Json.begin(), Json.end());
	FGTReadProjectFile Reader = [](const std::string& Relative, std::vector<uint8_t>& Out) { return ReadBytes(Root + "/" + Relative, Out); };
	FGTGreyboxMission M;
	std::string Error;
	if (!GTLoadGreyboxMission(Text, Reader, argv[2], argv[3], M, Error)) { std::printf("load failed: %s\n", Error.c_str()); return 2; }
	FGTGridGroundQuery Ground(&M.Ground);
	FGTGridFloorQuery Floor(&M.Floor);
	const double Speed = std::atof(argv[4]);
	for (int a = 5; a < argc; ++a)
	{
		const double Pref = std::atof(argv[a]);
		FGTMissionSpec Spec = M.Spec;
		FGTFlightRun Run;
		Run.Start(Spec, &Ground, &Floor, 1, false);
		FGTRoutePilotConfig C;
		C.SpeedFraction = Speed;
		C.PreferredAglM = Pref;
		FGTRoutePilot Pilot(Spec.Route, C);
		bool Seen = false; double SeenStart = 0.0; double SeenSecs = 0.0; double MaxOver = 0.0;
		std::printf("hug %.0f m at %.1fx: seen intervals (route progress m: start-end, seconds, max height over floor):", Pref, Speed);
		double OverHere = 0.0;
		while (Run.IsRunning())
		{
			Run.StepTick(Pilot.GetInput(Run));
			const bool Now = Run.GetExposure().bSeenNow;
			const double P = Pilot.GetProgressM();
			if (Now) { SeenSecs += 1.0 / 60.0; }
			if (Now && !Seen) { Seen = true; SeenStart = P; SeenSecs = 1.0 / 60.0; OverHere = 0.0; }
			if (Now) { double A = 0.0; (void)A; }
			if (!Now && Seen) { Seen = false; std::printf("  [%.0f-%.0f %.2fs]", SeenStart, P, SeenSecs); }
		}
		if (Seen) { std::printf("  [%.0f-end %.2fs]", SeenStart, SeenSecs); }
		const FGTRunSummary S = Run.GetSummary();
		std::printf("\n   -> %s %.1f s, exposed %.2f s, contacts %d\n", GTOutcomeText(S.Outcome), S.FlightSeconds, S.ExposureSeconds, S.Contacts);
		(void)MaxOver; (void)OverHere;
	}
	return 0;
}
