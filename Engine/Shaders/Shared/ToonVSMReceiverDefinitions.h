#pragma once

// Bit 6 follows VSM_PROJ_FLAG_USE_RECEIVER_MASK in VirtualShadowMapDefinitions.h.
// A channel light can subtract shadow even without a positive diffuse response.
#define VSM_PROJ_FLAG_TOON_CHANNEL_LIGHT (1U << 6)
#define TOON_STRUCTURE_LINEAR_ROWS 4
#define TOON_VSM_MAX_ROWS 4096
