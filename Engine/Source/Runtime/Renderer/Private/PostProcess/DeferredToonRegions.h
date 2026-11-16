#pragma once

#include "CoreMinimal.h"
#include "ScreenPass.h"

class FDeferredToonVolumeSceneProxy;
class FViewInfo;

// Legacy overlays retain their order. Region styles follow them, with one
// representative per shared profile and a separate lightweight coverage list.
struct FDeferredToonRegionPlan
{
    TArray<FDeferredToonVolumeSceneProxy*> ShadingVolumes;
    TArray<uint32> StyleIndices; // 0 = ordinary overlay, otherwise one-based shading index.
    TArray<FVector4f> RegionRows;
    TArray<FVector4f> RegionBounds; // Conservative absolute-world min/max, two rows per region.
    uint32 LayoutHash = 0;
};

FDeferredToonRegionPlan BuildDeferredToonRegionPlan(TConstArrayView<FDeferredToonVolumeSceneProxy*> Volumes, bool bAllowRegions);
FRDGTextureRef AddDeferredToonRegionSelection(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    const FScreenPassTexture& Input, const FDeferredToonRegionPlan& Plan);
