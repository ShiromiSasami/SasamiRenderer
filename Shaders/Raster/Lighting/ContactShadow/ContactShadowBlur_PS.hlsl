// Separable cross-bilateral blur of the contact-shadow mask (bilateral filter: Tomasi & Manduchi
// 1998; geometry edge-stopping weights as in SVGF, Schied et al. 2017). A 9-tap Gaussian
// (sigma 2 px) per direction, each tap weighted by
//   - plane distance: how far the tap's world point lies off the centre pixel's tangent plane,
//     relative to the camera distance (so it neither smears across depth edges nor rejects the
//     neighbours of a receding floor, where plain depth differences grow with distance), and
//   - normal similarity: pow(N0.N, 16), so a shadow does not bleed around a corner.
// Sky taps and taps off screen are skipped. Two entry points: PSBlurH (raw -> horizontal) and
// PSBlurV (horizontal -> final).

#include "Shared/Common/LightCB.hlsli"
#include "Raster/Lighting/ContactShadow/ContactShadowBlurBody.hlsli"
