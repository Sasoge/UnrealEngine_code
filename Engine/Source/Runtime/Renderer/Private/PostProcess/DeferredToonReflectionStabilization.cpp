#include "PostProcess/DeferredToonReflectionStabilization.h"
#include "DeferredToonVolumeSceneProxy.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "PixelShaderUtils.h"
#include "GlobalRenderResources.h"
#include "RenderGraphUtils.h"
#include "ScenePrivate.h"
#include "SceneTextureParameters.h"

namespace
{
TAutoConsoleVariable<int32> CVarShareReflectionState(
    TEXT("r.Toon.DeferredVolumes.ShareReflectionState"), 1,
    TEXT("Reuse reflection stabilization across volumes with identical settings and compatible history."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<int32> CVarReflectionReceiverTiles(
    TEXT("r.Toon.DeferredVolumes.ReflectionReceiverTiles"), 1,
    TEXT("Rasterize tagged reflection history only in occupied 16x16 tiles, including a one-pixel guard."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<int32> CVarReflectionReceiverCull(
    TEXT("r.Toon.DeferredVolumes.ReflectionReceiverCull"), 1,
    TEXT("Skip reflection filtering/history outside tagged receivers and their one-texel history border in normal output. Fullscreen reflection diagnostics retain all pixels. 0 evaluates all receivers for comparison."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarReflectionTemporalWeight(
    TEXT("r.Toon.DeferredVolumes.ReflectionTemporalWeight"), 0.8f,
    TEXT("Reflection continuous brightness history weight (0-0.95). Motion and confidence reduce this. Set this and ReflectionHysteresis to 0 for the stateless reference."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<float> CVarReflectionHysteresis(
    TEXT("r.Toon.DeferredVolumes.ReflectionHysteresis"), 0.12f,
    TEXT("Reflection band hysteresis half-width in one-band units (0-0.4). Retains a discrete band only while current observations support it."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<int32> CVarReflectionAdaptiveBands(
    TEXT("r.Toon.DeferredVolumes.ReflectionAdaptiveBands"), 1,
    TEXT("Adaptive Hard Bands stability: neighborhood band voting, short change confirmation and fast response to clear changes. 0 restores the legacy temporal algorithm for comparison. Does not change TwoTone."), ECVF_RenderThreadSafe);

constexpr int32 ReflectionTileSize = 16;

class FDeferredToonReflectionTilesCS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FDeferredToonReflectionTilesCS);
    SHADER_USE_PARAMETER_STRUCT(FDeferredToonReflectionTilesCS, FGlobalShader);
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5) && !IsForwardShadingEnabled(Parameters.Platform);
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& Environment)
    {
        FGlobalShader::ModifyCompilationEnvironment(Parameters, Environment);
        Environment.SetDefine(TEXT("REFLECTION_TILE_SIZE"), ReflectionTileSize);
    }
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, EmissiveTexture)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ReflectionDecalMaskTexture)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint4>, RWReceiverRects)
    END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FDeferredToonReflectionTilesCS,
    "/Engine/Private/DeferredToonReflectionTiles.usf", "MainCS", SF_Compute);

class FDeferredToonReflectionStabilizationPS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FDeferredToonReflectionStabilizationPS);
    SHADER_USE_PARAMETER_STRUCT(FDeferredToonReflectionStabilizationPS, FGlobalShader);
    class FReceiverTiles : SHADER_PERMUTATION_BOOL("REFLECTION_RECT_INPUT");
    using FPermutationDomain = TShaderPermutationDomain<FReceiverTiles>;
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5) && !IsForwardShadingEnabled(Parameters.Platform);
    }
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
        SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
        SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, IndirectSpecularTexture)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ReflectionClassifierTexture)
        SHADER_PARAMETER(uint32, bReflectionClassifierAvailable)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, EmissiveTexture)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ReflectionDecalMaskTexture)
        SHADER_PARAMETER(uint32, bEmissiveAvailable)
        SHADER_PARAMETER(uint32, bOnlyTaggedReflections)
        SHADER_PARAMETER(uint32, bCullReflectionReceivers)
        SHADER_PARAMETER(uint32, ReflectionStyle)
        SHADER_PARAMETER(float, ReflectionDetailRadius)
        SHADER_PARAMETER(uint32, ReflectionBandCount)
        SHADER_PARAMETER(float, ReflectionBandRange)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ReflectionHistoryTexture)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ReflectionHistoryGeometryTexture)
        SHADER_PARAMETER(uint32, bReflectionHistoryValid)
        SHADER_PARAMETER(float, ReflectionTemporalWeight)
        SHADER_PARAMETER(float, ReflectionHysteresis)
        SHADER_PARAMETER(uint32, bReflectionAdaptiveBands)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FDeferredToonReflectionStabilizationPS,
    "/Engine/Private/DeferredToonReflectionStabilization.usf", "MainPS", SF_Pixel);

BEGIN_SHADER_PARAMETER_STRUCT(FDeferredToonReflectionRectParameters, )
    SHADER_PARAMETER_STRUCT_INCLUDE(FPixelShaderUtils::FRasterizeToRectsVS::FParameters, VS)
    SHADER_PARAMETER_STRUCT_INCLUDE(FDeferredToonReflectionStabilizationPS::FParameters, PS)
END_SHADER_PARAMETER_STRUCT()
}

FRDGTextureRef AddDeferredToonReflectionStabilizationPass(FRDGBuilder& GraphBuilder,
    const FViewInfo& View, const FScreenPassTexture& Input,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures,
    const FDeferredToonVolumeSceneProxy& Volume, const FDeferredToonHistoryKey& HistoryKey, bool bAllowReceiverCull, FDeferredToonReflectionCache& Cache, FRDGTextureRef& OutFilteredColor)
{
    OutFilteredColor = nullptr;
    const auto& Textures = View.GetSceneTextures();
    if (!Volume.bStabilizeReflections || Volume.ReflectionStyle == 0u || !View.ViewState || View.bIsSceneCapture
        || !Textures.ToonIndirectSpecular || !HasBeenProduced(Textures.ToonIndirectSpecular)) { return nullptr; }
    const float Weight = FMath::Clamp(CVarReflectionTemporalWeight.GetValueOnRenderThread(), 0.0f, 0.95f);
    const float Hysteresis = FMath::Clamp(CVarReflectionHysteresis.GetValueOnRenderThread(), 0.0f, 0.4f);
    const bool bAdaptiveBands = Volume.ReflectionStyle == 1u && CVarReflectionAdaptiveBands.GetValueOnRenderThread() != 0;
    if (Weight <= 0 && Hysteresis <= 0) { return nullptr; }
    static const IConsoleVariable* ScreenSource = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.ScreenTracingSource"));
    const FVector4f Settings(Volume.ReflectionDetailRadius, float(Volume.ReflectionBandCount), Volume.ReflectionBandRange,
        float((Volume.bOnlyTaggedReflections ? 1u : 0u) | (bAdaptiveBands ? 2u : 0u))); // Both switches invalidate history.
    const FVector4f TemporalSettings(Weight, Hysteresis, float(View.FinalPostProcessSettings.ReflectionMethod),
        float(View.FinalPostProcessSettings.DynamicGlobalIlluminationMethod));
    const int32 Source = ScreenSource ? ScreenSource->GetInt() : 0;
    const bool bClassifier = Textures.ToonReflectionClassifier && HasBeenProduced(Textures.ToonReflectionClassifier);
    const bool bEmissive = Textures.ToonEmissive && HasBeenProduced(Textures.ToonEmissive);
    const bool bCullReceivers = bAllowReceiverCull && Volume.bOnlyTaggedReflections && bEmissive
        && CVarReflectionReceiverCull.GetValueOnRenderThread() != 0;
    // Diagnostics and normal output can have different history coverage.
    const uint32 ProviderFlags = (bClassifier ? 1u : 0u) | (bEmissive && Volume.bOnlyTaggedReflections ? 2u : 0u)
        | (bCullReceivers ? 4u : 0u);
    const auto* Previous = View.PrevViewInfo.DeferredToonReflectionHistories.Find(HistoryKey);
    const FDeferredToonReflectionHistory* History = Previous ? Previous->Get() : nullptr;
    if (View.bCameraCut || View.bPrevTransformsReset || !History || !History->State || !History->Geometry
        || History->ViewRect != Input.ViewRect || History->State->GetDesc().Extent != Input.Texture->Desc.Extent
        || History->Geometry->GetDesc().Extent != Input.Texture->Desc.Extent || History->ProviderFlags != ProviderFlags
        || History->Settings != Settings || History->TemporalSettings != TemporalSettings || History->Source != Source
        || History->Style != Volume.ReflectionStyle)
    {
        History = nullptr;
    }
    const bool bShare = CVarShareReflectionState.GetValueOnRenderThread() != 0;
    if (bShare)
    {
        for (const auto& Entry : Cache.Entries)
        {
            if (Entry.Settings == Settings && Entry.Style == Volume.ReflectionStyle
                && Entry.ProviderFlags == ProviderFlags && Entry.Previous == History)
            {
                if (Entry.Next)
                {
                    View.ViewState->PrevFrameViewInfo.DeferredToonReflectionHistories.Add(HistoryKey, Entry.Next);
                }
                OutFilteredColor = Entry.FilteredColor;
                return Entry.State;
            }
        }
    }
    UE_LOG(LogDeferredToonHistory, Verbose, TEXT("Reflection region=%d previous=%d valid=%d representative=%s"),
        HistoryKey.bRegion, Previous != nullptr, History != nullptr, *Volume.GetStableSortPath());
    const FRDGTextureRef Black = GSystemTextures.GetBlackDummy(GraphBuilder);
    auto* P = GraphBuilder.AllocParameters<FDeferredToonReflectionStabilizationPS::FParameters>();
    P->View = View.ViewUniformBuffer;
    const FScreenPassTextureViewport Viewport(Input);
    P->Input = GetScreenPassTextureViewportParameters(Viewport);
    P->SceneTextures = SceneTextures;
    P->IndirectSpecularTexture = Textures.ToonIndirectSpecular;
    P->bReflectionClassifierAvailable = bClassifier;
    P->ReflectionClassifierTexture = P->bReflectionClassifierAvailable ? Textures.ToonReflectionClassifier : Black;
    P->ReflectionStyle = Volume.ReflectionStyle;
    P->bEmissiveAvailable = bEmissive;
    P->EmissiveTexture = P->bEmissiveAvailable ? Textures.ToonEmissive : Black;
    P->bOnlyTaggedReflections = Volume.bOnlyTaggedReflections;
    P->bCullReflectionReceivers = bCullReceivers;
    P->ReflectionDecalMaskTexture = Textures.ToonReflectionDecalMask && HasBeenProduced(Textures.ToonReflectionDecalMask)
        ? Textures.ToonReflectionDecalMask : Black;
    P->ReflectionDetailRadius = Volume.ReflectionDetailRadius;
    P->ReflectionBandCount = Volume.ReflectionBandCount;
    P->ReflectionBandRange = Volume.ReflectionBandRange;
    P->bReflectionHistoryValid = History != nullptr;
    P->ReflectionHistoryTexture = History ? GraphBuilder.RegisterExternalTexture(History->State) : Black;
    P->ReflectionHistoryGeometryTexture = History ? GraphBuilder.RegisterExternalTexture(History->Geometry) : Black;
    P->ReflectionTemporalWeight = Weight;
    P->ReflectionHysteresis = Hysteresis;
    P->bReflectionAdaptiveBands = bAdaptiveBands;
    const bool bTileDraw = bCullReceivers && CVarReflectionReceiverTiles.GetValueOnRenderThread() != 0;
    const ERenderTargetLoadAction Load = bTileDraw ? ERenderTargetLoadAction::EClear : ERenderTargetLoadAction::ENoAction;
    const FRDGTextureRef State = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent,
        PF_FloatRGBA, FClearValueBinding(FLinearColor(0, 0, 0, -1)), TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.ReflectionState"));
    const FRDGTextureRef Geometry = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent,
        PF_A32B32G32R32F, FClearValueBinding::Transparent, TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.ReflectionHistoryGeometry"));
    P->RenderTargets[0] = FRenderTargetBinding(State, Load);
    P->RenderTargets[1] = FRenderTargetBinding(Geometry, Load);
    if (Volume.ReflectionStyle == 2u)
    {
        // TwoTone keeps this frame's filtered RGB exactly, independent of the
        // stabilized luminance used only for classification. Not persisted.
        OutFilteredColor = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent,
            PF_FloatRGBA, FClearValueBinding::Transparent, TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.ReflectionFilteredColor"));
        P->RenderTargets[2] = FRenderTargetBinding(OutFilteredColor, Load);
    }
    FDeferredToonReflectionStabilizationPS::FPermutationDomain Permutation;
    Permutation.Set<FDeferredToonReflectionStabilizationPS::FReceiverTiles>(bTileDraw);
    TShaderMapRef<FDeferredToonReflectionStabilizationPS> Shader(View.ShaderMap, Permutation);
    if (bTileDraw)
    {
        const FIntPoint TileCount = FIntPoint::DivideAndRoundUp(Input.ViewRect.Size(), ReflectionTileSize);
        if (!Cache.ReceiverRects)
        {
            FRDGBufferRef Rects = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(FUintVector4), TileCount.X * TileCount.Y),
                TEXT("DeferredToon.ReflectionReceiverRects"));
            auto* Tiles = GraphBuilder.AllocParameters<FDeferredToonReflectionTilesCS::FParameters>();
            Tiles->Input = P->Input;
            Tiles->EmissiveTexture = P->EmissiveTexture;
            Tiles->ReflectionDecalMaskTexture = P->ReflectionDecalMaskTexture;
            Tiles->RWReceiverRects = GraphBuilder.CreateUAV(Rects, PF_R32G32B32A32_UINT);
            TShaderMapRef<FDeferredToonReflectionTilesCS> Classify(View.ShaderMap);
            FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon Reflection Receiver Tiles"), Classify, Tiles,
                FIntVector(TileCount.X, TileCount.Y, 1));
            Cache.ReceiverRects = GraphBuilder.CreateSRV(Rects, PF_R32G32B32A32_UINT);
        }
        auto* Draw = GraphBuilder.AllocParameters<FDeferredToonReflectionRectParameters>();
        Draw->PS = *P;
        FPixelShaderUtils::AddRasterizeToRectsPass(GraphBuilder, View.ShaderMap, RDG_EVENT_NAME("DeferredToon Reflection Stabilization (Tiles)"),
            Shader, Draw, Input.Texture->Desc.Extent, Cache.ReceiverRects, TileCount.X * TileCount.Y);
    }
    else
    {
        AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon Reflection Stabilization"), View, Viewport, Viewport, Shader, P);
    }
    TSharedPtr<FDeferredToonReflectionHistory> Next;
    if (!View.bStatePrevViewInfoIsReadOnly)
    {
        Next = MakeShared<FDeferredToonReflectionHistory>();
        Next->ViewRect = Input.ViewRect;
        Next->Settings = Settings;
        Next->TemporalSettings = TemporalSettings;
        Next->Source = Source;
        Next->Style = Volume.ReflectionStyle;
        Next->ProviderFlags = ProviderFlags;
        View.ViewState->PrevFrameViewInfo.DeferredToonReflectionHistories.Add(HistoryKey, Next);
        GraphBuilder.QueueTextureExtraction(State, &Next->State);
        GraphBuilder.QueueTextureExtraction(Geometry, &Next->Geometry);
    }
    if (bShare)
    {
        Cache.Entries.Add({Settings, Volume.ReflectionStyle, ProviderFlags, History, State, OutFilteredColor, Next});
    }
    return State;
}
