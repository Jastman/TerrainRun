#pragma once

// Minimal plain-C++ test harness: no Unreal, no third-party framework. Tests register themselves; main() runs them all
// (or those whose name contains the first command-line argument) and returns non-zero if any check failed.

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <vector>

namespace GTTest
{
	struct FCase { const char* Name; void (*Fn)(); };
	inline std::vector<FCase>& Registry() { static std::vector<FCase> R; return R; }
	struct FRegistrar { FRegistrar(const char* Name, void (*Fn)()) { Registry().push_back({Name, Fn}); } };
	inline int& FailuresInCurrent() { static int N = 0; return N; }
	inline const char*& CurrentName() { static const char* N = ""; return N; }

	inline void Fail(const char* File, int Line, const char* Expr, const char* Detail)
	{
		++FailuresInCurrent();
		std::printf("    FAIL %s:%d  %s  %s\n", File, Line, Expr, Detail);
	}
	inline void Info(const char* Format, ...)
	{
		std::va_list Args;
		va_start(Args, Format);
		std::printf("    . ");
		std::vprintf(Format, Args);
		std::printf("\n");
		va_end(Args);
	}
}

#define GT_TEST(Name) \
	static void Name(); \
	static GTTest::FRegistrar Registrar_##Name(#Name, &Name); \
	static void Name()

#define GT_CHECK(Expr) do { if (!(Expr)) { GTTest::Fail(__FILE__, __LINE__, #Expr, ""); } } while (0)
#define GT_CHECK_MSG(Expr, ...) do { if (!(Expr)) { char Buf_[256]; std::snprintf(Buf_, sizeof(Buf_), __VA_ARGS__); GTTest::Fail(__FILE__, __LINE__, #Expr, Buf_); } } while (0)
#define GT_CHECK_EQ(A, B) do { const long long A_ = (long long)(A), B_ = (long long)(B); if (A_ != B_) { char Buf_[160]; std::snprintf(Buf_, sizeof(Buf_), "(%lld vs %lld)", A_, B_); GTTest::Fail(__FILE__, __LINE__, #A " == " #B, Buf_); } } while (0)
#define GT_CHECK_NEAR(A, B, Tol) do { const double A_ = (A), B_ = (B), T_ = (Tol); if (!(std::fabs(A_ - B_) <= T_)) { char Buf_[160]; std::snprintf(Buf_, sizeof(Buf_), "(%g vs %g, tol %g)", A_, B_, T_); GTTest::Fail(__FILE__, __LINE__, #A " ~ " #B, Buf_); } } while (0)
#define GT_CHECK_RANGE(V, Lo, Hi) do { const double V_ = (V); if (!(V_ >= (Lo) && V_ <= (Hi))) { char Buf_[160]; std::snprintf(Buf_, sizeof(Buf_), "(%g not in [%g, %g])", V_, (double)(Lo), (double)(Hi)); GTTest::Fail(__FILE__, __LINE__, #V, Buf_); } } while (0)
#define GT_INFO(...) GTTest::Info(__VA_ARGS__)
