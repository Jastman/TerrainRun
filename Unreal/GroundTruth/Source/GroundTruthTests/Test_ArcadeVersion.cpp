// The version label (Arcade/GTArcadeVersion.h).
#include <string>

#include "Arcade/GTArcadeVersion.h"
#include "GTTestHarness.h"

GT_TEST(arcade_version_label_strips_the_arcade_prefix_and_adds_v)
{
	GT_CHECK(GTArcade::VersionTagText("arcade-2026.12.14-1") == "v2026.12.14-1");
	GT_CHECK(GTArcade::VersionTagText("2026.12.14-1") == "v2026.12.14-1");
	GT_CHECK(GTArcade::VersionTagText("arcade-2026.12.14-1\r\n") == "v2026.12.14-1");
}

GT_TEST(arcade_version_release_wins_over_package_and_executable)
{
	const auto Build = GTArcade::ResolveBuild(R"({"schema":1,"tag":"arcade-2026.12.14-1","built_utc":"2026-12-14T03:12:08Z"})",
		R"({"tag":"local-old","built_utc":"2026-12-13T01:00:00Z"})", "2026-12-12T01:00:00Z");
	GT_CHECK(GTArcade::BuildText(Build) == "v2026.12.14-1  |  2026-12-14 03:12 UTC");
}

GT_TEST(arcade_version_local_and_direct_packages_have_stable_identity)
{
	const auto Local = GTArcade::ResolveBuild("", R"({"tag":"local-2026.12.14-031208","built_utc":"2026-12-14T03:12:08Z"})", "2026-12-10T00:00:00Z");
	GT_CHECK(GTArcade::BuildText(Local) == "local-2026.12.14-031208  |  2026-12-14 03:12 UTC");
	const auto Direct = GTArcade::ResolveBuild("{}", "", "2026-12-14T03:12:08Z");
	GT_CHECK(GTArcade::BuildText(Direct) == "local-2026-12-14-031208  |  2026-12-14 03:12 UTC");
}
