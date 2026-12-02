#pragma once

// Player settings (controls, view, sound) and the settings menu's model. Plain C++, header-only, tested without the editor.
// The Unreal side (Flow/GTFlowDirector.cpp) loads and saves the text form below, opens and closes the menu, and the UI draws the rows;
// the pawn and the audio subsystem read the values. Nothing here touches the flight model, so a run stays deterministic.
//
// Defaults (Jake, 2026-11-30): classic flying controls, so the stick pitches the way a yoke does: stick UP pitches the nose DOWN, stick DOWN
// (pull back) pitches it UP. The keyboard keeps W / Up = climb unless the keyboard row is switched too.

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <string>

struct FGTPlayerSettings
{
	/** Fixed wing: gamepad left stick Y. true = classic (stick up dives, pull back climbs). */
	bool bInvertPitch = true;
	/** Fixed wing: keyboard W / S and Up / Down. true = W and Up dive, S and Down climb. */
	bool bInvertKeyPitch = false;
	/** Right stick Y (the look / glance camera). true = stick up looks down. */
	bool bInvertLookY = false;
	/** Radial stick dead zone, 0.05 to 0.25. */
	double StickDeadZone = 0.12;
	/** Stick response curve exponent: 1.0 linear (twitchy) to 2.0 (soft around the centre). */
	double StickResponse = 1.5;
	/** Start each flight in the cockpit view instead of the chase view (V or Y still toggles in flight). */
	bool bStartInCockpit = false;
	/** Volumes 0..1: gt.Audio.Master, gt.Audio.Music, gt.Audio.SFX. */
	double MasterVolume = 1.0;
	double MusicVolume = 1.0;
	double SfxVolume = 1.0;
	/** Autoplay: minutes unattended on the Wall before the booth flies a demo by itself (Jake, 2026-12-02: 5). 0 = off. Only -GTIdleAttract and gt.Flow.IdleAttractSeconds override it. */
	double AutoplayMinutes = 5.0;

	static constexpr double kMinDeadZone = 0.05, kMaxDeadZone = 0.25;
	static constexpr double kMinResponse = 1.0, kMaxResponse = 2.0;

	/** Clamps everything into its legal range (a hand-edited or damaged file never makes a stick dead or a flight silent by accident). */
	void Sanitize()
	{
		auto Fin = [](double V, double Fallback) { return std::isfinite(V) ? V : Fallback; };
		StickDeadZone = std::min(kMaxDeadZone, std::max(kMinDeadZone, Fin(StickDeadZone, 0.12)));
		StickResponse = std::min(kMaxResponse, std::max(kMinResponse, Fin(StickResponse, 1.5)));
		MasterVolume = std::min(1.0, std::max(0.0, Fin(MasterVolume, 1.0)));
		MusicVolume = std::min(1.0, std::max(0.0, Fin(MusicVolume, 1.0)));
		SfxVolume = std::min(1.0, std::max(0.0, Fin(SfxVolume, 1.0)));
		AutoplayMinutes = std::min(60.0, std::max(0.0, std::round(Fin(AutoplayMinutes, 5.0))));
	}

	bool operator==(const FGTPlayerSettings& O) const
	{
		return bInvertPitch == O.bInvertPitch && bInvertKeyPitch == O.bInvertKeyPitch && bInvertLookY == O.bInvertLookY && StickDeadZone == O.StickDeadZone
			&& StickResponse == O.StickResponse && bStartInCockpit == O.bStartInCockpit && MasterVolume == O.MasterVolume && MusicVolume == O.MusicVolume && SfxVolume == O.SfxVolume && AutoplayMinutes == O.AutoplayMinutes;
	}
	bool operator!=(const FGTPlayerSettings& O) const { return !(*this == O); }
};

// ---------------------------------------------------------------------------------------------------------------------
// Text form: one "key=value" per line. Unknown keys and bad lines are ignored, so an older or newer file still loads.
// ---------------------------------------------------------------------------------------------------------------------

inline std::string GTPlayerSettingsSerialize(const FGTPlayerSettings& S)
{
	char Buffer[512];
	std::snprintf(Buffer, sizeof(Buffer),
		"invert_pitch=%d\ninvert_key_pitch=%d\ninvert_look_y=%d\nstick_dead_zone=%.3f\nstick_response=%.2f\nstart_in_cockpit=%d\nmaster_volume=%.2f\nmusic_volume=%.2f\nsfx_volume=%.2f\nautoplay_minutes=%.0f\n",
		S.bInvertPitch ? 1 : 0, S.bInvertKeyPitch ? 1 : 0, S.bInvertLookY ? 1 : 0, S.StickDeadZone, S.StickResponse, S.bStartInCockpit ? 1 : 0, S.MasterVolume, S.MusicVolume, S.SfxVolume, S.AutoplayMinutes);
	return Buffer;
}

inline FGTPlayerSettings GTPlayerSettingsParse(const std::string& Text)
{
	FGTPlayerSettings S;   // missing keys keep their defaults
	size_t Pos = 0;
	while (Pos < Text.size())
	{
		size_t End = Text.find('\n', Pos);
		if (End == std::string::npos) { End = Text.size(); }
		std::string Line = Text.substr(Pos, End - Pos);
		Pos = End + 1;
		while (!Line.empty() && (Line.back() == '\r' || Line.back() == ' ' || Line.back() == '\t')) { Line.pop_back(); }
		const size_t Eq = Line.find('=');
		if (Eq == std::string::npos) { continue; }
		const std::string Key = Line.substr(0, Eq);
		const std::string Value = Line.substr(Eq + 1);
		char* Tail = nullptr;
		const double Number = std::strtod(Value.c_str(), &Tail);
		if (Value.empty() || Tail == Value.c_str()) { continue; }
		const bool bOn = Number != 0.0;
		if (Key == "invert_pitch") { S.bInvertPitch = bOn; }
		else if (Key == "invert_key_pitch") { S.bInvertKeyPitch = bOn; }
		else if (Key == "invert_look_y") { S.bInvertLookY = bOn; }
		else if (Key == "stick_dead_zone") { S.StickDeadZone = Number; }
		else if (Key == "stick_response") { S.StickResponse = Number; }
		else if (Key == "start_in_cockpit") { S.bStartInCockpit = bOn; }
		else if (Key == "master_volume") { S.MasterVolume = Number; }
		else if (Key == "music_volume") { S.MusicVolume = Number; }
		else if (Key == "sfx_volume") { S.SfxVolume = Number; }
		else if (Key == "autoplay_minutes") { S.AutoplayMinutes = Number; }
	}
	S.Sanitize();
	return S;
}

/** The one live copy the game reads (the director loads it at start and writes it back when the menu closes). */
inline FGTPlayerSettings& GTPlayerSettings()
{
	static FGTPlayerSettings Live;
	return Live;
}

// ---------------------------------------------------------------------------------------------------------------------
// The menu: rows in the order they are drawn.
// ---------------------------------------------------------------------------------------------------------------------

enum class EGTSettingRow : int
{
	PitchStick = 0, PitchKeys, LookY, DeadZone, Response, StartCockpit, Master, Music, Sfx, Autoplay, Reset, Count
};

constexpr int GTSettingsRowCount = static_cast<int>(EGTSettingRow::Count);

inline const char* GTSettingsRowLabel(int Row)
{
	switch (static_cast<EGTSettingRow>(Row))
	{
	case EGTSettingRow::PitchStick: return "PITCH, GAMEPAD";
	case EGTSettingRow::PitchKeys: return "PITCH, KEYBOARD";
	case EGTSettingRow::LookY: return "LOOK STICK, VERTICAL";
	case EGTSettingRow::DeadZone: return "STICK DEAD ZONE";
	case EGTSettingRow::Response: return "STICK RESPONSE";
	case EGTSettingRow::StartCockpit: return "STARTING VIEW";
	case EGTSettingRow::Master: return "MASTER VOLUME";
	case EGTSettingRow::Music: return "MUSIC VOLUME";
	case EGTSettingRow::Sfx: return "EFFECTS VOLUME";
	case EGTSettingRow::Autoplay: return "AUTOPLAY AFTER";
	case EGTSettingRow::Reset: return "RESET TO DEFAULTS";
	default: return "";
	}
}

/** A row that does something when confirmed instead of holding a value. */
inline bool GTSettingsRowIsAction(int Row) { return Row == static_cast<int>(EGTSettingRow::Reset); }

inline std::string GTSettingsPercent(double V) { return std::to_string(static_cast<int>(std::lround(V * 100.0))) + "%"; }

inline std::string GTSettingsRowValue(const FGTPlayerSettings& S, int Row)
{
	switch (static_cast<EGTSettingRow>(Row))
	{
	case EGTSettingRow::PitchStick: return S.bInvertPitch ? "INVERTED  (UP = NOSE DOWN)" : "NORMAL  (UP = NOSE UP)";
	case EGTSettingRow::PitchKeys: return S.bInvertKeyPitch ? "INVERTED  (W = NOSE DOWN)" : "NORMAL  (W = NOSE UP)";
	case EGTSettingRow::LookY: return S.bInvertLookY ? "INVERTED" : "NORMAL";
	case EGTSettingRow::DeadZone: return GTSettingsPercent(S.StickDeadZone);
	case EGTSettingRow::Response:
		return S.StickResponse < 1.25 ? "LINEAR" : (S.StickResponse < 1.75 ? "BALANCED" : "SOFT CENTRE");
	case EGTSettingRow::StartCockpit: return S.bStartInCockpit ? "COCKPIT" : "CHASE";
	case EGTSettingRow::Master: return GTSettingsPercent(S.MasterVolume);
	case EGTSettingRow::Music: return GTSettingsPercent(S.MusicVolume);
	case EGTSettingRow::Sfx: return GTSettingsPercent(S.SfxVolume);
	case EGTSettingRow::Autoplay: return S.AutoplayMinutes <= 0.0 ? std::string("OFF") : std::to_string(static_cast<int>(std::lround(S.AutoplayMinutes))) + (S.AutoplayMinutes == 1.0 ? " MINUTE ON THE WALL" : " MINUTES ON THE WALL");
	case EGTSettingRow::Reset: return "CONFIRM TO RESTORE";
	default: return "";
	}
}

/**
 * Change a row by one step: Direction -1 or +1 (left / right), or 0 (confirm: flips a switch, restores on Reset, nothing on a slider).
 * Returns true when anything changed.
 */
inline bool GTSettingsAdjust(FGTPlayerSettings& S, int Row, int Direction)
{
	const FGTPlayerSettings Before = S;
	auto Step = [&](double& V, double Delta, double Lo, double Hi) { V = std::min(Hi, std::max(Lo, std::round((V + Delta * Direction) * 1000.0) / 1000.0)); };
	switch (static_cast<EGTSettingRow>(Row))
	{
	case EGTSettingRow::PitchStick: S.bInvertPitch = !S.bInvertPitch; break;
	case EGTSettingRow::PitchKeys: S.bInvertKeyPitch = !S.bInvertKeyPitch; break;
	case EGTSettingRow::LookY: S.bInvertLookY = !S.bInvertLookY; break;
	case EGTSettingRow::StartCockpit: S.bStartInCockpit = !S.bStartInCockpit; break;
	case EGTSettingRow::DeadZone: if (Direction != 0) { Step(S.StickDeadZone, 0.01, FGTPlayerSettings::kMinDeadZone, FGTPlayerSettings::kMaxDeadZone); } break;
	case EGTSettingRow::Response: if (Direction != 0) { Step(S.StickResponse, 0.1, FGTPlayerSettings::kMinResponse, FGTPlayerSettings::kMaxResponse); } break;
	case EGTSettingRow::Master: if (Direction != 0) { Step(S.MasterVolume, 0.05, 0.0, 1.0); } break;
	case EGTSettingRow::Music: if (Direction != 0) { Step(S.MusicVolume, 0.05, 0.0, 1.0); } break;
	case EGTSettingRow::Sfx: if (Direction != 0) { Step(S.SfxVolume, 0.05, 0.0, 1.0); } break;
	case EGTSettingRow::Autoplay:
	{
		// Off, 1, 2, 3, 5, 10, 15, 30 minutes. Left and right move along it (stopping at the ends); confirm (0) steps forward and wraps.
		static constexpr double Steps[] = {0.0, 1.0, 2.0, 3.0, 5.0, 10.0, 15.0, 30.0};
		constexpr int N = static_cast<int>(sizeof(Steps) / sizeof(Steps[0]));
		int At = 0;
		for (int I = 0; I < N; ++I) { if (Steps[I] <= S.AutoplayMinutes) { At = I; } }   // the nearest step at or below a hand-edited value
		At = Direction == 0 ? (At + 1) % N : std::min(N - 1, std::max(0, At + Direction));
		S.AutoplayMinutes = Steps[At];
		break;
	}
	case EGTSettingRow::Reset: if (Direction == 0) { S = FGTPlayerSettings(); } break;
	default: break;
	}
	S.Sanitize();
	return S != Before;
}
