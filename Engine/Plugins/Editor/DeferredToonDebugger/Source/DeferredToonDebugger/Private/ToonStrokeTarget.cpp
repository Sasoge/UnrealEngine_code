#include "Components/StaticMeshComponent.h"
#include "DeferredToonStrokeViewData.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "SceneViewExtension.h"
#include "StaticMeshResources.h"

namespace
{
class FStrokeTarget final : public FSceneViewExtensionBase
{
public:
    FStrokeTarget(const FAutoRegister& Reg, UStaticMeshComponent* In)
        : FSceneViewExtensionBase(Reg), Owner(In->GetOwner()), ComponentName(In->GetFName()), Component(In), Asset(In->GetStaticMesh())
    {
        const FStaticMeshLODResources& LOD = Asset->GetRenderData()->LODResources[0];
        const auto& Positions = LOD.VertexBuffers.PositionVertexBuffer;
        TMap<FVector3f, uint32> Welded;
        TArray<uint32> Remap;
        for (uint32 Id=0; Id<Positions.GetNumVertices(); ++Id)
        {
            const FVector3f P = Positions.VertexPosition(Id);
            uint32& Index = Welded.FindOrAdd(P, MAX_uint32);
            if (Index==MAX_uint32)
            {
                Index = Mesh->Vertices.Add(P);
                Mesh->Bounds += FVector(P);
            }
            Remap.Add(Index);
        }
        struct FAdjacent { uint32 A,B,C,D,Uses; };
        TMap<uint64,FAdjacent> Adjacency;
        const auto Indices = LOD.IndexBuffer.GetArrayView();
        for (int32 T=0; T+2<Indices.Num(); T+=3)
        {
            for (int32 K=0; K<3; ++K)
            {
                const uint32 A=Remap[Indices[T+K]], B=Remap[Indices[T+(K+1)%3]], C=Remap[Indices[T+(K+2)%3]];
                if (A==B || A==C || B==C) { continue; }
                const uint64 Key=(uint64(FMath::Min(A,B))<<32) | FMath::Max(A,B);
                if (FAdjacent* E=Adjacency.Find(Key))
                {
                    ++E->Uses;
                    if (A==E->B && B==E->A) { E->D=C; }
                }
                else { Adjacency.Add(Key, {A,B,C,MAX_uint32,1}); }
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
        UE_LOG(LogTemp, Display, TEXT("StrokeGen: %s, %d vertices, %d contour candidates"),
            *In->GetPathName(), Mesh->Vertices.Num(), Mesh->Edges.Num());
    }

    virtual void BeginRenderViewFamily(FSceneViewFamily& Family) override
    {
        UStaticMeshComponent* C=Component.Get();
        if ((!C || !C->IsRegistered()) && Owner.IsValid())
        {
            TInlineComponentArray<UStaticMeshComponent*> Parts(Owner.Get());
            for (auto* Part : Parts)
            {
                if (Part->GetFName()==ComponentName && Part->IsRegistered())
                {
                    Component=Part;
                    C=Part;
                    break;
                }
            }
        }
        if (!C || !C->GetWorld() || !C->IsRegistered() || !C->IsVisible() || C->GetStaticMesh()!=Asset.Get() || Mesh->Edges.IsEmpty())
        {
            if (PublishedScene) { SetDeferredToonStrokeTarget(nullptr,nullptr,FTransform::Identity); PublishedScene=nullptr; }
            return;
        }
        if (Family.Scene!=C->GetWorld()->Scene) { return; }
        const FTransform Transform=C->GetComponentTransform();
        if (PublishedScene!=Family.Scene || !Transform.Equals(PublishedTransform))
        {
            PublishedScene=Family.Scene;
            PublishedTransform=Transform;
            SetDeferredToonStrokeTarget(PublishedScene,Mesh,Transform);
        }
    }
private:
    FSceneInterface* PublishedScene=nullptr;
    FTransform PublishedTransform;
    TWeakObjectPtr<AActor> Owner;
    FName ComponentName;
    TWeakObjectPtr<UStaticMeshComponent> Component;
    TWeakObjectPtr<UStaticMesh> Asset;
    TSharedRef<FDeferredToonStrokeMesh, ESPMode::ThreadSafe> Mesh=MakeShared<FDeferredToonStrokeMesh>();
};

TSharedPtr<FStrokeTarget, ESPMode::ThreadSafe> Target;
FAutoConsoleCommandWithWorldAndArgs TargetCommand(TEXT("Toon.Stroke.Target"),
    TEXT("StrokeGen preview: Toon.Stroke.Target ActorLabel ComponentName. No arguments clears the target."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args,UWorld* World)
    {
        if (Args.IsEmpty()) { Target.Reset(); SetDeferredToonStrokeTarget(nullptr,nullptr,FTransform::Identity); return; }
        if (Args.Num()==2 && World)
        {
            for (TActorIterator<AActor> It(World); It; ++It)
            {
                if (It->GetActorLabel()!=Args[0]) { continue; }
                TInlineComponentArray<UStaticMeshComponent*> Parts(*It);
                for (auto* C : Parts)
                {
                    if (C->GetName()!=Args[1] || !C->GetStaticMesh()) { continue; }
                    const auto* RD=C->GetStaticMesh()->GetRenderData();
                    if (!RD || RD->LODResources.IsEmpty() || !RD->LODResources[0].VertexBuffers.PositionVertexBuffer.GetVertexData()
                        || !RD->LODResources[0].IndexBuffer.GetNumIndices()) { continue; }
                    SetDeferredToonStrokeTarget(nullptr,nullptr,FTransform::Identity);
                    Target=FSceneViewExtensions::NewExtension<FStrokeTarget>(C);
                    return;
                }
            }
        }
        UE_LOG(LogTemp, Warning, TEXT("StrokeGen: expected an actor label and a static mesh component with readable LOD 0"));
    }));
}
