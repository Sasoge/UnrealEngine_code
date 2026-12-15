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
};
