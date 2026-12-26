#include "DeferredToonBVH.h"
#include "Algo/Partition.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "MeshDescription.h"

namespace ToonBVHBuilder
{
using FData = FToonBVHSnapshot;
struct FItem
{
    FBox3f Box;
    int32 Index;
};

// Bin centroids along each axis, minimizing surface area times primitive count.
static int32 Split(TArrayView<FItem> Items)
{
    constexpr int32 N = 12;
    FBox3f Centers(ForceInit);
    for (const auto& I : Items)
    {
        Centers += I.Box.GetCenter();
    }
    float Best = MAX_flt;
    int32 Axis = -1;
    float Plane = 0;
    for (int32 K = 0; K < 3; ++K)
    {
        const float Span = Centers.GetSize()[K];
        if (Span < 1.e-5f)
        {
            continue;
        }
        struct FBin
        {
            FBox3f Box{ForceInit};
            int32 Count = 0;
        };
        FBin Bins[N];
        for (const auto& I : Items)
        {
            FBin& B = Bins[FMath::Clamp(int32((I.Box.GetCenter()[K] - Centers.Min[K]) * N / Span), 0, N - 1)];
            B.Box += I.Box;
            ++B.Count;
        }
        float Costs[N] = {};
        FBin L, R;
        auto Accumulate = [](FBin& Side, const FBin& B) {
            if (B.Count)
            {
                Side.Box += B.Box;
                Side.Count += B.Count;
            }
            const auto D = Side.Box.GetSize();
            return (D.X * D.Y + D.Y * D.Z + D.Z * D.X) * Side.Count;
        };
        for (int32 I = 0; I < N - 1; ++I)
        {
            Costs[I] = Accumulate(L, Bins[I]);
        }
        for (int32 I = N - 1; I > 0; --I)
        {
            const float Cost = Costs[I - 1] + Accumulate(R, Bins[I]);
            if (Cost < Best && R.Count > 0 && R.Count < Items.Num())
            {
                Axis = K;
                Best = Cost;
                Plane = Centers.Min[K] + Span * I / N;
            }
        }
    }
    if (Axis >= 0)
    {
        const int32 Mid = Algo::Partition(Items, [&](const FItem& I) { return I.Box.GetCenter()[Axis] < Plane; });
        if (Mid > 0 && Mid < Items.Num())
        {
            return Mid;
        }
    }
    return Items.Num() / 2;
}

static int32 Emit(FData& Data, TArrayView<FItem> Items, const TArray<FData::FTriangle>* Triangles, int32 Level = 0)
{
    const int32 Root = Data.Nodes.AddDefaulted();
    FBox3f Box(ForceInit);
    for (const FItem& I : Items)
    {
        Box += I.Box;
    }
    uint32 Payload = 0;
    if (Items.Num() <= (Triangles ? 4 : 1))
    {
        if (Triangles)
        {
            Payload = (uint32(Data.Triangles.Num()) << 3) | uint32(Items.Num());
            for (const auto& I : Items)
            {
                Data.Triangles.Add((*Triangles)[I.Index]);
            }
        }
        else
        {
            Payload = uint32(Items[0].Index + 1);
        }
    }
    else
    {
        const int32 Mid = Level < 32 ? Split(Items) : Items.Num() / 2;
        Emit(Data, Items.Left(Mid), Triangles, Level + 1);
        Emit(Data, Items.RightChop(Mid), Triangles, Level + 1);
    }
    Box = Box.ExpandBy(0.01f);
    Data.Nodes[Root] = {Box.Min, Payload, Box.Max, uint32(Data.Nodes.Num())};
    return Root;
}

static int32 AddMesh(FData& Data, UStaticMesh* Mesh, const TArray<uint8>& Include)
{
    if (Mesh->IsCompiling() || Mesh->GetNumSourceModels() == 0)
    {
        return INDEX_NONE;
    }
    const FMeshDescription* Desc = Mesh->GetMeshDescription(0);
    if (!Desc || Desc->IsEmpty())
    {
        return INDEX_NONE;
    }
    const FStaticMeshSourceModel* Model = &Mesh->GetSourceModel(0);
    if (Mesh->IsHiResMeshDescriptionValid())
    {
        const FMeshDescription* Hi = Mesh->GetHiResMeshDescription();
        if (Hi && !Hi->IsEmpty() && Hi->PolygonGroups().Num() <= Desc->PolygonGroups().Num())
        {
            Desc = Hi;
            Model = &Mesh->GetHiResSourceModel();
        }
    }
    const FVector3f Scale(Model->BuildSettings.BuildScale3D);
    TArray<int32> Slots;
    Slots.Init(INDEX_NONE, Desc->PolygonGroups().GetArraySize());
    const auto Names = Desc->PolygonGroupAttributes().GetAttributesRef<FName>(TEXT("ImportedMaterialSlotName"));
    for (FPolygonGroupID Group : Desc->PolygonGroups().GetElementIDs())
    {
        int32 Slot = Names.IsValid() ? Mesh->GetMaterialIndexFromImportedMaterialSlotName(Names[Group]) : INDEX_NONE;
        if (Slot == INDEX_NONE)
        {
            Slot = Group.GetValue();
        }
        if (Include.IsValidIndex(Slot) && Include[Slot])
        {
            Slots[Group.GetValue()] = Slot;
        }
    }
    TArray<FItem> Items;
    TArray<FData::FTriangle> Tris;
    for (FTriangleID Id : Desc->Triangles().GetElementIDs())
    {
        const int32 Slot = Slots[Desc->GetTrianglePolygonGroup(Id).GetValue()];
        if (Slot < 0)
        {
            continue;
        }
        const auto V = Desc->GetTriangleVertices(Id);
        const FVector3f A = Desc->GetVertexPosition(V[0]) * Scale, B = Desc->GetVertexPosition(V[1]) * Scale,
                        C = Desc->GetVertexPosition(V[2]) * Scale;
        if (FVector3f::CrossProduct(B - A, C - A).SizeSquared() < 1.e-12f)
        {
            continue;
        }
        FBox3f Box(A, A);
        Box += B;
        Box += C;
        Items.Add(FItem{Box, Tris.Add(FData::FTriangle{A, uint32(Slot), B - A, 0, C - A, 0})});
    }
    return Items.IsEmpty() ? INDEX_NONE : Emit(Data, Items, &Tris);
}

static TWeakObjectPtr<UWorld> Owner;
static void Clear()
{
    Owner.Reset();
    SetDeferredToonBVH(nullptr, nullptr);
}

static void Build(const TArray<FString>& Args, UWorld* World)
{
    if (!Args.IsEmpty() && Args[0].Equals(TEXT("clear"), ESearchCase::IgnoreCase))
    {
        Clear();
        return;
    }
    if (!World || !World->Scene)
    {
        return;
    }
    const double Start = FPlatformTime::Seconds();
    auto Data = MakeUnique<FData>();
    struct FVariant
    {
        TArray<uint8> Include;
        int32 Root;
    };
    TMap<UStaticMesh*, TArray<FVariant>> Cache;
    TArray<FItem> Objects;
    int32 Skipped = 0;
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (It->IsHidden() || It->IsTemporarilyHiddenInEditor())
        {
            continue;
        }
        TInlineComponentArray<UStaticMeshComponent*> Components(*It);
        for (auto* Component : Components)
        {
            UStaticMesh* Mesh = Component->GetStaticMesh();
            if (!Mesh || !Component->IsRegistered() || !Component->IsVisible() || Component->bHiddenInGame ||
                !Component->bVisibleInRayTracing || Component->IsA<USplineMeshComponent>())
            {
                ++Skipped;
                continue;
            }
            TArray<uint8> Include;
            for (int32 K = 0; K < Component->GetNumMaterials(); ++K)
            {
                UMaterialInterface* Mat = Component->GetMaterial(K);
                Include.Add(Mat && Mat->GetBlendMode() == BLEND_Opaque && Mat->GetMaterial() && !Mat->GetMaterial()->bIsSky);
            }
            if (!Include.Contains(1))
            {
                ++Skipped;
                continue;
            }
            auto& Variants = Cache.FindOrAdd(Mesh);
            const auto* Found = Variants.FindByPredicate([&](const FVariant& V) { return V.Include == Include; });
            int32 Root = INDEX_NONE;
            if (Found)
            {
                Root = Found->Root;
            }
            else
            {
                Root = AddMesh(*Data, Mesh, Include);
                Variants.Add(FVariant{MoveTemp(Include), Root});
            }
            if (Root == INDEX_NONE)
            {
                ++Skipped;
                continue;
            }
            const auto& Node = Data->Nodes[Root];
            auto* ISM = Cast<UInstancedStaticMeshComponent>(Component);
            const int32 Count = ISM ? ISM->GetInstanceCount() : 1;
            for (int32 I = 0; I < Count; ++I)
            {
                FTransform Transform = Component->GetComponentTransform();
                if (ISM && !ISM->GetInstanceTransform(I, Transform, true))
                {
                    continue;
                }
                if (Transform.ContainsNaN() || Transform.GetScale3D().GetAbsMin() < 1.e-6)
                {
                    continue;
                }
                if (Objects.IsEmpty())
                {
                    Data->Anchor = Transform.GetTranslation();
                }
                Transform.AddToTranslation(-Data->Anchor);
                const FMatrix Inv = Transform.ToInverseMatrixWithScale();
                FData::FInstance Instance;
                Instance.Pad1 = Instance.Pad2 = 0;
                Instance.Root = Root;
                Instance.End = Node.Escape;
                for (int32 K = 0; K < 3; ++K)
                {
                    Instance.Inverse[K] = FVector4f(float(Inv.M[0][K]), float(Inv.M[1][K]), float(Inv.M[2][K]), float(Inv.M[3][K]));
                }
                const FBox Bounds = FBox(FVector(Node.Min), FVector(Node.Max)).TransformBy(Transform);
                Objects.Add(FItem{FBox3f(Bounds), Data->Instances.Add(Instance)});
            }
        }
    }
    if (Objects.IsEmpty())
    {
        Clear();
        UE_LOG(LogTemp, Warning, TEXT("ToonBVH: no valid opaque mesh instances"));
        return;
    }
    Data->Root = Emit(*Data, Objects, nullptr);
    UE_LOG(LogTemp, Display,
           TEXT("ToonBVH: %d meshes, %d instances, %d unique triangles, %d nodes, %d skipped components, %.2f MiB, build %.1f ms"),
           Cache.Num(), Data->Instances.Num(), Data->Triangles.Num(), Data->Nodes.Num(), Skipped,
           (Data->Nodes.Num() * sizeof(FData::FNode) + Data->Instances.Num() * sizeof(FData::FInstance) +
            Data->Triangles.Num() * sizeof(FData::FTriangle)) /
               1048576.,
           (FPlatformTime::Seconds() - Start) * 1000.);
    Owner = World;
    SetDeferredToonBVH(World->Scene, MoveTemp(Data));
}

static FAutoConsoleCommandWithWorldAndArgs BuildCommand(
    TEXT("Toon.BVH.Build"),
    TEXT("Snapshot current opaque static meshes for r.Toon.BVH. Rebuild after edits, or append clear to release."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Build), ECVF_Cheat);
}

void ShutdownToonBVHSnapshot()
{
    ToonBVHBuilder::Clear();
}

void CleanupToonBVHSnapshot(UWorld* World, bool, bool)
{
    if (ToonBVHBuilder::Owner.Get(true) == World)
    {
        ToonBVHBuilder::Clear();
    }
}
