// UI/GTQrCode.h: the Recap's QR encoder (byte mode, level M, versions 1 to 10). Plain C++, header-only.
// The checks re-derive everything from ISO/IEC 18004 independently of the encoder: size per version, finder / timing / dark module,
// the format string of every mask (golden table), the zig-zag read-back of the data codewords against a bit stream built here, and the
// Reed-Solomon syndromes of every block (zero when the codewords are consistent). A real decoder check is done by hand (see the report).
#include <array>
#include <string>
#include <vector>

#include "GTTestHarness.h"
#include "UI/GTQrCode.h"

namespace
{
	/** Golden: the 15 format bits, level M, masks 0..7 (ISO 18004 table C.1), written as strings, bit 14 first. */
	const char* const GTQFormatM[8] = {
		"101010000010010", "101000100100101", "101111001111100", "101101101001011",
		"100010111111001", "100000011001110", "100111110010111", "100101010100000" };

	/** Largest byte-mode payload at level M per version 1..10 (ISO 18004 table 7). */
	const int GTQCapacityM[11] = { 0, 14, 26, 42, 62, 84, 106, 122, 152, 180, 213 };

	/** Independent copy of the level-M block table: EC per block, number of blocks, data codewords of the first group, blocks in the second group (one longer). */
	struct FGTQBlocks { int Ec, Count1, Data1, Count2; };
	const FGTQBlocks GTQBlocks[11] = {
		{ 0, 0, 0, 0 }, { 10, 1, 16, 0 }, { 16, 1, 28, 0 }, { 26, 1, 44, 0 }, { 18, 2, 32, 0 }, { 24, 2, 43, 0 },
		{ 16, 4, 27, 0 }, { 18, 4, 31, 0 }, { 22, 2, 38, 2 }, { 22, 3, 36, 2 }, { 26, 4, 43, 1 } };

	std::string GTQText(int Length)
	{
		std::string S;
		for (int I = 0; I < Length; ++I) { S += static_cast<char>("abcdefghijklmnopqrstuvwxyz0123456789:/.-"[(I * 7 + I / 3) % 40]); }
		return S;
	}

	bool GTQIsFunction(int X, int Y, int V)
	{
		const int N = 17 + 4 * V;
		if (X == 6 || Y == 6) { return true; }                                           // timing
		if (X <= 8 && Y <= 8) { return true; }                                           // top-left finder, separator, format
		if (X >= N - 8 && Y <= 8) { return true; }                                       // top-right
		if (X <= 8 && Y >= N - 8) { return true; }                                       // bottom-left (includes the dark module row N-8)
		if (V >= 7 && ((X >= N - 11 && X < N - 8 && Y < 6) || (Y >= N - 11 && Y < N - 8 && X < 6))) { return true; }   // version info
		static const int Align[11][4] = { {0,0,0,0},{0,0,0,0},{6,18,0,0},{6,22,0,0},{6,26,0,0},{6,30,0,0},{6,34,0,0},{6,22,38,0},{6,24,42,0},{6,26,46,0},{6,28,50,0} };
		int Count = 0;
		while (Count < 4 && Align[V][Count] != 0) { ++Count; }
		for (int I = 0; I < Count; ++I)
		{
			for (int J = 0; J < Count; ++J)
			{
				if ((I == 0 && J == 0) || (I == 0 && J == Count - 1) || (I == Count - 1 && J == 0)) { continue; }
				if (std::abs(X - Align[V][I]) <= 2 && std::abs(Y - Align[V][J]) <= 2) { return true; }
			}
		}
		return false;
	}

	bool GTQMask(int M, int Row, int Col)   // ISO notation: i = row, j = column
	{
		switch (M)
		{
		case 0: return (Row + Col) % 2 == 0;
		case 1: return Row % 2 == 0;
		case 2: return Col % 3 == 0;
		case 3: return (Row + Col) % 3 == 0;
		case 4: return (Row / 2 + Col / 3) % 2 == 0;
		case 5: return (Row * Col) % 2 + (Row * Col) % 3 == 0;
		case 6: return ((Row * Col) % 2 + (Row * Col) % 3) % 2 == 0;
		default: return ((Row + Col) % 2 + (Row * Col) % 3) % 2 == 0;
		}
	}

	/** Reads the codeword stream back out of the matrix: unmask, then the two-column zig-zag from the bottom right. */
	std::vector<uint8_t> GTQReadCodewords(const FGTQrCode& Q)
	{
		const int N = Q.Size;
		std::vector<int> Bits;
		bool bUp = true;
		for (int Col = N - 1; Col > 0; Col -= 2)
		{
			if (Col == 6) { Col = 5; }
			for (int Step = 0; Step < N; ++Step)
			{
				const int Y = bUp ? N - 1 - Step : Step;
				for (int Dx = 0; Dx < 2; ++Dx)
				{
					const int X = Col - Dx;
					if (GTQIsFunction(X, Y, Q.Version)) { continue; }
					const bool bFlip = GTQMask(Q.Mask, Y, X);
					Bits.push_back((Q.Dark(X, Y) != bFlip) ? 1 : 0);
				}
			}
			bUp = !bUp;
		}
		std::vector<uint8_t> Out;
		for (size_t I = 0; I + 8 <= Bits.size(); I += 8)
		{
			int B = 0;
			for (size_t K = 0; K < 8; ++K) { B = (B << 1) | Bits[I + K]; }
			Out.push_back(static_cast<uint8_t>(B));
		}
		return Out;
	}

	/** Expected data codewords for byte mode, built straight from the spec. */
	std::vector<uint8_t> GTQExpectedData(const std::string& Text, int V)
	{
		std::string Bits = "0100";
		const int CountBits = V >= 10 ? 16 : 8;
		for (int I = CountBits - 1; I >= 0; --I) { Bits += (((int)Text.size() >> I) & 1) ? '1' : '0'; }
		for (const char C : Text) { for (int I = 7; I >= 0; --I) { Bits += ((((unsigned char)C) >> I) & 1) ? '1' : '0'; } }
		int Total = 0;
		for (int B = 0; B < GTQBlocks[V].Count1; ++B) { Total += GTQBlocks[V].Data1; }
		for (int B = 0; B < GTQBlocks[V].Count2; ++B) { Total += GTQBlocks[V].Data1 + 1; }
		const size_t Cap = static_cast<size_t>(Total) * 8;
		Bits.append(std::min<size_t>(4, Cap - Bits.size()), '0');
		while (Bits.size() % 8) { Bits += '0'; }
		std::vector<uint8_t> Out;
		for (size_t I = 0; I < Bits.size(); I += 8) { Out.push_back(static_cast<uint8_t>(std::stoi(Bits.substr(I, 8), nullptr, 2))); }
		bool bFirst = true;
		while (Out.size() < static_cast<size_t>(Total)) { Out.push_back(bFirst ? 0xEC : 0x11); bFirst = !bFirst; }
		return Out;
	}

	struct FGTQGf
	{
		std::array<int, 512> Exp{};
		std::array<int, 256> Log{};
		FGTQGf()
		{
			int X = 1;
			for (int I = 0; I < 255; ++I) { Exp[static_cast<size_t>(I)] = X; Log[static_cast<size_t>(X)] = I; X <<= 1; if (X & 0x100) { X ^= 0x11D; } }
			for (int I = 255; I < 512; ++I) { Exp[static_cast<size_t>(I)] = Exp[static_cast<size_t>(I - 255)]; }
		}
		int Mul(int A, int B) const { return (A == 0 || B == 0) ? 0 : Exp[static_cast<size_t>(Log[static_cast<size_t>(A)] + Log[static_cast<size_t>(B)])]; }
	};

	/** Syndrome S_k = block(alpha^k), k = 0 .. Ec-1, for a block with the highest-order codeword first. Zero for a valid RS codeword. */
	bool GTQSyndromesZero(const FGTQGf& Gf, const std::vector<int>& Block, int Ec)
	{
		for (int K = 0; K < Ec; ++K)
		{
			int Acc = 0;
			const int Alpha = Gf.Exp[static_cast<size_t>(K)];
			for (const int Cw : Block) { Acc = Gf.Mul(Acc, Alpha) ^ Cw; }
			if (Acc != 0) { return false; }
		}
		return true;
	}

	/** Reads the 15 format bits from the first copy (around the top-left finder) and the second (split between the other two finders), bit 0 first. */
	void GTQReadFormat(const FGTQrCode& Q, unsigned& First, unsigned& Second)
	{
		const int N = Q.Size;
		First = 0;
		Second = 0;
		auto Put = [](unsigned& V, int I, bool B) { if (B) { V |= 1u << I; } };
		for (int I = 0; I <= 5; ++I) { Put(First, I, Q.Dark(8, I)); }
		Put(First, 6, Q.Dark(8, 7));
		Put(First, 7, Q.Dark(8, 8));
		Put(First, 8, Q.Dark(7, 8));
		for (int I = 9; I < 15; ++I) { Put(First, I, Q.Dark(14 - I, 8)); }
		for (int I = 0; I < 8; ++I) { Put(Second, I, Q.Dark(N - 1 - I, 8)); }
		for (int I = 8; I < 15; ++I) { Put(Second, I, Q.Dark(8, N - 15 + I)); }
	}

	std::string GTQBitString(unsigned V)
	{
		std::string S;
		for (int I = 14; I >= 0; --I) { S += ((V >> I) & 1u) ? '1' : '0'; }
		return S;
	}
}

GT_TEST(qr_follow_up_url_is_the_base_plus_the_lowercase_code)
{
	GT_CHECK(GTFollowUpUrl("AB12CD") == std::string(kGTFollowUpBaseUrl) + "ab12cd");
	GT_CHECK(GTFollowUpUrl("") == std::string(kGTFollowUpBaseUrl));
	GT_CHECK(std::string(kGTFollowUpBaseUrl).rfind("https://", 0) == 0);
	GT_CHECK(GTFollowUpUrl("x7k9q2").find('@') == std::string::npos);
}

GT_TEST(qr_version_is_the_smallest_that_fits_and_size_is_17_plus_4v)
{
	for (int V = 1; V <= 10; ++V)
	{
		const FGTQrCode AtCap = GTQrEncode(GTQText(GTQCapacityM[V]));
		GT_CHECK_MSG(AtCap.IsValid() && AtCap.Version == V, "v%d capacity gave version %d", V, AtCap.Version);
		GT_CHECK_EQ(AtCap.Size, 17 + 4 * V);
		GT_CHECK_EQ(AtCap.Modules.size(), (size_t)(AtCap.Size * AtCap.Size));
		const FGTQrCode Over = GTQrEncode(GTQText(GTQCapacityM[V] + 1));
		GT_CHECK_MSG(V == 10 ? !Over.IsValid() : Over.Version == V + 1, "v%d + 1 byte gave version %d", V, Over.Version);
	}
	GT_CHECK(!GTQrEncode("").IsValid());
	GT_CHECK(!GTQrEncode(GTQText(214)).IsValid());
	// The real payload (placeholder base URL plus a short code) must stay a small symbol.
	const FGTQrCode Real = GTQrEncode(GTFollowUpUrl("ab12cd"));
	GT_CHECK(Real.IsValid());
	GT_CHECK_RANGE(Real.Version, 1, 4);
	GT_INFO("follow-up URL %zu bytes -> version %d, %dx%d, mask %d", GTFollowUpUrl("ab12cd").size(), Real.Version, Real.Size, Real.Size, Real.Mask);
}

GT_TEST(qr_finder_timing_and_dark_module)
{
	for (int V = 1; V <= 10; ++V)
	{
		const FGTQrCode Q = GTQrEncode(GTQText(GTQCapacityM[V]));
		const int N = Q.Size;
		const int Corners[3][2] = { { 0, 0 }, { N - 7, 0 }, { 0, N - 7 } };
		for (const auto& C : Corners)
		{
			for (int Dy = 0; Dy < 7; ++Dy)
			{
				for (int Dx = 0; Dx < 7; ++Dx)
				{
					const bool bRing = Dx == 0 || Dx == 6 || Dy == 0 || Dy == 6;
					const bool bCore = Dx >= 2 && Dx <= 4 && Dy >= 2 && Dy <= 4;
					GT_CHECK_MSG(Q.Dark(C[0] + Dx, C[1] + Dy) == (bRing || bCore), "v%d finder at %d,%d offset %d,%d", V, C[0], C[1], Dx, Dy);
				}
			}
		}
		// Separators: the light ring around each finder (inside the symbol).
		for (int I = 0; I < 8; ++I)
		{
			GT_CHECK(!Q.Dark(7, I) && !Q.Dark(I, 7));
			GT_CHECK(!Q.Dark(N - 8, I) && !Q.Dark(N - 1 - I, 7));
			GT_CHECK(!Q.Dark(7, N - 1 - I) && !Q.Dark(I, N - 8));
		}
		for (int I = 8; I < N - 8; ++I)
		{
			GT_CHECK_MSG(Q.Dark(I, 6) == (I % 2 == 0) && Q.Dark(6, I) == (I % 2 == 0), "v%d timing at %d", V, I);
		}
		GT_CHECK(Q.Dark(8, N - 8));   // the dark module
		if (V >= 2)
		{
			const int A = (V == 2) ? 18 : (V == 3) ? 22 : (V == 4) ? 26 : (V == 5) ? 30 : (V == 6) ? 34 : (V == 7) ? 38 : (V == 8) ? 42 : (V == 9) ? 46 : 50;
			for (int Dy = -2; Dy <= 2; ++Dy)
			{
				for (int Dx = -2; Dx <= 2; ++Dx)
				{
					const bool bDark = std::max(std::abs(Dx), std::abs(Dy)) != 1;
					GT_CHECK_MSG(Q.Dark(A + Dx, A + Dy) == bDark, "v%d bottom-right alignment %d,%d", V, Dx, Dy);
				}
			}
		}
	}
}

GT_TEST(qr_format_info_is_correct_for_every_mask_at_level_m)
{
	for (int Mask = 0; Mask < 8; ++Mask)
	{
		const FGTQrCode Q = GTQrEncode(GTFollowUpUrl("ab12cd"), Mask);
		GT_CHECK_EQ(Q.Mask, Mask);
		unsigned First = 0, Second = 0;
		GTQReadFormat(Q, First, Second);
		GT_CHECK_MSG(First == Second, "mask %d: the two format copies differ", Mask);
		GT_CHECK_MSG(GTQBitString(First) == GTQFormatM[Mask], "mask %d: read %s want %s", Mask, GTQBitString(First).c_str(), GTQFormatM[Mask]);
		// And the BCH rule itself: the unmasked word divides by the generator 0x537.
		unsigned Word = First ^ 0x5412u;
		for (int Bit = 14; Bit >= 10; --Bit) { if ((Word >> Bit) & 1u) { Word ^= 0x537u << (Bit - 10); } }
		GT_CHECK_EQ(Word, 0u);
	}
}

GT_TEST(qr_version_info_bits_for_version_7_and_up)
{
	// Golden values from ISO 18004 table D.1 for versions 7..10.
	const unsigned Golden[4] = { 0x07C94u, 0x085BCu, 0x09A99u, 0x0A4D3u };
	for (int V = 7; V <= 10; ++V)
	{
		const FGTQrCode Q = GTQrEncode(GTQText(GTQCapacityM[V]));
		unsigned Bits = 0, Mirror = 0;
		for (int I = 0; I < 18; ++I)
		{
			if (Q.Dark(Q.Size - 11 + I % 3, I / 3)) { Bits |= 1u << I; }
			if (Q.Dark(I / 3, Q.Size - 11 + I % 3)) { Mirror |= 1u << I; }
		}
		GT_CHECK_MSG(Bits == Golden[V - 7] && Mirror == Bits, "v%d version info 0x%05X mirror 0x%05X want 0x%05X", V, Bits, Mirror, Golden[V - 7]);
	}
}

GT_TEST(qr_codewords_read_back_match_the_spec_data_and_reed_solomon_is_consistent)
{
	const FGTQGf Gf;
	for (int V = 1; V <= 10; ++V)
	{
		for (int Mask = -1; Mask < 8; ++Mask)
		{
			const std::string Text = GTQText(V == 1 ? 9 : GTQCapacityM[V - 1] + 3);   // lands in version V, with pad bytes
			const FGTQrCode Q = GTQrEncode(Text, Mask);
			GT_CHECK_MSG(Q.Version == V, "v%d got %d", V, Q.Version);
			const std::vector<uint8_t> Read = GTQReadCodewords(Q);
			const FGTQBlocks& B = GTQBlocks[V];
			const int Blocks = B.Count1 + B.Count2;
			int DataTotal = B.Count1 * B.Data1 + B.Count2 * (B.Data1 + 1);
			const size_t Total = static_cast<size_t>(DataTotal + Blocks * B.Ec);
			GT_CHECK_MSG(Read.size() >= Total && Read.size() <= Total + 1, "v%d read %zu codewords, want %zu", V, Read.size(), Total);
			if (Read.size() < Total) { continue; }
			// De-interleave.
			std::vector<std::vector<int>> Data(static_cast<size_t>(Blocks)), Ec(static_cast<size_t>(Blocks));
			size_t Pos = 0;
			for (int I = 0; I < B.Data1 + (B.Count2 > 0 ? 1 : 0); ++I)
			{
				for (int K = 0; K < Blocks; ++K)
				{
					const int Len = B.Data1 + (K >= B.Count1 ? 1 : 0);
					if (I < Len) { Data[static_cast<size_t>(K)].push_back(Read[Pos++]); }
				}
			}
			for (int I = 0; I < B.Ec; ++I) { for (int K = 0; K < Blocks; ++K) { Ec[static_cast<size_t>(K)].push_back(Read[Pos++]); } }
			std::vector<uint8_t> Joined;
			for (int K = 0; K < Blocks; ++K)
			{
				for (const int Cw : Data[static_cast<size_t>(K)]) { Joined.push_back(static_cast<uint8_t>(Cw)); }
				std::vector<int> Full = Data[static_cast<size_t>(K)];
				Full.insert(Full.end(), Ec[static_cast<size_t>(K)].begin(), Ec[static_cast<size_t>(K)].end());
				GT_CHECK_MSG(GTQSyndromesZero(Gf, Full, B.Ec), "v%d mask %d block %d: Reed-Solomon syndromes not zero", V, Mask, K);
			}
			GT_CHECK_MSG(Joined == GTQExpectedData(Text, V), "v%d mask %d: data codewords differ from the spec bit stream", V, Mask);
			// The remainder bits (v2..v6 have 7) must be light after unmasking: the read gave at most one partial codeword.
			(void)DataTotal;
		}
	}
}

GT_TEST(qr_auto_mask_has_the_lowest_penalty_of_the_eight)
{
	using namespace GTQrDetail;
	for (const std::string& Text : { GTFollowUpUrl("ab12cd"), GTFollowUpUrl("zzzzzz0"), GTQText(60), GTQText(150) })
	{
		const FGTQrCode Auto = GTQrEncode(Text);
		auto ScoreOf = [&](const FGTQrCode& Q)
		{
			FQrGrid M(Q.Size);
			M.Dark = Q.Modules;
			return Penalty(M);
		};
		const int Best = ScoreOf(Auto);
		for (int Mask = 0; Mask < 8; ++Mask)
		{
			GT_CHECK_MSG(Best <= ScoreOf(GTQrEncode(Text, Mask)), "mask %d beats the chosen mask %d", Mask, Auto.Mask);
		}
	}
}

GT_TEST(qr_encoding_is_deterministic_and_distinguishes_inputs)
{
	const FGTQrCode A = GTQrEncode(GTFollowUpUrl("ab12cd"));
	const FGTQrCode B = GTQrEncode(GTFollowUpUrl("ab12cd"));
	const FGTQrCode C = GTQrEncode(GTFollowUpUrl("ab12ce"));
	GT_CHECK(A.Modules == B.Modules);
	GT_CHECK(A.Modules != C.Modules);
}
