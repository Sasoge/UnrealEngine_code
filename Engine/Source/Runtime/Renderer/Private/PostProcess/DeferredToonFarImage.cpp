#include "PostProcess/DeferredToonFarImage.h"
#include "PostProcess/DeferredToonCoverage.h"

#include "PostProcess/DeferredToonRegions.h"
#include "DeferredToonVolumeSceneProxy.h"
#include "GlobalRenderResources.h"
#include "Misc/Crc.h"
#include "PixelShaderUtils.h"
#include "RenderGraphUtils.h"
#include "ScenePrivate.h"
#include "SceneTextureParameters.h"

namespace
{
class FDeferredToonFarImagePS : public FGlobalShader
{
public:
    DECLARE_GLOBAL_SHADER(FDeferredToonFarImagePS);
    SHADER_USE_PARAMETER_STRUCT(FDeferredToonFarImagePS, FGlobalShader);
    class FResolve : SHADER_PERMUTATION_BOOL("FAR_RESOLVE");
    class FShadedImage : SHADER_PERMUTATION_BOOL("FAR_SHADED_IMAGE");
    class FWriteFeatures : SHADER_PERMUTATION_BOOL("FAR_WRITE_FEATURES");
    class FSurface : SHADER_PERMUTATION_BOOL("FAR_SURFACE");
    class FImportance : SHADER_PERMUTATION_BOOL("FAR_IMPORTANCE");
    using FPermutationDomain = TShaderPermutationDomain<FResolve, FShadedImage, FWriteFeatures, FSurface, FImportance>;
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    {
        const FPermutationDomain Perm(P.PermutationId);
        if (Perm.Get<FImportance>() && (!Perm.Get<FSurface>() || !IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM6))) { return false; }
        if (Perm.Get<FSurface>() && Perm.Get<FShadedImage>()) { return false; }
        if (Perm.Get<FWriteFeatures>() && !(Perm.Get<FShadedImage>() && Perm.Get<FResolve>())) { return false; }
        return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5) && !IsForwardShadingEnabled(P.Platform);
    }
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
        SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
        SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Selection)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DirectLight)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Source)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ShadedScene)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputFeatures)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PreviousBands)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PreviousSurface)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Styles)
        SHADER_PARAMETER(FVector2f, Filter)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FarStructureTexture)
        SHADER_PARAMETER(FVector2f, FarStructureSettings)
        SHADER_PARAMETER(uint32, FarStructureMode)
        SHADER_PARAMETER(uint32, Preview)
        SHADER_PARAMETER(uint32, HasHistory)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FDeferredToonFarImagePS, "/Engine/Private/DeferredToonFarImage.usf", "MainPS", SF_Pixel);
}

FDeferredToonFarImage AddDeferredToonFarImage(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    const FScreenPassTexture& Input, FRDGTextureRef Selection, const FDeferredToonRegionPlan& Plan,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures, FVector2f Filter, uint32 Preview,
    uint32 Mode, FRDGTextureRef Features)
{
    const bool bShadedImage = Mode == 1;
    const bool bSurface = Mode == 2;
    const auto Light = View.GetSceneTextures().EffectiveLightBuffer;
    if (!Selection || !Plan.bMayShadeFar || !Light || !HasBeenProduced(Light)) { return {}; }

    // Region IDs are one-based indices into ShadingVolumes. Preserve empty overlay slots.
    TArray<FVector4f> Rows;
    bool bActive = false;
    for (int32 Index = 0; Index < Plan.ShadingVolumes.Num(); ++Index)
    {
        const auto& V = *Plan.ShadingVolumes[Index];
        const bool bSupported = Plan.StyleIndices[Index] && (V.OutputMode == 3u || V.OutputMode == 4u);
        bActive |= bSupported;
        Rows.Emplace(V.BaseColorWeight, V.EffectiveLightThreshold, bSupported ? float(V.OutputMode) : 0.f, V.MaterialWeights[0].Z);
    }
    if (!bActive) { return {}; }

    auto* Buffer = CreateStructuredBuffer(GraphBuilder, TEXT("DeferredToon.FarSurfaceSettings"), sizeof(FVector4f),
        Rows.Num(), Rows.GetData(), Rows.Num() * sizeof(FVector4f));
    uint32 Settings = FCrc::MemCrc32(Rows.GetData(), Rows.Num() * sizeof(FVector4f), Plan.LayoutHash);
    Settings = FCrc::MemCrc32(&Filter, sizeof(Filter), Settings);
    if (bSurface) { Settings = HashCombineFast(Settings, Mode); }
    const uint32 StructureMode = bSurface && !Preview && Filter.X > 0.f ? GetToonFarStructureMode(View) : 0u;
    const FVector2f StructureSettings = GetToonEnvironmentSettings();
    const uint32 StructureHash = StructureMode ? HashCombineFast(StructureMode, GetTypeHash(StructureSettings)) : 0u;
    if (StructureMode) { Settings = HashCombineFast(Settings, StructureHash); }
    if (bShadedImage)
    {
        // Image bands depend on the selected palette, unlike facade history.
        Settings = HashCombineFast(Settings, 0x46494D47u);
        for (const auto* V : Plan.ShadingVolumes)
        {
            Settings = FCrc::MemCrc32(V->LightBandColors.GetData(), sizeof(V->LightBandColors), Settings);
            Settings = FCrc::MemCrc32(V->LightBandParams.GetData(), sizeof(V->LightBandParams), Settings);
            Settings = FCrc::MemCrc32(V->MaterialWeights, sizeof(V->MaterialWeights), Settings);
        }
    }
    const FScreenPassTextureViewport Viewport(Input);
    const bool bStore = StructureMode != 2 && View.ViewState && !View.bIsSceneCapture && !View.bStatePrevViewInfoIsReadOnly;
    auto* History = bStore ? View.PrevViewInfo.DeferredToonFarBandHistory.Get() : nullptr;
    if (History && (View.bCameraCut || View.bPrevTransformsReset || History->Frame + 1 != View.Family->FrameNumber
        || (bSurface && !History->Surface) || History->Settings != Settings || History->Rect != Input.ViewRect || !History->State
        || History->State->GetDesc().Extent != Input.Texture->Desc.Extent)) { History = nullptr; }

    const auto Desc = FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent, PF_FloatRGBA,
        FClearValueBinding::None, TexCreate_RenderTargetable | TexCreate_ShaderResource);
    auto* Base = GraphBuilder.CreateTexture(Desc, TEXT("DeferredToon.FarFacade"));
    auto ImportanceDesc = Desc;
    ImportanceDesc.Format = PF_R8G8;
    auto* Importance = StructureMode ? GraphBuilder.CreateTexture(ImportanceDesc, TEXT("DeferredToon.FarImportance")) : nullptr;
    auto ColorDesc = Desc;
    if (bShadedImage) { ColorDesc.Format = Input.Texture->Desc.Format; }
    auto* Result = GraphBuilder.CreateTexture(ColorDesc, TEXT("DeferredToon.FarFill"));
    auto DirectDesc = Desc;
    if (!bSurface) { DirectDesc.Format = PF_FloatR11G11B10; }
    auto* GroupedDirect = bShadedImage ? nullptr : GraphBuilder.CreateTexture(DirectDesc, TEXT("DeferredToon.FarDirect"));
    auto* NewFeatures = bShadedImage && Features ? GraphBuilder.CreateTexture(Desc, TEXT("DeferredToon.FarFeatures")) : nullptr;
    auto* State = GraphBuilder.CreateTexture(Desc, TEXT("DeferredToon.FarBands"));
    const auto Black = GSystemTextures.GetBlackDummy(GraphBuilder);
    for (int32 Stage = 0; Stage < 2; ++Stage)
    {
        auto* P = GraphBuilder.AllocParameters<FDeferredToonFarImagePS::FParameters>();
        P->View = View.ViewUniformBuffer;
        P->Input = GetScreenPassTextureViewportParameters(Viewport);
        P->SceneTextures = SceneTextures;
        P->DirectLight = Light;
        P->Selection = Selection;
        P->Styles = GraphBuilder.CreateSRV(Buffer);
        P->Filter = Filter;
        P->Filter.X *= float(Input.ViewRect.Width()) / FMath::Max(View.UnscaledViewRect.Width(), 1);
        P->Preview = Preview;
        P->Source = Stage ? Base : Black;
        P->FarStructureSettings = StructureSettings;
        P->FarStructureMode = StructureMode;
        P->FarStructureTexture = Stage && Importance ? Importance : Black;
        P->ShadedScene = bShadedImage ? Input.Texture : Black;
        P->InputFeatures = Features ? Features : Black;
        P->PreviousSurface = bSurface && Stage && History ? GraphBuilder.RegisterExternalTexture(History->Surface) : Black;
        P->HasHistory = History != nullptr;
        P->PreviousBands = History ? GraphBuilder.RegisterExternalTexture(History->State) : Black;
        P->RenderTargets[0] = FRenderTargetBinding(Stage ? Result : Base, ERenderTargetLoadAction::ENoAction);
        if (!Stage && Importance) { P->RenderTargets[1] = FRenderTargetBinding(Importance, ERenderTargetLoadAction::ENoAction); }
        if (Stage)
        {
            P->RenderTargets[1] = FRenderTargetBinding(State, ERenderTargetLoadAction::ENoAction);
            if (auto* Auxiliary = bShadedImage ? NewFeatures : GroupedDirect)
            {
                P->RenderTargets[2] = FRenderTargetBinding(Auxiliary, ERenderTargetLoadAction::ENoAction);
            }
        }
        FDeferredToonFarImagePS::FPermutationDomain Perm;
        Perm.Set<FDeferredToonFarImagePS::FSurface>(bSurface);
        Perm.Set<FDeferredToonFarImagePS::FImportance>(Importance != nullptr);
        Perm.Set<FDeferredToonFarImagePS::FResolve>(Stage != 0);
        Perm.Set<FDeferredToonFarImagePS::FShadedImage>(bShadedImage);
        Perm.Set<FDeferredToonFarImagePS::FWriteFeatures>(Stage != 0 && NewFeatures != nullptr);
        TShaderMapRef<FDeferredToonFarImagePS> Shader(View.ShaderMap, Perm);
        const TCHAR* StageName = bSurface ? (Stage ? TEXT("Surface Resolve") : TEXT("Surface Prefilter"))
            : bShadedImage ? (Stage ? TEXT("Image Bands") : TEXT("Image Prefilter"))
            : (Stage ? TEXT("Group and Fill") : TEXT("Facade"));
        AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon Far %s", StageName),
            View, Viewport, Viewport, Shader, P);
    }
    if (bStore)
    {
        auto Next = MakeShared<FDeferredToonFarBandHistory>();
        Next->Rect = Input.ViewRect;
        Next->Frame = View.Family->FrameNumber;
        Next->Settings = Settings;
        View.ViewState->PrevFrameViewInfo.DeferredToonFarBandHistory = Next;
        GraphBuilder.QueueTextureExtraction(State, &Next->State);
        if (bSurface) { GraphBuilder.QueueTextureExtraction(Result, &Next->Surface); }
    }
    return { Result, GroupedDirect, NewFeatures, StructureMode == 1 ? Importance : nullptr, StructureMode, StructureHash };
}
