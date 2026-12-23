#pragma once

#include "ScreenPass.h"

class FViewInfo;
class FSceneTextureUniformParameters;
class FDeferredToonVolumeSceneProxy;
struct FDeferredToonHistoryKey;
struct FDeferredToonReflectionHistory;

// Scoped to one view and RDG invocation. All entries sample the same input textures.
struct FDeferredToonReflectionCache
{
    struct FEntry
    {
        bool bRegion;
        FVector4f Settings;
        uint32 Style;
        uint32 ProviderFlags;
        const FDeferredToonReflectionHistory* Previous;
        FRDGTextureRef State;
        FRDGTextureRef FilteredColor;
        TSharedPtr<FDeferredToonReflectionHistory> Next;
    };
    TArray<FEntry> Entries;
    FRDGBufferSRVRef ReceiverRects = nullptr;
};

// Scene-linear filtered RGB with stabilized luminance; alpha packs the hard band
// and a history-accepted flag. Never used as a Lumen tracing or GI input.
// Fullscreen reflection diagnostics pass bAllowReceiverCull=false so they retain
// data outside the normal output's receiver mask.
FRDGTextureRef AddDeferredToonReflectionStabilizationPass(FRDGBuilder& GraphBuilder,
    const FViewInfo& View, const FScreenPassTexture& Input,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures,
    const FDeferredToonVolumeSceneProxy& Volume, const FDeferredToonHistoryKey& HistoryKey, bool bAllowReceiverCull, FDeferredToonReflectionCache& Cache, FRDGTextureRef& OutFilteredColor);
