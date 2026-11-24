#pragma once

#include "SceneView.h"

// An immutable copy for this view family. Render code never reads the live asset.
struct FDeferredToonDistanceViewData final : public ISceneViewFamilyExtentionData
{
    static ENGINE_API const TCHAR GSubclassIdentifier[];
    virtual const TCHAR* GetSubclassIdentifier() const override { return GSubclassIdentifier; }

    FName Source;
    FVector2f FarFilter = FVector2f::ZeroVector;
    FVector3f DistancesCm = FVector3f::ZeroVector;
    FLinearColor SilhouetteColor = FLinearColor::Black;
};
