#include "PostProcess/DeferredToonOutline.h"
#include "PostProcess/PostProcessTonemap.h"

#include "DeferredToonVolumeSceneProxy.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalRenderResources.h"
#include "PixelShaderUtils.h"
#include "RenderGraphUtils.h"
#include "ScenePrivate.h"
#include "SceneTextureParameters.h"
#include "Misc/Crc.h"

namespace
{
TAutoConsoleVariable<float> CVarOutlineHistoryWeight(TEXT("r.Toon.DeferredVolumes.OutlineTemporalWeight"), 0.9f,
    TEXT("Maximum continuous outline coverage history weight (0-0.95). Warm-up and motion reduce it. Zero bypasses stabilization. Opaque ink is resolved only after accumulation."), ECVF_RenderThreadSafe);
class FDeferredToonOutlinePS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FDeferredToonOutlinePS);
    SHADER_USE_PARAMETER_STRUCT(FDeferredToonOutlinePS, FGlobalShader);
    class FStage : SHADER_PERMUTATION_INT("OUTLINE_STAGE", 3);
    using FPermutationDomain = TShaderPermutationDomain<FStage>;

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5)
            && !IsForwardShadingEnabled(Parameters.Platform);
    }

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
        SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
        SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Primary)
        SHADER_PARAMETER_STRUCT_INCLUDE(FTonemapperOutputDeviceParameters, OutputDevice)
        SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneColorTexture)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineFeaturesTexture)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineMaskTexture)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineLayersTexture)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineTextureAndReflection)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineHistoryMask)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineHistoryGeometry)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineHistoryFeatures)
        SHADER_PARAMETER(uint32, bOutlineHistoryValid)
        SHADER_PARAMETER(float, OutlineTemporalWeight)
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
    const FDeferredToonOutlineInputs& Inputs)
{
    check(Inputs.IsValid());
    const auto& Volumes = Inputs.Volumes;
    const uint32 DebugView = Inputs.DebugView;
    const FScreenPassTexture Input = FScreenPassTexture::CopyFromSlice(GraphBuilder, SceneColor);
    const FScreenPassTextureViewport Viewport(Input);
    const FIntPoint DisplaySize = Input.ViewRect.Size();
    const FVector2f Scale(float(Inputs.Features.ViewRect.Width()) / FMath::Max(DisplaySize.X, 1),
        float(Inputs.Features.ViewRect.Height()) / FMath::Max(DisplaySize.Y, 1));

    // IDs are frame-local, one-based, and never interpolated. Disabled boxes still own
    // their pixels: their zero opacity suppresses outlines from underlying boxes.
    TArray<FVector4f, TInlineAllocator<32>> Styles;
    bool bTemporal = false;
    uint32 SettingsHash = DebugView;
    for (const auto* Volume : Volumes)
    {
        const bool bPreview = IsDeferredToonOutlineDebug(DebugView);
        const bool bEnabled = Volume && (Volume->bEnableOutline || bPreview);
        Styles.Add(Volume ? FVector4f(Volume->OutlineColor.R, Volume->OutlineColor.G, Volume->OutlineColor.B,
            bEnabled ? Volume->OutlineOpacity : 0.0f) : FVector4f(0, 0, 0, 0));
        bTemporal |= bEnabled && Volume && Volume->bStabilizeOutlines;
        Styles.Add(Volume ? FVector4f(Volume->OutlineWidth, Volume->OutlineDepthThreshold,
            Volume->bOutlineSilhouette ? 1.0f : 0.0f, Volume->bOutlineDiffuseBands ? 1.0f : 0.0f) : FVector4f(0, 0, 0, 0));
        uint32 Sources = Volume ? Volume->AdditionalOutlineSources : 0u;
        if (DebugView >= 59u && DebugView <= 64u) { Sources |= 1u << (DebugView - 59u); }
        Styles.Add(FVector4f(float((Sources & 1u) != 0), float((Sources & 2u) != 0), float((Sources & 4u) != 0), float((Sources & 8u) != 0)));
        Styles.Add(FVector4f(float((Sources & 16u) != 0), float((Sources & 32u) != 0),
            Volume ? Volume->OutlineTextureContrast : 0.15f, Volume && Volume->bStabilizeOutlines ? 1.0f : 0.0f));
        if (Volume)
        {
            SettingsHash = HashCombineFast(SettingsHash, GetTypeHash(Volume->GetStableSortPath()));
            const auto Transform = Volume->GetWorldTransform().ToMatrixWithScale();
            SettingsHash = FCrc::MemCrc32(&Transform, sizeof(Transform), SettingsHash);
            SettingsHash = FCrc::MemCrc32(Volume->LightBandParams.GetData(), sizeof(Volume->LightBandParams), SettingsHash);
            SettingsHash = FCrc::MemCrc32(Volume->LightBandColors.GetData(), sizeof(Volume->LightBandColors), SettingsHash);
            SettingsHash = FCrc::MemCrc32(Volume->SpecularBandParams.GetData(), sizeof(Volume->SpecularBandParams), SettingsHash);
            const float Thresholds[] = { Volume->DirectSpecularThreshold, Volume->DirectSpecularIntensity,
                Volume->MaterialOcclusionStrength, Volume->MaterialOcclusionThreshold, Volume->IndirectOcclusionThreshold,
                Volume->SkyOcclusionStrength, Volume->LumenShortRangeAOStrength, Volume->IndirectDiffuseThreshold,
                Volume->IndirectDiffuseIntensity, Volume->IndirectSpecularIntensity, Volume->ReflectionBandRange,
                Volume->ReflectionDetailRadius, Volume->ShadowTextureWeight };
            const uint32 Modes[] = { Volume->OutputMode, Volume->LightBandCount, Volume->DirectSpecularStyle, Volume->SpecularBandCount,
                Volume->MaterialOcclusionMode, Volume->bHardIndirectOcclusion, Volume->bOverrideSkyOcclusion,
                Volume->bOverrideLumenShortRangeAO, Volume->IndirectDiffuseStyle, Volume->bOverrideIndirectDiffuse,
                Volume->ReflectionStyle, Volume->ReflectionBandCount, Volume->bOnlyTaggedReflections };
            SettingsHash = FCrc::MemCrc32(Thresholds, sizeof(Thresholds), SettingsHash);
            SettingsHash = FCrc::MemCrc32(Modes, sizeof(Modes), SettingsHash);
            SettingsHash = FCrc::MemCrc32(&Volume->ShadowTextureTiling, sizeof(Volume->ShadowTextureTiling), SettingsHash);
            SettingsHash = FCrc::MemCrc32(&Volume->ShadowTextureOffset, sizeof(Volume->ShadowTextureOffset), SettingsHash);
            SettingsHash = FCrc::MemCrc32(&Volume->ShadowTextureVariationParams, sizeof(Volume->ShadowTextureVariationParams), SettingsHash);
            SettingsHash = HashCombineFast(SettingsHash, PointerHash(Volume->ShadowTextureResource.GetReference()));
        }
    }
    SettingsHash = FCrc::MemCrc32(&Scale, sizeof(Scale), SettingsHash);
    SettingsHash = FCrc::MemCrc32(&Inputs.Features.ViewRect, sizeof(FIntRect), SettingsHash);
    SettingsHash = FCrc::MemCrc32(Styles.GetData(), Styles.Num() * sizeof(FVector4f), SettingsHash);
    const float TemporalWeight = FMath::Clamp(CVarOutlineHistoryWeight.GetValueOnRenderThread(), 0.0f, 0.95f);
    bTemporal &= TemporalWeight > 0 && View.ViewState && !View.bIsSceneCapture && !View.bStatePrevViewInfoIsReadOnly;
    const auto* History = bTemporal ? View.PrevViewInfo.DeferredToonOutlineHistory.Get() : nullptr;
    if (!History || View.bCameraCut || View.bPrevTransformsReset || History->FrameNumber + 1 != View.Family->FrameNumber
        || History->ViewRect != Input.ViewRect || History->SettingsHash != SettingsHash || History->Weight != TemporalWeight
        || !History->Mask || !History->Geometry || !History->Features || History->Mask->GetDesc().Extent != Input.Texture->Desc.Extent)
    { History = nullptr; }
    FRDGBufferRef StyleBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("DeferredToon.OutlineStyles"),
        sizeof(FVector4f), Styles.Num(), Styles.GetData(), Styles.Num() * sizeof(FVector4f));
    FRDGTextureRef Mask = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent,
        PF_FloatRGBA, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.OutlineMask"));
    AddClearRenderTargetPass(GraphBuilder, Mask, FLinearColor::Black);
    // Explicitly initialize outside partial view rects, matching the volume color pass.
    FScreenPassRenderTarget Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Input,
        ERenderTargetLoadAction::ELoad, TEXT("DeferredToon.OutlineComposite"));
    AddClearRenderTargetPass(GraphBuilder, Output.Texture, FLinearColor::Black);
    FRDGTextureRef StableMask = Mask, Geometry = nullptr, HistoryFeatures = nullptr;
    if (bTemporal)
    {
        StableMask = GraphBuilder.CreateTexture(Mask->Desc, TEXT("DeferredToon.OutlineStableMask"));
        Geometry = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent, PF_A32B32G32R32F,
            FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.OutlineGeometry"));
        AddClearRenderTargetPass(GraphBuilder, StableMask, FLinearColor::Transparent);
        AddClearRenderTargetPass(GraphBuilder, Geometry, FLinearColor::Transparent);
        HistoryFeatures = GraphBuilder.CreateTexture(Mask->Desc, TEXT("DeferredToon.OutlineDisplayFeatures"));
        AddClearRenderTargetPass(GraphBuilder, HistoryFeatures, FLinearColor::Transparent);
    }
    const auto Black = GSystemTextures.GetBlackDummy(GraphBuilder);

    for (int32 Stage = 0; Stage < 3; ++Stage)
    {
        if (Stage == 1 && !bTemporal) { continue; }
        auto* P = GraphBuilder.AllocParameters<FDeferredToonOutlinePS::FParameters>();
        P->View = View.ViewUniformBuffer;
        P->Input = GetScreenPassTextureViewportParameters(Viewport);
        P->Primary = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Inputs.Features));
        P->OutputDevice = GetTonemapperOutputDeviceParameters(*View.Family);
        P->SceneTextures = Inputs.SceneTextures;
        P->SceneColorTexture = Input.Texture;
        P->OutlineFeaturesTexture = Inputs.Features.Texture;
        P->OutlineMaskTexture = Stage == 0 ? Black : (Stage == 1 || DebugView == 65u ? Mask : StableMask);
        P->OutlineLayersTexture = Inputs.Layers ? Inputs.Layers : Black;
        P->OutlineTextureAndReflection = Inputs.TextureAndReflection ? Inputs.TextureAndReflection : Black;
        P->OutlineHistoryMask = History ? GraphBuilder.RegisterExternalTexture(History->Mask) : Black;
        P->OutlineHistoryGeometry = History ? GraphBuilder.RegisterExternalTexture(History->Geometry) : Black;
        P->OutlineHistoryFeatures = History ? GraphBuilder.RegisterExternalTexture(History->Features) : Black;
        P->bOutlineHistoryValid = History != nullptr;
        P->OutlineTemporalWeight = TemporalWeight;
        P->OutlineStyleBuffer = GraphBuilder.CreateSRV(StyleBuffer);
        P->OutlineStyleCount = Volumes.Num();
        P->OutlineDebugView = DebugView;
        P->RenderToDisplayScale = Scale;
        P->RenderTargets[0] = Stage < 2 ? FRenderTargetBinding(Stage == 0 ? Mask : StableMask, ERenderTargetLoadAction::ELoad) : Output.GetRenderTargetBinding();
        if (Stage == 1)
        {
            P->RenderTargets[1] = FRenderTargetBinding(Geometry, ERenderTargetLoadAction::ELoad);
            P->RenderTargets[2] = FRenderTargetBinding(HistoryFeatures, ERenderTargetLoadAction::ELoad);
        }
        FDeferredToonOutlinePS::FPermutationDomain Permutation;
        Permutation.Set<FDeferredToonOutlinePS::FStage>(Stage);
        TShaderMapRef<FDeferredToonOutlinePS> Shader(View.ShaderMap, Permutation);
        AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon Outline %s", Stage == 0 ? TEXT("Edges") : Stage == 1 ? TEXT("Stabilize") : TEXT("Composite")),
            View, Viewport, Viewport, Shader, P);
    }
    if (bTemporal)
    {
        auto Next = MakeShared<FDeferredToonOutlineHistory>();
        Next->FrameNumber = View.Family->FrameNumber;
        Next->ViewRect = Input.ViewRect; Next->SettingsHash = SettingsHash; Next->Weight = TemporalWeight;
        View.ViewState->PrevFrameViewInfo.DeferredToonOutlineHistory = Next;
        GraphBuilder.QueueTextureExtraction(StableMask, &Next->Mask);
        GraphBuilder.QueueTextureExtraction(Geometry, &Next->Geometry);
        GraphBuilder.QueueTextureExtraction(HistoryFeatures, &Next->Features);
    }
    else if (View.ViewState && !View.bStatePrevViewInfoIsReadOnly) { View.ViewState->PrevFrameViewInfo.DeferredToonOutlineHistory.Reset(); }
    return FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, FScreenPassTexture(Output));
}
