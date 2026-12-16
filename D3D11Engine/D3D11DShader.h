#pragma once
#include "D3D11GraphicsShader.h"
#include "d3d11.h"
#include "wrl/client.h"

class D3D11ConstantBuffer;

class D3D11DShader : public D3D11GraphicsShader {
public:
    D3D11DShader();
    ~D3D11DShader() override;

    /** Loads shader */
    XRESULT LoadShader( const char* file, const char* entryPoint, const std::vector<D3D_SHADER_MACRO>& makros = std::vector<D3D_SHADER_MACRO>() );

    /** Applies the shader */
    XRESULT Apply() override;

    /** Returns the shader */
    Microsoft::WRL::ComPtr<ID3D11DomainShader> GetShader() const { return DomainShader; }

    void BindResource( StringID name, ID3D11ShaderResourceView* srv ) override;
    void BindSampler( StringID name, ID3D11SamplerState* sampler ) override;
    void BindBuffer( StringID name, D3D11ConstantBuffer* buffer ) override;
    void BindBuffer( UINT slot, D3D11ConstantBuffer* buffer ) override;
    void BindPooledBuffer( UINT slot, const ConstantBufferAllocation& allocation ) override;

private:
    Microsoft::WRL::ComPtr<ID3D11DomainShader> DomainShader;
};
