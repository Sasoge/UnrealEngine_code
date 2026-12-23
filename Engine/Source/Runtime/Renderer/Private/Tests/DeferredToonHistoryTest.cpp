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
    const auto OtherStyle = FDeferredToonHistoryKey::ForVolume(*PB, true);
    TestFalse(TEXT("Unshared styles retain independent owners"), Key == OtherStyle);

    // The contributing style may vanish for many frames. The effect is still
    // present if another style needs the same view-wide calculation.
    const FDeferredToonAOHistoryKey AO{Key.EffectScope(true), 0.6f};
    const FDeferredToonAOHistoryKey OtherAO{OtherStyle.EffectScope(true), 0.6f};
    TMap<FDeferredToonAOHistoryKey, int32> AOPrevious;
    AOPrevious.Add(AO, 1);
    AOPrevious.Add(OtherAO, 2);
    TestEqual(TEXT("One persisted AO entry across styles"), AOPrevious.Num(), 1);
    TestEqual(TEXT("Re-entering style sees the retained history"), AOPrevious.FindRef(AO), 2);
    TestFalse(TEXT("Changed threshold is independent"), AOPrevious.Contains({Key.EffectScope(true), 0.7f}));
    TestFalse(TEXT("Disabled sharing cannot inherit pooled history"), AOPrevious.Contains({Key.EffectScope(false), 0.6f}));
    TestFalse(TEXT("Overlay cannot inherit pooled history"),
        AOPrevious.Contains({FDeferredToonHistoryKey::ForVolume(*PA, false).EffectScope(true), 0.6f}));
    const FDeferredToonAOHistoryKey Zero{Key.EffectScope(true), 0.f};
    const FDeferredToonAOHistoryKey NegativeZero{OtherStyle.EffectScope(true), -0.f};
    TestEqual(TEXT("Equal signed zeros hash identically"), GetTypeHash(Zero), GetTypeHash(NegativeZero));

    const FVector4f Filter(2.f, 3.f, 0.15f, 1.f);
    TMap<FDeferredToonReflectionHistoryKey, int32> Reflections;
    Reflections.Add({Key.EffectScope(true), Filter, 1u, 7u}, 1);
    TestTrue(TEXT("Compatible reflection history survives a style change"),
        Reflections.Contains({OtherStyle.EffectScope(true), Filter, 1u, 7u}));
    TestFalse(TEXT("Independent reflection style"), Reflections.Contains({Key.EffectScope(true), Filter, 2u, 7u}));
    TestFalse(TEXT("Independent receiver coverage"), Reflections.Contains({Key.EffectScope(true), Filter, 1u, 3u}));
    TestFalse(TEXT("Unshared reflections have a local owner"), Reflections.Contains({Key.EffectScope(false), Filter, 1u, 7u}));
    for (int32 Index = 0; Index < 4; ++Index)
    {
        FVector4f Changed = Filter;
        Changed[Index] += 1.f;
        TestFalse(TEXT("Independent filter, band count, range or tags"),
            Reflections.Contains({Key.EffectScope(true), Changed, 1u, 7u}));
    }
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
