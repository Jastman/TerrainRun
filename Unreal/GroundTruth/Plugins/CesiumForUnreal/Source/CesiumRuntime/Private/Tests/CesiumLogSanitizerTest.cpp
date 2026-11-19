#if WITH_DEV_AUTOMATION_TESTS

#include "CesiumLogSanitizer.h"
#include "Misc/AutomationTest.h"
#include "SpdlogUnrealLoggerSink.h"

THIRD_PARTY_INCLUDES_START
#include <spdlog/details/log_msg.h>
THIRD_PARTY_INCLUDES_END

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FCesiumLogSanitizerTest,
    "Cesium.Logging.CredentialRedaction",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCesiumLogSanitizerTest::RunTest(const FString& Parameters) {
  const char* message =
      "HTTP 404 for https://example.invalid/endpoint?access_token=fake-token-1&v=1\n"
      "Authorization: Bearer fake-token-2";
  const spdlog::details::log_msg logMessage(
      "redaction-test", spdlog::level::err, message);
  SpdlogUnrealLoggerSink sink;
  const FString formatted = sink.formatMessage(logMessage);

  TestFalse(TEXT("Sink removes query credential"), formatted.Contains(TEXT("fake-token-1")));
  TestFalse(TEXT("Sink removes bearer credential"), formatted.Contains(TEXT("fake-token-2")));
  TestTrue(TEXT("Endpoint and non-secret query remain"), formatted.Contains(
      TEXT("/endpoint?access_token=<redacted>&v=1")));
  TestTrue(TEXT("Bearer marker remains"), formatted.Contains(TEXT("Bearer <redacted>")));
  TestEqual(
      TEXT("Repeated mixed-case parameters are redacted"),
      CesiumLogSanitizer::RedactCredentials(TEXT("?ACCESS_TOKEN=one&access_token=two")),
      FString(TEXT("?ACCESS_TOKEN=<redacted>&access_token=<redacted>")));
  TestEqual(
      TEXT("Empty credential is unchanged"),
      CesiumLogSanitizer::RedactCredentials(TEXT("?access_token=&v=1")),
      FString(TEXT("?access_token=&v=1")));
  TestEqual(
      TEXT("A bare JWT-shaped value is redacted"),
      CesiumLogSanitizer::RedactCredentials(TEXT("token 'eyJnotreal.fake.signature' rejected")),
      FString(TEXT("token '<redacted>' rejected")));
  TestEqual(
      TEXT("Ordinary diagnostics are unchanged"),
      CesiumLogSanitizer::RedactCredentials(TEXT("Tileset failed: HTTP 404")),
      FString(TEXT("Tileset failed: HTTP 404")));
  return true;
}

#endif
