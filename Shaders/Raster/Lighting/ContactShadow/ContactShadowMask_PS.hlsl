// Directional-light screen-space contact shadow, written per pixel into an R8 mask so it can be
// denoised (ContactShadowBlur_PS) before DeferredLighting_PS reads it. The march itself is the
// one DeferredLighting used inline (PBR_ContactShadow.hlsli): 12 jittered steps give a binary
// hit/miss per pixel, which is what showed up as isolated black dots next to contact edges.

#include "Shared/Common/LightCB.hlsli"
#include "Raster/Lighting/ContactShadow/ContactShadowMaskBody.hlsli"
