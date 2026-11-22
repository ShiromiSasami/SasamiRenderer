// Constant buffer of the native-backend contact shadow mask/blur passes (Dx11ContactShadowGenerator).
// Declares the LightCB field names ContactShadowMaskBody / ContactShadowBlurBody expect, so the
// D3D12 and native passes run the same shader bodies. Field order matches Dx11ContactShadowConstants.
cbuffer NativeContactShadowCB : register(b0)
{
    row_major float4x4 u_cameraPV;
    row_major float4x4 u_invCameraPV;
    float4 u_cameraPos;              // xyz camera world position
    float4 u_dirDir;                 // xyz direction the sun light travels
    float4 u_reflectionParams;       // zw render size in pixels
    float4 u_contactShadowParams;    // x enable, y length (m), z thickness (m), w steps
}
