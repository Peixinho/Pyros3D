//============================================================================
// Name        : Easing.cpp
// Author      : Duarte Peixinho
// Version     :
// Copyright   : ;)
// Description : Shared easing curves - see Easing.h
//============================================================================

#include <Pyros3D/Core/Math/Easing.h>

namespace p3d {

	const char* InterpolationModeName(const uchar mode)
	{
		switch (mode)
		{
		case INTERP_STEP:      return "Step";
		case INTERP_EASE_IN:   return "Ease In";
		case INTERP_EASE_OUT:  return "Ease Out";
		case INTERP_EASE_BOTH: return "Ease In/Out";
		case INTERP_BEZIER:    return "Bezier";
		case INTERP_LINEAR:    return "Linear";
		default:
			break;
		}
		static const char* tween[] = {
			"Quad In", "Quad Out", "Quad In/Out", "Cubic In", "Cubic Out", "Cubic In/Out",
			"Quart In", "Quart Out", "Quart In/Out", "Quint In", "Quint Out", "Quint In/Out",
			"Sine In", "Sine Out", "Sine In/Out", "Expo In", "Expo Out", "Expo In/Out",
			"Circ In", "Circ Out", "Circ In/Out", "Back In", "Back Out", "Back In/Out",
			"Elastic In", "Elastic Out", "Elastic In/Out", "Bounce In", "Bounce Out", "Bounce In/Out",
		};
		if (mode >= kInterpolationFirstTweenMode && mode < kInterpolationModeCount)
			return tween[mode - kInterpolationFirstTweenMode];
		return "Linear";
	}

}
