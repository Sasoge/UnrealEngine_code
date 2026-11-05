// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Materials/MaterialExpressionCustomOutput.h"
#include "MaterialExpressionToonSpecularColorOutput.generated.h"

/** Per-pixel artistic highlight color. Exports data only; does not change the native BRDF. */
UCLASS(MinimalAPI, collapsecategories, hidecategories=Object,
    meta=(DisplayName="Toon Specular Color", ToolTip="Exports a material highlight color for Deferred Toon. Connect a color parameter or texture RGB. Linear RGB is clamped to 0..1. Supports opaque/masked Default Lit and Toon in the desktop deferred renderer. Preview with Toon debug 33/34; this node does not yet change highlight composition. / 材质高光颜色：连接颜色参数或纹理 RGB，使用调试视图 33/34 预览。"))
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
