#pragma once

#include "CoreTypes.h"

// Project-reserved Custom Stencil ID, outside the shadow-channel range 0x80..0x87.
inline constexpr uint8 ToonCloudStencilValue = 73;

// Bits 7 and 0..2 keep their receiver semantics when a cloud also uses shadow channels.
inline constexpr uint8 ToonCloudWithShadowChannels = 0xC0;

inline uint8 GetToonCustomStencilValue(uint8 Stencil, uint8 ShadowChannels)
{
    if (ShadowChannels == 0) { return Stencil; }
    return (Stencil == ToonCloudStencilValue ? ToonCloudWithShadowChannels : 0x80u) | (ShadowChannels & 7u);
}
