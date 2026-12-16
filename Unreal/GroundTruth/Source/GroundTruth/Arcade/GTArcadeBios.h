#pragma once

// TERRAIN RUN ARCADE: the aircraft bios, in ONE place (Jake, 2026-12-15). Every screen that shows an aircraft's bio (the mission list's card, the Free Fly picker's stats panel) reads it
// from here by the aircraft's registry name (Flight/GTAircraft.h FGTAircraftSpec::Name). Plain C++, no Unreal types, tested in GroundTruthTests/Test_ArcadeBios.cpp.
//
// The history is invented and kept consistent: the multirotors come from small survey and camera workshops on the fictional Tallis coast, the fixed wing and the jets from the
// aircraft guild that grew out of the same coast's survey work. No real company, person or military unit is named. Each bio is two or three sentences, 40 words at most
// (kBioMaxWords), so it wraps to at most five lines in the panels at 1080p. ANTIPODE's is shown only while it is unlocked (ClassifiedView hides it otherwise).

#include <string>
#include <string_view>

namespace GTArcade
{
	inline constexpr int kBioMaxWords = 40;

	struct FBio { const char* Name; const char* Text; };

	inline const FBio* BioTable(int& OutCount)
	{
		static const FBio Table[] = {
			{"LANTERN",  "Built by the Ashgrove Survey Cooperative to carry heavy mapping cameras over city blocks. Six rotors, one slow hover. Its first crew named it after the lamp it swung under a bridge at dusk."},
			{"WREN",     "A folding camera quad from a two-person workshop on Tallis Bay, made to fit a coat pocket and inspect roofs. After one windy afternoon it beat every larger drone home, and the workshop never lived it down."},
			{"PETREL",   "Designed by the Kestrel Fen Institute to map coastlines on a single battery. Its long wings glide for hours. One was once recovered from a sea cliff by waiting for the wind to bring it back."},
			{"HALCYON",  "A fast survey jet from the Tallis Aircraft Guild, meant for narrow valleys and never for low flying. Its first test pilot flew it under a bridge anyway, and the guild added gates to the training course."},
			{"ANTIPODE", "The Guild's only supersonic airframe, built to cross the globe and photograph the far side before the light changed. On its first flight it outran its own maps. The hangar was sealed until someone earned it."},
			{"MOTH",     "The Ashgrove Cooperative's first rotor frame, kept flying as a trainer. Light, patient and easily startled. Every pilot at the Cooperative has put it in the same hedge once."},
		};
		OutCount = static_cast<int>(sizeof(Table) / sizeof(Table[0]));
		return Table;
	}

	/** The bio of an aircraft by registry name (upper case, exact); empty for a name with none. */
	inline std::string_view BioFor(std::string_view Name)
	{
		int Count = 0;
		const FBio* Table = BioTable(Count);
		for (int I = 0; I < Count; ++I) { if (Name == std::string_view(Table[I].Name)) { return Table[I].Text; } }
		return std::string_view();
	}

	inline int BioWordCount(std::string_view Text)
	{
		int Words = 0;
		bool bIn = false;
		for (char C : Text)
		{
			const bool bSpace = C == ' ' || C == '\n' || C == '\t';
			if (!bSpace && !bIn) { ++Words; }
			bIn = !bSpace;
		}
		return Words;
	}
}
