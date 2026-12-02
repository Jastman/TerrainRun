// Copyright 2020-2026 CesiumGS, Inc. and Contributors

#if WITH_DEV_AUTOMATION_TESTS

#include "CesiumLifetime.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "VoxelOctree.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCesiumVoxelOctreeInitializationTest,
    "Cesium.Voxels.Octree.Initialization",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter |
        EAutomationTestFlags::NonNullRHI)

bool FCesiumVoxelOctreeInitializationTest::RunTest(const FString& Parameters) {
  FVoxelOctree octree(1);
  UTexture2D* texture = octree.getTexture();
  if (!TestNotNull(TEXT("Octree texture exists"), texture)) {
    return false;
  }

  TestTrue(TEXT("Initial texture upload is fenced"), octree._fence.has_value());
  TestTrue(TEXT("Empty root is encoded before rendering"), octree._data.size() >= 4);
  if (octree._data.size() >= 4) {
    for (size_t i = 0; i < 4; ++i) {
      TestTrue(TEXT("Empty root bytes are zero"), octree._data[i] == std::byte(0));
    }
  }

  FlushRenderingCommands();
  FTextureRHIRef textureRHI = texture->GetResource()->TextureRHI;
  if (!TestTrue(TEXT("Octree has a GPU texture"), textureRHI.IsValid())) {
    CesiumLifetime::destroy(texture);
    return false;
  }

  TArray<FColor> pixels;
  ENQUEUE_RENDER_COMMAND(Cesium_TestEmptyVoxelRoot)
  ([textureRHI, &pixels](FRHICommandListImmediate& commandList) {
    FReadSurfaceDataFlags flags(RCM_UNorm);
    flags.SetLinearToGamma(false);
    commandList.ReadSurfaceData(
        textureRHI.GetReference(),
        FIntRect(0, 0, 1, 1),
        pixels,
        flags);
  });
  FlushRenderingCommands();
  TestEqual(TEXT("One GPU root texel was read"), pixels.Num(), 1);
  if (pixels.Num() == 1) {
    TestTrue(TEXT("GPU root is empty"), pixels[0] == FColor(0, 0, 0, 0));
  }
  CesiumLifetime::destroy(texture);
  return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCesiumVoxelOctreeSlotZeroTest,
    "Cesium.Voxels.Octree.SlotZero",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter |
        EAutomationTestFlags::NonNullRHI)

bool FCesiumVoxelOctreeSlotZeroTest::RunTest(const FString& Parameters) {
  FVoxelOctree octree(8);
  const CesiumGeometry::OctreeTileID occupied(1, 0, 0, 0);
  const CesiumGeometry::OctreeTileID sibling(1, 1, 0, 0);
  TestTrue(TEXT("Create child and siblings"), octree.createNode(occupied));
  FVoxelOctree::Node* node = octree.getNode(occupied);
  if (!TestNotNull(TEXT("Occupied node exists"), node)) {
    FlushRenderingCommands();
    return false;
  }
  node->dataIndex = 0;
  const bool removedOccupied = octree.removeNode(occupied);
  TestFalse(TEXT("Slot zero blocks pruning the occupied node"), removedOccupied);
  if (!removedOccupied) {
    TestFalse(TEXT("Slot zero blocks pruning its siblings"),
              octree.removeNode(sibling));
    TestNotNull(TEXT("Occupied node remains"), octree.getNode(occupied));
    TestNotNull(TEXT("Sibling node remains"), octree.getNode(sibling));
  }
  FlushRenderingCommands();
  CesiumLifetime::destroy(octree.getTexture());
  return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCesiumVoxelReadinessTransitionsTest,
    "Cesium.Voxels.Octree.ReadinessTransitions",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCesiumVoxelReadinessTransitionsTest::RunTest(const FString& Parameters) {
  FVoxelOctree::Node node;
  bool needsUpdate = false;
  needsUpdate |= node.setDataReady(false);
  TestFalse(TEXT("An unchanged pending slot does not dirty the octree"), needsUpdate);

  needsUpdate |= node.setDataReady(true);
  TestTrue(TEXT("A completed upload dirties the octree"), needsUpdate);
  TestTrue(TEXT("Completed data is ready"), node.isDataReady);

  needsUpdate = false;
  needsUpdate |= node.setDataReady(true);
  TestFalse(TEXT("An already-ready slot does not dirty the octree"), needsUpdate);
  needsUpdate |= node.setDataReady(false);
  TestTrue(TEXT("Releasing a ready slot dirties the octree"), needsUpdate);
  TestFalse(TEXT("Released data is not ready"), node.isDataReady);
  return true;
}

#endif
