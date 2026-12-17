#pragma once
// Shared build identity for the title, attract demo and Settings.
#include <string>

#include "Arcade/GTArcadeSettings.h"

namespace GTArcade
{
	struct FArcadeBuild
	{
		std::string Tag, BuiltUtc;
	};

	const FArcadeBuild& InstalledBuild();

	inline FArcadeBuild ResolveBuild(const std::string& Release, const std::string& Package, const std::string& ExeUtc)
	{
		FArcadeBuild Build{JsonTopString(Release, "tag"), JsonTopString(Release, "built_utc")};
		if (Build.Tag.empty()) { Build.Tag = JsonTopString(Package, "tag"); }
		if (Build.BuiltUtc.empty()) { Build.BuiltUtc = JsonTopString(Package, "built_utc"); }
		if (Build.BuiltUtc.empty()) { Build.BuiltUtc = ExeUtc; }
		if (Build.Tag.empty() && Build.BuiltUtc.size() >= 19)
		{
			const auto& T = Build.BuiltUtc;
			Build.Tag = "local-" + T.substr(0, 10) + "-" + T.substr(11, 2) + T.substr(14, 2) + T.substr(17, 2);
		}
		return Build;
	}

	/** "arcade-2026.12.14-1" -> "v2026.12.14-1". */
	inline std::string VersionTagText(const std::string& Tag)
	{
		std::string T = Tag;
		while (!T.empty() && (T.back() == ' ' || T.back() == '\r' || T.back() == '\n')) { T.pop_back(); }
		if (T.empty()) { return VersionLabel(T); }
		const std::string Prefix = "arcade-";
		if (T.compare(0, Prefix.size(), Prefix) == 0) { T = T.substr(Prefix.size()); }
		if (T.size() > 24) { T = T.substr(0, 24); }
		if (!T.empty() && T[0] >= '0' && T[0] <= '9') { T = "v" + T; }
		return T;
	}

	inline std::string BuildText(const FArcadeBuild& Build)
	{
		return VersionTagText(Build.Tag) + (Build.BuiltUtc.empty() ? "" : "  |  " + FormatStamp(Build.BuiltUtc));
	}
}
