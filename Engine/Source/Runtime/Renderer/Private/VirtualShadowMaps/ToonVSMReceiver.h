#pragma once

#include "ShaderParameterStruct.h"
#include "ToonVSMReceiverDefinitions.h"

class FViewInfo;
class FSceneInterface;
class UWorld;

void UpdateToonStructureLevel(UWorld& World);
void ReleaseToonStructureLevel(const FSceneInterface* Scene);
bool IsToonEnvironmentDetailEnabled(const FViewInfo& View);

// The same representation is used in mesh space and in the scene snapshot.
// Along and Up are half axes. Normal includes the scale of the depth tolerance.
struct FToonWindowPlane
{
    FVector Center, Along, Up, Normal;
    int32 Panes;
    // Local depth of a matched balcony and its upper bound on the window.
    FVector2f Balcony = FVector2f::ZeroVector;
    uint32 SketchSeed = 0;
    uint32 BalconyRow = 0; // One-based registered row, zero for an unmatched opening.
    // Paired returns, ordered by signed position along the window, including mirrored components.
    FIntPoint ReturnRows = FIntPoint::ZeroValue;
    FVector2f ReturnX = FVector2f::ZeroVector;
    float ReturnBottom = 0;
    // Signed pitch selects U (+) or V (-). Pitch and full width are fractions
    // of the half-axis, so both follow instance scale. Relief stays in local cm.
    FVector3f Grille = FVector3f::ZeroVector;
};
#if WITH_EDITOR
TConstArrayView<FVector4f> GetToonMirrorWindowGrid(const FViewInfo& View, FVector3f& Origin, uint32& Header);
#endif
TConstArrayView<FToonWindowPlane> GetToonWindowPlanes(const FViewInfo& View);

BEGIN_SHADER_PARAMETER_STRUCT(FToonVSMReceiverParameters, )
    SHADER_PARAMETER(uint32, ToonVSMRowCount)
    SHADER_PARAMETER(uint32, ToonVSMMode)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, ToonStructureRows)
END_SHADER_PARAMETER_STRUCT()

void SetupToonVSMReceivers(FRDGBuilder& GraphBuilder, FToonVSMReceiverParameters& Out, const FViewInfo& View, bool bOpaque);
