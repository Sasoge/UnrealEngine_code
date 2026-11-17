#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectKey.h"

class FDeferredToonVolumeSceneProxy;

// Identity only; never resolve a UObject on the render thread. Object serials
// prevent a recreated component/asset from inheriting another object's state.
// Region and overlay namespaces remain separate even for a local region style.
struct FDeferredToonHistoryKey
{
    FObjectKey Owner;
    bool bRegion = false;

    static FDeferredToonHistoryKey ForVolume(const FDeferredToonVolumeSceneProxy& Volume, bool bRegion);
    bool operator==(const FDeferredToonHistoryKey& Other) const
    {
        return Owner == Other.Owner && bRegion == Other.bRegion;
    }
    friend uint32 GetTypeHash(const FDeferredToonHistoryKey& Key)
    {
        return HashCombine(GetTypeHash(Key.Owner), GetTypeHash(Key.bRegion));
    }
};

// Opt-in CPU acceptance tracing via "log LogDeferredToonHistory Verbose".
DECLARE_LOG_CATEGORY_EXTERN(LogDeferredToonHistory, Log, All);
