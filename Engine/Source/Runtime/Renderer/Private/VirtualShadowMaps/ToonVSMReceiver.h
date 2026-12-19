#pragma once

#include "ShaderParameterStruct.h"
#include "ToonVSMReceiverDefinitions.h"

class FViewInfo;
class FSceneInterface;
class UWorld;

void UpdateToonStructureLevel(UWorld& World);
void ReleaseToonStructureLevel(const FSceneInterface* Scene);
bool IsToonEnvironmentDetailEnabled(const FViewInfo& View);

BEGIN_SHADER_PARAMETER_STRUCT(FToonVSMReceiverParameters, )
    SHADER_PARAMETER(uint32, ToonVSMRowCount)
    SHADER_PARAMETER(uint32, ToonVSMMode)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, ToonStructureRows)
END_SHADER_PARAMETER_STRUCT()

void SetupToonVSMReceivers(FRDGBuilder& GraphBuilder, FToonVSMReceiverParameters& Out, const FViewInfo& View, bool bOpaque);
