#include <cstdio>
#include <cstring>

#include "GTTestHarness.h"

int main(int argc, char** argv)
{
	const char* Filter = argc > 1 ? argv[1] : nullptr;
	int Run = 0, Failed = 0;
	for (const GTTest::FCase& Case : GTTest::Registry())
	{
		if (Filter && !std::strstr(Case.Name, Filter)) { continue; }
		GTTest::FailuresInCurrent() = 0;
		GTTest::CurrentName() = Case.Name;
		std::printf("[ RUN  ] %s\n", Case.Name);
		Case.Fn();
		++Run;
		if (GTTest::FailuresInCurrent() == 0) { std::printf("[  OK  ] %s\n", Case.Name); }
		else { ++Failed; std::printf("[ FAIL ] %s (%d failed checks)\n", Case.Name, GTTest::FailuresInCurrent()); }
	}
	std::printf("\n%d tests run, %d passed, %d failed\n", Run, Run - Failed, Failed);
	return Failed == 0 ? 0 : 1;
}
