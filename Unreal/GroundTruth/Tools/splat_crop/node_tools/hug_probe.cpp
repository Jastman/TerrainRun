// Probe: where along the route does a terrain-hugging pilot (stock assist) come lowest above the ground, and how steep is the ground there?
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
	if (argc < 4) { std::printf("usage: hug_probe <project dir> <AIRCRAFT> <mission id> [mission id for loader: empty ok]\n"); return 2; }
	Root = argv[1];
	std::vector<uint8_t> Json;
	if (!ReadBytes(Root + "/Config/missions.json", Json)) { std::printf("cannot read missions.json\n"); return 2; }
	const std::string Text(Json.begin(), Json.end());
	FGTReadProjectFile Reader = [](const std::string& Relative, std::vector<uint8_t>& Out) { return ReadBytes(Root + "/" + Relative, Out); };
	FGTGreyboxMission M;
	std::string Error;
	if (!GTLoadGreyboxMission(Text, Reader, argv[2], argv[3], M, Error)) { std::printf("load failed: %s\n", Error.c_str()); return 2; }
	std::printf("%s: route %.0f m, %zu gates\n", M.MissionId.c_str(), M.RouteLengthM, M.Spec.Gates.size());
	FGTGridGroundQuery Ground(&M.Ground);
	FGTGridFloorQuery Floor(&M.Floor);
	struct FRow { double Speed, Pref; };
	const FRow Rows[] = { {1.0, 20.0}, {1.0, 22.0}, {1.0, 25.0}, {1.2, 20.0}, {1.2, 25.0}, {1.5, 20.0}, {1.5, 25.0} };
	for (const FRow& Row : Rows)
	{
		FGTMissionSpec Spec = M.Spec;
		FGTFlightRun Run;
		Run.Start(Spec, &Ground, &Floor, 1, false);
		FGTRoutePilotConfig C;
		C.SpeedFraction = Row.Speed;
		C.PreferredAglM = Row.Pref;
		FGTRoutePilot Pilot(Spec.Route, C);
		double MinAgl = 1.e9, MinAt = 0.0, ContactAt = -1.0; int Contacts = 0, LastContacts = 0;
		double PrevAglS = 0.0;
		std::vector<std::pair<double,double>> Low;   // (progress, agl) samples under 8 m
		while (Run.IsRunning())
		{
			Run.StepTick(Pilot.GetInput(Run));
			double A = 0.0;
			if (Run.GetAglM(A))
			{
				if (A < MinAgl) { MinAgl = A; MinAt = Pilot.GetProgressM(); }
				if (A < 8.0 && (Low.empty() || Pilot.GetProgressM() - Low.back().first > 8.0)) { Low.push_back({Pilot.GetProgressM(), A}); }
			}
			const FGTRunSummary S = Run.GetSummary();
			if (S.Contacts > LastContacts) { LastContacts = S.Contacts; if (ContactAt < 0.0) { ContactAt = Pilot.GetProgressM(); } }
			(void)PrevAglS; (void)Contacts;
		}
		const FGTRunSummary S = Run.GetSummary();
		std::printf("hug %.0f m at %.1fx: %s %.1f s, contacts %d (first at s=%.0f), lowest %.1f m above ground at s=%.0f", Row.Pref, Row.Speed, GTOutcomeText(S.Outcome), S.FlightSeconds, S.Contacts, ContactAt, MinAgl, MinAt);
		if (!Low.empty()) { std::printf("  | under 8 m near s ="); for (auto& L : Low) { std::printf(" %.0f(%.1f)", L.first, L.second); } }
		std::printf("\n");
	}
	return 0;
}
