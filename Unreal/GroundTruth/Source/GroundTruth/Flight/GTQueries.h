#pragma once

#include <cstddef>
#include <vector>

#include "Flight/GTMath.h"

/**
 * Terrain queries the flight core depends on. Tests implement them with synthetic grids; the editor implements them with
 * Cesium traces (ground) and the baked radar-floor raster (floor). All positions are local metres (X east, Y north) and
 * heights are ABSOLUTE elevation on one datum, the datum of the floor raster. Both return false where they have no data;
 * the core never invents a value there.
 *
 * Ground height drives collision and above-ground-level only. Google Photorealistic 3D Tiles geometry must never feed
 * either interface (the plan's Google policy): the ground comes from Cesium World Terrain or the offline raster.
 */
class IGTGroundQuery
{
public:
	virtual ~IGTGroundQuery() = default;
	virtual bool GetGroundHeightM(double EastM, double NorthM, double& OutHeightM) const = 0;
};

/** The synthetic radar floor: the absolute height at or below which a point is hidden from the radar. Illustrative. */
class IGTFloorQuery
{
public:
	virtual ~IGTFloorQuery() = default;
	virtual bool GetFloorHeightM(double EastM, double NorthM, double& OutHeightM) const = 0;
};

/** Regular height raster with bilinear sampling; the container for synthetic grids and for baked floor rasters. */
struct FGTHeightGrid
{
	double OriginEastM = 0.0;   // east of column 0
	double OriginNorthM = 0.0;  // north of row 0
	double CellSizeM = 1.0;
	int Columns = 0;
	int Rows = 0;
	std::vector<float> Heights;  // row-major, Heights[Row * Columns + Column], row 0 at OriginNorthM

	bool IsValid() const { return Columns >= 2 && Rows >= 2 && CellSizeM > 0.0 && Heights.size() == static_cast<size_t>(Columns) * static_cast<size_t>(Rows); }
	float At(int Column, int Row) const { return Heights[static_cast<size_t>(Row) * static_cast<size_t>(Columns) + static_cast<size_t>(Column)]; }

	bool Sample(double EastM, double NorthM, double& OutHeightM) const
	{
		if (!IsValid()) { return false; }
		const double U = (EastM - OriginEastM) / CellSizeM;
		const double V = (NorthM - OriginNorthM) / CellSizeM;
		if (!(U >= 0.0 && V >= 0.0 && U <= Columns - 1 && V <= Rows - 1)) { return false; }
		int C0 = static_cast<int>(U);
		int R0 = static_cast<int>(V);
		if (C0 >= Columns - 1) { C0 = Columns - 2; }
		if (R0 >= Rows - 1) { R0 = Rows - 2; }
		const double FU = U - C0;
		const double FV = V - R0;
		const double H00 = At(C0, R0), H10 = At(C0 + 1, R0), H01 = At(C0, R0 + 1), H11 = At(C0 + 1, R0 + 1);
		OutHeightM = (H00 * (1.0 - FU) + H10 * FU) * (1.0 - FV) + (H01 * (1.0 - FU) + H11 * FU) * FV;
		return true;
	}
};

class FGTGridGroundQuery final : public IGTGroundQuery
{
public:
	explicit FGTGridGroundQuery(const FGTHeightGrid* InGrid) : Grid(InGrid) {}
	bool GetGroundHeightM(double EastM, double NorthM, double& OutHeightM) const override { return Grid && Grid->Sample(EastM, NorthM, OutHeightM); }
private:
	const FGTHeightGrid* Grid;
};

class FGTGridFloorQuery final : public IGTFloorQuery
{
public:
	explicit FGTGridFloorQuery(const FGTHeightGrid* InGrid) : Grid(InGrid) {}
	bool GetFloorHeightM(double EastM, double NorthM, double& OutHeightM) const override { return Grid && Grid->Sample(EastM, NorthM, OutHeightM); }
private:
	const FGTHeightGrid* Grid;
};
