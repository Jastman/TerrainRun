#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"

#include "GTGreyboxHUD.generated.h"

class AGTGreyboxPawn;

/**
 * Gate 1 greybox HUD, plain canvas text and rectangles (no UMG: the real UI is WS6's). Shows speed, altitude above ground,
 * the radar margin as HiddenMarginM (POSITIVE MEANS HIDDEN), seen or hidden, exposure time, the lock timer, and a clear message
 * when the run ends. The radar floor and the aircraft are illustrative; the label under the gauge says so.
 */
UCLASS()
class GROUNDTRUTH_API AGTGreyboxHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;

private:
	void DrawLabel(const FString& Text, float X, float Y, const FLinearColor& Color, float Scale, bool bCentered = false);
	void DrawBar(float X, float Y, float Width, float Height, float Fraction, const FLinearColor& Fill);
	void DrawFlying(const AGTGreyboxPawn& Pawn);
	void DrawReady(const AGTGreyboxPawn& Pawn);
	void DrawEnded(const AGTGreyboxPawn& Pawn);
	void DrawFooter(const AGTGreyboxPawn& Pawn);
	/** Developer overlay for the booth loop, until the real UI (WS6) reads the snapshot. */
	void DrawFlowOverlay(const struct FGTFlowSnapshot& Snapshot, const AGTGreyboxPawn* Pawn);

	/** Pixel scale: 1.0 at 1080 lines. */
	float Unit = 1.0f;
	float ScreenW = 0.0f;
	float ScreenH = 0.0f;
};
