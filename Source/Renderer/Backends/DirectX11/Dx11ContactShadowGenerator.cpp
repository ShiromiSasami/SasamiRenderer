#include "Renderer/Backends/DirectX11/Dx11ContactShadowGenerator.h"
#include "Renderer/Backends/DirectX11/Dx11ConversionUtils.h"

#if RHI_DIRECTX11

#include "Common/Tools/DebugOutput.h"

#include <cstring>

namespace SasamiEngine::Renderer::Backends::DirectX11
{
    namespace
    {
        // Mirrors NativeContactShadowCB.hlsli.
        struct Dx11ContactShadowConstants
        {
            float cameraPV[16];
            float invCameraPV[16];
            float cameraPos[4];
            float dirDir[4];
            float reflectionParams[4];      // zw = render size
            float contactShadowParams[4];   // x enable, y length, z thickness, w steps
        };
        static_assert((sizeof(Dx11ContactShadowConstants) % 16) == 0,
                      "D3D11 constant buffers must be 16-byte aligned.");
    }

    bool Dx11ContactShadowGenerator::Ensure(ID3D11Device* device, uint32_t width, uint32_t height)
    {
        if (device == nullptr || width == 0 || height == 0 || m_shaderCompileFailed) {
            return false;
        }
        if (!CreateShaders(device) || !CreateStates(device)) {
            return false;
        }
        if (m_width != width || m_height != height || !IsValid()) {
            if (!CreateTargets(device, width, height)) {
                return false;
            }
        }
        return IsValid();
    }

    bool Dx11ContactShadowGenerator::CreateShaders(ID3D11Device* device)
    {
        if (m_fullscreenVertexShader && m_maskShader && m_blurHShader && m_blurVShader) {
            return true;
        }
        Microsoft::WRL::ComPtr<ID3DBlob> vsBlob, maskBlob, blurHBlob, blurVBlob;
        if (!CompileDx11Shader(L"Effects/AmbientOcclusion/SSAO/SSAO_VS.hlsl", "VSMain", "vs_5_0", vsBlob) ||
            !CompileDx11Shader(L"Native/ContactShadow/NativeContactShadowMask_PS.hlsl", "PSMain", "ps_5_0", maskBlob) ||
            !CompileDx11Shader(L"Native/ContactShadow/NativeContactShadowBlur_PS.hlsl", "PSBlurH", "ps_5_0", blurHBlob) ||
            !CompileDx11Shader(L"Native/ContactShadow/NativeContactShadowBlur_PS.hlsl", "PSBlurV", "ps_5_0", blurVBlob)) {
            DebugLog("Dx11ContactShadowGenerator::CreateShaders: shader compilation failed.\n");
            m_shaderCompileFailed = true;
            return false;
        }
        if (FAILED(device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr,
                                              m_fullscreenVertexShader.GetAddressOf())) ||
            FAILED(device->CreatePixelShader(maskBlob->GetBufferPointer(), maskBlob->GetBufferSize(), nullptr,
                                             m_maskShader.GetAddressOf())) ||
            FAILED(device->CreatePixelShader(blurHBlob->GetBufferPointer(), blurHBlob->GetBufferSize(), nullptr,
                                             m_blurHShader.GetAddressOf())) ||
            FAILED(device->CreatePixelShader(blurVBlob->GetBufferPointer(), blurVBlob->GetBufferSize(), nullptr,
                                             m_blurVShader.GetAddressOf()))) {
            DebugLog("Dx11ContactShadowGenerator::CreateShaders: shader creation failed.\n");
            m_shaderCompileFailed = true;
            return false;
        }
        return true;
    }

    bool Dx11ContactShadowGenerator::CreateStates(ID3D11Device* device)
    {
        if (!m_linearSampler) {
            // The march samples depth through LinearWrap (s0), as on D3D12.
            D3D11_SAMPLER_DESC sampler{};
            sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            sampler.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
            sampler.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
            sampler.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
            sampler.MaxLOD = D3D11_FLOAT32_MAX;
            if (FAILED(device->CreateSamplerState(&sampler, m_linearSampler.GetAddressOf()))) {
                return false;
            }
        }
        if (!m_rasterizerState) {
            D3D11_RASTERIZER_DESC raster{};
            raster.FillMode = D3D11_FILL_SOLID;
            raster.CullMode = D3D11_CULL_NONE;
            raster.DepthClipEnable = TRUE;
            if (FAILED(device->CreateRasterizerState(&raster, m_rasterizerState.GetAddressOf()))) {
                return false;
            }
        }
        if (!m_depthStencilState) {
            D3D11_DEPTH_STENCIL_DESC depth{};
            depth.DepthEnable = FALSE;
            depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
            depth.DepthFunc = D3D11_COMPARISON_ALWAYS;
            if (FAILED(device->CreateDepthStencilState(&depth, m_depthStencilState.GetAddressOf()))) {
                return false;
            }
        }
        if (!m_blendState) {
            D3D11_BLEND_DESC blend{};
            blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            if (FAILED(device->CreateBlendState(&blend, m_blendState.GetAddressOf()))) {
                return false;
            }
        }
        if (!m_constantBuffer) {
            D3D11_BUFFER_DESC cbDesc{};
            cbDesc.ByteWidth = static_cast<UINT>(sizeof(Dx11ContactShadowConstants));
            cbDesc.Usage = D3D11_USAGE_DYNAMIC;
            cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            if (FAILED(device->CreateBuffer(&cbDesc, nullptr, m_constantBuffer.GetAddressOf()))) {
                return false;
            }
        }
        return true;
    }

    bool Dx11ContactShadowGenerator::CreateTargets(ID3D11Device* device, uint32_t width, uint32_t height)
    {
        m_width = 0;
        m_height = 0;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = width;
        desc.Height = height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        for (uint32_t i = 0; i < 3; ++i) {
            m_rtv[i].Reset();
            m_srv[i].Reset();
            m_texture[i].Reset();
            if (FAILED(device->CreateTexture2D(&desc, nullptr, m_texture[i].GetAddressOf())) ||
                FAILED(device->CreateRenderTargetView(m_texture[i].Get(), nullptr, m_rtv[i].GetAddressOf())) ||
                FAILED(device->CreateShaderResourceView(m_texture[i].Get(), nullptr, m_srv[i].GetAddressOf()))) {
                DebugLog("Dx11ContactShadowGenerator::CreateTargets: target creation failed.\n");
                m_rtv[2].Reset();
                return false;
            }
        }
        m_width = width;
        m_height = height;
        return true;
    }

    void Dx11ContactShadowGenerator::Draw(ID3D11DeviceContext* context, ID3D11PixelShader* shader, uint32_t target,
                                          ID3D11ShaderResourceView* const* srvs, uint32_t srvCount)
    {
        ID3D11RenderTargetView* rtv = m_rtv[target].Get();
        context->OMSetRenderTargets(1, &rtv, nullptr);
        D3D11_VIEWPORT viewport{};
        viewport.Width = static_cast<float>(m_width);
        viewport.Height = static_cast<float>(m_height);
        viewport.MaxDepth = 1.0f;
        context->RSSetViewports(1, &viewport);
        context->RSSetState(m_rasterizerState.Get());
        context->OMSetDepthStencilState(m_depthStencilState.Get(), 0);
        const float blendFactor[4] = {};
        context->OMSetBlendState(m_blendState.Get(), blendFactor, 0xffffffffu);
        context->IASetInputLayout(nullptr);
        context->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);
        context->IASetIndexBuffer(nullptr, DXGI_FORMAT_UNKNOWN, 0);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(m_fullscreenVertexShader.Get(), nullptr, 0);
        context->GSSetShader(nullptr, nullptr, 0);
        context->HSSetShader(nullptr, nullptr, 0);
        context->DSSetShader(nullptr, nullptr, 0);
        context->PSSetShader(shader, nullptr, 0);
        ID3D11SamplerState* sampler = m_linearSampler.Get();
        context->PSSetSamplers(0, 1, &sampler);
        ID3D11Buffer* cb = m_constantBuffer.Get();
        context->PSSetConstantBuffers(0, 1, &cb);
        context->PSSetShaderResources(0, srvCount, srvs);
        context->Draw(3, 0);
        ID3D11ShaderResourceView* nullSrvs[3] = {};
        context->PSSetShaderResources(0, 3, nullSrvs);
    }

    void Dx11ContactShadowGenerator::Render(ID3D11DeviceContext* context,
                                            ID3D11ShaderResourceView* depthSrv,
                                            ID3D11ShaderResourceView* normalSrv,
                                            const float viewProjection[16],
                                            const float invViewProjection[16],
                                            const float cameraPos[3],
                                            const float sunDir[3],
                                            uint32_t width,
                                            uint32_t height,
                                            const Params& params)
    {
        if (context == nullptr || depthSrv == nullptr || normalSrv == nullptr || !IsValid()) {
            return;
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(m_constantBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            Dx11ContactShadowConstants constants{};
            std::memcpy(constants.cameraPV, viewProjection, sizeof(constants.cameraPV));
            std::memcpy(constants.invCameraPV, invViewProjection, sizeof(constants.invCameraPV));
            std::memcpy(constants.cameraPos, cameraPos, sizeof(float) * 3);
            std::memcpy(constants.dirDir, sunDir, sizeof(float) * 3);
            constants.reflectionParams[2] = static_cast<float>(width);
            constants.reflectionParams[3] = static_cast<float>(height);
            constants.contactShadowParams[0] = 1.0f;
            constants.contactShadowParams[1] = params.lengthMeters;
            constants.contactShadowParams[2] = params.thicknessMeters;
            constants.contactShadowParams[3] = static_cast<float>(params.steps);
            std::memcpy(mapped.pData, &constants, sizeof(constants));
            context->Unmap(m_constantBuffer.Get(), 0);
        }

        ID3D11ShaderResourceView* maskInputs[2] = { depthSrv, normalSrv };
        Draw(context, m_maskShader.Get(), 0, maskInputs, 2);
        m_resultIndex = 0;
        if (params.blur) {
            ID3D11ShaderResourceView* blurH[3] = { depthSrv, normalSrv, m_srv[0].Get() };
            Draw(context, m_blurHShader.Get(), 1, blurH, 3);
            ID3D11ShaderResourceView* blurV[3] = { depthSrv, normalSrv, m_srv[1].Get() };
            Draw(context, m_blurVShader.Get(), 2, blurV, 3);
            m_resultIndex = 2;
        }
        context->OMSetRenderTargets(0, nullptr, nullptr);
    }
}

#endif // RHI_DIRECTX11
