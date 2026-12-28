#pragma once

#include "ScreenPass.h"

class FViewInfo;
class FSceneTextureUniformParameters;
class FDeferredToonVolumeSceneProxy;

struct FToonBarHistory
{
    TRefCountPtr<IPooledRenderTarget> Color;
    TRefCountPtr<IPooledRenderTarget> Guide;
    TRefCountPtr<FRDGPooledBuffer> Rows;
    TRefCountPtr<FRDGPooledBuffer> Windows;
    FIntRect DisplayRect;
    FIntRect GuideRect;
    uint32 Frame;
    uint32 Settings;
};

// Display-linear premultiplied ink and continuous coverage. This never enters GI/SSR radiance.
struct FDeferredToonOutlineInk
{
    FScreenPassTexture Texture;
    uint32 SettingsHash = 0;
    // Mirror settings invalidate temporal ink only, not the primary bar/row history.
    uint32 MirrorSettingsHash = 0;
    // Only debug 120 needs the scene color from before inline ink replaces it with a mask.
    FRDGTextureRef CoveragePreviewSource = nullptr;
    bool IsCoveragePreview() const { return CoveragePreviewSource != nullptr; }
    FRDGTextureRef BarGuide = nullptr;
    FRDGBufferRef RowSamples = nullptr;
    FRDGBufferRef WindowSamples = nullptr;
    bool bStabilizeWindowInk = false;
    bool bGuideOnly = false;
};

FScreenPassTextureSlice AddToonCloudOutlinePass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    const FScreenPassTextureSlice& SceneColor, TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures);

FScreenPassTexture AddDeferredToonOutlineInkPass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    FScreenPassTexture SceneColor, const FDeferredToonOutlineInk& Ink);

inline bool IsDeferredToonOutlineDebug(uint32 DebugView)
{
    return DebugView >= 54u && DebugView <= 66u;
}

FScreenPassTextureSlice AddDeferredToonOutlinePasses(
    FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTextureSlice& SceneColor,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures, FRDGTextureRef Features, FRDGTextureRef Layers, FRDGTextureRef TextureAndReflection, FRDGTextureRef TierSelection,
    const TArray<FDeferredToonVolumeSceneProxy*>& Volumes, uint32 DebugView, FDeferredToonOutlineInk* OutInk = nullptr,
    uint32 RegionLayoutHash = 0, FRDGTextureRef FarImportance = nullptr);
