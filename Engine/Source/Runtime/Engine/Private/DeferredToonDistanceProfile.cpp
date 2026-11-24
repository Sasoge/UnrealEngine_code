#include "Engine/DeferredToonDistanceProfile.h"
#include "DeferredToonDistanceViewData.h"
#include "SceneViewExtension.h"
#include "Misc/App.h"
#include UE_INLINE_GENERATED_CPP_BY_NAME(DeferredToonDistanceProfile)

const TCHAR FDeferredToonDistanceViewData::GSubclassIdentifier[] = TEXT("DeferredToonDistanceLOD");

namespace
{
class FDeferredToonDistanceExtension final : public FWorldSceneViewExtension
{
public:
    FDeferredToonDistanceExtension(const FAutoRegister& AutoReg, UDeferredToonDistanceComponent* InComponent)
        : FWorldSceneViewExtension(AutoReg, InComponent->GetWorld())
        , Component(InComponent), Source(*InComponent->GetPathName())
    {}

    virtual void BeginRenderViewFamily(FSceneViewFamily& Family) override
    {
        const auto* Owner = Component.Get();
        if (!Owner || !Owner->IsRegistered() || !Owner->Profile) { return; }
        auto* Data = Family.GetOrCreateExtentionData<FDeferredToonDistanceViewData>();
        // Keep streaming levels with multiple controllers deterministic.
        if (!Data->Source.IsNone() && Data->Source.LexicalLess(Source)) { return; }
        const auto& Profile = *Owner->Profile;
        Data->Source = Source;
        const float Middle = FMath::Max(0.f, Profile.MiddleStartMeters * 100.f);
        const float Far = FMath::Max(Middle, Profile.FarStartMeters * 100.f);
        Data->DistancesCm = FVector3f(Middle, Far, FMath::Max(Far, Profile.SilhouetteStartMeters * 100.f));
        Data->FarFilter = FVector2f(FMath::Clamp(Profile.FarFilterRadius, 0.f, 12.f), FMath::Max(Profile.FarTopLuminance, 0.0001f));
        Data->SilhouetteColor = Profile.SilhouetteColor;
    }

private:
    TWeakObjectPtr<UDeferredToonDistanceComponent> Component;
    FName Source;
};
}

void UDeferredToonDistanceComponent::OnRegister()
{
    Super::OnRegister();
    if (GetWorld() && FApp::CanEverRender())
    {
        ViewExtension = FSceneViewExtensions::NewExtension<FDeferredToonDistanceExtension>(this);
    }
}

void UDeferredToonDistanceComponent::OnUnregister()
{
    ViewExtension.Reset();
    Super::OnUnregister();
}

ADeferredToonDistanceController::ADeferredToonDistanceController()
{
    DistanceComponent = CreateDefaultSubobject<UDeferredToonDistanceComponent>(TEXT("DistanceLOD"));
    RootComponent = DistanceComponent;
}
