#pragma once
#include "D3D11GraphicsShader.h"
#include "d3d11.h"
#include "wrl/client.h"

class D3D11ConstantBuffer;

/** Pairs an ID3D11HullShader and ID3D11DomainShader compiled from a single HLSL file. */
class D3D11HDShader : public D3D11GraphicsShader {
public:
    D3D11HDShader();
    ~D3D11HDShader() override;

    /** Loads and compiles both HSMain (hs_5_0) and DSMain (ds_5_0) from the given HLSL file. */
    XRESULT LoadShader( const char* shaderFile, const std::vector<D3D_SHADER_MACRO>& makros = std::vector<D3D_SHADER_MACRO>() );

    /** Binds both Hull and Domain shaders to the pipeline. */
    XRESULT Apply() override;

    /** Unbinds Hull and Domain shaders from the pipeline. */
    static void Unbind();

    Microsoft::WRL::ComPtr<ID3D11HullShader> GetHShader() { return HullShader.Get(); }
    Microsoft::WRL::ComPtr<ID3D11DomainShader> GetDShader() { return DomainShader.Get(); }

    void BindResource( StringID name, ID3D11ShaderResourceView* srv ) override;
    void BindSampler( StringID name, ID3D11SamplerState* sampler ) override;
    void BindBuffer( StringID name, D3D11ConstantBuffer* buffer ) override;
    void BindBuffer( UINT slot, D3D11ConstantBuffer* buffer ) override;
    void BindPooledBuffer( UINT slot, const ConstantBufferAllocation& allocation ) override;

private:
    Microsoft::WRL::ComPtr<ID3D11HullShader> HullShader;
    Microsoft::WRL::ComPtr<ID3D11DomainShader> DomainShader;
};
