#include "pch.h"
#include "D3D11DShader.h"

#include <d3d11shader.h>
#include <d3dcompiler.h>

#include "D3D11GraphicsEngineBase.h"
#include "D3D11PipelineStateCache.h"
#include "Engine.h"
#include "GothicAPI.h"
#include "D3D11ShaderManager.h"
#include "D3D11_Helpers.h"
#include "StringID.h"

D3D11DShader::D3D11DShader() = default;

D3D11DShader::~D3D11DShader() = default;

/** Loads and compiles the domain shader. */
XRESULT D3D11DShader::LoadShader( const char* file, const char* entryPoint, const std::vector<D3D_SHADER_MACRO>& makros ) {
    HRESULT hr;

    Microsoft::WRL::ComPtr<ID3DBlob> dsBlob;

    if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
        LogInfo() << "Compiling domain shader: " << file;

    if ( entryPoint == nullptr ) { entryPoint = "DSMain"; }
    if ( FAILED( D3D11ShaderManager::CompileShaderFromFile( file, entryPoint, "ds_5_0", dsBlob.GetAddressOf(), makros ) ) ) {
        return XR_FAILED;
    }

    ReflectShaderResources( dsBlob.Get() );

    auto device = reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine)->GetDevice().Get();
    LE( device->CreateDomainShader( dsBlob->GetBufferPointer(), dsBlob->GetBufferSize(), nullptr, DomainShader.GetAddressOf() ) );

    SetDebugName( DomainShader.Get(), file );

    return XR_SUCCESS;
}

/** Applies the shader. */
XRESULT D3D11DShader::Apply() {
    D3D11PipelineStateCache::SetDomainShader( reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine)->GetContext().Get(), DomainShader.Get() );
    return XR_SUCCESS;
}

void D3D11DShader::BindResource( StringID name, ID3D11ShaderResourceView* srv ) {
    if ( auto idx = GetInputIndex( name ); idx != -1 ) {
        reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine)->GetContext()->DSSetShaderResources( idx, 1, &srv );
    }
}

void D3D11DShader::BindSampler( StringID name, ID3D11SamplerState* sampler ) {
    if ( auto idx = GetInputIndex( name ); idx != -1 ) {
        reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine)->GetContext()->DSSetSamplers( idx, 1, &sampler );
    }
}

void D3D11DShader::BindBuffer( StringID name, D3D11ConstantBuffer* buffer ) {
    if ( auto idx = GetInputIndex( name ); idx != -1 ) {
        buffer->BindToDomainShader( idx );
    }
}

void D3D11DShader::BindBuffer( UINT slot, D3D11ConstantBuffer* buffer ) {
    buffer->BindToDomainShader( slot );
}

void D3D11DShader::BindPooledBuffer( UINT slot, const ConstantBufferAllocation& allocation ) {
    if ( !allocation.pBuffer ) return;
    UINT first = allocation.offsetInBytes / 16;
    UINT num = allocation.sizeInBytes / 16;
    reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine)->GetContext()->DSSetConstantBuffers1( slot, 1, &allocation.pBuffer, &first, &num );
}
