// MOCK of the few Unreal types the UI screens use, so the screen code can be compiled and run on its own with a recording painter.
// Not Unreal. Only for the layout preview (scratchpad), never part of the project.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

typedef char TCHAR; typedef int32_t int32; typedef uint8_t uint8; typedef int64_t int64; typedef uint32_t uint32; typedef uint64_t uint64;
#define TEXT(x) x
#define UTF8_TO_TCHAR(x) (x)
#define UE_PI 3.14159265358979f
#define UE_ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define GROUNDTRUTH_API

struct FVector2f
{
	float X = 0.0f, Y = 0.0f;
	FVector2f() = default;
	FVector2f(float InX, float InY) : X(InX), Y(InY) {}
	FVector2f operator+(const FVector2f& O) const { return FVector2f(X + O.X, Y + O.Y); }
	FVector2f operator-(const FVector2f& O) const { return FVector2f(X - O.X, Y - O.Y); }
	FVector2f operator*(float S) const { return FVector2f(X * S, Y * S); }
	FVector2f operator/(float S) const { return FVector2f(X / S, Y / S); }
	FVector2f& operator+=(const FVector2f& O) { X += O.X; Y += O.Y; return *this; }
	static const FVector2f ZeroVector;
};
inline const FVector2f FVector2f::ZeroVector = FVector2f(0.0f, 0.0f);

enum class ESearchCase { CaseSensitive, IgnoreCase };

template <class T>
struct TArray : std::vector<T>
{
	void Add(const T& V) { this->push_back(V); }
	int32 Num() const { return static_cast<int32>(this->size()); }
	bool IsEmpty() const { return this->empty(); }
	void Reserve(int32 N) { this->reserve(static_cast<size_t>(N)); }
	void Reset() { this->clear(); }
	void RemoveAt(int32 I) { this->erase(this->begin() + I); }
	T& operator[](int32 I) { return std::vector<T>::operator[](static_cast<size_t>(I)); }
	const T& operator[](int32 I) const { return std::vector<T>::operator[](static_cast<size_t>(I)); }
};

struct FString
{
	std::string S;
	FString() = default;
	FString(const char* P) : S(P ? P : "") {}
	FString(const std::string& P) : S(P) {}
	bool IsEmpty() const { return S.empty(); }
	int32 Len() const { return static_cast<int32>(S.size()); }
	const char* operator*() const { return S.c_str(); }
	FString ToUpper() const { std::string O = S; for (char& C : O) { if (C >= 'a' && C <= 'z') { C = static_cast<char>(C - 32); } } return FString(O); }
	FString operator+(const FString& O) const { return FString(S + O.S); }
	FString& operator+=(const FString& O) { S += O.S; return *this; }
	bool Equals(const FString& O, ESearchCase C = ESearchCase::CaseSensitive) const
	{
		if (C == ESearchCase::CaseSensitive) { return S == O.S; }
		return ToUpper().S == O.ToUpper().S;
	}
	bool operator==(const FString& O) const { return S == O.S; }
	void ParseIntoArray(TArray<FString>& Out, const char* Delim, bool bCull) const
	{
		Out.Reset();
		size_t Start = 0;
		const std::string D = Delim;
		while (true)
		{
			const size_t Pos = S.find(D, Start);
			const std::string Part = S.substr(Start, Pos == std::string::npos ? std::string::npos : Pos - Start);
			if (!bCull || !Part.empty()) { Out.Add(FString(Part)); }
			if (Pos == std::string::npos) { break; }
			Start = Pos + D.size();
		}
	}
	static FString Printf(const char* Fmt, ...)
	{
		char Buf[1024];
		va_list Args;
		va_start(Args, Fmt);
		std::vsnprintf(Buf, sizeof(Buf), Fmt, Args);
		va_end(Args);
		return FString(Buf);
	}
};
inline FString operator+(const char* A, const FString& B) { return FString(std::string(A) + B.S); }

struct FMath
{
	template <class T> static T Clamp(T V, T Lo, T Hi) { return V < Lo ? Lo : (V > Hi ? Hi : V); }
	template <class T> static T Min(T A, T B) { return A < B ? A : B; }
	template <class T> static T Max(T A, T B) { return A > B ? A : B; }
	template <class T> static T Abs(T A) { return A < T(0) ? -A : A; }
	static float Sin(float V) { return std::sin(V); }
	static float Cos(float V) { return std::cos(V); }
	static int32 RoundToInt(float V) { return static_cast<int32>(std::lround(V)); }
	static float RoundToFloat(float V) { return std::round(V); }
	static int32 CeilToInt(float V) { return static_cast<int32>(std::ceil(V)); }
	static double CeilToDouble(double V) { return std::ceil(V); }
	static float DegreesToRadians(float V) { return V * 3.14159265f / 180.0f; }
};
template <class T> void Swap(T& A, T& B) { std::swap(A, B); }
