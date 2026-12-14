#pragma once

// The Wall loop movie (Docs/GroundTruth/WALL_LOOP.md section 4, 2026-11-30): plays Content/GroundTruthData/Movies/wall_loop.mp4 full screen, looping,
// behind the live Wall UI (logos, headline, prompt and leaderboard stay live, so the video carries no text). Plain C++ owned by FGTUIHost.
//
// Never black: the brush is handed out only once decoded frames are arriving. A missing file, a player that fails to open, or no frame within
// a few seconds falls back to the hero still (and, without that, the live flythrough) exactly as before, and is not retried for this run.
//
// Switches: -GTWallMovie=<path> plays another file; -GTNoWallMovie or gt.UI.WallMovie 0 turns it off (the hero still shows).
//
// ONE-SHOT CLIPS (ARCADE loading cutscenes, Docs/GroundTruth/ARCADE_CUTSCENES.md): the same player, opened on an explicit file with Open(Path, false) and ticked with bWanted = true.
// It does not loop, HasEnded() turns true when the last frame has been shown, and the last frame stays on the brush (AutoClear off) so the screen never goes black. Close() releases
// the decoder. LOADING CLIPS ARE OPENED LOOPING (Open(Path, true)): they are made as perfect loops and repeat for as long as the load takes (ARCADE_CUTSCENES.md section 8). The loading screen owns one (UI/GTUIHost.cpp) next to the Wall's; Arcade/GTArcadeLoadingClip.h decides what the screen does with it.

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
// Full types: TStrongObjectPtr checks them wherever FGTUIHost (which owns one) is destroyed.
#include "FileMediaSource.h"
#include "MediaPlayer.h"
#include "MediaTexture.h"

class FGTWallMovie
{
public:
	FGTWallMovie() = default;
	FGTWallMovie(const FGTWallMovie&) = delete;
	FGTWallMovie& operator=(const FGTWallMovie&) = delete;
	~FGTWallMovie();

	/** Once per UI tick. bOnWall: the Wall screen is showing (play from the start on arrival, pause when it goes). */
	void Tick(float DeltaSeconds, bool bOnWall);
	/** Stop and release the player (before Slate shuts down). */
	void Close();
	/** Open an explicit file (a one-shot clip when bInLoop is false). Returns false (and stays failed, never retried until Close()) when the file is missing or the player cannot open it. */
	bool Open(const FString& InPath, bool bInLoop);
	bool IsOpen() const { return Player.IsValid() && bTried && !bFailed; }
	bool HasFailed() const { return bFailed; }
	/** A one-shot clip has played to its end. */
	bool HasEnded() const { return bEnded; }
	bool HasFrames() const { return bFramesFlowing; }
	/** Real seconds since the file was opened (clamped per tick). */
	double GetOpenSeconds() const { return OpenSeconds; }
	/** The frame to draw, or null while there is none (not open, failed, starting up, or not on the Wall). */
	const FSlateBrush* GetBrush() const { return bFramesFlowing && bWasOnWall ? &Brush : nullptr; }
	float GetAspect() const { return Aspect; }
	/** Seconds into the current pass of the loop, and the loop's length (0 when the player does not know it). For the key-art title card between loops. */
	float GetPlaySeconds() const;
	float GetLoopSeconds() const;

private:
	bool OpenWall();
	bool OpenFile();
	void Fail(const TCHAR* Why);

	TStrongObjectPtr<UMediaPlayer> Player;
	TStrongObjectPtr<UFileMediaSource> Source;
	TStrongObjectPtr<UMediaTexture> Texture;
	FSlateBrush Brush;
	FString Path;
	float Aspect = 16.0f / 9.0f;
	double WaitSeconds = 0.0;
	bool bTried = false;
	bool bFailed = false;
	bool bFramesFlowing = false;
	bool bWasOnWall = false;
	bool bLoop = true;
	bool bEnded = false;
	bool bKeepLast = false;
	double OpenSeconds = 0.0;
	double PlayedSeconds = 0.0;
};
