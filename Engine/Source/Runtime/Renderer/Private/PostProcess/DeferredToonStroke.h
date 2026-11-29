#pragma once
#include "ScreenPass.h"
class FViewInfo;
FScreenPassTextureSlice DrawDeferredToonStrokePreview(FRDGBuilder& GraphBuilder,const FViewInfo& View,
    const FScreenPassTextureSlice& Input);
