#pragma once

#include "ScreenPass.h"

struct FDeferredToonRegionPlan;
class FViewInfo;
class FSceneTextureUniformParameters;

struct FDeferredToonFarBandHistory
{
    TRefCountPtr<IPooledRenderTarget> State;
    FIntRect Rect;
    uint32 Frame;
    uint32 Settings;
};

FRDGTextureRef AddDeferredToonFarImage(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    const FScreenPassTexture& Input, FRDGTextureRef Selection, const FDeferredToonRegionPlan& Plan,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures, FVector2f Filter, uint32 Preview);
