// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/IntPoint.h"
#include "Math/UnrealMathUtility.h"

#if WITH_EDITOR
/** Editor scene textures are shared across scenes. Compare complete frames, never individual views. */
class FEditorSceneTextureShrink
{
public:
	FIntPoint Update(uint64 Frame, FIntPoint Request, FIntPoint LastExtent, bool bCapture, double Now, double Delay)
	{
		FIntPoint RetainedExtent = LastExtent;
		if (Frame != CurrentFrame)
		{
			// Capture-only frames must not evict an idle viewport. A pause is not evidence of stability.
			// A throttled viewport can skip engine frames. Use elapsed time, with enough slack for
			// sub-frame delays to still complete at normal editor frame rates.
			if (!bHadViewport || Frame < CurrentFrame || Now - LastTime > FMath::Max(1.0, Delay))
			{
				Candidate = FIntPoint::ZeroValue;
			}
			else if (FrameMax != Candidate)
			{
				Candidate = FrameMax;
				StableSince = Now;
			}
			else if (Now - StableSince >= Delay && Request.ComponentMax(Candidate) == Candidate)
			{
				RetainedExtent = Candidate;
			}

			CurrentFrame = Frame;
			LastTime = Now;
			FrameMax = FIntPoint::ZeroValue;
			bHadViewport = false;
		}

		FrameMax = FrameMax.ComponentMax(Request);
		bHadViewport |= !bCapture;
		return RetainedExtent.ComponentMax(Request);
	}

private:
	uint64 CurrentFrame = 0;
	double LastTime = 0;
	double StableSince = 0;
	FIntPoint FrameMax = FIntPoint::ZeroValue;
	FIntPoint Candidate = FIntPoint::ZeroValue;
	bool bHadViewport = false;
};
#endif
