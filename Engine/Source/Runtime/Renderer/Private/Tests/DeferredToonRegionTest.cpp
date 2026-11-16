#include "PostProcess/DeferredToonRegions.h"
#include "DeferredToonVolumeSceneProxy.h"
#include "Engine/DeferredToonShadingProfile.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeferredToonRegionTest, "Engine.DeferredToon.RegionPlan",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeferredToonRegionTest::RunTest(const FString& Parameters)
{
    auto* Profile = NewObject<UDeferredToonShadingProfile>();
    auto* A = NewObject<UDeferredToonVolumeComponent>();
    auto* B = NewObject<UDeferredToonVolumeComponent>();
    auto* C = NewObject<UDeferredToonVolumeComponent>();
    auto* Overlay = NewObject<UDeferredToonVolumeComponent>();
    A->SetSharedShadingProfile(Profile);
    B->SetSharedShadingProfile(Profile);
    A->SetComposition(EDeferredToonVolumeComposition::Region);
    B->SetComposition(EDeferredToonVolumeComposition::Region);
    C->SetComposition(EDeferredToonVolumeComposition::Region);
    A->BlendWeight = 0.4f;
    B->BlendWeight = 0.8f;
    TUniquePtr<FDeferredToonVolumeSceneProxy> PA(A->CreateSceneProxy()), PB(B->CreateSceneProxy()),
        PC(C->CreateSceneProxy()), PO(Overlay->CreateSceneProxy());
    TArray<FDeferredToonVolumeSceneProxy*> Input = { PA.Get(), PO.Get(), PC.Get(), PB.Get() };
    const auto Plan = BuildDeferredToonRegionPlan(Input, true);
    TestEqual(TEXT("One overlay and two unique region styles"), Plan.ShadingVolumes.Num(), 3);
    TestTrue(TEXT("Legacy forms base"), Plan.ShadingVolumes[0] == PO.Get());
    TestTrue(TEXT("First sorted member represents shared style"), Plan.ShadingVolumes[1] == PA.Get());
    TestEqual(TEXT("Overlay has no region ID"), Plan.StyleIndices[0], 0u);
    TestEqual(TEXT("Three coverage records"), Plan.RegionRows.Num(), 30);
    TestEqual(TEXT("Same shared style ID"), Plan.RegionRows[5].X, Plan.RegionRows[25].X);
    TestTrue(TEXT("Different style is independent"), Plan.RegionRows[5].X != Plan.RegionRows[15].X);
    TestEqual(TEXT("First weight retained"), Plan.RegionRows[5].Y, 0.4f);
    TestEqual(TEXT("Second weight retained"), Plan.RegionRows[25].Y, 0.8f);
    const auto Diagnostic = BuildDeferredToonRegionPlan(Input, false);
    TestEqual(TEXT("Diagnostics preserve all individual boxes"), Diagnostic.ShadingVolumes.Num(), 4);
    TestTrue(TEXT("Diagnostics preserve order"), Diagnostic.ShadingVolumes == Input);
    TestTrue(TEXT("Diagnostics do not select regions"), Diagnostic.RegionRows.IsEmpty());
    PB->BlendWeight = 0.3f;
    TestTrue(TEXT("Coverage edits invalidate layout history"), BuildDeferredToonRegionPlan(Input, true).LayoutHash != Plan.LayoutHash);
    return true;
}
#endif
