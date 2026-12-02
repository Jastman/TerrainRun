#pragma once

// Ground Truth flight core: plain C++17 math, no Unreal headers, so the core and its tests build with a normal compiler.
// Conventions: metres, seconds, radians. World frame is local ENU (X east, Y north, Z up), right-handed. Z is ABSOLUTE
// elevation, the same datum as the radar floor raster. The editor adapter converts to and from Unreal's frame.
// The formulas mirror the Unreal ones the old FFOBDroneFlight used (Hamilton product, q v q^-1), so the ported
// physics keeps its numbers.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace GT
{
	constexpr double Pi = 3.14159265358979323846;
	constexpr double HalfPi = Pi * 0.5;
	constexpr double Gravity = 9.80665;

	inline double Square(double V) { return V * V; }
	inline double Clamp(double V, double Lo, double Hi) { return V < Lo ? Lo : (V > Hi ? Hi : V); }
	inline double Lerp(double A, double B, double T) { return A + (B - A) * T; }
	inline double DegToRad(double D) { return D * (Pi / 180.0); }
	inline double RadToDeg(double R) { return R * (180.0 / Pi); }
	inline bool IsFinite(double V) { return std::isfinite(V); }

	/** Wraps an angle to (-pi, pi]. */
	inline double UnwindRadians(double A)
	{
		A = std::fmod(A, 2.0 * Pi);
		if (A > Pi) { A -= 2.0 * Pi; }
		else if (A <= -Pi) { A += 2.0 * Pi; }
		return A;
	}
}

struct FGTVec3
{
	double X;
	double Y;
	double Z;

	// No default member initializers: clang rejects `= FGTVec3()` default arguments inside the class when they exist.
	constexpr FGTVec3() : X(0.0), Y(0.0), Z(0.0) {}
	constexpr FGTVec3(double InX, double InY, double InZ) : X(InX), Y(InY), Z(InZ) {}

	constexpr FGTVec3 operator+(const FGTVec3& O) const { return FGTVec3(X + O.X, Y + O.Y, Z + O.Z); }
	constexpr FGTVec3 operator-(const FGTVec3& O) const { return FGTVec3(X - O.X, Y - O.Y, Z - O.Z); }
	constexpr FGTVec3 operator-() const { return FGTVec3(-X, -Y, -Z); }
	constexpr FGTVec3 operator*(double S) const { return FGTVec3(X * S, Y * S, Z * S); }
	constexpr FGTVec3 operator/(double S) const { return FGTVec3(X / S, Y / S, Z / S); }
	FGTVec3& operator+=(const FGTVec3& O) { X += O.X; Y += O.Y; Z += O.Z; return *this; }
	FGTVec3& operator-=(const FGTVec3& O) { X -= O.X; Y -= O.Y; Z -= O.Z; return *this; }
	FGTVec3& operator*=(double S) { X *= S; Y *= S; Z *= S; return *this; }

	constexpr double Dot(const FGTVec3& O) const { return X * O.X + Y * O.Y + Z * O.Z; }
	constexpr FGTVec3 Cross(const FGTVec3& O) const { return FGTVec3(Y * O.Z - Z * O.Y, Z * O.X - X * O.Z, X * O.Y - Y * O.X); }
	constexpr double SizeSquared() const { return X * X + Y * Y + Z * Z; }
	double Size() const { return std::sqrt(SizeSquared()); }
	double Size2D() const { return std::sqrt(X * X + Y * Y); }
	bool ContainsNaN() const { return !GT::IsFinite(X) || !GT::IsFinite(Y) || !GT::IsFinite(Z); }
	bool IsNormalized() const { return std::fabs(SizeSquared() - 1.0) < 0.01; }
	bool IsNearlyZero(double Tol = 1.e-8) const { return std::fabs(X) <= Tol && std::fabs(Y) <= Tol && std::fabs(Z) <= Tol; }

	/** Unit vector, or Fallback when the vector is shorter than Tolerance. */
	FGTVec3 GetSafeNormal() const { return GetSafeNormal(1.e-8, FGTVec3()); }
	FGTVec3 GetSafeNormal(double Tolerance, const FGTVec3& Fallback) const
	{
		const double SizeSq = SizeSquared();
		if (SizeSq == 1.0) { return *this; }
		if (SizeSq < Tolerance) { return Fallback; }
		const double Inv = 1.0 / std::sqrt(SizeSq);
		return FGTVec3(X * Inv, Y * Inv, Z * Inv);
	}

	FGTVec3 GetClampedToMaxSize(double MaxSize) const
	{
		if (MaxSize < 1.e-8) { return FGTVec3(); }
		const double SizeSq = SizeSquared();
		if (SizeSq > MaxSize * MaxSize) { return *this * (MaxSize / std::sqrt(SizeSq)); }
		return *this;
	}

	static constexpr FGTVec3 Up() { return FGTVec3(0.0, 0.0, 1.0); }
	static constexpr FGTVec3 North() { return FGTVec3(0.0, 1.0, 0.0); }
	static constexpr FGTVec3 East() { return FGTVec3(1.0, 0.0, 0.0); }
};

inline FGTVec3 operator*(double S, const FGTVec3& V) { return V * S; }

inline double GTDistance(const FGTVec3& A, const FGTVec3& B) { return (A - B).Size(); }
inline double GTDistance2D(const FGTVec3& A, const FGTVec3& B) { return std::sqrt(GT::Square(A.X - B.X) + GT::Square(A.Y - B.Y)); }

struct FGTQuat
{
	double X;
	double Y;
	double Z;
	double W;

	constexpr FGTQuat() : X(0.0), Y(0.0), Z(0.0), W(1.0) {}
	constexpr FGTQuat(double InX, double InY, double InZ, double InW) : X(InX), Y(InY), Z(InZ), W(InW) {}
	/** Rotation of Angle radians about the unit Axis. */
	FGTQuat(const FGTVec3& Axis, double Angle) : X(0.0), Y(0.0), Z(0.0), W(1.0)
	{
		const double Half = 0.5 * Angle;
		const double S = std::sin(Half);
		X = S * Axis.X;
		Y = S * Axis.Y;
		Z = S * Axis.Z;
		W = std::cos(Half);
	}

	static FGTQuat Identity() { return FGTQuat(0.0, 0.0, 0.0, 1.0); }

	/** Hamilton product: the result applies B first, then A. */
	FGTQuat operator*(const FGTQuat& B) const
	{
		const FGTQuat& A = *this;
		return FGTQuat(
			A.W * B.X + A.X * B.W + A.Y * B.Z - A.Z * B.Y,
			A.W * B.Y - A.X * B.Z + A.Y * B.W + A.Z * B.X,
			A.W * B.Z + A.X * B.Y - A.Y * B.X + A.Z * B.W,
			A.W * B.W - A.X * B.X - A.Y * B.Y - A.Z * B.Z);
	}
	FGTQuat operator*(double S) const { return FGTQuat(X * S, Y * S, Z * S, W * S); }

	FGTQuat Inverse() const { return FGTQuat(-X, -Y, -Z, W); }
	double SizeSquared() const { return X * X + Y * Y + Z * Z + W * W; }
	bool IsNormalized() const { return std::fabs(1.0 - SizeSquared()) < 1.e-4; }
	FGTQuat GetNormalized() const
	{
		const double SizeSq = SizeSquared();
		if (SizeSq < 1.e-24) { return Identity(); }
		const double Inv = 1.0 / std::sqrt(SizeSq);
		return FGTQuat(X * Inv, Y * Inv, Z * Inv, W * Inv);
	}
	void Normalize() { *this = GetNormalized(); }

	FGTVec3 RotateVector(const FGTVec3& V) const
	{
		const FGTVec3 Q(X, Y, Z);
		const FGTVec3 T = Q.Cross(V) * 2.0;
		return V + T * W + Q.Cross(T);
	}
	FGTVec3 UnrotateVector(const FGTVec3& V) const { return Inverse().RotateVector(V); }
	FGTVec3 GetForwardVector() const { return RotateVector(FGTVec3(1.0, 0.0, 0.0)); }
	/** Body Y. Note the frame is right-handed with Z up, so with X forward this axis points to the LEFT of the nose. */
	FGTVec3 GetSideVector() const { return RotateVector(FGTVec3(0.0, 1.0, 0.0)); }
	FGTVec3 GetUpVector() const { return RotateVector(FGTVec3(0.0, 0.0, 1.0)); }

	/** Quaternion whose rotation maps the unit axes X, Y, Z to the given orthonormal columns. */
	static FGTQuat FromAxes(const FGTVec3& AxisX, const FGTVec3& AxisY, const FGTVec3& AxisZ)
	{
		const double M00 = AxisX.X, M01 = AxisY.X, M02 = AxisZ.X;
		const double M10 = AxisX.Y, M11 = AxisY.Y, M12 = AxisZ.Y;
		const double M20 = AxisX.Z, M21 = AxisY.Z, M22 = AxisZ.Z;
		const double Trace = M00 + M11 + M22;
		FGTQuat Q;
		if (Trace > 0.0)
		{
			const double S = std::sqrt(Trace + 1.0) * 2.0;
			Q = FGTQuat((M21 - M12) / S, (M02 - M20) / S, (M10 - M01) / S, 0.25 * S);
		}
		else if (M00 > M11 && M00 > M22)
		{
			const double S = std::sqrt(1.0 + M00 - M11 - M22) * 2.0;
			Q = FGTQuat(0.25 * S, (M01 + M10) / S, (M02 + M20) / S, (M21 - M12) / S);
		}
		else if (M11 > M22)
		{
			const double S = std::sqrt(1.0 + M11 - M00 - M22) * 2.0;
			Q = FGTQuat((M01 + M10) / S, 0.25 * S, (M12 + M21) / S, (M02 - M20) / S);
		}
		else
		{
			const double S = std::sqrt(1.0 + M22 - M00 - M11) * 2.0;
			Q = FGTQuat((M02 + M20) / S, (M12 + M21) / S, 0.25 * S, (M10 - M01) / S);
		}
		return Q.GetNormalized();
	}

	/** X axis exact; Z is re-orthogonalised. Same construction as Unreal's FRotationMatrix::MakeFromXZ. */
	static FGTQuat MakeFromXZ(const FGTVec3& XAxis, const FGTVec3& ZAxis)
	{
		const FGTVec3 NewX = XAxis.GetSafeNormal(1.e-8, FGTVec3(1.0, 0.0, 0.0));
		FGTVec3 Norm = ZAxis.GetSafeNormal(1.e-8, FGTVec3(0.0, 0.0, 1.0));
		if (std::fabs(NewX.Dot(Norm)) > 0.9999)
		{
			Norm = std::fabs(NewX.Z) < 0.9 ? FGTVec3(0.0, 0.0, 1.0) : FGTVec3(1.0, 0.0, 0.0);
		}
		const FGTVec3 NewY = Norm.Cross(NewX).GetSafeNormal(1.e-8, FGTVec3(0.0, 1.0, 0.0));
		const FGTVec3 NewZ = NewX.Cross(NewY);
		return FromAxes(NewX, NewY, NewZ);
	}

	/** Z axis exact; X is re-orthogonalised. Same construction as Unreal's FRotationMatrix::MakeFromZX. */
	static FGTQuat MakeFromZX(const FGTVec3& ZAxis, const FGTVec3& XAxis)
	{
		const FGTVec3 NewZ = ZAxis.GetSafeNormal(1.e-8, FGTVec3(0.0, 0.0, 1.0));
		FGTVec3 Norm = XAxis.GetSafeNormal(1.e-8, FGTVec3(1.0, 0.0, 0.0));
		if (std::fabs(NewZ.Dot(Norm)) > 0.9999)
		{
			Norm = std::fabs(NewZ.X) < 0.9 ? FGTVec3(1.0, 0.0, 0.0) : FGTVec3(0.0, 1.0, 0.0);
		}
		const FGTVec3 NewY = NewZ.Cross(Norm).GetSafeNormal(1.e-8, FGTVec3(0.0, 1.0, 0.0));
		const FGTVec3 NewX = NewY.Cross(NewZ);
		return FromAxes(NewX, NewY, NewZ);
	}

	/** Shortest-arc spherical interpolation. */
	static FGTQuat Slerp(const FGTQuat& A, const FGTQuat& B, double T)
	{
		double Cos = A.X * B.X + A.Y * B.Y + A.Z * B.Z + A.W * B.W;
		FGTQuat End = B;
		if (Cos < 0.0) { Cos = -Cos; End = B * -1.0; }
		double ScaleA = 1.0 - T;
		double ScaleB = T;
		if (Cos < 0.9999)
		{
			const double Angle = std::acos(Cos);
			const double InvSin = 1.0 / std::sin(Angle);
			ScaleA = std::sin((1.0 - T) * Angle) * InvSin;
			ScaleB = std::sin(T * Angle) * InvSin;
		}
		return FGTQuat(A.X * ScaleA + End.X * ScaleB, A.Y * ScaleA + End.Y * ScaleB,
			A.Z * ScaleA + End.Z * ScaleB, A.W * ScaleA + End.W * ScaleB).GetNormalized();
	}
};
