// Copyright 2020-2026 CesiumGS, Inc. and Contributors

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CesiumFeaturesMetadataDescription.h"
#include "CesiumVoxelMetadataComponent.h"
#include "EncodedFeaturesMetadata.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCesiumMetadataStatisticSemanticsTest,
    "Cesium.Metadata.StatisticSemantics",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCesiumMetadataStatisticSemanticsTest::RunTest(const FString& Parameters) {
  FCesiumMetadataPropertyStatisticValue defaultStatistic;
  TestTrue(
      TEXT("A default statistic has no semantic"),
      defaultStatistic.Semantic == ECesiumMetadataStatisticSemantic::None);

  const FCesiumMetadataPropertyStatisticValue explicitStatistic{
      ECesiumMetadataStatisticSemantic::Max,
      FCesiumMetadataValue(42.0)};
  TestTrue(
      TEXT("An explicitly selected semantic is retained"),
      explicitStatistic.Semantic == ECesiumMetadataStatisticSemantic::Max);

  TestEqual(
      TEXT("Feature statistic name"),
      EncodedFeaturesMetadata::getNameForStatistic(
          TEXT("building"),
          TEXT("height"),
          ECesiumMetadataStatisticSemantic::Min),
      FString(TEXT("building_height_MIN")));
  TestEqual(
      TEXT("Voxel statistic name"),
      EncodedFeaturesMetadata::getNameForStatistic(
          FString(),
          TEXT("velocity"),
          ECesiumMetadataStatisticSemantic::Mean),
      FString(TEXT("velocity_MEAN")));

  AddExpectedError(
      TEXT("Ignoring unsupported statistic semantic"),
      EAutomationExpectedMessageFlags::Contains,
      3);
  TestTrue(
      TEXT("An unset semantic has no material parameter name"),
      EncodedFeaturesMetadata::getNameForStatistic(
          TEXT("building"),
          TEXT("height"),
          defaultStatistic.Semantic)
          .IsEmpty());
  TestTrue(
      TEXT("An unknown semantic has no material parameter name"),
      EncodedFeaturesMetadata::getNameForStatistic(
          FString(),
          TEXT("velocity"),
          static_cast<ECesiumMetadataStatisticSemantic>(255))
          .IsEmpty());

  UCesiumVoxelMetadataComponent* voxelMetadata =
      NewObject<UCesiumVoxelMetadataComponent>();
  FCesiumMetadataPropertyStatisticsDescription& voxelStatistics =
      voxelMetadata->Description.Statistics.Emplace_GetRef();
  voxelStatistics.Id = TEXT("temperature");
  voxelStatistics.Values.Add(defaultStatistic);
  voxelStatistics.Values.Add(explicitStatistic);
  const FString shader = voxelMetadata->getCustomShaderPreview();
  TestTrue(
      TEXT("A valid statistic remains in the voxel shader"),
      shader.Contains(TEXT("temperature_MAX")));
  TestFalse(
      TEXT("An unset statistic is not emitted into the voxel shader"),
      shader.Contains(TEXT("temperature_None")));
  TestFalse(
      TEXT("An unset statistic does not create an unnamed shader field"),
      shader.Contains(TEXT("float ;")));
  return true;
}

#endif
