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
    // Filtered albedo + light response before palette shading.
    FRDGTextureRef Color = nullptr;
    FRDGTextureRef Direct = nullptr;
    FRDGTextureRef Importance = nullptr;
    uint32 StructureMode = 0;
    uint32 StructureHash = 0;
};

FDeferredToonFarImage AddDeferredToonFarImage(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    const FScreenPassTexture& Input, FRDGTextureRef Selection, const FDeferredToonRegionPlan& Plan,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures, float FilterRadius, uint32 Preview);
