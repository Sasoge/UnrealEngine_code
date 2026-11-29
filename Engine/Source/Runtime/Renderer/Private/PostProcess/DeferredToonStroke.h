#pragma once
#include "ScreenPass.h"
class FViewInfo;
uint32 GetDeferredToonStrokeSources(const FViewInfo& View);
FScreenPassTextureSlice DrawDeferredToonStrokePreview(FRDGBuilder& GraphBuilder,const FViewInfo& View,
    const FScreenPassTextureSlice& Input, FRDGTextureRef Features, FRDGTextureRef Layers, FRDGTextureRef TextureGuide);
