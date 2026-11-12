#include "PostProcess/DeferredToonOutline.h"
#include "PostProcess/TemporalAA.h"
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
    TEXT("Independent coverage TAA history weight (0-0.95). Zero uses spatial reconstruction. Ink is applied after scene post processing without coverage sharpening."), ECVF_RenderThreadSafe);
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
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineValidationTexture)
        SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Coverage)
        SHADER_PARAMETER(uint32, bOutlineMaskIsPrimary)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineHistoryGeometry)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineHistoryFeatures)
        SHADER_PARAMETER(uint32, bOutlineHistoryValid)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, OutlineStyleBuffer)
        SHADER_PARAMETER(uint32, OutlineStyleCount)
        SHADER_PARAMETER(uint32, OutlineDebugView)
        SHADER_PARAMETER(FVector2f, RenderToDisplayScale)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FDeferredToonOutlinePS, "/Engine/Private/DeferredToonOutline.usf", "MainPS", SF_Pixel);
}

void AddDeferredToonOutlineMaskPass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    FDeferredToonOutlineInputs& Inputs)
{
    check(Inputs.IsValid());
    const auto& Volumes = Inputs.Volumes;
    const uint32 DebugView = Inputs.DebugView;
    const FIntPoint DisplaySize = View.UnscaledViewRect.Size();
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
    FRDGBufferRef StyleBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("DeferredToon.OutlineStyles"),
        sizeof(FVector4f), Styles.Num(), Styles.GetData(), Styles.Num() * sizeof(FVector4f));
    FRDGTextureRef Mask = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Inputs.Features.Texture->Desc.Extent,
        PF_FloatRGBA, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.OutlinePrimaryCoverage"));
    AddClearRenderTargetPass(GraphBuilder, Mask, FLinearColor::Transparent);
    auto* P = GraphBuilder.AllocParameters<FDeferredToonOutlinePS::FParameters>();
    P->View = View.ViewUniformBuffer;
    P->Input = P->Primary = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Inputs.Features));
    P->SceneTextures = Inputs.SceneTextures;
    P->OutlineFeaturesTexture = Inputs.Features.Texture;
    P->OutlineLayersTexture = Inputs.Layers ? Inputs.Layers : GSystemTextures.GetBlackDummy(GraphBuilder);
    P->OutlineTextureAndReflection = Inputs.TextureAndReflection ? Inputs.TextureAndReflection : GSystemTextures.GetBlackDummy(GraphBuilder);
    P->OutlineStyleBuffer = GraphBuilder.CreateSRV(StyleBuffer);
    P->OutlineStyleCount = Volumes.Num();
    P->OutlineDebugView = DebugView;
    P->RenderToDisplayScale = Scale;
    P->RenderTargets[0] = FRenderTargetBinding(Mask, ERenderTargetLoadAction::ELoad);
    FDeferredToonOutlinePS::FPermutationDomain Permutation;
    Permutation.Set<FDeferredToonOutlinePS::FStage>(0);
    TShaderMapRef<FDeferredToonOutlinePS> Shader(View.ShaderMap, Permutation);
    const FScreenPassTextureViewport PrimaryViewport(Inputs.Features);
    AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon Outline PrimaryCoverage"),
        View, PrimaryViewport, PrimaryViewport, Shader, P);
    Inputs.RawMask = FScreenPassTexture(Mask, Inputs.Features.ViewRect);
    Inputs.StyleBuffer = StyleBuffer;
    Inputs.SettingsHash = SettingsHash;
    Inputs.bTemporal = bTemporal;
}

FScreenPassTextureSlice AddDeferredToonOutlinePasses(
    FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTextureSlice& SceneColor,
    const FDeferredToonOutlineInputs& Inputs)
{
    check(Inputs.RawMask.IsValid());
    const auto& Volumes = Inputs.Volumes;
    const uint32 DebugView = Inputs.DebugView;
    const FScreenPassTexture Input = FScreenPassTexture::CopyFromSlice(GraphBuilder, SceneColor);
    const FScreenPassTextureViewport Viewport(Input);
    const bool bTemporal = Inputs.bTemporal;
    const float TemporalWeight = FMath::Clamp(CVarOutlineHistoryWeight.GetValueOnRenderThread(), 0.0f, 0.95f);
    const auto* History = bTemporal ? View.PrevViewInfo.DeferredToonOutlineHistory.Get() : nullptr;
    if (!History || View.bCameraCut || View.bPrevTransformsReset || History->FrameNumber + 1 != View.Family->FrameNumber
        || History->ViewRect != Input.ViewRect || History->SettingsHash != Inputs.SettingsHash || History->Weight != TemporalWeight
        || !History->Coverage.IsValid() || !History->Geometry || !History->Features
        || History->Geometry->GetDesc().Extent != Input.Texture->Desc.Extent)
    { History = nullptr; }

    const auto Black = GSystemTextures.GetBlackDummy(GraphBuilder);
    FScreenPassTexture StableMask = Inputs.RawMask;
    FRDGTextureRef Validity = Black, Geometry = nullptr, HistoryFeatures = nullptr;
    FScreenPassRenderTarget Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Input,
        ERenderTargetLoadAction::ELoad, TEXT("DeferredToon.OutlineComposite"));
    AddClearRenderTargetPass(GraphBuilder, Output.Texture, FLinearColor::Black);
    TSharedPtr<FDeferredToonOutlineHistory> Next;
    if (bTemporal) { Next = MakeShared<FDeferredToonOutlineHistory>(); }

    for (int32 Stage = 1; Stage < 3; ++Stage)
    {
        if (Stage == 1 && !bTemporal) { continue; }
        if (Stage == 1)
        {
            auto Desc = FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent, PF_FloatRGBA,
                FClearValueBinding::Transparent, TexCreate_ShaderResource | TexCreate_RenderTargetable);
            Validity = GraphBuilder.CreateTexture(Desc, TEXT("DeferredToon.OutlineHistoryValidity"));
            HistoryFeatures = GraphBuilder.CreateTexture(Desc, TEXT("DeferredToon.OutlineDisplayFeatures"));
            Desc.Format = PF_A32B32G32R32F;
            Geometry = GraphBuilder.CreateTexture(Desc, TEXT("DeferredToon.OutlineGeometry"));
            AddClearRenderTargetPass(GraphBuilder, Validity, FLinearColor::Transparent);
            AddClearRenderTargetPass(GraphBuilder, HistoryFeatures, FLinearColor::Transparent);
            AddClearRenderTargetPass(GraphBuilder, Geometry, FLinearColor::Transparent);
        }
        auto* P = GraphBuilder.AllocParameters<FDeferredToonOutlinePS::FParameters>();
        P->View = View.ViewUniformBuffer;
        P->Input = GetScreenPassTextureViewportParameters(Viewport);
        P->Primary = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Inputs.Features));
        P->OutputDevice = GetTonemapperOutputDeviceParameters(*View.Family);
        P->SceneTextures = Inputs.SceneTextures;
        P->SceneColorTexture = Input.Texture;
        P->OutlineFeaturesTexture = Inputs.Features.Texture;
        const auto& DisplayMask = DebugView == 65u ? Inputs.RawMask : StableMask;
        P->OutlineMaskTexture = DisplayMask.Texture;
        P->Coverage = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(DisplayMask));
        P->bOutlineMaskIsPrimary = DisplayMask.Texture == Inputs.RawMask.Texture;
        P->OutlineValidationTexture = Validity;
        P->OutlineHistoryGeometry = History ? GraphBuilder.RegisterExternalTexture(History->Geometry) : Black;
        P->OutlineHistoryFeatures = History ? GraphBuilder.RegisterExternalTexture(History->Features) : Black;
        P->bOutlineHistoryValid = History != nullptr;
        P->OutlineStyleBuffer = GraphBuilder.CreateSRV(Inputs.StyleBuffer);
        P->OutlineStyleCount = Volumes.Num();
        P->OutlineDebugView = DebugView;
        P->RenderTargets[0] = Stage == 1 ? FRenderTargetBinding(Validity, ERenderTargetLoadAction::ELoad) : Output.GetRenderTargetBinding();
        if (Stage == 1)
        {
            P->RenderTargets[1] = FRenderTargetBinding(Geometry, ERenderTargetLoadAction::ELoad);
            P->RenderTargets[2] = FRenderTargetBinding(HistoryFeatures, ERenderTargetLoadAction::ELoad);
        }
        FDeferredToonOutlinePS::FPermutationDomain Permutation;
        Permutation.Set<FDeferredToonOutlinePS::FStage>(Stage);
        TShaderMapRef<FDeferredToonOutlinePS> Shader(View.ShaderMap, Permutation);
        AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon Outline %s", Stage == 1 ? TEXT("ValidateHistory") : TEXT("Composite")),
            View, Viewport, Viewport, Shader, P);
        if (Stage == 1)
        {
            FTAAPassParameters TAA(View);
            TAA.Pass = ETAAPassConfig::ToonOutlineUpsampling;
            TAA.InputViewRect = Inputs.RawMask.ViewRect;
            TAA.OutputViewRect = FIntRect(FIntPoint::ZeroValue, Input.ViewRect.Size());
            TAA.SceneColorInput = Inputs.RawMask.Texture;
            TAA.SceneDepthTexture = Inputs.SceneTextures->GetParameters()->SceneDepthTexture;
            TAA.SceneVelocityTexture = Inputs.SceneTextures->GetParameters()->GBufferVelocityTexture;
            TAA.CoverageHistoryValidity = Validity;
            TAA.CoverageHistoryUVTransform = FVector4f(P->Input.UVViewportSize, P->Input.UVViewportMin);
            TAA.CoverageCurrentFrameWeight = 1.0f - TemporalWeight;
            FTemporalAAHistory EmptyHistory;
            auto Result = AddTemporalAAPass(GraphBuilder, View, TAA, History ? History->Coverage : EmptyHistory, &Next->Coverage);
            StableMask = FScreenPassTexture(Result.SceneColor, TAA.OutputViewRect);
        }
    }
    if (bTemporal)
    {
        Next->FrameNumber = View.Family->FrameNumber;
        Next->ViewRect = Input.ViewRect; Next->SettingsHash = Inputs.SettingsHash; Next->Weight = TemporalWeight;
        View.ViewState->PrevFrameViewInfo.DeferredToonOutlineHistory = Next;
        GraphBuilder.QueueTextureExtraction(Geometry, &Next->Geometry);
        GraphBuilder.QueueTextureExtraction(HistoryFeatures, &Next->Features);
    }
    else if (View.ViewState && !View.bStatePrevViewInfoIsReadOnly) { View.ViewState->PrevFrameViewInfo.DeferredToonOutlineHistory.Reset(); }
    return FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, FScreenPassTexture(Output));
}
