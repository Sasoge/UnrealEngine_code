// Copyright Epic Games, Inc. All Rights Reserved.
#include "Components/DeferredToonVolumeComponent.h"
#include "Engine/DeferredToonShadingProfile.h"
#include "DeferredToonVolumeSceneProxy.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeferredToonMaterialResponseTest, "Engine.DeferredToon.MaterialResponse",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeferredToonMaterialResponseTest::RunTest(const FString& Parameters)
{
    auto* Volume = NewObject<UDeferredToonVolumeComponent>();
    Volume->SetBaseColorWeight(0.7f);
    const FDeferredToonVolumeSceneProxy Original(Volume);
    TestTrue(TEXT("Legacy influence and disabled split"), Original.MaterialWeights[0] == FVector4f(.7f, .7f, 0.f, 0.f));

    Volume->SetBaseColorWeights(true, .9f, .25f);
    FDeferredToonMaterialResponse Road;
    Road.MaterialClass = EDeferredToonMaterialClass::Road;
    Road.ShadowBaseColorWeight = .5f;
    FDeferredToonMaterialResponse Last = Road;
    Last.LitBaseColorWeight = 1.2f;
    Last.ShadowBaseColorWeight = -.1f;
    Last.ShadowTint = FLinearColor::Red;
    Last.ShadowTintWeight = .75f;
    Volume->SetMaterialResponses({Road, Last}, true);
    auto* Profile = NewObject<UDeferredToonShadingProfile>();
    Profile->CopyFromVolume(Volume);
    Volume->SetMaterialResponses({}, false);
    Volume->SetBaseColorWeights(false, 0.f, 0.f);
    Volume->SetSharedShadingProfile(Profile);
    const FDeferredToonVolumeSceneProxy Shared(Volume);
    TestTrue(TEXT("Class override, bounds and last row wins"), Shared.MaterialWeights[2] == FVector4f(1.f,0.f,0.f,0.f));
    TestTrue(TEXT("Tint strength"), Shared.MaterialTints[2] == FVector4f(1.f,0.f,0.f,.75f));
    TestTrue(TEXT("Unlisted class inherits both defaults"), Shared.MaterialWeights[3] == FVector4f(.9f,.25f,0.f,0.f));
    TestTrue(TEXT("Split and inference survive sharing"), Shared.MaterialWeights[0] == FVector4f(.9f,.25f,1.f,1.f));
    Volume->MakeShadingLocal();
    const FDeferredToonVolumeSceneProxy Local(Volume);
    TestTrue(TEXT("Make local keeps response"), !Volume->SharedShadingProfile && Volume->MaterialResponses.Num() == 2
        && Local.MaterialWeights[2] == Shared.MaterialWeights[2] && Local.MaterialTints[2] == Shared.MaterialTints[2]);
    return true;
}
#endif
