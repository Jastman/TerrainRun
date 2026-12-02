#pragma once

// Ground Truth UI (WS6, gt-ui): the world subsystem that puts the booth UI on screen. Two jobs:
//  1. The booth: the flow director (WS5) calls ShowFlow(source, extras) once, and the UI then draws the director's snapshot every
//     frame. HideUI() removes it.
//        if (UGTUISubsystem* Ui = GetWorld()->GetSubsystem<UGTUISubsystem>()) { Ui->ShowFlow(this, Extras); }
//  2. The gallery: with -GTUIGallery on the command line it cycles every screen with sample data and writes a picture of each to
//     Saved/GroundTruth/UIGallery/ (see GTUIGallery.h). It works on any map, for example /Engine/Maps/Entry.
// Without either, it does nothing.

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "UI/GTUIGallery.h"
#include "UI/GTUIHost.h"
#include "UI/GTUILogic.h"

#include "GTUISubsystem.generated.h"

UCLASS()
class GROUNDTRUTH_API UGTUISubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	// USubsystem and UWorldSubsystem
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	// FTickableGameObject (through UTickableWorldSubsystem)
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** Draw the booth screens from the flow director's snapshot. The source must outlive the subsystem's use of it (call HideUI first). */
	void ShowFlow(const IGTFlowSnapshotSource* Source, const FGTUIExtras& Extras, IGTUIInputSink* Sink = nullptr);
	/** Where mouse hover and clicks go (see UI/GTUIInput.h). */
	void SetInputSink(IGTUIInputSink* Sink);
	/** Replace the extras while the UI runs (keyboard-active flag, quit hint, leaderboard rows) without restarting its animation. */
	void UpdateExtras(const FGTUIExtras& Extras);
	/** Remove the UI from the viewport. */
	void HideUI();
	bool IsUIShowing() const { return Host.IsValid() && Host->IsAttached(); }
	bool IsGalleryRunning() const { return Gallery.IsRunning(); }

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	TSharedPtr<FGTUIHost> Host;
	FGTUIGallery Gallery;
};
