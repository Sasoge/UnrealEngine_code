#pragma once

#include "ScreenPass.h"

class FViewInfo;
class FSceneTextureUniformParameters;
class FDeferredToonVolumeSceneProxy;
struct FDeferredToonHistoryKey;

// Scene-linear filtered RGB with stabilized luminance; alpha packs the hard band
// and a history-accepted flag. Never used as a Lumen tracing or GI input.
// Fullscreen reflection diagnostics pass bAllowReceiverCull=false so they retain
// data outside the normal output's receiver mask.
FRDGTextureRef AddDeferredToonReflectionStabilizationPass(FRDGBuilder& GraphBuilder,
    const FViewInfo& View, const FScreenPassTexture& Input,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures,
    const FDeferredToonVolumeSceneProxy& Volume, const FDeferredToonHistoryKey& HistoryKey, bool bAllowReceiverCull, FRDGTextureRef& OutFilteredColor);
