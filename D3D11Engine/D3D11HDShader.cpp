#include "pch.h"
#include "D3D11HDShader.h"

#include <d3d11shader.h>
#include <d3dcompiler.h>

#include "D3D11GraphicsEngineBase.h"
#include "Engine.h"
#include "GothicAPI.h"
#include "D3D11ShaderManager.h"
#include "D3D11_Helpers.h"
#include "StringID.h"

D3D11HDShader::D3D11HDShader() = default;

D3D11HDShader::~D3D11HDShader() = default;

XRESULT D3D11HDShader::LoadShader( const char* shaderFile, const std::vector<D3D_SHADER_MACRO>& makros ) {
    HRESULT hr;
    auto* engine = reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine);

    Microsoft::WRL::ComPtr<ID3DBlob> hsBlob;
    Microsoft::WRL::ComPtr<ID3DBlob> dsBlob;

    if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog ) {
        LogInfo() << "Compiling hull/domain shader: " << shaderFile;
    }

    if ( FAILED( D3D11ShaderManager::CompileShaderFromFile( shaderFile, "HSMain", "hs_5_0", hsBlob.GetAddressOf(), makros ) ) ) {
        return XR_FAILED;
    }

    if ( FAILED( D3D11ShaderManager::CompileShaderFromFile( shaderFile, "DSMain", "ds_5_0", dsBlob.GetAddressOf(), makros ) ) ) {
        return XR_FAILED;
    }

    ReflectShaderResources( hsBlob.Get() );
    ReflectShaderResources( dsBlob.Get() );

    auto* device = engine->GetDevice().Get();
    LE( device->CreateHullShader( hsBlob->GetBufferPointer(), hsBlob->GetBufferSize(), nullptr, HullShader.GetAddressOf() ) );
    LE( device->CreateDomainShader( dsBlob->GetBufferPointer(), dsBlob->GetBufferSize(), nullptr, DomainShader.GetAddressOf() ) );

    SetDebugName( HullShader.Get(), shaderFile );
    SetDebugName( DomainShader.Get(), shaderFile );

    return XR_SUCCESS;
}

XRESULT D3D11HDShader::Apply() {
    auto* engine = reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine);
    engine->GetContext()->HSSetShader( HullShader.Get(), nullptr, 0 );
    engine->GetContext()->DSSetShader( DomainShader.Get(), nullptr, 0 );
    return XR_SUCCESS;
}

void D3D11HDShader::Unbind() {
    auto* engine = reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine);
    engine->GetContext()->HSSetShader( nullptr, nullptr, 0 );
    engine->GetContext()->DSSetShader( nullptr, nullptr, 0 );
}

void D3D11HDShader::BindResource( StringID name, ID3D11ShaderResourceView* srv ) {
    if ( auto idx = GetInputIndex( name ); idx != -1 ) {
        reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine)->GetContext()->DSSetShaderResources( static_cast<UINT>( idx ), 1, &srv );
    }
}

void D3D11HDShader::BindSampler( StringID name, ID3D11SamplerState* sampler ) {
    if ( auto idx = GetInputIndex( name ); idx != -1 ) {
        reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine)->GetContext()->DSSetSamplers( static_cast<UINT>( idx ), 1, &sampler );
    }
}

void D3D11HDShader::BindBuffer( StringID name, D3D11ConstantBuffer* buffer ) {
    if ( auto idx = GetInputIndex( name ); idx != -1 ) {
        BindBuffer( static_cast<UINT>( idx ), buffer );
    }
}

void D3D11HDShader::BindBuffer( UINT slot, D3D11ConstantBuffer* buffer ) {
    ID3D11Buffer* cb = buffer ? buffer->Get().Get() : nullptr;
    auto& ctx = reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine)->GetContext();
    ctx->HSSetConstantBuffers( slot, 1, &cb );
    ctx->DSSetConstantBuffers( slot, 1, &cb );
}

void D3D11HDShader::BindPooledBuffer( UINT slot, const ConstantBufferAllocation& allocation ) {
    if ( !allocation.pBuffer ) {
        return;
    }
    UINT first = allocation.offsetInBytes / 16;
    UINT num = allocation.sizeInBytes / 16;
    auto& ctx = reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine)->GetContext();
    ctx->HSSetConstantBuffers1( slot, 1, &allocation.pBuffer, &first, &num );
    ctx->DSSetConstantBuffers1( slot, 1, &allocation.pBuffer, &first, &num );
}
