#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectKey.h"

class FDeferredToonVolumeSceneProxy;

// The original identity remains the fallback for unshared effects and overlays.
// Never resolve a UObject on the render thread.
struct FDeferredToonHistoryKey
{
    FObjectKey Owner;
    bool bRegion = false;

    static FDeferredToonHistoryKey ForVolume(const FDeferredToonVolumeSceneProxy& Volume, bool bRegion);
    // Shared region effects are evaluated from view-wide inputs. A style leaving
    // the frustum must not change ownership of the remaining users' history.
    FDeferredToonHistoryKey EffectScope(bool bShare) const
    {
        return bRegion && bShare ? FDeferredToonHistoryKey{FObjectKey(), true} : *this;
    }
    bool operator==(const FDeferredToonHistoryKey& Other) const
    {
        return Owner == Other.Owner && bRegion == Other.bRegion;
    }
    friend uint32 GetTypeHash(const FDeferredToonHistoryKey& Key)
    {
        return HashCombine(GetTypeHash(Key.Owner), GetTypeHash(Key.bRegion));
    }
};

// Only per-volume inputs belong in these keys. View-wide source, filtering and
// temporal settings are validated against the stored state before reprojection.
inline uint32 GetDeferredToonFloatHash(float Value)
{
    // UE hashes the float bits, but +0 and -0 compare equal.
    return Value == 0.0f ? 0u : GetTypeHash(Value);
}

struct FDeferredToonAOHistoryKey
{
    FDeferredToonHistoryKey Scope;
    float Threshold;
    bool bDualScale = false;

    bool operator==(const FDeferredToonAOHistoryKey& Other) const
    {
        return Scope == Other.Scope && Threshold == Other.Threshold && bDualScale == Other.bDualScale;
    }
    friend uint32 GetTypeHash(const FDeferredToonAOHistoryKey& Key)
    {
        return HashCombineFast(HashCombineFast(GetTypeHash(Key.Scope), GetDeferredToonFloatHash(Key.Threshold)), uint32(Key.bDualScale));
    }
};

struct FDeferredToonReflectionHistoryKey
{
    FDeferredToonHistoryKey Scope;
    FVector4f Settings; // detail radius, band count, range, tagged receivers only
    uint32 Style;
    uint32 ProviderFlags;

    bool operator==(const FDeferredToonReflectionHistoryKey& Other) const
    {
        return Scope == Other.Scope && Settings == Other.Settings
            && Style == Other.Style && ProviderFlags == Other.ProviderFlags;
    }
    friend uint32 GetTypeHash(const FDeferredToonReflectionHistoryKey& Key)
    {
        uint32 Hash = HashCombineFast(GetTypeHash(Key.Scope), Key.Style);
        Hash = HashCombineFast(Hash, Key.ProviderFlags);
        Hash = HashCombineFast(Hash, GetDeferredToonFloatHash(Key.Settings.X));
        Hash = HashCombineFast(Hash, GetDeferredToonFloatHash(Key.Settings.Y));
        Hash = HashCombineFast(Hash, GetDeferredToonFloatHash(Key.Settings.Z));
        return HashCombineFast(Hash, GetDeferredToonFloatHash(Key.Settings.W));
    }
};

// Opt-in CPU acceptance tracing via "log LogDeferredToonHistory Verbose".
DECLARE_LOG_CATEGORY_EXTERN(LogDeferredToonHistory, Log, All);
