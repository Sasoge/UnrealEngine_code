// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Materials/MaterialExpressionCustomOutput.h"
#include "DeferredToonMaterialClass.h"
#include "MaterialExpressionToonMaterialClassOutput.generated.h"

UCLASS(MinimalAPI, collapsecategories, hidecategories=Object,
    meta=(DisplayName="Toon Material Class", ToolTip="Set the deferred toon response per material. Connect a scalar parameter for per-instance selection. / 设置材质分类，连接标量参数可在材质实例中指定类别。"))
class UMaterialExpressionToonMaterialClassOutput : public UMaterialExpressionCustomOutput
{
    GENERATED_UCLASS_BODY()

    UPROPERTY(meta=(RequiredInput="false", ToolTip="0 default, 1 building, 2 road, 3 vegetation, 4 metal, 5 skin, 6 custom. Overrides the dropdown."))
    FExpressionInput ClassId;

    UPROPERTY(EditAnywhere, Category="Toon", meta=(DisplayName="Material Class / 材质分类"))
    EDeferredToonMaterialClass MaterialClass = EDeferredToonMaterialClass::Building;

#if WITH_EDITOR
    virtual int32 Compile(FMaterialCompiler* Compiler, int32 OutputIndex) override;
    virtual void GetCaption(TArray<FString>& OutCaptions) const override;
    virtual EMaterialValueType GetInputValueType(int32 InputIndex) override { return MCT_Float1; }
#endif
    virtual FString GetFunctionName() const override { return TEXT("GetToonMaterialClass"); }
    virtual FString GetDisplayName() const override { return TEXT("Toon Material Class"); }
};
