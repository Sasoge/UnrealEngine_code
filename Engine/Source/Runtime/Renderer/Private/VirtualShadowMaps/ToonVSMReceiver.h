#pragma once

#include "ShaderParameterStruct.h"
#include "ToonVSMReceiverDefinitions.h"

class FViewInfo;

BEGIN_SHADER_PARAMETER_STRUCT(FToonVSMReceiverParameters, )
    SHADER_PARAMETER(uint32, ToonVSMRowCount)
    SHADER_PARAMETER(uint32, ToonVSMMode)
    SHADER_PARAMETER_ARRAY(FVector4f, ToonVSMRows, [TOON_VSM_MAX_ROWS * 4])
END_SHADER_PARAMETER_STRUCT()

void SetupToonVSMReceivers(FToonVSMReceiverParameters& Out, const FViewInfo& View, bool bOpaque);
