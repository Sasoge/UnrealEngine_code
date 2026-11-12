#pragma once

#include "ScreenPass.h"

class FViewInfo;
class FSceneTextureUniformParameters;
class FDeferredToonVolumeSceneProxy;

// Frame-local RDG inputs retained across TSR and tonemapping. Labels remain at
// primary resolution; an independent coverage TAA reconstructs the output mask.
struct FDeferredToonOutlineInputs
{
    FScreenPassTexture Features;
    FScreenPassTexture RawMask;
    FRDGBufferRef StyleBuffer = nullptr;
    uint32 SettingsHash = 0;
    bool bTemporal = false;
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

// Called before the main temporal upscaler, while primary jitter is intact.
void AddDeferredToonOutlineMaskPass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    FDeferredToonOutlineInputs& Inputs);

FScreenPassTextureSlice AddDeferredToonOutlinePasses(
    FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTextureSlice& SceneColor,
    const FDeferredToonOutlineInputs& Inputs);
