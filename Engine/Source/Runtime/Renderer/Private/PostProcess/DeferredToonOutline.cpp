#include "PostProcess/DeferredToonOutline.h"
#include "PostProcess/DeferredToonBVHDebug.h"
#include "PostProcess/DeferredToonCoverage.h"
#include "PostProcess/PostProcessTonemap.h"

#include "DeferredToonVolumeSceneProxy.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalRenderResources.h"
#include "PixelShaderUtils.h"
#include "RenderGraphUtils.h"
#include "ScenePrivate.h"
#include "SceneTextureParameters.h"
#include "Misc/Crc.h"
#include "ToonCloudStencil.h"
#include "PostProcess/PostProcessDeferredToonVolumes.h"
#include "SceneUtils.h"

namespace
{
TAutoConsoleVariable<float> CVarToonBarHistory(TEXT("r.Toon.Structure.CoverageHistory"), 0.80f,
    TEXT("History weight on verified subpixel rods in the late ink pass (0-0.9)."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<int32> CVarOutlineMaterialClusters(TEXT("r.Toon.DeferredVolumes.OutlineMaterialClusters"), 1,
    TEXT("Merge depth outlines between pixels marked by the Toon Outline Cluster material output. 0 disables merging."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarOutlineHistoryWeight(TEXT("r.Toon.DeferredVolumes.OutlineTemporalWeight"), 0.65f,
    TEXT("Outline coverage history weight (0-0.85). Zero bypasses dedicated stabilization. History is geometrically validated and clamped to current edge support."), ECVF_RenderThreadSafe);
class FDeferredToonOutlinePS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FDeferredToonOutlinePS);
    SHADER_USE_PARAMETER_STRUCT(FDeferredToonOutlinePS, FGlobalShader);
    class FStage : SHADER_PERMUTATION_INT("OUTLINE_STAGE", 4);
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
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, TierSelection)
        SHADER_PARAMETER(uint32, HasTierSelection)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FarImportanceTexture)
        SHADER_PARAMETER(FVector2f, FarInkSettings)
        SHADER_PARAMETER(float, FarColorInk)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineMaskTexture)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineLayersTexture)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineTextureAndReflection)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineHistoryMask)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineHistoryGeometry)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OutlineHistoryFeatures)
        SHADER_PARAMETER(uint32, bOutlineHistoryValid)
        SHADER_PARAMETER(uint32, bOutlineMaterialClusters)
        SHADER_PARAMETER(float, OutlineTemporalWeight)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, OutlineStyleBuffer)
        SHADER_PARAMETER(uint32, OutlineStyleCount)
        SHADER_PARAMETER(uint32, OutlineDebugView)
        SHADER_PARAMETER(uint32, bExportOutlineInk)
        SHADER_PARAMETER(FVector2f, RenderToDisplayScale)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FDeferredToonOutlinePS, "/Engine/Private/DeferredToonOutline.usf", "MainPS", SF_Pixel);

class FDeferredToonOutlineInkPS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FDeferredToonOutlineInkPS);
    SHADER_USE_PARAMETER_STRUCT(FDeferredToonOutlineInkPS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
        SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Scene)
        SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Ink)
        SHADER_PARAMETER_STRUCT_INCLUDE(FTonemapperOutputDeviceParameters, OutputDevice)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneTexture)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InkTexture)
        SHADER_PARAMETER(uint32, bPreviewCoverage)
        SHADER_PARAMETER(uint32, bBarHistoryOnly)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, BarGuide)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, PreviousBarGuide)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PreviousBarColor)
        SHADER_PARAMETER(float, BarHistoryWeight)
        SHADER_PARAMETER(uint32, StabilizeWindowInk)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FDeferredToonOutlineInkPS, "/Engine/Private/DeferredToonOutlineInk.usf", "MainPS", SF_Pixel);
}


FScreenPassTexture AddDeferredToonOutlineInkPass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    FScreenPassTexture SceneColor, const FDeferredToonOutlineInk& Ink)
{
    check(Ink.Texture.IsValid() || Ink.BarGuide);
    auto Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, SceneColor.Texture, SceneColor.Texture->Desc.Extent,
        ERenderTargetLoadAction::ENoAction, TEXT("DeferredToon.FinalInk"));
    Output.ViewRect = SceneColor.ViewRect;
    auto* P = GraphBuilder.AllocParameters<FDeferredToonOutlineInkPS::FParameters>();
    P->View = View.ViewUniformBuffer;
    P->Scene = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(SceneColor));
    P->Ink = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Ink.Texture.IsValid() ? Ink.Texture : SceneColor));
    P->OutputDevice = GetTonemapperOutputDeviceParameters(*View.Family);
    P->SceneTexture = SceneColor.Texture;
    P->InkTexture = Ink.Texture.IsValid() ? Ink.Texture.Texture : GSystemTextures.GetBlackDummy(GraphBuilder);
    P->bPreviewCoverage = Ink.IsCoveragePreview();
    P->bBarHistoryOnly = !Ink.Texture.IsValid();
    const float Weight = FMath::Clamp(CVarToonBarHistory.GetValueOnRenderThread(), 0.f, 0.9f);
    const bool bWritable = View.ViewState && !View.bIsSceneCapture && !View.bStatePrevViewInfoIsReadOnly;
    const bool bKeep = bWritable && Ink.BarGuide && Weight > 0 && !Ink.IsCoveragePreview();
    const auto* Prev = bKeep ? View.PrevViewInfo.ToonBarHistory.Get() : nullptr;
    if (Prev && (View.bCameraCut || View.bPrevTransformsReset || Prev->Frame + 1 != View.Family->FrameNumber
        || Prev->Settings != Ink.SettingsHash || Prev->DisplayRect != SceneColor.ViewRect || Prev->GuideRect != View.ViewRect
        || !Prev->Color || !Prev->Guide || Prev->Color->GetDesc().Format != Output.Texture->Desc.Format
        || Prev->Color->GetDesc().Extent != Output.Texture->Desc.Extent || Prev->Guide->GetDesc().Extent != Ink.BarGuide->Desc.Extent))
    {
        Prev = nullptr;
    }
    P->BarHistoryWeight = Prev ? Weight : 0.f;
    const auto Zero = GSystemTextures.GetZeroUIntDummy(GraphBuilder);
    P->StabilizeWindowInk = Ink.bStabilizeWindowInk;
    P->BarGuide = Prev ? Ink.BarGuide : Zero;
    P->PreviousBarGuide = Prev ? GraphBuilder.RegisterExternalTexture(Prev->Guide) : Zero;
    P->PreviousBarColor = Prev ? GraphBuilder.RegisterExternalTexture(Prev->Color) : GSystemTextures.GetBlackDummy(GraphBuilder);
    P->RenderTargets[0] = Output.GetRenderTargetBinding();
    TShaderMapRef<FDeferredToonOutlineInkPS> Shader(View.ShaderMap);
    AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon FinalInk"), View,
        FScreenPassTextureViewport(Output), FScreenPassTextureViewport(SceneColor), Shader, P);
    if (bKeep)
    {
        auto Next = MakeShared<FToonBarHistory>();
        Next->Frame = View.Family->FrameNumber;
        Next->Settings = Ink.SettingsHash;
        Next->DisplayRect = SceneColor.ViewRect;
        Next->GuideRect = View.ViewRect;
        View.ViewState->PrevFrameViewInfo.ToonBarHistory = Next;
        if (Ink.RowSamples)
        {
            GraphBuilder.QueueBufferExtraction(Ink.RowSamples, &Next->Rows);
        }
        if (Ink.WindowSamples)
        {
            GraphBuilder.QueueBufferExtraction(Ink.WindowSamples, &Next->Windows);
        }
        GraphBuilder.QueueTextureExtraction(Ink.BarGuide, &Next->Guide);
        GraphBuilder.QueueTextureExtraction(Output.Texture, &Next->Color);
    }
    else if (bWritable) { View.ViewState->PrevFrameViewInfo.ToonBarHistory.Reset(); }
    return FScreenPassTexture(Output);
}

FScreenPassTextureSlice AddDeferredToonOutlinePasses(
    FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTextureSlice& SceneColor,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures, FRDGTextureRef Features, FRDGTextureRef Layers, FRDGTextureRef TextureAndReflection, FRDGTextureRef TierSelection,
    const TArray<FDeferredToonVolumeSceneProxy*>& Volumes, uint32 DebugView, FDeferredToonOutlineInk* OutInk,
    uint32 RegionLayoutHash, FRDGTextureRef FarImportance)
{
    check(Features && !Volumes.IsEmpty());
    const FScreenPassTexture Input = FScreenPassTexture::CopyFromSlice(GraphBuilder, SceneColor);
    const FScreenPassTextureViewport Viewport(Input);
    // Other diagnostic views retain their original pre-tonemap presentation.
    const bool bExportInk = OutInk && !OutInk->bGuideOnly && (DebugView == 0u || DebugView == 54u);
    const FIntPoint DisplaySize = View.UnscaledViewRect.Size();
    const FVector2f Scale(float(Input.ViewRect.Width()) / FMath::Max(DisplaySize.X, 1),
        float(Input.ViewRect.Height()) / FMath::Max(DisplaySize.Y, 1));

    // IDs are frame-local, one-based, and never interpolated. Disabled boxes still own
    // their pixels: their zero opacity suppresses outlines from underlying boxes.
    TArray<FVector4f, TInlineAllocator<32>> Styles;
    bool bTemporal = false;
    uint32 SettingsHash = RegionLayoutHash ? HashCombineFast(DebugView, RegionLayoutHash) : DebugView;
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
        // Source W scales just the AO contribution before ExtraBoundary takes the maximum.
        // The isolated view still shows the available contour at full strength.
        const float AOInk = DebugView == 62u ? 1.0f : (Volume && (Sources & 8u) ? Volume->OutlineRealtimeAOStrength : 0.0f);
        Styles.Add(FVector4f(float((Sources & 1u) != 0), float((Sources & 2u) != 0), float((Sources & 4u) != 0), AOInk));
        Styles.Add(FVector4f(float((Sources & 16u) != 0), float((Sources & 32u) != 0),
            Volume ? Volume->OutlineTextureContrast : 0.15f, Volume && Volume->bStabilizeOutlines ? 1.0f : 0.0f));
        Styles.Add(FVector4f((Sources & 64u) && Volume ? Volume->OutlineBaseColorWidth : 0.0f,
            Volume ? Volume->OutlineBaseColorContrast : 0.2f, Volume ? Volume->OutlineBaseColorInkStrength : 1.0f, 0.0f));
        if (Volume)
        {
            SettingsHash = HashCombineFast(SettingsHash, GetTypeHash(Volume->GetStableSortPath()));
            const auto Transform = Volume->GetWorldTransform().ToMatrixWithScale();
            SettingsHash = FCrc::MemCrc32(&Transform, sizeof(Transform), SettingsHash);
            if (Volume->bRegionComposition)
            {
                SettingsHash = FCrc::MemCrc32(&Volume->WorldToRegionTexture, sizeof(Volume->WorldToRegionTexture), SettingsHash);
            }
            SettingsHash = FCrc::MemCrc32(Volume->LightBandParams.GetData(), sizeof(Volume->LightBandParams), SettingsHash);
            SettingsHash = FCrc::MemCrc32(Volume->LightBandColors.GetData(), sizeof(Volume->LightBandColors), SettingsHash);
            SettingsHash = FCrc::MemCrc32(Volume->SpecularBandParams.GetData(), sizeof(Volume->SpecularBandParams), SettingsHash);
            const float Thresholds[] = { Volume->DirectSpecularThreshold, Volume->DirectSpecularIntensity,
                Volume->MaterialOcclusionStrength, Volume->MaterialOcclusionThreshold, Volume->IndirectOcclusionThreshold,
                Volume->SkyOcclusionStrength, Volume->IndirectDiffuseThreshold,
                Volume->IndirectDiffuseIntensity, Volume->IndirectSpecularIntensity, Volume->ReflectionBandRange,
                Volume->ReflectionDetailRadius, Volume->ShadowTextureWeight };
            const uint32 Modes[] = { Volume->OutputMode, Volume->LightBandCount, Volume->DirectSpecularStyle, Volume->SpecularBandCount,
                Volume->MaterialOcclusionMode, Volume->bHardIndirectOcclusion, Volume->bOverrideSkyOcclusion,
                Volume->IndirectDiffuseStyle, Volume->bOverrideIndirectDiffuse,
                Volume->ReflectionStyle, Volume->ReflectionBandCount, Volume->bOnlyTaggedReflections };
            SettingsHash = FCrc::MemCrc32(Thresholds, sizeof(Thresholds), SettingsHash);
            SettingsHash = FCrc::MemCrc32(Modes, sizeof(Modes), SettingsHash);
            SettingsHash = FCrc::MemCrc32(&Volume->ShadowTextureTiling, sizeof(Volume->ShadowTextureTiling), SettingsHash);
            SettingsHash = FCrc::MemCrc32(&Volume->ShadowTextureOffset, sizeof(Volume->ShadowTextureOffset), SettingsHash);
            SettingsHash = FCrc::MemCrc32(&Volume->ShadowTextureVariationParams, sizeof(Volume->ShadowTextureVariationParams), SettingsHash);
            SettingsHash = HashCombineFast(SettingsHash, PointerHash(Volume->GetShadowTextureRHI()));
        }
    }
    SettingsHash = FCrc::MemCrc32(&Scale, sizeof(Scale), SettingsHash);
    const uint32 bOutlineMaterialClusters = CVarOutlineMaterialClusters.GetValueOnRenderThread() != 0;
    SettingsHash = HashCombineFast(SettingsHash, bOutlineMaterialClusters);
    SettingsHash = FCrc::MemCrc32(Styles.GetData(), Styles.Num() * sizeof(FVector4f), SettingsHash);
    const float FarColorInk = FarImportance ? GetToonFarColorInk() : 0.f;
    if (FarImportance) { SettingsHash = HashCombineFast(SettingsHash, GetTypeHash(FarColorInk)); }
    const float TemporalWeight = FMath::Clamp(CVarOutlineHistoryWeight.GetValueOnRenderThread(), 0.0f, 0.85f);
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
    // Clear on first attachment so padding stays defined even for partial view rects.
    FRDGTextureDesc TransparentDesc = Mask->Desc;
    TransparentDesc.ClearValue = FClearValueBinding::Transparent;
    FScreenPassRenderTarget Output;
    if (bExportInk)
    {
        FRDGTextureDesc InkDesc = TransparentDesc;
#if WITH_EDITOR
        if (ShouldAllowToonMirrorInkUAV(View, OutInk->IsCoveragePreview()))
        {
            InkDesc.Flags |= TexCreate_UAV;
        }
#endif
        Output = FScreenPassRenderTarget(GraphBuilder.CreateTexture(InkDesc, TEXT("DeferredToon.InkInput")),
            Input.ViewRect, ERenderTargetLoadAction::EClear);
    }
    else
    {
        Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Input,
            ERenderTargetLoadAction::ELoad, TEXT("DeferredToon.OutlineComposite"));
        AddClearRenderTargetPass(GraphBuilder, Output.Texture, FLinearColor::Black);
    }
    FRDGTextureRef StableMask = Mask, Geometry = nullptr;
    if (bTemporal)
    {
        StableMask = GraphBuilder.CreateTexture(TransparentDesc, TEXT("DeferredToon.OutlineStableMask"));
        Geometry = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent, PF_A32B32G32R32F,
            FClearValueBinding::Transparent, TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.OutlineGeometry"));
    }
    const auto Black = GSystemTextures.GetBlackDummy(GraphBuilder);

    // Only the independent ink path can emit the final result alongside the two histories.
    const bool bFuseInk = bTemporal && bExportInk;
    for (int32 Stage = 0; Stage < (bFuseInk ? 2 : 3); ++Stage)
    {
        if (Stage == 1 && !bTemporal) { continue; }
        auto* P = GraphBuilder.AllocParameters<FDeferredToonOutlinePS::FParameters>();
        P->View = View.ViewUniformBuffer;
        P->Input = GetScreenPassTextureViewportParameters(Viewport);
        P->SceneTextures = SceneTextures;
        P->SceneColorTexture = Input.Texture;
        P->OutlineFeaturesTexture = Features;
        P->TierSelection = TierSelection ? TierSelection : Black;
        P->HasTierSelection = TierSelection != nullptr;
        P->FarImportanceTexture = FarImportance ? FarImportance : Black;
        P->FarInkSettings = FarImportance ? GetToonEnvironmentSettings() : FVector2f::ZeroVector;
        P->FarColorInk = FarColorInk;
        P->OutlineMaskTexture = Stage == 0 ? Black : (Stage == 1 || DebugView == 65u ? Mask : StableMask);
        P->OutlineLayersTexture = Layers ? Layers : Black;
        P->OutlineTextureAndReflection = TextureAndReflection ? TextureAndReflection : Black;
        P->OutlineHistoryMask = History ? GraphBuilder.RegisterExternalTexture(History->Mask) : Black;
        P->OutlineHistoryGeometry = History ? GraphBuilder.RegisterExternalTexture(History->Geometry) : Black;
        P->OutlineHistoryFeatures = History ? GraphBuilder.RegisterExternalTexture(History->Features) : Black;
        P->bOutlineHistoryValid = History != nullptr;
        P->bOutlineMaterialClusters = bOutlineMaterialClusters;
        P->OutlineTemporalWeight = TemporalWeight;
        P->OutlineStyleBuffer = GraphBuilder.CreateSRV(StyleBuffer);
        P->OutlineStyleCount = Volumes.Num();
        P->OutlineDebugView = DebugView;
        P->bExportOutlineInk = bExportInk;
        P->RenderToDisplayScale = Scale;
        P->RenderTargets[0] = Stage < 2 ? FRenderTargetBinding(Stage == 0 ? Mask : StableMask, ERenderTargetLoadAction::EClear) : Output.GetRenderTargetBinding();
        if (Stage == 1)
        {
            P->RenderTargets[1] = FRenderTargetBinding(Geometry, ERenderTargetLoadAction::EClear);
            if (bFuseInk) { P->RenderTargets[2] = Output.GetRenderTargetBinding(); }
        }
        const bool bEmitInk = Stage == 1 && bFuseInk;
        FDeferredToonOutlinePS::FPermutationDomain Permutation;
        Permutation.Set<FDeferredToonOutlinePS::FStage>(bEmitInk ? 3 : Stage);
        TShaderMapRef<FDeferredToonOutlinePS> Shader(View.ShaderMap, Permutation);
        const TCHAR* StageName = Stage == 0 ? TEXT("Edges") : Stage == 2 ? TEXT("Composite")
            : bEmitInk ? TEXT("StabilizeInk") : TEXT("Stabilize");
        AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon Outline %s", StageName),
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
        GraphBuilder.QueueTextureExtraction(Features, &Next->Features);
    }
    else if (View.ViewState && !View.bStatePrevViewInfoIsReadOnly) { View.ViewState->PrevFrameViewInfo.DeferredToonOutlineHistory.Reset(); }
    if (OutInk && OutInk->bGuideOnly) { OutInk->SettingsHash = SettingsHash; }
    if (bExportInk)
    {
        OutInk->Texture = FScreenPassTexture(Output);
        OutInk->SettingsHash = HashCombineFast(SettingsHash, GetTypeHash(TemporalWeight));
        return SceneColor;
    }
    return FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, FScreenPassTexture(Output));
}

namespace
{
TAutoConsoleVariable<float> CVarToonCloudWidth(TEXT("r.Toon.CloudOutline.Width"), 1.0f,
    TEXT("Cloud outline width in display pixels (0-3). Zero disables the pass."), ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarToonCloudColorEdgeOpacity(TEXT("r.Toon.CloudOutline.ColorEdgeOpacity"), 0.7f,
    TEXT("Opacity of internal cloud color boundaries (0-1). Zero draws silhouettes only."), ECVF_RenderThreadSafe);

class FToonCloudOutlinePS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FToonCloudOutlinePS);
    SHADER_USE_PARAMETER_STRUCT(FToonCloudOutlinePS, FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Source)
        SHADER_PARAMETER(FIntPoint, RectMin)
        SHADER_PARAMETER(FIntPoint, RectMax)
        SHADER_PARAMETER(FVector2f, WidthInRenderPixels)
        SHADER_PARAMETER(float, ColorEdgeOpacity)
        SHADER_PARAMETER(uint32, CloudStencil)
        SHADER_PARAMETER(uint32, CloudShadowStencil)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FToonCloudOutlinePS,"/Engine/Private/DeferredToonCloudOutline.usf","MainPS",SF_Pixel);
}

FScreenPassTextureSlice AddToonCloudOutlinePass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    const FScreenPassTextureSlice& SceneColor, TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures)
{
    const float Width = FMath::Clamp(CVarToonCloudWidth.GetValueOnRenderThread(), 0.f, 3.f);
    if (Width <= 0 || !View.CustomDepthStencilValues.Contains(ToonCloudStencilValue) || GetCustomDepthMode() != ECustomDepthMode::EnabledWithStencil
        || ShouldPresentDeferredToonDebugView(View))
    {
        return SceneColor;
    }
    const FScreenPassTexture Input = FScreenPassTexture::CopyFromSlice(GraphBuilder, SceneColor);
    const auto Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Input, View.GetOverwriteLoadAction(), TEXT("ToonCloud.Outline"));
    auto* P = GraphBuilder.AllocParameters<FToonCloudOutlinePS::FParameters>();
    P->SceneTextures = SceneTextures;
    P->Source = Input.Texture;
    P->RectMin = Input.ViewRect.Min;
    P->RectMax = Input.ViewRect.Max;
    P->WidthInRenderPixels = Width * FVector2f(Input.ViewRect.Size()) / FVector2f(View.UnscaledViewRect.Size());
    P->ColorEdgeOpacity = FMath::Clamp(CVarToonCloudColorEdgeOpacity.GetValueOnRenderThread(), 0.f, 1.f);
    P->CloudStencil = ToonCloudStencilValue;
    P->CloudShadowStencil = ToonCloudWithShadowChannels;
    P->RenderTargets[0] = Output.GetRenderTargetBinding();
    TShaderMapRef<FToonCloudOutlinePS> Shader(View.ShaderMap);
    AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("ToonCloud Outline"), View, FScreenPassTextureViewport(Output),
        FScreenPassTextureViewport(Input), Shader, P);
    return FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, FScreenPassTexture(Output));
}
