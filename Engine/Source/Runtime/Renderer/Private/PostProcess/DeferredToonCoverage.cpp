#include "PostProcess/DeferredToonCoverage.h"
#include "PostProcess/DeferredToonOutline.h"
#include "ToonCoverageDefinitions.h"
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
    TAutoConsoleVariable<int32> CVarToonEnvironmentDetail(TEXT("r.Toon.Structure.Environment"), 1,
        TEXT("Opted-in levels only. 0: registered rows only, 1: also simplify small visible details, 2: preview environment weights."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonEnvironmentPixels(TEXT("r.Toon.Structure.EnvironmentPixels"), 5.f,
        TEXT("Approximate maximum local detail width in render pixels (2-8)."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonEnvironmentStrength(TEXT("r.Toon.Structure.EnvironmentStrength"), 0.8f,
        TEXT("Strength of environment detail and far surface treatment (0-1)."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarToonFarStructure(TEXT("r.Toon.Structure.Far"), 1,
        TEXT("Surface mode in opted-in levels. 0: original, 1: structure-aware fill and ink, 2: preview, 3: fill only."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarToonBarCoverage(TEXT("r.Toon.Structure.Coverage"), 1,
        TEXT("0: disable, 1: reconstruct subpixel bars, 2: preview accepted coverage."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonBarWidth(TEXT("r.Toon.Structure.CoveragePixels"), 1.25f,
        TEXT("Render pixel width at which analytic coverage fades out."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarToonRowLOD(TEXT("r.Toon.Structure.RowLOD"), 1,
        TEXT("0: previous individual rods, 1: group dense rows and collapse tiny rows, 2: visualize the transition."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonRowPitch(TEXT("r.Toon.Structure.RowPitchPixels"), 2.f,
        TEXT("Render-pixel spacing at the center of the transition to a continuous railing."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonRowHeight(TEXT("r.Toon.Structure.RowHeightPixels"), 2.f,
        TEXT("Render-pixel height at the center of the transition to one contour."), ECVF_RenderThreadSafe);
    constexpr int32 CoverageTileSize = TOON_BAR_TILE_SIZE;
    constexpr int32 MaxCoverageReferences = 1 << 20;
}

FVector2f GetToonEnvironmentSettings()
{
    return FVector2f(FMath::Clamp(CVarToonEnvironmentPixels.GetValueOnRenderThread(), 2.f, 8.f),
        FMath::Clamp(CVarToonEnvironmentStrength.GetValueOnRenderThread(), 0.f, 1.f));
}

uint32 GetToonFarStructureMode(const FViewInfo& View)
{
    const int32 Mode = FMath::Clamp(CVarToonFarStructure.GetValueOnRenderThread(), 0, 3);
    if (!Mode || CVarToonEnvironmentDetail.GetValueOnRenderThread() != 1 || GetToonEnvironmentSettings().Y <= 0.f
        || View.GetFeatureLevel() < ERHIFeatureLevel::SM6 || CVarToonBarCoverage.GetValueOnRenderThread() == 2
        || CVarToonRowLOD.GetValueOnRenderThread() == 2 || !IsToonEnvironmentDetailEnabled(View)) { return 0; }
    return uint32(Mode);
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
    P.RowMode = uint32(FMath::Clamp(CVarToonRowLOD.GetValueOnRenderThread(), 0, 2));
    P.RowThresholds = FVector2f(FMath::Clamp(CVarToonRowPitch.GetValueOnRenderThread(), 1.f, 6.f),
        FMath::Clamp(CVarToonRowHeight.GetValueOnRenderThread(), 1.f, 8.f));
    TArray<TArray<uint32, TInlineAllocator<2>>> Bins;
    Bins.SetNum(Tiles.X * Tiles.Y);
    int32 Links = 0, Total = 0;
    auto Bin = [&](const FVector2D& Lo, const FVector2D& Hi, uint32 Id)
    {
        const FIntPoint L(FMath::Max(0,int32(Lo.X / CoverageTileSize)), FMath::Max(0,int32(Lo.Y / CoverageTileSize)));
        const FIntPoint H(FMath::Min(Tiles.X-1,int32(Hi.X / CoverageTileSize)), FMath::Min(Tiles.Y-1,int32(Hi.Y / CoverageTileSize)));
        Links += (H.X - L.X + 1) * (H.Y - L.Y + 1);
        if (Links > MaxCoverageReferences) { return false; }
        for (int32 Y = L.Y; Y <= H.Y; ++Y)
        {
            for (int32 X = L.X; X <= H.X; ++X)
            {
                Bins[Y * Tiles.X + X].Add(Id);
            }
        }
        return true;
    };
    // Store homogeneous pixel coordinates. The shader inverts this plane at the
    // current pixel, so foreshortened rows can change detail along their length.
    auto ScreenH = [&](const FVector4& C)
    {
        return FVector((C.X + C.W) * Scale.X, (C.Y - C.W) * Scale.Y, C.W);
    };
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
        auto ProjectedRadius = [&](const FVector4& C, const FVector2D& Center, const FVector2D& Normal)
        {
            return FMath::Abs(FVector2D::DotProduct(Project(C + DU) - Center, Normal))
                + FMath::Abs(FVector2D::DotProduct(Project(C + DV) - Center, Normal));
        };
        const FVector4 Start = VP.TransformPosition(FVector(First.X, First.Y, First.Z));
        const FVector4 Step = VP.TransformVector(Run * Axis.Size());
        const FVector4 EndOffset = VP.TransformVector(HalfAxis);
        const uint32 Begin = P.Segments.Num() / TOON_BAR_SEGMENT_STRIDE;
        const FVector4 Last = Start + Step * double(First.W - 1);
        bool bPatch = P.RowMode && First.W >= 3 && FMath::Min(Start.W, Last.W) >
            FMath::Abs(EndOffset.W) + FMath::Abs(DU.W) + FMath::Abs(DV.W) + 1.;
        FVector2D PatchLo(Size.X, Size.Y), PatchHi(0., 0.);
        const FVector Origin = ScreenH(Start), Along = ScreenH(Step), Up = ScreenH(EndOffset * 2.);
        if (bPatch)
        {
            double MinPitch = DBL_MAX, MinHeight = DBL_MAX, MinWidth = DBL_MAX;
            for (const FVector4& C : {Start - EndOffset, Start + EndOffset, Last - EndOffset, Last + EndOffset})
            {
                const FVector2D Q = Project(C);
                PatchLo.X = FMath::Min(PatchLo.X, Q.X - 3.);
                PatchLo.Y = FMath::Min(PatchLo.Y, Q.Y - 3.);
                PatchHi.X = FMath::Max(PatchHi.X, Q.X + 3.);
                PatchHi.Y = FMath::Max(PatchHi.Y, Q.Y + 3.);
                const FVector2D Y = (FVector2D(Up.X, Up.Y) - Q * Up.Z) / C.W;
                const FVector2D X = (FVector2D(Along.X, Along.Y) - Q * Along.Z) / C.W;
                const FVector2D N = FVector2D(Y.Y, -Y.X).GetSafeNormal();
                MinHeight = FMath::Min(MinHeight, Y.Size());
                MinPitch = FMath::Min(MinPitch, FMath::Abs(FVector2D::DotProduct(X, N)));
                MinWidth = FMath::Min(MinWidth, 2. * ProjectedRadius(C, Q, N));
            }
            bPatch = PatchHi.X >= 0 && PatchHi.Y >= 0 && PatchLo.X < Size.X && PatchLo.Y < Size.Y
                && MinWidth < P.MaxWidth && (MinPitch < 1.4 * P.RowThresholds.X || MinHeight < 1.4 * P.RowThresholds.Y);
        }
        // Zero means no row history. Only patch candidates need a rescan key.
        float HistoryKey = 0.f;
        if (bPatch)
        {
            const FVector World = FVector(First.X, First.Y, First.Z) - View.ViewMatrices.GetPreViewTranslation();
            const FIntVector Cell(FMath::RoundToInt(World.X), FMath::RoundToInt(World.Y), FMath::RoundToInt(World.Z));
            HistoryKey = float((HashCombineFast(GetTypeHash(Cell), GetTypeHash(A)) & 0x00ffffffu) + 1u);
        }
        for (int32 I = 0; I < int32(First.W); ++I)
        {
            const FVector4 Mid = Start + Step * double(I);
            const FVector4 C0 = Mid - EndOffset, C1 = Mid + EndOffset;
            if (FMath::Min(C0.W, C1.W) <= 1. + FMath::Abs(DU.W) + FMath::Abs(DV.W)) { continue; }
            const FVector2D B = Project(C0), E = Project(C1);
            const FVector2D Lo(FMath::Min(B.X,E.X) - 3, FMath::Min(B.Y,E.Y) - 3);
            const FVector2D Hi(FMath::Max(B.X,E.X) + 3, FMath::Max(B.Y,E.Y) + 3);
            if (Hi.X < 0 || Hi.Y < 0 || Lo.X >= Size.X || Lo.Y >= Size.Y) { continue; }
            const bool bIndividual = (E-B).SizeSquared() >= 4;
            if (!bIndividual && !bPatch) { continue; }
            const FVector2D N = FVector2D(B.Y-E.Y, E.X-B.X).GetSafeNormal();
            const double R0 = ProjectedRadius(C0, B, N), R1 = ProjectedRadius(C1, E, N);
            if (2 * FMath::Min(R0, R1) >= P.MaxWidth) { continue; }
            const uint32 Id = P.Segments.Num() / TOON_BAR_SEGMENT_STRIDE;
            P.Segments.Emplace(B.X, B.Y, E.X, E.Y);
            P.Segments.Emplace(1. / C0.W, 1. / C1.W, R0, R1);
            // Keep the fourth lane for the patch history key. The old visible-run index is unused.
            P.Segments.Emplace(float(Row), 0.f, U.W + V.W, HistoryKey);
            if (bIndividual && !Bin(Lo, Hi, Id)) { return; }
        }
        const uint32 End = P.Segments.Num() / TOON_BAR_SEGMENT_STRIDE;
        if (End > Begin)
        {
            P.Runs.Emplace(Begin, End);
            if (bPatch)
            {
                // Add the row after its rods so the PS can crossfade the two estimates.
                if (!Bin(PatchLo, PatchHi, TOON_BAR_PATCH_BIT | uint32(P.Patches.Num()))) { return; }
                P.Patches.Emplace(FVector3f(Origin), First.W);
                P.Patches.Emplace(FVector3f(Along), Section[Row].X / Axis.Size());
                P.Patches.Emplace(FVector3f(Up), Section[Row].Y);
                P.Patches.Emplace(FVector3f(ScreenH(DV)), float(Row));
            }
        }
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
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, PreviousRows)
            SHADER_PARAMETER(uint32, HasPreviousRows)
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
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, RowPatches)
            SHADER_PARAMETER(FVector2f, RowThresholds)
            SHADER_PARAMETER(uint32, RowMode)
            SHADER_PARAMETER(uint32, BarTilesX)
            SHADER_PARAMETER(uint32, BarMode)
            SHADER_PARAMETER(float, BarMaxWidth)
            SHADER_PARAMETER(uint32, EnvironmentMode)
            SHADER_PARAMETER(FVector2f, EnvironmentSettings)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, EnvironmentMetadata)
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
    bool bBars = Entry && Entry->Coverage.Mode && Entry->Lighting.bSupported;
    if (bBars)
    {
        const auto& Lights = Entry->Lighting;
        const auto Forward = View.ForwardLightingResources.ForwardLightUniformBuffer;
        const auto Sun = View.GetSceneTextures().ToonShadow;
        bBars = Forward && Forward->GetParameters()->NumLocalLights == Lights.LocalCount
            && (Lights.SunDirection.W <= 0 || (Sun && HasBeenProduced(Sun)));
    }
    const FVector2f EnvironmentSettings = GetToonEnvironmentSettings();
    uint32 EnvironmentMode = uint32(FMath::Clamp(CVarToonEnvironmentDetail.GetValueOnRenderThread(), 0, 2));
    // The rows can fall back on unsupported light grids. Environment detail
    // only reads the already shaded result and has no light-grid dependency.
    if (EnvironmentMode && ((!Features && !Regions) || EnvironmentSettings.Y <= 0.f
        || View.GetFeatureLevel() < ERHIFeatureLevel::SM6 || IsForwardShadingEnabled(View.GetShaderPlatform())
        || CVarToonBarCoverage.GetValueOnRenderThread() == 2 || CVarToonRowLOD.GetValueOnRenderThread() == 2
        || !IsToonEnvironmentDetailEnabled(View)))
    {
        EnvironmentMode = 0;
    }
    if (!bBars && !EnvironmentMode) { return Scene; }
    const FToonCoverageProjection NoBars;
    const auto& Data = bBars ? Entry->Coverage : NoBars;
    const FScreenPassTexture Input = FScreenPassTexture::CopyFromSlice(GraphBuilder, Scene);
    if (Input.ViewRect != View.ViewRect) { return Scene; }
    const bool bInk = Ink && Ink->Texture.IsValid();
    const auto Black = GSystemTextures.GetBlackDummy(GraphBuilder);
    FBarCoverageInputs Common{};
    Common.View = View.ViewUniformBuffer;
    Common.SceneTextures = SceneTextures;
    const auto EmptyBuffer = GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(FVector4f));
    const auto EmptySRV = GraphBuilder.CreateSRV(EmptyBuffer);
    if (Entry)
    {
        Common.Structure = Entry->Receivers;
    }
    else
    {
        Common.Structure.ToonVSMRowCount = 0;
        Common.Structure.ToonVSMMode = 0;
        Common.Structure.ToonStructureRows = EmptySRV;
    }
    Common.BarScene = Input.Texture;
    Common.BarInk = bInk ? Ink->Texture.Texture : Black;
    Common.BarFeatures = Features ? Features : Black;
    Common.BarRegions = Regions ? Regions : Black;
    Common.HasBarFeatures = Features != nullptr;
    Common.HasBarRegions = Regions != nullptr;
    const bool bRows = !Data.Patches.IsEmpty();
    const bool bWriteGuide = Ink && (Data.Mode == 1 || EnvironmentMode == 1) && EnvironmentMode != 2;
    if (bWriteGuide)
    {
        Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, GetTypeHash(Data.MaxWidth));
        Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, GetTypeHash(bInk));
        Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, GetTypeHash(Data.RowThresholds));
        Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, Data.RowMode);
        if (EnvironmentMode)
        {
            Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, GetTypeHash(EnvironmentSettings));
        }
    }
    auto* PS = GraphBuilder.AllocParameters<FToonBarCoveragePS::FParameters>();
    FRDGBufferRef Samples = nullptr;
    if (bBars)
    {
        Common.BarSegments = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("Toon.BarSegments"), MakeConstArrayView(Data.Segments)));
        auto* CS = GraphBuilder.AllocParameters<FToonBarSamplesCS::FParameters>();
        CS->Inputs = Common;
        CS->BarRuns = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("Toon.BarRuns"), MakeConstArrayView(Data.Runs)));
        const auto* Prev = bRows && bWriteGuide && !View.bCameraCut && !View.bPrevTransformsReset
            ? View.PrevViewInfo.ToonBarHistory.Get() : nullptr;
        const uint32 SampleCount = Entry->Receivers.ToonVSMRowCount * TOON_BAR_SAMPLE_STRIDE;
        CS->HasPreviousRows = Prev && Prev->Frame + 1 == View.Family->FrameNumber && Prev->Settings == Ink->SettingsHash
            && Prev->GuideRect == View.ViewRect && Prev->Rows && Prev->Rows->Desc.NumElements == SampleCount;
        CS->PreviousRows = CS->HasPreviousRows ? GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Prev->Rows)) : EmptySRV;
        Samples = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), SampleCount), TEXT("Toon.BarSamples"));
        CS->OutBarSamples = GraphBuilder.CreateUAV(Samples);
        if (bRows) { AddClearUAVPass(GraphBuilder, CS->OutBarSamples, 0u); }
        TShaderMapRef<FToonBarSamplesCS> SampleShader(View.ShaderMap);
        FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Toon Bar Samples %d", Data.Runs.Num()), SampleShader, CS, FIntVector(Data.Runs.Num(),1,1));
        PS->BarTiles = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("Toon.BarTiles"), MakeConstArrayView(Data.TileData)));
        PS->BarSamples = GraphBuilder.CreateSRV(Samples);
    }
    else
    {
        Common.BarSegments = EmptySRV;
        PS->BarTiles = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(uint32)));
        PS->BarSamples = EmptySRV;
    }
    PS->Inputs = Common;
    const auto Metadata = View.GetSceneTextures().ToonEmissive;
    PS->EnvironmentMode = EnvironmentMode;
    PS->EnvironmentSettings = EnvironmentSettings;
    PS->EnvironmentMetadata = EnvironmentMode && Metadata && HasBeenProduced(Metadata) ? Metadata : Black;
    PS->RowPatches = GraphBuilder.CreateSRV(bRows ? CreateStructuredBuffer(GraphBuilder, TEXT("Toon.RowPatches"),
        MakeConstArrayView(Data.Patches)) : EmptyBuffer);
    PS->RowThresholds = Data.RowThresholds;
    PS->RowMode = Data.RowMode;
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
    if (bWriteGuide)
    {
        Ink->BarGuide = Guide;
        Ink->RowSamples = bRows ? Samples : nullptr;
    }
    FToonBarCoveragePS::FPermutationDomain Permutation;
    Permutation.Set<FToonBarCoveragePS::FInk>(bInk);
    TShaderMapRef<FToonBarCoveragePS> Shader(View.ShaderMap, Permutation);
    const FScreenPassTextureViewport Viewport(Input);
    AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("Toon Bar Coverage %d Environment %u", Data.Segments.Num() / TOON_BAR_SEGMENT_STRIDE, EnvironmentMode), View, Viewport, Viewport, Shader, PS);
    return FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, FScreenPassTexture(Output));
}
