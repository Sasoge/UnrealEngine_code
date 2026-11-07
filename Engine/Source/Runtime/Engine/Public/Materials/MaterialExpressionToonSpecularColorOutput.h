// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Materials/MaterialExpressionCustomOutput.h"
#include "MaterialExpressionToonSpecularColorOutput.generated.h"

/** Per-pixel surface-color endpoint for Deferred Toon hard highlights; native BRDF stays unchanged. */
UCLASS(MinimalAPI, collapsecategories, hidecategories=Object,
    meta=(DisplayName="Toon Specular Color", ToolTip="Material color endpoint for Deferred Toon hard highlights in Direct Light Grade. Connect a color parameter or texture RGB (linear 0..1). Band 0 keeps the shaded surface without direct specular; band 1 reaches this color at strength 1. Ignores box tint. Supports opaque/masked Default Lit and Toon in desktop deferred rendering. Preview data with 33/34. / 材质高光目标色：直接光调色的硬边高光按档位插值到此颜色，不乘盒体染色。"))
class UMaterialExpressionToonSpecularColorOutput : public UMaterialExpressionCustomOutput
{
    GENERATED_UCLASS_BODY()

    UPROPERTY(meta=(RequiredInput="false", ToolTip="Linear material highlight color (0..1). / 线性高光颜色。"))
    FExpressionInput Color;

    UPROPERTY(EditAnywhere, Category="Highlight Color", meta=(HideAlphaChannel, DisplayName="Default Color", ToolTip="Used when Color is disconnected. / Color 未连接时使用。"))
    FLinearColor ConstColor = FLinearColor::White;

#if WITH_EDITOR
    virtual int32 Compile(FMaterialCompiler* Compiler, int32 OutputIndex) override;
    virtual void GetCaption(TArray<FString>& OutCaptions) const override;
    virtual FExpressionInput* GetInput(int32 InputIndex) override;
    virtual FName GetInputName(int32 InputIndex) const override;
    virtual EMaterialValueType GetInputValueType(int32 InputIndex) override { return MCT_Float3; }
    virtual FText GetKeywords() const override;
#endif

    virtual FString GetFunctionName() const override { return TEXT("GetToonSpecularColor"); }
    virtual FString GetDisplayName() const override { return TEXT("Toon Specular Color"); }
};
