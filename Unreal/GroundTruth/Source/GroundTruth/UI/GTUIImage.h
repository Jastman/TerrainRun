#pragma once

// Ground Truth UI (WS6, gt-ui): plain-C++ pixel helper for the logos. The brand files are used unmodified (never recoloured,
// stretched or outlined); the only thing done to them is an area-average reduction in memory, so a 2000 px wide wordmark that
// is drawn 300 px wide does not shimmer (dynamic Slate images have no mip chain). Premultiplied-alpha averaging keeps the edge
// colours from bleeding. Plain C++, tested without the editor.

#include <algorithm>
#include <cstdint>
#include <vector>

namespace GTUI
{
	/** Size to reduce a W x H image to so its width is at most MaxWidth, keeping the aspect ratio. Never enlarges. */
	inline void FitWidth(int W, int H, int MaxWidth, int& OutW, int& OutH)
	{
		if (W <= 0 || H <= 0 || MaxWidth <= 0 || W <= MaxWidth) { OutW = W; OutH = H; return; }
		OutW = MaxWidth;
		OutH = std::max(1, static_cast<int>((static_cast<long long>(H) * MaxWidth + W / 2) / W));
	}

	/** Area-average reduction of straight-alpha 8-bit 4-channel pixels (any channel order). Out has DstW * DstH * 4 bytes.
	 *  Returns false on bad sizes or when asked to enlarge. */
	inline bool DownscaleBox4(const uint8_t* Src, int SrcW, int SrcH, int DstW, int DstH, std::vector<uint8_t>& Out)
	{
		if (!Src || SrcW <= 0 || SrcH <= 0 || DstW <= 0 || DstH <= 0 || DstW > SrcW || DstH > SrcH) { return false; }
		Out.assign(static_cast<size_t>(DstW) * static_cast<size_t>(DstH) * 4u, 0);
		for (int Y = 0; Y < DstH; ++Y)
		{
			const int Y0 = static_cast<int>(static_cast<long long>(Y) * SrcH / DstH);
			const int Y1 = std::max(Y0 + 1, static_cast<int>(static_cast<long long>(Y + 1) * SrcH / DstH));
			for (int X = 0; X < DstW; ++X)
			{
				const int X0 = static_cast<int>(static_cast<long long>(X) * SrcW / DstW);
				const int X1 = std::max(X0 + 1, static_cast<int>(static_cast<long long>(X + 1) * SrcW / DstW));
				double Sum[3] = { 0.0, 0.0, 0.0 };
				double SumA = 0.0;
				const int Count = (X1 - X0) * (Y1 - Y0);
				for (int Sy = Y0; Sy < Y1; ++Sy)
				{
					for (int Sx = X0; Sx < X1; ++Sx)
					{
						const uint8_t* P = Src + (static_cast<size_t>(Sy) * static_cast<size_t>(SrcW) + static_cast<size_t>(Sx)) * 4u;
						const double A = static_cast<double>(P[3]);
						Sum[0] += static_cast<double>(P[0]) * A;
						Sum[1] += static_cast<double>(P[1]) * A;
						Sum[2] += static_cast<double>(P[2]) * A;
						SumA += A;
					}
				}
				uint8_t* D = Out.data() + (static_cast<size_t>(Y) * static_cast<size_t>(DstW) + static_cast<size_t>(X)) * 4u;
				if (SumA > 0.0)
				{
					for (int C = 0; C < 3; ++C) { D[C] = static_cast<uint8_t>(std::min(255.0, Sum[C] / SumA + 0.5)); }
					D[3] = static_cast<uint8_t>(std::min(255.0, SumA / static_cast<double>(Count) + 0.5));
				}
			}
		}
		return true;
	}
}
