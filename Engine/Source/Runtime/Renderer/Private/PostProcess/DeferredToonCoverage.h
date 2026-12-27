#pragma once

#include "ScreenPass.h"

class FViewInfo;
struct FDeferredToonOutlineInk;
struct FToonStructureView;
class FSceneTextureUniformParameters;
class FDeferredToonVolumeSceneProxy;

FVector2f GetToonEnvironmentSettings();
float GetToonFarColorInk();
#if WITH_EDITOR
float GetToonMirrorWindowPixels();
#endif
uint32 GetToonFarStructureMode(const FViewInfo& View);

struct FToonCoverageProjection
{
    TArray<FVector4f> Segments;
    TArray<FUintVector2> Runs;
    TArray<FVector4f> Patches; // Homogeneous screen origin, step, up and attributes per projected row.
    FVector2f RowThresholds = FVector2f::ZeroVector;
    uint32 RowMode = 0;
    float RowOverlap = 0;
    TArray<uint32> TileData;
    uint32 TilesX = 0;
    uint32 Mode = 0;
    float MaxWidth = 0;
};

void ProjectToonCoverage(const FViewInfo& View, FToonStructureView& Entry,
    TConstArrayView<FVector4f> Rows, TConstArrayView<FVector2f> Section);

FScreenPassTextureSlice AddToonCoveragePass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    FScreenPassTextureSlice Scene, TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures,
    FRDGTextureRef Features, FRDGTextureRef Regions, FDeferredToonOutlineInk* Ink,
    const FScreenPassTextureSlice& BeforeInk, TConstArrayView<FDeferredToonVolumeSceneProxy*> WindowStyles);
