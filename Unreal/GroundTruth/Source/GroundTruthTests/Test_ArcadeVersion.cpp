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

GT_TEST(arcade_version_label_falls_back_to_dev_and_reads_version_json)
{
	GT_CHECK(GTArcade::VersionTagText("") == "-dev");
	GT_CHECK(GTArcade::VersionTextFromJson("") == "-dev");
	GT_CHECK(GTArcade::VersionTextFromJson("{\"schema\":1,\"tag\":\"arcade-2026.12.14-1\",\"built_utc\":\"x\"}") == "v2026.12.14-1");
	GT_CHECK(GTArcade::VersionTextFromJson("{\"schema\":1}") == "-dev");
}
