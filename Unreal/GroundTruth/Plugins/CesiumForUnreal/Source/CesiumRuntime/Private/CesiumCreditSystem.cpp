// Copyright 2020-2026 CesiumGS, Inc. and Contributors

#include "CesiumCreditSystem.h"
#include "CesiumCommon.h"
#include "CesiumCreditSystemBPLoader.h"
#include "CesiumRuntime.h"
#include "CesiumUtility/CreditSystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/Base64.h"
#include "ScreenCreditsWidget.h"
#include "Templates/Function.h"
#include <limits>
#include <string>
#include <tidybuffio.h>
#include <vector>

#if WITH_DEV_AUTOMATION_TESTS
#include "Framework/Text/RichTextMarkupProcessing.h"
#include "Misc/AutomationTest.h"
#endif

#if WITH_EDITOR
#include "Editor.h"
#include "EditorSupportDelegates.h"
#include "GameDelegates.h"
#include "IAssetViewport.h"
#include "LevelEditor.h"
#include "Modules/ModuleManager.h"
#endif

namespace {

/**
 * @brief Tries to find the default credit system in the given level.
 *
 * This will search all actors of the given level for a `ACesiumCreditSystem`
 * whose name starts with `"CesiumCreditSystemDefault"` that is *valid*
 * (i.e. not pending kill).
 *
 * @param Level The level
 * @return The default credit system, or `nullptr` if there is none.
 */
ACesiumCreditSystem* findValidDefaultCreditSystem(ULevel* Level) {
  if (!IsValid(Level)) {
    UE_LOG(
        LogCesium,
        Warning,
        TEXT("No valid level for findValidDefaultCreditSystem"));
    return nullptr;
  }

  TArray<TObjectPtr<AActor>>& Actors = Level->Actors;
  TObjectPtr<AActor>* DefaultCreditSystemPtr =
      Actors.FindByPredicate([](AActor* const& InItem) {
        if (!IsValid(InItem)) {
          return false;
        }
        if (!InItem->IsA(ACesiumCreditSystem::StaticClass())) {
          return false;
        }
        if (!InItem->GetName().StartsWith("CesiumCreditSystemDefault")) {
          return false;
        }
        return true;
      });
  if (!DefaultCreditSystemPtr) {
    return nullptr;
  }
  AActor* DefaultCreditSystem = *DefaultCreditSystemPtr;
  return Cast<ACesiumCreditSystem>(DefaultCreditSystem);
}

bool checkIfInSubLevel(ACesiumCreditSystem* pCreditSystem) {
  if (pCreditSystem->GetLevel() != pCreditSystem->GetWorld()->PersistentLevel) {
    UE_LOG(
        LogCesium,
        Warning,
        TEXT(
            "CesiumCreditSystem should only exist in the Persistent Level. Adding it to a sub-level may cause credits to be lost."));
    return true;
  } else {
    return false;
  }
}

} // namespace

FName ACesiumCreditSystem::DEFAULT_CREDITSYSTEM_TAG =
    FName("DEFAULT_CREDITSYSTEM");

/*static*/ ACesiumCreditSystem*
ACesiumCreditSystem::GetDefaultCreditSystem(const UObject* WorldContextObject) {
  UWorld* world = WorldContextObject->GetWorld();
  // This method can be called by actors even when opening the content browser.
  if (!IsValid(world)) {
    return nullptr;
  }
  UE_LOG(
      LogCesium,
      Verbose,
      TEXT("World name for GetDefaultCreditSystem: %s"),
      *world->GetFullName());

  // Note: The actor iterator will be created with the
  // "EActorIteratorFlags::SkipPendingKill" flag,
  // meaning that we don't have to handle objects
  // that have been deleted. (This is the default,
  // but made explicit here)
  ACesiumCreditSystem* pCreditSystem = nullptr;
  EActorIteratorFlags flags = EActorIteratorFlags::OnlyActiveLevels |
                              EActorIteratorFlags::SkipPendingKill;
  for (TActorIterator<AActor> actorIterator(
           world,
           ACesiumCreditSystem::StaticClass(),
           flags);
       actorIterator;
       ++actorIterator) {
    AActor* actor = *actorIterator;
    if (actor->GetLevel() == world->PersistentLevel &&
        actor->ActorHasTag(DEFAULT_CREDITSYSTEM_TAG)) {
      pCreditSystem = Cast<ACesiumCreditSystem>(actor);
      break;
    }
  }
  if (!pCreditSystem) {
    // Legacy method of finding Georeference, for backwards compatibility with
    // existing projects
    ACesiumCreditSystem* pCreditSystemCandidate =
        findValidDefaultCreditSystem(world->PersistentLevel);

    // Test if PendingKill
    if (IsValid(pCreditSystemCandidate)) {
      pCreditSystem = pCreditSystemCandidate;
    }
  }
  if (!pCreditSystem) {
    UE_LOG(
        LogCesium,
        Verbose,
        TEXT("Creating default Credit System for actor %s"),
        *WorldContextObject->GetName());
    // Spawn georeference in the persistent level
    FActorSpawnParameters spawnParameters;
    spawnParameters.SpawnCollisionHandlingOverride =
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    spawnParameters.OverrideLevel = world->PersistentLevel;
    UCesiumCreditSystemBPLoader* bpLoader =
        GEngine->GetEngineSubsystem<UCesiumCreditSystemBPLoader>();
    UClass* CesiumCreditSystemBP =
        Cast<UClass>(bpLoader->CesiumCreditSystemBP.LoadSynchronous());
    pCreditSystem = world->SpawnActor<ACesiumCreditSystem>(
        CesiumCreditSystemBP,
        spawnParameters);
    // Null check so the editor doesn't crash when it makes arbitrary calls to
    // this function without a valid world context object.
    if (pCreditSystem) {
      pCreditSystem->Tags.Add(DEFAULT_CREDITSYSTEM_TAG);
    }
  } else {
    UE_LOG(
        LogCesium,
        Verbose,
        TEXT("Using existing CreditSystem %s for actor %s"),
        *pCreditSystem->GetName(),
        *WorldContextObject->GetName());
  }
  return pCreditSystem;
}

ACesiumCreditSystem::ACesiumCreditSystem()
    : AActor(),
      _pCreditSystem(std::make_shared<CesiumUtility::CreditSystem>()),
      _lastCreditsCount(0) {
  PrimaryActorTick.bCanEverTick = true;
#if WITH_EDITOR
  this->SetIsSpatiallyLoaded(false);
#endif
}

void ACesiumCreditSystem::BeginPlay() {
  Super::BeginPlay();

  if (checkIfInSubLevel(this))
    return;

  this->updateCreditsViewport(true);
}

void ACesiumCreditSystem::EndPlay(const EEndPlayReason::Type EndPlayReason) {
  this->removeCreditsFromViewports();
  Super::EndPlay(EndPlayReason);
}

static const FName LevelEditorName("LevelEditor");

void ACesiumCreditSystem::OnConstruction(const FTransform& Transform) {
  Super::OnConstruction(Transform);

  if (checkIfInSubLevel(this))
    return;

  this->updateCreditsViewport(false);

#if WITH_EDITOR
  FLevelEditorModule* pLevelEditorModule =
      FModuleManager::GetModulePtr<FLevelEditorModule>(LevelEditorName);

  if (pLevelEditorModule && !GetWorld()->IsGameWorld()) {
    pLevelEditorModule->OnRedrawLevelEditingViewports().RemoveAll(this);
    pLevelEditorModule->OnRedrawLevelEditingViewports().AddUObject(
        this,
        &ACesiumCreditSystem::OnRedrawLevelEditingViewports);

    FEditorSupportDelegates::CleanseEditor.RemoveAll(this);
    FEditorSupportDelegates::CleanseEditor.AddUObject(
        this,
        &ACesiumCreditSystem::OnCleanseEditor);

    FEditorDelegates::PreBeginPIE.RemoveAll(this);
    FEditorDelegates::PreBeginPIE.AddUObject(
        this,
        &ACesiumCreditSystem::OnPreBeginPIE);

    FGameDelegates::Get().GetEndPlayMapDelegate().RemoveAll(this);
    FGameDelegates::Get().GetEndPlayMapDelegate().AddUObject(
        this,
        &ACesiumCreditSystem::OnEndPIE);
  }
#endif
}

void ACesiumCreditSystem::BeginDestroy() {
#if WITH_EDITOR
  FLevelEditorModule* pLevelEditorModule =
      FModuleManager::GetModulePtr<FLevelEditorModule>(LevelEditorName);
  if (pLevelEditorModule) {
    pLevelEditorModule->OnRedrawLevelEditingViewports().RemoveAll(this);
  }

  FEditorSupportDelegates::CleanseEditor.RemoveAll(this);
  FEditorDelegates::PreBeginPIE.RemoveAll(this);
  FEditorDelegates::EndPIE.RemoveAll(this);
#endif

  Super::BeginDestroy();
}

void ACesiumCreditSystem::updateCreditsViewport(bool recreateWidget) {
  if (IsRunningDedicatedServer())
    return;
  if (!IsValid(GetWorld()))
    return;

  if (!IsValid(CreditsWidget) || recreateWidget) {
    this->removeCreditsFromViewports();
    CreditsWidget =
        CreateWidget<UScreenCreditsWidget>(GetWorld(), CreditsWidgetClass);
    // Image IDs in the converted markup belong to the previous widget.
    _htmlToRtf.clear();
    _lastCreditsCount = std::numeric_limits<size_t>::max();
  }
  if (!IsValid(CreditsWidget)) {
    UE_LOG(LogCesium, Warning, TEXT("Failed to create the Cesium credit widget."));
    return;
  }

#if WITH_EDITOR
  FLevelEditorModule* pLevelEditorModule =
      FModuleManager::GetModulePtr<FLevelEditorModule>(LevelEditorName);

  if (pLevelEditorModule && !GetWorld()->IsGameWorld()) {
    // Add credits to the active editor viewport
    TSharedPtr<IAssetViewport> pActiveViewport =
        pLevelEditorModule->GetFirstActiveViewport();
    if (pActiveViewport.IsValid() &&
        this->_pLastEditorViewport != pActiveViewport) {
      this->removeCreditsFromViewports();

      if (!pActiveViewport->HasPlayInEditorViewport()) {
        auto pSlateWidget = CreditsWidget->TakeWidget();
        pActiveViewport->AddOverlayWidget(pSlateWidget);
        this->_pLastEditorViewport = pActiveViewport;
      }
    }
    return;
  }

  this->removeCreditsFromViewports();
#endif

  // Add credits to a game viewport
  CreditsWidget->AddToViewport();
}

void ACesiumCreditSystem::removeCreditsFromViewports() {
#if WITH_EDITOR
  if (this->_pLastEditorViewport.IsValid()) {
    auto pPinned = this->_pLastEditorViewport.Pin();
    if (IsValid(CreditsWidget)) {
      pPinned->RemoveOverlayWidget(CreditsWidget->TakeWidget());
    }
    this->_pLastEditorViewport = nullptr;
  }
#endif

  if (IsValid(CreditsWidget)) {
    CreditsWidget->RemoveFromParent();
  }
}

#if WITH_EDITOR
void ACesiumCreditSystem::OnRedrawLevelEditingViewports(bool) {
  this->updateCreditsViewport(false);
}

void ACesiumCreditSystem::OnPreBeginPIE(bool bIsSimulating) {
  // When we start play-in-editor, remove the editor viewport credits.
  // The game will often reuse the same viewport, and we don't want to show
  // two sets of credits.
  this->removeCreditsFromViewports();
}

void ACesiumCreditSystem::OnEndPIE() { this->updateCreditsViewport(false); }

void ACesiumCreditSystem::OnCleanseEditor() {
  // This is called late in the process of unloading a level.
  this->removeCreditsFromViewports();
}
#endif

bool ACesiumCreditSystem::ShouldTickIfViewportsOnly() const { return true; }

void ACesiumCreditSystem::Tick(float DeltaTime) {
  Super::Tick(DeltaTime);

  if (!_pCreditSystem || !IsValid(CreditsWidget)) {
    return;
  }

  const CesiumUtility::CreditsSnapshot& credits = _pCreditSystem->getSnapshot();

  const std::vector<CesiumUtility::Credit>& creditsToShowThisFrame =
      credits.currentCredits;

  // if the credit list has changed, we want to reformat the credits
  CreditsUpdated = creditsToShowThisFrame.size() != _lastCreditsCount ||
                   credits.removedCredits.size() > 0;

  if (CreditsUpdated) {
    FString OnScreenCredits;
    FString Credits;

    _lastCreditsCount = creditsToShowThisFrame.size();

    bool firstCreditOnScreen = true;
    for (int i = 0; i < creditsToShowThisFrame.size(); i++) {
      const CesiumUtility::Credit& credit = creditsToShowThisFrame[i];

      FString creditRtf;
      const std::string& html = _pCreditSystem->getHtml(credit);

      auto htmlFind = _htmlToRtf.find(html);
      if (htmlFind != _htmlToRtf.end()) {
        creditRtf = htmlFind->second;
      } else {
        creditRtf = ConvertHtmlToRtf(html);
        _htmlToRtf.insert({html, creditRtf});
      }

      if (creditRtf.IsEmpty()) {
        continue;
      }

      if (_pCreditSystem->shouldBeShownOnScreen(credit)) {
        if (firstCreditOnScreen) {
          firstCreditOnScreen = false;
        } else {
          OnScreenCredits += TEXT(" \u2022 ");
        }

        OnScreenCredits += creditRtf;
      } else {
        if (i != 0) {
          Credits += "\n";
        }

        Credits += creditRtf;
      }
    }

    if (!Credits.IsEmpty()) {
      OnScreenCredits += "<credits url=\"popup\" text=\" Data attribution\"/>";
    }

    CreditsWidget->SetCredits(Credits, OnScreenCredits);
  }
}

namespace {
void convertHtmlToRtf(
    std::string& output,
    const std::string& parentUrl,
    TidyDoc tdoc,
    TidyNode tnod,
    TFunctionRef<std::string(const std::string&)> loadImage) {
  TidyNode child;
  TidyBuffer buf;
  tidyBufInit(&buf);
  for (child = tidyGetChild(tnod); child; child = tidyGetNext(child)) {
    if (tidyNodeIsText(child)) {
      tidyNodeGetText(tdoc, child, &buf);
      if (buf.bp) {
        std::string text = reinterpret_cast<const char*>(buf.bp);
        tidyBufClear(&buf);
        // could not find correct option in tidy html to not add new lines
        if (text.size() != 0 && text[text.size() - 1] == '\n') {
          text.pop_back();
        }
        if (!parentUrl.empty()) {
          output +=
              "<credits url=\"" + parentUrl + "\"" + " text=\"" + text + "\"/>";
        } else {
          output += text;
        }
      }
    } else if (tidyNodeGetId(child) == TidyTagId::TidyTag_IMG) {
      auto srcAttr = tidyAttrGetById(child, TidyAttrId::TidyAttr_SRC);
      if (srcAttr) {
        auto srcValue = tidyAttrValue(srcAttr);
        if (srcValue) {
          output += "<credits id=\"" + loadImage(srcValue) + "\"";
          auto altAttr = tidyAttrGetById(child, TidyAttrId::TidyAttr_ALT);
          const auto altValue = altAttr ? tidyAttrValue(altAttr) : nullptr;
          if (altValue && *altValue) {
            const FString encoded = FBase64::Encode(UTF8_TO_TCHAR(altValue));
            output += " alt64=\"" + std::string(TCHAR_TO_UTF8(*encoded)) + "\"";
          }
          if (!parentUrl.empty()) {
            output += " url=\"" + parentUrl + "\"";
          }
          output += "/>";
        }
      }
    }
    std::string childUrl = parentUrl;
    auto hrefAttr = tidyAttrGetById(child, TidyAttrId::TidyAttr_HREF);
    if (hrefAttr) {
      auto hrefValue = tidyAttrValue(hrefAttr);
      if (hrefValue) {
        childUrl = hrefValue;
      }
    }
    convertHtmlToRtf(output, childUrl, tdoc, child, loadImage);
  }
  tidyBufFree(&buf);
}
} // namespace

FString ACesiumCreditSystem::ConvertHtmlToRtf(std::string html) {
  TidyDoc tdoc;
  TidyBuffer tidy_errbuf = {0};
  int err;

  tdoc = tidyCreate();
  tidyOptSetBool(tdoc, TidyForceOutput, yes);
  tidyOptSetInt(tdoc, TidyWrapLen, 0);
  tidyOptSetInt(tdoc, TidyNewline, TidyLF);

  tidySetErrorBuffer(tdoc, &tidy_errbuf);

  html = "<!DOCTYPE html><html><body>" + html + "</body></html>";

  std::string output;
  err = tidyParseString(tdoc, html.c_str());
  if (err < 2) {
    convertHtmlToRtf(
        output,
        std::string(),
        tdoc,
        tidyGetRoot(tdoc),
        [this](const std::string& src) { return CreditsWidget->LoadImage(src); });
  }
  tidyBufFree(&tidy_errbuf);
  tidyRelease(tdoc);
  return UTF8_TO_TCHAR(output.c_str());
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCesiumCreditMarkupTest,
    "Cesium.Unit.Credits.HtmlMarkup",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCesiumCreditMarkupTest::RunTest(const FString& Parameters) {
  const std::string html =
      "<!DOCTYPE html><html><body>"
      "<a href=\"https://example.invalid/a\"><img src=\"logo-a\" "
      "alt=\"A &amp; B &quot;map&quot;\"></a> plain "
      "<a href=\"https://example.invalid/b\">Another</a> tail "
      "<img src=\"logo-b\" alt=\"\"></body></html>";
  TidyDoc doc = tidyCreate();
  TidyBuffer errors = {0};
  tidyOptSetBool(doc, TidyForceOutput, yes);
  tidyOptSetInt(doc, TidyWrapLen, 0);
  tidySetErrorBuffer(doc, &errors);
  const int result = tidyParseString(doc, html.c_str());
  TestTrue(TEXT("Credit HTML parses"), result < 2);
  std::string output;
  int32 imageCount = 0;
  if (result < 2) {
    convertHtmlToRtf(
        output,
        std::string(),
        doc,
        tidyGetRoot(doc),
        [&imageCount](const std::string&) {
          return std::to_string(++imageCount);
        });
  }
  tidyBufFree(&errors);
  tidyRelease(doc);

  const FString markup = UTF8_TO_TCHAR(output.c_str());
  const FString alt = TEXT("A & B \"map\"");
  const FString encoded = FBase64::Encode(alt);
  TestEqual(TEXT("Both images are loaded"), imageCount, 2);
  TestTrue(
      TEXT("Image alt text and its own link survive conversion"),
      markup.Contains(FString::Printf(
          TEXT("<credits id=\"1\" alt64=\"%s\" url=\"https://example.invalid/a\"/>"),
          *encoded)));
  TestTrue(
      TEXT("The second link retains its destination"),
      markup.Contains(TEXT("<credits url=\"https://example.invalid/b\" text=\"Another\"/>")));
  TestTrue(
      TEXT("An unlinked decorative image does not inherit a sibling link"),
      markup.Contains(TEXT("<credits id=\"2\"/>")));
  TestFalse(TEXT("Plain sibling text does not inherit a link"), markup.Contains(TEXT("text=\"plain")));
  TestFalse(TEXT("Trailing sibling text does not inherit a link"), markup.Contains(TEXT("text=\"tail")));

#if WITH_FANCY_TEXT && UE_ENABLE_ICU
  TArray<FTextLineParseResults> lines;
  FString parsed;
  FDefaultRichTextMarkupParser::GetStaticInstance()->Process(lines, markup, parsed);
  bool foundAlt = false;
  for (const FTextLineParseResults& line : lines) {
    for (const FTextRunParseResults& run : line.Runs) {
      if (const FTextRange* range = run.MetaData.Find(TEXT("alt64"))) {
        FString decoded;
        const FString value = parsed.Mid(range->BeginIndex, range->Len());
        TestTrue(TEXT("Slate recognizes and decodes the image description"), FBase64::Decode(value, decoded));
        TestEqual(TEXT("Slate retains the complete image description"), decoded, alt);
        foundAlt = true;
      }
    }
  }
  TestTrue(TEXT("Slate parsed the image description metadata"), foundAlt);
#endif
  return true;
}
#endif
