// A stand-in for Unreal's CoreMinimal.h, only enough to build Audio/GTFlightSynth.cpp outside the engine (see Build-Audition.ps1).
#pragma once
#include <cmath>
#include <cstdint>
#include <algorithm>
using int8 = std::int8_t; using uint16 = std::uint16_t; using int64 = std::int64_t; using uint64 = std::uint64_t; using uint8 = std::uint8_t; using int32 = std::int32_t; using uint32 = std::uint32_t; using int16 = std::int16_t;
#define GROUNDTRUTH_API
#define UE_ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
struct FMath
{
	template <class T> static T Clamp(T V, T A, T B) { return V < A ? A : (V > B ? B : V); }
	template <class T> static T Max(T A, T B) { return A > B ? A : B; }
	template <class T> static T Min(T A, T B) { return A < B ? A : B; }
	template <class T> static T Abs(T V) { return V < 0 ? -V : V; }
	static double Sin(double X) { return std::sin(X); }
	static float Sin(float X) { return std::sin(X); }
	static double Sqrt(double X) { return std::sqrt(X); }
	static float Sqrt(float X) { return std::sqrt(X); }
	static double Exp(double X) { return std::exp(X); }
	static float Exp(float X) { return std::exp(X); }
	static double Pow(double A, double B) { return std::pow(A, B); }
	static float Pow(float A, float B) { return std::pow(A, B); }
	static int32 RoundToInt(double X) { return static_cast<int32>(std::lround(X)); }
	static int32 RoundToInt(float X) { return static_cast<int32>(std::lround(X)); }
	template <class T, class U> static T Lerp(T A, T B, U Alpha) { return A + (B - A) * static_cast<T>(Alpha); }
};
