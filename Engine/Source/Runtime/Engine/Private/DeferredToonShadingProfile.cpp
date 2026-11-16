#include "Engine/DeferredToonShadingProfile.h"
#include UE_INLINE_GENERATED_CPP_BY_NAME(DeferredToonShadingProfile)

void UDeferredToonShadingProfile::CopyFromVolume(const UDeferredToonVolumeComponent* Volume)
{
    if (!Volume) { return; }
    const auto* Shared = Volume->SharedShadingProfile.Get();
#define TOON_SHARED_FIELD(Name) Name = Shared ? Shared->Name : Volume->Name;
#include "DeferredToonSharedStyleFields.inl"
#undef TOON_SHARED_FIELD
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
