#include "PostProcess/DeferredToonOutline.h"

#include "DeferredToonVolumeSceneProxy.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalRenderResources.h"
#include "PixelShaderUtils.h"
#include "RenderGraphUtils.h"
#include "ScenePrivate.h"
#include "SceneTextureParameters.h"

namespace
{
class FDeferredToonOutlinePS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FDeferredToonOutlinePS);
    SHADER_USE_PARAMETER_STRUCT(FDeferredToonOutlinePS, FGlobalShader);
    class FStage : SHADER_PERMUTATION_INT("OUTLINE_STAGE", 2);
    using FPermutationDomain = TShaderPermutationDomain<FStage>;

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5)
            && !IsForwardShadingEnabled(Parameters.Platform);
    }

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
        SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
        SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneColorTexture)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineFeaturesTexture)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineMaskTexture)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, OutlineStyleBuffer)
        SHADER_PARAMETER(uint32, OutlineStyleCount)
        SHADER_PARAMETER(uint32, OutlineDebugView)
        SHADER_PARAMETER(FVector2f, RenderToDisplayScale)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FDeferredToonOutlinePS, "/Engine/Private/DeferredToonOutline.usf", "MainPS", SF_Pixel);
}

FScreenPassTextureSlice AddDeferredToonOutlinePasses(
    FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTextureSlice& SceneColor,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures, FRDGTextureRef Features,
    const TArray<FDeferredToonVolumeSceneProxy*>& Volumes, uint32 DebugView)
{
    check(Features && !Volumes.IsEmpty());
    const FScreenPassTexture Input = FScreenPassTexture::CopyFromSlice(GraphBuilder, SceneColor);
    const FScreenPassTextureViewport Viewport(Input);
    const FIntPoint DisplaySize = View.GetSecondaryViewRectSize();
    const FVector2f Scale(float(Input.ViewRect.Width()) / FMath::Max(DisplaySize.X, 1),
        float(Input.ViewRect.Height()) / FMath::Max(DisplaySize.Y, 1));

    // IDs are frame-local, one-based, and never interpolated. Disabled boxes still own
    // their pixels: their zero opacity suppresses outlines from underlying boxes.
    TArray<FVector4f, TInlineAllocator<32>> Styles;
    for (const auto* Volume : Volumes)
    {
        const bool bPreview = IsDeferredToonOutlineDebug(DebugView);
        const bool bEnabled = Volume && (Volume->bEnableOutline || bPreview);
        Styles.Add(Volume ? FVector4f(Volume->OutlineColor.R, Volume->OutlineColor.G, Volume->OutlineColor.B,
            bEnabled ? Volume->OutlineOpacity : 0.0f) : FVector4f(0, 0, 0, 0));
        Styles.Add(Volume ? FVector4f(Volume->OutlineWidth, Volume->OutlineDepthThreshold,
            Volume->bOutlineSilhouette ? 1.0f : 0.0f, Volume->bOutlineDiffuseBands ? 1.0f : 0.0f) : FVector4f(0, 0, 0, 0));
    }
    FRDGBufferRef StyleBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("DeferredToon.OutlineStyles"),
        sizeof(FVector4f), Styles.Num(), Styles.GetData(), Styles.Num() * sizeof(FVector4f));
    FRDGTextureRef Mask = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent,
        PF_R8G8, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.OutlineMask"));
    AddClearRenderTargetPass(GraphBuilder, Mask, FLinearColor::Black);
    FScreenPassRenderTarget Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Input,
        ERenderTargetLoadAction::ENoAction, TEXT("DeferredToon.OutlineComposite"));

    for (int32 Stage = 0; Stage < 2; ++Stage)
    {
        auto* P = GraphBuilder.AllocParameters<FDeferredToonOutlinePS::FParameters>();
        P->View = View.ViewUniformBuffer;
        P->Input = GetScreenPassTextureViewportParameters(Viewport);
        P->SceneTextures = SceneTextures;
        P->SceneColorTexture = Input.Texture;
        P->OutlineFeaturesTexture = Features;
        P->OutlineMaskTexture = Stage == 1 ? Mask : GSystemTextures.GetBlackDummy(GraphBuilder);
        P->OutlineStyleBuffer = GraphBuilder.CreateSRV(StyleBuffer);
        P->OutlineStyleCount = Volumes.Num();
        P->OutlineDebugView = DebugView;
        P->RenderToDisplayScale = Scale;
        P->RenderTargets[0] = Stage == 0 ? FRenderTargetBinding(Mask, ERenderTargetLoadAction::ELoad) : Output.GetRenderTargetBinding();
        FDeferredToonOutlinePS::FPermutationDomain Permutation;
        Permutation.Set<FDeferredToonOutlinePS::FStage>(Stage);
        TShaderMapRef<FDeferredToonOutlinePS> Shader(View.ShaderMap, Permutation);
        AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon Outline %s", Stage == 0 ? TEXT("Edges") : TEXT("Composite")),
            View, Viewport, Viewport, Shader, P);
    }
    return FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, FScreenPassTexture(Output));
}
