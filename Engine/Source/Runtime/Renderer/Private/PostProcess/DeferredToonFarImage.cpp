#include "PostProcess/DeferredToonFarImage.h"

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
    using FPermutationDomain = TShaderPermutationDomain<FResolve>;
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    {
        return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5) && !IsForwardShadingEnabled(P.Platform);
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& P, FShaderCompilerEnvironment& Env)
    {
        FGlobalShader::ModifyCompilationEnvironment(P, Env);
        Env.SetDefine(TEXT("FAR_MAX_BANDS"), int32(FDeferredToonVolumeSceneProxy::MaxLightBands));
    }
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
        SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
        SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Selection)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DirectLight)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Source)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PreviousBands)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Styles)
        SHADER_PARAMETER(FVector2f, Filter)
        SHADER_PARAMETER(uint32, Preview)
        SHADER_PARAMETER(uint32, HasHistory)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FDeferredToonFarImagePS, "/Engine/Private/DeferredToonFarImage.usf", "MainPS", SF_Pixel);
}

FRDGTextureRef AddDeferredToonFarImage(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    const FScreenPassTexture& Input, FRDGTextureRef Selection, const FDeferredToonRegionPlan& Plan,
    TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures, FVector2f Filter, uint32 Preview)
{
    const auto Light = View.GetSceneTextures().EffectiveLightBuffer;
    if (!Selection || !Plan.bMayShadeFar || !Light || !HasBeenProduced(Light)) { return nullptr; }

    // Region IDs are one-based indices into ShadingVolumes. Preserve empty overlay slots.
    TArray<FVector4f> Rows;
    bool bActive = false;
    for (int32 Index = 0; Index < Plan.ShadingVolumes.Num(); ++Index)
    {
        const auto& V = *Plan.ShadingVolumes[Index];
        const bool bSupported = Plan.StyleIndices[Index] && (V.OutputMode == 3u || V.OutputMode == 4u);
        bActive |= bSupported;
        const int32 Count = V.LightBandCount ? int32(V.LightBandCount) : 2;
        Rows.Emplace(V.BaseColorWeight, V.EffectiveLightThreshold, bSupported ? float(V.OutputMode) : 0.f, float(Count));
        // RGB + native/replacement mix for every authored palette stop.
        for (int32 Band = 0; Band < V.MaxLightBands; ++Band)
        {
            FVector4f Stop(0, 0, 0, 0);
            if (Band < Count)
            {
                Stop = V.LightBandCount ? V.LightBandColors[Band] : FVector4f(Band ? V.ToonLitColor : V.ToonDarkColor);
                Stop.W = V.LightBandCount ? V.LightBandParams[Band].W : Band ? V.LitColorReplaceWeight : V.ShadowColorReplaceWeight;
            }
            Rows.Add(Stop);
        }
    }
    if (!bActive) { return nullptr; }

    auto* Buffer = CreateStructuredBuffer(GraphBuilder, TEXT("DeferredToon.FarPalette"), sizeof(FVector4f),
        Rows.Num(), Rows.GetData(), Rows.Num() * sizeof(FVector4f));
    uint32 Settings = FCrc::MemCrc32(Rows.GetData(), Rows.Num() * sizeof(FVector4f), Plan.LayoutHash);
    Settings = FCrc::MemCrc32(&Filter, sizeof(Filter), Settings);
    const FScreenPassTextureViewport Viewport(Input);
    const bool bStore = View.ViewState && !View.bIsSceneCapture && !View.bStatePrevViewInfoIsReadOnly;
    auto* History = bStore ? View.PrevViewInfo.DeferredToonFarBandHistory.Get() : nullptr;
    if (History && (View.bCameraCut || View.bPrevTransformsReset || History->Frame + 1 != View.Family->FrameNumber
        || History->Settings != Settings || History->Rect != Input.ViewRect || !History->State
        || History->State->GetDesc().Extent != Input.Texture->Desc.Extent)) { History = nullptr; }

    const auto Desc = FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent, PF_FloatRGBA,
        FClearValueBinding::None, TexCreate_RenderTargetable | TexCreate_ShaderResource);
    auto* Base = GraphBuilder.CreateTexture(Desc, TEXT("DeferredToon.FarFacade"));
    auto* Result = GraphBuilder.CreateTexture(Desc, TEXT("DeferredToon.FarFill"));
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
        P->HasHistory = History != nullptr;
        P->PreviousBands = History ? GraphBuilder.RegisterExternalTexture(History->State) : Black;
        P->RenderTargets[0] = FRenderTargetBinding(Stage ? Result : Base, ERenderTargetLoadAction::ENoAction);
        if (Stage) { P->RenderTargets[1] = FRenderTargetBinding(State, ERenderTargetLoadAction::ENoAction); }
        FDeferredToonFarImagePS::FPermutationDomain Perm;
        Perm.Set<FDeferredToonFarImagePS::FResolve>(Stage != 0);
        TShaderMapRef<FDeferredToonFarImagePS> Shader(View.ShaderMap, Perm);
        AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("DeferredToon Far %s", Stage ? TEXT("Group and Fill") : TEXT("Facade")),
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
    }
    return Result;
}
