#include "PostProcess/PostProcessDeferredToonVolumes.h"
#include "BasePassRendering.h"
#include "VirtualShadowMaps/ToonStructureLighting.h"
#include "DeferredToonDistanceViewData.h"
#include "PostProcess/DeferredToonFarImage.h"
#include "PostProcess/DeferredToonOutline.h"
#include "PostProcess/DeferredToonCoverage.h"
#include "PostProcess/DeferredToonStroke.h"
#include "PostProcess/DeferredToonReflectionStabilization.h"
#include "PostProcess/DeferredToonRegions.h"
#include "PostProcess/DeferredToonAOViewport.h"

#include "DeferredToonVolumeSceneProxy.h"
#include "DeferredToonDebugViews.h"
#include "DeferredToonDebugPreview.h"
#include "Engine/DeferredToonInputRegistry.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalRenderResources.h"
#include "PixelShaderUtils.h"
#include "RenderGraphUtils.h"
#include "ScenePrivate.h"
#include "SceneTextureParameters.h"

DEFINE_LOG_CATEGORY(LogDeferredToonHistory);

FDeferredToonHistoryKey FDeferredToonHistoryKey::ForVolume(const FDeferredToonVolumeSceneProxy& Volume, bool bRegion)
{
    return { bRegion ? Volume.ShadingGroupKey : Volume.DebugPreviewKey, bRegion };
}

// [DeferredToon] Consecutive volumes share a draw while retaining ordered compositing.
namespace
{
    static constexpr int32 MaxBatchVolumes = 4;
    TAutoConsoleVariable<int32> CVarToonBatchVolumes(TEXT("r.Toon.DeferredVolumes.BatchVolumes"), 1,
        TEXT("Combine consecutive volumes in one ordered SM6 shading pass. SM5 keeps legacy draws. 0 disables batching for comparison."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarToonBatchSize(TEXT("r.Toon.DeferredVolumes.BatchSize"), 4,
        TEXT("Maximum volumes per shading draw (2-4, default 4). Larger batches reduce draws but can increase shader register pressure."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarToonAORegionCull(TEXT("r.Toon.DeferredVolumes.AORegionCull"), 1,
        TEXT("Restrict AO filtering to the union of AO volume screen bounds with filter/history guards. Fullscreen diagnostics and uncertain projections retain full coverage. 0 is the fullscreen reference."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarToonShareAO(TEXT("r.Toon.DeferredVolumes.ShareAO"), 1,
        TEXT("Share hard AO and per-view region history by threshold. 0 keeps separate evaluation per style or overlay."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarToonSSAO(TEXT("r.Toon.SSAO"), 0,
        TEXT("Non-Lumen SSAO: 0 uses volume/profile settings, -1 bypasses toon SSAO, 1/2/3 force direct/soft/stable on all grades. DebugView 55 input / 51 band."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonSSAOThreshold(TEXT("r.Toon.SSAO.Threshold"), 0.70f,
        TEXT("Override threshold (0-1) for forced modes 1-3 only. Mode 0 uses the authored threshold."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonSSAOStrength(TEXT("r.Toon.SSAO.Strength"), 0.35f,
        TEXT("Override diffuse attenuation (0-1) for forced modes 1-3 only. Zero restores independent AO."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarToonAOContact(TEXT("r.Toon.DeferredVolumes.AOContact"), 0,
        TEXT("Experimental Lumen hard AO: 1 extracts 3x3 dark cores and reprojects only discrete decisions. 0 uses separable filtering and continuous history. AOFilterRadius=0 bypasses both."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarToonCullVolumes(TEXT("r.Toon.DeferredVolumes.CullVolumes"), 1,
        TEXT("Skip zero-weight and off-frustum volumes during normal output. Fullscreen diagnostics are not culled."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarToonMaxVisible(TEXT("r.Toon.DeferredVolumes.MaxVisible"), 8,
        TEXT("Maximum deferred toon volumes shaded per view, after visibility filtering and diagnostic target selection (1-1024, default 8)."), ECVF_RenderThreadSafe);
	static constexpr int32 CurveSampleCount = FDeferredToonVolumeSceneProxy::CurveSampleCount;
	static constexpr int32 InputLayerCount = FDeferredToonInputStack::MaxInputLayers;

	TAutoConsoleVariable<int32> CVarDeferredToonVolumes(
		TEXT("r.Toon.DeferredVolumes"),
		1,
		TEXT("Enables pre-tonemap deferred toon color volumes."),
		ECVF_RenderThreadSafe);

    // [DeferredToon] Spatial filtering only; zero allows comparison with raw thresholding.
    TAutoConsoleVariable<float> CVarDeferredToonAOFilterConservatism(
        TEXT("r.Toon.DeferredVolumes.AOFilterConservatism"), 0.5f,
        TEXT("Reject noisy AO fringe before hard thresholding by adding local standard deviation to visibility (0-2, default 0.5). Higher values shrink uncertain occlusion; uniform AO is unchanged."),
        ECVF_RenderThreadSafe);

    TAutoConsoleVariable<float> CVarDeferredToonAOFilterRadius(
        TEXT("r.Toon.DeferredVolumes.AOFilterRadius"), 8.0f,
        TEXT("Geometry-aware AO filter radius in input render pixels before hard thresholding (0-8, default 8). Zero disables. Zero also bypasses temporal stabilization; raw AO views remain unchanged."),
        ECVF_RenderThreadSafe);

	TAutoConsoleVariable<int32> CVarDeferredToonVolumesDebugView(
		TEXT("r.Toon.DeferredVolumes.DebugView"),
		0,
		DeferredToonDebugViews::GetConsoleHelp(),
		ECVF_RenderThreadSafe);

    TAutoConsoleVariable<int32> CVarDeferredToonAOCleanup(
        TEXT("r.Toon.DeferredVolumes.AOCleanup"), 1,
        TEXT("Remove tiny dark AO features with geometry-aware hard-mask opening. 0 disables; 1 enables (default)."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarDeferredToonAOFilterDebug(
        TEXT("r.Toon.DeferredVolumes.AOFilterDebug"), 0,
        TEXT("Override public debug view 51 only: 0 hard AO, 1 filtered visibility (contact: source), 2 filter support (contact: source validity), 3 depth-derived normals, 4 accepted temporal history, 5 history rejection reason (white=accepted, gray=reset or skipped, cyan=outside, yellow=source, magenta=normal, red=plane, blue=motion, orange=insufficient coverage)."), ECVF_RenderThreadSafe);

    TAutoConsoleVariable<float> CVarDeferredToonAOHysteresis(
        TEXT("r.Toon.DeferredVolumes.AOHysteresis"), 0.04f,
        TEXT("Hard AO temporal hysteresis half-width (0-0.2, default 0.04). Zero disables history. Reprojects surface state; does not blend RGB or binary masks."), ECVF_RenderThreadSafe);

    TAutoConsoleVariable<float> CVarDeferredToonAOTemporalWeight(
        TEXT("r.Toon.DeferredVolumes.AOTemporalWeight"), 0.85f,
        TEXT("Continuous AO history weight before binary threshold (0-0.95, default 0.85). Zero disables scalar accumulation, keeping reprojection and hysteresis."), ECVF_RenderThreadSafe);

    TAutoConsoleVariable<int32> CVarDeferredToonAODarkConfirmationFrames(
        TEXT("r.Toon.DeferredVolumes.AODarkConfirmationFrames"), 3,
        TEXT("Consecutive reprojected dark observations before hard AO appears (1-8, default 3). One restores immediate entry. Requires temporal stabilization."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarDeferredToonAOMinDarkSupport(
        TEXT("r.Toon.DeferredVolumes.AOMinDarkSupport"), 5,
        TEXT("Minimum dark same-surface taps in a 3x3 neighborhood (0-9, default 5), also requiring 50 percent coverage. Zero disables the conservative fringe gate. Requires temporal stabilization."), ECVF_RenderThreadSafe);

    TAutoConsoleVariable<int32> CVarFarPreview(TEXT("r.Toon.DeferredVolumes.FarImagePreview"), 0,
        TEXT("Far tier: 0 final, 1 unfiltered, 2 grouped color, 3 five-tone fill. Previews hide far ink."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarFarRadius(TEXT("r.Toon.DeferredVolumes.RegionFarRadius"), 2.f,
        TEXT("Far facade filter radius in display pixels."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarFarTop(TEXT("r.Toon.DeferredVolumes.RegionFarTop"), 1.f,
        TEXT("Scene-linear luminance of the brightest far diffuse band."), ECVF_RenderThreadSafe);

    class FDeferredToonAOFilterPS : public FGlobalShader
    {
    public:
        DECLARE_GLOBAL_SHADER(FDeferredToonAOFilterPS);
        SHADER_USE_PARAMETER_STRUCT(FDeferredToonAOFilterPS, FGlobalShader);
        class FStage : SHADER_PERMUTATION_INT("AO_FILTER_STAGE", 8);
        using FPermutationDomain = TShaderPermutationDomain<FStage>;
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
        {
            return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5) && !IsForwardShadingEnabled(Parameters.Platform);
        }
        BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
            SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
            SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
            SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, IndirectDiffuseTexture)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SkyDiffuseBeforeAOTexture)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, LumenDiffuseBeforeShortAOTexture)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOGeometryTexture)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOMomentsTexture)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOMaskTexture)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, AOContactTexture)
            SHADER_PARAMETER(uint32, bSkyOcclusionAvailable)
            SHADER_PARAMETER(uint32, bLumenShortAOAvailable)
            SHADER_PARAMETER(float, AOFilterRadius)
            SHADER_PARAMETER(float, AOFilterConservatism)
            SHADER_PARAMETER(float, AOThreshold)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOHistoryTexture)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOHistoryGeometryTexture)
            SHADER_PARAMETER(uint32, bAOHistoryValid)
            SHADER_PARAMETER(uint32, bAOCleanup)
            SHADER_PARAMETER(uint32, bAORectCull)
            SHADER_PARAMETER(FVector4f, AOComputeRect)
            SHADER_PARAMETER(FVector4f, AOHistoryValidRect)
            SHADER_PARAMETER(float, AOHysteresis)
            SHADER_PARAMETER(float, AOTemporalWeight)
            SHADER_PARAMETER(uint32, AODarkConfirmationFrames)
            SHADER_PARAMETER(uint32, AOMinDarkSupport)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOReprojectionTexture)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOHistoryVisibilityTexture)
            SHADER_PARAMETER(FIntPoint, AOFilterDirection)
            RENDER_TARGET_BINDING_SLOTS()
        END_SHADER_PARAMETER_STRUCT()
    };
    IMPLEMENT_GLOBAL_SHADER(FDeferredToonAOFilterPS, "/Engine/Private/DeferredToonAOFilter.usf", "MainPS", SF_Pixel);

    class FDeferredToonAOContactCS : public FGlobalShader
    {
    public:
        DECLARE_GLOBAL_SHADER(FDeferredToonAOContactCS);
        SHADER_USE_PARAMETER_STRUCT(FDeferredToonAOContactCS, FGlobalShader);
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
        {
            return FDeferredToonAOFilterPS::ShouldCompilePermutation(Parameters);
        }
        BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
            SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
            SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
            SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOGeometryTexture)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOMomentsTexture)
            SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, AOContactOutput)
            SHADER_PARAMETER(FVector4f, AOComputeRect)
            SHADER_PARAMETER(float, AOThreshold)
            SHADER_PARAMETER(float, AOHysteresis)
            SHADER_PARAMETER(uint32, AOMinDarkSupport)
        END_SHADER_PARAMETER_STRUCT()
    };
    IMPLEMENT_GLOBAL_SHADER(FDeferredToonAOContactCS, "/Engine/Private/DeferredToonAOFilter.usf", "ClassifyContactCS", SF_Compute);

    class FToonStableSSAOPS : public FGlobalShader
    {
    public:
        DECLARE_GLOBAL_SHADER(FToonStableSSAOPS);
        SHADER_USE_PARAMETER_STRUCT(FToonStableSSAOPS, FGlobalShader);
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
        {
            return FDeferredToonAOFilterPS::ShouldCompilePermutation(Parameters);
        }
        BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
            SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
            SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
            SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PreviousSSAO)
            SHADER_PARAMETER(uint32, HasPreviousSSAO)
            SHADER_PARAMETER(float, Threshold)
            RENDER_TARGET_BINDING_SLOTS()
        END_SHADER_PARAMETER_STRUCT()
    };
    IMPLEMENT_GLOBAL_SHADER(FToonStableSSAOPS, "/Engine/Private/DeferredToonStableSSAO.usf", "MainPS", SF_Pixel);

    // Native SSAO is view-wide. Use the unowned non-region slot and only State
    // (signed linear depth, continuous visibility), never a volume's AO history.
    static FRDGTextureRef AddToonStableSSAO(FRDGBuilder& GraphBuilder, const FViewInfo& View,
        const FScreenPassTexture& Input, TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures, float Threshold)
    {
        const FDeferredToonAOHistoryKey Key{FDeferredToonHistoryKey{}, Threshold};
        const FIntPoint Extent = Input.Texture->Desc.Extent;
        const auto& PP = View.FinalPostProcessSettings;
        const FVector4f Settings(PP.AmbientOcclusionIntensity, PP.AmbientOcclusionRadius, PP.AmbientOcclusionPower, PP.AmbientOcclusionBias);
        const auto* Entry = View.PrevViewInfo.DeferredToonAOHistories.Find(Key);
        const FDeferredToonAOHistory* Prev = Entry ? Entry->Get() : nullptr;
        const bool bValid = !View.bCameraCut && !View.bPrevTransformsReset && Prev && Prev->State && !Prev->Visibility
            && Prev->ViewRect == Input.ViewRect && Prev->FilterSettings == Settings
            && Prev->State->GetDesc().Extent == Extent && Prev->State->GetDesc().Format == PF_G16R16F;
        const FScreenPassTextureViewport Viewport(Input);
        FRDGTextureRef State = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Extent, PF_G16R16F,
            FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.StableSSAO"));
        auto* P = GraphBuilder.AllocParameters<FToonStableSSAOPS::FParameters>();
        P->View = View.ViewUniformBuffer;
        P->Input = GetScreenPassTextureViewportParameters(Viewport);
        P->SceneTextures = SceneTextures;
        P->PreviousSSAO = bValid ? GraphBuilder.RegisterExternalTexture(Prev->State) : GSystemTextures.GetBlackDummy(GraphBuilder);
        P->HasPreviousSSAO = bValid;
        P->Threshold = Threshold;
        P->RenderTargets[0] = FRenderTargetBinding(State, ERenderTargetLoadAction::ENoAction);
        TShaderMapRef<FToonStableSSAOPS> Shader(View.ShaderMap);
        AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon Stable SSAO"), View, Viewport, Viewport, Shader, P);

        if (View.ViewState && !View.bStatePrevViewInfoIsReadOnly)
        {
            auto Next = MakeShared<FDeferredToonAOHistory>();
            Next->ViewRect = Next->ValidRect = Input.ViewRect;
            Next->FilterSettings = Settings;
            View.ViewState->PrevFrameViewInfo.DeferredToonAOHistories.Add(Key, Next);
            GraphBuilder.QueueTextureExtraction(State, &Next->State);
        }
        return State;
    }

    struct FDeferredToonAOTextures
    {
        FRDGTextureRef Geometry = nullptr;
        FRDGTextureRef Moments = nullptr;
        DeferredToonAOViewport::FWorkRects WorkRects;
        bool bContact = false;
    };

    static FRDGTextureRef ClassifyAOContact(FRDGBuilder& GraphBuilder, const FViewInfo& View,
        const FScreenPassTexture& Input, TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures,
        const FDeferredToonAOTextures& AO, float Threshold, float Hysteresis, uint32 MinSupport)
    {
        const FRDGTextureRef Flags = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(
            Input.Texture->Desc.Extent, PF_R32_UINT, FClearValueBinding::None,
            TexCreate_ShaderResource | TexCreate_UAV), TEXT("DeferredToon.AOContactFlags"));
        auto* P = GraphBuilder.AllocParameters<FDeferredToonAOContactCS::FParameters>();
        P->View = View.ViewUniformBuffer;
        P->Input = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Input));
        P->SceneTextures = SceneTextures;
        P->AOGeometryTexture = AO.Geometry;
        P->AOMomentsTexture = AO.Moments;
        P->AOContactOutput = GraphBuilder.CreateUAV(Flags);
        // Include the halo needed by the grow step. The seed covers the entire view.
        const FIntRect Rect = DeferredToonAOViewport::Expand(AO.WorkRects.Valid, 1, 1, Input.ViewRect);
        P->AOComputeRect = FVector4f(Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y);
        P->AOThreshold = Threshold;
        P->AOHysteresis = Hysteresis;
        P->AOMinDarkSupport = MinSupport;
        TShaderMapRef<FDeferredToonAOContactCS> Shader(View.ShaderMap);
        FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon AO Contact 3x3"), Shader, P,
            FComputeShaderUtils::GetGroupCount(Rect.Size(), FIntPoint(8, 8)));
        return Flags;
    }

    static FRDGTextureRef AddAOStage(FRDGBuilder& GraphBuilder, const FViewInfo& View,
        const FScreenPassTexture& Input, TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures,
        int32 Stage, const FDeferredToonAOTextures& AO, FRDGTextureRef Mask = nullptr,
        FIntPoint Direction = FIntPoint::ZeroValue, float Threshold = 0.8f, FRDGTextureRef SecondTarget = nullptr, const FDeferredToonAOHistory* History = nullptr, FRDGTextureRef Reprojection = nullptr, FRDGTextureRef HardMaskTarget = nullptr)
    {
        const auto& Textures = View.GetSceneTextures();
        const FRDGTextureRef Black = GSystemTextures.GetBlackDummy(GraphBuilder);
        auto Produced = [](FRDGTextureRef Texture) { return Texture && HasBeenProduced(Texture); };
        auto* P = GraphBuilder.AllocParameters<FDeferredToonAOFilterPS::FParameters>();
        P->View = View.ViewUniformBuffer;
        const FScreenPassTextureViewport Viewport(Input);
        P->Input = GetScreenPassTextureViewportParameters(Viewport);
        P->SceneTextures = SceneTextures;
        P->IndirectDiffuseTexture = Produced(Textures.ToonIndirectDiffuse) ? Textures.ToonIndirectDiffuse : Black;
        P->bSkyOcclusionAvailable = Produced(Textures.ToonSkyDiffuseBeforeAO);
        P->bLumenShortAOAvailable = Produced(Textures.ToonLumenDiffuseBeforeShortAO);
        P->SkyDiffuseBeforeAOTexture = P->bSkyOcclusionAvailable ? Textures.ToonSkyDiffuseBeforeAO : Black;
        P->LumenDiffuseBeforeShortAOTexture = P->bLumenShortAOAvailable ? Textures.ToonLumenDiffuseBeforeShortAO : Black;
        P->AOGeometryTexture = AO.Geometry ? AO.Geometry : Black;
        P->AOMomentsTexture = AO.Moments ? AO.Moments : Black;
        P->AOMaskTexture = Mask && Stage != 7 ? Mask : Black;
        P->AOContactTexture = Stage == 7 ? Mask : nullptr;
        P->bAOHistoryValid = History != nullptr;
        const FIntRect ComputeRect = AO.WorkRects.ForStage(Stage, Direction, Input.ViewRect);
        const auto RectVector = [](const FIntRect& Rect) { return FVector4f(Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y); };
        P->bAORectCull = ComputeRect != Input.ViewRect;
        P->AOComputeRect = RectVector(ComputeRect);
        P->AOHistoryValidRect = RectVector(History ? History->ValidRect : Input.ViewRect);
        P->bAOCleanup = CVarDeferredToonAOCleanup.GetValueOnRenderThread() != 0;
        P->AODarkConfirmationFrames = FMath::Clamp(CVarDeferredToonAODarkConfirmationFrames.GetValueOnRenderThread(), 1, 8);
        P->AOMinDarkSupport = FMath::Clamp(CVarDeferredToonAOMinDarkSupport.GetValueOnRenderThread(), 0, 9);
        P->AOReprojectionTexture = Reprojection ? Reprojection : Black;
        P->AOTemporalWeight = FMath::Clamp(CVarDeferredToonAOTemporalWeight.GetValueOnRenderThread(), 0.0f, 0.95f);
        P->AOHistoryVisibilityTexture = History ? GraphBuilder.RegisterExternalTexture(History->Visibility) : Black;
        P->AOHistoryTexture = History ? GraphBuilder.RegisterExternalTexture(History->State) : Black;
        P->AOHistoryGeometryTexture = History ? GraphBuilder.RegisterExternalTexture(View.PrevViewInfo.DeferredToonAOGeometry) : Black;
        P->AOHysteresis = View.ViewState ? FMath::Clamp(CVarDeferredToonAOHysteresis.GetValueOnRenderThread(), 0.0f, 0.2f) : 0.0f;
        P->AOFilterDirection = Direction;
        P->AOFilterRadius = FMath::Clamp(CVarDeferredToonAOFilterRadius.GetValueOnRenderThread(), 0.0f, 8.0f);
        P->AOFilterConservatism = FMath::Clamp(CVarDeferredToonAOFilterConservatism.GetValueOnRenderThread(), 0.0f, 2.0f);
        P->AOThreshold = Threshold;
        const FRDGTextureRef Output = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(
            Input.Texture->Desc.Extent, Stage == 0 ? PF_FloatRGBA : ((Stage == 1 || Stage >= 5) ? PF_A32B32G32R32F : PF_R16F), FClearValueBinding::None,
            TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.AOSpatial"));
        P->RenderTargets[0] = FRenderTargetBinding(Output, ERenderTargetLoadAction::ENoAction);
        if (SecondTarget) { P->RenderTargets[1] = FRenderTargetBinding(SecondTarget, ERenderTargetLoadAction::ENoAction); }
        if (HardMaskTarget) { P->RenderTargets[2] = FRenderTargetBinding(HardMaskTarget, ERenderTargetLoadAction::ENoAction); }
        FDeferredToonAOFilterPS::FPermutationDomain Permutation;
        Permutation.Set<FDeferredToonAOFilterPS::FStage>(Stage);
        TShaderMapRef<FDeferredToonAOFilterPS> Shader(View.ShaderMap, Permutation);
        AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon AO Stage %d (%d,%d)", Stage, Direction.X, Direction.Y),
            View, Viewport, Viewport, Shader, P);
        return Output;
    }

    static FDeferredToonAOTextures AddAOFilter(FRDGBuilder& GraphBuilder, const FViewInfo& View,
        const FScreenPassTexture& Input, TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures, const FIntRect& Coverage)
    {
        FDeferredToonAOTextures AO;
        AO.WorkRects = DeferredToonAOViewport::FWorkRects(Coverage, Input.ViewRect,
            FMath::CeilToInt(FMath::Clamp(CVarDeferredToonAOFilterRadius.GetValueOnRenderThread(), 0.0f, 8.0f)));
        const auto& Textures = View.GetSceneTextures();
        if (CVarDeferredToonAOFilterRadius.GetValueOnRenderThread() <= 0 || !Textures.ToonIndirectDiffuse
            || !HasBeenProduced(Textures.ToonIndirectDiffuse)) { return AO; }
        const bool bSky = Textures.ToonSkyDiffuseBeforeAO && HasBeenProduced(Textures.ToonSkyDiffuseBeforeAO);
        const bool bLumen = Textures.ToonLumenDiffuseBeforeShortAO && HasBeenProduced(Textures.ToonLumenDiffuseBeforeShortAO);
        if (!bSky && !bLumen) { return AO; }
        AO.bContact = bLumen && CVarToonAOContact.GetValueOnRenderThread() != 0;
        // Only the separable path needs FP32 moments to avoid false variance.
        const FRDGTextureRef Seed = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(
            Input.Texture->Desc.Extent, AO.bContact ? PF_FloatRGBA : PF_A32B32G32R32F, FClearValueBinding::None,
            TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.AOSeedMoments"));
        AO.Geometry = AddAOStage(GraphBuilder, View, Input, SceneTextures, 0, AO, nullptr, FIntPoint::ZeroValue, 0, Seed);
        AO.Moments = Seed;
        if (AO.bContact) { return AO; }
        AO.Moments = AddAOStage(GraphBuilder, View, Input, SceneTextures, 1, AO, nullptr, FIntPoint(1,0));
        AO.Moments = AddAOStage(GraphBuilder, View, Input, SceneTextures, 1, AO, nullptr, FIntPoint(0,1));
        return AO;
    }

    struct FSharedHardAO
    {
        bool bRegion;
        float Threshold;
        const FDeferredToonAOHistory* Previous;
        FRDGTextureRef Mask;
        FRDGTextureRef Moments;
        TSharedPtr<FDeferredToonAOHistory> Next;
    };

    // Share compatible decisions, including across profiles with the same threshold.
    static FRDGTextureRef AddAOHardMask(FRDGBuilder& GraphBuilder, const FViewInfo& View,
        const FScreenPassTexture& Input, TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures,
        const FDeferredToonVolumeSceneProxy& Volume, const FDeferredToonHistoryKey& HistoryKey, FDeferredToonAOTextures& AO, TArray<FSharedHardAO>& Cache)
    {
        const float Hysteresis = FMath::Clamp(CVarDeferredToonAOHysteresis.GetValueOnRenderThread(), 0.0f, 0.2f);
        const float TemporalWeight = AO.bContact ? 0.f : FMath::Clamp(CVarDeferredToonAOTemporalWeight.GetValueOnRenderThread(), 0.0f, 0.95f);
        const bool bTemporal = View.ViewState && Hysteresis > 0;
        const FVector2f ConfirmationSettings(
            float(FMath::Clamp(CVarDeferredToonAODarkConfirmationFrames.GetValueOnRenderThread(), 1, 8)),
            float(FMath::Clamp(CVarDeferredToonAOMinDarkSupport.GetValueOnRenderThread(), 0, 9)));
        // Fixed kernel in contact mode. A distinct key prevents mixing history layouts on a live switch.
        const FVector4f Settings(AO.bContact ? -1.f : CVarDeferredToonAOFilterRadius.GetValueOnRenderThread(),
            AO.bContact ? 0.f : CVarDeferredToonAOFilterConservatism.GetValueOnRenderThread(), Hysteresis,
            float(CVarDeferredToonAOCleanup.GetValueOnRenderThread() != 0));
        const auto& Textures = View.GetSceneTextures();
        const int32 Providers = (Textures.ToonSkyDiffuseBeforeAO && HasBeenProduced(Textures.ToonSkyDiffuseBeforeAO) ? 1 : 0)
            | (Textures.ToonLumenDiffuseBeforeShortAO && HasBeenProduced(Textures.ToonLumenDiffuseBeforeShortAO) ? 2 : 0);
        static const IConsoleVariable* ShortAO = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.ScreenProbeGather.ShortRangeAO"));
        const FIntVector SourceSettings(int32(View.FinalPostProcessSettings.DynamicGlobalIlluminationMethod), Providers,
            ShortAO ? ShortAO->GetInt() : 0);
        const bool bShare = CVarToonShareAO.GetValueOnRenderThread() != 0;
        const FDeferredToonAOHistoryKey EffectKey{HistoryKey.EffectScope(bShare), Volume.IndirectOcclusionThreshold};
        const auto* Previous = View.PrevViewInfo.DeferredToonAOHistories.Find(EffectKey);
        const FDeferredToonAOHistory* History = Previous ? Previous->Get() : nullptr;
        if (!bTemporal || View.bCameraCut || View.bPrevTransformsReset || !History || !History->State || !History->Visibility
            || !View.PrevViewInfo.DeferredToonAOGeometry || History->ViewRect != Input.ViewRect
            || History->State->GetDesc().Extent != Input.Texture->Desc.Extent
            || History->Visibility->GetDesc().Extent != Input.Texture->Desc.Extent
            || View.PrevViewInfo.DeferredToonAOGeometry->GetDesc().Extent != Input.Texture->Desc.Extent
            || History->SourceSettings != SourceSettings
            || History->FilterSettings != Settings
            || History->TemporalWeight != TemporalWeight || History->ConfirmationSettings != ConfirmationSettings)
        {
            History = nullptr;
        }
        UE_LOG(LogDeferredToonHistory, Verbose, TEXT("AO region=%d previous=%d valid=%d representative=%s"),
            HistoryKey.bRegion, Previous != nullptr, History != nullptr, *Volume.GetStableSortPath());
        if (bShare)
        {
            for (const FSharedHardAO& Entry : Cache)
            {
                if (Entry.bRegion == HistoryKey.bRegion && Entry.Threshold == EffectKey.Threshold && Entry.Previous == History)
                {
                    AO.Moments = Entry.Moments;
                    // The first regional draw has already published this key. Overlays still register per owner.
                    if (!HistoryKey.bRegion && Entry.Next && View.ViewState && !View.bStatePrevViewInfoIsReadOnly)
                    {
                        View.ViewState->PrevFrameViewInfo.DeferredToonAOHistories.Add(EffectKey, Entry.Next);
                    }
                    return Entry.Mask;
                }
            }
        }
        FRDGTextureRef Mask = nullptr;
        FRDGTextureRef Reprojection = nullptr;
        if (AO.bContact)
        {
            Mask = ClassifyAOContact(GraphBuilder, View, Input, SceneTextures, AO, EffectKey.Threshold,
                bTemporal ? Hysteresis : 0.f, uint32(ConfirmationSettings.Y));
        }
        else if (bTemporal)
        {
            Reprojection = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(
                Input.Texture->Desc.Extent, PF_G16R16F, FClearValueBinding::None,
                TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.AOReprojection"));
            Mask = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent, PF_R16F,
                FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.AOThresholdMask"));
            AO.Moments = AddAOStage(GraphBuilder, View, Input, SceneTextures, 6, AO, nullptr,
                FIntPoint::ZeroValue, Volume.IndirectOcclusionThreshold, Reprojection, History, nullptr, Mask);
        }
        else
        {
            Mask = AddAOStage(GraphBuilder, View, Input, SceneTextures, 2, AO, nullptr,
                FIntPoint::ZeroValue, Volume.IndirectOcclusionThreshold);
        }
        if (!AO.bContact && CVarDeferredToonAOCleanup.GetValueOnRenderThread() != 0)
        {
            Mask = AddAOStage(GraphBuilder, View, Input, SceneTextures, 3, AO, Mask);
            if (!bTemporal)
            {
                Mask = AddAOStage(GraphBuilder, View, Input, SceneTextures, 4, AO, Mask,
                    FIntPoint::ZeroValue, Volume.IndirectOcclusionThreshold);
            }
        }
        if (!bTemporal && !AO.bContact)
        {
            if (bShare) { Cache.Add({HistoryKey.bRegion, EffectKey.Threshold, History, Mask, AO.Moments, nullptr}); }
            return Mask;
        }
        const FRDGTextureRef ConfirmedVisibility = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(
            Input.Texture->Desc.Extent, AO.bContact ? PF_R16F : PF_FloatRGBA, FClearValueBinding::None,
            TexCreate_ShaderResource | TexCreate_RenderTargetable), AO.bContact
                ? TEXT("DeferredToon.AOContactFrames") : TEXT("DeferredToon.AOConfirmedVisibilityHistory"));
        // Stage 7 stores only a consecutive-frame count in R16F, no continuous visibility history.
        const FRDGTextureRef State = AddAOStage(GraphBuilder, View, Input, SceneTextures, AO.bContact ? 7 : 5, AO, Mask,
            FIntPoint::ZeroValue, Volume.IndirectOcclusionThreshold, ConfirmedVisibility, AO.bContact ? History : nullptr, Reprojection);
        TSharedPtr<FDeferredToonAOHistory> Next;
        if (bTemporal && !View.bStatePrevViewInfoIsReadOnly)
        {
            Next = MakeShared<FDeferredToonAOHistory>();
            Next->ViewRect = Input.ViewRect;
            Next->ValidRect = AO.WorkRects.Valid;
            Next->FilterSettings = Settings;
            Next->TemporalWeight = TemporalWeight;
            Next->ConfirmationSettings = ConfirmationSettings;
            Next->SourceSettings = SourceSettings;
            View.ViewState->PrevFrameViewInfo.DeferredToonAOHistories.Add(EffectKey, Next);
            GraphBuilder.QueueTextureExtraction(State, &Next->State);
            GraphBuilder.QueueTextureExtraction(ConfirmedVisibility, &Next->Visibility);
        }
        if (bShare) { Cache.Add({HistoryKey.bRegion, EffectKey.Threshold, History, State, AO.Moments, Next}); }
        return State;
    }

    static bool NeedsHardAO(const FDeferredToonVolumeSceneProxy& Volume, uint32 DebugView)
    {
        const bool Active = (Volume.bOverrideSkyOcclusion && Volume.SkyOcclusionStrength > 0.0f)
            || (Volume.bOverrideLumenShortRangeAO && Volume.LumenShortRangeAOStrength > 0.0f);
        return DebugView == 38u || (Volume.bHardIndirectOcclusion
            && (DebugView == 37u || (DebugView == 0u && uint32(Volume.OutputMode) == 4u && Active && Volume.BlendWeight > 0.0f)));
    }

	class FDeferredToonVolumePS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FDeferredToonVolumePS);
		SHADER_USE_PARAMETER_STRUCT(FDeferredToonVolumePS, FGlobalShader);
        class FOutlineFeatures : SHADER_PERMUTATION_BOOL("TOON_OUTLINE_FEATURES");
        class FOutlineLayers : SHADER_PERMUTATION_BOOL("TOON_OUTLINE_LAYERS");
        class FBatched : SHADER_PERMUTATION_BOOL("TOON_BATCHED_VOLUMES");
        class FRegionShadeCull : SHADER_PERMUTATION_BOOL("TOON_REGION_SHADE_CULL");
        class FStructure : SHADER_PERMUTATION_BOOL("TOON_STRUCTURE_LIGHTING");
        using FPermutationDomain = TShaderPermutationDomain<FOutlineFeatures, FOutlineLayers, FBatched, FRegionShadeCull, FStructure>;

        static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& Env)
        {
            FGlobalShader::ModifyCompilationEnvironment(Parameters, Env);
            if (FPermutationDomain(Parameters.PermutationId).Get<FStructure>())
            {
                FForwardLightingParameters::ModifyCompilationEnvironment(Parameters.Platform, Env);
            }
        }

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			const FPermutationDomain Permutation(Parameters.PermutationId);
            if (Permutation.Get<FOutlineLayers>() && !Permutation.Get<FOutlineFeatures>()) { return false; }
            // The FXC batch incurs excessive compile time and runtime spilling.
            if ((Permutation.Get<FBatched>() || Permutation.Get<FStructure>()) && !IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6)) { return false; }
            return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5)
				&& !IsForwardShadingEnabled(Parameters.Platform);
		}

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
			SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
			SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
            SHADER_PARAMETER_STRUCT_INCLUDE(FToonVSMReceiverParameters, Structure)
            SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FForwardLightUniformParameters, ForwardLightStruct)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, StructureSunTexture)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, StructureChannels)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint4>, StructureMask)
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, StructureGridCounts)
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, StructureGridIndices)
            SHADER_PARAMETER(FVector4f, StructureSunDirection)
            SHADER_PARAMETER(FVector4f, StructureSunColor)
            SHADER_PARAMETER(FVector2f, StructureWidths)
            SHADER_PARAMETER(uint32, StructureMode)
            SHADER_PARAMETER(uint32, StructureHasChannels)
            SHADER_PARAMETER(uint32, StructureLocalCount)
            SHADER_PARAMETER(uint32, StructureMaxGrid)
            SHADER_PARAMETER(uint32, StructureSlots)
            SHADER_PARAMETER_ARRAY(FVector4f, ToonVolumeData, [MaxBatchVolumes * 217])
            SHADER_PARAMETER(uint32, ToonVolumeCount)
            SHADER_PARAMETER(uint32, bFirstVolumePass)
            SHADER_PARAMETER_RDG_TEXTURE_ARRAY(Texture2D, BatchShadowTexture, [MaxBatchVolumes])
            SHADER_PARAMETER_RDG_TEXTURE_ARRAY(Texture3D, BatchShadowColorVolume, [MaxBatchVolumes])
            SHADER_PARAMETER_RDG_TEXTURE_ARRAY(Texture2D, BatchReflectionStateTexture, [MaxBatchVolumes])
            SHADER_PARAMETER_RDG_TEXTURE_ARRAY(Texture2D, BatchReflectionFilteredColorTexture, [MaxBatchVolumes])
            SHADER_PARAMETER_RDG_TEXTURE_ARRAY(Texture2D, BatchAOMaskTexture, [MaxBatchVolumes])
            SHADER_PARAMETER_RDG_TEXTURE_ARRAY(Texture2D, BatchAOMomentsTexture, [MaxBatchVolumes])
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneColorTexture)
			// [DeferredToon] Preserve the original residual across overlapping volumes.
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OriginalSceneColorTexture)
			SHADER_PARAMETER_SAMPLER(SamplerState, SceneColorSampler)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ShadowBufferTexture)
			SHADER_PARAMETER_SAMPLER(SamplerState, ShadowBufferSampler)
			// [DeferredToon] Explicit binding for the split direct-specular semantic.
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SpecularBufferTexture)
			SHADER_PARAMETER_SAMPLER(SamplerState, SpecularBufferSampler)
			SHADER_PARAMETER_RDG_TEXTURE(Texture3D, ShadowColorVolume)
			SHADER_PARAMETER_SAMPLER(SamplerState, ShadowColorVolumeSampler)
			SHADER_PARAMETER(FMatrix44f, WorldToLocal)
            SHADER_PARAMETER(FMatrix44f, WorldToRegionTexture)
            SHADER_PARAMETER(uint32, bWorldTextureMapping)
            SHADER_PARAMETER(uint32, RegionStyleIndex)
            SHADER_PARAMETER(FVector3f, RegionSilhouetteColor)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FarImageTexture)
            SHADER_PARAMETER(uint32, FarImagePreview)
            SHADER_PARAMETER(uint32, HasFarSurface)
            SHADER_PARAMETER(float, FarTop)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FarDirectTexture)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, RegionSelectionTexture)
			SHADER_PARAMETER(FVector3f, LocalBoxExtent)
			SHADER_PARAMETER(float, EdgeFalloff)
			SHADER_PARAMETER(float, ShadowColorVolumeWeight)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PreviousOutlineFeatures)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PreviousOutlineLayers)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PreviousOutlineTexture)
            SHADER_PARAMETER(uint32, OutlineOwnerIndex)
			SHADER_PARAMETER(float, BlendWeight)
			SHADER_PARAMETER(uint32, OutputMode)
			// [DeferredToon] Linear authored endpoints for independent output.
			SHADER_PARAMETER(float, BaseColorWeight)
            SHADER_PARAMETER_ARRAY(FVector4f, MaterialWeights, [FDeferredToonVolumeSceneProxy::MaterialClassCount])
            SHADER_PARAMETER_ARRAY(FVector4f, MaterialTints, [FDeferredToonVolumeSceneProxy::MaterialClassCount])
			SHADER_PARAMETER(float, ToonShadowThreshold)
			SHADER_PARAMETER(FVector4f, ToonLitColor)
			SHADER_PARAMETER(FVector4f, ToonDarkColor)
			// [DeferredToon] Visible direct layer and box-local texture mapping.
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ShadowTexture)
			SHADER_PARAMETER_SAMPLER(SamplerState, ShadowTextureSampler)
			SHADER_PARAMETER(uint32, bShadowTextureValid)
			SHADER_PARAMETER(uint32, bEffectiveLightAvailable)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, EffectiveLightBufferTexture) // [DeferredToon] Explicit provider binding avoids changing every scene-texture shader.
			SHADER_PARAMETER(float, EffectiveLightThreshold)
			// [DeferredToon] Sorted discrete palette, no per-band shader permutations.
			SHADER_PARAMETER(uint32, LightBandCount)
			SHADER_PARAMETER_ARRAY(FVector4f, LightBandParams, [FDeferredToonVolumeSceneProxy::MaxLightBands])
			SHADER_PARAMETER_ARRAY(FVector4f, LightBandColors, [FDeferredToonVolumeSceneProxy::PaletteSize])
			SHADER_PARAMETER(float, LitColorReplaceWeight)
			SHADER_PARAMETER(float, ShadowColorReplaceWeight)
			SHADER_PARAMETER(float, OtherLightingWeight)
			// [DeferredToon] Explicit optional provider; no global scene uniform ABI change.
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D, IndirectDiffuseTexture)
			SHADER_PARAMETER(uint32, bIndirectDiffuseAvailable)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, IndirectSpecularTexture)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ReflectionClassifierTexture)
        SHADER_PARAMETER(uint32, bReflectionClassifierAvailable)
            SHADER_PARAMETER(uint32, bIndirectSpecularAvailable)
            SHADER_PARAMETER(uint32, bOverrideIndirectSpecular)
            SHADER_PARAMETER(uint32, bOnlyTaggedReflections)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ReflectionDecalMaskTexture)
            SHADER_PARAMETER(float, IndirectSpecularIntensity)
            SHADER_PARAMETER(uint32, ReflectionStyle)
            SHADER_PARAMETER(float, ReflectionDetailRadius)
            SHADER_PARAMETER(uint32, ReflectionBandCount)
            SHADER_PARAMETER(float, ReflectionBandRange)
            SHADER_PARAMETER(FVector4f, ReflectionDarkColor)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ReflectionStateTexture)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ReflectionFilteredColorTexture)
            SHADER_PARAMETER(uint32, bReflectionStateAvailable)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, EmissiveTexture)
            SHADER_PARAMETER(uint32, bEmissiveAvailable)
            SHADER_PARAMETER(uint32, bOverrideEmissive)
            SHADER_PARAMETER(float, EmissiveIntensity)
            SHADER_PARAMETER(uint32, MaterialOcclusionMode)
            SHADER_PARAMETER(float, MaterialOcclusionStrength)
            SHADER_PARAMETER(float, MaterialOcclusionThreshold)
            // [DeferredToon] Visible direct-specular band controls.
            SHADER_PARAMETER(uint32, bSpecularAvailable)
            SHADER_PARAMETER(uint32, DirectSpecularStyle)
            SHADER_PARAMETER(float, DirectSpecularThreshold)
            SHADER_PARAMETER(uint32, SpecularBandCount)
            SHADER_PARAMETER_ARRAY(FVector4f, SpecularBandParams, [8])
            SHADER_PARAMETER(uint32, DirectSpecularColorMode)
            SHADER_PARAMETER(FVector4f, DirectSpecularColor)
            SHADER_PARAMETER(float, DirectSpecularIntensity)
			SHADER_PARAMETER(uint32, bOverrideIndirectDiffuse)
			SHADER_PARAMETER(uint32, IndirectDiffuseStyle)
            SHADER_PARAMETER(float, IndirectDiffuseThreshold)
            SHADER_PARAMETER(FVector4f, IndirectDiffuseDarkColor)
            SHADER_PARAMETER(float, IndirectDiffuseIntensity)
			SHADER_PARAMETER(FVector4f, IndirectDiffuseColor)
			SHADER_PARAMETER(float, IndirectDiffuseColorReplaceWeight)
			// [DeferredToon] RGB before AO, alpha visibility or -1 invalid.
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SkyDiffuseBeforeAOTexture)
			SHADER_PARAMETER(uint32, bSkyOcclusionAvailable)
			SHADER_PARAMETER(uint32, bOverrideSkyOcclusion)
			SHADER_PARAMETER(float, SkyOcclusionStrength)
			SHADER_PARAMETER(FVector4f, SkyOcclusionColor)
			SHADER_PARAMETER(float, SkyOcclusionColorReplaceWeight)
			// [DeferredToon] One packed, shared RT for native Lumen short-range AO.
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D, LumenDiffuseBeforeShortAOTexture)
			SHADER_PARAMETER(uint32, bLumenShortAOAvailable)
			SHADER_PARAMETER(uint32, bOverrideLumenShortRangeAO)
			SHADER_PARAMETER(float, LumenShortRangeAOStrength)
			SHADER_PARAMETER(uint32, bHardIndirectOcclusion)
            SHADER_PARAMETER(float, IndirectOcclusionThreshold)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOMomentsTexture)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOGeometryTexture)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AOMaskTexture)
            SHADER_PARAMETER(uint32, bFilteredAOAvailable)
            SHADER_PARAMETER(FVector3f, ToonSSAOParams)
            SHADER_PARAMETER(uint32, AOFilterDebug)
            SHADER_PARAMETER(uint32, bUnifiedIndirectOcclusion) // [DeferredToon]
			SHADER_PARAMETER(float, ShadowTextureWeight)
			SHADER_PARAMETER(FVector2f, ShadowTextureTiling)
			SHADER_PARAMETER(FVector2f, ShadowTextureOffset)
            SHADER_PARAMETER(FVector4f, ShadowTextureVariationParams)
			SHADER_PARAMETER(float, Priority)
			SHADER_PARAMETER(uint32, bShadowColorVolumeValid)
			SHADER_PARAMETER(uint32, DebugView)
			// [DeferredToon] Keep semantic input binding fixed-size.  The registry
			// may grow without changing this shader parameter layout.
			SHADER_PARAMETER_SCALAR_ARRAY(uint32, InputIds, [InputLayerCount])
			SHADER_PARAMETER_SCALAR_ARRAY(uint32, InputChannels, [InputLayerCount])
			SHADER_PARAMETER_SCALAR_ARRAY(uint32, InputAvailability, [InputLayerCount])
			SHADER_PARAMETER_SCALAR_ARRAY(float, InputWeights, [InputLayerCount])
			SHADER_PARAMETER_SCALAR_ARRAY(uint32, InputInverts, [InputLayerCount])
			SHADER_PARAMETER_SCALAR_ARRAY(uint32, InputOperations, [InputLayerCount])
			SHADER_PARAMETER_ARRAY(FVector4f, InputDefaults, [InputLayerCount])
			SHADER_PARAMETER(uint32, InputNumLayers)
			SHADER_PARAMETER_SCALAR_ARRAY(float, FalloffSamples, [CurveSampleCount])
			SHADER_PARAMETER_ARRAY(FVector4f, LightingColorSamples, [CurveSampleCount])
			RENDER_TARGET_BINDING_SLOTS()
		END_SHADER_PARAMETER_STRUCT()
	};

	IMPLEMENT_GLOBAL_SHADER(FDeferredToonVolumePS, "/Engine/Private/PostProcessDeferredToonVolumes.usf", "MainPS", SF_Pixel);

	// [DeferredToon] Only authored layers enter the style evaluator. Canonical
	// diagnostics and diffuse mapping bind providers independently of this list.
	static void FillInputBinding(FDeferredToonVolumePS::FParameters& Parameters, const FDeferredToonVolumeSceneProxy& Volume)
	{
		// [DeferredToon] Both authoring paths feed the same fixed renderer ABI:
		// the component inline stack is only a convenience for the details panel.
		const bool bUseProfile = (Volume.bUseStyleProfile || Volume.bUseInlineStyleLayers) && Volume.InputStack.NumLayers > 0;
		Parameters.InputNumLayers = bUseProfile ? FMath::Min<uint32>(Volume.InputStack.NumLayers, InputLayerCount) : 0u;
		for (int32 Index = 0; Index < InputLayerCount; ++Index)
		{
			const FDeferredToonInputLayer Layer = bUseProfile
				? Volume.InputStack.Layers[Index]
				: FDeferredToonInputRegistry::MakeFallbackLayer(EDeferredToonInputId::Unknown);
			const FDeferredToonInputDescriptor* Descriptor = FDeferredToonInputRegistry::ResolveDescriptor(Layer.InputId);
			GET_SCALAR_ARRAY_ELEMENT(Parameters.InputIds, Index) = static_cast<uint32>(Layer.InputId);
			GET_SCALAR_ARRAY_ELEMENT(Parameters.InputChannels, Index) = static_cast<uint32>(Layer.Channel);
			GET_SCALAR_ARRAY_ELEMENT(Parameters.InputAvailability, Index) = Descriptor && Descriptor->bAvailable && Layer.Weight > 0.0f
				&& (Descriptor->Source != EDeferredToonInputSource::EffectiveLightBuffer || Parameters.bEffectiveLightAvailable != 0u)
                && (Descriptor->Source != EDeferredToonInputSource::IndirectDiffuseBuffer || Parameters.bIndirectDiffuseAvailable != 0u)
                && (Descriptor->Source != EDeferredToonInputSource::SkyDiffuseBeforeAOBuffer || Parameters.bSkyOcclusionAvailable != 0u)
                && (Descriptor->Source != EDeferredToonInputSource::IndirectOcclusionBuffers || (Parameters.bSkyOcclusionAvailable != 0u || Parameters.bLumenShortAOAvailable != 0u)) ? 1u : 0u; // [DeferredToon]
			GET_SCALAR_ARRAY_ELEMENT(Parameters.InputWeights, Index) = Layer.Weight;
			GET_SCALAR_ARRAY_ELEMENT(Parameters.InputInverts, Index) = Layer.bInvert;
			GET_SCALAR_ARRAY_ELEMENT(Parameters.InputOperations, Index) = static_cast<uint32>(Layer.Operation);
			Parameters.InputDefaults[Index] = Descriptor ? Descriptor->DefaultValue : FVector4f(0.0f, 0.0f, 0.0f, 1.0f);
		}
	}

    // Resolve only in a scene containing the exact target component. Other editor worlds,
    // PIE duplicates, thumbnails and scene/reflection captures must not inherit the preview.
    static DeferredToonDebugPreview::FState ResolvePreview(
        const FViewInfo& View, const TArray<FDeferredToonVolumeSceneProxy*>& Volumes)
    {
        const auto& State = DeferredToonDebugPreview::Get_RenderThread();
        if (!View.bIsSceneCapture && !View.bIsReflectionCapture && State.bActive)
        {
            for (const auto* Volume : Volumes)
            {
                if (Volume && State.Matches(Volume->DebugPreviewKey)) { return State; }
            }
        }
        return {};
    }

    static uint32 ResolveDebugView(const FDeferredToonVolumeSceneProxy& Volume,
        const DeferredToonDebugPreview::FState& Preview)
    {
        if (Preview.bActive) { return uint32(Preview.ShaderId); }
        return Volume.DebugView == 255u ? uint32(GetDeferredToonVolumeDebugView()) : FMath::Min<uint32>(Volume.DebugView, uint32(EDeferredToonDebugView::MaterialWeights));
    }

    static void SelectViewVolumes(const FViewInfo& View, const DeferredToonDebugPreview::FState& Preview,
        TArray<FDeferredToonVolumeSceneProxy*>& Volumes)
    {
        if (Preview.bActive && Preview.ShaderId != 0)
        {
            // Resolve the exact target before the cap, even when it is offscreen or
            // lower priority than many other regions. Diagnostics are fullscreen.
            Volumes.RemoveAll([&Preview](const auto* V) { return !Preview.Matches(V->DebugPreviewKey); });
        }
        if (CVarToonCullVolumes.GetValueOnRenderThread() != 0
            && !Volumes.ContainsByPredicate([&](const auto* V) { return ResolveDebugView(*V, Preview) != 0u; }))
        {
            Volumes.RemoveAll([&](const auto* V)
            {
                const FBox& Bounds = V->GetWorldBounds();
                return V->BlendWeight <= 0.0f || (Bounds.IsValid && !View.ViewFrustum.IntersectBox(Bounds.GetCenter(), Bounds.GetExtent()));
            });
        }
        // Preserve ordered compositing among the remaining candidates. Screen-off
        // and zero-weight regions must not consume the visible region budget.
        const int32 MaxVisible = FMath::Clamp(CVarToonMaxVisible.GetValueOnRenderThread(), 1, 1024);
        if (Volumes.Num() > MaxVisible) { Volumes.SetNum(MaxVisible, EAllowShrinking::No); }
    }

    static FDeferredToonVolumePS::FParameters* PrepareVolume(
        FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& Input,
        const FScreenPassTexture& OriginalSceneColor, const FDeferredToonVolumeSceneProxy& Volume,
        const FVector3f& SSAOParams, TMap<float, FRDGTextureRef>& StableMasks,
        const FDeferredToonAOTextures& SharedAO, TArray<FSharedHardAO>& AOCache, FDeferredToonReflectionCache& ReflectionCache,
        const DeferredToonDebugPreview::FState& Preview,
        TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures,
        uint32 OutlineOwnerIndex,
        FRDGTextureRef RegionSelection, uint32 RegionStyleIndex, bool bFarOnly, const FDeferredToonDistanceViewData* DistanceProfile)
    {
        const FScreenPassTextureViewport InputViewport(Input);
        const uint32 RequestedDebug = ResolveDebugView(Volume, Preview);
        const uint32 DebugView = IsDeferredToonOutlineDebug(RequestedDebug) ? 0u : RequestedDebug;
		const auto HistoryKey = FDeferredToonHistoryKey::ForVolume(Volume, RegionStyleIndex != 0u);
		FDeferredToonVolumePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FDeferredToonVolumePS::FParameters>();
		PassParameters->View = View.ViewUniformBuffer;
		PassParameters->Input = GetScreenPassTextureViewportParameters(InputViewport);
		PassParameters->SceneTextures = SceneTextures;
		PassParameters->SceneColorTexture = Input.Texture;
		PassParameters->OriginalSceneColorTexture = OriginalSceneColor.Texture; // [DeferredToon]
		PassParameters->SceneColorSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		// [DeferredToon] Consume the native ShadowBuffer directly.  The custom
		// history path was removed because it accumulated camera-space pixels
		// without reprojection and produced severe moving-camera ghosting.
		PassParameters->ShadowBufferTexture = (*SceneTextures)->ShadowBufferTexture;
		PassParameters->ShadowBufferSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->SpecularBufferTexture = (*SceneTextures)->SpecularBufferTexture;
		PassParameters->SpecularBufferSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		FRHITexture* ShadowColorVolume = Volume.GetShadowColorVolumeRHI();
		PassParameters->ShadowColorVolume = ShadowColorVolume
			? RegisterExternalTexture(GraphBuilder, ShadowColorVolume, TEXT("DeferredToonVolume.ShadowColorVolume"))
			: GBlackVolumeTexture->TextureRHI.IsValid()
				? RegisterExternalTexture(GraphBuilder, GBlackVolumeTexture->TextureRHI.GetReference(), TEXT("DeferredToonVolume.BlackVolume"))
				: nullptr;
		PassParameters->ShadowColorVolumeSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->WorldToLocal = FMatrix44f(Volume.GetInverseTransform().ToMatrixWithScale());
        PassParameters->WorldToRegionTexture = Volume.WorldToRegionTexture;
        PassParameters->bWorldTextureMapping = Volume.bRegionComposition ? 1u : 0u;
        PassParameters->RegionStyleIndex = RegionStyleIndex;
        const FLinearColor SilhouetteColor = DistanceProfile ? DistanceProfile->SilhouetteColor : FLinearColor::Black;
        PassParameters->RegionSilhouetteColor = FVector3f(SilhouetteColor.R, SilhouetteColor.G, SilhouetteColor.B);
        PassParameters->RegionSelectionTexture = RegionSelection ? RegionSelection : GSystemTextures.GetBlackDummy(GraphBuilder);
		PassParameters->LocalBoxExtent = FVector3f(Volume.LocalBoxExtent);
		PassParameters->EdgeFalloff = Volume.EdgeFalloff;
		PassParameters->ShadowColorVolumeWeight = Volume.ShadowColorVolumeWeight;
        PassParameters->OutlineOwnerIndex = OutlineOwnerIndex;
		PassParameters->BlendWeight = Volume.BlendWeight;
		PassParameters->OutputMode = uint32(Volume.OutputMode);
		// [DeferredToon] Colors are scene-linear, pre-exposed once in the shader.
		PassParameters->BaseColorWeight = Volume.BaseColorWeight;
        for (int32 Id = 0; Id < FDeferredToonVolumeSceneProxy::MaterialClassCount; ++Id)
        {
            PassParameters->MaterialWeights[Id] = Volume.MaterialWeights[Id];
            PassParameters->MaterialTints[Id] = Volume.MaterialTints[Id];
        }
		PassParameters->ToonShadowThreshold = Volume.ToonShadowThreshold;
		PassParameters->ToonLitColor = FVector4f(Volume.ToonLitColor.R, Volume.ToonLitColor.G, Volume.ToonLitColor.B, Volume.ToonLitColor.A);
		PassParameters->ToonDarkColor = FVector4f(Volume.ToonDarkColor.R, Volume.ToonDarkColor.G, Volume.ToonDarkColor.B, Volume.ToonDarkColor.A);
		// [DeferredToon] Raw inputs stay independent of authored style stack order.
		PassParameters->EffectiveLightThreshold = Volume.EffectiveLightThreshold;
		// [DeferredToon] Copy every slot, including zeroed inactive entries.
		PassParameters->LightBandCount = Volume.LightBandCount;
		for (int32 Index = 0; Index < FDeferredToonVolumeSceneProxy::MaxLightBands; ++Index)
		{
			PassParameters->LightBandParams[Index] = Volume.LightBandParams[Index];
        }
        for (int32 Index = 0; Index < FDeferredToonVolumeSceneProxy::PaletteSize; ++Index)
        {
            PassParameters->LightBandColors[Index] = Volume.LightBandColors[Index];
		}
		PassParameters->LitColorReplaceWeight = Volume.LitColorReplaceWeight;
		PassParameters->ShadowColorReplaceWeight = Volume.ShadowColorReplaceWeight;
		PassParameters->OtherLightingWeight = Volume.OtherLightingWeight;
        // [DeferredToon] Alpha coverage distinguishes unsupported pixels from valid zero GI.
        const FRDGTextureRef IndirectTexture = View.GetSceneTextures().ToonIndirectDiffuse;
        PassParameters->bIndirectDiffuseAvailable = IndirectTexture && HasBeenProduced(IndirectTexture) ? 1u : 0u;
        PassParameters->IndirectDiffuseTexture = PassParameters->bIndirectDiffuseAvailable ? IndirectTexture : GSystemTextures.GetBlackDummy(GraphBuilder);
        const FRDGTextureRef IndirectSpecularTexture = View.GetSceneTextures().ToonIndirectSpecular;
        PassParameters->bIndirectSpecularAvailable = IndirectSpecularTexture && HasBeenProduced(IndirectSpecularTexture) ? 1u : 0u;
        PassParameters->IndirectSpecularTexture = PassParameters->bIndirectSpecularAvailable ? IndirectSpecularTexture : GSystemTextures.GetBlackDummy(GraphBuilder);
        const FRDGTextureRef Classifier = View.GetSceneTextures().ToonReflectionClassifier;
        PassParameters->bReflectionClassifierAvailable = Classifier && HasBeenProduced(Classifier);
        PassParameters->ReflectionClassifierTexture = PassParameters->bReflectionClassifierAvailable ? Classifier : GSystemTextures.GetBlackDummy(GraphBuilder);
        // [DeferredToon] Missing exports retain the native residual, never synthesize a band.
        PassParameters->bSpecularAvailable = View.GetSceneTextures().SpecularBuffer && HasBeenProduced(View.GetSceneTextures().SpecularBuffer) ? 1u : 0u;
        PassParameters->DirectSpecularStyle = Volume.DirectSpecularStyle;
        PassParameters->DirectSpecularThreshold = Volume.DirectSpecularThreshold;
        PassParameters->SpecularBandCount = Volume.SpecularBandCount;
        static_assert(FDeferredToonVolumeSceneProxy::MaxSpecularBands == 8);
        for (int32 Index = 0; Index < 8; ++Index) { PassParameters->SpecularBandParams[Index] = Volume.SpecularBandParams[Index]; }
        PassParameters->DirectSpecularColorMode = Volume.DirectSpecularColorMode;
        PassParameters->DirectSpecularColor = FVector4f(Volume.DirectSpecularColor);
        PassParameters->DirectSpecularIntensity = Volume.DirectSpecularIntensity;
        const FRDGTextureRef EmissiveTexture = View.GetSceneTextures().ToonEmissive;
        PassParameters->bEmissiveAvailable = EmissiveTexture && HasBeenProduced(EmissiveTexture) ? 1u : 0u;
        PassParameters->EmissiveTexture = PassParameters->bEmissiveAvailable ? EmissiveTexture : GSystemTextures.GetBlackDummy(GraphBuilder);
        PassParameters->bOverrideEmissive = Volume.bOverrideEmissive ? 1u : 0u;
        PassParameters->EmissiveIntensity = Volume.EmissiveIntensity;
        PassParameters->MaterialOcclusionMode = Volume.MaterialOcclusionMode;
        PassParameters->MaterialOcclusionStrength = Volume.MaterialOcclusionStrength;
        PassParameters->MaterialOcclusionThreshold = Volume.MaterialOcclusionThreshold;
        PassParameters->bOverrideIndirectSpecular = Volume.bOverrideIndirectSpecular ? 1u : 0u;
        PassParameters->bOnlyTaggedReflections = Volume.bOnlyTaggedReflections ? 1u : 0u;
        const FRDGTextureRef DecalMask = View.GetSceneTextures().ToonReflectionDecalMask;
        PassParameters->ReflectionDecalMaskTexture = DecalMask && HasBeenProduced(DecalMask)
            ? DecalMask : GSystemTextures.GetBlackDummy(GraphBuilder);
        PassParameters->IndirectSpecularIntensity = Volume.IndirectSpecularIntensity;
        PassParameters->ReflectionStyle = Volume.ReflectionStyle;
        PassParameters->ReflectionDetailRadius = Volume.ReflectionDetailRadius;
        PassParameters->ReflectionBandCount = Volume.ReflectionBandCount;
        PassParameters->ReflectionBandRange = Volume.ReflectionBandRange;
        PassParameters->ReflectionDarkColor = FVector4f(Volume.ReflectionDarkColor.R, Volume.ReflectionDarkColor.G, Volume.ReflectionDarkColor.B, 1.0f);
        const bool bNeedsStyledReflection = (DebugView >= 51u && DebugView <= 53u)
            || (DebugView == 0u && Volume.IsEnabled() && Volume.BlendWeight > 0.0f
                && Volume.OutputMode == 4u && Volume.bOverrideIndirectSpecular && Volume.IndirectSpecularIntensity > 0.0f);
        FRDGTextureRef ReflectionFilteredColor = nullptr;
        const FRDGTextureRef ReflectionState = bNeedsStyledReflection
            ? AddDeferredToonReflectionStabilizationPass(GraphBuilder, View, OriginalSceneColor, SceneTextures, Volume, HistoryKey, DebugView == 0u, ReflectionCache, ReflectionFilteredColor) : nullptr;
        PassParameters->bReflectionStateAvailable = ReflectionState != nullptr;
        PassParameters->ReflectionStateTexture = ReflectionState ? ReflectionState : GSystemTextures.GetBlackDummy(GraphBuilder);
        PassParameters->ReflectionFilteredColorTexture = ReflectionFilteredColor ? ReflectionFilteredColor : GSystemTextures.GetBlackDummy(GraphBuilder);
        PassParameters->bOverrideIndirectDiffuse = Volume.bOverrideIndirectDiffuse ? 1u : 0u;
        PassParameters->IndirectDiffuseIntensity = Volume.IndirectDiffuseIntensity;
        PassParameters->IndirectDiffuseColor = FVector4f(Volume.IndirectDiffuseColor.R, Volume.IndirectDiffuseColor.G, Volume.IndirectDiffuseColor.B, 1);
        PassParameters->IndirectDiffuseColorReplaceWeight = Volume.IndirectDiffuseColorReplaceWeight;
        PassParameters->IndirectDiffuseStyle = Volume.IndirectDiffuseStyle;
        PassParameters->IndirectDiffuseThreshold = Volume.IndirectDiffuseThreshold;
        PassParameters->IndirectDiffuseDarkColor = FVector4f(Volume.IndirectDiffuseDarkColor.R, Volume.IndirectDiffuseDarkColor.G, Volume.IndirectDiffuseDarkColor.B, 1);
        // [DeferredToon] Allocation alone does not imply valid pixels; alpha is checked in HLSL.
        const FRDGTextureRef SkySplitTexture = View.GetSceneTextures().ToonSkyDiffuseBeforeAO;
        PassParameters->bSkyOcclusionAvailable = SkySplitTexture && HasBeenProduced(SkySplitTexture) ? 1u : 0u;
        PassParameters->SkyDiffuseBeforeAOTexture = PassParameters->bSkyOcclusionAvailable ? SkySplitTexture : GSystemTextures.GetBlackDummy(GraphBuilder);
        // Recover the pre-occlusion sky diffuse through the existing hard AO path.
        // The mask itself comes from ScreenSpaceAO, even with zero indirect intensity.
        PassParameters->ToonSSAOParams = SSAOParams;
        const bool bUseSSAO = SSAOParams.X > 0.f;
        PassParameters->bOverrideSkyOcclusion = (bUseSSAO || Volume.bOverrideSkyOcclusion) ? 1u : 0u;
        PassParameters->SkyOcclusionStrength = Volume.SkyOcclusionStrength;
        PassParameters->SkyOcclusionColor = FVector4f(Volume.SkyOcclusionColor.R, Volume.SkyOcclusionColor.G, Volume.SkyOcclusionColor.B, 1);
        PassParameters->SkyOcclusionColorReplaceWeight = bUseSSAO ? 0.f : Volume.SkyOcclusionColorReplaceWeight;
        // [DeferredToon] Both resource presence and pixel alpha are required.
        const FRDGTextureRef LumenSplitTexture = View.GetSceneTextures().ToonLumenDiffuseBeforeShortAO;
        PassParameters->bLumenShortAOAvailable = LumenSplitTexture && HasBeenProduced(LumenSplitTexture) ? 1u : 0u;
        PassParameters->LumenDiffuseBeforeShortAOTexture = PassParameters->bLumenShortAOAvailable ? LumenSplitTexture : GSystemTextures.GetBlackDummy(GraphBuilder);
        PassParameters->bOverrideLumenShortRangeAO = Volume.bOverrideLumenShortRangeAO ? 1u : 0u;
        PassParameters->LumenShortRangeAOStrength = Volume.LumenShortRangeAOStrength;
        PassParameters->bHardIndirectOcclusion = (bUseSSAO || Volume.bHardIndirectOcclusion) ? 1u : 0u;
        PassParameters->IndirectOcclusionThreshold = Volume.IndirectOcclusionThreshold;
        FRDGTextureRef HardMask = nullptr;
        FDeferredToonAOTextures VolumeAO = SharedAO;
        if (!bFarOnly && !bUseSSAO && SharedAO.Moments && NeedsHardAO(Volume, DebugView))
        {
            HardMask = AddAOHardMask(GraphBuilder, View, Input, SceneTextures, Volume, HistoryKey, VolumeAO, AOCache);
        }
        PassParameters->bFilteredAOAvailable = HardMask ? 1u : 0u;
        // The provider filter and stable SSAO are exclusive per slot. Reuse its
        // mask binding, keeping the provider diagnostics disabled for signed depth.
        if (!bFarOnly && SSAOParams.X == 3.f)
        {
            FRDGTextureRef& Mask = StableMasks.FindOrAdd(SSAOParams.Y);
            if (!Mask)
            {
                Mask = AddToonStableSSAO(GraphBuilder, View, OriginalSceneColor, SceneTextures, SSAOParams.Y);
            }
            HardMask = Mask;
        }
        PassParameters->AOMaskTexture = HardMask ? HardMask : GSystemTextures.GetBlackDummy(GraphBuilder);
        PassParameters->AOMomentsTexture = VolumeAO.Moments ? VolumeAO.Moments : GSystemTextures.GetBlackDummy(GraphBuilder);
        PassParameters->AOGeometryTexture = SharedAO.Geometry ? SharedAO.Geometry : GSystemTextures.GetBlackDummy(GraphBuilder);
        PassParameters->AOFilterDebug = Preview.bActive ? Preview.AOFilterMode : FMath::Clamp(CVarDeferredToonAOFilterDebug.GetValueOnRenderThread(), 0, 5);
        PassParameters->bUnifiedIndirectOcclusion = (bUseSSAO || Volume.bUnifiedIndirectOcclusion) ? 1u : 0u; // [DeferredToon]
		PassParameters->ShadowTextureWeight = Volume.ShadowTextureWeight;
		PassParameters->ShadowTextureTiling = FVector2f(Volume.ShadowTextureTiling);
		PassParameters->ShadowTextureOffset = FVector2f(Volume.ShadowTextureOffset);
        PassParameters->ShadowTextureVariationParams = Volume.ShadowTextureVariationParams;
        PassParameters->bEffectiveLightAvailable = View.GetSceneTextures().EffectiveLightBuffer && HasBeenProduced(View.GetSceneTextures().EffectiveLightBuffer) ? 1u : 0u;
        PassParameters->EffectiveLightBufferTexture = PassParameters->bEffectiveLightAvailable ? View.GetSceneTextures().EffectiveLightBuffer : GSystemTextures.GetBlackDummy(GraphBuilder);
        FRHITexture* ShadowTexture = Volume.GetShadowTextureRHI();
        PassParameters->bShadowTextureValid = ShadowTexture ? 1u : 0u;
        PassParameters->ShadowTexture = ShadowTexture
            ? RegisterExternalTexture(GraphBuilder, ShadowTexture, TEXT("DeferredToonVolume.ShadowTexture"))
            : GSystemTextures.GetBlackDummy(GraphBuilder);
        PassParameters->ShadowTextureSampler = TStaticSamplerState<SF_Trilinear, AM_Wrap, AM_Wrap, AM_Wrap>::GetRHI();
		PassParameters->Priority = float(Volume.GetPriority());
		PassParameters->bShadowColorVolumeValid = ShadowColorVolume ? 1u : 0u;
		PassParameters->DebugView = DebugView;
		FillInputBinding(*PassParameters, Volume);
		for (int32 Index = 0; Index < CurveSampleCount; ++Index)
		{
			// Scalar shader arrays use UE's packed layout; write them through the matching helper.
			GET_SCALAR_ARRAY_ELEMENT(PassParameters->FalloffSamples, Index) = Volume.FalloffSamples[Index];
			const FLinearColor Lighting = Volume.LightingColorSamples[Index];
			PassParameters->LightingColorSamples[Index] = FVector4f(Lighting.R, Lighting.G, Lighting.B, Lighting.A);
		}
        return PassParameters;
    }

    // Zero padding and copy only the field's bytes, including UE's packed scalar arrays.
    // The explicit row offsets are paired with DeferredToonVolumeBatch.ush.
    struct FToonVolumeBatchData
    {
#define TOON_PACK_FLOAT(Name, Offset, Count)
#define TOON_PACK_UINT(Name, Offset, Count)
#define TOON_PACK_MATRIX(Name, Offset, Count)
#define TOON_PACK_END(Count) FVector4f Rows[Count];
#include "PostProcess/DeferredToonVolumeBatch.inl"
#undef TOON_PACK_FLOAT
#undef TOON_PACK_UINT
#undef TOON_PACK_MATRIX
#undef TOON_PACK_END
    };

    static FScreenPassTextureSlice DrawVolumes(
        FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& Input,
        TConstArrayView<FDeferredToonVolumePS::FParameters*> Volumes, bool bBatched,
        FRDGTextureRef* OutlineFeatures, FRDGTextureRef* OutlineLayers, FRDGTextureRef* OutlineTexture)
    {
        check(!Volumes.IsEmpty() && Volumes.Num() <= MaxBatchVolumes);
        const FScreenPassTextureViewport InputViewport(Input);
        auto* PassParameters = Volumes[0];
        // Previous MRTs exist only after the first draw. Bind valid dummy SRVs
        // for that draw and initialize the shader outputs before any early out.
        const bool bFirstPass = PassParameters->OutlineOwnerIndex == 1u;
        PassParameters->bFirstVolumePass = bFirstPass;
        auto PreviousOrDummy = [&](FRDGTextureRef* Attachment)
        {
            check(!Attachment || (*Attachment == nullptr) == bFirstPass);
            return Attachment && *Attachment ? *Attachment : GSystemTextures.GetBlackDummy(GraphBuilder);
        };
        PassParameters->PreviousOutlineFeatures = PreviousOrDummy(OutlineFeatures);
        PassParameters->PreviousOutlineLayers = PreviousOrDummy(OutlineLayers);
        PassParameters->PreviousOutlineTexture = PreviousOrDummy(OutlineTexture);
        if (bBatched)
        {
            auto* Data = reinterpret_cast<FToonVolumeBatchData*>(PassParameters->ToonVolumeData.GetData());
            FMemory::Memzero(Data, sizeof(PassParameters->ToonVolumeData));
            for (int32 Index = 0; Index < Volumes.Num(); ++Index)
            {
                const auto& P = *Volumes[Index];
#define TOON_PACK_FLOAT(Name, Offset, Count) static_assert(sizeof(P.Name) <= Count * sizeof(FVector4f)); FMemory::Memcpy(&Data[Index].Rows[Offset], &P.Name, sizeof(P.Name));
#define TOON_PACK_UINT(Name, Offset, Count) TOON_PACK_FLOAT(Name, Offset, Count)
#define TOON_PACK_MATRIX(Name, Offset, Count) TOON_PACK_FLOAT(Name, Offset, Count)
#define TOON_PACK_END(Count) static_assert(sizeof(FToonVolumeBatchData) == Count * sizeof(FVector4f));
#include "PostProcess/DeferredToonVolumeBatch.inl"
#undef TOON_PACK_FLOAT
#undef TOON_PACK_UINT
#undef TOON_PACK_MATRIX
#undef TOON_PACK_END
            }
            PassParameters->ToonVolumeCount = Volumes.Num();
            for (int32 Index = 0; Index < MaxBatchVolumes; ++Index)
            {
                const auto& P = *Volumes[FMath::Min(Index, Volumes.Num() - 1)];
                PassParameters->BatchShadowTexture[Index] = P.ShadowTexture;
                PassParameters->BatchShadowColorVolume[Index] = P.ShadowColorVolume;
                PassParameters->BatchReflectionStateTexture[Index] = P.ReflectionStateTexture;
                PassParameters->BatchReflectionFilteredColorTexture[Index] = P.ReflectionFilteredColorTexture;
                PassParameters->BatchAOMaskTexture[Index] = P.AOMaskTexture;
                PassParameters->BatchAOMomentsTexture[Index] = P.AOMomentsTexture;
            }
        }
		// [DeferredToon] A pooled post-process target can retain pixels outside a
		// partial view rect. Those pixels become visible as rectangular blocks when
		// the editor viewport or screen percentage changes. Clear every partial
		// output, not only DebugView output, and also replace EClear because
		// CreateFromInput intentionally removes the descriptor clear binding.
		const bool bPartialViewRect =
			Input.ViewRect.Min != FIntPoint::ZeroValue || Input.ViewRect.Max != Input.Texture->Desc.Extent;
		const bool bNeedsExplicitClear = bPartialViewRect || View.GetOverwriteLoadAction() == ERenderTargetLoadAction::EClear;
		// [DeferredToon] Do not use EClear for this temporary target. CreateFromInput
		// resets the descriptor's clear binding, so D3D12 cannot perform a fast clear
		// and asserts when the render pass begins. Clear explicitly with a quad, then
		// load that initialized texture while the fullscreen volume pass overwrites
		// the current view rect.
		FScreenPassRenderTarget Output = FScreenPassRenderTarget::CreateFromInput(
			GraphBuilder, Input, bNeedsExplicitClear ? ERenderTargetLoadAction::ELoad : View.GetOverwriteLoadAction(), TEXT("DeferredToonVolume"));
		if (bNeedsExplicitClear)
		{
			AddClearRenderTargetPass(GraphBuilder, Output.Texture, FLinearColor::Black);
		}
		const FScreenPassTextureViewport OutputViewport(Output);

		PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();

        if (OutlineFeatures)
        {
            FRDGTextureRef Features = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent,
                PF_FloatRGBA, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("DeferredToon.OutlineFeatures"));
            AddClearRenderTargetPass(GraphBuilder, Features, FLinearColor::Transparent);
            PassParameters->RenderTargets[1] = FRenderTargetBinding(Features, ERenderTargetLoadAction::ELoad);
            *OutlineFeatures = Features;
        }
        if (OutlineLayers)
        {
            auto MakeLayer = [&](FRDGTextureRef* Target, int32 Slot, const TCHAR* Name)
            {
                *Target = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent, PF_FloatRGBA,
                    FClearValueBinding::None, TexCreate_ShaderResource | TexCreate_RenderTargetable), Name);
                AddClearRenderTargetPass(GraphBuilder, *Target, FLinearColor(-1,-1,-1,-1));
                PassParameters->RenderTargets[Slot] = FRenderTargetBinding(*Target, ERenderTargetLoadAction::ELoad);
            };
            MakeLayer(OutlineLayers, 2, TEXT("DeferredToon.OutlineLayers"));
            MakeLayer(OutlineTexture, 3, TEXT("DeferredToon.OutlineTexture"));
        }
        FDeferredToonVolumePS::FPermutationDomain Permutation;
        const bool bRegionShadeCull = Volumes.ContainsByPredicate([](const auto* P) { return P->RegionStyleIndex != 0u; });
        Permutation.Set<FDeferredToonVolumePS::FRegionShadeCull>(bRegionShadeCull);
        Permutation.Set<FDeferredToonVolumePS::FBatched>(bBatched);
        Permutation.Set<FDeferredToonVolumePS::FOutlineFeatures>(OutlineFeatures != nullptr);
        Permutation.Set<FDeferredToonVolumePS::FOutlineLayers>(OutlineLayers != nullptr);
		const auto* Entry = FindToonStructureView(GraphBuilder, View);
        const auto* Lights = Entry && Entry->Shading ? &Entry->Lighting : nullptr;
        const auto Forward = View.ForwardLightingResources.ForwardLightUniformBuffer;
        const auto Sun = View.GetSceneTextures().ToonShadow;
        const bool bStructure = Lights && Lights->bSupported && Forward && View.GetFeatureLevel() >= ERHIFeatureLevel::SM6
            && (Lights->SunDirection.W == 0 || (Sun && HasBeenProduced(Sun)))
            && Forward->GetParameters()->NumLocalLights == Lights->LocalCount;
        if (Entry && Entry->Shading > 1 && !bStructure)
        {
            UE_LOG(LogTemp, Verbose, TEXT("Toon structure fallback: supported=%d sun=%d ready=%d local=%u grid=%u"),
                Lights && Lights->bSupported, Lights && Lights->SunDirection.W > 0, Sun && HasBeenProduced(Sun),
                Lights ? Lights->LocalCount : 0u, Forward ? Forward->GetParameters()->NumLocalLights : 0u);
        }
        Permutation.Set<FDeferredToonVolumePS::FStructure>(bStructure);
        if (bStructure)
        {
            PassParameters->Structure = Entry->Receivers;
            PassParameters->StructureMode = Entry->Shading;
            PassParameters->StructureWidths = Entry->WidthRange;
            PassParameters->ForwardLightStruct = Forward;
            PassParameters->StructureSunDirection = Lights->SunDirection;
            PassParameters->StructureSunColor = Lights->SunColor;
            PassParameters->StructureSunTexture = Lights->SunDirection.W > 0 ? Sun : GSystemTextures.GetBlackDummy(GraphBuilder);
            PassParameters->StructureHasChannels = Lights->LightingChannels ? 1u : 0u;
            PassParameters->StructureChannels = Lights->LightingChannels ? Lights->LightingChannels : GSystemTextures.GetZeroUIntDummy(GraphBuilder);
            PassParameters->StructureLocalCount = Lights->LocalCount;
            PassParameters->StructureMask = Lights->PackedMask ? Lights->PackedMask : GSystemTextures.GetZeroUIntDummy(GraphBuilder);
            PassParameters->StructureMaxGrid = Lights->MaxGridIndex;
            PassParameters->StructureSlots = Lights->SlotCount;
            const auto Dummy = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(uint32)));
            PassParameters->StructureGridCounts = Lights->GridCounts ? Lights->GridCounts : Dummy;
            PassParameters->StructureGridIndices = Lights->GridIndices ? Lights->GridIndices : Dummy;
        }
        TShaderMapRef<FDeferredToonVolumePS> PixelShader(View.ShaderMap, Permutation);
		AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DeferredToonVolumes %s x%d %s%s", bBatched ? TEXT("Batch") : TEXT("Legacy"), Volumes.Num(), bRegionShadeCull ? TEXT("RegionCull") : TEXT("FullEval"), bStructure ? TEXT(" Structure") : TEXT("")), View, OutputViewport, InputViewport, PixelShader, PassParameters);
		return FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, FScreenPassTexture(Output));
	}
}

int32 GetDeferredToonVolumeDebugView()
{
	return DeferredToonDebugViews::ToShaderId(CVarDeferredToonVolumesDebugView.GetValueOnRenderThread()); // Public console index -> stable shader ID.
}

bool ShouldPresentDeferredToonDebugView(const FViewInfo& View)
{
    if (DeferredToonDebugPreview::Get_RenderThread().bActive && CVarDeferredToonVolumes.GetValueOnRenderThread() > 0 && View.Family->Scene)
    {
        TArray<FDeferredToonVolumeSceneProxy*> Volumes;
        View.Family->Scene->CollectDeferredToonVolumes(FBox(EForceInit::ForceInit), Volumes);
        const auto Preview = ResolvePreview(View, Volumes);
        if (Preview.bActive) { return Preview.ShaderId != 0; }
    }
    return GetDeferredToonVolumeDebugView() != 0;
}

bool NeedsDeferredToonReflectionReceiverMask(const FViewInfo& View, const FScene& Scene)
{
    if (CVarDeferredToonVolumes.GetValueOnRenderThread() <= 0 || !Scene.HasAnyDeferredToonVolume()) { return false; }
    TArray<FDeferredToonVolumeSceneProxy*> Volumes;
    Scene.CollectDeferredToonVolumes(FBox(EForceInit::ForceInit), Volumes);
    const auto Preview = ResolvePreview(View, Volumes);
    SelectViewVolumes(View, Preview, Volumes);
    for (const auto* Volume : Volumes)
    {
        const uint32 RequestedDebug = ResolveDebugView(*Volume, Preview);
        const uint32 DebugView = IsDeferredToonOutlineDebug(RequestedDebug) ? 0u : RequestedDebug;
        if (DebugView == 50u || ((DebugView >= 51u && DebugView <= 53u) && Volume->bOnlyTaggedReflections)
            || (DebugView == 0u && Volume->IsEnabled() && Volume->BlendWeight > 0.0f
            && Volume->OutputMode == 4u && Volume->bOverrideIndirectSpecular && Volume->bOnlyTaggedReflections))
        {
            return true;
        }
    }
    return false;
}

FScreenPassTextureSlice AddDeferredToonVolumePass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	FScene* Scene,
	const FDeferredToonVolumePassInputs& Inputs)
{
	if (CVarDeferredToonVolumes.GetValueOnRenderThread() <= 0 || !Scene || !Inputs.SceneColor.IsValid() || !Inputs.SceneTextures || !Scene->HasAnyDeferredToonVolume())
	{
        if (View.ViewState && !View.bStatePrevViewInfoIsReadOnly) { View.ViewState->PrevFrameViewInfo.DeferredToonOutlineHistory.Reset(); }
		return Inputs.SceneColor;
	}

	TArray<FDeferredToonVolumeSceneProxy*> Volumes;
	Scene->CollectDeferredToonVolumes(FBox(EForceInit::ForceInit), Volumes);
    const auto Preview = ResolvePreview(View, Volumes);
    SelectViewVolumes(View, Preview, Volumes);
    if (Volumes.IsEmpty())
    {
        if (View.ViewState && !View.bStatePrevViewInfoIsReadOnly) { View.ViewState->PrevFrameViewInfo.DeferredToonOutlineHistory.Reset(); }
        return Inputs.SceneColor;
    }
    // A common material preview must use the same region winner as the beauty pass.
    // Do not merge two shared boxes when their local diagnostic selections differ.
    const uint32 FirstView = ResolveDebugView(*Volumes[0], Preview);
    const bool bMaterialPreview = FirstView == uint32(EDeferredToonDebugView::MaterialClass)
        || FirstView == uint32(EDeferredToonDebugView::MaterialWeights);
    const bool bAllowRegions = !Volumes.ContainsByPredicate([&](const auto* V)
    {
        const uint32 Debug = ResolveDebugView(*V, Preview);
        if (bMaterialPreview) { return Debug != FirstView; }
        return Debug != 0u && !IsDeferredToonOutlineDebug(Debug);
    });
    // Preserve every original box before shared-style representatives replace them.
    const TArray<FDeferredToonVolumeSceneProxy*> AOCoverageVolumes = Volumes;
    FDeferredToonRegionPlan RegionPlan = BuildDeferredToonRegionPlan(Volumes, bAllowRegions);
    ClassifyDeferredToonRegionDetail(RegionPlan, Volumes, View);
    Volumes = RegionPlan.ShadingVolumes;
    uint32 OutlineDebug = 0;
    bool bOtherDebug = false;
    bool bOutlineNeeded = false;
    bool bOutlineLayers = false;
    for (const auto* Volume : Volumes)
    {
        const uint32 Debug = ResolveDebugView(*Volume, Preview);
        if (IsDeferredToonOutlineDebug(Debug)) { OutlineDebug = Debug; }
        else if (Debug != 0u) { bOtherDebug = true; }
        bOutlineLayers |= (Volume->AdditionalOutlineSources & 63u) != 0u || (Debug >= 59u && Debug <= 64u);
        bOutlineNeeded |= Volume->bEnableOutline && Volume->OutlineOpacity > 0.0f
            && Volume->BlendWeight > 0.0f && (Volume->bOutlineSilhouette || Volume->bOutlineDiffuseBands || Volume->AdditionalOutlineSources != 0u);
    }
    bOutlineNeeded = !bOtherDebug && (bOutlineNeeded || OutlineDebug != 0u);
    const uint32 StrokeSources = !bOtherDebug ? GetDeferredToonStrokeSources(View) : 0;
    const bool bWriteFeatures = bOutlineNeeded || (StrokeSources & ~1u) != 0;
    if (!bOutlineNeeded && View.ViewState && !View.bStatePrevViewInfoIsReadOnly) { View.ViewState->PrevFrameViewInfo.DeferredToonOutlineHistory.Reset(); }
    FRDGTextureRef OutlineFeatures = nullptr;
    FRDGTextureRef OutlineLayers = nullptr, OutlineTexture = nullptr;
    bOutlineLayers = (bOutlineLayers && bOutlineNeeded) || (StrokeSources & ~3u) != 0;
	FScreenPassTextureSlice Current = Inputs.SceneColor;
	// [DeferredToon] Resolve once, not once per box, to avoid repeated residual subtraction.
	const FScreenPassTexture OriginalSceneColor = FScreenPassTexture::CopyFromSlice(GraphBuilder, Inputs.SceneColor);
    const bool bUseFarSurface = !bOtherDebug && RegionPlan.bMayShadeFar;
    if (bUseFarSurface)
    {
        RegionPlan.TierTransition = GetDeferredToonTierTransition();
        RegionPlan.LayoutHash = HashCombineFast(RegionPlan.LayoutHash, GetTypeHash(RegionPlan.TierTransition));
    }
    FRDGTextureRef RegionSelection = AddDeferredToonRegionSelection(GraphBuilder, View, OriginalSceneColor, RegionPlan);
    if (RegionSelection && IsDeferredToonRegionDetailPreviewEnabled())
    {
        return DrawDeferredToonRegionDetail(GraphBuilder, View, OriginalSceneColor, RegionSelection);
    }
    const uint32 FarPreview = FMath::Clamp(CVarFarPreview.GetValueOnRenderThread(), 0, 3);
    const FVector2f FarFilter = RegionPlan.DistanceProfile ? RegionPlan.DistanceProfile->FarFilter :
        FVector2f(FMath::Clamp(CVarFarRadius.GetValueOnRenderThread(), 0.f, 12.f), FMath::Max(CVarFarTop.GetValueOnRenderThread(), 0.0001f));
    FDeferredToonFarImage FarImage;
    if (bUseFarSurface)
    {
        FarImage = AddDeferredToonFarImage(GraphBuilder, View, OriginalSceneColor, RegionSelection, RegionPlan,
            Inputs.SceneTextures, FarFilter.X, FarPreview);
        if (FarImage.StructureMode == 2)
        {
            return FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, FScreenPassTexture(FarImage.Color, OriginalSceneColor.ViewRect));
        }
    }
    FDeferredToonAOTextures SharedAO;
    // Keep console comparisons global. Returning to 0 restores all three
    // authored values, including after experimenting with threshold/strength.
    const int32 SSAOOverride = FMath::Clamp(CVarToonSSAO.GetValueOnRenderThread(), -1, 3);
    const FVector3f ForcedSSAO(float(SSAOOverride),
        FMath::Clamp(CVarToonSSAOThreshold.GetValueOnRenderThread(), 0.f, 1.f),
        FMath::Clamp(CVarToonSSAOStrength.GetValueOnRenderThread(), 0.f, 1.f));
    const FRDGTextureRef NativeAO = View.GetSceneTextures().ScreenSpaceAO;
    // The scene uniform buffer can contain a white fallback even when an AO
    // allocation exists. Do not replace authored AO without an actual producer.
    const bool bValidSSAO = SSAOOverride >= 0
        && View.FinalPostProcessSettings.DynamicGlobalIlluminationMethod != EDynamicGlobalIlluminationMethod::Lumen
        && View.FinalPostProcessSettings.AmbientOcclusionIntensity > 0.f
        && NativeAO && HasBeenProduced(NativeAO) && Inputs.SceneTextures->GetContents()->ScreenSpaceAOTexture == NativeAO;
    const auto ResolveSSAO = [&](const FDeferredToonVolumeSceneProxy& Volume) -> FVector3f
    {
        const FVector3f Params = SSAOOverride > 0 ? ForcedSSAO : Volume.ScreenSpaceAO;
        return bValidSSAO && Volume.OutputMode == 4u && Params.X > 0.f && Params.Z > 0.f
            && FMath::IsFinite(Params.Y) && FMath::IsFinite(Params.Z) ? Params : FVector3f::ZeroVector;
    };
    TMap<float, FRDGTextureRef> StableMasks;
    FIntRect AOCoverage = OriginalSceneColor.ViewRect;
    if (bAllowRegions && CVarToonAORegionCull.GetValueOnRenderThread() != 0)
    {
        FIntRect Union(OriginalSceneColor.ViewRect.Max, OriginalSceneColor.ViewRect.Min);
        bool bAny = false;
        for (const auto* Volume : AOCoverageVolumes)
        {
            if (RegionPlan.FarRegions.Contains(Volume) || ResolveSSAO(*Volume).X > 0.f || !NeedsHardAO(*Volume, 0u)) { continue; }
            const FBox& Bounds = Volume->GetWorldBounds();
            const double MaxCoordinate = FMath::Max(Bounds.Min.GetAbsMax(), Bounds.Max.GetAbsMax());
            const FBox ConservativeBounds = Bounds.IsValid ? Bounds.ExpandBy(FMath::Max(1.0, MaxCoordinate * 2e-6)) : Bounds;
            const FIntRect Rect = DeferredToonAOViewport::Project(ConservativeBounds,
                View.ViewMatrices.GetViewProjectionMatrix(), OriginalSceneColor.ViewRect);
            if (Rect.Area() <= 0) { continue; }
            Union.Min.X = FMath::Min(Union.Min.X, Rect.Min.X); Union.Min.Y = FMath::Min(Union.Min.Y, Rect.Min.Y);
            Union.Max.X = FMath::Max(Union.Max.X, Rect.Max.X); Union.Max.Y = FMath::Max(Union.Max.Y, Rect.Max.Y);
            bAny = true;
        }
        if (bAny) { AOCoverage = Union; }
    }
    // Native SSAO needs neither the provider filter nor its per-volume history.
    for (int32 Index = 0; Index < Volumes.Num(); ++Index)
    {
        const auto* Volume = Volumes[Index];
        if (!RegionPlan.FarOnlyStyles.Contains(RegionPlan.StyleIndices[Index]) && Volume
            && ResolveSSAO(*Volume).X == 0.f && NeedsHardAO(*Volume, IsDeferredToonOutlineDebug(ResolveDebugView(*Volume, Preview)) ? 0u : ResolveDebugView(*Volume, Preview)))
        {
            SharedAO = AddAOFilter(GraphBuilder, View, OriginalSceneColor, Inputs.SceneTextures, AOCoverage);
            if (SharedAO.Geometry && View.ViewState && !View.bStatePrevViewInfoIsReadOnly
                && CVarDeferredToonAOHysteresis.GetValueOnRenderThread() > 0)
            {
                GraphBuilder.QueueTextureExtraction(SharedAO.Geometry, &View.ViewState->PrevFrameViewInfo.DeferredToonAOGeometry);
            }
            break;
        }
    }
    TArray<FSharedHardAO> AOCache;
    FDeferredToonReflectionCache ReflectionCache;
    // AO sharing and culling also work on SM5; retain its single-volume shader.
    const bool bBatch = CVarToonBatchVolumes.GetValueOnRenderThread() != 0 && !bOtherDebug
        && IsFeatureLevelSupported(View.GetShaderPlatform(), ERHIFeatureLevel::SM6);
    const int32 BatchSize = bBatch ? FMath::Clamp(CVarToonBatchSize.GetValueOnRenderThread(), 2, MaxBatchVolumes) : 1;
    for (int32 Start = 0; Start < Volumes.Num(); Start += BatchSize)
    {
        const FScreenPassTexture BatchInput = Start == 0 ? OriginalSceneColor : FScreenPassTexture::CopyFromSlice(GraphBuilder, Current);
        TArray<FDeferredToonVolumePS::FParameters*, TInlineAllocator<MaxBatchVolumes>> Parameters;
        for (int32 Index = Start; Index < FMath::Min(Start + BatchSize, Volumes.Num()); ++Index)
        {
            Parameters.Add(PrepareVolume(GraphBuilder, View, BatchInput, OriginalSceneColor, *Volumes[Index],
                ResolveSSAO(*Volumes[Index]), StableMasks, SharedAO, AOCache, ReflectionCache,
                Preview, Inputs.SceneTextures, uint32(Index + 1),
                RegionSelection, RegionPlan.StyleIndices[Index], RegionPlan.FarOnlyStyles.Contains(RegionPlan.StyleIndices[Index]), RegionPlan.DistanceProfile));
            Parameters.Last()->FarImageTexture = FarImage.Color ? FarImage.Color : GSystemTextures.GetBlackDummy(GraphBuilder);
            Parameters.Last()->FarDirectTexture = FarImage.Direct ? FarImage.Direct : GSystemTextures.GetBlackDummy(GraphBuilder);
            Parameters.Last()->FarImagePreview = FarPreview;
            Parameters.Last()->HasFarSurface = FarImage.Color != nullptr;
            Parameters.Last()->FarTop = FarFilter.Y;
        }
        Current = DrawVolumes(GraphBuilder, View, BatchInput, Parameters, bBatch && Parameters.Num() > 1,
            bWriteFeatures ? &OutlineFeatures : nullptr, bOutlineLayers ? &OutlineLayers : nullptr, bOutlineLayers ? &OutlineTexture : nullptr);
    }
    const FScreenPassTextureSlice StrokePreview = bOtherDebug ? Current : DrawDeferredToonStrokePreview(GraphBuilder, View, Current, OutlineFeatures, OutlineLayers, OutlineTexture);
    if (StrokePreview.TextureSRV != Current.TextureSRV) { return StrokePreview; }
    const FScreenPassTextureSlice BeforeInk = Current;
    if (bOutlineNeeded)
    {
        uint32 OutlineLayout = RegionPlan.LayoutHash;
        // AO contours must not inherit the old band when switching a local
        // mode, a profile or a temporary console override.
        for (const auto* Volume : Volumes)
        {
            if ((Volume->AdditionalOutlineSources & 8u) != 0u)
            {
                const FVector3f Params = ResolveSSAO(*Volume);
                OutlineLayout = FCrc::MemCrc32(&Params, sizeof(Params), OutlineLayout);
            }
        }
        if (FarImage.StructureMode) { OutlineLayout = HashCombineFast(OutlineLayout, FarImage.StructureHash); }
        Current = AddDeferredToonOutlinePasses(GraphBuilder, View, Current, Inputs.SceneTextures, OutlineFeatures, OutlineLayers, OutlineTexture, RegionPlan.TierTransition > 0.f ? RegionSelection : nullptr, Volumes, OutlineDebug, Inputs.OutlineInk,
            OutlineLayout, FarImage.Importance);
    }
    if (!bOtherDebug && !OutlineDebug && FarPreview == 0)
    {
        Current = AddToonCoveragePass(GraphBuilder, View, Current, Inputs.SceneTextures,
            bWriteFeatures ? OutlineFeatures : nullptr, RegionSelection, Inputs.OutlineInk, BeforeInk,
            FarImage.Importance ? MakeConstArrayView(Volumes) : TConstArrayView<FDeferredToonVolumeSceneProxy*>());
    }
	return Current;
}
