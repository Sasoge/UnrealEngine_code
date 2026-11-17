#include "PostProcess/DeferredToonHistory.h"
#include "PostProcess/DeferredToonRegions.h"
#include "DeferredToonVolumeSceneProxy.h"
#include "Engine/DeferredToonShadingProfile.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeferredToonHistoryTest, "Engine.DeferredToon.RegionHistoryIdentity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeferredToonHistoryTest::RunTest(const FString& Parameters)
{
    auto* Profile = NewObject<UDeferredToonShadingProfile>();
    auto* A = NewObject<UDeferredToonVolumeComponent>();
    auto* B = NewObject<UDeferredToonVolumeComponent>();
    for (auto* V : { A, B })
    {
        V->SetSharedShadingProfile(Profile);
        V->SetComposition(EDeferredToonVolumeComposition::Region);
    }
    TUniquePtr<FDeferredToonVolumeSceneProxy> PA(A->CreateSceneProxy()), PB(B->CreateSceneProxy());
    TArray<FDeferredToonVolumeSceneProxy*> Both = { PA.Get(), PB.Get() }, Remaining = { PB.Get() };
    const auto Initial = BuildDeferredToonRegionPlan(Both, true);
    const auto Switched = BuildDeferredToonRegionPlan(Remaining, true);
    const auto Key = FDeferredToonHistoryKey::ForVolume(*Initial.ShadingVolumes[0], true);
    TMap<FDeferredToonHistoryKey, int32> History;
    History.Add(Key, 42);
    const auto NewKey = FDeferredToonHistoryKey::ForVolume(*Switched.ShadingVolumes[0], true);
    TestTrue(TEXT("Representative changes retain the same cached state"), History.FindRef(NewKey) == 42);
    TestFalse(TEXT("Legacy overlays with a shared profile keep separate identities"),
        FDeferredToonHistoryKey::ForVolume(*PA, false) == FDeferredToonHistoryKey::ForVolume(*PB, false));
    TestFalse(TEXT("Diagnostics cannot replace region state"), Key == FDeferredToonHistoryKey::ForVolume(*PA, false));
    // Proxy recreation (e.g. transform/profile edit) keeps the UObject identity.
    TUniquePtr<FDeferredToonVolumeSceneProxy> Recreated(A->CreateSceneProxy());
    TestTrue(TEXT("Proxy recreation preserves identity"), Key == FDeferredToonHistoryKey::ForVolume(*Recreated, true));
    B->SetSharedShadingProfile(NewObject<UDeferredToonShadingProfile>());
    PB.Reset(B->CreateSceneProxy());
    TestFalse(TEXT("A different style asset cannot reuse the old style"), Key == FDeferredToonHistoryKey::ForVolume(*PB, true));
    B->SetSharedShadingProfile(nullptr);
    PB.Reset(B->CreateSceneProxy());
    TestFalse(TEXT("Local region and overlay are separate namespaces"),
        FDeferredToonHistoryKey::ForVolume(*PB, true) == FDeferredToonHistoryKey::ForVolume(*PB, false));
    auto* Replacement = NewObject<UDeferredToonVolumeComponent>();
    TUniquePtr<FDeferredToonVolumeSceneProxy> ReplacementProxy(Replacement->CreateSceneProxy());
    TestFalse(TEXT("Different components cannot inherit local history"),
        FDeferredToonHistoryKey::ForVolume(*PB, false) == FDeferredToonHistoryKey::ForVolume(*ReplacementProxy, false));
    return true;
}
#endif
