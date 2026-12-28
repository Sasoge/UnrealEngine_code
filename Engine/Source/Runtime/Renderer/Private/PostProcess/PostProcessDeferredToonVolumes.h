#pragma once

#include "ScreenPass.h"

// [DeferredToon] Pre-tonemap RDG pass interface.
class FScene;
class FDeferredToonVolumeSceneProxy;
class FSceneTextureUniformParameters;
class FViewInfo;
struct FDeferredToonOutlineInk;

struct FDeferredToonVolumePassInputs
{
	FScreenPassTextureSlice SceneColor;
	FScreenPassTexture SceneDepth;
	TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures;
	FDeferredToonOutlineInk* OutlineInk = nullptr;
};

// [DeferredToon] Translates the grouped console index to the stable shader ID used by the
// pre-tonemap volume pass.  Post-processing uses it to present the debug image
// at the final view-family resolution, matching UE's buffer visualization path.
RENDERER_API int32 GetDeferredToonVolumeDebugView();
// Per-view temporary preview can override the CVar without affecting other worlds/captures.
RENDERER_API bool ShouldPresentDeferredToonDebugView(const FViewInfo& View);
// Native SSAO is a shared input. Never change its sampling as boxes enter or leave the frustum.
bool ShouldUseSingleLevelToonSSAO(const FViewInfo& View);
bool NeedsDeferredToonReflectionReceiverMask(const FViewInfo& View, const FScene& Scene);

FScreenPassTextureSlice AddDeferredToonVolumePass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FScene* Scene,
	const FDeferredToonVolumePassInputs& Inputs,
	FRDGTextureRef& OutRegionSelection,
	FRDGTextureRef& OutCoveragePreviewSource);
