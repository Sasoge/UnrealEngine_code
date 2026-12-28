#pragma once
#if WITH_EDITOR
#include "ScreenPass.h"

class FSceneTextureUniformParameters;
class FVirtualShadowMapArray;
bool IsToonGlobalSDFDebugRequested();
void InvalidateToonMeshShadowTiles(const FSceneInterface* Scene);
bool IsToonSDFObjectGridRequested(const FSceneInterface* Scene);
FScreenPassTextureSlice AddToonBVHDebugPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FScreenPassTextureSlice Input,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> Textures, const FVirtualShadowMapArray* ShadowMaps, int32 ViewIndex,
    FRDGTextureRef RegionSelection);
#endif
