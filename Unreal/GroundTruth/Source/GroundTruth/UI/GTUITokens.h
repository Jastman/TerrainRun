#pragma once

// Ground Truth UI (WS6, gt-ui): design tokens from the storyboard "UI system" section. Plain C++, no Unreal types, so the exact
// values are tested without the editor. The Unreal side converts these with GTUIToLinear (GTUIPainter.cpp).
//
//   Night  #070B10  page and sim          Amber #FFB13B  you, actions
//   Cyan   #3FE0D2  hidden, safe          Red   #FF4A57  seen, danger
//   Glass  64% Night, 6 px blur           (everything else is white or grey)
//
// All sizes below are in DESIGN PIXELS on a 1920 x 1080 canvas. The painter scales the canvas to the viewport (letterboxed,
// never stretched). 1 cqw of the storyboard is 19.2 design pixels.

#include <cstdint>

namespace GTUI
{
	struct FRgba
	{
		float R = 0.0f, G = 0.0f, B = 0.0f, A = 1.0f;
	};

	/** 0xRRGGBB in sRGB, with an alpha. */
	constexpr FRgba Hex(uint32_t Rgb, float Alpha = 1.0f)
	{
		return FRgba{ static_cast<float>((Rgb >> 16) & 0xFF) / 255.0f, static_cast<float>((Rgb >> 8) & 0xFF) / 255.0f, static_cast<float>(Rgb & 0xFF) / 255.0f, Alpha };
	}
	constexpr FRgba WithAlpha(FRgba C, float Alpha) { return FRgba{ C.R, C.G, C.B, C.A * Alpha }; }

	inline constexpr uint32_t kNightHex = 0x070B10;
	inline constexpr uint32_t kAmberHex = 0xFFB13B;
	inline constexpr uint32_t kCyanHex = 0x3FE0D2;
	inline constexpr uint32_t kRedHex = 0xFF4A57;
	/** The pale blue edge that marks anything read from a tile (metadata card, picked structure). */
	inline constexpr uint32_t kTileBlueHex = 0x7FB2FF;

	inline constexpr FRgba Night = Hex(kNightHex);
	inline constexpr FRgba Amber = Hex(kAmberHex);
	inline constexpr FRgba Cyan = Hex(kCyanHex);
	inline constexpr FRgba Red = Hex(kRedHex);
	inline constexpr FRgba TileBlue = Hex(kTileBlueHex);
	/** Correct input in the TARGET ACQUISITION ring (Jake, 2026-11-13: green for right, red for wrong). Used nowhere else. */
	inline constexpr FRgba Green = Hex(0x3DDC84);
	/** The slot to press now in the TARGET ACQUISITION ring (Jake, 2026-11-28: "highlight one i should press in yellow"). Used nowhere else. */
	inline constexpr FRgba Yellow = Hex(0xFFE14D);
	inline constexpr FRgba White = Hex(0xFFFFFF);
	/** Body text on dark glass (storyboard #e1eaf1) and the muted label grey (#a6b8c6). */
	inline constexpr FRgba Text = Hex(0xE1EAF1);
	inline constexpr FRgba Label = Hex(0xA6B8C6);
	inline constexpr FRgba Mute = Hex(0x8DA1B1);

	/** Glass: Night at 64 percent, a 6 px blur, a hairline of white at 16 percent. */
	inline constexpr float kGlassAlpha = 0.64f;
	inline constexpr float kGlassBlurStrength = 6.0f;
	inline constexpr FRgba GlassFill = Hex(kNightHex, kGlassAlpha);
	inline constexpr FRgba GlassEdge = Hex(0xFFFFFF, 0.16f);
	/** The red glass of the lock banner (storyboard rgba(60,8,14,.7)). */
	inline constexpr FRgba GlassFillDanger = FRgba{ 60.0f / 255.0f, 8.0f / 255.0f, 14.0f / 255.0f, 0.70f };
	/** Prompt pill: Night at 74 percent with a white edge at 28 percent. */
	inline constexpr FRgba PillFill = Hex(kNightHex, 0.74f);
	inline constexpr FRgba PillEdge = Hex(0xFFFFFF, 0.28f);

	// Canvas and layout.
	inline constexpr float kDesignWidth = 1920.0f;
	inline constexpr float kDesignHeight = 1080.0f;
	/** Edge margin (storyboard 2.5 to 3 cqw). */
	inline constexpr float kMargin = 54.0f;
	/** Bottom band that belongs to the engine's credit widget (Cesium for Unreal draws the data credits there; Google's must stay visible
	 *  if Google tiles are ever on, and no other logo may overlap them). Nothing of ours is drawn inside it. The real band measured from a
	 *  flow picture is about 50 px tall at 1080; 72 leaves room. */
	inline constexpr float kCreditKeepOutPx = 72.0f;
	/** Above the credit band: the ILLUSTRATIVE disclaimer on its own line (kDisclaimerY), and above that up to three small low-contrast lines
	 *  of data attribution (kFooterPx). Screen content stays above kContentBottom so it never overlaps them. */
	inline constexpr float kDisclaimerY = 980.0f;     // top of the one disclaimer line (22 px type)
	inline constexpr float kAttributionBottom = 976.0f;
	inline constexpr float kFooterPx = 16.0f;
	inline constexpr float kFooterLine = 19.0f;
	inline constexpr int kFooterMaxLines = 3;
	inline constexpr float kContentBottom = 910.0f;
	inline constexpr float kPanelRadius = 8.0f;

	// Type. Minimum text size at 1080 lines: a 3 m viewing distance with a typical 55 inch wall needs more than the storyboard's
	// smallest mock sizes, so nothing is drawn below kMinTextPx and body text is kBodyPx or more. gt.UI.TextScale multiplies all.
	inline constexpr float kMinTextPx = 22.0f;
	inline constexpr float kLabelPx = 22.0f;     // mono, small caps, spaced wide
	inline constexpr float kBodyPx = 30.0f;      // the one sentence a brief needs
	inline constexpr float kReadoutPx = 28.0f;   // mono readouts
	inline constexpr float kLabelTracking = 0.14f;  // em

	// Timings (seconds). Every entrance is an ease-out; nothing bounces.
	inline constexpr float kEnterSeconds = 0.55f;
	inline constexpr float kEnterStagger = 0.07f;
	inline constexpr float kEnterRisePx = 26.0f;
	inline constexpr float kGaugeHalfLifeSeconds = 0.05f;
	inline constexpr float kSeenBlendHalfLifeSeconds = 0.12f;
	inline constexpr float kPulseSeconds = 2.2f;
}
