#include "PostProcess/DeferredToonCoverage.h"
#include "PostProcess/DeferredToonOutline.h"
#include "VirtualShadowMaps/ToonStructureLighting.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalRenderResources.h"
#include "PixelShaderUtils.h"
#include "RenderGraphUtils.h"
#include "ScenePrivate.h"
#include "BasePassRendering.h"
#include "SceneTextureParameters.h"

namespace
{
    TAutoConsoleVariable<int32> CVarToonBarCoverage(TEXT("r.Toon.Structure.Coverage"), 1,
        TEXT("0: disable, 1: reconstruct subpixel bars, 2: preview accepted coverage."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonBarWidth(TEXT("r.Toon.Structure.CoveragePixels"), 1.25f,
        TEXT("Render pixel width at which analytic coverage fades out."), ECVF_RenderThreadSafe);
    constexpr int32 CoverageTileSize = 8;
    constexpr int32 MaxCoverageReferences = 1 << 20;
}

// Use the same jittered projection as the current GBuffer. Bin the projected
// bars independently of depth so a sample in the gap can still see a candidate.
void ProjectToonCoverage(const FViewInfo& View, FToonStructureView& Entry,
    TConstArrayView<FVector4f> Rows, TConstArrayView<FVector2f> Section)
{
    const int32 Mode = CVarToonBarCoverage.GetValueOnRenderThread();
    if (Mode <= 0 || Entry.Shading != 1 || View.GetFeatureLevel() < ERHIFeatureLevel::SM6) { return; }
    const FIntPoint Size = View.ViewRect.Size();
    const FIntPoint Tiles = FIntPoint::DivideAndRoundUp(Size, CoverageTileSize);
    if (Tiles.X <= 0 || Tiles.Y <= 0 || int64(Tiles.X) * Tiles.Y > MaxCoverageReferences) { return; }
    const FMatrix& VP = View.ViewMatrices.GetTranslatedViewProjectionMatrix();
    const FVector2D Scale(Size.X * 0.5, -Size.Y * 0.5);
    auto Project = [&](const FVector4& Clip)
    {
        return FVector2D(Clip.X / Clip.W + 1, Clip.Y / Clip.W - 1) * Scale;
    };
    FToonCoverageProjection& P = Entry.Coverage;
    P.MaxWidth = FMath::Clamp(CVarToonBarWidth.GetValueOnRenderThread(), 0.25f, 3.f);
    P.TilesX = Tiles.X;
    TArray<TArray<uint32, TInlineAllocator<2>>> Bins;
    Bins.SetNum(Tiles.X * Tiles.Y);
    int32 Links = 0, Total = 0;
    for (int32 Row = 0; Row < Section.Num(); ++Row)
    {
        const auto& First = Rows[4 * Row];
        const auto& U = Rows[4 * Row + 1];
        const auto& V = Rows[4 * Row + 2];
        const auto& A = Rows[4 * Row + 3];
        Total += int32(First.W);
        if (Total > 65536) { return; }
        const FVector Axis(A.X, A.Y, A.Z);
        const FVector HalfAxis = Axis.GetSafeNormal() * A.W;
        const FVector Run(U.X, U.Y, U.Z);
        const FVector4 DU = VP.TransformVector(Run * Section[Row].X);
        const FVector4 DV = VP.TransformVector(FVector(V.X, V.Y, V.Z) * Section[Row].Y);
        const FVector4 Start = VP.TransformPosition(FVector(First.X, First.Y, First.Z));
        const FVector4 Step = VP.TransformVector(Run * Axis.Size());
        const FVector4 EndOffset = VP.TransformVector(HalfAxis);
        const uint32 Begin = P.Segments.Num() / 3;
        for (int32 I = 0; I < int32(First.W); ++I)
        {
            const FVector4 Mid = Start + Step * double(I);
            const FVector4 C0 = Mid - EndOffset, C1 = Mid + EndOffset;
            if (FMath::Min(C0.W, C1.W) <= 1. + FMath::Abs(DU.W) + FMath::Abs(DV.W)) { continue; }
            const FVector2D B = Project(C0), E = Project(C1);
            const FVector2D Lo(FMath::Min(B.X,E.X) - 3, FMath::Min(B.Y,E.Y) - 3);
            const FVector2D Hi(FMath::Max(B.X,E.X) + 3, FMath::Max(B.Y,E.Y) + 3);
            if (Hi.X < 0 || Hi.Y < 0 || Lo.X >= Size.X || Lo.Y >= Size.Y || (E-B).SizeSquared() < 4) { continue; }
            const FVector2D N = FVector2D(B.Y-E.Y, E.X-B.X).GetSafeNormal();
            auto Radius = [&](const FVector4& C, const FVector2D& Center)
            {
                return FMath::Abs(FVector2D::DotProduct(Project(C + DU) - Center, N))
                    + FMath::Abs(FVector2D::DotProduct(Project(C + DV) - Center, N));
            };
            const double R0 = Radius(C0, B), R1 = Radius(C1, E);
            if (2 * FMath::Min(R0, R1) >= P.MaxWidth) { continue; }
            const uint32 Id = P.Segments.Num() / 3;
            P.Segments.Emplace(B.X, B.Y, E.X, E.Y);
            P.Segments.Emplace(1. / C0.W, 1. / C1.W, R0, R1);
            P.Segments.Emplace(float(Row), float(P.Runs.Num()), U.W + V.W, 0.f);
            const FIntPoint L(FMath::Max(0,int32(Lo.X / CoverageTileSize)), FMath::Max(0,int32(Lo.Y / CoverageTileSize)));
            const FIntPoint H(FMath::Min(Tiles.X-1,int32(Hi.X / CoverageTileSize)), FMath::Min(Tiles.Y-1,int32(Hi.Y / CoverageTileSize)));
            Links += (H.X - L.X + 1) * (H.Y - L.Y + 1);
            if (Links > MaxCoverageReferences) { return; }
            for (int32 Y = L.Y; Y <= H.Y; ++Y)
            for (int32 X = L.X; X <= H.X; ++X)
            {
                Bins[Y * Tiles.X + X].Add(Id);
            }
        }
        const uint32 End = P.Segments.Num() / 3;
        if (End > Begin) { P.Runs.Emplace(Begin, End); }
    }
    if (P.Runs.IsEmpty()) { return; }
    P.TileData.Reserve(Bins.Num() + 1 + Links);
    P.TileData.SetNumUninitialized(Bins.Num() + 1);
    for (int32 I = 0; I < Bins.Num(); ++I)
    {
        P.TileData[I] = P.TileData.Num();
        if (!Bins[I].IsEmpty()) { P.TileData.Append(Bins[I].GetData(), Bins[I].Num()); }
    }
    P.TileData[Bins.Num()] = P.TileData.Num();
    P.Mode = Mode == 2 ? 2u : 1u;
}

namespace
{
    BEGIN_SHADER_PARAMETER_STRUCT(FBarCoverageInputs, )
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
        SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
        SHADER_PARAMETER_STRUCT_INCLUDE(FToonVSMReceiverParameters, Structure)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, BarSegments)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BarScene)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BarInk)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BarFeatures)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BarRegions)
        SHADER_PARAMETER(uint32, HasBarFeatures)
        SHADER_PARAMETER(uint32, HasBarRegions)
    END_SHADER_PARAMETER_STRUCT()

    class FToonBarSamplesCS : public FGlobalShader
    {
        DECLARE_GLOBAL_SHADER(FToonBarSamplesCS);
        SHADER_USE_PARAMETER_STRUCT(FToonBarSamplesCS, FGlobalShader);
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
        {
            return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM6) && !IsForwardShadingEnabled(P.Platform);
        }
        BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
            SHADER_PARAMETER_STRUCT_INCLUDE(FBarCoverageInputs, Inputs)
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, BarRuns)
            SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, OutBarSamples)
        END_SHADER_PARAMETER_STRUCT()
    };
    IMPLEMENT_GLOBAL_SHADER(FToonBarSamplesCS, "/Engine/Private/DeferredToonCoverage.usf", "BarSamplesCS", SF_Compute);

    class FToonBarCoveragePS : public FGlobalShader
    {
        DECLARE_GLOBAL_SHADER(FToonBarCoveragePS);
        SHADER_USE_PARAMETER_STRUCT(FToonBarCoveragePS, FGlobalShader);
        class FInk : SHADER_PERMUTATION_BOOL("EXPORT_BAR_INK");
        using FPermutationDomain = TShaderPermutationDomain<FInk>;
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
        {
            return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM6) && !IsForwardShadingEnabled(P.Platform);
        }
        BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
            SHADER_PARAMETER_STRUCT_INCLUDE(FBarCoverageInputs, Inputs)
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, BarTiles)
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, BarSamples)
            SHADER_PARAMETER(uint32, BarTilesX)
            SHADER_PARAMETER(uint32, BarMode)
            SHADER_PARAMETER(float, BarMaxWidth)
            RENDER_TARGET_BINDING_SLOTS()
        END_SHADER_PARAMETER_STRUCT()
    };
    IMPLEMENT_GLOBAL_SHADER(FToonBarCoveragePS, "/Engine/Private/DeferredToonCoverage.usf", "BarCoveragePS", SF_Pixel);
}

FScreenPassTextureSlice AddToonCoveragePass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    FScreenPassTextureSlice Scene, TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures,
    FRDGTextureRef Features, FRDGTextureRef Regions, FDeferredToonOutlineInk* Ink)
{
    const FToonStructureView* Entry = FindToonStructureView(GraphBuilder, View);
    if (!Entry || !Entry->Coverage.Mode || !Entry->Lighting.bSupported) { return Scene; }
    const auto& Lights = Entry->Lighting;
    const auto Forward = View.ForwardLightingResources.ForwardLightUniformBuffer;
    const auto Sun = View.GetSceneTextures().ToonShadow;
    if (!Forward || Forward->GetParameters()->NumLocalLights != Lights.LocalCount
        || (Lights.SunDirection.W > 0 && (!Sun || !HasBeenProduced(Sun)))) { return Scene; }
    const auto& Data = Entry->Coverage;
    const FScreenPassTexture Input = FScreenPassTexture::CopyFromSlice(GraphBuilder, Scene);
    if (Input.ViewRect != View.ViewRect) { return Scene; }
    const bool bInk = Ink && Ink->Texture.IsValid();
    const auto Black = GSystemTextures.GetBlackDummy(GraphBuilder);
    FBarCoverageInputs Common{};
    Common.View = View.ViewUniformBuffer;
    Common.SceneTextures = SceneTextures;
    Common.Structure = Entry->Receivers;
    Common.BarScene = Input.Texture;
    Common.BarInk = bInk ? Ink->Texture.Texture : Black;
    Common.BarFeatures = Features ? Features : Black;
    Common.BarRegions = Regions ? Regions : Black;
    Common.HasBarFeatures = Features != nullptr;
    Common.HasBarRegions = Regions != nullptr;
    Common.BarSegments = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("Toon.BarSegments"), MakeConstArrayView(Data.Segments)));
    auto* CS = GraphBuilder.AllocParameters<FToonBarSamplesCS::FParameters>();
    CS->Inputs = Common;
    CS->BarRuns = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("Toon.BarRuns"), MakeConstArrayView(Data.Runs)));
    FRDGBufferRef Samples = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), Data.Runs.Num() * 2), TEXT("Toon.BarSamples"));
    CS->OutBarSamples = GraphBuilder.CreateUAV(Samples);
    TShaderMapRef<FToonBarSamplesCS> SampleShader(View.ShaderMap);
    FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Toon Bar Samples %d", Data.Runs.Num()), SampleShader, CS, FIntVector(Data.Runs.Num(),1,1));

    auto* PS = GraphBuilder.AllocParameters<FToonBarCoveragePS::FParameters>();
    PS->Inputs = Common;
    PS->BarTiles = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("Toon.BarTiles"), MakeConstArrayView(Data.TileData)));
    PS->BarSamples = GraphBuilder.CreateSRV(Samples);
    PS->BarTilesX = Data.TilesX;
    PS->BarMode = Data.Mode;
    PS->BarMaxWidth = Data.MaxWidth;
    const auto Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Input, ERenderTargetLoadAction::ENoAction, TEXT("Toon.BarComposite"));
    PS->RenderTargets[0] = Output.GetRenderTargetBinding();
    if (bInk)
    {
        const auto InkOutput = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Ink->Texture, ERenderTargetLoadAction::ENoAction, TEXT("Toon.BarInk"));
        PS->RenderTargets[1] = InkOutput.GetRenderTargetBinding();
        Ink->Texture = FScreenPassTexture(InkOutput);
    }
    const auto GuideDesc = FRDGTextureDesc::Create2D(Input.Texture->Desc.Extent, PF_R32_UINT,
        FClearValueBinding::None, TexCreate_RenderTargetable | TexCreate_ShaderResource);
    FRDGTextureRef Guide = GraphBuilder.CreateTexture(GuideDesc, TEXT("Toon.BarGuide"));
    PS->RenderTargets[bInk ? 2 : 1] = FRenderTargetBinding(Guide, ERenderTargetLoadAction::ENoAction);
    if (Ink && Data.Mode == 1)
    {
        Ink->BarGuide = Guide;
        Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, GetTypeHash(Data.MaxWidth));
        Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, GetTypeHash(bInk));
    }
    FToonBarCoveragePS::FPermutationDomain Permutation;
    Permutation.Set<FToonBarCoveragePS::FInk>(bInk);
    TShaderMapRef<FToonBarCoveragePS> Shader(View.ShaderMap, Permutation);
    const FScreenPassTextureViewport Viewport(Input);
    AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("Toon Bar Coverage %d", Data.Segments.Num() / 3), View, Viewport, Viewport, Shader, PS);
    return FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, FScreenPassTexture(Output));
}
