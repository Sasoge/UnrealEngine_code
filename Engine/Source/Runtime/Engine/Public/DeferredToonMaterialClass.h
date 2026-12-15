// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "DeferredToonMaterialClass.generated.h"

// Serialized values are also the material graph wire format. 0 uses the volume defaults.
UENUM(BlueprintType)
enum class EDeferredToonMaterialClass : uint8
{
    Default = 0,
    Building = 1,
    Road = 2,
    Vegetation = 3,
    Metal = 4,
    Skin = 5,
    Custom = 6
};

class UCurveLinearColor;

USTRUCT(BlueprintType)
struct FDeferredToonClassBandOverride
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon", meta=(DisplayName="Override Band Color", ToolTip="Blend a single band over the class curve or inherited color."))
    bool bOverride = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon", meta=(HideAlphaChannel, EditCondition="bOverride", EditConditionHides))
    FLinearColor Color = FLinearColor::White;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon", meta=(ClampMin="0", ClampMax="1", EditCondition="bOverride", EditConditionHides))
    float Weight = 1.f;
};

USTRUCT(BlueprintType)
struct FDeferredToonClassPalette
{
    GENERATED_BODY()

    static constexpr int32 SlotCount = 8;

    FDeferredToonClassPalette() { Overrides.SetNum(SlotCount); }

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon", meta=(DisplayName="Class Palette Curve", ToolTip="Linear RGB sampled at each sorted band level. The curve blends over inherited colors, including the existing shadow tint."))
    TObjectPtr<UCurveLinearColor> Curve = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon", meta=(ClampMin="0", ClampMax="1", EditCondition="Curve != nullptr", EditConditionHides))
    float CurveWeight = 1.f;

    // Reserve slot 7 for the lit endpoint, even when fewer than eight bands are active.
    UPROPERTY(EditAnywhere, EditFixedSize, BlueprintReadWrite, Category="Toon", meta=(ToolTip="Slot 0 is the shadow, slots 1 to 6 are transitions, and slot 7 is always the brightest band."))
    TArray<FDeferredToonClassBandOverride> Overrides;
};

USTRUCT(BlueprintType)
struct FDeferredToonMaterialResponse
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon", meta=(ValidEnumValues="Building, Road, Vegetation, Metal, Skin, Custom"))
    EDeferredToonMaterialClass MaterialClass = EDeferredToonMaterialClass::Building;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon", meta=(ClampMin="0", ClampMax="1", DisplayName="Lit Base Color Influence"))
    float LitBaseColorWeight = 1.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon", meta=(ClampMin="0", ClampMax="1", DisplayName="Shadow Base Color Influence"))
    float ShadowBaseColorWeight = 1.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon", meta=(ClampMin="0", ClampMax="1", ToolTip="Blend the darkest band toward this class palette before shadow textures. Zero inherits the palette."))
    float ShadowTintWeight = 0.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon", meta=(HideAlphaChannel, EditCondition="ShadowTintWeight > 0.0", EditConditionHides))
    FLinearColor ShadowTint = FLinearColor::White;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Toon", meta=(DisplayName="Class Band Palette", ToolTip="Enable multiple light bands to edit. Disabled slots retain their settings."))
    FDeferredToonClassPalette BandPalette;
};
