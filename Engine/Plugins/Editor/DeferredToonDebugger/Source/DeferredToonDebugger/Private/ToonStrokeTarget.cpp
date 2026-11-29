#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "DeferredToonStrokeViewData.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "MeshDescription.h"
#include "PrimitiveSceneProxy.h"
#include "SceneViewExtension.h"
#include "StaticMeshResources.h"

namespace
{
using FStrokeMeshPtr = TSharedPtr<FDeferredToonStrokeMesh, ESPMode::ThreadSafe>;

FStrokeMeshPtr ReadStrokeMesh(UStaticMesh* Asset, bool bNanite)
{
    auto Mesh = MakeShared<FDeferredToonStrokeMesh, ESPMode::ThreadSafe>();
    TMap<FVector3f, uint32> Welded;
    auto Weld = [&](FVector3f P)
    {
        uint32& Index = Welded.FindOrAdd(P, MAX_uint32);
        if (Index == MAX_uint32)
        {
            Index = Mesh->Vertices.Add(P);
            Mesh->Bounds += FVector(P);
        }
        return Index;
    };
    struct FAdjacent { uint32 A,B,C,D,Uses; };
    TMap<uint64,FAdjacent> Adjacency;
    auto AddTriangle = [&](uint32 I0, uint32 I1, uint32 I2)
    {
        if (I0 == I1 || I1 == I2 || I2 == I0) { return; }
        const uint32 Triangle[] = {I0,I1,I2};
        Mesh->SurfaceIndices.Append(Triangle, 3);
        for (uint32 K=0; K<3; ++K)
        {
            const uint32 A=Triangle[K], B=Triangle[(K+1)%3], C=Triangle[(K+2)%3];
            const uint64 Key=(uint64(FMath::Min(A,B))<<32) | FMath::Max(A,B);
            if (FAdjacent* E=Adjacency.Find(Key))
            {
                ++E->Uses;
                if (A==E->B && B==E->A) { E->D=C; }
            }
            else { Adjacency.Add(Key, {A,B,C,MAX_uint32,1}); }
        }
    };
    TArray<uint32> Remap;
    if (bNanite)
    {
        // A Nanite asset's render LOD 0 is its fallback mesh. Read the source
        // used for the Nanite build, including the builder's hi-res section check.
        const FMeshDescription* Description = Asset->GetNumSourceModels() ? Asset->GetMeshDescription(0) : nullptr;
        if (!Description || Description->IsEmpty()) { return nullptr; }
        const FStaticMeshSourceModel* Model = &Asset->GetSourceModel(0);
        if (Asset->IsHiResMeshDescriptionValid())
        {
            const FMeshDescription* HiRes = Asset->GetHiResMeshDescription();
            if (HiRes && !HiRes->IsEmpty() && HiRes->PolygonGroups().Num() <= Description->PolygonGroups().Num())
            {
                Description = HiRes;
                Model = &Asset->GetHiResSourceModel();
            }
        }
        const FVector3f Scale(Model->BuildSettings.BuildScale3D);
        Remap.SetNumUninitialized(Description->Vertices().GetArraySize());
        for (FVertexID Id : Description->Vertices().GetElementIDs())
        {
            Remap[Id.GetValue()] = Weld(Description->GetVertexPosition(Id) * Scale);
        }
        for (FTriangleID Id : Description->Triangles().GetElementIDs())
        {
            const auto Triangle = Description->GetTriangleVertices(Id);
            AddTriangle(Remap[Triangle[0].GetValue()], Remap[Triangle[1].GetValue()], Remap[Triangle[2].GetValue()]);
        }
    }
    else
    {
        const auto* Data = Asset->GetRenderData();
        if (!Data || Data->LODResources.IsEmpty()) { return nullptr; }
        const auto& LOD = Data->LODResources[0];
        const auto& Positions = LOD.VertexBuffers.PositionVertexBuffer;
        if (!Positions.GetVertexData() || !LOD.IndexBuffer.GetNumIndices()) { return nullptr; }
        for (uint32 Id=0; Id<Positions.GetNumVertices(); ++Id) { Remap.Add(Weld(Positions.VertexPosition(Id))); }
        const auto Indices = LOD.IndexBuffer.GetArrayView();
        for (int32 T=0; T+2<Indices.Num(); T+=3)
        {
            AddTriangle(Remap[Indices[T]], Remap[Indices[T+1]], Remap[Indices[T+2]]);
        }
    }
    for (const auto& Pair : Adjacency)
    {
        const auto& E=Pair.Value;
        if (E.Uses!=2 || E.D==MAX_uint32) { continue; }
        const FVector3f A=Mesh->Vertices[E.A];
        const FVector3f Normal=FVector3f::CrossProduct(Mesh->Vertices[E.B]-A,Mesh->Vertices[E.C]-A);
        // Unreal source winding is reversed relative to the OBJ reference coordinate system.
        if (Normal.Dot(Mesh->Vertices[E.D]-A) < -1.e-5f*Normal.Size()) { continue; }
        Mesh->Edges.Emplace(E.A,E.B,E.C,E.D);
    }
    return Mesh;
}

// Snapshot transforms in actor-translation space to retain precision at large world coordinates.
struct FStrokePart
{
    TWeakObjectPtr<UStaticMesh> Asset;
    FTransform Transform;
    bool bNanite;

    bool operator==(const FStrokePart& Other) const
    {
        return Asset == Other.Asset && bNanite == Other.bNanite && Transform.Equals(Other.Transform);
    }
};

class FStrokeTarget final : public FSceneViewExtensionBase
{
public:
    FStrokeTarget(const FAutoRegister& Reg, AActor* Actor, FName InComponent)
        : FSceneViewExtensionBase(Reg), Owner(Actor), ComponentName(InComponent) {}

    virtual void BeginRenderViewFamily(FSceneViewFamily& Family) override
    {
        AActor* Actor = Owner.Get();
        if (!Actor || !Actor->GetWorld())
        {
            if (PublishedScene) { Clear(); }
            return;
        }
        if (Family.Scene != Actor->GetWorld()->Scene) { return; }
        const FTransform Origin(Actor->GetActorLocation());
        TArray<FStrokePart> Parts;
        TInlineComponentArray<UStaticMeshComponent*> Components(Actor);
        for (const auto* C : Components)
        {
            if ((!ComponentName.IsNone() && C->GetFName() != ComponentName) || !C->IsRegistered() ||
                !C->IsVisible() || !C->GetStaticMesh() || C->IsA<USplineMeshComponent>()) { continue; }
            const bool bNanite = C->SceneProxy && C->SceneProxy->IsNaniteMesh();
            if (const auto* Instances = Cast<UInstancedStaticMeshComponent>(C))
            {
                for (int32 Index = 0; Index < Instances->GetInstanceCount(); ++Index)
                {
                    FTransform WorldTransform;
                    if (Instances->GetInstanceTransform(Index, WorldTransform, true))
                    {
                        Parts.Add({C->GetStaticMesh(), WorldTransform.GetRelativeTransform(Origin), bNanite});
                    }
                }
            }
            else { Parts.Add({C->GetStaticMesh(), C->GetComponentTransform().GetRelativeTransform(Origin), bNanite}); }
        }
        if (Parts != LastParts)
        {
            auto Combined = MakeShared<FDeferredToonStrokeMesh, ESPMode::ThreadSafe>();
            int32 Used = 0;
            for (const FStrokePart& Part : Parts)
            {
                auto& Cache = Part.bNanite ? NaniteCache : RenderLODCache;
                FStrokeMeshPtr* Cached = Cache.Find(Part.Asset);
                if (!Cached) { Cached = &Cache.Add(Part.Asset, ReadStrokeMesh(Part.Asset.Get(), Part.bNanite)); }
                if (!*Cached || (*Cached)->SurfaceIndices.IsEmpty()) { continue; }
                const auto& Source = **Cached;
                const uint32 Base = Combined->Vertices.Num();
                for (const FVector3f& Position : Source.Vertices)
                {
                    const FVector P = Part.Transform.TransformPosition(FVector(Position));
                    Combined->Vertices.Add(FVector3f(P));
                    Combined->Bounds += P;
                }
                const bool bMirror = Part.Transform.GetDeterminant() < 0;
                for (const auto& Edge : Source.Edges)
                {
                    Combined->Edges.Emplace(Base + (bMirror ? Edge.Y : Edge.X), Base + (bMirror ? Edge.X : Edge.Y),
                        Base + Edge.Z, Base + Edge.W);
                }
                for (uint32 Index : Source.SurfaceIndices) { Combined->SurfaceIndices.Add(Base + Index); }
                ++Used;
            }
            UE_LOG(LogTemp, Display, TEXT("StrokeGen: %s, %d/%d mesh instances, %d contour candidates"),
                *Actor->GetActorLabel(), Used, Parts.Num(), Combined->Edges.Num());
            Mesh = Combined->SurfaceIndices.IsEmpty() ? FStrokeMeshPtr{} : FStrokeMeshPtr(Combined);
            LastParts = MoveTemp(Parts);
            SetDeferredToonStrokeTarget(Family.Scene, Mesh, Origin);
        }
        else if (Mesh && (Family.Scene != PublishedScene || !Origin.Equals(LastOrigin)))
        {
            SetDeferredToonStrokeTarget(Family.Scene, Mesh, Origin);
        }
        LastOrigin = Origin;
        PublishedScene = Family.Scene;
    }

private:
    void Clear()
    {
        SetDeferredToonStrokeTarget(nullptr, nullptr, FTransform::Identity);
        PublishedScene = nullptr;
        LastParts.Reset();
        Mesh.Reset();
    }

    TWeakObjectPtr<AActor> Owner;
    FName ComponentName;
    FSceneInterface* PublishedScene = nullptr;
    FTransform LastOrigin;
    TArray<FStrokePart> LastParts;
    TMap<TWeakObjectPtr<UStaticMesh>, FStrokeMeshPtr> NaniteCache;
    TMap<TWeakObjectPtr<UStaticMesh>, FStrokeMeshPtr> RenderLODCache;
    FStrokeMeshPtr Mesh;
};

TSharedPtr<FStrokeTarget, ESPMode::ThreadSafe> Target;
FAutoConsoleCommandWithWorldAndArgs TargetCommand(TEXT("Toon.Stroke.Target"),
    TEXT("StrokeGen: ActorLabel [ComponentName]. Omit the component to draw the actor, or omit both to clear."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
    {
        if (Args.IsEmpty()) { Target.Reset(); SetDeferredToonStrokeTarget(nullptr, nullptr, FTransform::Identity); return; }
        if (World && Args.Num() <= 2)
        {
            for (TActorIterator<AActor> It(World); It; ++It)
            {
                if (It->GetActorLabel() != Args[0]) { continue; }
                const FName Name = Args.Num() == 2 ? FName(*Args[1]) : NAME_None;
                TInlineComponentArray<UStaticMeshComponent*> Components(*It);
                if (!Components.ContainsByPredicate([Name](const UStaticMeshComponent* C)
                    { return (Name.IsNone() || C->GetFName() == Name) && C->GetStaticMesh() && !C->IsA<USplineMeshComponent>(); }))
                { break; }
                SetDeferredToonStrokeTarget(nullptr, nullptr, FTransform::Identity);
                Target = FSceneViewExtensions::NewExtension<FStrokeTarget>(*It, Name);
                return;
            }
        }
        UE_LOG(LogTemp, Warning, TEXT("StrokeGen: expected an actor label and optional static mesh component name"));
    }));
}
