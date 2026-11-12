#pragma once

#include "ScreenPass.h"

class FViewInfo;
class FSceneTextureUniformParameters;
class FDeferredToonVolumeSceneProxy;

// Frame-local RDG inputs retained across TSR and tonemapping. Labels remain at
// primary resolution; coverage and history are rebuilt at the output resolution.
struct FDeferredToonOutlineInputs
{
    FScreenPassTexture Features;
    FRDGTextureRef Layers = nullptr;
    FRDGTextureRef TextureAndReflection = nullptr;
    TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures;
    TArray<FDeferredToonVolumeSceneProxy*> Volumes;
    uint32 DebugView = 0;
    bool IsValid() const { return Features.IsValid() && !Volumes.IsEmpty(); }
};

inline bool IsDeferredToonOutlineDebug(uint32 DebugView)
{
    return DebugView >= 54u && DebugView <= 66u;
}

FScreenPassTextureSlice AddDeferredToonOutlinePasses(
    FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTextureSlice& SceneColor,
    const FDeferredToonOutlineInputs& Inputs);
