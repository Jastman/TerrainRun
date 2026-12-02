// Copyright 2020-2026 CesiumGS, Inc. and Contributors

#if WITH_DEV_AUTOMATION_TESTS

#include "CesiumGltfComponent.h"
#include "CesiumGltfPrimitiveComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCesiumGltfDisabledOwnerCollisionTest,
    "Cesium.Unit.GltfCollision.DisabledOwnerTransitions",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCesiumGltfDisabledOwnerCollisionTest::RunTest(const FString& Parameters) {
  UStaticMesh* pCube =
      LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
  if (!TestNotNull(TEXT("Cube fixture"), pCube)) {
    return false;
  }

  const FName worldName = MakeUniqueObjectName(
      GetTransientPackage(),
      UWorld::StaticClass(),
      TEXT("CesiumGltfCollisionTestWorld"));
  UWorld* pWorld = UWorld::CreateWorld(
      EWorldType::Game,
      false,
      worldName,
      GetTransientPackage(),
      false);
  if (!TestNotNull(TEXT("Transient world"), pWorld)) {
    return false;
  }

  AActor* pActor = pWorld->SpawnActor<AActor>();
  if (!TestNotNull(TEXT("Fixture actor"), pActor)) {
    pWorld->DestroyWorld(false);
    return false;
  }
  UCesiumGltfComponent* pGltf = NewObject<UCesiumGltfComponent>(pActor);
  pGltf->SetMobility(EComponentMobility::Movable);
  pActor->SetRootComponent(pGltf);
  pGltf->RegisterComponent();
  UCesiumGltfPrimitiveComponent* pPrimitive =
      NewObject<UCesiumGltfPrimitiveComponent>(pGltf);
  pPrimitive->SetMobility(EComponentMobility::Movable);
  pPrimitive->SetStaticMesh(pCube);
  pPrimitive->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
  pPrimitive->SetupAttachment(pGltf);
  pPrimitive->RegisterComponent();

  if (!TestTrue(
          TEXT("Fixture creates a physics body"),
          pPrimitive->BodyInstance.IsValidBodyInstance())) {
    pPrimitive->SetStaticMesh(nullptr);
    pWorld->DestroyWorld(false);
    return false;
  }
  TestEqual(
      TEXT("Fixture starts with stored collision"),
      pPrimitive->BodyInstance.GetCollisionEnabled(false),
      ECollisionEnabled::QueryAndPhysics);
  pActor->SetActorEnableCollision(false);
  TestEqual(
      TEXT("Actor masks effective collision"),
      pPrimitive->BodyInstance.GetCollisionEnabled(),
      ECollisionEnabled::NoCollision);
  pPrimitive->SetVisibility(false);
  pGltf->SetCollisionEnabled(ECollisionEnabled::NoCollision);
  TestEqual(
      TEXT("Hidden tile clears stored collision while actor is disabled"),
      pPrimitive->BodyInstance.GetCollisionEnabled(false),
      ECollisionEnabled::NoCollision);
  pActor->SetActorEnableCollision(true);
  TestEqual(
      TEXT("Hidden tile stays non-colliding when actor is enabled"),
      pPrimitive->GetCollisionEnabled(),
      ECollisionEnabled::NoCollision);

  FHitResult hit;
  const FVector start(0.0, 0.0, 200.0);
  const FVector end(0.0, 0.0, -200.0);
  TestFalse(
      TEXT("Hidden tile does not obstruct visibility traces"),
      pWorld->LineTraceSingleByChannel(hit, start, end, ECC_Visibility));

  pActor->SetActorEnableCollision(false);
  pPrimitive->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
  pPrimitive->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
  pPrimitive->SetVisibility(true);
  pGltf->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
  TestEqual(
      TEXT("Selected tile stores collision while actor is disabled"),
      pPrimitive->BodyInstance.GetCollisionEnabled(false),
      ECollisionEnabled::QueryAndPhysics);
  pActor->SetActorEnableCollision(true);
  TestEqual(
      TEXT("Selected tile ignores Pawn"),
      pPrimitive->GetCollisionResponseToChannel(ECC_Pawn),
      ECR_Ignore);
  TestEqual(
      TEXT("Selected tile blocks Visibility"),
      pPrimitive->GetCollisionResponseToChannel(ECC_Visibility),
      ECR_Block);
  TestTrue(
      TEXT("Selected tile remains pickable"),
      pWorld->LineTraceSingleByChannel(hit, start, end, ECC_Visibility) &&
          hit.GetComponent() == pPrimitive);
  TestFalse(
      TEXT("Selected tile does not block Pawn"),
      pWorld->LineTraceSingleByChannel(hit, start, end, ECC_Pawn));

  pActor->SetActorEnableCollision(false);
  pPrimitive->SetVisibility(false);
  pGltf->SetCollisionEnabled(ECollisionEnabled::NoCollision);
  pActor->SetActorEnableCollision(true);
  TestFalse(
      TEXT("Deselected tile no longer obstructs visibility traces"),
      pWorld->LineTraceSingleByChannel(hit, start, end, ECC_Visibility));

  pPrimitive->SetStaticMesh(nullptr);
  pWorld->DestroyWorld(false);
  return true;
}

#endif
