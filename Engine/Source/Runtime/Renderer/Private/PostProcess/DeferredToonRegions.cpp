#include "PostProcess/DeferredToonRegions.h"
#include "DeferredToonVolumeSceneProxy.h"
#include "GlobalShader.h"
#include "RenderGraphUtils.h"
#include "ScenePrivate.h"

namespace
{
    constexpr uint32 RegionStride = 10;
    constexpr int32 RegionTileSize = 16;
    TAutoConsoleVariable<int32> CVarRegionTiles(
        TEXT("r.Toon.DeferredVolumes.RegionTiles"), 1,
        TEXT("0: full region scan; 1: tiled candidates for 8+ regions (default); 2: force tiles for comparison.\n")
        TEXT("Preserves region priority and coverage. Does not affect legacy overlays or MaxVisible."), ECVF_RenderThreadSafe);

    class FDeferredToonRegionTilesCS : public FGlobalShader
    {
    public:
        DECLARE_GLOBAL_SHADER(FDeferredToonRegionTilesCS);
        SHADER_USE_PARAMETER_STRUCT(FDeferredToonRegionTilesCS, FGlobalShader);
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
        {
            return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5)
                && !IsForwardShadingEnabled(Parameters.Platform);
        }
        static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& Environment)
        {
            FGlobalShader::ModifyCompilationEnvironment(Parameters, Environment);
            Environment.SetDefine(TEXT("TOON_BUILD_REGION_TILES"), 1);
        }
        BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
            SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
            SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DepthTexture)
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, RegionBounds)
            SHADER_PARAMETER(uint32, RegionCount)
            SHADER_PARAMETER(FIntPoint, TileOrigin)
            SHADER_PARAMETER(FIntPoint, TileGrid)
            SHADER_PARAMETER(uint32, TileWordCount)
            SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, OutTileMasks)
        END_SHADER_PARAMETER_STRUCT()
    };
    IMPLEMENT_GLOBAL_SHADER(FDeferredToonRegionTilesCS, "/Engine/Private/DeferredToonRegions.usf", "BuildTilesCS", SF_Compute);

    class FDeferredToonRegionPS : public FGlobalShader
    {
    public:
        DECLARE_GLOBAL_SHADER(FDeferredToonRegionPS);
        SHADER_USE_PARAMETER_STRUCT(FDeferredToonRegionPS, FGlobalShader);
        class FTiled : SHADER_PERMUTATION_BOOL("TOON_REGION_TILES");
        using FPermutationDomain = TShaderPermutationDomain<FTiled>;
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
        {
            return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5)
                && !IsForwardShadingEnabled(Parameters.Platform);
        }
        BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
            SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
            SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DepthTexture)
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, RegionData)
            SHADER_PARAMETER(uint32, RegionCount)
            SHADER_PARAMETER(FIntPoint, TileOrigin)
            SHADER_PARAMETER(FIntPoint, TileGrid)
            SHADER_PARAMETER(uint32, TileWordCount)
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, TileMasks)
            RENDER_TARGET_BINDING_SLOTS()
        END_SHADER_PARAMETER_STRUCT()
    };
    IMPLEMENT_GLOBAL_SHADER(FDeferredToonRegionPS, "/Engine/Private/DeferredToonRegions.usf", "MainPS", SF_Pixel);
}

FDeferredToonRegionPlan BuildDeferredToonRegionPlan(TConstArrayView<FDeferredToonVolumeSceneProxy*> Volumes, bool bAllowRegions)
{
    FDeferredToonRegionPlan Plan;
    for (auto* V : Volumes)
    {
        if (!bAllowRegions || !V->bRegionComposition)
        {
            Plan.ShadingVolumes.Add(V);
            Plan.StyleIndices.Add(0);
        }
    }
    if (!bAllowRegions) { return Plan; }
    TMap<FObjectKey, uint32> GroupIndices;
    for (auto* V : Volumes)
    {
        if (!V->bRegionComposition) { continue; }
        uint32* Existing = GroupIndices.Find(V->ShadingGroupKey);
        uint32 StyleIndex;
        if (Existing) { StyleIndex = *Existing; }
        else
        {
            StyleIndex = uint32(Plan.ShadingVolumes.Add(V) + 1);
            Plan.StyleIndices.Add(StyleIndex);
            GroupIndices.Add(V->ShadingGroupKey, StyleIndex);
        }
        const FMatrix44f Inverse(V->GetInverseTransform().ToMatrixWithScale());
        for (int32 Row = 0; Row < 4; ++Row)
        {
            Plan.RegionRows.Add(FVector4f(Inverse.M[Row][0], Inverse.M[Row][1], Inverse.M[Row][2], Inverse.M[Row][3]));
        }
        Plan.RegionRows.Add(FVector4f(FVector3f(V->LocalBoxExtent), V->EdgeFalloff));
        Plan.RegionRows.Add(FVector4f(float(StyleIndex), V->BlendWeight, 0, 0));
        for (int32 Row = 0; Row < 4; ++Row)
        {
            Plan.RegionRows.Add(FVector4f(V->FalloffSamples[Row * 4], V->FalloffSamples[Row * 4 + 1],
                V->FalloffSamples[Row * 4 + 2], V->FalloffSamples[Row * 4 + 3]));
        }
        // The shader evaluates float world transforms. Pad for their rounding,
        // including large-world translations, so broad-phase tests cannot clip
        // an accepted subpixel. The exact oriented box test stays in the PS.
        const double Magnitude = FMath::Max(V->WorldBounds.Min.GetAbsMax(), V->WorldBounds.Max.GetAbsMax());
        const FVector Padding(FMath::Max(1.0, Magnitude * 2.e-6));
        Plan.RegionBounds.Add(FVector4f(FVector3f(V->WorldBounds.Min - Padding), 0));
        Plan.RegionBounds.Add(FVector4f(FVector3f(V->WorldBounds.Max + Padding), 0));
    }
    Plan.LayoutHash = FCrc::MemCrc32(Plan.RegionRows.GetData(), Plan.RegionRows.Num() * sizeof(FVector4f));
    return Plan;
}

FRDGTextureRef AddDeferredToonRegionSelection(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    const FScreenPassTexture& Input, const FDeferredToonRegionPlan& Plan)
{
    if (Plan.RegionRows.IsEmpty()) { return nullptr; }
    const FScreenPassTextureViewport Viewport(Input);
    auto* P = GraphBuilder.AllocParameters<FDeferredToonRegionPS::FParameters>();
    P->View = View.ViewUniformBuffer;
    P->Input = GetScreenPassTextureViewportParameters(Viewport);
    P->DepthTexture = View.GetSceneTextures().Depth.Resolve;
    P->RegionCount = Plan.RegionRows.Num() / RegionStride;
    P->RegionData = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("DeferredToon.RegionData"),
        sizeof(FVector4f), Plan.RegionRows.Num(), Plan.RegionRows.GetData(), Plan.RegionRows.Num() * sizeof(FVector4f)));
    const int32 TileMode = CVarRegionTiles.GetValueOnRenderThread();
    const bool bTiled = TileMode > 0 && (TileMode > 1 || P->RegionCount >= 8);
    if (bTiled)
    {
        RDG_EVENT_SCOPE(GraphBuilder, "DeferredToon Region Tiles");
        P->TileOrigin = Input.ViewRect.Min / RegionTileSize;
        P->TileGrid = FIntPoint::DivideAndRoundUp(Input.ViewRect.Max, RegionTileSize) - P->TileOrigin;
        P->TileWordCount = FMath::DivideAndRoundUp(P->RegionCount, 32u);
        auto* Masks = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32),
            P->TileGrid.X * P->TileGrid.Y * P->TileWordCount), TEXT("DeferredToon.RegionTileMasks"));
        auto* C = GraphBuilder.AllocParameters<FDeferredToonRegionTilesCS::FParameters>();
        C->View = P->View;
        C->Input = P->Input;
        C->DepthTexture = P->DepthTexture;
        C->RegionBounds = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("DeferredToon.RegionBounds"),
            sizeof(FVector4f), Plan.RegionBounds.Num(), Plan.RegionBounds.GetData(), Plan.RegionBounds.Num() * sizeof(FVector4f)));
        C->RegionCount = P->RegionCount;
        C->TileOrigin = P->TileOrigin;
        C->TileGrid = P->TileGrid;
        C->TileWordCount = P->TileWordCount;
        C->OutTileMasks = GraphBuilder.CreateUAV(Masks);
        TShaderMapRef<FDeferredToonRegionTilesCS> ComputeShader(View.ShaderMap);
        FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon Region Tile Candidates (%u regions)", P->RegionCount),
            ComputeShader, C, FIntVector(P->TileGrid.X, P->TileGrid.Y, 1));
        P->TileMasks = GraphBuilder.CreateSRV(Masks);
    }
    auto* Output = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent,
        PF_G32R32F, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.RegionSelection"));
    AddClearRenderTargetPass(GraphBuilder, Output, FLinearColor::Black);
    P->RenderTargets[0] = FRenderTargetBinding(Output, ERenderTargetLoadAction::ELoad);
    FDeferredToonRegionPS::FPermutationDomain Permutation;
    Permutation.Set<FDeferredToonRegionPS::FTiled>(bTiled);
    TShaderMapRef<FDeferredToonRegionPS> Shader(View.ShaderMap, Permutation);
    AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon Region Selection %s (%u regions)", bTiled ? TEXT("Tiled") : TEXT("FullScan"), P->RegionCount),
        View, Viewport, Viewport, Shader, P);
    return Output;
}
