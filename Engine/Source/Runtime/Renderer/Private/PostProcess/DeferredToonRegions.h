#pragma once

#include "CoreMinimal.h"
#include "ScreenPass.h"

class FDeferredToonVolumeSceneProxy;
class FViewInfo;
struct FDeferredToonDistanceViewData;

// Legacy overlays retain their order. Region styles follow them, with one
// representative per shared profile and a separate lightweight coverage list.
struct FDeferredToonRegionPlan
{
    TArray<FDeferredToonVolumeSceneProxy*> ShadingVolumes;
    TArray<uint32> StyleIndices; // 0 = ordinary overlay, otherwise one-based shading index.
    TArray<FVector4f> RegionRows;
    TArray<FVector4f> RegionBounds; // Conservative absolute-world min/max, two rows per region.
    TSet<const FDeferredToonVolumeSceneProxy*> FarRegions;
    TSet<uint32> FarOnlyStyles;
    FVector4f ProfileDistances = FVector4f(0, 0, 0, 0); // XYZ in cm, W enables per-surface distance.
    const FDeferredToonDistanceViewData* DistanceProfile = nullptr; // Owned by this view family.
    bool bMayShadeFar = false;
    uint32 LayoutHash = 0;
};

FDeferredToonRegionPlan BuildDeferredToonRegionPlan(TConstArrayView<FDeferredToonVolumeSceneProxy*> Volumes, bool bAllowRegions);
void ClassifyDeferredToonRegionDetail(FDeferredToonRegionPlan& Plan, TConstArrayView<FDeferredToonVolumeSceneProxy*> Volumes,
    const FViewInfo& View);
bool IsDeferredToonRegionDetailPreviewEnabled();
FScreenPassTextureSlice DrawDeferredToonRegionDetail(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    const FScreenPassTexture& Input, FRDGTextureRef Selection);
FRDGTextureRef AddDeferredToonRegionSelection(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    const FScreenPassTexture& Input, const FDeferredToonRegionPlan& Plan);
