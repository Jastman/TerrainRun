#pragma once

// TERRAIN RUN ARCADE branding (the Cesium office cabinet; branch `arcade`, ARCADE.md feature 1). Plain C++, header-only, no Unreal types, tested
// (GroundTruthTests/Test_ArcadeBrand.cpp). The booth product keeps its own title; only arcade screens call this.
//
// The ARCADE wordmark is drawn from a 5 x 7 pixel font (no font asset, so nothing binary to author) and sheared to italic in WHOLE cells: each row
// moves right by a whole number of cells, top rows most, so the slant is a staircase that stays on the pixel grid at any scale.
//
// Cells are laid out as horizontal RUNS (x, y, length) in cell units, origin top left, +y down; the painter turns each run into one rectangle.

#include <cstddef>
#include <string>
#include <vector>

namespace GTArcade
{
	inline constexpr const char* kGameTitle = "TERRAIN RUN ARCADE";   // window title, packaged app name
	inline constexpr const char* kWordmark = "ARCADE";                // drawn in pixel italics beside "RUN"

	inline constexpr int kGlyphW = 5;
	inline constexpr int kGlyphH = 7;
	inline constexpr int kAdvance = kGlyphW + 1;   // one empty column between letters (plain)
	inline constexpr int kBoldExtra = 1;           // bold draws every lit cell twice, one cell apart: verticals 2 cells thick, letters 6 wide
	inline constexpr int kBoldAdvance = kGlyphW + kBoldExtra + 1;
	inline constexpr int kItalicShear = 2;         // the top row sits this many cells right of the bottom row (about 16 degrees on a 5 x 7 letter)

	struct FGlyph { const char* Rows[kGlyphH]; };   // top to bottom, '#' = lit, '.' = empty, each row kGlyphW characters

	/** The glyph for a letter (case-insensitive), or nullptr when the font has none. Only the letters the wordmark needs are drawn so far. */
	inline const FGlyph* FindGlyph(char C)
	{
		static const FGlyph A = { { ".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#" } };
		static const FGlyph R = { { "####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#" } };
		static const FGlyph Cc = { { ".####", "#....", "#....", "#....", "#....", "#....", ".####" } };
		static const FGlyph D = { { "####.", "#...#", "#...#", "#...#", "#...#", "#...#", "####." } };
		static const FGlyph E = { { "#####", "#....", "#....", "####.", "#....", "#....", "#####" } };
		switch (C)
		{
		case 'A': case 'a': return &A;
		case 'R': case 'r': return &R;
		case 'C': case 'c': return &Cc;
		case 'D': case 'd': return &D;
		case 'E': case 'e': return &E;
		default: return nullptr;
		}
	}

	/** How many whole cells a pixel row is moved right for the italic slant: kItalicShear at the top row (0), 0 at the bottom row (kGlyphH - 1). */
	inline int ShearCells(int Row)
	{
		if (Row < 0) { Row = 0; }
		if (Row > kGlyphH - 1) { Row = kGlyphH - 1; }
		return (kItalicShear * (kGlyphH - 1 - Row) + (kGlyphH - 1) / 2) / (kGlyphH - 1);   // rounded: 2 2 1 1 1 0 0 for shear 2
	}

	struct FRun { int X = 0; int Y = 0; int Len = 0; };

	struct FLayout
	{
		std::vector<FRun> Runs;
		int WidthCells = 0;    // including the slant
		int HeightCells = kGlyphH;
		int LitCells = 0;      // sum of run lengths
	};

	/** Lays a word out in cells. Letters the font lacks leave a blank advance (so a missing glyph shows as a gap, never a crash).
	 *  Bold (the default, the look on the Wall) smears each lit cell one cell right; plain is the bare 5 x 7 font. */
	inline FLayout LayoutWord(const std::string& Word, bool bItalic = true, bool bBold = true)
	{
		FLayout Out;
		const int N = static_cast<int>(Word.size());
		if (N == 0) { return Out; }
		const int GlyphW = kGlyphW + (bBold ? kBoldExtra : 0);
		const int Advance = GlyphW + 1;
		Out.WidthCells = N * Advance - 1 + (bItalic ? kItalicShear : 0);
		for (int Row = 0; Row < kGlyphH; ++Row)
		{
			const int Shift = bItalic ? ShearCells(Row) : 0;
			for (int I = 0; I < N; ++I)
			{
				const FGlyph* G = FindGlyph(Word[static_cast<size_t>(I)]);
				if (!G) { continue; }
				const char* Src = G->Rows[Row];
				bool Bits[kGlyphW + kBoldExtra] = {};
				for (int C = 0; C < GlyphW; ++C)
				{
					const bool bHere = C < kGlyphW && Src[C] == '#';
					const bool bBehind = bBold && C >= 1 && Src[C - 1] == '#';
					Bits[C] = bHere || bBehind;
				}
				int Col = 0;
				while (Col < GlyphW)
				{
					if (!Bits[Col]) { ++Col; continue; }
					int End = Col;
					while (End < GlyphW && Bits[End]) { ++End; }
					FRun R;
					R.X = I * Advance + Col + Shift;
					R.Y = Row;
					R.Len = End - Col;
					Out.Runs.push_back(R);
					Out.LitCells += R.Len;
					Col = End;
				}
			}
		}
		return Out;
	}
}
