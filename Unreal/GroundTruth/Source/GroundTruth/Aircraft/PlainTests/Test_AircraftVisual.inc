// Ground Truth aircraft visuals (gt-assets): plain-C++ tests for Aircraft/GTAircraftVisualData.h. This file has the extension .inc on purpose:
// UnrealBuildTool compiles every .cpp under the module, and this one must only be built by run_aircraft_tests.sh.

#include <cmath>
#include <fstream>
#include <iterator>
#include <string>

#include "GTTestHarness.h"
#include "Aircraft/GTAircraftVisualData.h"
#include "Flight/GTAircraft.h"

namespace
{
	std::string GTAVSourceDir()
	{
		std::string Here = __FILE__;
		const size_t Slash = Here.find_last_of('/');
		return (Slash == std::string::npos ? std::string(".") : Here.substr(0, Slash)) + "/../../../..";   // Unreal/GroundTruth
	}

	bool GTAVRead(const std::string& RelativeToProject, std::string& Out)
	{
		std::ifstream In(GTAVSourceDir() + "/" + RelativeToProject, std::ios::binary);
		if (!In) { return false; }
		Out.assign(std::istreambuf_iterator<char>(In), std::istreambuf_iterator<char>());
		return true;
	}

	const char* GTAVMinimal =
		R"({"schema":"groundtruth.aircraft_visuals/1","aircraft":{"PETREL":{"body":{"mesh":"/Game/A/B.B"},"rotors":[)"
		R"({"mesh":"/Game/A/P.P","location_cm":[-81.47,0,1.5],"rotation_xyzw":[0,0.7071067811865475,0,0.7071067811865476],"spin":-1}],)"
		R"("prop_spin":{"idle_rpm":100,"max_rpm":400}}}})";

	/** Replaces the first occurrence of From in the minimal document. */
	std::string GTAVWith(const std::string& From, const std::string& To)
	{
		std::string S = GTAVMinimal;
		const size_t At = S.find(From);
		if (At != std::string::npos) { S.replace(At, From.size(), To); }
		return S;
	}

	bool GTAVParses(const std::string& Text, std::string* OutError = nullptr)
	{
		FGTAircraftVisualTable T;
		std::string E;
		const bool bOk = GTParseAircraftVisuals(Text, T, E);
		if (OutError) { *OutError = E; }
		return bOk;
	}
}

GT_TEST(aircraft_visuals_parse_a_minimal_document)
{
	FGTAircraftVisualTable T;
	std::string E;
	GT_CHECK_MSG(GTParseAircraftVisuals(GTAVMinimal, T, E), "%s", E.c_str());
	GT_CHECK_EQ(T.Aircraft.size(), 1);
	const FGTAircraftVisualSpec* S = T.Find("petrel");   // case-insensitive
	GT_CHECK(S != nullptr);
	if (!S) { return; }
	GT_CHECK(S->Body.MeshPath == "/Game/A/B.B");
	GT_CHECK_EQ(S->Rotors.size(), 1);
	GT_CHECK_EQ(S->Rotors[0].Spin, -1);
	GT_CHECK_NEAR(S->Rotors[0].LocationCm[0], -81.47, 1e-9);
	GT_CHECK_NEAR(S->Rotors[0].RotationXYZW[1], 0.70710678, 1e-6);
	GT_CHECK_NEAR(S->VisualScale, 1.0, 1e-12);          // default
	GT_CHECK_EQ(S->Spin.Blades, 2);                      // default
	GT_CHECK_NEAR(S->Spin.IdleRpm, 100.0, 1e-12);
	GT_CHECK(T.Find("LANTERN") == nullptr);
	GT_CHECK(T.Find("") == nullptr);
}

GT_TEST(aircraft_visuals_reject_malformed_documents)
{
	std::string E;
	GT_CHECK(!GTAVParses("", &E));
	GT_CHECK(!GTAVParses("{", &E));
	GT_CHECK(!GTAVParses("[]", &E));
	GT_CHECK(!GTAVParses(GTAVWith("groundtruth.aircraft_visuals/1", "groundtruth.aircraft_visuals/2"), &E));
	GT_CHECK(!GTAVParses(GTAVWith("\"body\":{\"mesh\":\"/Game/A/B.B\"}", "\"nobody\":{}"), &E));
	GT_CHECK(E.find("PETREL") != std::string::npos);      // the message names the aircraft
	GT_CHECK(!GTAVParses(GTAVWith("/Game/A/B.B", "C:/evil/B.B"), &E));
	GT_CHECK(!GTAVParses(GTAVWith("/Game/A/B.B", "/Game/../B.B"), &E));
	GT_CHECK(!GTAVParses(GTAVWith("/Game/A/B.B", "/Game/A/B"), &E));          // not an object path (no dot)
	GT_CHECK(!GTAVParses(GTAVWith("\"spin\":-1", "\"spin\":0"), &E));
	GT_CHECK(!GTAVParses(GTAVWith("\"spin\":-1", "\"spin\":2"), &E));
	GT_CHECK(!GTAVParses(GTAVWith("[0,0.7071067811865475,0,0.7071067811865476]", "[0,2,0,1]"), &E));     // not a unit quaternion
	GT_CHECK(!GTAVParses(GTAVWith("[-81.47,0,1.5]", "[-81.47,0]"), &E));
	GT_CHECK(!GTAVParses(GTAVWith("\"idle_rpm\":100,\"max_rpm\":400", "\"idle_rpm\":500,\"max_rpm\":400"), &E));   // max below idle
	GT_CHECK(!GTAVParses(GTAVWith("\"idle_rpm\":100,\"max_rpm\":400", "\"idle_rpm\":-1,\"max_rpm\":400"), &E));
	GT_CHECK(!GTAVParses(GTAVWith("\"prop_spin\":{\"idle_rpm\":100,\"max_rpm\":400}", "\"x\":1"), &E));          // rotors without prop_spin
	GT_CHECK(!GTAVParses(GTAVWith("\"max_rpm\":400", "\"max_rpm\":400,\"blades\":0"), &E));
	GT_CHECK(!GTAVParses(GTAVWith("\"max_rpm\":400", "\"max_rpm\":400,\"blades\":2.5"), &E));
	GT_CHECK(!GTAVParses(GTAVWith("\"max_rpm\":400", "\"max_rpm\":400,\"max_step_fraction\":0.9"), &E));      // would allow wagon-wheel
	GT_CHECK(!GTAVParses(GTAVWith("\"body\":{\"mesh\":\"/Game/A/B.B\"}", "\"body\":{\"mesh\":\"/Game/A/B.B\",\"scale\":0}"), &E));
	GT_CHECK(!GTAVParses(GTAVWith("\"body\":{", "\"visual_scale\":0,\"body\":{"), &E));
	GT_CHECK(!GTAVParses(GTAVWith("\"body\":{\"mesh\":\"/Game/A/B.B\"}", "\"body\":{\"mesh\":\"/Game/A/B.B\",\"materials\":{\"s\":\"nope\"}}"), &E));
	// duplicate aircraft names are refused
	GT_CHECK(!GTAVParses(R"({"schema":"groundtruth.aircraft_visuals/1","aircraft":{"A":{"body":{"mesh":"/Game/A/B.B"}},"a":{"body":{"mesh":"/Game/A/B.B"}}}})", &E));
}

GT_TEST(aircraft_visuals_accept_optional_parts_and_overrides)
{
	const std::string Doc = R"({"schema":"groundtruth.aircraft_visuals/1","aircraft":{"HALCYON":{"visual_scale":2.5,"span_m":6.4,"length_m":9.1,)"
		R"("body":{"mesh":"/Game/A/J.J","materials":{"MI_X":"/Game/M/MI_Y.MI_Y"}},)"
		R"("ground_parts":[{"mesh":"/Game/A/G.G","location_cm":[0,0,0]}],"unknown_key":[1,2,3]}}})";
	FGTAircraftVisualTable T;
	std::string E;
	GT_CHECK_MSG(GTParseAircraftVisuals(Doc, T, E), "%s", E.c_str());
	const FGTAircraftVisualSpec* S = T.Find("HALCYON");
	GT_CHECK(S != nullptr);
	if (!S) { return; }
	GT_CHECK_NEAR(S->VisualScale, 2.5, 1e-12);
	GT_CHECK_NEAR(S->DeclaredSpanM, 6.4, 1e-12);
	GT_CHECK(S->Rotors.empty());                // a jet has no rotors and needs no prop_spin
	GT_CHECK_EQ(S->GroundParts.size(), 1);
	GT_CHECK_EQ(S->Body.MaterialOverrides.size(), 1);
	GT_CHECK(S->Body.MaterialOverrides[0].first == "MI_X" && S->Body.MaterialOverrides[0].second == "/Game/M/MI_Y.MI_Y");
	GT_CHECK_EQ(GTParseAircraftVisuals(R"({"schema":"groundtruth.aircraft_visuals/1","aircraft":{}})", T, E), 1);   // empty table is valid
	GT_CHECK(T.Aircraft.empty());
}

GT_TEST(aircraft_visuals_failed_parse_leaves_the_table_untouched)
{
	FGTAircraftVisualTable T;
	std::string E;
	GT_CHECK(GTParseAircraftVisuals(GTAVMinimal, T, E));
	GT_CHECK(!GTParseAircraftVisuals("{\"schema\":\"groundtruth.aircraft_visuals/1\",\"aircraft\":{\"X\":{}}}", T, E));
	GT_CHECK_EQ(T.Aircraft.size(), 1);          // the earlier good table is not half overwritten
}

GT_TEST(aircraft_visuals_shipped_data_covers_all_four_aircraft)
{
	std::string Text;
	GT_CHECK(GTAVRead("Content/GroundTruthData/Aircraft/aircraft_visuals.json", Text));
	FGTAircraftVisualTable T;
	std::string E;
	GT_CHECK_MSG(GTParseAircraftVisuals(Text, T, E), "%s", E.c_str());
	GT_CHECK_EQ(T.Aircraft.size(), static_cast<int>(EGTAircraftId::Count));
	for (int I = 0; I < static_cast<int>(EGTAircraftId::Count); ++I)
	{
		const char* Name = GTAircraftName(static_cast<EGTAircraftId>(I));
		const FGTAircraftVisualSpec* S = T.Find(Name);
		GT_CHECK_MSG(S != nullptr, "no visuals entry for %s", Name);
		if (!S) { continue; }
		EGTAircraftId Back;
		GT_CHECK(GTAircraftFromString(S->Name.c_str(), Back));
		const size_t Props = S->Rotors.size();
		GT_INFO("%s: body %s, %zu rotors, %zu ground parts, span %.3f m, length %.3f m", Name, S->SourceModel.c_str(), Props, S->GroundParts.size(), S->DeclaredSpanM, S->DeclaredLengthM);
		if (Name == std::string("PETREL") || Name == std::string("MOTH")) { GT_CHECK(Props == (Name == std::string("MOTH") ? 4u : 1u)); }
		if (Name == std::string("LANTERN")) { GT_CHECK_EQ(Props, 6); }        // a true hexacopter
		if (Name == std::string("HALCYON")) { GT_CHECK_EQ(Props, 0); }        // the jet has no props
		// rotor spin signs of the multirotors alternate, so the torque cancels
		if (S->Rotors.size() >= 4)
		{
			int Sum = 0;
			for (const FGTVisualPart& R : S->Rotors) { Sum += R.Spin; }
			GT_CHECK_EQ(Sum, 0);
		}
	}
}

GT_TEST(aircraft_visuals_shipped_mesh_sizes_match_the_declared_size)
{
	// The imported geometry is 100 uu per metre. The declared span and length in the data must match the Blender export bounds (ArtSource), and the
	// scale must be believable: PETREL is a 2 to 3 m span class, LANTERN 1 to 2 m, HALCYON 5 to 12 m, MOTH 0.2 to 0.5 m.
	std::string Text, Meta;
	GT_CHECK(GTAVRead("Content/GroundTruthData/Aircraft/aircraft_visuals.json", Text));
	GT_CHECK(GTAVRead("ArtSource/Aircraft/aircraft_meshes.json", Meta));
	FGTAircraftVisualTable T;
	std::string E;
	GT_CHECK_MSG(GTParseAircraftVisuals(Text, T, E), "%s", E.c_str());
	FGTJsonValue M;
	GT_CHECK_MSG(GTParseJson(Meta, M, E), "%s", E.c_str());
	const FGTJsonValue* Meshes = M.Find("meshes");
	GT_CHECK(Meshes != nullptr);
	if (!Meshes) { return; }
	struct FRange { const char* Name; double SpanLo, SpanHi; };
	const FRange Ranges[] = { { "PETREL", 2.0, 3.0 }, { "LANTERN", 1.0, 2.0 }, { "HALCYON", 5.0, 12.0 }, { "MOTH", 0.2, 0.5 } };
	for (const FRange& R : Ranges)
	{
		const FGTAircraftVisualSpec* S = T.Find(R.Name);
		GT_CHECK(S != nullptr);
		if (!S) { continue; }
		const FGTJsonValue* Mesh = Meshes->Find(S->SourceModel);
		GT_CHECK_MSG(Mesh != nullptr, "no export metadata for %s", S->SourceModel.c_str());
		if (!Mesh) { continue; }
		const FGTJsonValue* Lo = Mesh->Find("bmin");
		const FGTJsonValue* Hi = Mesh->Find("bmax");
		GT_CHECK(Lo && Hi && Lo->Items.size() == 3 && Hi->Items.size() == 3);
		if (!(Lo && Hi && Lo->Items.size() == 3 && Hi->Items.size() == 3)) { continue; }
		const double Length = Hi->Items[0].NumberValue - Lo->Items[0].NumberValue;
		const double Span = Hi->Items[1].NumberValue - Lo->Items[1].NumberValue;
		GT_CHECK_NEAR(Span, S->DeclaredSpanM, 0.001);
		GT_CHECK_NEAR(Length, S->DeclaredLengthM, 0.001);
		GT_CHECK_RANGE(Span * S->VisualScale, R.SpanLo, R.SpanHi);
		// every mesh in the data has a source glb in ArtSource
		std::string Glb;
		std::ifstream In(GTAVSourceDir() + "/ArtSource/Aircraft/glb/" + S->SourceModel + ".glb", std::ios::binary);
		GT_CHECK_MSG(static_cast<bool>(In), "missing glb for %s", S->SourceModel.c_str());
		// no aircraft is scaled up to look bigger than the model is: the value is 1 unless a note says why
		GT_CHECK_MSG(S->VisualScale == 1.0 || !S->Note.empty(), "%s has visual_scale %.2f and no note", R.Name, S->VisualScale);
	}
}

GT_TEST(prop_target_rpm_follows_the_speed_fraction)
{
	FGTPropSpinSpec Spin;
	Spin.IdleRpm = 100.0;
	Spin.MaxRpm = 500.0;
	GT_CHECK_NEAR(GTPropTargetRpm(Spin, 0.0), 100.0, 1e-9);
	GT_CHECK_NEAR(GTPropTargetRpm(Spin, 1.0), 500.0, 1e-9);
	GT_CHECK_NEAR(GTPropTargetRpm(Spin, 0.5), 300.0, 1e-9);
	GT_CHECK_NEAR(GTPropTargetRpm(Spin, -3.0), 100.0, 1e-9);       // clamped
	GT_CHECK_NEAR(GTPropTargetRpm(Spin, 7.0), 500.0, 1e-9);
	GT_CHECK_NEAR(GTPropTargetRpm(Spin, std::nan("")), 100.0, 1e-9);
	GT_CHECK_NEAR(GTPropTargetRpm(Spin, INFINITY), 100.0, 1e-9);   // a non-finite input is treated as no signal
	double Last = -1.0;
	for (int I = 0; I <= 20; ++I)
	{
		const double R = GTPropTargetRpm(Spin, I / 20.0);
		GT_CHECK(R >= Last);                                       // monotonic
		Last = R;
	}
	Spin.Exponent = 2.0;
	GT_CHECK_NEAR(GTPropTargetRpm(Spin, 0.5), 200.0, 1e-9);
	Spin.IdleRpm = 600.0;                                          // a bad spec (max below idle) never gives less than idle
	GT_CHECK_NEAR(GTPropTargetRpm(Spin, 1.0), 600.0, 1e-9);
}

GT_TEST(prop_spool_closes_on_the_target_without_overshoot)
{
	double R = 0.0;
	for (int I = 0; I < 60; ++I)
	{
		const double Next = GTPropSpoolRpm(R, 400.0, 1.0 / 60.0, 0.25);
		GT_CHECK(Next >= R && Next <= 400.0);
		R = Next;
	}
	GT_CHECK_RANGE(R, 392.0, 400.0);                               // one second is four time constants: 98.2 percent of the way
	GT_CHECK_NEAR(GTPropSpoolRpm(100.0, 400.0, 0.25, 0.25), 100.0 + 300.0 * (1.0 - std::exp(-1.0)), 1e-9);
	// frame-rate independent: one big step equals many small ones
	double Small = 0.0;
	for (int I = 0; I < 100; ++I) { Small = GTPropSpoolRpm(Small, 400.0, 0.005, 0.25); }
	GT_CHECK_NEAR(Small, GTPropSpoolRpm(0.0, 400.0, 0.5, 0.25), 1e-9);
	// falling
	GT_CHECK(GTPropSpoolRpm(400.0, 0.0, 0.1, 0.25) < 400.0 && GTPropSpoolRpm(400.0, 0.0, 0.1, 0.25) > 0.0);
	// bad inputs
	GT_CHECK_NEAR(GTPropSpoolRpm(250.0, 400.0, 0.0, 0.25), 250.0, 1e-12);
	GT_CHECK_NEAR(GTPropSpoolRpm(250.0, 400.0, -1.0, 0.25), 250.0, 1e-12);
	GT_CHECK_NEAR(GTPropSpoolRpm(250.0, 400.0, std::nan(""), 0.25), 250.0, 1e-12);
	GT_CHECK_NEAR(GTPropSpoolRpm(250.0, 400.0, 0.016, 0.0), 400.0, 1e-12);          // zero time constant jumps
	GT_CHECK_NEAR(GTPropSpoolRpm(std::nan(""), 400.0, 0.016, 0.0), 400.0, 1e-12);
	GT_CHECK(GTPropSpoolRpm(-50.0, -10.0, 0.016, 0.25) >= 0.0);
}

GT_TEST(prop_step_never_exceeds_the_blade_spacing_limit)
{
	// 2 blades: 180 degrees apart, 0.4 of that is 72 degrees per frame at most.
	GT_CHECK_NEAR(GTPropStepDegrees(600.0, 1.0 / 60.0, 2, 0.4), 60.0, 1e-9);       // 600 rpm at 60 fps is 60 degrees: under the cap
	GT_CHECK_NEAR(GTPropStepDegrees(6000.0, 1.0 / 60.0, 2, 0.4), 72.0, 1e-9);      // capped
	GT_CHECK_NEAR(GTPropStepDegrees(6000.0, 1.0 / 60.0, 3, 0.4), 48.0, 1e-9);      // 3 blades: 120 apart
	GT_CHECK_NEAR(GTPropStepDegrees(1.0e9, 10.0, 3, 0.4), 48.0, 1e-9);
	GT_CHECK_NEAR(GTPropStepDegrees(0.0, 1.0 / 60.0, 2, 0.4), 0.0, 1e-12);
	GT_CHECK_NEAR(GTPropStepDegrees(-300.0, 1.0 / 60.0, 2, 0.4), 0.0, 1e-12);
	GT_CHECK_NEAR(GTPropStepDegrees(300.0, 0.0, 2, 0.4), 0.0, 1e-12);
	GT_CHECK_NEAR(GTPropStepDegrees(300.0, std::nan(""), 2, 0.4), 0.0, 1e-12);
	GT_CHECK_NEAR(GTPropStepDegrees(300.0, 1.0 / 60.0, 0, 0.4), GTPropStepDegrees(300.0, 1.0 / 60.0, 1, 0.4), 1e-12);   // blades clamped to 1
	// Over any frame rate the apparent motion is forward: the step is always below half the blade spacing.
	for (int Blades = 1; Blades <= 8; ++Blades)
	{
		for (double Dt : { 0.002, 0.008, 0.016, 0.033, 0.1, 0.5 })
		{
			const double Step = GTPropStepDegrees(20000.0, Dt, Blades, 0.4);
			GT_CHECK(Step < 0.5 * 360.0 / Blades);
		}
	}
	GT_CHECK_NEAR(GTWrapDegrees(370.0), 10.0, 1e-9);
	GT_CHECK_NEAR(GTWrapDegrees(-10.0), 350.0, 1e-9);
	GT_CHECK_NEAR(GTWrapDegrees(std::nan("")), 0.0, 1e-12);
	GT_CHECK_NEAR(GTWrapDegrees(720.0), 0.0, 1e-9);
}

GT_TEST(prop_shipped_spin_values_are_below_the_frame_cap_at_sixty_fps)
{
	// The shipped display speeds are chosen so that at 60 frames per second they are not clipped by the per-frame cap (so the speed fraction is
	// visible all the way up). Below 60 fps the cap clips the top end, which is the intended safe behaviour.
	std::string Text;
	GT_CHECK(GTAVRead("Content/GroundTruthData/Aircraft/aircraft_visuals.json", Text));
	FGTAircraftVisualTable T;
	std::string E;
	GT_CHECK_MSG(GTParseAircraftVisuals(Text, T, E), "%s", E.c_str());
	for (const FGTAircraftVisualSpec& S : T.Aircraft)
	{
		if (S.Rotors.empty()) { continue; }
		const double Step = GTPropStepDegrees(S.Spin.MaxRpm, 1.0 / 60.0, S.Spin.Blades, S.Spin.MaxStepFraction);
		const double Raw = S.Spin.MaxRpm * 6.0 / 60.0;
		GT_INFO("%s: max %.0f rpm = %.1f deg/frame at 60 fps (cap %.1f)", S.Name.c_str(), S.Spin.MaxRpm, Raw, Step);
		GT_CHECK_NEAR(Step, Raw, 1e-9);
		GT_CHECK(S.Spin.IdleRpm > 0.0 && S.Spin.IdleRpm < S.Spin.MaxRpm);
	}
}

// ---- Control surfaces (2026-11-28, boost session) ----------------------------------------------------------------------------------------------------------

namespace
{
	/** Rodrigues rotation of P about the line A -> B by Deg degrees: the same result as FQuat(Axis, +Angle).RotateVector about A. */
	void GTAVRotateAbout(const double A[3], const double B[3], double Deg, const double P[3], double Out[3])
	{
		double U[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] };
		const double L = std::sqrt(U[0] * U[0] + U[1] * U[1] + U[2] * U[2]);
		for (double& C : U) { C /= L; }
		const double V[3] = { P[0] - A[0], P[1] - A[1], P[2] - A[2] };
		const double T = Deg * 3.14159265358979 / 180.0, C = std::cos(T), S = std::sin(T);
		const double Dot = U[0] * V[0] + U[1] * V[1] + U[2] * V[2];
		const double X[3] = { U[1] * V[2] - U[2] * V[1], U[2] * V[0] - U[0] * V[2], U[0] * V[1] - U[1] * V[0] };
		for (int I = 0; I < 3; ++I) { Out[I] = A[I] + V[I] * C + X[I] * S + U[I] * Dot * (1.0 - C); }
	}
}

GT_TEST(aircraft_surfaces_parse_and_reject_bad_hinges)
{
	const std::string Good = R"({"schema":"groundtruth.aircraft_visuals/1","aircraft":{"HALCYON":{"body":{"mesh":"/Game/A/Cut.Cut"},)"
		R"("body_without_surfaces":{"mesh":"/Game/A/B.B"},"surface_seconds":0.1,"surfaces":[)"
		R"({"mesh":"/Game/A/E.E","hinge_a_cm":[0,0,0],"hinge_b_cm":[0,90,0],"pitch_deg":14,"roll_deg":16,"max_deg":22}]}}})";
	FGTAircraftVisualTable T;
	std::string E;
	GT_CHECK(GTParseAircraftVisuals(Good, T, E));
	const FGTAircraftVisualSpec* S = T.Find("HALCYON");
	GT_CHECK(S != nullptr && S->Surfaces.size() == 1 && S->bHasBodyWithoutSurfaces);
	GT_CHECK_NEAR(S->Surfaces[0].RollDeg, 16.0, 1e-9);
	GT_CHECK_NEAR(S->SurfaceSeconds, 0.1, 1e-9);
	auto With = [&](const std::string& From, const std::string& To) { std::string X = Good; X.replace(X.find(From), From.size(), To); return X; };
	GT_CHECK(!GTAVParses(With("[0,90,0]", "[0,0.5,0]"), &E));      // hinge points less than 1 cm apart
	GT_CHECK(!GTAVParses(With("\"hinge_b_cm\":[0,90,0],", ""), &E));
	GT_CHECK(!GTAVParses(With("\"max_deg\":22", "\"max_deg\":60"), &E));
	GT_CHECK(!GTAVParses(With("\"roll_deg\":16", "\"roll_deg\":90"), &E));
	GT_CHECK(E.find("HALCYON.surfaces[0]") != std::string::npos);
}

GT_TEST(aircraft_surfaces_mix_stick_and_rates_within_limits)
{
	FGTControlSurface Elevon;
	Elevon.PitchDeg = 14.0;
	Elevon.RollDeg = 16.0;
	Elevon.MaxDeg = 22.0;
	GT_CHECK_NEAR(GTSurfaceTargetDeg(Elevon, FGTSurfaceDemand()), 0.0, 1e-12);
	FGTSurfaceDemand Full;
	Full.Pitch = 1.0;
	Full.Roll = 1.0;
	GT_CHECK_NEAR(GTSurfaceTargetDeg(Elevon, Full), 22.0, 1e-12);       // clamped
	Full.Roll = -1.0;
	GT_CHECK_NEAR(GTSurfaceTargetDeg(Elevon, Full), -2.0, 1e-12);
	const FGTSurfaceDemand Stick = GTSurfaceDemandFrom(0.0, 1.0, 0.0, 0.0, 0.0, 0.0);
	GT_CHECK(Stick.Roll > 0.5 && Stick.Yaw > 0.0 && Stick.Pitch == 0.0);  // roll right also feeds a little right rudder
	const FGTSurfaceDemand Rates = GTSurfaceDemandFrom(0.0, 0.0, 0.0, 10.0, -10.0, std::nan(""));
	GT_CHECK(Rates.Pitch == 1.0 && Rates.Roll == -1.0 && Rates.Yaw == 0.0);
}

GT_TEST(aircraft_surfaces_shipped_halcyon_moves_the_right_way)
{
	std::string Text, E;
	GT_CHECK(GTAVRead("Content/GroundTruthData/Aircraft/aircraft_visuals.json", Text));
	FGTAircraftVisualTable T;
	GT_CHECK(GTParseAircraftVisuals(Text, T, E));
	const FGTAircraftVisualSpec* S = T.Find("HALCYON");
	GT_CHECK(S != nullptr);
	if (!S) { return; }
	GT_CHECK_EQ(static_cast<int>(S->Surfaces.size()), 6);
	GT_CHECK(S->bHasBodyWithoutSurfaces);
	FGTSurfaceDemand PitchUp, RollRight, YawRight;
	PitchUp.Pitch = 1.0;
	RollRight.Roll = 1.0;
	YawRight.Yaw = 1.0;
	for (const FGTControlSurface& Surf : S->Surfaces)
	{
		const bool bRudder = Surf.Part.MeshPath.find("Rudder") != std::string::npos;
		const double MidY = 0.5 * (Surf.HingeACm[1] + Surf.HingeBCm[1]);
		// A trailing-edge point 60 cm aft of the hinge middle.
		const double P[3] = { 0.5 * (Surf.HingeACm[0] + Surf.HingeBCm[0]) - 60.0, MidY, 0.5 * (Surf.HingeACm[2] + Surf.HingeBCm[2]) };
		double Q[3];
		if (bRudder)
		{
			GTAVRotateAbout(Surf.HingeACm, Surf.HingeBCm, GTSurfaceTargetDeg(Surf, YawRight), P, Q);
			GT_CHECK(Q[1] > P[1] + 5.0);                                   // right rudder: trailing edge to the right (+Y)
		}
		else
		{
			GTAVRotateAbout(Surf.HingeACm, Surf.HingeBCm, GTSurfaceTargetDeg(Surf, PitchUp), P, Q);
			GT_CHECK(Q[2] > P[2] + 5.0);                                   // pull up: every elevon trailing edge up
			GTAVRotateAbout(Surf.HingeACm, Surf.HingeBCm, GTSurfaceTargetDeg(Surf, RollRight), P, Q);
			GT_CHECK(MidY > 0.0 ? Q[2] > P[2] + 5.0 : Q[2] < P[2] - 5.0);   // roll right: starboard (+Y) up, port down
		}
	}
}

GT_TEST(aircraft_surfaces_shipped_petrel_moves_the_right_way)
{
	std::string Text, E;
	GT_CHECK(GTAVRead("Content/GroundTruthData/Aircraft/aircraft_visuals.json", Text));
	FGTAircraftVisualTable T;
	GT_CHECK(GTParseAircraftVisuals(Text, T, E));
	const FGTAircraftVisualSpec* S = T.Find("PETREL");
	GT_CHECK(S != nullptr);
	if (!S) { return; }
	GT_CHECK_EQ(static_cast<int>(S->Surfaces.size()), 4);
	GT_CHECK(S->bHasBodyWithoutSurfaces);
	FGTSurfaceDemand PitchUp, RollRight, YawRight;
	PitchUp.Pitch = 1.0;
	RollRight.Roll = 1.0;
	YawRight.Yaw = 1.0;
	for (const FGTControlSurface& Surf : S->Surfaces)
	{
		const bool bTail = Surf.Part.MeshPath.find("Ruddervator") != std::string::npos;
		const double MidY = 0.5 * (Surf.HingeACm[1] + Surf.HingeBCm[1]);
		const double P[3] = { 0.5 * (Surf.HingeACm[0] + Surf.HingeBCm[0]) - 60.0, MidY, 0.5 * (Surf.HingeACm[2] + Surf.HingeBCm[2]) };
		double Q[3];
		GTAVRotateAbout(Surf.HingeACm, Surf.HingeBCm, GTSurfaceTargetDeg(Surf, PitchUp), P, Q);
		if (bTail)
		{
			GT_CHECK(Q[2] > P[2] + 2.0);                                   // pull up: both ruddervator trailing edges up
			GTAVRotateAbout(Surf.HingeACm, Surf.HingeBCm, GTSurfaceTargetDeg(Surf, YawRight), P, Q);
			GT_CHECK(Q[1] > P[1] + 2.0);                                   // yaw right: both trailing edges to starboard (+Y)
			GTAVRotateAbout(Surf.HingeACm, Surf.HingeBCm, GTSurfaceTargetDeg(Surf, RollRight), P, Q);
			GT_CHECK(std::abs(Q[2] - P[2]) < 0.01);                         // the tail does not roll
		}
		else
		{
			GT_CHECK(std::abs(Q[2] - P[2]) < 0.01);                         // the ailerons do not pitch
			GTAVRotateAbout(Surf.HingeACm, Surf.HingeBCm, GTSurfaceTargetDeg(Surf, RollRight), P, Q);
			GT_CHECK(MidY > 0.0 ? Q[2] > P[2] + 5.0 : Q[2] < P[2] - 5.0);   // roll right: starboard aileron up, port down
		}
	}
}
