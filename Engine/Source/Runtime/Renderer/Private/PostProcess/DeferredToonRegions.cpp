#include "PostProcess/DeferredToonRegions.h"
#include "DeferredToonVolumeSceneProxy.h"
#include "GlobalShader.h"
#include "RenderGraphUtils.h"
#include "ScenePrivate.h"

namespace
{
    constexpr uint32 RegionStride = 10;
    class FDeferredToonRegionPS : public FGlobalShader
    {
    public:
        DECLARE_GLOBAL_SHADER(FDeferredToonRegionPS);
        SHADER_USE_PARAMETER_STRUCT(FDeferredToonRegionPS, FGlobalShader);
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
    auto* Output = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent,
        PF_G32R32F, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.RegionSelection"));
    AddClearRenderTargetPass(GraphBuilder, Output, FLinearColor::Black);
    P->RenderTargets[0] = FRenderTargetBinding(Output, ERenderTargetLoadAction::ELoad);
    TShaderMapRef<FDeferredToonRegionPS> Shader(View.ShaderMap);
    AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon Region Selection (%u regions)", P->RegionCount),
        View, Viewport, Viewport, Shader, P);
    return Output;
}
