#include "pch.h"
#include "D3D11HShader.h"

#include <d3d11shader.h>
#include <d3dcompiler.h>

#include "D3D11GraphicsEngineBase.h"
#include "D3D11PipelineStateCache.h"
#include "Engine.h"
#include "GothicAPI.h"
#include "D3D11ShaderManager.h"
#include "D3D11_Helpers.h"
#include "StringID.h"

D3D11HShader::D3D11HShader() = default;

D3D11HShader::~D3D11HShader() = default;

/** Loads and compiles the hull shader. */
XRESULT D3D11HShader::LoadShader( const char* file, const char* entryPoint, const std::vector<D3D_SHADER_MACRO>& makros ) {
    HRESULT hr;

    Microsoft::WRL::ComPtr<ID3DBlob> hsBlob;

    if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
        LogInfo() << "Compiling hull shader: " << file;

    if ( entryPoint == nullptr ) { entryPoint = "HSMain"; }
    if ( FAILED( D3D11ShaderManager::CompileShaderFromFile( file, entryPoint, "hs_5_0", hsBlob.GetAddressOf(), makros ) ) ) {
        return XR_FAILED;
    }

    ReflectShaderResources( hsBlob.Get() );

    auto device = reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine)->GetDevice().Get();
    LE( device->CreateHullShader( hsBlob->GetBufferPointer(), hsBlob->GetBufferSize(), nullptr, HullShader.GetAddressOf() ) );

    SetDebugName( HullShader.Get(), file );

    return XR_SUCCESS;
}

/** Applies the shader. */
XRESULT D3D11HShader::Apply() {
    D3D11PipelineStateCache::SetHullShader( reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine)->GetContext().Get(), HullShader.Get() );
    return XR_SUCCESS;
}

void D3D11HShader::BindResource( StringID name, ID3D11ShaderResourceView* srv ) {
    if ( auto idx = GetInputIndex( name ); idx != -1 ) {
        reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine)->GetContext()->HSSetShaderResources( idx, 1, &srv );
    }
}

void D3D11HShader::BindSampler( StringID name, ID3D11SamplerState* sampler ) {
    if ( auto idx = GetInputIndex( name ); idx != -1 ) {
        reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine)->GetContext()->HSSetSamplers( idx, 1, &sampler );
    }
}

void D3D11HShader::BindBuffer( StringID name, D3D11ConstantBuffer* buffer ) {
    if ( auto idx = GetInputIndex( name ); idx != -1 ) {
        buffer->BindToHullShader( idx );
    }
}

void D3D11HShader::BindBuffer( UINT slot, D3D11ConstantBuffer* buffer ) {
    buffer->BindToHullShader( slot );
}

void D3D11HShader::BindPooledBuffer( UINT slot, const ConstantBufferAllocation& allocation ) {
    if ( !allocation.pBuffer ) return;
    UINT first = allocation.offsetInBytes / 16;
    UINT num = allocation.sizeInBytes / 16;
    reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine)->GetContext()->HSSetConstantBuffers1( slot, 1, &allocation.pBuffer, &first, &num );
}
