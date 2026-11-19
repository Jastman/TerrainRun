#include "Radar/GTHeightGridIO.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

namespace
{
	// Names carry a GTHG prefix: in a unity build every .cpp of the module shares one translation unit.
	constexpr size_t GTHGHeaderBytes = 48;
	constexpr uint32_t GTHGMaxDimension = 16384;
	constexpr uint8_t GTHGMagic[8] = {'F', 'O', 'B', 'H', 'G', 'T', '1', 0};
	constexpr double GTHGWgs84A = 6378137.0;
	constexpr double GTHGWgs84F = 1.0 / 298.257223563;
	constexpr double GTHGWgs84E2 = GTHGWgs84F * (2.0 - GTHGWgs84F);
	constexpr double GTHGPi = 3.14159265358979323846;
	/** Insets and clamp tolerance for ENU nodes near the edge of the lon/lat raster, metres. */
	constexpr double GTHGLayoutInsetM = 1.0;
	constexpr double GTHGEdgeToleranceM = 3.0;
	constexpr double GTHGMaxCells = 64.0 * 1024.0 * 1024.0;

	uint32_t GTHGReadU32(const uint8_t* Bytes)
	{
		return static_cast<uint32_t>(Bytes[0]) | (static_cast<uint32_t>(Bytes[1]) << 8) | (static_cast<uint32_t>(Bytes[2]) << 16) | (static_cast<uint32_t>(Bytes[3]) << 24);
	}

	uint64_t GTHGReadU64(const uint8_t* Bytes)
	{
		return static_cast<uint64_t>(GTHGReadU32(Bytes)) | (static_cast<uint64_t>(GTHGReadU32(Bytes + 4)) << 32);
	}

	double GTHGReadDouble(const uint8_t* Bytes)
	{
		const uint64_t Bits = GTHGReadU64(Bytes);
		double Result = 0.0;
		std::memcpy(&Result, &Bits, sizeof(Result));
		return Result;
	}

	float GTHGReadFloat(const uint8_t* Bytes)
	{
		const uint32_t Bits = GTHGReadU32(Bytes);
		float Result = 0.0f;
		std::memcpy(&Result, &Bits, sizeof(Result));
		return Result;
	}

	double GTHGRadians(double Degrees) { return Degrees * (GTHGPi / 180.0); }
	double GTHGDegrees(double Radians) { return Radians * (180.0 / GTHGPi); }

	void GTHGLlhToEcef(double LatDeg, double LonDeg, double HeightM, double Out[3])
	{
		const double Lat = GTHGRadians(LatDeg);
		const double Lon = GTHGRadians(LonDeg);
		const double SinLat = std::sin(Lat);
		const double N = GTHGWgs84A / std::sqrt(1.0 - GTHGWgs84E2 * SinLat * SinLat);
		Out[0] = (N + HeightM) * std::cos(Lat) * std::cos(Lon);
		Out[1] = (N + HeightM) * std::cos(Lat) * std::sin(Lon);
		Out[2] = (N * (1.0 - GTHGWgs84E2) + HeightM) * SinLat;
	}

	void GTHGEcefToLlh(const double P[3], double& OutLatDeg, double& OutLonDeg, double& OutHeightM)
	{
		const double Lon = std::atan2(P[1], P[0]);
		const double R = std::hypot(P[0], P[1]);
		double Lat = std::atan2(P[2], R * (1.0 - GTHGWgs84E2));
		for (int Pass = 0; Pass < 6; ++Pass)
		{
			const double SinLat = std::sin(Lat);
			const double N = GTHGWgs84A / std::sqrt(1.0 - GTHGWgs84E2 * SinLat * SinLat);
			const double H = R / std::cos(Lat) - N;
			Lat = std::atan2(P[2], R * (1.0 - GTHGWgs84E2 * N / (N + H)));
		}
		const double SinLat = std::sin(Lat);
		const double CosLat = std::cos(Lat);
		const double N = GTHGWgs84A / std::sqrt(1.0 - GTHGWgs84E2 * SinLat * SinLat);
		OutLatDeg = GTHGDegrees(Lat);
		OutLonDeg = GTHGDegrees(Lon);
		OutHeightM = std::fabs(CosLat) > 1.0e-9 ? R / CosLat - N : std::fabs(P[2]) / std::fabs(SinLat) - N * (1.0 - GTHGWgs84E2);
	}

	/** Sample the lon/lat raster, tolerating a point that lies a few metres outside an edge (clamped to the edge). */
	bool GTHGSampleGeoClamped(const FGTGeoGrid& Geo, double LonDeg, double LatDeg, double ToleranceLonDeg, double ToleranceLatDeg, double& OutM)
	{
		if (LonDeg < Geo.WestDeg - ToleranceLonDeg || LonDeg > Geo.EastDeg + ToleranceLonDeg || LatDeg < Geo.SouthDeg - ToleranceLatDeg || LatDeg > Geo.NorthDeg + ToleranceLatDeg)
		{
			return false;
		}
		if (LonDeg < Geo.WestDeg) { LonDeg = Geo.WestDeg; }
		if (LonDeg > Geo.EastDeg) { LonDeg = Geo.EastDeg; }
		if (LatDeg < Geo.SouthDeg) { LatDeg = Geo.SouthDeg; }
		if (LatDeg > Geo.NorthDeg) { LatDeg = Geo.NorthDeg; }
		return Geo.Sample(LonDeg, LatDeg, OutM);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// FGTGeoGrid
// ---------------------------------------------------------------------------------------------------------------------

bool FGTGeoGrid::Sample(double LonDeg, double LatDeg, double& OutHeightM) const
{
	if (!IsValid() || !std::isfinite(LonDeg) || !std::isfinite(LatDeg) || LonDeg < WestDeg || LonDeg > EastDeg || LatDeg < SouthDeg || LatDeg > NorthDeg)
	{
		return false;
	}
	const double X = (LonDeg - WestDeg) / (EastDeg - WestDeg) * (Columns - 1);
	const double Y = (NorthDeg - LatDeg) / (NorthDeg - SouthDeg) * (Rows - 1);
	int X0 = static_cast<int>(std::floor(X));
	int Y0 = static_cast<int>(std::floor(Y));
	if (X0 > Columns - 1) { X0 = Columns - 1; }
	if (Y0 > Rows - 1) { Y0 = Rows - 1; }
	if (X0 < 0) { X0 = 0; }
	if (Y0 < 0) { Y0 = 0; }
	const int X1 = X0 + 1 < Columns - 1 ? X0 + 1 : Columns - 1;
	const int Y1 = Y0 + 1 < Rows - 1 ? Y0 + 1 : Rows - 1;
	const double TX = X - X0;
	const double TY = Y - Y0;
	const double H00 = At(X0, Y0), H10 = At(X1, Y0), H01 = At(X0, Y1), H11 = At(X1, Y1);
	OutHeightM = (H00 * (1.0 - TX) + H10 * TX) * (1.0 - TY) + (H01 * (1.0 - TX) + H11 * TX) * TY;
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Parser
// ---------------------------------------------------------------------------------------------------------------------

bool GTParseFobHgt1(const void* Data, size_t SizeBytes, FGTGeoGrid& Out, std::string& Error)
{
	Out = FGTGeoGrid();
	Error.clear();
	const uint8_t* Bytes = static_cast<const uint8_t*>(Data);
	if (!Bytes || SizeBytes < GTHGHeaderBytes || std::memcmp(Bytes, GTHGMagic, sizeof(GTHGMagic)) != 0)
	{
		Error = "not a FOBHGT1 file (missing or wrong magic, or shorter than the 48-byte header)";
		return false;
	}
	const uint32_t Columns = GTHGReadU32(Bytes + 8);
	const uint32_t Rows = GTHGReadU32(Bytes + 12);
	if (Columns < 2 || Rows < 2 || Columns > GTHGMaxDimension || Rows > GTHGMaxDimension)
	{
		Error = "FOBHGT1 dimensions out of range (2 to 16384)";
		return false;
	}
	const double West = GTHGReadDouble(Bytes + 16);
	const double South = GTHGReadDouble(Bytes + 24);
	const double East = GTHGReadDouble(Bytes + 32);
	const double North = GTHGReadDouble(Bytes + 40);
	if (!std::isfinite(West) || !std::isfinite(South) || !std::isfinite(East) || !std::isfinite(North) || West >= East || South >= North ||
		West < -180.0 || East > 180.0 || South < -90.0 || North > 90.0)
	{
		Error = "FOBHGT1 bounds invalid (not finite, not west < east and south < north, or outside the world)";
		return false;
	}
	const uint64_t SampleCount = static_cast<uint64_t>(Columns) * static_cast<uint64_t>(Rows);
	const uint64_t ExpectedBytes = GTHGHeaderBytes + SampleCount * sizeof(float);
	if (ExpectedBytes != static_cast<uint64_t>(SizeBytes))
	{
		Error = "FOBHGT1 file size does not match its header (truncated or has trailing bytes)";
		return false;
	}
	FGTGeoGrid Result;
	Result.Columns = static_cast<int>(Columns);
	Result.Rows = static_cast<int>(Rows);
	Result.WestDeg = West;
	Result.SouthDeg = South;
	Result.EastDeg = East;
	Result.NorthDeg = North;
	Result.Heights.resize(static_cast<size_t>(SampleCount));
	const uint8_t* Samples = Bytes + GTHGHeaderBytes;
	for (size_t I = 0; I < static_cast<size_t>(SampleCount); ++I)
	{
		const float H = GTHGReadFloat(Samples + I * sizeof(float));
		if (!std::isfinite(H))
		{
			Error = "FOBHGT1 contains a non-finite sample";
			return false;
		}
		Result.Heights[I] = H;
	}
	Out = std::move(Result);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// ENU frame
// ---------------------------------------------------------------------------------------------------------------------

void FGTEnuFrame::SetOrigin(double LatDeg, double LonDeg, double HeightM, double MeanRadiusM)
{
	LatDegrees = LatDeg;
	LonDegrees = LonDeg;
	OriginHeightM = HeightM;
	MeanRadius = MeanRadiusM;
	const double La = GTHGRadians(LatDeg);
	const double Lo = GTHGRadians(LonDeg);
	EastAxis[0] = -std::sin(Lo);
	EastAxis[1] = std::cos(Lo);
	EastAxis[2] = 0.0;
	NorthAxis[0] = -std::sin(La) * std::cos(Lo);
	NorthAxis[1] = -std::sin(La) * std::sin(Lo);
	NorthAxis[2] = std::cos(La);
	UpAxis[0] = std::cos(La) * std::cos(Lo);
	UpAxis[1] = std::cos(La) * std::sin(Lo);
	UpAxis[2] = std::sin(La);
	GTHGLlhToEcef(LatDeg, LonDeg, HeightM, OriginEcef);
}

void FGTEnuFrame::LlhToEnu(double LatDeg, double LonDeg, double HeightM, double& OutEastM, double& OutNorthM, double& OutUpM) const
{
	double P[3];
	GTHGLlhToEcef(LatDeg, LonDeg, HeightM, P);
	const double D[3] = {P[0] - OriginEcef[0], P[1] - OriginEcef[1], P[2] - OriginEcef[2]};
	OutEastM = D[0] * EastAxis[0] + D[1] * EastAxis[1] + D[2] * EastAxis[2];
	OutNorthM = D[0] * NorthAxis[0] + D[1] * NorthAxis[1] + D[2] * NorthAxis[2];
	OutUpM = D[0] * UpAxis[0] + D[1] * UpAxis[1] + D[2] * UpAxis[2];
}

void FGTEnuFrame::EnuToLlh(double EastM, double NorthM, double UpM, double& OutLatDeg, double& OutLonDeg, double& OutHeightM) const
{
	double P[3];
	for (int I = 0; I < 3; ++I)
	{
		P[I] = OriginEcef[I] + EastM * EastAxis[I] + NorthM * NorthAxis[I] + UpM * UpAxis[I];
	}
	GTHGEcefToLlh(P, OutLatDeg, OutLonDeg, OutHeightM);
}

void FGTEnuFrame::CoreToLatLon(double EastM, double NorthM, double AbsoluteHeightM, double& OutLatDeg, double& OutLonDeg) const
{
	const double D2 = EastM * EastM + NorthM * NorthM;
	const double Up = AbsoluteHeightM - OriginHeightM - D2 / (2.0 * MeanRadius);
	double Height = 0.0;
	EnuToLlh(EastM, NorthM, Up, OutLatDeg, OutLonDeg, Height);
}

void FGTEnuFrame::LlhToCore(double LatDeg, double LonDeg, double HeightM, double& OutEastM, double& OutNorthM) const
{
	double Up = 0.0;
	LlhToEnu(LatDeg, LonDeg, HeightM, OutEastM, OutNorthM, Up);
}

void FGTEnuFrame::MetresPerDegree(double& OutPerDegLonM, double& OutPerDegLatM) const
{
	const double Lat = GTHGRadians(LatDegrees);
	const double S2 = std::sin(Lat) * std::sin(Lat);
	const double N = GTHGWgs84A / std::sqrt(1.0 - GTHGWgs84E2 * S2);
	const double M = GTHGWgs84A * (1.0 - GTHGWgs84E2) / std::pow(1.0 - GTHGWgs84E2 * S2, 1.5);
	OutPerDegLonM = GTHGRadians(1.0) * N * std::cos(Lat);
	OutPerDegLatM = GTHGRadians(1.0) * M;
}

// ---------------------------------------------------------------------------------------------------------------------
// Resampling to the core's ENU raster
// ---------------------------------------------------------------------------------------------------------------------

bool GTComputeEnuLayout(const FGTGeoGrid& Geo, const FGTEnuFrame& Frame, double CellSizeM, FGTEnuLayout& Out, std::string& Error)
{
	Out = FGTEnuLayout();
	Error.clear();
	if (!Geo.IsValid())
	{
		Error = "no source raster";
		return false;
	}
	double PerDegLon = 0.0, PerDegLat = 0.0;
	Frame.MetresPerDegree(PerDegLon, PerDegLat);
	if (!(CellSizeM > 0.0))
	{
		const double CellEast = (Geo.EastDeg - Geo.WestDeg) / (Geo.Columns - 1) * PerDegLon;
		const double CellNorth = (Geo.NorthDeg - Geo.SouthDeg) / (Geo.Rows - 1) * PerDegLat;
		CellSizeM = 0.5 * (CellEast + CellNorth);
	}
	if (!(CellSizeM > 0.0) || !std::isfinite(CellSizeM))
	{
		Error = "cell size is not positive";
		return false;
	}
	double ESW = 0, NSW = 0, ESE = 0, NSE = 0, ENW = 0, NNW = 0, ENE = 0, NNE = 0, Up = 0;
	const double H0 = Frame.GetHeightM();
	Frame.LlhToEnu(Geo.SouthDeg, Geo.WestDeg, H0, ESW, NSW, Up);
	Frame.LlhToEnu(Geo.SouthDeg, Geo.EastDeg, H0, ESE, NSE, Up);
	Frame.LlhToEnu(Geo.NorthDeg, Geo.WestDeg, H0, ENW, NNW, Up);
	Frame.LlhToEnu(Geo.NorthDeg, Geo.EastDeg, H0, ENE, NNE, Up);
	const double EMin = (ESW > ENW ? ESW : ENW) + GTHGLayoutInsetM;
	const double EMax = (ESE < ENE ? ESE : ENE) - GTHGLayoutInsetM;
	const double NMin = (NSW > NSE ? NSW : NSE) + GTHGLayoutInsetM;
	const double NMax = (NNW < NNE ? NNW : NNE) - GTHGLayoutInsetM;
	if (!(EMax > EMin) || !(NMax > NMin))
	{
		Error = "the source raster is too small to hold an ENU layout in this frame";
		return false;
	}
	const double ColumnsD = std::floor((EMax - EMin) / CellSizeM + 1.0e-9) + 1.0;
	const double RowsD = std::floor((NMax - NMin) / CellSizeM + 1.0e-9) + 1.0;
	if (ColumnsD < 2.0 || RowsD < 2.0 || ColumnsD * RowsD > GTHGMaxCells)
	{
		Error = "the ENU layout would have fewer than 2 or more than 67 million cells; pass a different cell size";
		return false;
	}
	Out.OriginEastM = EMin;
	Out.OriginNorthM = NMin;
	Out.CellSizeM = CellSizeM;
	Out.Columns = static_cast<int>(ColumnsD);
	Out.Rows = static_cast<int>(RowsD);
	return true;
}

bool GTResampleGeoGridToEnu(const FGTGeoGrid& Geo, const FGTEnuFrame& Frame, const FGTEnuLayout& Layout, FGTHeightGrid& Out, std::string& Error,
	const FGTGeoGrid* PositionGrid)
{
	Out = FGTHeightGrid();
	Error.clear();
	if (!Geo.IsValid() || Layout.Columns < 2 || Layout.Rows < 2 || !(Layout.CellSizeM > 0.0))
	{
		Error = "invalid source raster or layout";
		return false;
	}
	double PerDegLon = 0.0, PerDegLat = 0.0;
	Frame.MetresPerDegree(PerDegLon, PerDegLat);
	const double TolLon = GTHGEdgeToleranceM / PerDegLon;
	const double TolLat = GTHGEdgeToleranceM / PerDegLat;
	const double H0 = Frame.GetHeightM();
	const double R = Frame.GetMeanRadiusM();
	const FGTGeoGrid& Locator = PositionGrid ? *PositionGrid : Geo;
	if (!Locator.IsValid())
	{
		Error = "invalid position raster";
		return false;
	}

	FGTHeightGrid Result;
	Result.OriginEastM = Layout.OriginEastM;
	Result.OriginNorthM = Layout.OriginNorthM;
	Result.CellSizeM = Layout.CellSizeM;
	Result.Columns = Layout.Columns;
	Result.Rows = Layout.Rows;
	Result.Heights.resize(static_cast<size_t>(Layout.Columns) * static_cast<size_t>(Layout.Rows));
	for (int Row = 0; Row < Layout.Rows; ++Row)
	{
		const double North = Layout.OriginNorthM + Row * Layout.CellSizeM;
		for (int Column = 0; Column < Layout.Columns; ++Column)
		{
			const double East = Layout.OriginEastM + Column * Layout.CellSizeM;
			const double D2 = East * East + North * North;
			double Lat = 0.0, Lon = 0.0, Height = 0.0, Terrain = 0.0, Value = 0.0;
			// Pass 1: where the node is on the tangent plane (u = 0). Pass 2: where it is at the height the terrain really has.
			Frame.EnuToLlh(East, North, 0.0, Lat, Lon, Height);
			if (!GTHGSampleGeoClamped(Locator, Lon, Lat, TolLon, TolLat, Terrain))
			{
				char Text[200];
				std::snprintf(Text, sizeof(Text), "ENU node (%.1f, %.1f) m falls outside the source raster", East, North);
				Error = Text;
				return false;
			}
			const double Up = Terrain - H0 - D2 / (2.0 * R);
			Frame.EnuToLlh(East, North, Up, Lat, Lon, Height);
			if (!GTHGSampleGeoClamped(Geo, Lon, Lat, TolLon, TolLat, Value))
			{
				char Text[200];
				std::snprintf(Text, sizeof(Text), "ENU node (%.1f, %.1f) m falls outside the source raster", East, North);
				Error = Text;
				return false;
			}
			Result.Heights[static_cast<size_t>(Row) * static_cast<size_t>(Layout.Columns) + static_cast<size_t>(Column)] = static_cast<float>(Value);
		}
	}
	Out = std::move(Result);
	return true;
}

bool GTBuildHeightGridFromFobHgt1(const void* Data, size_t SizeBytes, const FGTEnuFrame& Frame, const FGTEnuLayout* Layout, FGTHeightGrid& Out, std::string& Error)
{
	FGTGeoGrid Geo;
	if (!GTParseFobHgt1(Data, SizeBytes, Geo, Error)) { return false; }
	FGTEnuLayout Local;
	if (Layout)
	{
		Local = *Layout;
	}
	else if (!GTComputeEnuLayout(Geo, Frame, 0.0, Local, Error))
	{
		return false;
	}
	return GTResampleGeoGridToEnu(Geo, Frame, Local, Out, Error);
}

bool GTBuildFloorAndGroundGrids(const void* FloorData, size_t FloorBytes, const void* GroundData, size_t GroundBytes, const FGTEnuFrame& Frame,
	FGTHeightGrid& OutFloor, FGTHeightGrid& OutGround, std::string& Error)
{
	OutFloor = FGTHeightGrid();
	OutGround = FGTHeightGrid();
	FGTGeoGrid Floor, Ground;
	if (!GTParseFobHgt1(GroundData, GroundBytes, Ground, Error)) { Error = "ground raster: " + Error; return false; }
	if (!GTParseFobHgt1(FloorData, FloorBytes, Floor, Error)) { Error = "floor raster: " + Error; return false; }
	FGTEnuLayout Layout;
	if (!GTComputeEnuLayout(Ground, Frame, 0.0, Layout, Error)) { return false; }
	FGTHeightGrid GroundGrid, FloorGrid;
	if (!GTResampleGeoGridToEnu(Ground, Frame, Layout, GroundGrid, Error)) { Error = "ground raster: " + Error; return false; }
	if (!GTResampleGeoGridToEnu(Floor, Frame, Layout, FloorGrid, Error, &Ground)) { Error = "floor raster: " + Error; return false; }
	OutGround = std::move(GroundGrid);
	OutFloor = std::move(FloorGrid);
	return true;
}
