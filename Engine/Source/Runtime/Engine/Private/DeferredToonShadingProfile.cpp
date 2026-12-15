#include "Engine/DeferredToonShadingProfile.h"
#include UE_INLINE_GENERATED_CPP_BY_NAME(DeferredToonShadingProfile)

void UDeferredToonShadingProfile::CopyFromVolume(const UDeferredToonVolumeComponent* Volume)
{
    if (!Volume) { return; }
    const auto* Shared = Volume->SharedShadingProfile.Get();
#define TOON_SHARED_FIELD(Name) Name = Shared ? Shared->Name : Volume->Name;
#include "DeferredToonSharedStyleFields.inl"
#undef TOON_SHARED_FIELD
    // A profile created from a volume captures its effective distance policy.
    const auto* Distance = Shared && Shared->bOverrideDistanceTiers ? Shared : nullptr;
    bOverrideDistanceTiers = true;
    DistanceTierMode = Distance ? Distance->DistanceTierMode : Volume->DistanceTierMode;
    MiddleStartMeters = Distance ? Distance->MiddleStartMeters : Volume->MiddleStartMeters;
    FarStartMeters = Distance ? Distance->FarStartMeters : Volume->FarStartMeters;
    SilhouetteStartMeters = Distance ? Distance->SilhouetteStartMeters : Volume->SilhouetteStartMeters;
    FixedDistanceTier = Distance ? Distance->FixedDistanceTier : Volume->FixedDistanceTier;
    NotifyShadingChanged();
}

void UDeferredToonShadingProfile::NotifyShadingChanged()
{
    check(IsInGameThread());
    OnShadingChanged.Broadcast();
}

#if WITH_EDITOR
void UDeferredToonShadingProfile::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
    Super::PostEditChangeProperty(Event);
    NotifyShadingChanged();
}

void UDeferredToonShadingProfile::PostEditUndo()
{
    Super::PostEditUndo();
    NotifyShadingChanged();
}
#endif
