// TERRAIN RUN ARCADE branding (Arcade/GTArcadeBrand.h): the pixel font and its whole-cell italic layout.
#include <cctype>
#include <set>
#include <string>
#include <utility>

#include "Arcade/GTArcadeBrand.h"
#include "GTTestHarness.h"

namespace
{
	/** The lit cells of a layout as (x, y) pairs, so tests can ask "is this cell lit". */
	std::set<std::pair<int, int>> GTABCells(const GTArcade::FLayout& L)
	{
		std::set<std::pair<int, int>> Out;
		for (const GTArcade::FRun& R : L.Runs) { for (int I = 0; I < R.Len; ++I) { Out.insert({ R.X + I, R.Y }); } }
		return Out;
	}
}

GT_TEST(arcade_brand_strings_carry_no_conference_reference)
{
	const std::string All = std::string(GTArcade::kGameTitle) + "|" + GTArcade::kWordmark;
	std::string Lower;
	for (char C : All) { Lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(C)))); }
	GT_CHECK(Lower.find("itsec") == std::string::npos);
	GT_CHECK(std::string(GTArcade::kGameTitle) == "TERRAIN RUN ARCADE");
}

GT_TEST(arcade_brand_every_wordmark_letter_has_a_full_5_by_7_glyph)
{
	for (const char* P = GTArcade::kWordmark; *P; ++P)
	{
		const GTArcade::FGlyph* G = GTArcade::FindGlyph(*P);
		GT_CHECK_MSG(G != nullptr, "no glyph for '%c'", *P);
		if (!G) { continue; }
		int Lit = 0;
		for (int Row = 0; Row < GTArcade::kGlyphH; ++Row)
		{
			GT_CHECK_MSG(G->Rows[Row] != nullptr && std::string(G->Rows[Row]).size() == static_cast<size_t>(GTArcade::kGlyphW), "'%c' row %d is not 5 wide", *P, Row);
			for (int Col = 0; Col < GTArcade::kGlyphW; ++Col) { if (G->Rows[Row][Col] == '#') { ++Lit; } else { GT_CHECK_MSG(G->Rows[Row][Col] == '.', "'%c' has a stray character", *P); } }
		}
		GT_CHECK_MSG(Lit >= 12 && Lit <= 25, "'%c' lights %d cells: unreadable or too heavy", *P, Lit);
	}
	GT_CHECK(GTArcade::FindGlyph('a') == GTArcade::FindGlyph('A'));
	GT_CHECK(GTArcade::FindGlyph('?') == nullptr);
}

GT_TEST(arcade_brand_italic_shear_steps_from_the_top_row_to_none_at_the_bottom)
{
	GT_CHECK_EQ(GTArcade::ShearCells(0), GTArcade::kItalicShear);
	GT_CHECK_EQ(GTArcade::ShearCells(GTArcade::kGlyphH - 1), 0);
	int Previous = GTArcade::ShearCells(0);
	for (int Row = 1; Row < GTArcade::kGlyphH; ++Row)
	{
		const int Now = GTArcade::ShearCells(Row);
		GT_CHECK_MSG(Now <= Previous && Previous - Now <= 1, "row %d: shear %d after %d (must fall by at most one cell per row)", Row, Now, Previous);
		Previous = Now;
	}
	GT_CHECK_EQ(GTArcade::ShearCells(-5), GTArcade::ShearCells(0));                          // out of range rows clamp
	GT_CHECK_EQ(GTArcade::ShearCells(99), GTArcade::ShearCells(GTArcade::kGlyphH - 1));
}

GT_TEST(arcade_brand_layout_is_six_letters_wide_plus_the_slant_and_stays_in_bounds)
{
	const GTArcade::FLayout Upright = GTArcade::LayoutWord(GTArcade::kWordmark, false, false);
	const GTArcade::FLayout PlainItalic = GTArcade::LayoutWord(GTArcade::kWordmark, true, false);
	const GTArcade::FLayout Italic = GTArcade::LayoutWord(GTArcade::kWordmark, true, true);   // the look on the Wall
	GT_CHECK_EQ(Upright.WidthCells, 6 * GTArcade::kAdvance - 1);
	GT_CHECK_EQ(PlainItalic.WidthCells, Upright.WidthCells + GTArcade::kItalicShear);
	GT_CHECK_EQ(Italic.WidthCells, 6 * GTArcade::kBoldAdvance - 1 + GTArcade::kItalicShear);
	GT_CHECK_EQ(Italic.HeightCells, 7);
	GT_CHECK_EQ(PlainItalic.LitCells, Upright.LitCells);   // shearing moves cells, it never adds or drops one
	GT_CHECK(Italic.LitCells > Upright.LitCells);            // bold adds cells
	int Sum = 0;
	for (const GTArcade::FRun& R : Italic.Runs)
	{
		GT_CHECK(R.Len >= 1 && R.X >= 0 && R.Y >= 0 && R.Y < GTArcade::kGlyphH && R.X + R.Len <= Italic.WidthCells);
		Sum += R.Len;
	}
	GT_CHECK_EQ(Sum, Italic.LitCells);
	GT_CHECK_EQ(GTABCells(Italic).size(), static_cast<size_t>(Italic.LitCells));   // no two runs overlap
}

GT_TEST(arcade_brand_italic_moves_the_top_of_a_letter_right_of_its_foot)
{
	// The A: its top row has cells 1..3, its bottom row 0 and 4. Italic puts the top row 2 cells right, the bottom row where it was.
	const GTArcade::FLayout Up = GTArcade::LayoutWord("A", false, false);
	const GTArcade::FLayout It = GTArcade::LayoutWord("A", true, false);
	const std::set<std::pair<int, int>> U = GTABCells(Up), I = GTABCells(It);
	GT_CHECK(U.count({ 1, 0 }) && U.count({ 2, 0 }) && U.count({ 3, 0 }));
	GT_CHECK(I.count({ 3, 0 }) && I.count({ 4, 0 }) && I.count({ 5, 0 }));
	GT_CHECK(!I.count({ 1, 0 }));
	GT_CHECK(U.count({ 0, 6 }) && U.count({ 4, 6 }));
	GT_CHECK(I.count({ 0, 6 }) && I.count({ 4, 6 }));   // the foot does not move
}

GT_TEST(arcade_brand_bold_doubles_the_verticals_and_never_touches_the_next_letter)
{
	const std::set<std::pair<int, int>> Plain = GTABCells(GTArcade::LayoutWord("D", false, false));
	const std::set<std::pair<int, int>> Bold = GTABCells(GTArcade::LayoutWord("D", false, true));
	GT_CHECK(Plain.count({ 0, 3 }) && Plain.count({ 4, 3 }) && !Plain.count({ 1, 3 }));
	GT_CHECK(Bold.count({ 0, 3 }) && Bold.count({ 1, 3 }) && Bold.count({ 4, 3 }) && Bold.count({ 5, 3 }));   // a 2-cell stroke each side
	GT_CHECK(!Bold.count({ 2, 3 }) && !Bold.count({ 3, 3 }));                                                   // the counter stays open
	for (const std::pair<int, int>& Cell : Plain) { GT_CHECK_MSG(Bold.count(Cell) == 1, "plain cell (%d,%d) lost by bold", Cell.first, Cell.second); }
	// Two letters: the last bold column of the first is at most GlyphW - 1, so the gap column before the next letter is always empty.
	const GTArcade::FLayout Pair = GTArcade::LayoutWord("DD", false, true);
	const std::set<std::pair<int, int>> Cells = GTABCells(Pair);
	for (int Row = 0; Row < GTArcade::kGlyphH; ++Row) { GT_CHECK(!Cells.count({ GTArcade::kGlyphW + GTArcade::kBoldExtra, Row })); }
}

GT_TEST(arcade_brand_a_missing_glyph_is_a_gap_not_a_crash)
{
	const GTArcade::FLayout L = GTArcade::LayoutWord("A?E", false, false);
	GT_CHECK_EQ(L.WidthCells, 3 * GTArcade::kAdvance - 1);
	const std::set<std::pair<int, int>> Cells = GTABCells(L);
	for (int Row = 0; Row < GTArcade::kGlyphH; ++Row) { for (int Col = GTArcade::kAdvance; Col < 2 * GTArcade::kAdvance; ++Col) { GT_CHECK(!Cells.count({ Col, Row })); } }
	GT_CHECK(GTArcade::LayoutWord("", true).Runs.empty());
}
