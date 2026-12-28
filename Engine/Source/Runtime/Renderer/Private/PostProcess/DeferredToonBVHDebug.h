#pragma once
#if WITH_EDITOR
#include "ScreenPass.h"

class FSceneTextureUniformParameters;
class FVirtualShadowMapArray;
struct FDeferredToonOutlineInk;
bool IsToonGlobalSDFDebugRequested();
bool ShouldAllowToonMirrorInkUAV(const FViewInfo& View, bool bCoveragePreview);
void InvalidateToonMeshShadowTiles(const FSceneInterface* Scene);
bool IsToonSDFObjectGridRequested(const FSceneInterface* Scene);
FScreenPassTextureSlice AddToonBVHDebugPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FScreenPassTextureSlice Input,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> Textures, const FVirtualShadowMapArray* ShadowMaps, int32 ViewIndex,
    FRDGTextureRef RegionSelection, FDeferredToonOutlineInk& OutlineInk);
#endif
