#pragma once

// PLACEHOLDER relay target compound (WS5, gt-flow): a shed, a store, a generator and a mast with a dish, as plain data. It stands
// in for the authored compound (gt-drone, with a facilities tileset behind it) and carries the same kind of metadata (name,
// category, height, whether the radar sees it). Fictional: generic structures at a placeholder site, no real facility.
//
// Each structure's radar status comes from the SAME floor query as the flight: HiddenMarginM = floor - roof height at its position
// (positive = hidden, the sign of a structure's exposure_m in the plan). Colour: cyan hidden, red seen (Exposure lens).
// This colouring is done by project code, NOT by a Cesium style class, and the capability log records it as a placeholder.
//
// Over a Gaussian-splat target the structures come from an authored LAYOUT instead (FGTRelayLayout, loaded from
// Config/splat_targets.json): boxes, a cylinder and a pick structure fitted to what that scan shows, placed with the splat's own
// yaw, scale and vertical offset so the ghost volumes follow it. No layout, no change: the default compound above is used.
//
// Plain C++, header-only, tested without the editor. The Unreal actor (AGTRelayCompoundActor) draws these as basic shapes.

#include <cmath>
#include <string>
#include <vector>

#include "Flight/GTMath.h"
#include "Flight/GTQueries.h"
#include "Flow/GTFlowSnapshot.h"

/** Box: a cuboid. Mast: the part the Scan picks (drawn as a cuboid, carries the components). Round: an upright cylinder whose
 *  diameter is SizeXM (a dish, a tank, a bowl); SizeYM follows it. */
enum class EGTPartShape : uint8_t { Box, Mast, Round };

struct FGTRelayPart
{
	std::string Name;
	EGTStructureCategory Category = EGTStructureCategory::Shelter;
	EGTPartShape Shape = EGTPartShape::Box;
	/** Position of the part's footprint centre (local ENU metres). */
	double EastM = 0.0;
	double NorthM = 0.0;
	/** Ground height under it (absolute), 0 when unknown. */
	double GroundM = 0.0;
	bool bGroundKnown = false;
	/** Footprint (along the compound's x axis, then y) and height, metres. */
	double SizeXM = 1.0;
	double SizeYM = 1.0;
	double HeightM = 1.0;
	/** Radians clockwise from north: the part's x axis. */
	double HeadingRadians = 0.0;
	std::string Note;
	/** Where the radar floor is read for this part (local ENU metres) when it is not the part's own centre. A part that stands in a building's own
	 *  footprint has no meaningful floor there (the surface raster IS the roof), so a building target reads it on the street in front of the building. */
	bool bHasProbe = false;
	double ProbeEastM = 0.0;
	double ProbeNorthM = 0.0;
};

enum class EGTComponentShape : uint8_t { Box, Disc };

/** A component of the mast: metadata plus where its 3D shape sits, in the compound frame, relative to the mast's footprint centre. */
struct FGTRelayComponent
{
	FGTComponentInfo Info;
	EGTComponentShape Shape = EGTComponentShape::Box;
	/** Offsets right of the compound heading and along it, metres. */
	double SideM = 0.0;
	double AlongM = 0.0;
	/** Centre height above the ground under the mast, metres. */
	double UpM = 0.0;
	double SizeXM = 1.0;
	double SizeYM = 1.0;
	double SizeZM = 1.0;
	/** Tilt about the compound's x axis, degrees (a disc's axis leans toward the heading). */
	double PitchDegrees = 0.0;
};

struct FGTRelayCompound
{
	double CenterEastM = 0.0;
	double CenterNorthM = 0.0;
	double CenterGroundM = 0.0;
	std::vector<FGTRelayPart> Parts;
	/** Index of the part that the Scan picks (the mast), or -1. */
	int MastIndex = -1;
	/** The mast's components (placeholder metadata), in the order the scan highlights them. */
	std::vector<FGTRelayComponent> MastComponents;

	/** Scan camera knobs. A layout over a splat can ask for a wider, higher orbit so the camera clears the scan's own structures,
	 *  and for the orbit to centre on the pick when it sits off the compound centre. The defaults leave the shot as it was. */
	double ScanRadiusScale = 1.0;
	double ScanHeightAddM = 0.0;
	/** How far above the aim point the Acquire shot's eye must be (see GTShots::AcquireShot). A layout without its own value uses ScanHeightAddM, as before. */
	double AcquireEyeAddM = 0.0;
	/** Optional Acquire knobs (0 = the booth defaults): eye distance behind the aircraft, clearance stencil radius and margin of the Acquire eye. */
	double AcquireBackM = 0.0;
	double AcquireStencilM = 0.0;
	double AcquireMarginM = 0.0;
	/** Optional Recap orbit around the pick (RecapRadiusM > 0): radius, camera height and look height above the pick's base. */
	double RecapRadiusM = 0.0;
	double RecapHeightM = 0.0;
	double RecapLookM = 0.0;
	bool bFocusOnPick = false;

	/** Mast height including the dish on top, metres (above the ground under the mast). */
	double MastTopM() const { return MastIndex >= 0 ? Parts[static_cast<size_t>(MastIndex)].HeightM : 0.0; }

	/** Where the Scan orbits and looks: the compound centre, or the pick's footprint centre at its own base height. */
	FGTVec3 ScanFocus() const
	{
		if (bFocusOnPick && MastIndex >= 0)
		{
			const FGTRelayPart& M = Parts[static_cast<size_t>(MastIndex)];
			return FGTVec3(M.EastM, M.NorthM, M.GroundM);
		}
		return FGTVec3(CenterEastM, CenterNorthM, CenterGroundM);
	}
};

/** Builds the compound around the relay site. Offsets are in a frame rotated by HeadingRadians (clockwise from north), so the
 *  compound can be turned to sit along the route's end. Ground heights come from the ground query (rasters). */
inline FGTRelayCompound GTBuildRelayCompound(double CenterEastM, double CenterNorthM, double HeadingRadians, const IGTGroundQuery* Ground)
{
	FGTRelayCompound C;
	C.CenterEastM = CenterEastM;
	C.CenterNorthM = CenterNorthM;
	double G = 0.0;
	if (Ground && Ground->GetGroundHeightM(CenterEastM, CenterNorthM, G)) { C.CenterGroundM = G; }
	const double S = std::sin(HeadingRadians), K = std::cos(HeadingRadians);
	// Local (x right of the heading, y along it) to east and north.
	auto Place = [&](const char* Name, EGTStructureCategory Cat, EGTPartShape Shape, double LocalX, double LocalY, double SizeX, double SizeY, double Height, const char* Note)
	{
		FGTRelayPart P;
		P.Name = Name;
		P.Category = Cat;
		P.Shape = Shape;
		P.EastM = CenterEastM + LocalX * K + LocalY * S;
		P.NorthM = CenterNorthM - LocalX * S + LocalY * K;
		P.SizeXM = SizeX;
		P.SizeYM = SizeY;
		P.HeightM = Height;
		P.HeadingRadians = HeadingRadians;
		P.Note = Note;
		double PG = 0.0;
		P.bGroundKnown = Ground && Ground->GetGroundHeightM(P.EastM, P.NorthM, PG);
		P.GroundM = P.bGroundKnown ? PG : C.CenterGroundM;
		C.Parts.push_back(P);
	};
	Place("Equipment shed", EGTStructureCategory::Shelter, EGTPartShape::Box, -14.0, 6.0, 6.0, 4.0, 3.2, "Equipment shelter");
	Place("Supply store", EGTStructureCategory::Storage, EGTPartShape::Box, 10.0, 8.0, 8.0, 5.0, 3.6, "Stores");
	Place("Generator", EGTStructureCategory::Power, EGTPartShape::Box, 6.0, -10.0, 2.6, 1.6, 1.9, "Generator set");
	Place("Relay mast", EGTStructureCategory::Comms, EGTPartShape::Mast, -4.0, -8.0, 0.8, 0.8, 26.0, "Solar + battery");
	C.MastIndex = 3;
	// The mast's components (fictional placeholder specs). Offsets are in the compound frame from the mast's footprint centre.
	auto Component = [&](const char* Name, const char* Role, const char* Spec, EGTComponentShape Shape, double Side, double Along, double Up, double SX, double SY, double SZ, double Pitch)
	{
		FGTRelayComponent Piece;
		Piece.Info.Name = Name;
		Piece.Info.Role = Role;
		Piece.Info.Spec = Spec;
		Piece.Info.HeightM = Up;
		Piece.Shape = Shape;
		Piece.SideM = Side;
		Piece.AlongM = Along;
		Piece.UpM = Up;
		Piece.SizeXM = SX;
		Piece.SizeYM = SY;
		Piece.SizeZM = SZ;
		Piece.PitchDegrees = Pitch;
		C.MastComponents.push_back(Piece);
	};
	Component("Backhaul dish", "Link to the next relay", "3.2 m, 8 GHz", EGTComponentShape::Disc, 1.6, 0.0, 23.5, 3.2, 3.2, 0.35, -70.0);
	Component("Antenna array", "Local radio coverage", "3 sectors, 120 deg", EGTComponentShape::Box, -1.0, 0.0, 20.0, 1.4, 0.35, 3.0, 0.0);
	Component("Solar panel", "Charges the battery", "1.2 kW", EGTComponentShape::Box, 2.2, 1.0, 3.0, 3.6, 2.2, 0.12, 25.0);
	Component("Battery cabinet", "Night and cloud reserve", "14 kWh", EGTComponentShape::Box, -1.6, 0.8, 0.9, 1.6, 1.2, 1.8, 0.0);
	return C;
}

/** One structure of an authored layout, in the layout's own frame (the splat's source frame at scale 1): metres east and north of
 *  the anchor (the compound centre) and a base height above the anchor ground (negative = sunk below it). A part's heading is
 *  the compass heading of its y axis in degrees; its x axis points to the right of that. */
struct FGTRelayLayoutPart
{
	std::string Name;
	EGTStructureCategory Category = EGTStructureCategory::Shelter;
	EGTPartShape Shape = EGTPartShape::Box;
	double EastM = 0.0;
	double NorthM = 0.0;
	double BaseM = 0.0;
	double SizeXM = 1.0;
	double SizeYM = 1.0;
	double HeightM = 1.0;
	double HeadingDeg = 0.0;
	std::string Note;
	/** Optional: read the radar floor at this layout-frame offset instead of the part's centre (a building target reads it on the street). */
	bool bHasProbe = false;
	double ProbeEastM = 0.0;
	double ProbeNorthM = 0.0;
};

/** A component of the pick, in the layout frame: side and along are metres right of the pick's heading and along it, from its
 *  footprint centre; ZM is the component's CENTRE height above the anchor ground (not above the pick's base). */
struct FGTRelayLayoutComponent
{
	FGTComponentInfo Info;
	EGTComponentShape Shape = EGTComponentShape::Box;
	double SideM = 0.0;
	double AlongM = 0.0;
	double ZM = 0.0;
	double SizeXM = 1.0;
	double SizeYM = 1.0;
	double SizeZM = 1.0;
	double PitchDegrees = 0.0;
};

/** The structures of one splat target: what the scan shows, as shapes the Scan and Debrief can ghost over it. */
struct FGTRelayLayout
{
	std::string Name;
	std::vector<FGTRelayLayoutPart> Parts;
	/** In the order the scan highlights them (top to bottom reads best). */
	std::vector<FGTRelayLayoutComponent> Components;
	/** Scan orbit radius multiplier and extra camera height, for a scan whose structures fill the default orbit. */
	double ScanRadiusScale = 1.0;
	double ScanHeightAddM = 0.0;
	/** Optional separate lift for the Acquire eye (a skyscraper wants the scan orbit high but the Acquire eye near the street). Unset = ScanHeightAddM. */
	bool bHasAcquireEyeAdd = false;
	double AcquireEyeAddM = 0.0;
	/** Optional Acquire knobs for a tall target (0 = the booth defaults): eye distance behind the aircraft (0..600 m), clearance stencil radius (0..40 m) and margin (0..60 m) of the Acquire eye. */
	double AcquireBackM = 0.0;
	double AcquireStencilM = 0.0;
	double AcquireMarginM = 0.0;
	/** Optional Recap orbit around the pick (0 = the booth orbit around the relay): radius 0..2000 m, camera height -50..1000 m and look height -50..1000 m above the pick's base. */
	double RecapRadiusM = 0.0;
	double RecapHeightM = 0.0;
	double RecapLookM = 0.0;
	/** Optional: a component's height on the card ("Mounted at") is read from the LOWEST structure's base (the building's own ground), not from the pick's base. A building whose pick is an
	 *  upper part (the shaft above the plaza) would otherwise read its observatory at its height above that part. Placement is unchanged. */
	bool bComponentHeightFromGround = false;

	/** A layout is usable when it has parts, exactly one pick (Mast) part and sane sizes; Why says what is wrong otherwise. */
	bool IsValid(std::string* Why = nullptr) const
	{
		auto Fail = [Why](const char* Text)
		{
			if (Why) { *Why = Text; }
			return false;
		};
		if (Parts.empty()) { return Fail("no structures"); }
		int Picks = 0;
		for (const FGTRelayLayoutPart& P : Parts)
		{
			if (!GT::IsFinite(P.EastM) || !GT::IsFinite(P.NorthM) || !GT::IsFinite(P.BaseM) || !GT::IsFinite(P.HeadingDeg)) { return Fail("a structure has a non-finite position"); }
			if (!(P.SizeXM > 0.0) || !(P.SizeYM > 0.0) || !(P.HeightM > 0.0)) { return Fail("a structure has a zero or negative size"); }
			if (P.Shape == EGTPartShape::Mast) { ++Picks; }
		}
		if (Picks != 1) { return Fail("a layout needs exactly one mast (pick) structure"); }
		for (const FGTRelayLayoutComponent& C : Components)
		{
			if (!GT::IsFinite(C.SideM) || !GT::IsFinite(C.AlongM) || !GT::IsFinite(C.ZM) || !GT::IsFinite(C.PitchDegrees)) { return Fail("a component has a non-finite position"); }
			if (!(C.SizeXM > 0.0) || !(C.SizeYM > 0.0) || !(C.SizeZM > 0.0)) { return Fail("a component has a zero or negative size"); }
		}
		if (!(ScanRadiusScale >= 0.25) || !(ScanRadiusScale <= 8.0)) { return Fail("scan radius scale outside 0.25..8"); }
		if (!GT::IsFinite(ScanHeightAddM) || ScanHeightAddM < -50.0 || ScanHeightAddM > 400.0) { return Fail("scan height add outside -50..400 m"); }
		if (bHasAcquireEyeAdd && (!GT::IsFinite(AcquireEyeAddM) || AcquireEyeAddM < -50.0 || AcquireEyeAddM > 400.0)) { return Fail("acquire eye add outside -50..400 m"); }
		for (const FGTRelayLayoutPart& P : Parts)
		{
			if (P.bHasProbe && (!GT::IsFinite(P.ProbeEastM) || !GT::IsFinite(P.ProbeNorthM))) { return Fail("a structure has a non-finite floor probe"); }
		}
		if (!GT::IsFinite(AcquireBackM) || AcquireBackM < 0.0 || AcquireBackM > 600.0) { return Fail("acquire back outside 0..600 m"); }
		if (!GT::IsFinite(AcquireStencilM) || AcquireStencilM < 0.0 || AcquireStencilM > 40.0) { return Fail("acquire stencil outside 0..40 m"); }
		if (!GT::IsFinite(AcquireMarginM) || AcquireMarginM < 0.0 || AcquireMarginM > 60.0) { return Fail("acquire margin outside 0..60 m"); }
		if (!GT::IsFinite(RecapRadiusM) || RecapRadiusM < 0.0 || RecapRadiusM > 2000.0) { return Fail("recap radius outside 0..2000 m"); }
		if (!GT::IsFinite(RecapHeightM) || RecapHeightM < -50.0 || RecapHeightM > 1000.0) { return Fail("recap height outside -50..1000 m"); }
		if (!GT::IsFinite(RecapLookM) || RecapLookM < -50.0 || RecapLookM > 1000.0) { return Fail("recap look height outside -50..1000 m"); }
		return true;
	}
};

/** How a layout sits in the world: the splat's own placement, so the ghost volumes follow it. */
struct FGTLayoutPlacement
{
	/** Radians clockwise from north added to every heading and position (the splat's target heading minus its source heading). */
	double YawRadians = 0.0;
	/** The splat's uniform scale: lengths and heights are multiplied. */
	double Scale = 1.0;
	/** Metres added to the splat's height above the ground at the anchor. */
	double VerticalOffsetM = 0.0;
};

/** Builds the compound from a layout around the anchor (CenterEast/North, the compound centre). A part's ground is the anchor
 *  ground plus the vertical offset plus its base (scaled), so it stands where the splat's own structure stands. Offsets turn with
 *  the yaw like GTBuildRelayCompound's. The scan orbits the pick (bFocusOnPick) with the layout's scan knobs. An invalid layout
 *  yields an empty compound (no parts, MastIndex -1): check IsValid first. */
inline FGTRelayCompound GTBuildRelayCompoundFromLayout(const FGTRelayLayout& Layout, double CenterEastM, double CenterNorthM, const FGTLayoutPlacement& Place, const IGTGroundQuery* Ground)
{
	FGTRelayCompound C;
	C.CenterEastM = CenterEastM;
	C.CenterNorthM = CenterNorthM;
	double G = 0.0;
	if (Ground && Ground->GetGroundHeightM(CenterEastM, CenterNorthM, G)) { C.CenterGroundM = G; }
	if (!Layout.IsValid()) { return C; }
	const double Scale = Place.Scale > 0.0 ? Place.Scale : 1.0;
	const double S = std::sin(Place.YawRadians), K = std::cos(Place.YawRadians);
	double PickBaseM = 0.0;
	double LowestBaseM = Layout.Parts.front().BaseM;
	for (const FGTRelayLayoutPart& L : Layout.Parts)
	{
		LowestBaseM = L.BaseM < LowestBaseM ? L.BaseM : LowestBaseM;
		FGTRelayPart P;
		P.Name = L.Name;
		P.Category = L.Category;
		P.Shape = L.Shape;
		P.EastM = CenterEastM + (L.EastM * K + L.NorthM * S) * Scale;
		P.NorthM = CenterNorthM + (-L.EastM * S + L.NorthM * K) * Scale;
		P.GroundM = C.CenterGroundM + Place.VerticalOffsetM + L.BaseM * Scale;
		P.bGroundKnown = true;
		P.SizeXM = L.SizeXM * Scale;
		P.SizeYM = L.Shape == EGTPartShape::Round ? P.SizeXM : L.SizeYM * Scale;
		P.HeightM = L.HeightM * Scale;
		P.HeadingRadians = GT::DegToRad(L.HeadingDeg) + Place.YawRadians;
		P.Note = L.Note;
		if (L.bHasProbe)
		{
			P.bHasProbe = true;
			P.ProbeEastM = CenterEastM + (L.ProbeEastM * K + L.ProbeNorthM * S) * Scale;
			P.ProbeNorthM = CenterNorthM + (-L.ProbeEastM * S + L.ProbeNorthM * K) * Scale;
		}
		if (L.Shape == EGTPartShape::Mast)
		{
			C.MastIndex = static_cast<int>(C.Parts.size());
			PickBaseM = L.BaseM;
		}
		C.Parts.push_back(P);
	}
	for (const FGTRelayLayoutComponent& L : Layout.Components)
	{
		FGTRelayComponent Piece;
		Piece.Info = L.Info;
		Piece.Shape = L.Shape;
		Piece.SideM = L.SideM * Scale;
		Piece.AlongM = L.AlongM * Scale;
		// The actor stands a component at the pick's ground plus UpM, so UpM is measured from the pick's base.
		Piece.UpM = (L.ZM - PickBaseM) * Scale;
		// The card's "Mounted at": above the pick's base, or (bComponentHeightFromGround) above the building's own ground.
		Piece.Info.HeightM = Layout.bComponentHeightFromGround ? (L.ZM - LowestBaseM) * Scale : Piece.UpM;
		Piece.SizeXM = L.SizeXM * Scale;
		Piece.SizeYM = L.SizeYM * Scale;
		Piece.SizeZM = L.SizeZM * Scale;
		Piece.PitchDegrees = L.PitchDegrees;
		C.MastComponents.push_back(Piece);
	}
	C.ScanRadiusScale = Layout.ScanRadiusScale;
	C.ScanHeightAddM = Layout.ScanHeightAddM;
	C.AcquireEyeAddM = Layout.bHasAcquireEyeAdd ? Layout.AcquireEyeAddM : Layout.ScanHeightAddM;
	C.AcquireBackM = Layout.AcquireBackM;
	C.AcquireStencilM = Layout.AcquireStencilM;
	C.AcquireMarginM = Layout.AcquireMarginM;
	C.RecapRadiusM = Layout.RecapRadiusM;
	C.RecapHeightM = Layout.RecapHeightM;
	C.RecapLookM = Layout.RecapLookM;
	C.bFocusOnPick = true;
	return C;
}

/** Fills the metadata every consumer needs, from the floor query: HiddenMarginM = floor - roof (positive hidden). */
inline std::vector<FGTStructureInfo> GTClassifyRelayCompound(const FGTRelayCompound& Compound, const IGTFloorQuery* Floor)
{
	std::vector<FGTStructureInfo> Out;
	for (const FGTRelayPart& P : Compound.Parts)
	{
		FGTStructureInfo I;
		I.Name = P.Name;
		I.Category = P.Category;
		I.HeightM = P.HeightM;
		I.EastM = P.EastM;
		I.NorthM = P.NorthM;
		I.Note = P.Note;
		double F = 0.0;
		// A part with a floor probe reads the radar floor there (a building target: on the street in front of it), not inside its own footprint.
		const double ProbeEast = P.bHasProbe ? P.ProbeEastM : P.EastM;
		const double ProbeNorth = P.bHasProbe ? P.ProbeNorthM : P.NorthM;
		if (Floor && Floor->GetFloorHeightM(ProbeEast, ProbeNorth, F))
		{
			I.bFloorKnown = true;
			const double Roof = P.GroundM + P.HeightM;
			I.HiddenMarginM = F - Roof;
			I.bSeen = Roof > F;
		}
		Out.push_back(I);
	}
	return Out;
}

struct FGTColor3
{
	float R = 0.0f, G = 0.0f, B = 0.0f;
};

/** Lens colours (Night, Amber, Cyan, Red palette): Exposure is cyan hidden or red seen (grey when the floor is unknown), Category is
 *  one colour per category, Off is plain grey. */
inline FGTColor3 GTStructureColor(EGTLens Lens, const FGTStructureInfo& Info)
{
	switch (Lens)
	{
	case EGTLens::Exposure:
		if (!Info.bFloorKnown) { return {0.55f, 0.58f, 0.62f}; }
		return Info.bSeen ? FGTColor3{1.0f, 0.25f, 0.20f} : FGTColor3{0.25f, 0.95f, 0.80f};
	case EGTLens::Category:
		switch (Info.Category)
		{
		case EGTStructureCategory::Comms: return {1.0f, 0.72f, 0.20f};
		case EGTStructureCategory::Power: return {0.60f, 0.90f, 0.30f};
		case EGTStructureCategory::Storage: return {0.35f, 0.55f, 1.0f};
		case EGTStructureCategory::Shelter: return {0.75f, 0.62f, 0.95f};
		}
		break;
	case EGTLens::Off:
		break;
	}
	return {0.55f, 0.58f, 0.62f};
}

/** Which component the scan highlights at a scan progress (0..1): none before the pick at 0.5, then equal slices of the rest. */
inline int GTScanComponentIndex(double Progress, int Count)
{
	if (Count <= 0 || Progress < 0.5) { return -1; }
	const int Index = static_cast<int>(std::floor((Progress - 0.5) / 0.5 * static_cast<double>(Count)));
	return Index < 0 ? 0 : (Index >= Count ? Count - 1 : Index);
}
