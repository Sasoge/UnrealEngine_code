#include "PostProcess/DeferredToonCoverage.h"
#include "PostProcess/DeferredToonOutline.h"
#include "DeferredToonVolumeSceneProxy.h"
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
    TAutoConsoleVariable<float> CVarToonFarColorInk(TEXT("r.Toon.Structure.FarColorInk"), 1.f,
        TEXT("Far 1 only. Ink on color steps and lifted window edges. 0: selective ink, 1: full contours."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarToonFarWindows(TEXT("r.Toon.Structure.FarWindows"), 1,
        TEXT("Far 1 only. 0: no pane grouping, 1: group distant windows, 2: preview accepted groups."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonWindowPixels(TEXT("r.Toon.Structure.WindowPixels"), 16.f,
        TEXT("Projected pane size in render pixels at the midpoint of the grouping transition."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonWindowSketch(TEXT("r.Toon.Structure.WindowSketch"), 1.f,
        TEXT("Far window hand-drawn edges and glass accents. 0: regular rectangles, 1: full effect."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonWindowInkSparsity(TEXT("r.Toon.Structure.WindowInkSparsity"), 1.f,
        TEXT("Sketched far windows only. 0: continuous rims, 1: selective tapered strokes. Keeps the glass accents."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonWindowGlassInk(TEXT("r.Toon.Structure.WindowGlassInk"), 1.f,
        TEXT("Ink on the interior shade and divider of sketched far windows (0-1). Independent of frame sparsity."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarToonBarCoverage(TEXT("r.Toon.Structure.Coverage"), 1,
        TEXT("0: disable, 1: reconstruct subpixel bars, 2: preview accepted coverage."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonBarWidth(TEXT("r.Toon.Structure.CoveragePixels"), 1.25f,
        TEXT("Render pixel width at which analytic coverage fades out."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<int32> CVarToonRowLOD(TEXT("r.Toon.Structure.RowLOD"), 1,
        TEXT("0: previous individual rods, 1: group dense rows and collapse tiny rows, 2: visualize the transition."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonRowOverlap(TEXT("r.Toon.Structure.RowOverlap"), 1.f,
        TEXT("Group foreshortened rods when their projected gaps disappear (0-1). 0 keeps only the original subpixel rows."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonRowPitch(TEXT("r.Toon.Structure.RowPitchPixels"), 2.f,
        TEXT("Render-pixel spacing at the center of the transition to a continuous railing."), ECVF_RenderThreadSafe);
    TAutoConsoleVariable<float> CVarToonRowHeight(TEXT("r.Toon.Structure.RowHeightPixels"), 2.f,
        TEXT("Render-pixel height at the center of the transition to one contour."), ECVF_RenderThreadSafe);
    constexpr int32 CoverageTileSize = TOON_BAR_TILE_SIZE;
    constexpr int32 MaxCoverageReferences = 1 << 20;
}

float GetToonFarColorInk()
{
    return FMath::Clamp(CVarToonFarColorInk.GetValueOnRenderThread(), 0.f, 1.f);
}

FVector2f GetToonEnvironmentSettings()
{
    return FVector2f(FMath::Clamp(CVarToonEnvironmentPixels.GetValueOnRenderThread(), 2.f, 8.f),
        FMath::Clamp(CVarToonEnvironmentStrength.GetValueOnRenderThread(), 0.f, 1.f));
}

#if WITH_EDITOR
float GetToonMirrorWindowPixels()
{
    return CVarToonFarWindows.GetValueOnRenderThread() ? FMath::Clamp(CVarToonWindowPixels.GetValueOnRenderThread(), 4.f, 48.f) : 0.f;
}
#endif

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
    P.RowOverlap = P.RowMode ? FMath::Clamp(CVarToonRowOverlap.GetValueOnRenderThread(), 0.f, 1.f) : 0.f;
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
        bool bOverlap = false;
        double OverlapWidth = TOON_ROW_OVERLAP_WIDTH;
        FVector2D PatchLo(Size.X, Size.Y), PatchHi(0., 0.);
        const FVector Origin = ScreenH(Start), Along = ScreenH(Step), Up = ScreenH(EndOffset * 2.);
        if (bPatch)
        {
            double MinPitch = DBL_MAX, MinHeight = DBL_MAX, MinWidth = DBL_MAX;
            double MinSection = DBL_MAX, MaxDensity = 0.;
            const FVector Side = ScreenH(DV);
            for (const FVector4& C : {Start - EndOffset, Start + EndOffset, Last - EndOffset, Last + EndOffset})
            {
                const FVector2D Q = Project(C);
                PatchLo.X = FMath::Min(PatchLo.X, Q.X);
                PatchLo.Y = FMath::Min(PatchLo.Y, Q.Y);
                PatchHi.X = FMath::Max(PatchHi.X, Q.X);
                PatchHi.Y = FMath::Max(PatchHi.Y, Q.Y);
                const FVector2D Y = (FVector2D(Up.X, Up.Y) - Q * Up.Z) / C.W;
                const FVector2D X = (FVector2D(Along.X, Along.Y) - Q * Along.Z) / C.W;
                const FVector2D N = FVector2D(Y.Y, -Y.X).GetSafeNormal();
                const double Pitch = FMath::Abs(FVector2D::DotProduct(X, N));
                MinHeight = FMath::Min(MinHeight, Y.Size());
                MinPitch = FMath::Min(MinPitch, Pitch);
                MinWidth = FMath::Min(MinWidth, 2. * ProjectedRadius(C, Q, N));
                if (P.RowOverlap > 0)
                {
                    // Same differential as ProjectRow. At grazing incidence the cross
                    // section can span an entire step even for multi-pixel rods.
                    const FVector2D Across = (FVector2D(Side.X, Side.Y) - Q * Side.Z) / C.W;
                    const double Width = 2. * (Pitch * Section[Row].X / Axis.Size() + FMath::Abs(FVector2D::DotProduct(Across, N)));
                    MinSection = FMath::Min(MinSection, Width);
                    MaxDensity = FMath::Max(MaxDensity, Width / FMath::Max(Pitch, 0.01));
                }
            }
            double Padding = 3.0;
            if (MaxDensity > TOON_ROW_STACK_DENSITY)
            {
                // ProjectRow fades the limit per pixel. Keep enough border for
                // half the widest section plus the filter at the row ends.
                OverlapWidth = TOON_ROW_STACK_WIDTH;
                Padding = 0.5 * OverlapWidth + 0.65;
            }
            PatchLo -= FVector2D(Padding, Padding);
            PatchHi += FVector2D(Padding, Padding);
            bOverlap = MaxDensity > TOON_ROW_OVERLAP_DENSITY && MinSection < OverlapWidth
                && MinPitch < TOON_ROW_OVERLAP_PITCH_SCALE * P.RowThresholds.X;
            const bool bSubpixel = MinWidth < P.MaxWidth && (MinPitch < 1.4 * P.RowThresholds.X || MinHeight < 1.4 * P.RowThresholds.Y);
            bPatch = PatchHi.X >= 0 && PatchHi.Y >= 0 && PatchLo.X < Size.X && PatchLo.Y < Size.Y
                && (bSubpixel || bOverlap);
            bOverlap = bOverlap && bPatch;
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
            const double Width = 2 * FMath::Min(R0, R1);
            const bool bRowSampleOnly = Width >= P.MaxWidth;
            // Wider rods supply lighting to the patch only. Never enlarge the
            // individual rod bins or mix these samples into the single-rod mean.
            if (bRowSampleOnly && (!bOverlap || Width >= OverlapWidth)) { continue; }
            const uint32 Id = P.Segments.Num() / TOON_BAR_SEGMENT_STRIDE;
            P.Segments.Emplace(B.X, B.Y, E.X, E.Y);
            P.Segments.Emplace(1. / C0.W, 1. / C1.W, R0, R1);
            // Keep the fourth lane for the patch history key. The old visible-run index is unused.
            P.Segments.Emplace(float(Row), float(bRowSampleOnly), U.W + V.W, HistoryKey);
            if (bIndividual && !bRowSampleOnly && !Bin(Lo, Hi, Id)) { return; }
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
    struct FWindowProjection
    {
        TArray<FVector4f> Planes;
        TArray<uint32> Indices;
        uint32 SceneCount = 0;
        int32 TilesX = 0;
    };

    // Bin only front-facing windows with small panes. The same homogeneous
    // plane drives the source samples and analytic coverage under camera motion.
    bool ProjectToonWindows(const FViewInfo& View, float Threshold, FWindowProjection& Out)
    {
        const auto Windows = GetToonWindowPlanes(View);
        // 14 bits for the scene index, 10 for fade. Keep the index stable
        // when other windows leave the frustum or change projected size.
        if (Windows.IsEmpty() || Windows.Num() > 16384) { return false; }
        Out.SceneCount = Windows.Num();
        const FIntPoint Size = View.ViewRect.Size();
        const FIntPoint Grid = FIntPoint::DivideAndRoundUp(Size, CoverageTileSize);
        if (Grid.X <= 0 || Grid.Y <= 0 || int64(Grid.X) * Grid.Y > MaxCoverageReferences) { return false; }
        const auto& Matrices = View.ViewMatrices;
        const FMatrix VP = Matrices.GetTranslatedViewMatrix() * Matrices.GetProjectionNoAAMatrix();
        auto Homogeneous = [&](FVector4 V)
        {
            return FVector((V.W + V.X) * (0.5 * Size.X), (V.W - V.Y) * (0.5 * Size.Y), V.W);
        };
        TArray<TArray<uint32, TInlineAllocator<2>>> Bins;
        Bins.SetNum(Grid.X * Grid.Y);
        int32 Links = 0;
        for (int32 WindowId = 0; WindowId < Windows.Num(); ++WindowId)
        {
            const FToonWindowPlane& G = Windows[WindowId];
            const FVector ToView = Matrices.GetViewOrigin() - G.Center;
            const double DepthScale = G.Normal.Size();
            const double Distance = FVector::DotProduct(ToView, G.Normal) / DepthScale;
            if (Distance <= 0.15 * ToView.Size()) { continue; }
            const FVector O = Homogeneous(VP.TransformPosition(G.Center + Matrices.GetPreViewTranslation()));
            const FVector U = Homogeneous(VP.TransformVector(G.Along));
            const FVector V = Homogeneous(VP.TransformVector(G.Up));
            if (O.Z <= FMath::Abs(U.Z) + FMath::Abs(V.Z) + 1.) { continue; }
            const FVector2D A(U.X - U.Z * O.X / O.Z, U.Y - U.Z * O.Y / O.Z);
            const FVector2D B(V.X - V.Z * O.X / O.Z, V.Y - V.Z * O.Y / O.Z);
            const double Area = FMath::Abs(A.X*B.Y - A.Y*B.X);
            const bool bGrille = G.Grille.X != 0.f;
            double Blend;
            if (bGrille)
            {
                // Measure perpendicular to the slats, including foreshortening.
                // A small pitch aliases even if the entire door is many pixels tall.
                const double HalfU = Area / (O.Z * FMath::Max(B.Size(), 1.e-6));
                const double HalfV = Area / (O.Z * FMath::Max(A.Size(), 1.e-6));
                const double Across = G.Grille.X > 0 ? HalfU : HalfV;
                const double Pitch = Across * FMath::Abs(G.Grille.X);
                const double Width = Across * G.Grille.Y;
                Blend = (1. - FMath::SmoothStep(1.9, 4.5, Pitch) * FMath::SmoothStep(0.55, 1.4, Width))
                    * (1. - FMath::SmoothStep(4.5, 6.0, Pitch)) * FMath::SmoothStep(1.5, 3.0, FMath::Min(HalfU, HalfV));
            }
            else
            {
                const double Pane = 2. * FMath::Sqrt(Area / G.Panes) / O.Z;
                Blend = (1. - FMath::SmoothStep(0.6 * Threshold, 1.4 * Threshold, Pane)) * FMath::SmoothStep(1.0, 3.0, Pane);
            }
            Blend *= FMath::SmoothStep(0.15, 0.40, Distance / ToView.Size());
            if (Blend <= 0.) { continue; }
            FVector2D Lo(Size.X, Size.Y), Hi(0., 0.);
            for (const FVector& Q : {O-U-V, O-U+V, O+U-V, O+U+V})
            {
                Lo.X = FMath::Min(Lo.X, Q.X/Q.Z - 4.);
                Lo.Y = FMath::Min(Lo.Y, Q.Y/Q.Z - 4.);
                Hi.X = FMath::Max(Hi.X, Q.X/Q.Z + 4.);
                Hi.Y = FMath::Max(Hi.Y, Q.Y/Q.Z + 4.);
            }
            // Bin the full U-shaped rail, including parallax at its front edge.
            // Do not enlarge the glass itself or rely on a fixed screen-space pad.
            const FVector FrontOffset = Homogeneous(VP.TransformVector(G.Normal * G.Balcony.X));
            const bool bReturns = G.ReturnRows.X && G.ReturnRows.Y
                && Distance > 4. * G.Balcony.X * DepthScale
                && O.Z + FMath::Min(0., FrontOffset.Z) > 1.5 * (FMath::Abs(U.Z) + FMath::Abs(V.Z)) + 1.;
            if (bReturns)
            {
                for (const float X : {G.ReturnX.X, G.ReturnX.Y})
                for (const float Y : {G.ReturnBottom, G.Balcony.Y})
                {
                    const FVector Corner = O + U * X + V * Y;
                    for (const FVector& Q : {Corner, Corner + FrontOffset})
                    {
                        Lo.X = FMath::Min(Lo.X, Q.X/Q.Z - 3.);
                        Lo.Y = FMath::Min(Lo.Y, Q.Y/Q.Z - 3.);
                        Hi.X = FMath::Max(Hi.X, Q.X/Q.Z + 3.);
                        Hi.Y = FMath::Max(Hi.Y, Q.Y/Q.Z + 3.);
                    }
                }
            }
            if (Lo.X >= Size.X || Lo.Y >= Size.Y || Hi.X <= 0. || Hi.Y <= 0.) { continue; }
            const uint32 Index = Out.Planes.Num() / TOON_WINDOW_PLANE_STRIDE;
            Out.Planes.Emplace(FVector3f(O), float(WindowId * 1024 + FMath::RoundToInt(Blend * 1023.)));
            Out.Planes.Emplace(FVector3f(U), float(Distance));
            Out.Planes.Emplace(FVector3f(V), float(DepthScale));
            // Convert the ray hit from the glass plane to the true balcony
            // height before deciding if that nearer surface belongs to it.
            // Grilles never have a balcony. Reuse its metadata slot, with
            // negative relief as discriminator, signed pitch and area fraction.
            const FVector3f Shape = bGrille ? FVector3f(-G.Grille.Z, G.Grille.X, G.Grille.Y * G.Panes * 0.5f)
                : FVector3f(G.Balcony.X, G.Balcony.Y, float(FVector::DotProduct(ToView, G.Up) / G.Up.SizeSquared()));
            Out.Planes.Emplace(Shape, float(G.SketchSeed));
            // A rebuilt scene can reuse an index. Key by placement as well as sketch identity.
            uint32 Key = HashCombineFast(G.SketchSeed, HashCombineFast(GetTypeHash(G.Center),
                HashCombineFast(GetTypeHash(G.Along), GetTypeHash(G.Up))));
            if (bGrille) { Key = HashCombineFast(Key, GetTypeHash(Shape)); }
            if (bReturns) { Key = HashCombineFast(Key, GetTypeHash(G.ReturnX)); }
            Out.Planes.Emplace(float(G.BalconyRow), float((Key & 0x00ffffffu) + 1u),
                bReturns ? float(G.ReturnRows.X) : 0.f, bReturns ? float(G.ReturnRows.Y) : 0.f);
            Out.Planes.Emplace(G.ReturnX.X, G.ReturnX.Y,
                float(FVector::DotProduct(ToView, G.Along) / G.Along.SizeSquared()), G.ReturnBottom);
            const int32 EndX = int32(FMath::Min(Hi.X, double(Size.X-1))) / CoverageTileSize;
            const int32 EndY = int32(FMath::Min(Hi.Y, double(Size.Y-1))) / CoverageTileSize;
            for (int32 Y = int32(FMath::Max(Lo.Y, 0.)) / CoverageTileSize; Y <= EndY; ++Y)
            {
                for (int32 X = int32(FMath::Max(Lo.X, 0.)) / CoverageTileSize; X <= EndX; ++X)
                {
                    if (++Links > MaxCoverageReferences) { return false; }
                    Bins[Y*Grid.X + X].Add(Index);
                }
            }
        }
        if (!Links) { return false; }
        Out.TilesX = Grid.X;
        Out.Indices.Reserve(Bins.Num() + 1 + Links);
        Out.Indices.SetNumUninitialized(Bins.Num() + 1);
        for (int32 I = 0; I < Bins.Num(); ++I)
        {
            Out.Indices[I] = Out.Indices.Num();
            if (!Bins[I].IsEmpty()) { Out.Indices.Append(Bins[I].GetData(), Bins[I].Num()); }
        }
        Out.Indices[Bins.Num()] = Out.Indices.Num();
        return true;
    }

    BEGIN_SHADER_PARAMETER_STRUCT(FBarCoverageInputs, )
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
        SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
        SHADER_PARAMETER_STRUCT_INCLUDE(FToonVSMReceiverParameters, Structure)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, BarSegments)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BarScene)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BarInk)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BarFeatures)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BarRegions)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, WindowPlanes)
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

    class FToonWindowSamplesCS : public FGlobalShader
    {
        DECLARE_GLOBAL_SHADER(FToonWindowSamplesCS);
        SHADER_USE_PARAMETER_STRUCT(FToonWindowSamplesCS, FGlobalShader);
        static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
        {
            return FToonBarSamplesCS::ShouldCompilePermutation(P);
        }
        BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
            SHADER_PARAMETER_STRUCT_INCLUDE(FBarCoverageInputs, Inputs)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, WindowScene)
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, PreviousWindows)
            SHADER_PARAMETER(uint32, HasPreviousWindows)
            SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, OutWindowSamples)
        END_SHADER_PARAMETER_STRUCT()
    };
    IMPLEMENT_GLOBAL_SHADER(FToonWindowSamplesCS, "/Engine/Private/DeferredToonCoverage.usf", "WindowSamplesCS", SF_Compute);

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
            SHADER_PARAMETER(float, RowOverlap)
            SHADER_PARAMETER(uint32, BarTilesX)
            SHADER_PARAMETER(uint32, BarMode)
            SHADER_PARAMETER(float, BarMaxWidth)
            SHADER_PARAMETER(uint32, EnvironmentMode)
            SHADER_PARAMETER(FVector2f, EnvironmentSettings)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, EnvironmentMetadata)
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, WindowTiles)
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, WindowSamples)
            SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, WindowStyles)
            SHADER_PARAMETER_RDG_TEXTURE(Texture2D, WindowScene)
            SHADER_PARAMETER(uint32, WindowTilesX)
            SHADER_PARAMETER(uint32, WindowMode)
            SHADER_PARAMETER(float, WindowGlassInk)
            SHADER_PARAMETER(float, FarColorInk)
            RENDER_TARGET_BINDING_SLOTS()
        END_SHADER_PARAMETER_STRUCT()
    };
    IMPLEMENT_GLOBAL_SHADER(FToonBarCoveragePS, "/Engine/Private/DeferredToonCoverage.usf", "BarCoveragePS", SF_Pixel);
}

FScreenPassTextureSlice AddToonCoveragePass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
    FScreenPassTextureSlice Scene, TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures,
    FRDGTextureRef Features, FRDGTextureRef Regions, FDeferredToonOutlineInk* Ink,
    const FScreenPassTextureSlice& BeforeInk, TConstArrayView<FDeferredToonVolumeSceneProxy*> WindowStyles)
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
    Common.WindowPlanes = EmptySRV;
    const bool bRows = !Data.Patches.IsEmpty();
    const bool bWriteGuide = Ink && (Data.Mode == 1 || EnvironmentMode == 1) && EnvironmentMode != 2;
    if (bWriteGuide)
    {
        Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, GetTypeHash(Data.MaxWidth));
        Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, GetTypeHash(bInk));
        Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, GetTypeHash(Data.RowThresholds));
        Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, Data.RowMode);
        Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, GetTypeHash(Data.RowOverlap));
        if (EnvironmentMode)
        {
            Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, GetTypeHash(EnvironmentSettings));
        }
    }
    auto* PS = GraphBuilder.AllocParameters<FToonBarCoveragePS::FParameters>();
    PS->WindowMode = 0;
    PS->WindowGlassInk = FMath::Clamp(CVarToonWindowGlassInk.GetValueOnRenderThread(), 0.f, 1.f);
    PS->FarColorInk = GetToonFarColorInk();
    PS->WindowTilesX = 0;
    PS->WindowSamples = EmptySRV;
    PS->WindowStyles = EmptySRV;
    PS->WindowScene = Black;
    PS->WindowTiles = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(uint32)));
    const int32 WindowMode = FMath::Clamp(CVarToonFarWindows.GetValueOnRenderThread(), 0, 2);
    const float WindowPixels = FMath::Clamp(CVarToonWindowPixels.GetValueOnRenderThread(), 4.f, 48.f);
    const float WindowSketch = FMath::Clamp(CVarToonWindowSketch.GetValueOnRenderThread(), 0.f, 1.f);
    const float WindowInkSparsity = FMath::Clamp(CVarToonWindowInkSparsity.GetValueOnRenderThread(), 0.f, 1.f);
    if (Ink && WindowMode && !WindowStyles.IsEmpty())
    {
        Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, HashCombineFast(uint32(WindowMode), GetTypeHash(WindowPixels)));
        Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, GetTypeHash(WindowSketch));
        Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, GetTypeHash(WindowInkSparsity));
        Ink->SettingsHash = HashCombineFast(Ink->SettingsHash, GetTypeHash(PS->WindowGlassInk));
    }
    const auto* Prev = bWriteGuide && !View.bCameraCut && !View.bPrevTransformsReset
        ? View.PrevViewInfo.ToonBarHistory.Get() : nullptr;
    if (Prev && (Prev->Frame + 1 != View.Family->FrameNumber || Prev->Settings != Ink->SettingsHash
        || Prev->GuideRect != View.ViewRect))
    {
        Prev = nullptr;
    }
    FWindowProjection Windows;
    if (WindowMode && Regions && EnvironmentMode == 1 && !WindowStyles.IsEmpty()
        && ProjectToonWindows(View, WindowPixels, Windows))
    {
        TArray<FVector4f> Styles;
        const float RenderScale = float(View.ViewRect.Width()) / FMath::Max(View.UnscaledViewRect.Width(), 1);
        for (const auto* Volume : WindowStyles)
        {
            const bool Supported = Volume && (Volume->OutputMode == 3 || Volume->OutputMode == 4);
            const bool Draw = Supported && Volume->bEnableOutline && Volume->bOutlineDiffuseBands;
            const auto Color = Draw ? Volume->OutlineColor : FLinearColor::Black;
            Styles.Emplace(Color.R, Color.G, Color.B, Draw ? Volume->OutlineOpacity : 0.f);
            Styles.Emplace(Draw ? Volume->OutlineWidth * RenderScale : 0.f, Supported ? 1.f : 0.f, WindowSketch, WindowInkSparsity);
        }
        Common.WindowPlanes = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("Toon.WindowPlanes"), MakeConstArrayView(Windows.Planes)));
        const int32 Count = Windows.Planes.Num() / TOON_WINDOW_PLANE_STRIDE;
        const uint32 Slots = Windows.SceneCount * TOON_WINDOW_SAMPLE_STRIDE;
        auto* Colors = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), Slots), TEXT("Toon.WindowColors"));
        auto* CS = GraphBuilder.AllocParameters<FToonWindowSamplesCS::FParameters>();
        Common.BarSegments = EmptySRV;
        CS->Inputs = Common;
        CS->WindowScene = FScreenPassTexture::CopyFromSlice(GraphBuilder, BeforeInk).Texture;
        // For early-composited ink, recover the unlined wall at a lifted stroke.
        PS->WindowScene = CS->WindowScene;
        CS->OutWindowSamples = GraphBuilder.CreateUAV(Colors);
        CS->HasPreviousWindows = Prev && Prev->Windows && Prev->Windows->Desc.NumElements == Slots;
        CS->PreviousWindows = CS->HasPreviousWindows ? GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Prev->Windows)) : EmptySRV;
        // Invalidates entries which left the frustum. Dispatch only visible candidates.
        AddClearUAVPass(GraphBuilder, CS->OutWindowSamples, 0u);
        if (bWriteGuide) { Ink->WindowSamples = Colors; }
        TShaderMapRef<FToonWindowSamplesCS> WindowShader(View.ShaderMap);
        FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Toon Window Samples %d", Count), WindowShader, CS, FIntVector(Count, 1, 1));
        PS->WindowSamples = GraphBuilder.CreateSRV(Colors);
        PS->WindowStyles = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("Toon.WindowStyles"), MakeConstArrayView(Styles)));
        PS->WindowTiles = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("Toon.WindowTiles"), MakeConstArrayView(Windows.Indices)));
        PS->WindowTilesX = Windows.TilesX;
        PS->WindowMode = WindowMode;
        if (bWriteGuide) { Ink->bStabilizeWindowInk = WindowMode == 1 && bInk; }
    }
    FRDGBufferRef Samples = nullptr;
    if (bBars)
    {
        Common.BarSegments = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("Toon.BarSegments"), MakeConstArrayView(Data.Segments)));
        auto* CS = GraphBuilder.AllocParameters<FToonBarSamplesCS::FParameters>();
        CS->Inputs = Common;
        CS->BarRuns = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("Toon.BarRuns"), MakeConstArrayView(Data.Runs)));
        const uint32 SampleCount = Entry->Receivers.ToonVSMRowCount * TOON_BAR_SAMPLE_STRIDE;
        CS->HasPreviousRows = bRows && Prev && Prev->Rows && Prev->Rows->Desc.NumElements == SampleCount;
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
    PS->RowOverlap = Data.RowOverlap;
    PS->BarTilesX = Data.TilesX;
    PS->BarMode = Data.Mode;
    PS->BarMaxWidth = Data.MaxWidth;
    const auto Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, Input, ERenderTargetLoadAction::ENoAction, TEXT("Toon.BarComposite"));
    PS->RenderTargets[0] = Output.GetRenderTargetBinding();
    if (bInk)
    {
        // This is the same single-sample ink target layout. CreateFromInput resets
        // the UAV flag needed by the subsequent in-place mirror contour merge.
        const FScreenPassRenderTarget InkOutput(GraphBuilder.CreateTexture(Ink->Texture.Texture->Desc, TEXT("Toon.BarInk")),
            Ink->Texture.ViewRect, ERenderTargetLoadAction::ENoAction);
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
