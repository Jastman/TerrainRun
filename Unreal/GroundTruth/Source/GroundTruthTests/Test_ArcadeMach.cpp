// TERRAIN RUN ARCADE (Jake, 2026-12-07): the Mach number (ISA speed of sound) and ANTIPODE's Mach 10.1 top speed.
#include <algorithm>
#include <cmath>

#include "Arcade/GTArcadeMach.h"
#include "Flight/GTFlightRun.h"
#include "GTTestHarness.h"
#include "GTTestSupport.h"

GT_TEST(arcade_mach_the_speed_of_sound_follows_the_standard_atmosphere)
{
	GT_CHECK_NEAR(GTArcade::SpeedOfSoundMps(0.0), 340.3, 1.0e-9);
	GT_CHECK_NEAR(GTArcade::SpeedOfSoundMps(11000.0), 295.1, 1.0e-9);
	GT_CHECK_NEAR(GTArcade::SpeedOfSoundMps(5500.0), 317.7, 1.0e-9);
	GT_CHECK_NEAR(GTArcade::SpeedOfSoundMps(20000.0), 295.1, 1.0e-9);     // constant above the tropopause
	GT_CHECK_NEAR(GTArcade::SpeedOfSoundMps(-50.0), 340.3, 1.0e-9);       // never below sea level
	GT_CHECK_NEAR(GTArcade::MachNumber(340.3, 0.0), 1.0, 1.0e-9);
	GT_CHECK_NEAR(GTArcade::MachNumber(295.1 * 2.0, 15000.0), 2.0, 1.0e-9);
}

GT_TEST(arcade_mach_ten_point_one_is_about_2980_metres_a_second_above_eleven_kilometres)
{
	GT_CHECK_NEAR(GTArcade::MachCapMps(GTArcade::kAntipodeTopMach, 12000.0), 2980.5, 1.0);
	GT_CHECK(GTArcade::MachCapMps(GTArcade::kAntipodeTopMach, 0.0) > GTArcade::MachCapMps(GTArcade::kAntipodeTopMach, 11000.0));
	GT_CHECK_NEAR(GTGetAircraftSpec(EGTAircraftId::Nightjar).TopMach, 10.1, 1.0e-9);
	GT_CHECK(GTGetAircraftSpec(EGTAircraftId::Halcyon).TopMach == 0.0);
}

GT_TEST(arcade_mach_a_held_afterburner_takes_antipode_to_the_cap_in_tens_of_seconds_and_no_further)
{
	GTTest::FFlatGround Ground{0.0};
	FGTFlightRun Run;
	Run.Start(GTTest::OpenAirMission(EGTAircraftId::Nightjar, 12000.0), &Ground, nullptr);
	FGTPilotInput In;
	In.bAbsoluteThrottle = true;
	In.Forward = 1.0;
	double ToMach5 = -1.0, ToCap = -1.0, Peak = 0.0, MaxMach = 0.0;
	for (int K = 0; K < 120 * 100; ++K)
	{
		Run.StepTick(In);
		const double T = K / 120.0;
		const double V = Run.GetSpeedMps();
		const double Cap = GTArcade::MachCapMps(10.1, Run.GetAltitudeM());
		Peak = std::max(Peak, V / Cap);
		MaxMach = std::max(MaxMach, GTArcade::MachNumber(V, Run.GetAltitudeM()));
		if (ToMach5 < 0.0 && GTArcade::MachNumber(V, Run.GetAltitudeM()) >= 5.0) { ToMach5 = T; }
		if (ToCap < 0.0 && V >= 0.97 * Cap) { ToCap = T; }
	}
	std::printf("  ANTIPODE held afterburner: Mach 5 at %.1f s, 97 percent of the cap at %.1f s, peak Mach %.2f\n", ToMach5, ToCap, MaxMach);
	GT_CHECK(Run.IsRunning());
	GT_CHECK(ToMach5 > 8.0 && ToMach5 < 60.0);
	GT_CHECK(ToCap > 20.0 && ToCap < 95.0);
	GT_CHECK(Peak <= 1.0001);
	GT_CHECK(MaxMach <= 10.1001);
}
