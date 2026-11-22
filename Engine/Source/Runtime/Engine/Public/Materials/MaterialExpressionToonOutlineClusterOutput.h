// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Materials/MaterialExpressionCustomOutput.h"
#include "MaterialExpressionToonOutlineClusterOutput.generated.h"

UCLASS(MinimalAPI, collapsecategories, hidecategories=Object,
    meta=(DisplayName="Toon Outline Cluster", ToolTip="Merge depth outlines between marked pixels in deferred toon volumes. Connect a 0/1 parameter or use the node alone to mark this material. / 合并相邻标记像素间的深度描边。"))
class UMaterialExpressionToonOutlineClusterOutput : public UMaterialExpressionCustomOutput
{
    GENERATED_UCLASS_BODY()

    UPROPERTY(meta=(RequiredInput="false", ToolTip="1 marks the visible pixel, 0 preserves regular outlines. Defaults to 1."))
    FExpressionInput Mask;

#if WITH_EDITOR
    virtual int32 Compile(FMaterialCompiler* Compiler, int32 OutputIndex) override;
    virtual void GetCaption(TArray<FString>& OutCaptions) const override;
    virtual EMaterialValueType GetInputValueType(int32 InputIndex) override { return MCT_Float1; }
#endif

    virtual FString GetFunctionName() const override { return TEXT("GetToonOutlineCluster"); }
    virtual FString GetDisplayName() const override { return TEXT("Toon Outline Cluster"); }
};
