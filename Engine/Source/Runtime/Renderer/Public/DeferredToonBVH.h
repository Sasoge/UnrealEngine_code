#pragma once
#include "CoreMinimal.h"

#if WITH_EDITOR
class FSceneInterface;

// Editor experiment. Nodes in depth-first order, with absolute escape indices.
// Indices are bit payloads, never numerically converted to floats.
struct FToonBVHSnapshot
{
    struct FNode
    {
        FVector3f Min;
        uint32 Payload; // 0 branch, TLAS instance+1, BLAS (first triangle << 3) | count
        FVector3f Max;
        uint32 Escape;
    };
    struct FTriangle
    {
        FVector3f A;
        uint32 Slot;
        FVector3f E1;
        uint32 Normal0; // Shared surface only, octahedral SNORM16x2
        FVector3f E2;
        uint32 Normal1;
    };
    struct FInstance
    {
        FVector4f Inverse[3];
        uint32 Root, End, Pad1, Pad2;
    };
    // The compute shader indexes the three buffers in units of float4.
    static_assert(sizeof(FNode) == 32 && sizeof(FTriangle) == 48 && sizeof(FInstance) == 64);
    FVector Anchor = FVector::ZeroVector;
    uint32 Root = 0;
    TArray<FNode> Nodes;
    TArray<FTriangle> Triangles;
    TArray<FInstance> Instances;

    // SDF only. Mesh-local BVHs are shared. The native object grid and GPU Scene replace the TLAS.
    struct FRecord { uint32 X, Y, Z, W; };
    // Same order as Triangles, so no separate attribute index is needed.
    TArray<FRecord> TriangleAttributes; // UV0 half2 at each corner, then octahedral Normal2
    // Component hash table then material records (offset+1, side, mean linear RGB8 + class in low byte, material ID).
    TArray<FRecord> Bindings;
    TArray<FRecord> Colors; // Four opaque texels, each linear RGB8 with roughness[7:2] and metallic[1:0] in A
    uint32 BindingMask = 0;
};

// Replaces the single debug snapshot, or releases it on null. Game thread only.
RENDERER_API void SetDeferredToonBVH(FSceneInterface* Scene, TUniquePtr<FToonBVHSnapshot> Data);
RENDERER_API void SetToonSDFSurfaces(FSceneInterface* Scene, TUniquePtr<FToonBVHSnapshot> Data);

class FTextureRenderTargetResource;
// One independent, editor-only color/depth capture for the selected receiver's neighborhood.
RENDERER_API void SetToonMirrorSurface(FSceneInterface* Scene, FVector Origin, FBox Bounds,
    FTextureRenderTargetResource* BaseColor, FTextureRenderTargetResource* Depth);
#endif
