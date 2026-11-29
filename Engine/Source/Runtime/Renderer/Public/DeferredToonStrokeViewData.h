#pragma once

#include "SceneView.h"

struct FDeferredToonStrokeMesh
{
    TArray<FVector3f> Vertices;
    TArray<FUintVector4> Edges;
    TArray<uint32> SurfaceIndices;
    FBox Bounds{ForceInit};
};

// One transient editor target. Publish on the game thread before the view is rendered.
RENDERER_API void SetDeferredToonStrokeTarget(FSceneInterface* Scene,
    TSharedPtr<const FDeferredToonStrokeMesh, ESPMode::ThreadSafe> Mesh, const FTransform& Transform);
