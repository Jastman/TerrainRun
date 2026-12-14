// TERRAIN RUN ARCADE (Jake, 2026-12-11): ANTIPODE's flight ceiling and the near-space look (Arcade/GTArcadeCeiling.h).
#include <cmath>

#include "Arcade/GTArcadeCeiling.h"
#include "GTTestHarness.h"

GT_TEST(arcade_ceiling_authority_is_full_to_120000_ft_thin_at_150000_and_gone_by_165000)
{
	using namespace GTArcade;
	GT_CHECK(CeilingAuthority(FeetToMetres(60000.0)) == 1.0 && CeilingAuthority(FeetToMetres(120000.0)) == 1.0);
	GT_CHECK(std::fabs(CeilingAuthority(FeetToMetres(150000.0)) - 0.2) < 1e-9);
	GT_CHECK(CeilingAuthority(FeetToMetres(135000.0)) < 1.0 && CeilingAuthority(FeetToMetres(135000.0)) > 0.2);
	GT_CHECK(CeilingAuthority(FeetToMetres(165000.0)) < 1e-9 && CeilingAuthority(FeetToMetres(250000.0)) == 0.0 * 1.0);
	GT_CHECK(CeilingSpeedScale(FeetToMetres(100000.0)) == 1.0 && CeilingSpeedScale(FeetToMetres(200000.0)) < 0.56);
}

GT_TEST(arcade_ceiling_a_climb_bleeds_off_above_cruise_and_the_hard_cap_at_275000_ft_stops_it)
{
	using namespace GTArcade;
	GT_CHECK(CeilingVerticalSpeed(FeetToMetres(100000.0), 300.0, 1.0) == 300.0);           // below the cruise ceiling nothing changes
	GT_CHECK(CeilingVerticalSpeed(FeetToMetres(200000.0), 300.0, 1.0) == 275.0);           // no authority: 25 m/s per second off
	GT_CHECK(CeilingVerticalSpeed(FeetToMetres(200000.0), -300.0, 1.0) == -300.0);         // a dive is never held back
	GT_CHECK(CeilingVerticalSpeed(FeetToMetres(274000.0), 100.0, 0.01) > 99.0);            // still room under the cap
	GT_CHECK(CeilingVerticalSpeed(FeetToMetres(275000.0), 100.0, 0.01) == 0.0);
	// a zoom climb from the powered limit with 800 m/s up coasts to a stop at about v^2 / (2 * 25) = 12.8 km more
	double Z = FeetToMetres(165000.0), V = 800.0;
	for (int K = 0; K < 100000 && V > 0.0; ++K) { V = CeilingVerticalSpeed(Z, V, 0.01); Z += V * 0.01; }
	GT_CHECK(V == 0.0 && Z - FeetToMetres(165000.0) > 12000.0 && Z - FeetToMetres(165000.0) < 13500.0);
	GT_CHECK(MetresToFeet(Z) < kHardCapFt);
}

GT_TEST(arcade_ceiling_feet_text_has_thousands_separators_and_the_near_space_look_arrives_in_order)
{
	using namespace GTArcade;
	GT_CHECK(FeetText(FeetToMetres(120000.0)) == "120,000 FT" && FeetText(0.0) == "0 FT" && FeetText(-50.0) == "0 FT" && FeetText(FeetToMetres(999.0)) == "999 FT");
	GT_CHECK(FeetText(FeetToMetres(1234567.0)) == "1,234,567 FT");
	const FNearSpace Ground = NearSpaceAt(100.0), K60 = NearSpaceAt(FeetToMetres(60000.0)), K120 = NearSpaceAt(FeetToMetres(120000.0)), K250 = NearSpaceAt(FeetToMetres(250000.0));
	GT_CHECK(Ground.Atmosphere > 0.95 && Ground.Stars == 0.0 && Ground.Clouds == 1.0 && Ground.Haze > 0.99 && Ground.HorizonGlow == 0.0);
	GT_CHECK(K60.Clouds < 0.1 && K60.Atmosphere < 0.25 && K60.Stars < 0.1);
	GT_CHECK(K120.Stars > 0.9 && K120.Atmosphere < 0.12 && K120.HorizonGlow > 0.9);
	GT_CHECK(K250.Atmosphere <= 0.0301 && K250.Stars == 1.0 && K250.Clouds == 0.0 && K250.Haze < 0.06);
	GT_CHECK(K60.Atmosphere > K120.Atmosphere && K120.Atmosphere >= K250.Atmosphere);
}
