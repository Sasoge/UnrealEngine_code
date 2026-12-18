#pragma once

#include "ScreenPass.h"

class FViewInfo;
struct FDeferredToonOutlineInk;
struct FToonStructureView;
class FSceneTextureUniformParameters;

struct FToonCoverageProjection
{
    TArray<FVector4f> Segments;
    TArray<FUintVector2> Runs;
    TArray<uint32> TileData;
    uint32 TilesX = 0;
    uint32 Mode = 0;
    float MaxWidth = 0;
};

void ProjectToonCoverage(const FViewInfo& View, FToonStructureView& Entry,
    TConstArrayView<FVector4f> Rows, TConstArrayView<FVector2f> Section);

FScreenPassTextureSlice AddToonCoveragePass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    FScreenPassTextureSlice Scene, TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures,
    FRDGTextureRef Features, FRDGTextureRef Regions, FDeferredToonOutlineInk* Ink);
