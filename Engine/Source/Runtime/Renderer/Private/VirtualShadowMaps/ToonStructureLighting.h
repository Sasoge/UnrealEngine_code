#pragma once

#include "RenderGraphBlackboard.h"
#include "PostProcess/DeferredToonCoverage.h"
#include "VirtualShadowMaps/ToonVSMReceiver.h"

// Per-view references are valid only in this graph. Never retain a transient
// screen shadow mask shared by sequential deferred light passes.
struct FToonStructureLightInputs
{
    FVector4f SunDirection = FVector4f(0, 0, 0, 0);
    FVector4f SunColor = FVector4f(0, 0, 0, 0);
    FRDGTextureRef LightingChannels = nullptr;
    FRDGTextureRef PackedMask = nullptr;
    FRDGBufferSRVRef GridCounts = nullptr;
    FRDGBufferSRVRef GridIndices = nullptr;
    uint32 MaxGridIndex = 0;
    uint32 SlotCount = 0;
    uint32 LocalCount = 0;
    bool bSupported = false;
};

struct FToonStructureView
{
    FToonVSMReceiverParameters Receivers{};
    FToonStructureLightInputs Lighting;
    FToonCoverageProjection Coverage;
    uint32 Shading = 0;
    FVector2f WidthRange = FVector2f::ZeroVector;
#if WITH_EDITOR
    // Unpadded cross sections, in row order. Mirror rays can hit off-screen rows.
    TArray<FVector2f> PhysicalSections;
#endif
};

struct FToonStructureFrame
{
    TMap<const FViewInfo*, FToonStructureView> Views;
};
RDG_REGISTER_BLACKBOARD_STRUCT(FToonStructureFrame);

FToonStructureView* PrepareToonStructureLighting(FRDGBuilder& GraphBuilder, const FViewInfo& View);
const FToonStructureView* FindToonStructureView(FRDGBuilder& GraphBuilder, const FViewInfo& View);
