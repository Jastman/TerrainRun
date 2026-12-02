// TARGET ACQUISITION over-the-shoulder camera (GTShots::AcquireShot). Plain C++, header-only.
#include <cmath>

#include "Cameras/GTCinematicShots.h"
#include "GTTestHarness.h"
#include "GTTestSupport.h"

namespace
{
	const FGTVec3 Aircraft(0.0, 0.0, 120.0);
	const FGTVec3 Target(220.0, 40.0, 40.0);
	const FGTVec3 Heading(0.98473, 0.17359, 0.0);   // along the aircraft-to-target line, as the chase camera looked when the relay was reached

	struct FView { double Right = 0.0; double Up = 0.0; double Forward = 0.0; };

	/** The point seen from the pose: metres to the right, up and ahead of the camera along its own axes. */
	FView Seen(const FGTChaseCameraPose& P, const FGTVec3& Point)
	{
		const FGTVec3 Fwd = P.ForwardDir.GetSafeNormal();
		const FGTVec3 Right = Fwd.Cross(FGTVec3::Up()).GetSafeNormal();
		const FGTVec3 Up = Right.Cross(Fwd).GetSafeNormal();
		const FGTVec3 Rel = Point - P.PositionM;
		FView V;
		V.Right = Rel.X * Right.X + Rel.Y * Right.Y + Rel.Z * Right.Z;
		V.Up = Rel.X * Up.X + Rel.Y * Up.Y + Rel.Z * Up.Z;
		V.Forward = Rel.X * Fwd.X + Rel.Y * Fwd.Y + Rel.Z * Fwd.Z;
		return V;
	}
}

GT_TEST(acquire_shot_puts_the_target_dead_centre)
{
	const FGTChaseCameraPose P = GTShots::AcquireShot(Aircraft, Target, Heading, 0.0, nullptr, GTShots::FGTShotClearance());
	const FView T = Seen(P, Target);
	GT_CHECK_NEAR(T.Right, 0.0, 1.0e-6);
	GT_CHECK_NEAR(T.Up, 0.0, 1.0e-6);
	GT_CHECK(T.Forward > 100.0);
}

GT_TEST(acquire_shot_keeps_the_aircraft_left_of_target_and_inside_the_frame)
{
	for (double Seconds : {0.0, 3.0, 8.0, 20.0})
	{
		const FGTChaseCameraPose P = GTShots::AcquireShot(Aircraft, Target, Heading, Seconds, nullptr, GTShots::FGTShotClearance());
		const FView A = Seen(P, Aircraft);
		GT_CHECK_MSG(A.Forward > 5.0, "aircraft is ahead of the camera at %.1f s", Seconds);
		GT_CHECK_MSG(A.Right < 0.0, "aircraft is left of the target at %.1f s", Seconds);
		const double HalfFov = 0.5 * P.FovDegrees * GT::Pi / 180.0;
		const double Off = std::atan2(std::sqrt(A.Right * A.Right + A.Up * A.Up), A.Forward);
		GT_CHECK_MSG(Off < 0.8 * HalfFov, "aircraft inside the frame at %.1f s (%.1f of %.1f degrees)", Seconds, Off * 180.0 / GT::Pi, 0.5 * P.FovDegrees);
	}
}

GT_TEST(acquire_shot_creeps_in_and_tightens_the_lens_then_holds)
{
	const FGTChaseCameraPose A = GTShots::AcquireShot(Aircraft, Target, Heading, 0.0, nullptr, GTShots::FGTShotClearance());
	const FGTChaseCameraPose B = GTShots::AcquireShot(Aircraft, Target, Heading, 8.0, nullptr, GTShots::FGTShotClearance());
	const FGTChaseCameraPose C = GTShots::AcquireShot(Aircraft, Target, Heading, 30.0, nullptr, GTShots::FGTShotClearance());
	GT_CHECK(B.FovDegrees < A.FovDegrees);
	GT_CHECK_NEAR(B.FovDegrees, C.FovDegrees, 1.0e-9);
	GT_CHECK(Seen(B, Aircraft).Forward < Seen(A, Aircraft).Forward);   // nearer the aircraft
}

GT_TEST(acquire_shot_clears_terrain_and_still_looks_at_the_target)
{
	GTTest::FFlatGround Ridge(118.0);
	const FGTChaseCameraPose P = GTShots::AcquireShot(Aircraft, Target, Heading, 0.0, &Ridge, GTShots::FGTShotClearance());
	GT_CHECK(P.PositionM.Z >= 118.0 + 25.0 - 1.0e-6);
	const FView T = Seen(P, Target);
	GT_CHECK_NEAR(T.Right, 0.0, 1.0e-6);
	GT_CHECK_NEAR(T.Up, 0.0, 1.0e-6);
}

GT_TEST(acquire_shot_is_finite_when_the_target_is_straight_below)
{
	const FGTChaseCameraPose P = GTShots::AcquireShot(FGTVec3(10.0, 10.0, 90.0), FGTVec3(10.0, 10.0, 20.0), Heading, 1.0, nullptr, GTShots::FGTShotClearance());
	GT_CHECK(std::isfinite(P.PositionM.X) && std::isfinite(P.PositionM.Y) && std::isfinite(P.PositionM.Z));
	GT_CHECK(std::isfinite(P.ForwardDir.X) && std::isfinite(P.ForwardDir.Y) && std::isfinite(P.ForwardDir.Z));
	GT_CHECK_NEAR(P.ForwardDir.Size(), 1.0, 1.0e-6);
}

GT_TEST(acquire_shot_relay_reached_overhead_still_shows_aircraft_and_target_side_by_side)
{
	// The real case: relay reached means the aircraft is nearly over the target. The camera must back off along the heading, not look straight down.
	const FGTVec3 Over(0.0, 0.0, 100.0);
	const FGTVec3 Under(15.0, 0.0, 40.0);
	for (double Seconds : {0.0, 8.0})
	{
		const FGTChaseCameraPose P = GTShots::AcquireShot(Over, Under, Heading, Seconds, nullptr, GTShots::FGTShotClearance());
		GT_CHECK_MSG(P.ForwardDir.Z > -0.55, "pitch no steeper than about 33 degrees at %.1f s (z %.2f)", Seconds, P.ForwardDir.Z);
		const FView A = Seen(P, Over);
		const double HalfFov = 0.5 * P.FovDegrees * GT::Pi / 180.0;
		GT_CHECK_MSG(A.Forward > 5.0 && std::atan2(std::sqrt(A.Right * A.Right + A.Up * A.Up), A.Forward) < 0.9 * HalfFov, "aircraft in frame at %.1f s", Seconds);
	}
}
