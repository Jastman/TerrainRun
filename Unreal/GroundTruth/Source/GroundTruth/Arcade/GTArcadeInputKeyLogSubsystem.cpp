#include "Arcade/GTArcadeInputKeyLogSubsystem.h"

#include "Arcade/GTArcadeInputKeyLog.h"
#include "Brushes/SlateColorBrush.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Greybox/GTRawInputUnreal.h"
#include "GroundTruth.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/CoreMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "UI/GTUIFonts.h"
#include "Widgets/SLeafWidget.h"

namespace
{
	/** The session: what the input processor writes, the screen draws and the subsystem times. Game thread only. */
	struct FGTKeyLogSession
	{
		FGTArcadeKeyLog Log;
		FString FilePath;
		bool bFileFailed = false;
		// The pointer (a trackball is a mouse): its travel since the last frame, since the last log line, and how long each axis has been still.
		double TravelX = 0.0, TravelY = 0.0;
		double SecondX = 0.0, SecondY = 0.0, SecondClock = 0.0;
		double StillX = 0.0, StillY = 0.0;
		// When its window opens under the pointer, Unreal reports the pointer's position as one huge first move (seen in the package: "MouseX" and "MouseY" listed before any
		// control was touched). So the pointer is not read until the screen has been up for a moment.
		bool bScreenUp = false;
		double SettledSeconds = 0.0;
		static constexpr double PointerSettleSeconds = 1.5;

		/** One line to the game log and to the session's own small file (appended at once, so a kill loses nothing). */
		void Line(const std::string& Text)
		{
			const FString Wide = UTF8_TO_TCHAR(Text.c_str());
			UE_LOG(LogGroundTruth, Display, TEXT("%s"), *Wide);
			if (FilePath.IsEmpty() || bFileFailed) { return; }
			if (!FFileHelper::SaveStringToFile(Wide + LINE_TERMINATOR, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append))
			{
				bFileFailed = true;
				UE_LOG(LogGroundTruth, Warning, TEXT("GTKEYLOG could not write %s; the lines are in the game log only."), *FilePath);
			}
		}

		void Down(const FString& Name, bool bRepeat, uint32 KeyCode, uint32 CharCode, bool bAxis = false, const TCHAR* Extra = TEXT(""))
		{
			const std::string Utf8 = TCHAR_TO_UTF8(*Name);
			// The keyboard's auto-repeat is counted by the model and not written: a held key would be thirty lines a second.
			if (Log.Down(Utf8, bRepeat, bAxis)) { Line(Log.EventLine(bAxis ? "axis" : "down", Utf8, static_cast<int>(KeyCode), static_cast<int>(CharCode)) + TCHAR_TO_UTF8(Extra)); }
		}

		void Up(const FString& Name, uint32 KeyCode, uint32 CharCode, bool bAxis = false)
		{
			const std::string Utf8 = TCHAR_TO_UTF8(*Name);
			Log.Up(Utf8);
			Line(Log.EventLine(bAxis ? "rest" : "up", Utf8, static_cast<int>(KeyCode), static_cast<int>(CharCode)));
		}

		/** A gamepad axis: "held" from half deflection until it is back near its rest. */
		void Analog(const FString& Name, float Value)
		{
			const bool bHeld = Log.IsHeld(TCHAR_TO_UTF8(*Name));
			if (!bHeld && FMath::Abs(Value) >= 0.5f) { Down(Name, false, 0, 0, true, *FString::Printf(TEXT("  value %+.2f"), Value)); }
			else if (bHeld && FMath::Abs(Value) < 0.3f) { Up(Name, 0, 0, true); }
		}

		void Pointer(double X, double Y)
		{
			TravelX += X;
			TravelY += Y;
		}

		/** Once a frame: the pointer's two axes as the keys MouseX and MouseY (held while moving), and one line a second while it travels. */
		void TickPointer(double Dt)
		{
			if (SettledSeconds < PointerSettleSeconds)
			{
				if (bScreenUp) { SettledSeconds += Dt; }
				TravelX = TravelY = 0.0;
				return;
			}
			auto Axis = [&](const TCHAR* Name, double& Travel, double& Second, double& Still)
			{
				if (FMath::Abs(Travel) >= 2.0) { Still = 0.0; Down(Name, false, 0, 0, true); }
				else
				{
					Still += Dt;
					if (Still >= 0.3 && Log.IsHeld(TCHAR_TO_UTF8(Name))) { Up(Name, 0, 0, true); }
				}
				Second += Travel;
				Travel = 0.0;
			};
			Axis(TEXT("MouseX"), TravelX, SecondX, StillX);
			Axis(TEXT("MouseY"), TravelY, SecondY, StillY);
			SecondClock += Dt;
			if (SecondClock >= 1.0)
			{
				if (FMath::Abs(SecondX) + FMath::Abs(SecondY) >= 2.0)
				{
					Line(TCHAR_TO_UTF8(*FString::Printf(TEXT("GTKEYLOG pointer moved %+.0f, %+.0f in the last second"), SecondX, SecondY)));
				}
				SecondClock = 0.0;
				SecondX = SecondY = 0.0;
			}
		}
	};

	/** Unreal's name for the key; a key Windows reports and Unreal has no name for keeps its virtual key code in the name. */
	FString GTKeyLogName(const FKey& Key, uint32 KeyCode)
	{
		return Key.IsValid() ? Key.GetFName().ToString() : FString::Printf(TEXT("Unmapped_vk%u"), KeyCode);
	}

	/** Sees every input event before the game (and before the window-mode keys of GroundTruth.cpp) and consumes it. */
	class FGTArcadeKeyLogProcessor : public IInputProcessor
	{
	public:
		explicit FGTArcadeKeyLogProcessor(const TSharedRef<FGTKeyLogSession>& InSession) : Session(InSession) {}

		virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}
		virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
		{
			Session->Down(GTKeyLogName(InKeyEvent.GetKey(), InKeyEvent.GetKeyCode()), InKeyEvent.IsRepeat(), InKeyEvent.GetKeyCode(), InKeyEvent.GetCharacter());
			return true;
		}
		virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
		{
			Session->Up(GTKeyLogName(InKeyEvent.GetKey(), InKeyEvent.GetKeyCode()), InKeyEvent.GetKeyCode(), InKeyEvent.GetCharacter());
			return true;
		}
		virtual bool HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent) override
		{
			Session->Analog(GTKeyLogName(InAnalogInputEvent.GetKey(), InAnalogInputEvent.GetKeyCode()), InAnalogInputEvent.GetAnalogValue());
			return true;
		}
		virtual bool HandleMouseMoveEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
		{
			Session->Pointer(MouseEvent.GetCursorDelta().X, MouseEvent.GetCursorDelta().Y);
			return true;
		}
		virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
		{
			Session->Down(GTKeyLogName(MouseEvent.GetEffectingButton(), 0), false, 0, 0);
			return true;
		}
		virtual bool HandleMouseButtonUpEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
		{
			Session->Up(GTKeyLogName(MouseEvent.GetEffectingButton(), 0), 0, 0);
			return true;
		}
		virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
		{
			Session->Down(GTKeyLogName(MouseEvent.GetEffectingButton(), 0), false, 0, 0);   // Windows sends this in place of the second press of a fast pair
			return true;
		}
		virtual bool HandleMouseWheelOrGestureEvent(FSlateApplication& SlateApp, const FPointerEvent& InWheelEvent, const FPointerEvent* InGestureEvent) override
		{
			const FString Name = (InWheelEvent.GetWheelDelta() >= 0.0f ? EKeys::MouseScrollUp : EKeys::MouseScrollDown).GetFName().ToString();
			Session->Down(Name, false, 0, 0);   // a wheel step has no release of its own
			Session->Up(Name, 0, 0);
			return true;
		}
		virtual const TCHAR* GetDebugName() const override { return TEXT("GTArcadeKeyLog"); }

	private:
		TSharedRef<FGTKeyLogSession> Session;
	};

	/** The screen: black, and the key names in a fixed grid in the order first pressed. A held key is bright; nothing moves or changes size when a key goes down. */
	class SGTArcadeKeyLogScreen : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SGTArcadeKeyLogScreen)
		{
			_Visibility = EVisibility::HitTestInvisible;
		}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<FGTKeyLogSession>& InSession)
		{
			Session = InSession;
			ForceVolatile(true);   // repaint every frame
		}

		static constexpr int32 Columns = 5;
		static constexpr int32 Rows = 12;

		virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override { return FVector2D(1920.0, 1080.0); }

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
			int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			static const FSlateColorBrush Solid(FLinearColor::White);
			const FLinearColor Bright(1.0f, 1.0f, 1.0f, 1.0f), Resting(0.17f, 0.17f, 0.17f, 1.0f), Dim(0.09f, 0.09f, 0.09f, 1.0f);
			const FVector2f Size = AllottedGeometry.GetLocalSize();
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), &Solid, ESlateDrawEffect::None, FLinearColor::Black);
			if (!Session.IsValid() || Size.X < 16.0f || Size.Y < 16.0f) { return LayerId + 1; }

			const FVector2f Margin(0.04f * Size.X, 0.05f * Size.Y);
			const FVector2f Cell((Size.X - 2.0f * Margin.X) / Columns, (Size.Y - 2.0f * Margin.Y) / Rows);
			const float NameEm = 0.50f * Cell.Y, IndexEm = 0.26f * Cell.Y;
			const float Gutter = 0.15f * Cell.X;                 // the number's column inside a cell
			const float Room = Cell.X - Gutter - 0.05f * Cell.X;  // the name's
			const FGTUIFonts& Fonts = FGTUIFonts::Get();
			const std::vector<FGTKeyLogKey>& Keys = Session->Log.GetKeys();
			const int32 Shown = FMath::Min(static_cast<int32>(Keys.size()), Columns * Rows);
			for (int32 I = 0; I < Shown; ++I)
			{
				const FGTKeyLogKey& Key = Keys[static_cast<size_t>(I)];
				const FVector2f Origin(Margin.X + static_cast<float>(I % Columns) * Cell.X, Margin.Y + static_cast<float>(I / Columns) * Cell.Y);
				const FString Index = FString::FromInt(I + 1);
				const FVector2f IndexSize = Fonts.Measure(Index, EGTUIFont::Mono, IndexEm);
				FSlateDrawElement::MakeText(OutDrawElements, LayerId + 1,
					AllottedGeometry.ToPaintGeometry(IndexSize, FSlateLayoutTransform(Origin + FVector2f(Gutter - IndexSize.X - 0.03f * Cell.X, 0.5f * (Cell.Y - IndexSize.Y)))),
					Index, Fonts.Make(EGTUIFont::Mono, IndexEm), ESlateDrawEffect::None, Dim);
				// One size per name (a long name is shrunk to its cell), so the size depends on the name only and never on whether the key is held.
				const FString Name = UTF8_TO_TCHAR(Key.Name.c_str());
				float Em = NameEm;
				FVector2f NameSize = Fonts.Measure(Name, EGTUIFont::Mono, Em);
				if (NameSize.X > Room && NameSize.X > 1.0f)
				{
					Em = FMath::Max(4.0f, FMath::FloorToFloat(Em * Room / NameSize.X));
					NameSize = Fonts.Measure(Name, EGTUIFont::Mono, Em);
				}
				FSlateDrawElement::MakeText(OutDrawElements, LayerId + 1,
					AllottedGeometry.ToPaintGeometry(NameSize, FSlateLayoutTransform(Origin + FVector2f(Gutter, 0.5f * (Cell.Y - NameSize.Y)))),
					Name, Fonts.Make(EGTUIFont::Mono, Em), ESlateDrawEffect::None, Key.bHeld ? Bright : Resting);
			}
			// The hold that ends the session: a thin line along the bottom edge, only after the first half second, so a tap never shows it.
			const float Progress = static_cast<float>(Session->Log.ExitProgress());
			if (Progress > 0.5f / static_cast<float>(FGTArcadeKeyLog::ExitHoldSeconds))
			{
				const float Thick = FMath::Max(2.0f, 0.006f * Size.Y);
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(FVector2f(Size.X * Progress, Thick), FSlateLayoutTransform(FVector2f(0.0f, Size.Y - Thick))),
					&Solid, ESlateDrawEffect::None, Resting);
			}
			return LayerId + 2;
		}

	private:
		TSharedPtr<FGTKeyLogSession> Session;
	};
}

struct UGTArcadeInputKeyLogSubsystem::FState
{
	TSharedPtr<FGTKeyLogSession> Session;
	TSharedPtr<FGTArcadeKeyLogProcessor> Processor;
	TSharedPtr<SGTArcadeKeyLogScreen> Screen;
	TWeakObjectPtr<UGameViewportClient> Viewport;
	bool bWasActive = true;
	bool bReported = false;
};

bool UGTArcadeInputKeyLogSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	// Opt-in: only a run started with -GTKeyLog has it; every other run of the exe is untouched.
	return Super::ShouldCreateSubsystem(Outer) && !IsRunningCommandlet() && !IsRunningDedicatedServer() && GTArcadeKeyLogOn();
}

void UGTArcadeInputKeyLogSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	State = MakeShared<FState>();
	State->Session = MakeShared<FGTKeyLogSession>();
	FGTKeyLogSession& Session = *State->Session;
	const FString SavedDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	IFileManager::Get().MakeDirectory(*SavedDir, true);
	Session.FilePath = FPaths::Combine(SavedDir, TEXT("arcade_keylog.txt"));
	IFileManager::Get().Delete(*Session.FilePath, false, true, true);   // one session per file
	if (FSlateApplication::IsInitialized())
	{
		State->Processor = MakeShared<FGTArcadeKeyLogProcessor>(State->Session.ToSharedRef());
		FSlateApplication::Get().RegisterInputPreProcessor(State->Processor, EInputPreProcessorType::PreGame);
	}
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UGTArcadeInputKeyLogSubsystem::TickKeyLog), 0.0f);
	Session.Line("GTKEYLOG session started: every key, button and axis is written here with its Unreal key name and nothing reaches the game. Hold any one key for 3 s to finish.");
	Session.Line(std::string("GTKEYLOG file: ") + TCHAR_TO_UTF8(*Session.FilePath) + (State->Processor.IsValid() ? "" : "  (NO Slate application: no key can be read in this run)"));
}

void UGTArcadeInputKeyLogSubsystem::Deinitialize()
{
	FTSTicker::RemoveTicker(TickHandle);
	TickHandle.Reset();
	if (State.IsValid())
	{
		WriteReport();   // an exit by any other road (the window's close button, a script's quit line) still leaves the summary
		if (State->Processor.IsValid() && FSlateApplication::IsInitialized()) { FSlateApplication::Get().UnregisterInputPreProcessor(State->Processor); }
		if (State->Screen.IsValid())
		{
			if (UGameViewportClient* Old = State->Viewport.Get()) { Old->RemoveViewportWidgetContent(State->Screen.ToSharedRef()); }
		}
		State.Reset();
	}
	Super::Deinitialize();
}

void UGTArcadeInputKeyLogSubsystem::WriteReport()
{
	if (!State.IsValid() || State->bReported) { return; }
	State->bReported = true;
	FGTKeyLogSession& Session = *State->Session;
	for (const std::string& Line : Session.Log.Report()) { Session.Line(Line); }
	UE_LOG(LogGroundTruth, Display, TEXT("GTKEYLOG the same lines are in %s"), *Session.FilePath);
}

bool UGTArcadeInputKeyLogSubsystem::TickKeyLog(float DeltaSeconds)
{
	if (!State.IsValid()) { return true; }
	FState& S = *State;
	FGTKeyLogSession& Session = *S.Session;
	// The screen sits over everything in the game viewport. A level change takes the viewport's widgets away, so it is put back whenever it has no parent.
	UGameInstance* Instance = GetGameInstance();
	UGameViewportClient* GameViewport = Instance ? Instance->GetGameViewportClient() : nullptr;
	if (GameViewport && FSlateApplication::IsInitialized())
	{
		if (!S.Screen.IsValid()) { S.Screen = SNew(SGTArcadeKeyLogScreen, S.Session.ToSharedRef()); }
		if (S.Viewport.Get() != GameViewport || !S.Screen->GetParentWidget().IsValid())
		{
			if (UGameViewportClient* Old = S.Viewport.Get()) { Old->RemoveViewportWidgetContent(S.Screen.ToSharedRef()); }
			GameViewport->AddViewportWidgetContent(S.Screen.ToSharedRef(), 10000);   // the game's own UI is at 100
			S.Viewport = GameViewport;
		}
		Session.bScreenUp = true;
	}
	// The window lost the keyboard: the key-ups of what was held will never arrive.
	const bool bActive = !FSlateApplication::IsInitialized() || FSlateApplication::Get().IsActive();
	if (S.bWasActive && !bActive) { Session.Log.ReleaseAll(); }
	S.bWasActive = bActive;

	const double Dt = FMath::Clamp(static_cast<double>(DeltaSeconds), 0.0, 0.1);   // a long frame must not turn a tap into a 3 s hold
	Session.TickPointer(Dt);
	if (Session.Log.Tick(Dt))
	{
		Session.Line("GTKEYLOG " + Session.Log.GetExitKey() + " was held for 3 s: the session is over.");
		WriteReport();
		FPlatformMisc::RequestExit(false, TEXT("GTKeyLog"));   // the engine's orderly exit path, never a kill
	}
	return true;
}
