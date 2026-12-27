#include "ToonVSMReceiver.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Crc.h"
#include "ToonStructureLighting.h"
#include "RenderGraphUtils.h"
#include "SystemTextures.h"
#include "HAL/IConsoleManager.h"
#include "ScenePrivate.h"
#include "SceneRendering.h"

DEFINE_LOG_CATEGORY_STATIC(LogToonVSMReceiver, Log, All);

namespace ToonVSMReceiver
{
    // Development fixture for a few rows of static oriented bars. No asset changes,
    // no scene coordinates in the shader. The render thread owns the snapshot.
    struct FRow
    {
        FVector Center;
        FQuat Rotation;
        FVector3f HalfSize;
        FVector2f PhysicalSection;
        float Spacing;
        int32 Count;
    };

    // Packed after the rows. Each cell owns a range of row indices, so adding
    // distant buildings does not increase the work of a pixel on this street.
    struct FSnapshot
    {
        bool bEnvironmentDetail = false;
        TArray<FRow> Rows;
        TArray<FToonWindowPlane> Windows;
        FVector Origin = FVector::ZeroVector;
        TArray<FVector4f> Grid;

#if WITH_EDITOR
        FVector WindowOrigin = FVector::ZeroVector;
        TArray<FVector4f> WindowData;
#endif

        void BuildGrid()
        {
            Grid.Reset();
            if (Rows.Num() <= TOON_STRUCTURE_LINEAR_ROWS) { return; }

            TArray<FBox> Bounds;
            FBox Total(ForceInit);
            for (const FRow& Row : Rows)
            {
                const FVector U = Row.Rotation.GetAxisX();
                const FVector HalfRun = U * (0.5 * (Row.Count - 1) * Row.Spacing);
                const FVector Radius = HalfRun.GetAbs() + U.GetAbs() * Row.HalfSize.X
                    + Row.Rotation.GetAxisY().GetAbs() * Row.HalfSize.Y
                    + Row.Rotation.GetAxisZ().GetAbs() * Row.HalfSize.Z + FVector(0.125);
                Bounds.Emplace(Row.Center + HalfRun - Radius, Row.Center + HalfRun + Radius);
                Total += Bounds.Last();
            }

            PackGrid(Bounds, Total, Origin, Grid);
        }

        // Both tables have four float4s per primitive followed by the cell index.
        static void PackGrid(const TArray<FBox>& Bounds, const FBox& Total, FVector& Origin, TArray<FVector4f>& Grid)
        {
            Origin = Total.Min;
            double Width = 256.0;
            FIntVector Size;
            TArray<TArray<int32>> Cells;
            int32 References = 0;
            for (;; Width *= 2.0)
            {
                auto CellOf = [&](const FVector& P) { return FIntVector((P - Origin) / Width); };
                const FVector Span = Total.GetSize() / Width;
                if (Span.GetMax() > 65535) { continue; }
                Size = CellOf(Total.Max) + FIntVector(1);
                const int64 CellCount = int64(Size.X) * Size.Y * Size.Z;
                if (CellCount > 65536) { continue; }
                Cells.Reset();
                Cells.SetNum(int32(CellCount));
                References = 0;
                for (int32 Id = 0; Id < Bounds.Num(); ++Id)
                {
                    const FIntVector Lo = CellOf(Bounds[Id].Min);
                    const FIntVector Hi = CellOf(Bounds[Id].Max);
                    const FIntVector Length = Hi - Lo + FIntVector(1);
                    References += Length.X * Length.Y * Length.Z;
                    if (References > 262144) { break; }
                    for (int32 Z = Lo.Z; Z <= Hi.Z; ++Z)
                    for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
                    for (int32 X = Lo.X; X <= Hi.X; ++X)
                    {
                        Cells[X + Size.X * (Y + Size.Y * Z)].Add(Id);
                    }
                }
                if (References <= 262144) { break; }
            }

            // Absolute offsets are in float lanes and fit exactly in 24 bits.
            int32 Lane = 4 * (2 + (Cells.Num() + 1) / 2);
            Grid.SetNumZeroed((Lane + References + 3) / 4);
            Grid[0].W = float(1.0 / Width);
            Grid[1] = FVector4f(float(Size.X), float(Size.Y), float(Size.Z), 0);
            int32 Largest = 0;
            for (int32 Id = 0; Id < Cells.Num(); ++Id)
            {
                FVector4f& Pair = Grid[2 + Id / 2];
                Pair[2 * (Id % 2)] = float(Bounds.Num() * 16 + Lane);
                Pair[2 * (Id % 2) + 1] = float(Cells[Id].Num());
                Largest = FMath::Max(Largest, Cells[Id].Num());
                for (const int32 Row : Cells[Id])
                {
                    Grid[Lane / 4][Lane % 4] = float(Row);
                    ++Lane;
                }
            }
            UE_LOG(LogToonVSMReceiver, Verbose, TEXT("Structure grid %d cells, %d references, max %d candidates, %d bytes"),
                Cells.Num(), References, Largest, (Bounds.Num() * 4 + Grid.Num()) * 16);
        }

#if WITH_EDITOR
        // Unlike the primary-view window tiles this includes off-screen openings.
        // Build once with the scene snapshot, in coordinates relative to the grid.
        void BuildWindowGrid()
        {
            if (!bEnvironmentDetail || Windows.IsEmpty() || Windows.Num() > 16384) { return; }
            TArray<FBox> Bounds;
            FBox Total(ForceInit);
            for (const auto& G : Windows)
            {
                const FVector Radius = G.Along.GetAbs() + G.Up.GetAbs() + G.Normal.GetAbs() * 28.0 + FVector(1.);
                Bounds.Emplace(G.Center - Radius, G.Center + Radius);
                Total += Bounds.Last();
            }
            TArray<FVector4f> Index;
            PackGrid(Bounds, Total, WindowOrigin, Index);
            WindowData.Reserve(Windows.Num() * 4 + Index.Num());
            for (const auto& G : Windows)
            {
                WindowData.Emplace(FVector3f(G.Center - WindowOrigin), float(G.Panes));
                WindowData.Emplace(FVector3f(G.Along.GetSafeNormal()), float(G.Along.Size()));
                WindowData.Emplace(FVector3f(G.Up.GetSafeNormal()), float(G.Up.Size()));
                WindowData.Emplace(FVector3f(G.Normal.GetSafeNormal()), float(G.Normal.Size() * (G.Grille.X != 0.f ? G.Grille.Z + 2.f : 28.f)));
            }
            WindowData.Append(Index);
        }
#endif
    };

    struct FLocalRow
    {
        FVector Start;
        FVector HalfSize;
        double Step;
        int32 Count;
        bool bAlongY;
        FVector2D PhysicalSection;
    };

    struct FBinding
    {
        TWeakObjectPtr<UStaticMeshComponent> Component;
        TWeakObjectPtr<UStaticMesh> Mesh;
        FTransform Transform;
        bool bVisible;
    };

    struct FLevel
    {
        bool bEnvironmentDetail = false;
        TMap<FString, TArray<FLocalRow>> Profiles;
        TMap<FString, TArray<FToonWindowPlane>> Windows;
        TArray<FBinding> Bindings;
        FName Package;
        int32 Actors = -1;
        uint32 Revision = 0;
        bool bPublished = false;
    };

    static TMap<const FSceneInterface*, FLevel> GameLevels;
    static TMap<const FSceneInterface*, FSnapshot> RenderLevels;
    static uint32 Revision = 1;
    static FAutoConsoleCommand Refresh(TEXT("r.Toon.Structure.Refresh"),
        TEXT("Rescan registered mesh profiles on the next view."),
        FConsoleCommandDelegate::CreateLambda([]() { ++Revision; }));
    static TAutoConsoleVariable<int32> AutoLevel(TEXT("r.Toon.Structure.Level"), 1,
        TEXT("Enable automatic structure rows on maps explicitly listed in Engine.ini."), ECVF_RenderThreadSafe);

    static void ReadProfiles(FLevel& Level)
    {
        TArray<FString> Lines;
        const FString Section = TEXT("Toon.Structure ") + UWorld::RemovePIEPrefix(Level.Package.ToString());
        Level.bEnvironmentDetail = false;
        GConfig->GetBool(*Section, TEXT("EnvironmentDetail"), Level.bEnvironmentDetail, GEngineIni);
        Level.Windows.Reset();
        if (Level.bEnvironmentDetail) { GConfig->GetArray(*Section, TEXT("Window"), Lines, GEngineIni); }
        for (const FString& Line : Lines)
        {
            TArray<FString> F;
            Line.ParseIntoArrayWS(F);
            // Optional suffix for a repeated screen on a solid backing: U|V pitch width relief.
            const bool bGrille = F.Num() == 12;
            double V[9]{};
            bool Valid = (F.Num() == 8 || (bGrille && (F[8] == TEXT("U") || F[8] == TEXT("V")))) && (F[1] == TEXT("+X") || F[1] == TEXT("-X") || F[1] == TEXT("+Y") || F[1] == TEXT("-Y"));
            for (int32 I = 0; Valid && I < (bGrille ? 9 : 6); ++I)
            {
                const FString& Field = F[I < 6 ? I + 2 : I + 3];
                Valid = Field.IsNumeric() && LexTryParseString(V[I], *Field) && FMath::IsFinite(V[I]) && FMath::Abs(V[I]) <= 1.e6;
            }
            if (Valid && bGrille)
            {
                const double Span = 2. * (F[8] == TEXT("U") ? V[3] : V[4]);
                Valid = V[5] >= 3 && V[6] > V[7] && V[7] > 0 && V[8] >= 0.5 && V[8] <= 15.
                    && (V[5] - 1) * V[6] + V[7] <= Span && V[5] * V[6] >= 0.6 * Span;
            }
            if (!Valid || V[3] <= 0 || V[4] <= 0 || V[5] < 2 || V[5] > 256 || V[5] != int32(V[5]))
            {
                UE_LOG(LogToonVSMReceiver, Warning, TEXT("Skipping invalid window group %s"), *Line);
                continue;
            }
            const bool X = F[1][1] == 'X';
            FToonWindowPlane Opening{
                FVector(V[0], V[1], V[2]), (X ? FVector::YAxisVector : FVector::XAxisVector) * V[3],
                FVector::ZAxisVector * V[4], (X ? FVector::XAxisVector : FVector::YAxisVector) * (F[1][0] == '-' ? -1. : 1.), int32(V[5])};
            if (bGrille)
            {
                Opening.Grille = FVector3f(float(F[8] == TEXT("U") ? V[6] : -V[6]), float(V[7]), float(V[8]));
                Opening.Grille.X /= float(F[8] == TEXT("U") ? V[3] : V[4]);
                Opening.Grille.Y /= float(F[8] == TEXT("U") ? V[3] : V[4]);
            }
            Level.Windows.FindOrAdd(F[0]).Add(Opening);
        }
        Lines.Reset();
        GConfig->GetArray(*Section, TEXT("Row"), Lines, GEngineIni);
        for (const FString& Line : Lines)
        {
            TArray<FString> Fields;
            Line.ParseIntoArrayWS(Fields);
            double Values[10]{};
            const bool bSection = Fields.Num() == 12;
            bool bValid = (Fields.Num() == 10 || bSection) && (Fields[1] == TEXT("X") || Fields[1] == TEXT("Y"));
            for (int32 I = 0; bValid && I < Fields.Num() - 2; ++I)
            {
                bValid = Fields[I+2].IsNumeric() && LexTryParseString(Values[I], *Fields[I+2])
                    && FMath::IsFinite(Values[I]) && FMath::Abs(Values[I]) <= 1.e6;
            }
            if (!bValid || Values[3] <= 0 || Values[4] <= 0 || Values[5] <= 0 || Values[6] < 1 || Values[6] > 4096
                || Values[6] != int32(Values[6]) || Values[7] <= 2 * Values[3]
                || (bSection && (Values[8] <= 0 || Values[9] <= 0 || Values[8] > Values[3] || Values[9] > Values[4])))
            {
                UE_LOG(LogToonVSMReceiver, Warning, TEXT("Skipping invalid structure row %s"), *Line);
                continue;
            }
            Level.Profiles.FindOrAdd(Fields[0]).Add(FLocalRow{
                FVector(Values[0], Values[1], Values[2]), FVector(Values[3], Values[4], Values[5]),
                Values[7], int32(Values[6]), Fields[1] == TEXT("Y"),
                bSection ? FVector2D(Values[8], Values[9]) : FVector2D(Values[3], Values[4])});
        }
    }

    static bool Visible(const UStaticMeshComponent& Component, bool bGame)
    {
        return Component.IsRegistered() && Component.IsVisible()
            && (!bGame || (!Component.bHiddenInGame && !Component.GetOwner()->IsHidden()));
    }

    static void Scan(FLevel& Level, UWorld& World)
    {
        Level.Bindings.Reset();
        Level.Actors = World.GetActorCount();
        for (TActorIterator<AActor> It(&World); It; ++It)
        {
            TInlineComponentArray<UStaticMeshComponent*> Components(*It);
            for (UStaticMeshComponent* Component : Components)
            {
                UStaticMesh* Mesh = Component->GetStaticMesh();
                if (Mesh && !Component->IsA<UInstancedStaticMeshComponent>() && !Component->IsA<USplineMeshComponent>()
                    && (Level.Profiles.Contains(Mesh->GetPathName()) || Level.Windows.Contains(Mesh->GetPathName())))
                {
                    Level.Bindings.Add(FBinding{Component, Mesh, Component->GetComponentTransform(), Visible(*Component, World.IsGameWorld())});
                }
            }
        }
    }

    static FSnapshot MakeSnapshot(const FLevel& Level)
    {
        FSnapshot Result;
        Result.bEnvironmentDetail = Level.bEnvironmentDetail;
        int32 Rods = 0;
        TMultiMap<const AActor*, int32> ActorRows;
        TArray<const UStaticMeshComponent*> RowComponents;
        TArray<const AActor*> WindowOwners;
        for (const FBinding& Binding : Level.Bindings)
        {
            if (!Binding.bVisible) { continue; }
            const FTransform& Transform = Binding.Transform;
            const FVector Scale = Transform.GetScale3D();
            if (Scale.GetAbs().GetMin() < 1.e-4 || Transform.ContainsNaN()) { continue; }
            const FString Path = Binding.Mesh->GetPathName();
            if (const auto* Groups = Level.Windows.Find(Path))
            {
                // A moving instance or an unrelated visibility change must not
                // redraw the strokes. Avoid the PIE world prefix and view indices.
                const AActor* Owner = Binding.Component->GetOwner();
                const uint32 InstanceSeed = FCrc::StrCrc32(*Binding.Component->GetName(),
                    Owner ? FCrc::StrCrc32(*Owner->GetName()) : 0u);
                for (const FToonWindowPlane& G : *Groups)
                {
                    Result.Windows.Add(FToonWindowPlane{Transform.TransformPosition(G.Center),
                        Transform.TransformVector(G.Along), Transform.TransformVector(G.Up),
                        Transform.TransformVector(G.Normal), G.Panes});
                    Result.Windows.Last().Grille = G.Grille;
                    Result.Windows.Last().SketchSeed = FCrc::MemCrc32(&G.Center, sizeof(G.Center), InstanceSeed) & 0x00ffffffu;
                    WindowOwners.Add(Owner);
                }
            }
            const auto* Profile = Level.Profiles.Find(Path);
            if (!Profile) { continue; }
            for (const FLocalRow& Local : *Profile)
            {
                if (Result.Rows.Num() >= TOON_VSM_MAX_ROWS)
                {
                    UE_LOG(LogToonVSMReceiver, Warning, TEXT("Level exceeds %d structure rows, disabling automatic rows."), TOON_VSM_MAX_ROWS);
                    Result.Rows.Reset();
                    return Result;
                }
                // Reflection changes the run direction. The other axis signs
                // are chosen by the camera in GetToonVSMFaces.
                const double U = Local.bAlongY ? Scale.Y : Scale.X;
                const double V = Local.bAlongY ? Scale.X : Scale.Y;
                const double Yaw = (Local.bAlongY ? 90.0 : 0.0) + (U < 0 ? 180.0 : 0.0);
                FRow& Row = Result.Rows.AddDefaulted_GetRef();
                Row.Center = Transform.TransformPosition(Local.Start);
                Row.Rotation = Transform.GetRotation() * FRotator(0, Yaw, 0).Quaternion();
                Row.Count = Local.Count;
                Row.HalfSize = FVector3f(Local.HalfSize * FVector(U, V, Scale.Z).GetAbs());
                Row.PhysicalSection = FVector2f(Local.PhysicalSection.X * FMath::Abs(U), Local.PhysicalSection.Y * FMath::Abs(V));
                Row.Spacing = float(Local.Step * FMath::Abs(U));
                Rods += Row.Count;
                if (!Level.Windows.IsEmpty())
                {
                    ActorRows.Add(Binding.Component->GetOwner(), Result.Rows.Num() - 1);
                    RowComponents.Add(Binding.Component.Get());
                }
            }
        }
        // Match only a parallel run spanning this opening on the same actor.
        // This permits the lip and handrail to join the distant facade without
        // broadly relaxing the z test for wires, trees or unrelated balconies.
        for (int32 I = 0; I < Result.Windows.Num(); ++I)
        {
            auto& G = Result.Windows[I];
            if (!WindowOwners[I] || G.Grille.X != 0.f) { continue; }
            for (auto It = ActorRows.CreateConstKeyIterator(WindowOwners[I]); It; ++It)
            {
                const FRow& Row = Result.Rows[It.Value()];
                const FVector Run = Row.Rotation.GetAxisX();
                const double HalfRun = 0.5 * (Row.Count - 1) * Row.Spacing;
                const FVector Delta = Row.Center + HalfRun * Run - G.Center;
                const double Front = FVector::DotProduct(Delta, G.Normal) / G.Normal.SizeSquared();
                const double Height = G.Up.Size();
                const double Z = FVector::DotProduct(Delta, G.Up) / Height;
                if (Front < 30 || Front > 160 || FMath::Abs(FVector::DotProduct(Run, G.Along.GetSafeNormal())) < 0.995
                    || FMath::Abs(FVector::DotProduct(Row.Rotation.GetAxisZ(), G.Up)) < 0.995 * Height
                    || FMath::Abs(FVector::DotProduct(Delta, G.Along.GetSafeNormal())) + 0.9 * G.Along.Size() > HalfRun
                    || FMath::Abs(Z - Row.HalfSize.Z + Height) > 0.3 * Height || Z >= 0.) { continue; }
                if (G.Balcony.X == 0.f || Front < G.Balcony.X)
                {
                    G.Balcony = FVector2f(float(Front), float((Z + Row.HalfSize.Z) / Height));
                    G.BalconyRow = It.Value() + 1;
                }
            }
            if (!G.BalconyRow) { continue; }
            // Bind returns to the SAME railing component as the selected front.
            // An actor can own several stacked balconies, or unrelated fences.
            const int32 FrontIndex = int32(G.BalconyRow) - 1;
            const FRow& FrontRow = Result.Rows[FrontIndex];
            const FVector FrontEnds[] = {FrontRow.Center, FrontRow.Center +
                FrontRow.Rotation.GetAxisX() * ((FrontRow.Count - 1) * FrontRow.Spacing)};
            const FVector Vertical = G.Up.GetSafeNormal();
            for (auto It = ActorRows.CreateConstKeyIterator(WindowOwners[I]); It; ++It)
            {
                const int32 J = It.Value();
                if (J == FrontIndex || RowComponents[J] != RowComponents[FrontIndex]) { continue; }
                const FRow& Side = Result.Rows[J];
                const FVector Run = Side.Rotation.GetAxisX();
                if (Side.Count < 2 || FMath::Abs(Run.Dot(G.Normal.GetSafeNormal())) < 0.995
                    || FMath::Abs(Side.Rotation.GetAxisZ().Dot(Vertical)) < 0.995
                    || FMath::Abs(Side.HalfSize.Z - FrontRow.HalfSize.Z) > 0.1f * FrontRow.HalfSize.Z) { continue; }
                const FVector Last = Side.Center + Run * ((Side.Count - 1) * Side.Spacing);
                const FVector Tip = Run.Dot(G.Normal) > 0 ? Last : Side.Center;
                const FVector Back = Run.Dot(G.Normal) > 0 ? Side.Center : Last;
                const double X = (Tip - G.Center).Dot(G.Along) / G.Along.SizeSquared();
                const double BackDepth = (Back - G.Center).Dot(G.Normal) / G.Normal.SizeSquared();
                const double Reach = 1.65 * FMath::Max(Side.Spacing, FrontRow.Spacing);
                if (FMath::Abs(X) <= 1. || FMath::Abs(X) > 1.5 || BackDepth < -5. || BackDepth > 0.5 * G.Balcony.X
                    || FMath::Abs((Tip - FrontRow.Center).Dot(Vertical)) > 0.1 * FrontRow.HalfSize.Z
                    || FMath::Min(FVector::Distance(Tip, FrontEnds[0]), FVector::Distance(Tip, FrontEnds[1])) > Reach) { continue; }
                const int32 Which = X > 0 ? 1 : 0;
                G.ReturnRows[Which] = J + 1;
                G.ReturnX[Which] = float(X);
            }
            G.ReturnBottom = G.Balcony.Y - 2.f * FrontRow.HalfSize.Z / float(G.Up.Size());
        }
        Result.BuildGrid();
#if WITH_EDITOR
        Result.BuildWindowGrid();
#endif
        UE_LOG(LogToonVSMReceiver, Verbose, TEXT("Toon window groups: %d"), Result.Windows.Num());
        UE_LOG(LogToonVSMReceiver, Verbose, TEXT("Level structures: %d components, %d rows, %d rods, environment detail %d"),
            Level.Bindings.Num(), Result.Rows.Num(), Rods, int32(Result.bEnvironmentDetail));
        return Result;
    }

    static TWeakObjectPtr<UWorld> Owner;
    static const FSceneInterface* OwnerScene = nullptr;
    static FSnapshot Manual;
    static TAutoConsoleVariable<int32> Mode(TEXT("r.Toon.Structure.VSM"), -1,
        TEXT("-1: level default, 0: native, 1: representative faces with native sampling, 3: representative faces with light-facing sampling."),
        ECVF_RenderThreadSafe);

    static TAutoConsoleVariable<int32> Shading(TEXT("r.Toon.Structure.Shading"), -1,
        TEXT("-1 level default, 0 native, 1 grade visible bar faces, 2 show structure IDs, 3 show face response and blend."), ECVF_RenderThreadSafe);
    static TAutoConsoleVariable<float> FullPixels(TEXT("r.Toon.Structure.FullPixels"), 2.f,
        TEXT("Full representative diffuse below this projected width in render pixels."), ECVF_RenderThreadSafe);
    static TAutoConsoleVariable<float> FadePixels(TEXT("r.Toon.Structure.FadePixels"), 5.f,
        TEXT("Return to surface diffuse at this projected width in render pixels."), ECVF_RenderThreadSafe);

    static void Configure(const TArray<FString>& Args, UWorld* World)
    {
        if (!World || !World->Scene)
        {
            return;
        }
        const bool bClear = Args.Num() == 1 && Args[0].Equals(TEXT("clear"), ESearchCase::IgnoreCase);
        FRow Row{};
        if (!bClear)
        {
            double V[11]{};
            bool bValid = Args.Num() == UE_ARRAY_COUNT(V);
            for (int32 Index = 0; bValid && Index < Args.Num(); ++Index)
            {
                bValid = Args[Index].IsNumeric() && LexTryParseString(V[Index], *Args[Index])
                    && FMath::IsFinite(V[Index]) && FMath::Abs(V[Index]) <= 1.e9;
            }
            if (!bValid || V[6] <= 0 || V[7] <= 0 || V[8] <= 0 || V[9] < 1 || V[9] > 4096
                || V[9] != FMath::FloorToDouble(V[9]) || (V[9] > 1 && V[10] <= 2 * V[6]))
            {
                UE_LOG(LogToonVSMReceiver, Warning, TEXT("Expected first center XYZ, pitch yaw roll, half extents UVAxis, count, spacing along U (cm)."));
                return;
            }
            Row.Center = FVector(V[0], V[1], V[2]);
            Row.Rotation = FRotator(V[3], V[4], V[5]).Quaternion();
            Row.HalfSize = FVector3f(float(V[6]), float(V[7]), float(V[8]));
            Row.PhysicalSection = FVector2f(Row.HalfSize.X, Row.HalfSize.Y);
            Row.Count = int32(V[9]);
            Row.Spacing = Row.Count > 1 ? float(V[10]) : 1.0f;
        }
        ENQUEUE_RENDER_COMMAND(ConfigureToonVSMRow)(
            [WeakWorld = TWeakObjectPtr<UWorld>(World), Target = World->Scene, Row, bClear](FRHICommandListImmediate&)
            {
                auto& Rows = Manual.Rows;
                if (Owner != WeakWorld || OwnerScene != Target || bClear)
                {
                    Rows.Reset();
                    Owner = WeakWorld;
                    OwnerScene = Target;
                }
                if (!bClear)
                {
                    if (Rows.Num() >= TOON_VSM_MAX_ROWS)
                    {
                        UE_LOG(LogToonVSMReceiver, Warning, TEXT("Toon VSM row limit reached. Clear before reloading."));
                        return;
                    }
                    Rows.Add(Row);
                }
                Manual.BuildGrid();
                UE_LOG(LogToonVSMReceiver, Display, TEXT("Toon VSM rows: %d"), Rows.Num());
            });
    }

    static FAutoConsoleCommandWithWorldAndArgs RowCommand(TEXT("r.Toon.Structure.VSM.Row"),
        TEXT("clear, or append: X Y Z Pitch Yaw Roll HalfU HalfV HalfAxis Count SpacingU. One test world at a time."),
        FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Configure), ECVF_Cheat);
}

void UpdateToonStructureLevel(UWorld& World)
{
    using namespace ToonVSMReceiver;
    if ((!World.IsGameWorld() && World.WorldType != EWorldType::Editor) || !World.Scene) { return; }
    FLevel& Level = GameLevels.FindOrAdd(World.Scene);
    const FName Package = World.GetPackage()->GetFName();
    bool bScan = Level.Package != Package || Level.Revision != Revision;
    if (bScan)
    {
        Level.Package = Package;
        Level.Revision = Revision;
        Level.Profiles.Reset();
        ReadProfiles(Level);
    }
    if (Level.Profiles.IsEmpty() && !Level.bEnvironmentDetail)
    {
        if (Level.bPublished) { ReleaseToonStructureLevel(World.Scene); }
        return;
    }

    bool bChanged = false;
    bScan |= Level.Actors != World.GetActorCount();
    if (!bScan)
    {
        for (FBinding& Binding : Level.Bindings)
        {
            UStaticMeshComponent* Component = Binding.Component.Get();
            if (!Component || !Binding.Mesh.IsValid() || Component->GetStaticMesh() != Binding.Mesh.Get() || !Component->GetOwner())
            {
                bScan = true;
                break;
            }
            const bool bVisible = Visible(*Component, World.IsGameWorld());
            if (Binding.bVisible != bVisible || !Binding.Transform.Equals(Component->GetComponentTransform()))
            {
                Binding.Transform = Component->GetComponentTransform();
                Binding.bVisible = bVisible;
                bChanged = true;
            }
        }
    }
    if (!bScan && !bChanged) { return; }
    if (bScan)
    {
        if (Level.Profiles.IsEmpty() && Level.Windows.IsEmpty())
        {
            Level.Bindings.Reset();
            Level.Actors = World.GetActorCount();
        }
        else { Scan(Level, World); }
    }
    Level.bPublished = true;
    ENQUEUE_RENDER_COMMAND(PublishToonStructures)(
        [Target = World.Scene, Data = MakeSnapshot(Level)](FRHICommandListImmediate&) mutable
        {
            RenderLevels.Add(Target, MoveTemp(Data));
        });
}

void ReleaseToonStructureLevel(const FSceneInterface* Scene)
{
    if (ToonVSMReceiver::GameLevels.Remove(Scene))
    {
        ENQUEUE_RENDER_COMMAND(ReleaseToonStructures)(
            [Scene](FRHICommandListImmediate&) { ToonVSMReceiver::RenderLevels.Remove(Scene); });
    }
}


// Screen-space detail works even when no analytic row projects into this view.
// Resolve the map on the game thread only. Never read a UWorld from the render thread.
bool IsToonEnvironmentDetailEnabled(const FViewInfo& View)
{
    using namespace ToonVSMReceiver;
    if (!AutoLevel.GetValueOnRenderThread() || !View.Family || View.bIsSceneCapture
        || View.bIsReflectionCapture || !View.IsPerspectiveProjection()) { return false; }
    const int32 Setting = Shading.GetValueOnRenderThread();
    if (Setting != -1 && Setting != 1) { return false; }
    const auto* Scene = View.Family->Scene;
    if (Scene == OwnerScene && !Manual.Rows.IsEmpty() && Owner.IsValid(true, true)) { return false; }
    const FSnapshot* Snapshot = RenderLevels.Find(Scene);
    return Snapshot && Snapshot->bEnvironmentDetail;
}

#if WITH_EDITOR
TConstArrayView<FVector4f> GetToonMirrorWindowGrid(const FViewInfo& View, FVector3f& Origin, uint32& Header)
{
    if (IsToonEnvironmentDetailEnabled(View))
    {
        const auto& Data = ToonVSMReceiver::RenderLevels.FindChecked(View.Family->Scene);
        Origin = FVector3f(Data.WindowOrigin + View.ViewMatrices.GetPreViewTranslation());
        Header = Data.WindowData.IsEmpty() ? 0u : uint32(Data.Windows.Num()) * 4u;
        return Data.WindowData;
    }
    return {};
}
#endif

TConstArrayView<FToonWindowPlane> GetToonWindowPlanes(const FViewInfo& View)
{
    if (IsToonEnvironmentDetailEnabled(View))
    {
        return ToonVSMReceiver::RenderLevels.FindChecked(View.Family->Scene).Windows;
    }
    return {};
}

const FToonStructureView* FindToonStructureView(FRDGBuilder& GraphBuilder, const FViewInfo& View)
{
    const auto* Frame = GraphBuilder.Blackboard.Get<FToonStructureFrame>();
    return Frame ? Frame->Views.Find(&View) : nullptr;
}

static FToonStructureView* GetOrUploadStructure(FRDGBuilder& GraphBuilder, const FViewInfo& View)
{
    using namespace ToonVSMReceiver;
    if (!View.IsPerspectiveProjection() || !View.Family) { return nullptr; }
    const auto* Scene = View.Family->Scene;
    const bool bManual = Scene == OwnerScene && !Manual.Rows.IsEmpty() && Owner.IsValid(true, true);
    const FSnapshot* Snapshot = bManual ? &Manual : (AutoLevel.GetValueOnRenderThread() ? RenderLevels.Find(Scene) : nullptr);
    if (!Snapshot || Snapshot->Rows.IsEmpty()) { return nullptr; }
    const auto& Rows = Snapshot->Rows;
    int32 VSM = Mode.GetValueOnRenderThread();
    int32 Diffuse = Shading.GetValueOnRenderThread();
    if (VSM == -1) { VSM = bManual ? 0 : 3; }
    if (Diffuse == -1) { Diffuse = bManual ? 0 : 1; }
    if (VSM != 1 && VSM != 3) { VSM = 0; }
    if (Diffuse < 1 || Diffuse > 3) { Diffuse = 0; }
    if (!VSM && !Diffuse) { return nullptr; }

    // One upload per view, shared across page marking, all projections and box batches.
    auto& Views = GraphBuilder.Blackboard.GetOrCreate<FToonStructureFrame>().Views;
    if (auto* Existing = Views.Find(&View))
    {
        return Existing;
    }
    TArray<FVector4f, TInlineAllocator<TOON_STRUCTURE_LINEAR_ROWS * 4>> Data;
    Data.Reserve(Rows.Num() * 4 + Snapshot->Grid.Num());
    for (const FRow& Row : Rows)
    {
        const FVector3f Center(Row.Center + View.ViewMatrices.GetPreViewTranslation());
        Data.Add(FVector4f(Center, float(Row.Count)));
        Data.Add(FVector4f(FVector3f(Row.Rotation.GetAxisX()), Row.HalfSize.X));
        Data.Add(FVector4f(FVector3f(Row.Rotation.GetAxisY()), Row.HalfSize.Y));
        Data.Add(FVector4f(FVector3f(Row.Rotation.GetAxisZ()) * Row.Spacing, Row.HalfSize.Z));
    }
    if (!Snapshot->Grid.IsEmpty())
    {
        const int32 Header = Data.Num();
        Data.Append(Snapshot->Grid);
        Data[Header] = FVector4f(FVector3f(Snapshot->Origin + View.ViewMatrices.GetPreViewTranslation()), Snapshot->Grid[0].W);
    }
    FToonStructureView& Entry = Views.Add(&View);
    auto& Out = Entry.Receivers;
    Out.ToonVSMRowCount = Rows.Num();
    Out.ToonVSMMode = uint32(VSM);
    Out.ToonStructureRows = GraphBuilder.CreateSRV(CreateStructuredBuffer(
        GraphBuilder, TEXT("DeferredToon.StructureRows"), MakeConstArrayView(Data)));
    Entry.Shading = uint32(Diffuse);
    if (Diffuse == 1)
    {
        TArray<FVector2f> Section;
        Section.Reserve(Rows.Num());
        for (const FRow& Row : Rows) { Section.Add(Row.PhysicalSection); }
        ProjectToonCoverage(View, Entry, MakeConstArrayView(Data), MakeConstArrayView(Section));
#if WITH_EDITOR
        Entry.PhysicalSections = MoveTemp(Section);
#endif
    }
    Entry.WidthRange.X = FMath::Max(0.01f, FullPixels.GetValueOnRenderThread());
    Entry.WidthRange.Y = FMath::Max(Entry.WidthRange.X + 0.01f, FadePixels.GetValueOnRenderThread());
    return &Entry;
}

FToonStructureView* PrepareToonStructureLighting(FRDGBuilder& GraphBuilder, const FViewInfo& View)
{
    auto* Entry = GetOrUploadStructure(GraphBuilder, View);
    return Entry && Entry->Shading ? Entry : nullptr;
}

void SetupToonVSMReceivers(FRDGBuilder& GraphBuilder, FToonVSMReceiverParameters& Out, const FViewInfo& View, bool bOpaque)
{
    if (bOpaque && ToonVSMReceiver::Mode.GetValueOnRenderThread() != 0)
    {
        if (const auto* Entry = GetOrUploadStructure(GraphBuilder, View); Entry && Entry->Receivers.ToonVSMMode)
        {
            Out = Entry->Receivers;
            return;
        }
    }
    Out.ToonVSMRowCount = 0;
    Out.ToonVSMMode = 0;
    Out.ToonStructureRows = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(FVector4f)));
}
