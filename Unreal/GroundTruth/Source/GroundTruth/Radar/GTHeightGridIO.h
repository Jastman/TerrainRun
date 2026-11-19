#pragma once

// Reader for the FOBHGT1 raster (the radar floor and ground rasters baked by Tools/radar_floor, format in
// Docs/GroundTruth/RADAR_FLOOR.md section 3) and conversion to the flight core's local ENU raster FGTHeightGrid.
//
// Plain C++: no Unreal types and no file IO, so tests build without the editor. The editor loads the file bytes with
// FFileHelper and hands them to GTParseFobHgt1; the tests read the bytes with std::ifstream.
//
// WRITTEN BY WS5 (gt-flow) as a one-off carve-out from WS3's Radar/ folder.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "Flight/GTQueries.h"

/**
 * A FOBHGT1 raster as stored: lon/lat registered, 48-byte little-endian header then float32 samples. Row 0 is the NORTH
 * edge and column 0 the WEST edge; samples sit on the nodes (column c at West + c * (East - West) / (Columns - 1)).
 * Heights are metres on the datum of the source terrain: WGS84 ELLIPSOIDAL for Cesium World Terrain and the synthetic
 * missions, which is the datum the flight core uses for its absolute Z.
 */
struct FGTGeoGrid
{
	int Columns = 0;
	int Rows = 0;
	double WestDeg = 0.0;
	double SouthDeg = 0.0;
	double EastDeg = 0.0;
	double NorthDeg = 0.0;
	std::vector<float> Heights;  // row-major, Heights[Row * Columns + Column], row 0 = north

	bool IsValid() const { return Columns >= 2 && Rows >= 2 && Heights.size() == static_cast<size_t>(Columns) * static_cast<size_t>(Rows); }
	float At(int Column, int Row) const { return Heights[static_cast<size_t>(Row) * static_cast<size_t>(Columns) + static_cast<size_t>(Column)]; }
	/** Bilinear sample at lon/lat, the same arithmetic as FFOBHeightGrid::Sample. False outside the bounds. */
	bool Sample(double LonDeg, double LatDeg, double& OutHeightM) const;
};

/** Parses the bytes of a FOBHGT1 file. Strict: magic, dimensions 2 to 16384, finite bounds inside the world, exact file
 *  size, and every sample finite. On failure Out is left empty and Error says why. */
bool GTParseFobHgt1(const void* Data, size_t SizeBytes, FGTGeoGrid& Out, std::string& Error);

/**
 * East-North-Up tangent frame at a geodetic origin (WGS84). Matches the generator's `EnuFrame` (Tools/radar_floor/rfloor/
 * geo.py) and Cesium's eastNorthUpToFixedFrame orientation. This is the frame of the radar-floor header's `mesh_origin`
 * and therefore the flight core's local frame: X east, Y north, metres.
 *
 * Core convention (see FLIGHT.md): the core's (East, North) are TANGENT-PLANE metres at the origin and its Z is the
 * ABSOLUTE ellipsoidal height. A point d metres out in the tangent plane at ellipsoidal height Z has tangent-frame "up"
 * u = Z - OriginHeight - d^2 / (2 R), because the earth falls away under the plane. CoreToLlh applies that.
 */
class FGTEnuFrame
{
public:
	FGTEnuFrame() { SetOrigin(0.0, 0.0, 0.0); }
	FGTEnuFrame(double LatDeg, double LonDeg, double HeightM, double MeanRadiusM = 6371000.0) { SetOrigin(LatDeg, LonDeg, HeightM, MeanRadiusM); }
	void SetOrigin(double LatDeg, double LonDeg, double HeightM, double MeanRadiusM = 6371000.0);

	double GetLatDeg() const { return LatDegrees; }
	double GetLonDeg() const { return LonDegrees; }
	double GetHeightM() const { return OriginHeightM; }
	double GetMeanRadiusM() const { return MeanRadius; }

	/** Geodetic (degrees, ellipsoidal metres) to ENU metres in this frame. */
	void LlhToEnu(double LatDeg, double LonDeg, double HeightM, double& OutEastM, double& OutNorthM, double& OutUpM) const;
	/** ENU metres in this frame to geodetic. */
	void EnuToLlh(double EastM, double NorthM, double UpM, double& OutLatDeg, double& OutLonDeg, double& OutHeightM) const;
	/** Core position (tangent-plane East, North and ABSOLUTE height Z) to lat and lon. The height is Z itself. */
	void CoreToLatLon(double EastM, double NorthM, double AbsoluteHeightM, double& OutLatDeg, double& OutLonDeg) const;
	/** Lat, lon and ellipsoidal height to the core's convention (East, North tangent-plane metres; Z = the height). */
	void LlhToCore(double LatDeg, double LonDeg, double HeightM, double& OutEastM, double& OutNorthM) const;
	/** Metres per degree of longitude and latitude at the origin. */
	void MetresPerDegree(double& OutPerDegLonM, double& OutPerDegLatM) const;

private:
	double LatDegrees = 0.0;
	double LonDegrees = 0.0;
	double OriginHeightM = 0.0;
	double MeanRadius = 6371000.0;
	double OriginEcef[3] = {0.0, 0.0, 0.0};
	double EastAxis[3] = {0.0, 0.0, 0.0};
	double NorthAxis[3] = {0.0, 0.0, 0.0};
	double UpAxis[3] = {0.0, 0.0, 0.0};
};

/** Where the nodes of an ENU raster built from a lon/lat grid fall: a regular grid, row 0 at OriginNorthM, rows going NORTH
 *  (the same orientation as FGTHeightGrid). */
struct FGTEnuLayout
{
	double OriginEastM = 0.0;
	double OriginNorthM = 0.0;
	double CellSizeM = 0.0;
	int Columns = 0;
	int Rows = 0;
};

/**
 * Chooses an ENU layout that lies inside the lon/lat grid (the largest axis-aligned rectangle in the frame that the tilted
 * lon/lat rectangle contains, inset by 1 m). CellSizeM <= 0 picks the mean of the source's east and north cell sizes. Floor
 * and ground rasters of one mission share a header, so they get an identical layout.
 */
bool GTComputeEnuLayout(const FGTGeoGrid& Geo, const FGTEnuFrame& Frame, double CellSizeM, FGTEnuLayout& Out, std::string& Error);

/**
 * Resamples the lon/lat raster onto the ENU layout. Each node is placed with the generator's own two-pass rule: find the
 * lon/lat of the node in the tangent frame, sample the raster there, then repeat at the height the node really has (the
 * earth falls away by d^2/2R and the terrain stands above the origin), so the node's ENU position is the true 3-D one.
 * Source bilinear sampling, so the result reproduces the raster to its own accuracy. Fails (and says where) if a node
 * falls outside the source by more than a few metres.
 *
 * PositionGrid (optional, the GROUND raster when resampling the floor): the raster whose height decides where each node
 * really is. With it, floor and ground are sampled at identical lon/lat, so floor >= ground survives the resampling.
 */
bool GTResampleGeoGridToEnu(const FGTGeoGrid& Geo, const FGTEnuFrame& Frame, const FGTEnuLayout& Layout, FGTHeightGrid& Out, std::string& Error,
	const FGTGeoGrid* PositionGrid = nullptr);

/** Parse bytes and resample in one call (auto layout unless Layout is given): bytes of one FOBHGT1 file to an FGTHeightGrid. */
bool GTBuildHeightGridFromFobHgt1(const void* Data, size_t SizeBytes, const FGTEnuFrame& Frame, const FGTEnuLayout* Layout, FGTHeightGrid& Out, std::string& Error);

/**
 * Both rasters of one mission in one call: the layout comes from the ground raster, and the floor is positioned by the
 * ground (see PositionGrid), so floor >= ground holds everywhere on the result and both grids have the same layout.
 */
bool GTBuildFloorAndGroundGrids(const void* FloorData, size_t FloorBytes, const void* GroundData, size_t GroundBytes, const FGTEnuFrame& Frame,
	FGTHeightGrid& OutFloor, FGTHeightGrid& OutGround, std::string& Error);
