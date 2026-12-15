// Copyright Epic Games, Inc. All Rights Reserved.
#include "Components/DeferredToonVolumeComponent.h"
#include "Engine/DeferredToonShadingProfile.h"
#include "DeferredToonVolumeSceneProxy.h"
#include "Misc/AutomationTest.h"
#include "Curves/CurveLinearColor.h"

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeferredToonClassPaletteTest, "Engine.DeferredToon.ClassPalette",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeferredToonClassPaletteTest::RunTest(const FString& Parameters)
{
    auto* Volume = NewObject<UDeferredToonVolumeComponent>();
    Volume->OutputMode = EDeferredToonVolumeOutputMode::DirectLightGrade;
    Volume->bUseLightBands = true;
    const auto MakeBand = [](float Threshold, float Level)
    {
        FDeferredToonLightBand Band;
        Band.MinResponse = Threshold;
        Band.Value = Level;
        Band.bOverrideColor = true;
        Band.Color = FLinearColor::Blue;
        return Band;
    };
    const auto Dark = MakeBand(0.f, 0.f);
    const auto First = MakeBand(.2f, .5f);
    const auto Second = MakeBand(.6f, .5f);
    const auto Bright = MakeBand(.9f, 1.f);
    Volume->LightBands = {Bright, Dark, Second, First};
    FDeferredToonMaterialResponse Building;
    Building.ShadowTint = FLinearColor::Red;
    Building.ShadowTintWeight = .75f;
    Volume->SetMaterialResponses({Building}, false);
    constexpr int32 Base = FDeferredToonVolumeSceneProxy::MaxLightBands;
    const FDeferredToonVolumeSceneProxy Legacy(Volume);
    TestTrue(TEXT("Old shadow and no double tint"), Legacy.LightBandColors[Base] == FVector4f(.75f, 0, .25f, 1));
    TestTrue(TEXT("Identical transitions merge"), Legacy.LightBandColors[Base + 2] == FVector4f(0, 0, 1, 2));

    auto& Palette = Building.BandPalette;
    Palette.Curve = NewObject<UCurveLinearColor>();
    for (int32 Channel = 0; Channel < 3; ++Channel)
    {
        Palette.Curve->FloatCurves[Channel].AddKey(0.f, 0.f);
        Palette.Curve->FloatCurves[Channel].AddKey(1.f, Channel == 1 ? 1.f : 0.f);
    }
    Palette.CurveWeight = .5f;
    Palette.Overrides[2].bOverride = true;
    Palette.Overrides[2].Color = FLinearColor::Red;
    Palette.Overrides[2].Weight = .5f;
    Palette.Overrides.Last().bOverride = true;
    Palette.Overrides.Last().Color = FLinearColor::White;
    Volume->SetMaterialResponses({Building}, false);
    auto* Profile = NewObject<UDeferredToonShadingProfile>();
    Profile->CopyFromVolume(Volume);
    Volume->SetSharedShadingProfile(Profile);
    const FDeferredToonVolumeSceneProxy Four(Volume);
    TestTrue(TEXT("Class curve samples level not threshold"), Four.LightBandColors[Base + 1].Equals(FVector4f(0, .25f, .5f, 2)));
    TestTrue(TEXT("Override on top of curve also splits outline"), Four.LightBandColors[Base + 2].Equals(FVector4f(.5f, .125f, .25f, 3)));
    TestTrue(TEXT("Unlisted class keeps global palette"), Four.LightBandColors[Base * 2 + 2] == FVector4f(0, 0, 1, 2));
    Profile->LightBands = {Bright, Dark, First};
    const FDeferredToonVolumeSceneProxy Three(Volume);
    TestTrue(TEXT("Three keeps first transition and white endpoint"), Three.LightBandColors[Base + 1] == Four.LightBandColors[Base + 1]
        && Three.LightBandColors[Base + 2] == FVector4f(1, 1, 1, 3));
    Profile->LightBands = {Bright, Dark};
    const FDeferredToonVolumeSceneProxy Two(Volume);
    TestTrue(TEXT("Two keeps both endpoints"), Two.LightBandColors[Base] == Four.LightBandColors[Base]
        && Two.LightBandColors[Base + 1] == FVector4f(1, 1, 1, 2));
    Profile->LightBands = Volume->LightBands;
    Volume->MakeShadingLocal();
    const FDeferredToonVolumeSceneProxy Restored(Volume);
    TestTrue(TEXT("Four restored after make local"), Restored.LightBandColors[Base + 2] == Four.LightBandColors[Base + 2]);
    Volume->bUseLightBands = false;
    const FDeferredToonVolumeSceneProxy Binary(Volume);
    TestTrue(TEXT("No bands retains binary tint"), Binary.LightBandCount == 0 && Binary.MaterialTints[1] == Legacy.MaterialTints[1]);
    return true;
}
#endif
