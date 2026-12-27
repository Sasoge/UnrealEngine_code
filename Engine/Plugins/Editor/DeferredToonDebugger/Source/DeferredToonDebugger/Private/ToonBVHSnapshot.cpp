#include "DeferredToonBVH.h"
#include "Algo/Partition.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Engine/StaticMesh.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "StaticMeshCompiler.h"
#include "TextureCompiler.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"
#include "IMaterialBakingModule.h"
#include "MaterialBakingStructures.h"
#include "Math/Float16.h"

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

static int32 Emit(FData& Data, TArrayView<FItem> Items, const TArray<FData::FTriangle>* Triangles,
                  const TArray<FData::FRecord>* Attributes = nullptr, int32 Level = 0)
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
                if (Attributes)
                {
                    Data.TriangleAttributes.Add((*Attributes)[I.Index]);
                }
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
        Emit(Data, Items.Left(Mid), Triangles, Attributes, Level + 1);
        Emit(Data, Items.RightChop(Mid), Triangles, Attributes, Level + 1);
    }
    Box = Box.ExpandBy(0.01f);
    Data.Nodes[Root] = {Box.Min, Payload, Box.Max, uint32(Data.Nodes.Num())};
    return Root;
}

// Matches OctahedronToUnitVector. Signed encoding preserves exact axis normals on flat walls.
static uint32 PackNormal(const FVector3f& N)
{
    const FVector3f P = N / (FMath::Abs(N.X) + FMath::Abs(N.Y) + FMath::Abs(N.Z));
    const float X = P.Z < 0 ? FMath::CopySign(1.f - FMath::Abs(P.Y), P.X) : P.X;
    const float Y = P.Z < 0 ? FMath::CopySign(1.f - FMath::Abs(P.X), P.Y) : P.Y;
    return uint32(uint16(FMath::RoundToInt(X * 32767.f))) | (uint32(uint16(FMath::RoundToInt(Y * 32767.f))) << 16);
}

static int32 AddMesh(FData& Data, UStaticMesh* Mesh, const TArray<uint8>& Include, bool bStoreSurface = false)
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
    const FMeshBuildSettings& Settings = Model->BuildSettings;
    const FVector3f Scale(Settings.BuildScale3D);
    // Use per-corner normals, retaining hard edges and custom normals. Rebuild on a private
    // copy only when required by the asset's build settings or missing source normals.
    TUniquePtr<FMeshDescription> Rebuilt;
    if (bStoreSurface)
    {
        bool bInvalidNormals = false, bInvalidTangents = false;
        FStaticMeshOperations::HasInvalidVertexInstanceNormalsOrTangents(*Desc, bInvalidNormals, bInvalidTangents);
        if (Settings.bRecomputeNormals || bInvalidNormals)
        {
            Rebuilt = MakeUnique<FMeshDescription>(*Desc);
            if (Rebuilt->NeedsCompact())
            {
                FElementIDRemappings Remap;
                Rebuilt->Compact(Remap);
            }
            EComputeNTBsFlags Flags = EComputeNTBsFlags::Normals | EComputeNTBsFlags::BlendOverlappingNormals;
            if (Settings.bComputeWeightedNormals) { Flags |= EComputeNTBsFlags::WeightedNTBs; }
            if (Settings.bRemoveDegenerates) { Flags |= EComputeNTBsFlags::IgnoreDegenerateTriangles; }
            FStaticMeshOperations::ComputeTriangleTangentsAndNormals(*Rebuilt, Settings.bRemoveDegenerates ? THRESH_POINTS_ARE_SAME : 0.f);
            FStaticMeshOperations::ComputeTangentsAndNormals(*Rebuilt, Flags);
            Desc = Rebuilt.Get();
        }
    }
    TArray<int32> Slots;
    Slots.Init(INDEX_NONE, Desc->PolygonGroups().GetArraySize());
    const auto Names = Desc->PolygonGroupAttributes().GetAttributesRef<FName>(TEXT("ImportedMaterialSlotName"));
    int32 SectionIndex = 0;
    for (FPolygonGroupID Group : Desc->PolygonGroups().GetElementIDs())
    {
        int32 Slot = Names.IsValid() ? Mesh->GetMaterialIndexFromImportedMaterialSlotName(Names[Group]) : INDEX_NONE;
        if (Slot == INDEX_NONE)
        {
            Slot = Group.GetValue();
        }
        // Match FStaticMeshBuilder's LOD0 section overrides, including remapped imported slots.
        if (bStoreSurface && Mesh->GetSectionInfoMap().IsValidSection(0, SectionIndex))
        {
            const int32 ActualSlot = Mesh->GetSectionInfoMap().Get(0, SectionIndex).MaterialIndex;
            Slot = ActualSlot;
        }
        ++SectionIndex;
        if (Include.IsValidIndex(Slot) && Include[Slot])
        {
            Slots[Group.GetValue()] = Slot;
        }
    }
    TArray<FItem> Items;
    TArray<FData::FTriangle> Tris;
    TArray<FData::FRecord> Attributes;
    const FStaticMeshConstAttributes Source(*Desc);
    const auto UVs = Source.GetVertexInstanceUVs();
    const auto Normals = Source.GetVertexInstanceNormals();
    const FVector3f InvScale = FTransform3f::GetSafeScaleReciprocal(Scale);
    auto PackUV = [&UVs](FVertexInstanceID Vertex)
    {
        const FVector2f UV = UVs.IsValid() && UVs.GetNumChannels() ? UVs.Get(Vertex, 0) : FVector2f::ZeroVector;
        return uint32(FFloat16(UV.X).Encoded) | (uint32(FFloat16(UV.Y).Encoded) << 16);
    };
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
        const FVector3f Face = FVector3f::CrossProduct(B - A, C - A);
        if (Face.SizeSquared() < 1.e-12f || Face.ContainsNaN())
        {
            continue;
        }
        FBox3f Box(A, A);
        Box += B;
        Box += C;
        FData::FTriangle Triangle{A, uint32(Slot), B - A, 0, C - A, 0};
        if (bStoreSurface)
        {
            const auto VI = Desc->GetTriangleVertexInstances(Id);
            FVector3f N[3];
            for (int32 K = 0; K < 3; ++K)
            {
                N[K] = Normals[VI[K]] * InvScale;
                if (N[K].ContainsNaN() || N[K].IsNearlyZero())
                {
                    // Fall back as a group to avoid mixing opposite winding conventions.
                    N[0] = N[1] = N[2] = Face;
                    break;
                }
            }
            Triangle.Normal0 = PackNormal(N[0]);
            Triangle.Normal1 = PackNormal(N[1]);
            Attributes.Add(FData::FRecord{PackUV(VI[0]), PackUV(VI[1]), PackUV(VI[2]), PackNormal(N[2])});
        }
        Items.Add(FItem{Box, Tris.Add(Triangle)});
    }
    return Items.IsEmpty() ? INDEX_NONE : Emit(Data, Items, &Tris, bStoreSurface ? &Attributes : nullptr);
}

static TWeakObjectPtr<UWorld> Owner;
static void Clear()
{
    Owner.Reset();
    SetDeferredToonBVH(nullptr, nullptr);
}

// Each property can be a constant or a full UV tile, with its own bake color space.
struct FBakedPlane
{
    TConstArrayView<FColor> Pixels;
    bool bLinear;

    FBakedPlane(const FBakeOutput& Output, EMaterialProperty Property, int32 Side)
        : bLinear(Output.PropertyIsLinearColor.FindRef(Property))
    {
        const auto* Data = Output.PropertyData.Find(Property);
        if (Data && (Data->Num() == 1 || Data->Num() == Side * Side)) { Pixels = *Data; }
    }

    FColor Sample(int32 Index) const { return Pixels[Pixels.Num() == 1 ? 0 : Index]; }

    uint8 Quantize(int32 Index, int32 MaxCode, float Fallback) const
    {
        if (Pixels.IsEmpty()) { return uint8(FMath::RoundToInt(Fallback * MaxCode)); }
        const FColor C = Sample(Index);
        const float Value = bLinear ? C.R / 255.0f : FLinearColor::FromSRGBColor(C).R;
        return uint8(FMath::RoundToInt(Value * MaxCode));
    }
};

// Bake each opaque material once on the canonical UV square. World/vertex/time-dependent
// expressions are only approximated. No capture components, saved textures or level edits.
struct FSurfaceBuilder
{
    using FRecord = FData::FRecord;
    TMap<UMaterialInterface*, int32> Materials;
    TArray<FRecord> Components;
    TArray<int32> SlotMaterials;

    void Add(UStaticMeshComponent* Component, int32 Root, uint32 End, const TArray<uint8>& Include)
    {
        const FPrimitiveComponentId Id = Component->GetPrimitiveSceneId();
        if (!Id.IsValid()) { return; }
        Components.Add(FRecord{Id.PrimIDValue, uint32(Root), End, uint32(SlotMaterials.Num())});
        for (int32 Slot = 0; Slot < Include.Num(); ++Slot)
        {
            SlotMaterials.Add(Include[Slot] ? Materials.FindOrAdd(Component->GetMaterial(Slot), Materials.Num()) : INDEX_NONE);
        }
    }

    bool Finish(FData& Data, int32 Side)
    {
        const int32 Count = Materials.Num();
        if (!Count || Components.IsEmpty()) { return false; }
        TArray<FMaterialData> Inputs;
        TArray<FMeshData> Meshes;
        TArray<FMaterialData*> InputPtrs;
        TArray<FMeshData*> MeshPtrs;
        Inputs.SetNum(Count);
        Meshes.SetNum(Count);
        for (const auto& Pair : Materials)
        {
            FMaterialData& In = Inputs[Pair.Value];
            In.Material = Pair.Key;
            In.PropertySizes.Add(MP_BaseColor, FIntPoint(Side, Side));
            In.PropertySizes.Add(MP_Roughness, FIntPoint(Side, Side));
            In.PropertySizes.Add(MP_Metallic, FIntPoint(Side, Side));
            In.bPerformBorderSmear = false;
            In.bPerformShrinking = false;
        }
        for (int32 I = 0; I < Count; ++I)
        {
            InputPtrs.Add(&Inputs[I]);
            MeshPtrs.Add(&Meshes[I]);
        }
        TArray<FBakeOutput> Results;
        auto& Baker = FModuleManager::LoadModuleChecked<IMaterialBakingModule>(TEXT("MaterialBaking"));
        Baker.BakeMaterials(InputPtrs, MeshPtrs, Results);
        if (Results.Num() != Count) { return false; }
        TArray<FRecord> Info;
        Info.SetNumZeroed(Count);
        int32 Baked = 0;
        int32 ConstantTiles = 0;
        int32 RoughnessFallbacks = 0;
        int32 MetallicFallbacks = 0;
        for (int32 I = 0; I < Count; ++I)
        {
            const auto& Result = Results[I];
            const FBakedPlane Base(Result, MP_BaseColor, Side);
            if (Base.Pixels.IsEmpty()) { continue; }
            const FBakedPlane Roughness(Result, MP_Roughness, Side);
            const FBakedPlane Metallic(Result, MP_Metallic, Side);
            RoughnessFallbacks += Roughness.Pixels.IsEmpty();
            MetallicFallbacks += Metallic.Pixels.IsEmpty();
            // Store the coarsest linear RGB mip in the unused high bytes of
            // the material class word. No additional atlas or per-frame filter.
            uint64 R = 0, G = 0, B = 0;
            auto Pixel = [&](int32 K)
            {
                const FColor C = Base.Sample(K);
                FColor L = Base.bLinear ? C : FLinearColor::FromSRGBColor(C).ToFColor(false);
                // Opaque surfaces only. Keep RGB unchanged and store R6:M2 in the low byte.
                R += L.R;
                G += L.G;
                B += L.B;
                L.A = (Roughness.Quantize(K, 63, 0.5f) << 2) | Metallic.Quantize(K, 3, 0.0f);
                return L.ToPackedRGBA();
            };
            const int32 Offset = Data.Colors.Num();
            const int32 NumPixels = FMath::Max3(Base.Pixels.Num(), Roughness.Pixels.Num(), Metallic.Pixels.Num());
            const uint32 First = Pixel(0);
            bool bConstant = true;
            // Compare the complete payload: a flat base may still have a patterned finish.
            for (int32 J = 0; J + 3 < NumPixels; J += 4)
            {
                const FRecord Block{J == 0 ? First : Pixel(J), Pixel(J + 1), Pixel(J + 2), Pixel(J + 3)};
                bConstant &= Block.X == First && Block.Y == First && Block.Z == First && Block.W == First;
                Data.Colors.Add(Block);
            }
            if (bConstant)
            {
                Data.Colors.SetNum(Offset, EAllowShrinking::No);
                Data.Colors.Add(FRecord{First, 0, 0, 0});
                ++ConstantTiles;
            }
            float ClassId = 0;
            Inputs[I].Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("KG_Class")), ClassId);
            const auto Mean = [NumPixels](uint64 Sum) { return uint32((Sum + NumPixels / 2) / NumPixels); };
            const uint32 MeanRGB = (Mean(R) << 24) | (Mean(G) << 16) | (Mean(B) << 8);
            Info[I] = FRecord{uint32(Offset + 1), bConstant ? 1u : uint32(Side),
                MeanRGB | uint32(FMath::Clamp(FMath::RoundToInt(ClassId), 0, 255)), uint32(I + 1)};
            ++Baked;
        }
        // The component ID is stable across GPU Scene slot reassignments. Never index by a stale instance ID.
        const uint32 Size = FMath::RoundUpToPowerOfTwo(uint32(Components.Num()) * 2u);
        Data.BindingMask = Size - 1;
        Data.Bindings.SetNumZeroed(Size + SlotMaterials.Num());
        for (FRecord Comp : Components)
        {
            uint32 K = (Comp.X * 2654435761u) & Data.BindingMask;
            while (Data.Bindings[K].X) { K = (K + 1) & Data.BindingMask; }
            Comp.W += Size;
            Data.Bindings[K] = Comp;
        }
        for (int32 I = 0; I < SlotMaterials.Num(); ++I)
        {
            if (SlotMaterials[I] != INDEX_NONE) { Data.Bindings[Size + I] = Info[SlotMaterials[I]]; }
        }
        UE_LOG(LogTemp, Display, TEXT("ToonSDF surfaces: %d/%d materials, %d components, %d slots, %d px, %.2f MiB attributes"),
            Baked, Count, Components.Num(), SlotMaterials.Num(), Side,
            (Data.TriangleAttributes.Num() + Data.Bindings.Num() + Data.Colors.Num()) * sizeof(FRecord) / 1048576.0);
        UE_LOG(LogTemp, Display, TEXT("ToonSDF surfaces: RGB8 R6 M2, %d constant tiles, %.3f MiB texels, fallbacks: roughness %d, metallic %d"),
            ConstantTiles, Data.Colors.Num() * sizeof(FRecord) / 1048576.0, RoughnessFallbacks, MetallicFallbacks);
        return Baked > 0;
    }
};

static TWeakObjectPtr<UWorld> SurfaceWorld;
static void ClearSurfaces()
{
    SurfaceWorld.Reset();
    SetToonSDFSurfaces(nullptr, nullptr);
}

static void BuildSnapshot(const TArray<FString>& Args, UWorld* World, bool bSurfaces)
{
    if (!Args.IsEmpty() && Args[0].Equals(TEXT("clear"), ESearchCase::IgnoreCase))
    {
        if (bSurfaces) { ClearSurfaces(); } else { Clear(); }
        return;
    }
    if (!World || !World->Scene)
    {
        return;
    }
    const double Start = FPlatformTime::Seconds();
    int32 Side = 128;
    if (bSurfaces && !Args.IsEmpty() && (Args.Num() != 1 || !LexTryParseString(Side, *Args[0]) ||
        (Side != 64 && Side != 128 && Side != 256)))
    {
        UE_LOG(LogTemp, Warning, TEXT("Toon.SDF.Build [64|128|256|clear]"));
        return;
    }
    FSurfaceBuilder Surfaces;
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
                (bSurfaces ? !Component->bAffectDistanceFieldLighting : !Component->bVisibleInRayTracing) ||
                Component->IsA<USplineMeshComponent>())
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
                Root = AddMesh(*Data, Mesh, Include, bSurfaces);
                // The first component needs its own slot bindings too. Keep Include alive below.
                Variants.Add(FVariant{Include, Root});
            }
            if (Root == INDEX_NONE)
            {
                ++Skipped;
                continue;
            }
            const auto& Node = Data->Nodes[Root];
            if (bSurfaces)
            {
                Surfaces.Add(Component, Root, Node.Escape, Include);
                continue;
            }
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
    if (bSurfaces)
    {
        const double GeometryTime = (FPlatformTime::Seconds() - Start) * 1000.0;
        if (!Surfaces.Finish(*Data, Side))
        {
            ClearSurfaces();
            UE_LOG(LogTemp, Warning, TEXT("ToonSDF: no valid baked surface materials"));
            return;
        }
        UE_LOG(LogTemp, Display, TEXT("ToonSDF surfaces: %d meshes, %d triangles, %d nodes, %.2f MiB geometry, geometry %.1f ms, total %.1f ms"),
            Cache.Num(), Data->Triangles.Num(), Data->Nodes.Num(),
            (Data->Nodes.Num() * sizeof(FData::FNode) + Data->Triangles.Num() * sizeof(FData::FTriangle)) / 1048576.,
            GeometryTime, (FPlatformTime::Seconds() - Start) * 1000.0);
        SurfaceWorld = World;
        SetToonSDFSurfaces(World->Scene, MoveTemp(Data));
        return;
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

static void Build(const TArray<FString>& Args, UWorld* World) { BuildSnapshot(Args, World, false); }
static void BuildSurfaces(const TArray<FString>& Args, UWorld* World) { BuildSnapshot(Args, World, true); }
static FAutoConsoleCommandWithWorldAndArgs BuildSurfaceCommand(
    TEXT("Toon.SDF.Build"), TEXT("Bake shared UV0, normals, base color, roughness and metallic for SDF mirror shading and inspection. [64|128|256|clear]"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&BuildSurfaces), ECVF_Cheat);
static FAutoConsoleCommandWithWorldAndArgs BuildCommand(
    TEXT("Toon.BVH.Build"),
    TEXT("Snapshot current opaque static meshes for r.Toon.BVH. Rebuild after edits, or append clear to release."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&Build), ECVF_Cheat);

// Only an opted-in editor project needs a preview. PIE duplicates the primitives, so
// its scene IDs and surface bindings cannot be borrowed from the editor world.
static FDelegateHandle PreviewEndFrame;
static FString PreviewMap;
static TWeakObjectPtr<UWorld> PreviewWorld;
static bool bPreviewActive = false;

static void SetPreviewDefaults(bool bEnable)
{
    if (bPreviewActive == bEnable) { return; }
    bPreviewActive = bEnable;
    static const FName Tag(TEXT("DeferredToonDebugger.MirrorPreview"));
    auto Apply = [bEnable](const TCHAR* Name, const TCHAR* Value)
    {
        if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
        {
            if (bEnable) { Var->Set(Value, ECVF_SetByPluginLowPriority, Tag); }
            else { Var->Unset(ECVF_SetByPluginLowPriority, Tag); }
        }
    };
    Apply(TEXT("r.Toon.SDF.Structure"), TEXT("4"));
    Apply(TEXT("r.Toon.SDF"), TEXT("31"));
}

static void UpdatePreview()
{
    if (!GEditor || IsEngineExitRequested() || IsGarbageCollecting()) { return; }
    UWorld* World = GEditor->PlayWorld ? GEditor->PlayWorld.Get() : GEditor->GetEditorWorldContext().World();
    if (!World || World == PreviewWorld.Get() || !World->Scene || !World->IsInitialized() ||
        World->bIsTearingDown || World->IsBeingCleanedUp()) { return; }

    if (UWorld::RemovePIEPrefix(World->GetPackage()->GetName()) != PreviewMap)
    {
        SetPreviewDefaults(false);
        PreviewWorld = World;
        return;
    }

    // Cold editor startup can re-register primitives after the first texture jobs
    // complete. Let the initial frame batch settle before recording scene IDs.
    // AddMesh also skips meshes that are still compiling.
    constexpr uint64 StartupFrames = 32;
    if (GFrameCounter < StartupFrames || FStaticMeshCompilingManager::Get().GetNumRemainingMeshes() ||
        FTextureCompilingManager::Get().GetNumRemainingTextures()) { return; }
    PreviewWorld = World;
    if (SurfaceWorld.Get() != World)
    {
        UE_LOG(LogTemp, Display, TEXT("ToonSDF mirror preview: building for %s"), *World->GetPathName());
        BuildSurfaces({}, World);
    }
    SetPreviewDefaults(SurfaceWorld.Get() == World);
}
}

void StartupToonMirrorPreview()
{
    using namespace ToonBVHBuilder;
    if (GIsEditor && !IsRunningCommandlet() && !IsRunningDedicatedServer() && FApp::CanEverRender() &&
        GConfig->GetString(TEXT("Toon.MirrorPreview"), TEXT("Map"), PreviewMap, GEngineIni) && !PreviewMap.IsEmpty())
    {
        // MaterialBaking can pump the core ticker while waiting for shaders. Never
        // invoke it inside that ticker, which does not support recursive ticks.
        PreviewEndFrame = FCoreDelegates::OnEndFrame.AddStatic(&UpdatePreview);
    }
}

void ShutdownToonBVHSnapshot()
{
    FCoreDelegates::OnEndFrame.Remove(ToonBVHBuilder::PreviewEndFrame);
    ToonBVHBuilder::PreviewWorld.Reset();
    ToonBVHBuilder::SetPreviewDefaults(false);
    ToonBVHBuilder::ClearSurfaces();
    ToonBVHBuilder::Clear();
}

void CleanupToonBVHSnapshot(UWorld* World, bool, bool)
{
    if (ToonBVHBuilder::PreviewWorld.Get(true) == World)
    {
        ToonBVHBuilder::PreviewWorld.Reset();
        ToonBVHBuilder::SetPreviewDefaults(false);
    }
    if (ToonBVHBuilder::SurfaceWorld.Get(true) == World) { ToonBVHBuilder::ClearSurfaces(); }
    if (ToonBVHBuilder::Owner.Get(true) == World)
    {
        ToonBVHBuilder::Clear();
    }
}
