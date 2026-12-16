#pragma once
// The small version label at the bottom right of the Wall and the boot screen (engine-free; the UI reads <install>\version.json and hands the tag here).
#include <string>

#include "Arcade/GTArcadeSettings.h"

namespace GTArcade
{
	/** "arcade-2026.12.14-1" -> "v2026.12.14-1"; a tag that already starts with a digit gets the "v"; no version.json (a development run) -> "-dev". */
	inline std::string VersionTagText(const std::string& Tag)
	{
		std::string T = Tag;
		while (!T.empty() && (T.back() == ' ' || T.back() == '\r' || T.back() == '\n')) { T.pop_back(); }
		if (T.empty()) { return "-dev"; }
		const std::string Prefix = "arcade-";
		if (T.compare(0, Prefix.size(), Prefix) == 0) { T = T.substr(Prefix.size()); }
		if (T.size() > 24) { T = T.substr(0, 24); }
		if (!T.empty() && T[0] >= '0' && T[0] <= '9') { T = "v" + T; }
		return T;
	}

	/** The text from the whole version.json file. */
	inline std::string VersionTextFromJson(const std::string& JsonText) { return VersionTagText(JsonTopString(JsonText, "tag")); }
}
