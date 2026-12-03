#pragma once

#include "Renderer/RHI/GraphicsDevice.h"

#include <cstdint>

#if RHI_DIRECTX11
#include <d3d11.h>
#endif

namespace SasamiEngine::Renderer::Backends::DirectX11
{
#if RHI_DIRECTX11
    // Directional contact shadow for the DirectX 11 native forward path (CS-2a): the same mask
    // march and cross-bilateral blur the D3D12 ContactShadowRenderPass runs, driven here through
    // NativeContactShadowMask_PS / NativeContactShadowBlur_PS, which include the shared bodies
    // (ContactShadowMaskBody.hlsli / ContactShadowBlurBody.hlsli). Depth and world normals come from
    // Dx11DepthNormalPrepass, like Dx11SsaoGenerator. The mesh pixel shader multiplies the direct
    // sun term by Srv() (t5).
    class Dx11ContactShadowGenerator
    {
    public:
        struct Params
        {
            float lengthMeters = 0.75f;
            float thicknessMeters = 0.05f;
            uint32_t steps = 12u;
            bool blur = true;
        };

        // Compiles the shaders on first call and (re)allocates the three R8 targets on resize.
        bool Ensure(ID3D11Device* device, uint32_t width, uint32_t height);

        // Mask, then (when params.blur) horizontal and vertical blur. Restores nothing beyond
        // unbinding what it read; the caller re-binds its own targets.
        void Render(ID3D11DeviceContext* context,
                    ID3D11ShaderResourceView* depthSrv,
                    ID3D11ShaderResourceView* normalSrv,
                    const float viewProjection[16],
                    const float invViewProjection[16],
                    const float cameraPos[3],
                    const float sunDir[3],
                    uint32_t width,
                    uint32_t height,
                    const Params& params);

        // The visibility term the mesh shader reads, 1.0 = lit. Valid after Render.
        ID3D11ShaderResourceView* Srv() const { return m_srv[m_resultIndex].Get(); }
        bool IsValid() const { return m_maskShader != nullptr && m_rtv[2] != nullptr; }

    private:
        bool CreateShaders(ID3D11Device* device);
        bool CreateStates(ID3D11Device* device);
        bool CreateTargets(ID3D11Device* device, uint32_t width, uint32_t height);
        void Draw(ID3D11DeviceContext* context, ID3D11PixelShader* shader, uint32_t target,
                  ID3D11ShaderResourceView* const* srvs, uint32_t srvCount);

        // [0] raw mask, [1] horizontal blur, [2] final.
        Microsoft::WRL::ComPtr<ID3D11Texture2D> m_texture[3];
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_rtv[3];
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_srv[3];

        Microsoft::WRL::ComPtr<ID3D11VertexShader> m_fullscreenVertexShader;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> m_maskShader;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> m_blurHShader;
        Microsoft::WRL::ComPtr<ID3D11PixelShader> m_blurVShader;
        Microsoft::WRL::ComPtr<ID3D11SamplerState> m_linearSampler;
        Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_rasterizerState;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depthStencilState;
        Microsoft::WRL::ComPtr<ID3D11BlendState> m_blendState;
        Microsoft::WRL::ComPtr<ID3D11Buffer> m_constantBuffer;

        uint32_t m_width = 0;
        uint32_t m_height = 0;
        uint32_t m_resultIndex = 2;
        bool m_shaderCompileFailed = false;
    };
#endif
}

namespace SasamiEngine { using namespace Renderer; }
