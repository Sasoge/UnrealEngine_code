#include "Engine/DeferredToonShadingProfile.h"
#include "DeferredToonVolumeSceneProxy.h"
#include "Curves/CurveLinearColor.h"
#include "Misc/AutomationTest.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeferredToonSharedStyleTest, "Engine.DeferredToon.SharedShadingProfile",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeferredToonSharedStyleTest::RunTest(const FString& Parameters)
{
    auto* A = NewObject<UDeferredToonVolumeComponent>();
    auto* B = NewObject<UDeferredToonVolumeComponent>();
    auto* Profile = NewObject<UDeferredToonShadingProfile>();
    auto Compare = [this](const UDeferredToonVolumeComponent* Local, const UDeferredToonShadingProfile* Shared)
    {
#define TOON_SHARED_FIELD(Name) \
        { const FProperty* L = FindFProperty<FProperty>(Local->GetClass(), TEXT(#Name)); \
          const FProperty* S = FindFProperty<FProperty>(Shared->GetClass(), TEXT(#Name)); \
          TestTrue(TEXT(#Name " type/default/copy"), L && S && L->SameType(S) \
            && L->Identical(L->ContainerPtrToValuePtr<void>(Local), S->ContainerPtrToValuePtr<void>(Shared))); }
#include "DeferredToonSharedStyleFields.inl"
#undef TOON_SHARED_FIELD
    };
    Compare(A, Profile); // New profiles must match the legacy component defaults.
    A->OutputMode = EDeferredToonVolumeOutputMode::DirectLightGrade;
    A->OtherLightingWeight = 0.37f;
    A->DirectSpecularStyle = EDeferredToonDirectSpecularStyle::HardMultiBand;
    A->DirectSpecularIntensity = 0.65f;
    A->bEnableOutline = true;
    A->OutlineColor = FLinearColor::Blue;
    A->ShadowTextureTiling = FVector2D(3, 7);
    A->RegionTextureOrigin = FVector(13, 27, 54);
    A->RegionTextureRotation = FRotator(15, 35, 0);
    A->RegionTextureSize = FVector(200, 500, 1000);
    A->ApplyFourLightBands();
    A->LightingColorCurve = NewObject<UCurveLinearColor>();
    A->LightingColorCurve->FloatCurves[0].AddKey(1.f, 0.27f);
    A->Priority = 17;
    A->BoxExtent = FVector(200, 300, 400);
    Profile->CopyFromVolume(A);
    Compare(A, Profile);
    B->Priority = -4;
    B->BlendWeight = 0.6f;
    B->SetSharedShadingProfile(Profile);
    B->SetComposition(EDeferredToonVolumeComposition::Region);
    {
        TUniquePtr<FDeferredToonVolumeSceneProxy> Local(A->CreateSceneProxy()), Shared(B->CreateSceneProxy());
        TestEqual(TEXT("Shared output"), Shared->OutputMode, Local->OutputMode);
        TestEqual(TEXT("Shared diffuse bands"), Shared->LightBandCount, Local->LightBandCount);
        TestEqual(TEXT("Shared outline"), Shared->OutlineColor, Local->OutlineColor);
        TestEqual(TEXT("Shared specular"), Shared->DirectSpecularIntensity, Local->DirectSpecularIntensity);
        TestEqual(TEXT("Shared sampled curve"), Shared->ToonLitColor, Local->ToonLitColor);
        TestEqual(TEXT("Region priority remains local"), Shared->GetPriority(), -4);
        TestEqual(TEXT("Region blending remains local"), Shared->BlendWeight, 0.6f);
        TestFalse(TEXT("Legacy remains default"), Local->bRegionComposition);
        TestTrue(TEXT("Region is opt-in per component"), Shared->bRegionComposition);
        TestTrue(TEXT("Region frame copied from profile"), Shared->WorldToRegionTexture.Equals(Local->WorldToRegionTexture));
        TestTrue(TEXT("Shared identity"), Shared->ShadingGroupKey == FObjectKey(Profile));
    }
    auto* Copy = NewObject<UDeferredToonShadingProfile>();
    Copy->CopyFromVolume(B); // Copies effective shared values, not dormant locals.
    Compare(A, Copy);
    B->MakeShadingLocal();
    TestNull(TEXT("Detach clears reference"), B->SharedShadingProfile.Get());
    Compare(B, Profile);
    TestEqual(TEXT("Detach preserves region"), B->Priority, -4);
    B->SetSharedShadingProfile(Profile);
    Profile->DirectSpecularIntensity = 0.21f;
    Profile->NotifyShadingChanged();
    TUniquePtr<FDeferredToonVolumeSceneProxy> Updated(B->CreateSceneProxy());
    TestEqual(TEXT("Proxy resolves current asset"), Updated->DirectSpecularIntensity, 0.21f);
    TestEqual(TEXT("Dormant local value preserved"), B->DirectSpecularIntensity, 0.65f);
    B->SetSharedShadingProfile(nullptr);
    TUniquePtr<FDeferredToonVolumeSceneProxy> Restored(B->CreateSceneProxy());
    TestEqual(TEXT("Clearing restores local settings"), Restored->DirectSpecularIntensity, 0.65f);
    return true;
}
#endif
