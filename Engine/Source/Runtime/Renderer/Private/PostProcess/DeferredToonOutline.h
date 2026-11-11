#pragma once

#include "ScreenPass.h"

class FViewInfo;
class FSceneTextureUniformParameters;
class FDeferredToonVolumeSceneProxy;

inline bool IsDeferredToonOutlineDebug(uint32 DebugView)
{
    return DebugView >= 54u && DebugView <= 58u;
}

FScreenPassTextureSlice AddDeferredToonOutlinePasses(
    FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTextureSlice& SceneColor,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures, FRDGTextureRef Features,
    const TArray<FDeferredToonVolumeSceneProxy*>& Volumes, uint32 DebugView);
