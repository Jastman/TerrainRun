#pragma once

// Ground Truth UI (WS6, gt-ui): sample data for the UI gallery (-GTUIGallery). Plain C++, tested. Everything here is SAMPLE
// DATA: fictional aircraft numbers and a made-up fjord-shaped route, never presented as a result. The gallery tags every frame
// "GALLERY SAMPLE DATA".

#include <string>
#include <vector>

#include "UI/GTUILogic.h"

namespace GTUI
{
	struct FGalleryFrame
	{
		std::string Name;          // file name stem, e.g. "01_wall"
		FGTFlowSnapshot Snapshot;
		FGTUIExtras Extras;
		/** Seconds of animation to run before the picture is taken (entrances settled, gauge settled). */
		float SettleSeconds = 1.5f;
	};

	/** Every frame the gallery cycles, in order. */
	std::vector<FGalleryFrame> BuildGalleryFrames();
}
