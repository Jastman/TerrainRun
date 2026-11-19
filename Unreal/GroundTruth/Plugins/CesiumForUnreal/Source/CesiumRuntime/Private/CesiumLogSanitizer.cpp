// Copyright 2020-2026 CesiumGS, Inc. and Contributors

#include "CesiumLogSanitizer.h"

namespace {

constexpr const TCHAR* redacted = TEXT("<redacted>");

bool isValueTerminator(TCHAR character) {
  return FChar::IsWhitespace(character) || character == TEXT('&') ||
         character == TEXT('#') || character == TEXT('"') ||
         character == TEXT('\'') || character == TEXT('<') ||
         character == TEXT('>') || character == TEXT(',') ||
         character == TEXT(';') || character == TEXT(')');
}

bool isJwtCharacter(TCHAR character) {
  return FChar::IsAlnum(character) || character == TEXT('-') ||
         character == TEXT('_') || character == TEXT('.');
}

FString redactAfter(const FString& text, const TCHAR* prefix) {
  const int32 prefixLength = FCString::Strlen(prefix);
  FString result;
  result.Reserve(text.Len());
  int32 index = 0;
  while (index < text.Len()) {
    const int32 found =
        text.Find(prefix, ESearchCase::IgnoreCase, ESearchDir::FromStart, index);
    if (found == INDEX_NONE) {
      result.Append(text.Mid(index));
      break;
    }
    const int32 valueStart = found + prefixLength;
    result.Append(text.Mid(index, valueStart - index));
    int32 valueEnd = valueStart;
    while (valueEnd < text.Len() && !isValueTerminator(text[valueEnd])) {
      ++valueEnd;
    }
    if (valueEnd > valueStart) {
      result.Append(redacted);
    }
    index = valueEnd;
  }
  return result;
}

FString redactJwtShapes(const FString& text) {
  FString result;
  result.Reserve(text.Len());
  int32 index = 0;
  while (index < text.Len()) {
    const bool boundary = index == 0 || !isJwtCharacter(text[index - 1]);
    if (boundary &&
        text.Mid(index, 3).Equals(TEXT("eyJ"), ESearchCase::CaseSensitive)) {
      int32 end = index;
      while (end < text.Len() && isJwtCharacter(text[end])) {
        ++end;
      }
      if (end - index >= 16) {
        result.Append(redacted);
        index = end;
        continue;
      }
    }
    result.AppendChar(text[index]);
    ++index;
  }
  return result;
}

} // namespace

FString CesiumLogSanitizer::RedactCredentials(const FString& text) {
  FString result = redactAfter(text, TEXT("access_token="));
  result = redactAfter(result, TEXT("Bearer "));
  return redactJwtShapes(result);
}
