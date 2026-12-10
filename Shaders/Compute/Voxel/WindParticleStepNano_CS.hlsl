//
// WindParticleStepNano_CS.hlsl
// WindParticleStep_CS reading the field from NanoVDB grids (GpuWindFieldBuffers::UploadSparse) instead of
// dense structured buffers. Same bindings and StepParams; only the t0-t3 contents differ.
//

#define WIND_FIELD_NANOVDB 1
#include "Compute/Voxel/WindParticleStep_CS.hlsl"
