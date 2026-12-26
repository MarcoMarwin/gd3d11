#pragma once
#include "D3D11PFX_Effect.h"
#include <array>
#include <wrl/client.h>

class D3D11PFX_XeGTAO : public D3D11PFX_Effect {
public:
    explicit D3D11PFX_XeGTAO( D3D11PfxRenderer* renderer );
    ~D3D11PFX_XeGTAO() override = default;

    XRESULT Render( RenderToTextureBuffer* fxbuffer ) override { return XR_FAILED; }
    XRESULT Render( ID3D11ShaderResourceView* depthSRV,
                    ID3D11ShaderResourceView* normalsSRV,
                    ID3D11ShaderResourceView* npcMaskSRV,
                    ID3D11RenderTargetView* outputRTV );
    void ResetHistory() { m_hasHistory = false; }

private:
    struct AOTermTexture {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> uintSRV;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> unormSRV;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uintUAV;
    };

    struct HistoryTexture {
        // Two single-component R32_FLOAT textures (100% guaranteed typed UAV store format in D3D11.0).
        Microsoft::WRL::ComPtr<ID3D11Texture2D> aoTex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> aoSRV;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> aoUAV;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> depthTex;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> depthSRV;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> depthUAV;
    };

    bool EnsureResources( UINT width, UINT height );
    bool CreateAOTermTexture( UINT width, UINT height, AOTermTexture& texture );
    bool CreateHistoryTexture( UINT width, UINT height, HistoryTexture& texture );
    void ReleaseResources();

    UINT m_width = 0;
    UINT m_height = 0;
    uint32_t m_frameIndex = 0;
    uint32_t m_historyIndex = 0;
    bool m_hasHistory = false;
    XMFLOAT4X4 m_prevViewProj = {};
    float3 m_prevCamPos = float3( 0.0f, 0.0f, 0.0f );
    float3 m_prevCamForward = float3( 0.0f, 0.0f, 1.0f );

    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_workingDepth;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_workingDepthSRV;
    std::array<Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView>, 5> m_workingDepthUAVs;

    AOTermTexture m_aoTermA;
    AOTermTexture m_aoTermB;
    HistoryTexture m_historyA;
    HistoryTexture m_historyB;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_temporalCB;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_edges;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_edgesSRV;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_edgesUAV;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_hilbertLUT;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_hilbertLUTSRV;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> m_pointClampSampler;
};
