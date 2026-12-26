#pragma once
#if WITH_EDITOR
#include "ScreenPass.h"

class FSceneTextureUniformParameters;
bool IsToonGlobalSDFDebugRequested();
FScreenPassTextureSlice AddToonBVHDebugPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FScreenPassTextureSlice Input,
                                            TRDGUniformBufferRef<FSceneTextureUniformParameters> Textures);
#endif
