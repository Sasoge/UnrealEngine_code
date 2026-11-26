#pragma once

#include "Engine/DataAsset.h"
#include "Components/SceneComponent.h"
#include "GameFramework/Info.h"
#include "DeferredToonDistanceProfile.generated.h"

class FSceneViewExtensionBase;

UCLASS(BlueprintType, meta=(DisplayName="Toon Distance LOD Profile"))
class ENGINE_API UDeferredToonDistanceProfile : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Distance LOD", meta=(DisplayName="中景起始距离 / Middle Start", Units="m", ClampMin="0.0"))
    float MiddleStartMeters = 15.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Distance LOD", meta=(DisplayName="远景起始距离 / Far Start", Units="m", ClampMin="0.0"))
    float FarStartMeters = 40.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Distance LOD", meta=(DisplayName="剪影起始距离 / Silhouette Start", Units="m", ClampMin="0.0"))
    float SilhouetteStartMeters = 80.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Far Diffuse", meta=(DisplayName="远景细节简化半径 / Filter Radius", ClampMin="0.0", ClampMax="12.0", ToolTip="Radius in display pixels for grouping distant facade colors."))
    float FarFilterRadius = 4.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Far Diffuse", meta=(DisplayName="远景顶档亮度 / Top Luminance", ClampMin="0.0001"))
    float FarTopLuminance = 1.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Distance LOD", meta=(DisplayName="剪影颜色 / Silhouette Color", HideAlphaChannel))
    FLinearColor SilhouetteColor = FLinearColor(0.15f, 0.22f, 0.34f);
};

UCLASS(ClassGroup=(Rendering), meta=(BlueprintSpawnableComponent, DisplayName="Toon Distance LOD"))
class ENGINE_API UDeferredToonDistanceComponent : public USceneComponent
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Distance LOD", meta=(DisplayName="距离风格资产 / Distance Profile"))
    TObjectPtr<UDeferredToonDistanceProfile> Profile;

protected:
    virtual void OnRegister() override;
    virtual void OnUnregister() override;

private:
    TSharedPtr<FSceneViewExtensionBase, ESPMode::ThreadSafe> ViewExtension;
};

UCLASS(meta=(DisplayName="Toon Distance LOD Controller"))
class ENGINE_API ADeferredToonDistanceController : public AInfo
{
    GENERATED_BODY()
public:
    ADeferredToonDistanceController();

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Distance LOD")
    TObjectPtr<UDeferredToonDistanceComponent> DistanceComponent;
};
