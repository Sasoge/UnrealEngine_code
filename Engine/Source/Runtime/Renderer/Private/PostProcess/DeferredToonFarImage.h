#pragma once

#include "ScreenPass.h"

struct FDeferredToonRegionPlan;
class FViewInfo;
class FSceneTextureUniformParameters;

struct FDeferredToonFarBandHistory
{
    TRefCountPtr<IPooledRenderTarget> State;
    TRefCountPtr<IPooledRenderTarget> Surface;
    FIntRect Rect;
    uint32 Frame;
    uint32 Settings;
};

struct FDeferredToonFarImage
{
    // Legacy material + band, shaded scene, or filtered albedo + response.
    FRDGTextureRef Color = nullptr;
    FRDGTextureRef Direct = nullptr;
    FRDGTextureRef Features = nullptr;
    FRDGTextureRef Importance = nullptr;
    uint32 StructureMode = 0;
    uint32 StructureHash = 0;
};

FDeferredToonFarImage AddDeferredToonFarImage(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    const FScreenPassTexture& Input, FRDGTextureRef Selection, const FDeferredToonRegionPlan& Plan,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures, FVector2f Filter, uint32 Preview,
    uint32 Mode, FRDGTextureRef Features);
