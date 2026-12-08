#include "UI/GTWallMovie.h"

#include "FileMediaSource.h"
#include "GroundTruth.h"
#include "HAL/IConsoleManager.h"
#include "MediaPlayer.h"
#include "MediaTexture.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace
{
	TAutoConsoleVariable<int32> GTCVarWallMovie(TEXT("gt.UI.WallMovie"), 1, TEXT("Ground Truth: 1 = play Content/GroundTruthData/Movies/wall_loop.mp4 behind the Wall UI (falls back to the hero still); 0 = hero still."), ECVF_Default);
	constexpr double kFirstFrameTimeoutSeconds = 6.0;
}

FGTWallMovie::~FGTWallMovie()
{
	Close();
}

void FGTWallMovie::Fail(const TCHAR* Why)
{
	bFailed = true;
	bFramesFlowing = false;
	UE_LOG(LogGroundTruth, Warning, TEXT("GTUI wall movie: %s (%s); the Wall shows the hero still."), Why, *Path);
	if (Player.IsValid()) { Player->Close(); }
}

bool FGTWallMovie::Open()
{
	bTried = true;
	if (GTCVarWallMovie.GetValueOnGameThread() == 0 || FParse::Param(FCommandLine::Get(), TEXT("GTNoWallMovie")))
	{
		bFailed = true;
		UE_LOG(LogGroundTruth, Display, TEXT("GTUI wall movie: off (-GTNoWallMovie or gt.UI.WallMovie 0)."));
		return false;
	}
	if (!FParse::Value(FCommandLine::Get(), TEXT("GTWallMovie="), Path) || Path.IsEmpty())
	{
		Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData"), TEXT("Movies"), TEXT("wall_loop.mp4"));
	}
	Path = FPaths::ConvertRelativePathToFull(Path);
	if (!FPaths::FileExists(Path))
	{
		bFailed = true;
		UE_LOG(LogGroundTruth, Display, TEXT("GTUI wall movie: no file at %s; the Wall shows the hero still."), *Path);
		return false;
	}
	Player.Reset(NewObject<UMediaPlayer>(GetTransientPackage(), NAME_None, RF_Transient));
	Source.Reset(NewObject<UFileMediaSource>(GetTransientPackage(), NAME_None, RF_Transient));
	Texture.Reset(NewObject<UMediaTexture>(GetTransientPackage(), NAME_None, RF_Transient));
	if (!Player.IsValid() || !Source.IsValid() || !Texture.IsValid()) { Fail(TEXT("could not create the media objects")); return false; }
	Source->SetFilePath(Path);
	Player->PlayOnOpen = true;
	Player->SetLooping(true);
	Texture->AutoClear = true;   // black until the first frame; the brush is not handed out before then anyway
	Texture->SetMediaPlayer(Player.Get());
	Texture->UpdateResource();
	Brush = FSlateBrush();
	Brush.SetResourceObject(Texture.Get());
	Brush.DrawAs = ESlateBrushDrawType::Image;
	Brush.ImageSize = FVector2D(1920.0, 1080.0);
	if (!Player->OpenSource(Source.Get())) { Fail(TEXT("the media player could not open the file")); return false; }
	WaitSeconds = 0.0;
	UE_LOG(LogGroundTruth, Display, TEXT("GTUI wall movie: opening %s"), *Path);
	return true;
}

float FGTWallMovie::GetPlaySeconds() const
{
	return (bFramesFlowing && Player.IsValid()) ? static_cast<float>(Player->GetTime().GetTotalSeconds()) : 0.0f;
}

float FGTWallMovie::GetLoopSeconds() const
{
	return (bFramesFlowing && Player.IsValid()) ? static_cast<float>(Player->GetDuration().GetTotalSeconds()) : 0.0f;
}

void FGTWallMovie::Tick(float DeltaSeconds, bool bOnWall)
{
	if (bFailed) { bWasOnWall = bOnWall; return; }
	if (bOnWall && !bTried)
	{
		bWasOnWall = bOnWall;   // a fresh open plays from the start by itself (PlayOnOpen)
		if (!Open()) { return; }
	}
	if (!Player.IsValid()) { bWasOnWall = bOnWall; return; }

	if (bOnWall != bWasOnWall)
	{
		if (bOnWall) { Player->Rewind(); Player->Play(); }   // every visit to the Wall starts on the cold open
		else { Player->Pause(); }
		bWasOnWall = bOnWall;
	}
	if (!bOnWall) { return; }
	if (Player->HasError()) { Fail(TEXT("the media player reported an error")); return; }

	const int32 W = Texture->GetWidth();
	const int32 H = Texture->GetHeight();
	const bool bHaveFrame = W > 16 && H > 16;
	if (bHaveFrame && !bFramesFlowing)
	{
		bFramesFlowing = true;
		Aspect = static_cast<float>(W) / static_cast<float>(H);
		Brush.ImageSize = FVector2D(W, H);
		UE_LOG(LogGroundTruth, Display, TEXT("GTUI wall movie: playing %dx%d after %.1f s"), W, H, WaitSeconds);
	}
	if (!bFramesFlowing)
	{
		WaitSeconds += FMath::Clamp(DeltaSeconds, 0.0f, 0.5f);
		if (WaitSeconds > kFirstFrameTimeoutSeconds) { Fail(TEXT("no decoded frame within 6 s")); }
	}
}

void FGTWallMovie::Close()
{
	if (Player.IsValid()) { Player->Close(); }
	if (Texture.IsValid()) { Texture->SetMediaPlayer(nullptr); }
	Brush = FSlateBrush();
	Player.Reset();
	Source.Reset();
	Texture.Reset();
	bFramesFlowing = false;
	bTried = false;
	bFailed = false;
	bWasOnWall = false;
}
