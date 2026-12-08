#include "Arcade/GTArcadeCreditFade.h"
#include "GTTestHarness.h"

GT_TEST(arcade_credit_free_fly_shows_for_the_first_seconds_then_is_gone)
{
	GT_CHECK(GTArcade::QuietCreditFade(0.0, true) > 0.99);
	GT_CHECK(GTArcade::QuietCreditFade(6.0, true) > 0.99);
	GT_CHECK(GTArcade::QuietCreditFade(7.75, true) > 0.0);
	GT_CHECK(GTArcade::QuietCreditFade(7.75, true) < 1.0);
	GT_CHECK(GTArcade::QuietCreditFade(8.0, true) == 0.0);
	GT_CHECK(GTArcade::QuietCreditFade(30.0, true) == 0.0);
}

GT_TEST(arcade_credit_comes_back_for_three_seconds_every_minute)
{
	GT_CHECK(GTArcade::QuietCreditFade(61.5, true) > 0.99);
	GT_CHECK(GTArcade::QuietCreditFade(63.5, true) == 0.0);
	GT_CHECK(GTArcade::QuietCreditFade(121.5, true) > 0.99);
	GT_CHECK(GTArcade::QuietCreditFade(90.0, true) == 0.0);
}

GT_TEST(arcade_credit_in_a_mission_has_only_the_periodic_show)
{
	GT_CHECK(GTArcade::QuietCreditFade(2.0, false) == 0.0);
	GT_CHECK(GTArcade::QuietCreditFade(61.5, false) > 0.99);
	GT_CHECK(GTArcade::QuietCreditFade(75.0, false) == 0.0);
}
