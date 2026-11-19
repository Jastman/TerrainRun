#pragma once

// Ground Truth UI (WS6, gt-ui): the UI gallery. Started with -GTUIGallery on the command line, it cycles every screen with sample
// data (UI/GTUIGallerySamples) over a placeholder landscape, and writes one screenshot per frame to
//   Saved/GroundTruth/UIGallery/<yyyymmdd_hhmmss>/<frame name>.png     (plus manifest.json)
// the way the splat spike director did, so the orchestrator can run it and send the pictures back. Every picture is tagged
// "GALLERY SAMPLE DATA" in the corner: nothing in it is a real result.
//
//   -GTUIGallery              run the gallery
//   -GTUIGalleryQuit          exit when the last picture is written
//   -GTUIGalleryNoShots       cycle without writing pictures (to look at it)
//   -GTUIGalleryOnly=<text>   only frames whose name contains the text (for example 05b)
//   -GTUIGalleryExclude=a,b   skip frames whose name contains any of the comma-separated texts (to get past a frame that crashes)
//   -GTUIGalleryHold=<sec>    seconds each frame stays up while cycling without pictures (default 3)

#include "CoreMinimal.h"
#include "UI/GTUIGallerySamples.h"

class FGTUIHost;

class FGTUIGallery
{
public:
	struct FOptions
	{
		bool bQuitWhenDone = false;
		bool bShots = true;
		FString Only;
		TArray<FString> Exclude;
		float HoldSeconds = 3.0f;
	};

	/** Reads the options from the command line. */
	static FOptions OptionsFromCommandLine();
	/** True when -GTUIGallery is on the command line. */
	static bool IsRequested();

	void Start(const FOptions& InOptions);
	/** Once per frame. Returns false when the gallery has nothing more to do (done and not cycling). */
	bool Tick(float DeltaSeconds, FGTUIHost& Host);
	bool IsRunning() const { return Phase != EPhase::Idle; }

private:
	enum class EPhase : uint8 { Idle, Apply, Showing, WaitSaved, Cooldown, Cycling };

	void ApplyFrame(FGTUIHost& Host);
	void Finish(FGTUIHost& Host);
	/** Written after every picture, so a crash in a later frame still leaves a manifest of what was taken. */
	void WriteManifest(bool bDone) const;

	FOptions Options;
	TArray<GTUI::FGalleryFrame> Frames;
	TArray<FString> Written;
	FString OutputDir;
	int32 Index = 0;
	int32 FrameCounter = 0;
	float PhaseSeconds = 0.0f;
	EPhase Phase = EPhase::Idle;
};
