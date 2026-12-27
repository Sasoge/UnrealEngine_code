#include "PostProcess/DeferredToonRegions.h"
#include "DeferredToonVolumeSceneProxy.h"
#include "DeferredToonDistanceViewData.h"
#include "GlobalShader.h"
#include "RenderGraphUtils.h"
#include "ScenePrivate.h"

namespace
{
    constexpr uint32 RegionStride = 11;
    constexpr int32 RegionTileSize = 16;
    TAutoConsoleVariable<int32> CVarRegionTiles(
        TEXT("r.Toon.DeferredVolumes.RegionTiles"), 1,
        TEXT("0: full region scan; 1: tiled candidates for 8+ regions (default); 2: force tiles for comparison.\n")
        TEXT("Preserves region priority and coverage. Does not affect legacy overlays or MaxVisible."), ECVF_RenderThreadSafe);

    TAutoConsoleVariable<float> CVarRegionDetailDistance(TEXT("r.Toon.DeferredVolumes.RegionDetailDistance"), 0.f,
        TEXT("Distance in cm to the nearest point on a region box for hard AO detail. 0 disables distance LOD."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarRegionDetailHysteresis(TEXT("r.Toon.DeferredVolumes.RegionDetailHysteresis"), 300.f,
        TEXT("Half width in cm of the hard AO near/far switching interval."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarTierTransition(TEXT("r.Toon.DeferredVolumes.RegionTransition"), 0.15f,
        TEXT("Surface mode distance transition half-width as a fraction of each boundary (0-0.5). Zero restores discrete tiers."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarRegionDetailDebug(TEXT("r.Toon.DeferredVolumes.RegionDetailDebug"), 0,
        TEXT("Preview region ownership in normal output: cyan near, green middle, orange far, violet silhouette, black outside."), ECVF_RenderThreadSafe);

    TAutoConsoleVariable<float> CVarRegionFarDistance(TEXT("r.Toon.DeferredVolumes.RegionFarDistance"), 0.f,
        TEXT("Far stylization starts at this box distance in cm. 0 preserves legacy AO LOD. Set above RegionDetailDistance."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarForceTier(TEXT("r.Toon.DeferredVolumes.RegionForceTier"), -1,
        TEXT("-1: by distance, 0: full detail, 1: flat shadows and highlights, 2: filtered diffuse, 3: solid silhouette with an active distance profile."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarSurfaceBoxSize(TEXT("r.Toon.DeferredVolumes.RegionSurfaceBoxSize"), 0.f,
        TEXT("Use surface distance inside regions with both horizontal sides at least this long (cm). 0 disables."), ECVF_RenderThreadSafe);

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
            SHADER_PARAMETER(float, TierTransition)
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
    class FDeferredToonRegionDetailPS : public FGlobalShader
    {
    public:
        DECLARE_GLOBAL_SHADER(FDeferredToonRegionDetailPS);
        SHADER_USE_PARAMETER_STRUCT(FDeferredToonRegionDetailPS, FGlobalShader);
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
        {
            return FDeferredToonRegionPS::ShouldCompilePermutation(Parameters);
        }
        BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
            SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DetailSelection)
            RENDER_TARGET_BINDING_SLOTS()
        END_SHADER_PARAMETER_STRUCT()
    };
    IMPLEMENT_GLOBAL_SHADER(FDeferredToonRegionDetailPS, "/Engine/Private/DeferredToonRegions.usf", "DetailPS", SF_Pixel);
}

#if WITH_EDITOR
// Secondary hits cannot reuse the primary camera's nearest-box distance.
// W < 0 selects per-path distances, otherwise W is a fixed tier.
FVector4f GetToonMirrorDistances(const FViewInfo& View, FVector4f Settings)
{
    const bool bInherit = Settings.W == FDeferredToonVolumeSceneProxy::InheritDistanceTier;
    const auto* Profile = View.Family->GetExtentionData<FDeferredToonDistanceViewData>();
    const int32 Force = FMath::Clamp(CVarForceTier.GetValueOnRenderThread(), -1, 3);
    if (Force >= 0)
    {
        Settings.W = float(bInherit && !Profile ? FMath::Min(Force, 2) : Force);
    }
    else if (bInherit)
    {
        if (Profile) { return FVector4f(Profile->DistancesCm, -1.f); }
        const float Detail = CVarRegionDetailDistance.GetValueOnRenderThread();
        const float Mid = Detail > 0.f ? Detail : 2500.f;
        const float Far = CVarRegionFarDistance.GetValueOnRenderThread();
        return Far > Mid ? FVector4f(Mid, Far, 1.e20f, -1.f) : FVector4f(0, 0, 0, 0);
    }
    return Settings;
}
#endif

float GetDeferredToonTierTransition()
{
    return FMath::Clamp(CVarTierTransition.GetValueOnRenderThread(), 0.f, 0.5f);
}

bool IsDeferredToonRegionDetailPreviewEnabled()
{
    return CVarRegionDetailDebug.GetValueOnRenderThread() != 0;
}

FScreenPassTextureSlice DrawDeferredToonRegionDetail(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    const FScreenPassTexture& Input, FRDGTextureRef Selection)
{
    const auto Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Input, View.GetOverwriteLoadAction(), TEXT("DeferredToon.RegionDetail"));
    auto* P = GraphBuilder.AllocParameters<FDeferredToonRegionDetailPS::FParameters>();
    P->View = View.ViewUniformBuffer;
    P->DetailSelection = Selection;
    P->RenderTargets[0] = Output.GetRenderTargetBinding();
    TShaderMapRef<FDeferredToonRegionDetailPS> Shader(View.ShaderMap);
    const FScreenPassTextureViewport Viewport(Input);
    AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon Region Detail Preview"), View, Viewport, Viewport, Shader, P);
    return FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, FScreenPassTexture(Output));
}

void ClassifyDeferredToonRegionDetail(FDeferredToonRegionPlan& Plan, TConstArrayView<FDeferredToonVolumeSceneProxy*> Volumes,
    const FViewInfo& View)
{
    double Distance = CVarRegionDetailDistance.GetValueOnRenderThread();
    const double Far = CVarRegionFarDistance.GetValueOnRenderThread();
    const auto* Profile = View.Family->GetExtentionData<FDeferredToonDistanceViewData>();
    Plan.DistanceProfile = Profile;
    if (Plan.RegionRows.IsEmpty()) { return; }
    const int32 Force = FMath::Clamp(CVarForceTier.GetValueOnRenderThread(), -1, 3);
    if (Distance <= 0 && (Far > 0 || Force >= 0)) { Distance = 2500.; }
    const bool bThreeTiers = Far > Distance || Force >= 0;
    const double SurfaceSize = CVarSurfaceBoxSize.GetValueOnRenderThread();
    const double Margin = FMath::Clamp(double(CVarRegionDetailHysteresis.GetValueOnRenderThread()), 0., Far > Distance ? FMath::Max(0., FMath::Min(Distance, (Far - Distance) * 0.49)) : FMath::Max(0., Distance));
    const FVector Origin = View.ViewMatrices.GetViewOrigin();
    TMap<FObjectKey, uint8> NewState;
    TSet<uint32> NearStyles;
    int32 Offset = 5;
    for (const auto* Volume : Volumes)
    {
        if (!Volume->bRegionComposition) { continue; }
        FVector4f& Flags = Plan.RegionRows[Offset];
        FVector4f& Distances = Plan.RegionRows[Offset + 5];
        const float Policy = Distances.W;
        const bool bInherit = Policy == FDeferredToonVolumeSceneProxy::InheritDistanceTier;
        Distances.W = 0.f;
        uint8 Tier = 0;
        bool bSurface = false;
        if (Force >= 0)
        {
            Tier = uint8(bInherit && !Profile ? FMath::Min(Force, 2) : Force);
        }
        else if (Policy == FDeferredToonVolumeSceneProxy::AutomaticDistanceTier || (bInherit && Profile))
        {
            if (bInherit) { Distances = FVector4f(Profile->DistancesCm, 0.f); }
            Distances.W = 1.f;
            bSurface = true;
        }
        else if (!bInherit)
        {
            Tier = uint8(Policy);
        }
        else if (Distance > 0)
        {
            const FTransform& Transform = Volume->GetWorldTransform();
            const FVector Extent = Volume->LocalBoxExtent * Transform.GetScale3D().GetAbs();
            const FVector Local = Transform.InverseTransformPositionNoScale(Origin);
            const double DistanceSq = FBox(-Extent, Extent).ComputeSquaredDistanceToPoint(Local);
            const uint8* Previous = View.bCameraCut ? nullptr : View.PrevViewInfo.DeferredToonRegionDetailState.Find(Volume->DebugPreviewKey);
            auto Beyond = [&](double Boundary, uint8 BoundaryTier)
            {
                const double Adjusted = Boundary + (Previous ? (*Previous >= BoundaryTier ? -Margin : Margin) : 0.);
                return DistanceSq > FMath::Square(Adjusted);
            };
            Tier = Far > Distance && Beyond(Far, 2) ? 2 : Beyond(Distance, 1) ? 1 : 0;
            NewState.Add(Volume->DebugPreviewKey, Tier);
            bSurface = Far > Distance && SurfaceSize > 0 && 2 * FMath::Min(Extent.X, Extent.Y) >= SurfaceSize;
            if (bSurface)
            {
                // Legacy surface classification has no silhouette tier.
                Flags.Z = -float(Distance);
                Flags.W = float(Far);
            }
            else if (!bThreeTiers && Tier) { Tier = 4; } // Legacy AO-only detail reduction.
        }
        if (!bSurface) { Flags.Z = Tier; }
        Plan.bMayShadeFar |= bSurface || Tier == 2;
        const bool bFar = Tier > 0 && !bSurface;
        const uint32 Style = uint32(Flags.X);
        if (bFar)
        {
            Plan.FarRegions.Add(Volume);
            Plan.FarOnlyStyles.Add(Style);
        }
        else { NearStyles.Add(Style); }
        Offset += RegionStride;
    }
    for (uint32 Style : NearStyles) { Plan.FarOnlyStyles.Remove(Style); }
    if (View.ViewState && !View.bStatePrevViewInfoIsReadOnly)
    {
        View.ViewState->PrevFrameViewInfo.DeferredToonRegionDetailState = MoveTemp(NewState);
    }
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
        Plan.RegionRows.Add(V->RegionDistanceSettings);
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
    P->TierTransition = Plan.TierTransition;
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
