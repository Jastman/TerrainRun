#pragma once

// Ground Truth UI: plain-C++ Web Mercator and Bing quadkey maths for the runtime Bing Maps basemap (UI/GTUIBingBasemap). No Unreal, so
// it is unit tested in Source/GroundTruth/UI/PlainTests. Bing tiles are 256 px, level L has 2^L x 2^L tiles, quadkey digit i is
// (x bit) + 2 * (y bit) from the most significant bit down.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace GTBing
{
	constexpr int kTilePx = 256;
	constexpr double kMaxLat = 85.05112878;
	constexpr double kEarthCircumferenceM = 40075016.686;

	inline double Clamp(double V, double Lo, double Hi) { return V < Lo ? Lo : (V > Hi ? Hi : V); }

	/** World pixel X of a longitude at a level (0 at -180, 256 * 2^L at +180). */
	inline double PixelX(double LonDeg, int Level)
	{
		return (Clamp(LonDeg, -180.0, 180.0) + 180.0) / 360.0 * kTilePx * std::ldexp(1.0, Level);
	}

	/** World pixel Y of a latitude at a level (0 at the north limit, growing south). */
	inline double PixelY(double LatDeg, int Level)
	{
		const double Lat = Clamp(LatDeg, -kMaxLat, kMaxLat);
		const double S = std::sin(Lat * 3.14159265358979323846 / 180.0);
		const double Y = 0.5 - std::log((1.0 + S) / (1.0 - S)) / (4.0 * 3.14159265358979323846);
		return Y * kTilePx * std::ldexp(1.0, Level);
	}

	/** Ground metres per pixel at a latitude and level. */
	inline double MetresPerPixel(double LatDeg, int Level)
	{
		return std::cos(Clamp(LatDeg, -kMaxLat, kMaxLat) * 3.14159265358979323846 / 180.0) * kEarthCircumferenceM / (kTilePx * std::ldexp(1.0, Level));
	}

	/** The quadkey of tile (X, Y) at a level; "" at level 0. */
	inline std::string QuadKey(int TileX, int TileY, int Level)
	{
		std::string Key;
		for (int I = Level; I > 0; --I)
		{
			const int Mask = 1 << (I - 1);
			char Digit = '0';
			if ((TileX & Mask) != 0) { Digit = static_cast<char>(Digit + 1); }
			if ((TileY & Mask) != 0) { Digit = static_cast<char>(Digit + 2); }
			Key.push_back(Digit);
		}
		return Key;
	}

	/** Tiles needed to cover a pixel rectangle. */
	struct FTileRange
	{
		int MinX = 0, MaxX = 0, MinY = 0, MaxY = 0;
		int Count() const { return (MaxX - MinX + 1) * (MaxY - MinY + 1); }
	};

	/** The tile range covering lon/lat bounds (inclusive) at a level. */
	inline FTileRange TilesCovering(double MinLonDeg, double MaxLonDeg, double MinLatDeg, double MaxLatDeg, int Level)
	{
		const int Last = (1 << Level) - 1;
		FTileRange R;
		R.MinX = std::clamp(static_cast<int>(std::floor(PixelX(MinLonDeg, Level) / kTilePx)), 0, Last);
		R.MaxX = std::clamp(static_cast<int>(std::floor(PixelX(MaxLonDeg, Level) / kTilePx)), 0, Last);
		R.MinY = std::clamp(static_cast<int>(std::floor(PixelY(MaxLatDeg, Level) / kTilePx)), 0, Last);
		R.MaxY = std::clamp(static_cast<int>(std::floor(PixelY(MinLatDeg, Level) / kTilePx)), 0, Last);
		return R;
	}

	/**
	 * The level to fetch: the finest one whose ground resolution is no better than the output's (a tile pixel per output pixel at most,
	 * so no needless download), within [MinLevel, MaxLevel] and coarsened until the tile count is within MaxTiles.
	 * OutputMetresPerPixel: extent metres over the output texture's pixels.
	 */
	inline int ChooseLevel(double CentreLatDeg, double OutputMetresPerPixel, double MinLonDeg, double MaxLonDeg, double MinLatDeg, double MaxLatDeg,
		int MinLevel, int MaxLevel, int MaxTiles)
	{
		int Level = MaxLevel;
		while (Level > MinLevel && MetresPerPixel(CentreLatDeg, Level) < OutputMetresPerPixel * 0.7) { --Level; }
		while (Level > MinLevel && TilesCovering(MinLonDeg, MaxLonDeg, MinLatDeg, MaxLatDeg, Level).Count() > MaxTiles) { --Level; }
		return Level;
	}
}
