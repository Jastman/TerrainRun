#pragma once

// QR code encoder for the Recap's "Scan to get your flight" tile. Plain C++20, header-only, no Unreal types, so the plain-C++ tests
// (Source/GroundTruthTests/Test_QrCode.cpp) build it without the editor.
//
// Scope: ISO/IEC 18004 byte mode, error-correction level M, versions 1 to 10 (up to 213 bytes), the version is the smallest that
// fits, the mask is the one with the lowest penalty score. Module = true is dark. Size = 17 + 4 * Version.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

/** The base of the follow-up link: the static Netlify site in Site/ (netlify.toml serves /f/<code> with the same page). The site name
 *  must be created on Netlify exactly as spelled here, or change this one line and rebuild. The link is this base plus the lowercase
 *  short flight code, nothing else: no name, no email, no personal data in the URL. */
inline constexpr const char* kGTFollowUpBaseUrl = "https://terrainrun.netlify.app/f/";

/** The follow-up URL for a short flight code (lowercased). */
inline std::string GTFollowUpUrl(const std::string& ShortCode)
{
	std::string Url = kGTFollowUpBaseUrl;
	for (const char C : ShortCode) { Url += static_cast<char>((C >= 'A' && C <= 'Z') ? (C - 'A' + 'a') : C); }
	return Url;
}

/** An encoded symbol. Size is 0 when the text did not fit (more than 213 bytes) or was empty. */
struct FGTQrCode
{
	int Size = 0;
	int Version = 0;
	int Mask = 0;
	std::vector<uint8_t> Modules;   // row-major, Size * Size, 1 = dark

	bool IsValid() const { return Size > 0; }
	bool Dark(int X, int Y) const { return X >= 0 && Y >= 0 && X < Size && Y < Size && Modules[static_cast<size_t>(Y) * static_cast<size_t>(Size) + static_cast<size_t>(X)] != 0; }
};

namespace GTQrDetail
{
	constexpr int kMinVersion = 1;
	constexpr int kMaxVersion = 10;

	/** Level M: EC codewords per block, then the block structure (count of short blocks, their data length; count of long blocks, data length + 1). */
	struct FBlockInfo { int EcPerBlock; int ShortBlocks; int ShortData; int LongBlocks; };
	inline constexpr std::array<FBlockInfo, kMaxVersion + 1> kBlocks = { {
		{ 0, 0, 0, 0 },
		{ 10, 1, 16, 0 }, { 16, 1, 28, 0 }, { 26, 1, 44, 0 }, { 18, 2, 32, 0 }, { 24, 2, 43, 0 },
		{ 16, 4, 27, 0 }, { 18, 4, 31, 0 }, { 22, 2, 38, 2 }, { 22, 3, 36, 2 }, { 26, 4, 43, 1 } } };

	inline int DataCodewords(int Version)
	{
		const FBlockInfo& B = kBlocks[static_cast<size_t>(Version)];
		return B.ShortBlocks * B.ShortData + B.LongBlocks * (B.ShortData + 1);
	}

	inline int Dimension(int Version) { return 17 + 4 * Version; }

	/** Alignment pattern centre coordinates per version (version 1 has none). */
	inline std::vector<int> AlignmentCoords(int Version)
	{
		static const int Table[kMaxVersion + 1][4] = {
			{ 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { 6, 18, 0, 0 }, { 6, 22, 0, 0 }, { 6, 26, 0, 0 }, { 6, 30, 0, 0 },
			{ 6, 34, 0, 0 }, { 6, 22, 38, 0 }, { 6, 24, 42, 0 }, { 6, 26, 46, 0 }, { 6, 28, 50, 0 } };
		std::vector<int> Out;
		for (int I = 0; I < 4; ++I) { if (Table[Version][I] != 0) { Out.push_back(Table[Version][I]); } }
		return Out;
	}

	// ---- Reed-Solomon over GF(256), polynomial 0x11D -------------------------------------------------------------------------
	inline uint8_t GfMul(uint8_t A, uint8_t B)
	{
		unsigned Z = 0;
		unsigned X = A;
		for (int I = 0; I < 8; ++I)
		{
			if ((B >> I) & 1) { Z ^= X; }
			X <<= 1;
			if (X & 0x100) { X ^= 0x11D; }
		}
		return static_cast<uint8_t>(Z);
	}

	/** Generator polynomial of the given degree (highest-order coefficient first, leading 1 omitted). */
	inline std::vector<uint8_t> RsGenerator(int Degree)
	{
		std::vector<uint8_t> Result(static_cast<size_t>(Degree), 0);
		Result.back() = 1;
		uint8_t Root = 1;
		for (int I = 0; I < Degree; ++I)
		{
			for (size_t J = 0; J < Result.size(); ++J)
			{
				Result[J] = GfMul(Result[J], Root);
				if (J + 1 < Result.size()) { Result[J] ^= Result[J + 1]; }
			}
			Root = GfMul(Root, 0x02);
		}
		return Result;
	}

	inline std::vector<uint8_t> RsRemainder(const std::vector<uint8_t>& Data, const std::vector<uint8_t>& Generator)
	{
		std::vector<uint8_t> Result(Generator.size(), 0);
		for (const uint8_t B : Data)
		{
			const uint8_t Factor = static_cast<uint8_t>(B ^ Result.front());
			Result.erase(Result.begin());
			Result.push_back(0);
			for (size_t I = 0; I < Result.size(); ++I) { Result[I] ^= GfMul(Generator[I], Factor); }
		}
		return Result;
	}

	// ---- the matrix ---------------------------------------------------------------------------------------------------------
	struct FQrGrid
	{
		int Size = 0;
		std::vector<uint8_t> Dark;
		std::vector<uint8_t> Func;

		explicit FQrGrid(int InSize) : Size(InSize), Dark(static_cast<size_t>(InSize) * static_cast<size_t>(InSize), 0), Func(Dark) {}
		size_t Index(int X, int Y) const { return static_cast<size_t>(Y) * static_cast<size_t>(Size) + static_cast<size_t>(X); }
		void SetFunction(int X, int Y, bool bDark)
		{
			if (X < 0 || Y < 0 || X >= Size || Y >= Size) { return; }
			Dark[Index(X, Y)] = bDark ? 1 : 0;
			Func[Index(X, Y)] = 1;
		}
	};

	inline bool BitOf(unsigned Value, int I) { return ((Value >> I) & 1u) != 0; }

	/** The 15 format bits for level M (EC bits 00) and a mask: BCH(15,5), poly 0x537, xor 0x5412. */
	inline unsigned FormatBits(int Mask)
	{
		const unsigned Data = static_cast<unsigned>(Mask);   // (00 << 3) | mask
		unsigned Rem = Data;
		for (int I = 0; I < 10; ++I) { Rem = (Rem << 1) ^ ((Rem >> 9) * 0x537u); }
		return ((Data << 10) | Rem) ^ 0x5412u;
	}

	/** The 18 version bits (version 7 and up): BCH(18,6), poly 0x1F25. */
	inline unsigned VersionBits(int Version)
	{
		unsigned Rem = static_cast<unsigned>(Version);
		for (int I = 0; I < 12; ++I) { Rem = (Rem << 1) ^ ((Rem >> 11) * 0x1F25u); }
		return (static_cast<unsigned>(Version) << 12) | Rem;
	}

	inline void DrawFormat(FQrGrid& M, int Mask)
	{
		const unsigned Bits = FormatBits(Mask);
		const int N = M.Size;
		for (int I = 0; I <= 5; ++I) { M.SetFunction(8, I, BitOf(Bits, I)); }
		M.SetFunction(8, 7, BitOf(Bits, 6));
		M.SetFunction(8, 8, BitOf(Bits, 7));
		M.SetFunction(7, 8, BitOf(Bits, 8));
		for (int I = 9; I < 15; ++I) { M.SetFunction(14 - I, 8, BitOf(Bits, I)); }
		for (int I = 0; I < 8; ++I) { M.SetFunction(N - 1 - I, 8, BitOf(Bits, I)); }
		for (int I = 8; I < 15; ++I) { M.SetFunction(8, N - 15 + I, BitOf(Bits, I)); }
		M.SetFunction(8, N - 8, true);   // the always-dark module
	}

	inline void DrawFunctionPatterns(FQrGrid& M, int Version)
	{
		const int N = M.Size;
		for (int I = 0; I < N; ++I)
		{
			M.SetFunction(6, I, I % 2 == 0);
			M.SetFunction(I, 6, I % 2 == 0);
		}
		const int FinderCentres[3][2] = { { 3, 3 }, { N - 4, 3 }, { 3, N - 4 } };
		for (const auto& C : FinderCentres)
		{
			for (int Dy = -4; Dy <= 4; ++Dy)
			{
				for (int Dx = -4; Dx <= 4; ++Dx)
				{
					const int Dist = std::max(std::abs(Dx), std::abs(Dy));
					M.SetFunction(C[0] + Dx, C[1] + Dy, Dist != 2 && Dist != 4);
				}
			}
		}
		const std::vector<int> Align = AlignmentCoords(Version);
		const int Count = static_cast<int>(Align.size());
		for (int I = 0; I < Count; ++I)
		{
			for (int J = 0; J < Count; ++J)
			{
				if ((I == 0 && J == 0) || (I == 0 && J == Count - 1) || (I == Count - 1 && J == 0)) { continue; }
				for (int Dy = -2; Dy <= 2; ++Dy)
				{
					for (int Dx = -2; Dx <= 2; ++Dx)
					{
						M.SetFunction(Align[static_cast<size_t>(I)] + Dx, Align[static_cast<size_t>(J)] + Dy, std::max(std::abs(Dx), std::abs(Dy)) != 1);
					}
				}
			}
		}
		DrawFormat(M, 0);
		if (Version >= 7)
		{
			const unsigned Bits = VersionBits(Version);
			for (int I = 0; I < 18; ++I)
			{
				const int A = N - 11 + I % 3;
				const int B = I / 3;
				M.SetFunction(A, B, BitOf(Bits, I));
				M.SetFunction(B, A, BitOf(Bits, I));
			}
		}
	}

	/** Zig-zag placement of the codeword bits into the non-function modules. */
	inline void PlaceCodewords(FQrGrid& M, const std::vector<uint8_t>& Codewords)
	{
		const int N = M.Size;
		size_t BitIndex = 0;
		const size_t TotalBits = Codewords.size() * 8;
		for (int Right = N - 1; Right >= 1; Right -= 2)
		{
			if (Right == 6) { Right = 5; }
			for (int Vert = 0; Vert < N; ++Vert)
			{
				for (int J = 0; J < 2; ++J)
				{
					const int X = Right - J;
					const bool bUpward = ((Right + 1) & 2) == 0;
					const int Y = bUpward ? N - 1 - Vert : Vert;
					if (M.Func[M.Index(X, Y)] || BitIndex >= TotalBits) { continue; }
					M.Dark[M.Index(X, Y)] = BitOf(Codewords[BitIndex >> 3], 7 - static_cast<int>(BitIndex & 7)) ? 1 : 0;
					++BitIndex;
				}
			}
		}
	}

	inline bool MaskFlips(int Mask, int X, int Y)
	{
		switch (Mask)
		{
		case 0: return (X + Y) % 2 == 0;
		case 1: return Y % 2 == 0;
		case 2: return X % 3 == 0;
		case 3: return (X + Y) % 3 == 0;
		case 4: return (X / 3 + Y / 2) % 2 == 0;
		case 5: return (X * Y) % 2 + (X * Y) % 3 == 0;
		case 6: return ((X * Y) % 2 + (X * Y) % 3) % 2 == 0;
		default: return ((X + Y) % 2 + (X * Y) % 3) % 2 == 0;
		}
	}

	inline void ApplyMask(FQrGrid& M, int Mask)
	{
		for (int Y = 0; Y < M.Size; ++Y)
		{
			for (int X = 0; X < M.Size; ++X)
			{
				if (!M.Func[M.Index(X, Y)] && MaskFlips(Mask, X, Y)) { M.Dark[M.Index(X, Y)] ^= 1; }
			}
		}
	}

	/** ISO 18004 penalty: runs of five or more (3 + extra), 2 x 2 blocks (3), finder-like 1:1:3:1:1 with four light either side (40), dark balance (10 per 5 percent). */
	inline int Penalty(const FQrGrid& M)
	{
		const int N = M.Size;
		int Total = 0;
		auto At = [&](int A, int B, bool bTransposed) { return M.Dark[bTransposed ? M.Index(B, A) : M.Index(A, B)] != 0; };
		for (int Pass = 0; Pass < 2; ++Pass)
		{
			const bool bT = Pass == 1;
			for (int A = 0; A < N; ++A)
			{
				int Run = 1;
				for (int B = 1; B < N; ++B)
				{
					if (At(A, B, bT) == At(A, B - 1, bT)) { ++Run; }
					else { if (Run >= 5) { Total += 3 + (Run - 5); } Run = 1; }
				}
				if (Run >= 5) { Total += 3 + (Run - 5); }
				// Finder-like patterns on a line padded with four light modules each end.
				std::vector<uint8_t> Line(static_cast<size_t>(N) + 8, 0);
				for (int B = 0; B < N; ++B) { Line[static_cast<size_t>(B) + 4] = At(A, B, bT) ? 1 : 0; }
				static const uint8_t PatA[11] = { 1, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0 };
				static const uint8_t PatB[11] = { 0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1 };
				for (size_t S = 0; S + 11 <= Line.size(); ++S)
				{
					bool bMatchA = true, bMatchB = true;
					for (size_t K = 0; K < 11; ++K)
					{
						if (Line[S + K] != PatA[K]) { bMatchA = false; }
						if (Line[S + K] != PatB[K]) { bMatchB = false; }
					}
					if (bMatchA) { Total += 40; }
					if (bMatchB) { Total += 40; }
				}
			}
		}
		for (int Y = 0; Y + 1 < N; ++Y)
		{
			for (int X = 0; X + 1 < N; ++X)
			{
				const bool C = At(Y, X, false);
				if (C == At(Y, X + 1, false) && C == At(Y + 1, X, false) && C == At(Y + 1, X + 1, false)) { Total += 3; }
			}
		}
		int DarkCount = 0;
		for (const uint8_t D : M.Dark) { DarkCount += D; }
		const int Area = N * N;
		const int Diff = std::abs(DarkCount * 20 - Area * 10);
		const int K = (Diff + Area - 1) / Area - 1;   // whole steps of 5 percent from 50
		if (K > 0) { Total += K * 10; }
		return Total;
	}

	/** Data codewords (mode, count, bytes, terminator, pad) for a version; the caller has checked the text fits. */
	inline std::vector<uint8_t> BuildData(const std::string& Text, int Version)
	{
		std::vector<uint8_t> Bits;
		auto Append = [&](unsigned Value, int Count) { for (int I = Count - 1; I >= 0; --I) { Bits.push_back(BitOf(Value, I) ? 1 : 0); } };
		Append(0x4u, 4);
		Append(static_cast<unsigned>(Text.size()), Version >= 10 ? 16 : 8);
		for (const char C : Text) { Append(static_cast<unsigned>(static_cast<unsigned char>(C)), 8); }
		const size_t CapacityBits = static_cast<size_t>(DataCodewords(Version)) * 8;
		Append(0u, static_cast<int>(std::min<size_t>(4, CapacityBits - Bits.size())));
		while (Bits.size() % 8 != 0) { Bits.push_back(0); }
		std::vector<uint8_t> Out;
		for (size_t I = 0; I < Bits.size(); I += 8)
		{
			unsigned Byte = 0;
			for (size_t K = 0; K < 8; ++K) { Byte = (Byte << 1) | Bits[I + K]; }
			Out.push_back(static_cast<uint8_t>(Byte));
		}
		for (uint8_t Pad = 0xEC; Out.size() < static_cast<size_t>(DataCodewords(Version)); Pad = static_cast<uint8_t>(Pad ^ 0xEC ^ 0x11)) { Out.push_back(Pad); }
		return Out;
	}

	/** Splits into blocks, adds Reed-Solomon, interleaves: the final codeword stream. */
	inline std::vector<uint8_t> AddEcAndInterleave(const std::vector<uint8_t>& Data, int Version)
	{
		const FBlockInfo& Info = kBlocks[static_cast<size_t>(Version)];
		const int BlockCount = Info.ShortBlocks + Info.LongBlocks;
		const std::vector<uint8_t> Generator = RsGenerator(Info.EcPerBlock);
		std::vector<std::vector<uint8_t>> DataBlocks, EcBlocks;
		size_t Offset = 0;
		for (int B = 0; B < BlockCount; ++B)
		{
			const size_t Length = static_cast<size_t>(Info.ShortData + (B >= Info.ShortBlocks ? 1 : 0));
			DataBlocks.emplace_back(Data.begin() + static_cast<std::ptrdiff_t>(Offset), Data.begin() + static_cast<std::ptrdiff_t>(Offset + Length));
			EcBlocks.push_back(RsRemainder(DataBlocks.back(), Generator));
			Offset += Length;
		}
		std::vector<uint8_t> Out;
		const size_t MaxData = static_cast<size_t>(Info.ShortData + (Info.LongBlocks > 0 ? 1 : 0));
		for (size_t I = 0; I < MaxData; ++I)
		{
			for (const auto& Block : DataBlocks) { if (I < Block.size()) { Out.push_back(Block[I]); } }
		}
		for (size_t I = 0; I < static_cast<size_t>(Info.EcPerBlock); ++I)
		{
			for (const auto& Block : EcBlocks) { Out.push_back(Block[I]); }
		}
		return Out;
	}
}

/** Encodes Text (raw bytes) in byte mode at level M. ForceMask 0..7 skips the penalty search (the tests use it); -1 picks the lowest penalty.
 *  Returns an invalid code (Size 0) if Text is empty or longer than 213 bytes. */
inline FGTQrCode GTQrEncode(const std::string& Text, int ForceMask = -1)
{
	using namespace GTQrDetail;
	FGTQrCode Out;
	if (Text.empty()) { return Out; }
	int Version = 0;
	for (int V = kMinVersion; V <= kMaxVersion; ++V)
	{
		const int CountBits = V >= 10 ? 16 : 8;
		if (4 + CountBits + 8 * static_cast<int>(Text.size()) <= DataCodewords(V) * 8) { Version = V; break; }
	}
	if (Version == 0) { return Out; }

	const std::vector<uint8_t> Codewords = AddEcAndInterleave(BuildData(Text, Version), Version);
	FQrGrid Base(Dimension(Version));
	DrawFunctionPatterns(Base, Version);
	PlaceCodewords(Base, Codewords);

	int BestMask = 0, BestPenalty = -1;
	FQrGrid Best = Base;
	for (int Mask = 0; Mask < 8; ++Mask)
	{
		if (ForceMask >= 0 && ForceMask <= 7 && Mask != ForceMask) { continue; }
		FQrGrid Trial = Base;
		ApplyMask(Trial, Mask);
		DrawFormat(Trial, Mask);
		const int Score = Penalty(Trial);
		if (BestPenalty < 0 || Score < BestPenalty) { BestPenalty = Score; BestMask = Mask; Best = Trial; }
	}
	Out.Size = Best.Size;
	Out.Version = Version;
	Out.Mask = BestMask;
	Out.Modules = Best.Dark;
	return Out;
}
