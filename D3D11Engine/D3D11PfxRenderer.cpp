#include "pch.h"
#include <d3dcompiler.h>
#include <cstring>
#include <vector>
#pragma comment(lib, "d3dcompiler.lib")
#include "D3D11PfxRenderer.h"
#include "RenderToTextureBuffer.h"
#include "Engine.h"
#include "D3D11GraphicsEngine.h"
#include "D3D11ShaderManager.h"
#include "D3D11PShader.h"
#include "D3D11VShader.h"
#include "D3D11PFX_Blur.h"
#include "D3D11PFX_HeightFog.h"
#include "D3D11PFX_DistanceBlur.h"
#include "D3D11PFX_HDR.h"
#include "D3D11PFX_SMAA.h"
#include "D3D11PFX_GodRays.h"
#include "D3D11PFX_DepthOfField.h"
#include "D3D11PFX_SimpleSharpen.h"
#include "D3D11PFX_CAS.h"
#include "D3D11PFX_FSR3.h"
#include "D3D11PFX_XeGTAO.h"
#include "D3D11Effect.h"
#include "D3D11ShadowMap.h"
#include "D3D11ConstantBuffer.h"
#include "ConstantBufferStructs.h"
#include "GothicAPI.h"
#include "GSky.h"

namespace {
    // Water Reflections has its own strength/enable controls in PS_Water.
    // Wet-ground and puddle reflections use this independent normalized base.
    constexpr float WET_GROUND_SSR_DEFAULT_STRENGTH = 0.84f;
}

D3D11PfxRenderer::D3D11PfxRenderer() {

    auto engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    m_texturePool = std::make_unique<TexturePool>( engine->GetDevice().Get() );
    m_depthStencilPool = std::make_unique<DepthStencilPool>( engine->GetDevice().Get() );

    FX_Blur = std::make_unique<D3D11PFX_Blur>( this );
    FX_HeightFog = std::make_unique<D3D11PFX_HeightFog>( this );
    FX_HDR = std::make_unique<D3D11PFX_HDR>( this );
    FX_GodRays = std::make_unique<D3D11PFX_GodRays>( this );
    FX_DepthOfField = std::make_unique<D3D11PFX_DepthOfField>( this );

    if ( !FeatureLevel10Compatibility ) {
        FX_SMAA = std::make_unique<D3D11PFX_SMAA>( this );
        PFX_XeGTAO = std::make_unique<D3D11PFX_XeGTAO>( this );
        PFX_FSR3 = std::make_unique<D3D11PFX_FSR3>( this );
    }

    PFX_CAS = std::make_unique<D3D11PFX_CAS>( this );
    PFX_SimpleSharpen = std::make_unique<D3D11PFX_SimpleSharpen>( this );
}

D3D11PfxRenderer::~D3D11PfxRenderer()
{
    ReleaseWetGroundDepthHierarchy();
    FX_Blur.reset();
    FX_HeightFog.reset();
    FX_DistanceBlur.reset();
    FX_HDR.reset();
    FX_GodRays.reset();
    FX_DepthOfField.reset();
    FX_SMAA.reset();
    PFX_CAS.reset();
    PFX_SimpleSharpen.reset();
    PFX_FSR3.reset();
    PFX_XeGTAO.reset();

    NightFogRainFade = 0.0f;
LastNightFogRainFadeTime = 0.0f;
NightFogRainFadeInitialized = false;
m_texturePool.reset();
m_depthStencilPool.reset();
}

/** Renders the distance blur effect */
XRESULT D3D11PfxRenderer::RenderDistanceBlur(ID3D11ShaderResourceView* diffuse ) {
    FX_DistanceBlur->Render( diffuse );
    return XR_SUCCESS;
}

/** Blurs the given texture */
XRESULT D3D11PfxRenderer::BlurTexture( RenderToTextureBuffer* texture, bool leaveResultInD4_2, float scale, const XMFLOAT4& colorMod, PShaderID finalCopyShader ) {
    FX_Blur->RenderBlur( texture, leaveResultInD4_2, 0.0f, scale, colorMod, finalCopyShader );
    return XR_SUCCESS;
}

/** Renders the heightfog */
XRESULT D3D11PfxRenderer::RenderHeightfog() {
    return FX_HeightFog->Render( nullptr );
}

/** Renders the godrays-Effect */
XRESULT D3D11PfxRenderer::RenderGodRays( ID3D11ShaderResourceView* backbuffer, ID3D11ShaderResourceView* depth, ID3D11ShaderResourceView* lowClouds ) {
    return FX_GodRays->Render( backbuffer, depth, lowClouds );
}

/** Renders the depth-of-field effect */
XRESULT D3D11PfxRenderer::RenderDepthOfField( ID3D11ShaderResourceView* backbuffer, ID3D11ShaderResourceView* waterMaskSRV, ID3D11ShaderResourceView* specularSRV ) {
    return FX_DepthOfField->Render( backbuffer, waterMaskSRV, specularSRV );
}

/** Renders modern cinematic motion blur */
XRESULT D3D11PfxRenderer::RenderMotionBlur(
    ID3D11RenderTargetView* outputRTV,
    ID3D11ShaderResourceView* sceneSRV,
    ID3D11ShaderResourceView* depthSRV,
    ID3D11ShaderResourceView* materialSRV ) {
    auto* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    if ( !engine || !outputRTV || !sceneSRV || !depthSRV ) {
        return XR_FAILED;
    }

    auto& context = engine->GetContext();
    auto ps = engine->GetShaderManager().GetPShader( PShaderID::PS_PFX_MotionBlur );
    auto vs = engine->GetShaderManager().GetVShader( VShaderID::VS_PFX );
    if ( !ps || !vs ) {
        return XR_FAILED;
    }

    ps->Apply();
    vs->Apply();

    MotionBlurConstantBuffer cb = {};
    auto& projection = Engine::GAPI->GetProjectionMatrix();
    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    XMMATRIX viewProj = XMLoadFloat4x4( &projection ) * view;
    XMStoreFloat4x4( &cb.MB_InvViewProj, XMMatrixInverse( nullptr, viewProj ) );
    cb.MB_PrevViewProj = engine->GetPrevViewProjMatrix();
    cb.MB_CameraPosition = Engine::GAPI->GetCameraPosition();
    cb.MB_Intensity = 0.38f;

    // Automatic Camera Mode and Hero Detection:
    zCVob* player = Engine::GAPI->GetPlayerVob();
    if ( player ) {
        XMVECTOR playerPos = player->GetPositionWorldXM();
        XMVECTOR camPos = Engine::GAPI->GetCameraPositionXM();
        float distToPlayerSq = XMVectorGetX( XMVector3LengthSq( camPos - playerPos ) );

        // Target chest height for hero proximity test:
        XMStoreFloat3( &cb.MB_HeroPosition, XMVectorAdd( playerPos, XMVectorSet( 0.0f, 90.0f, 0.0f, 0.0f ) ) );

        if ( distToPlayerSq < 50.0f * 50.0f ) {
            cb.MB_CameraMode = 1.0f; // 1st-person (full screen blur)
        } else if ( distToPlayerSq > 2500.0f * 2500.0f ) {
            cb.MB_CameraMode = 2.0f; // Freecam / detached camera (full screen blur)
        } else {
            cb.MB_CameraMode = 0.0f; // 3rd-person (hero protected from blurring)
        }
    } else {
        cb.MB_CameraMode = 2.0f; // Freecam
    }

    const INT2 resolution = engine->GetResolution();
    cb.MB_Resolution = float2( (float)std::max( resolution.x, 1 ), (float)std::max( resolution.y, 1 ) );
    cb.MB_InvResolution = float2( 1.0f / cb.MB_Resolution.x, 1.0f / cb.MB_Resolution.y );
    cb.MB_MaxBlurRadius = 24.0f;

    ps->GetBuffer( "MotionBlurConstantBuffer" ).Update( &cb ).Bind();

    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> previousRTV;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> previousDSV;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> previousSampler0;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> previousSampler1;
    context->OMGetRenderTargets( 1, previousRTV.GetAddressOf(), previousDSV.GetAddressOf() );
    context->PSGetSamplers( 0, 1, previousSampler0.GetAddressOf() );
    context->PSGetSamplers( 1, 1, previousSampler1.GetAddressOf() );

    context->OMSetRenderTargets( 1, &outputRTV, nullptr );

    ID3D11ShaderResourceView* resources[3] = { sceneSRV, depthSRV, materialSRV };
    context->PSSetShaderResources( 0, 3, resources );

    ID3D11SamplerState* samplers[2] = { engine->GetLinearSamplerState(), engine->GetClampSamplerState() };
    context->PSSetSamplers( 0, 2, samplers );

    engine->SetDefaultStates();
    Engine::GAPI->GetRendererState().BlendState.SetDefault();
    Engine::GAPI->GetRendererState().BlendState.SetDirty();
    Engine::GAPI->GetRendererState().DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::CF_COMPARISON_ALWAYS;
    Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = false;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();
    Engine::GAPI->GetRendererState().RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
    Engine::GAPI->GetRendererState().RasterizerState.SetDirty();
    engine->SetViewport( ViewportInfo( 0, 0, resolution ) );

    DrawFullScreenQuad();

    ID3D11ShaderResourceView* nullResources[3] = {};
    context->PSSetShaderResources( 0, 3, nullResources );
    ID3D11SamplerState* restoredSamplers[2] = { previousSampler0.Get(), previousSampler1.Get() };
    context->PSSetSamplers( 0, 2, restoredSamplers );
    context->OMSetRenderTargets( 1, previousRTV.GetAddressOf(), previousDSV.Get() );

    return XR_SUCCESS;
}


void D3D11PfxRenderer::ReleaseSceneDepthHierarchy() {
    m_WetDepthMipRTVs.clear();
    m_WetDepthMipSRVs.clear();
    m_WetDepthHierarchySRV.Reset();
    m_WetDepthHierarchy.Reset();
    m_WetDepthWidth = m_WetDepthHeight = 0;
    m_DepthHierarchyBuiltThisFrame = false;
}

bool D3D11PfxRenderer::BuildSceneDepthHierarchy(ID3D11ShaderResourceView* depthSRV) {
    // Hi-Z depth hierarchy retired - puddles use unified linear SSR on native depth
    return false;
}

bool D3D11PfxRenderer::BuildSceneDepthHierarchy_Old(ID3D11ShaderResourceView* depthSRV) {
    auto* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    if (!engine || !depthSRV) return false;
    auto& device = engine->GetDevice();
    auto& context = engine->GetContext();
    Microsoft::WRL::ComPtr<ID3D11Resource> resource;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> source;
    depthSRV->GetResource(resource.GetAddressOf());
    if (!resource || FAILED(resource.As(&source))) return false;
    D3D11_TEXTURE2D_DESC sourceDesc = {};
    source->GetDesc(&sourceDesc);
    D3D11_SHADER_RESOURCE_VIEW_DESC sourceView = {};
    depthSRV->GetDesc(&sourceView);
    if (sourceView.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D
        || sourceDesc.SampleDesc.Count != 1 || sourceDesc.ArraySize != 1) return false;
    const UINT sourceWidth = std::max(1u, sourceDesc.Width >> sourceView.Texture2D.MostDetailedMip);
    const UINT sourceHeight = std::max(1u, sourceDesc.Height >> sourceView.Texture2D.MostDetailedMip);
    if (sourceWidth == 0 || sourceHeight == 0) return false;
    UINT width = 1, height = 1;
    while (width < sourceWidth) width <<= 1;
    while (height < sourceHeight) height <<= 1;
    // Power-of-two padding prevents dropping odd edge rows/columns during reduction.
    if (!m_WetDepthVS || !m_WetDepthCopyPS || !m_WetDepthReducePS) {
        static const char code[] = R"HLSL(
Texture2D<float> Source : register(t0);
float4 FullscreenVertex(uint id : SV_VertexID) : SV_POSITION {
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.0f, 1.0f);
}
float CopyDepth(float4 position : SV_POSITION) : SV_TARGET {
    uint width, height; Source.GetDimensions(width, height);
    int2 pixel = int2(position.xy);
    if (any(pixel >= int2(width, height))) return 0.0f;
    float depth = Source.Load(int3(pixel, 0));
    return depth;
}
float ReduceDepth(float4 position : SV_POSITION) : SV_TARGET {
    uint width, height; Source.GetDimensions(width, height);
    int2 p = int2(position.xy) * 2;
    int2 limit = int2(width, height) - 1;
    float a = Source.Load(int3(min(p, limit), 0));
    float b = Source.Load(int3(min(p + int2(1, 0), limit), 0));
    float c = Source.Load(int3(min(p + int2(0, 1), limit), 0));
    float d = Source.Load(int3(min(p + int2(1, 1), limit), 0));
    return max(max(a, b), max(c, d));
}
)HLSL";
        const char* profile = device->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0 ? "ps_5_0" : "ps_4_0";
        const char* entries[2] = { "CopyDepth", "ReduceDepth" };
        Microsoft::WRL::ComPtr<ID3D11PixelShader> compiled[2];
        for (UINT i = 0; i < 2; ++i) {
            Microsoft::WRL::ComPtr<ID3DBlob> blob, errors;
            HRESULT hr = D3DCompile(code, std::strlen(code), "WetGroundDepthHierarchy", nullptr, nullptr,
                entries[i], profile, D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
                0, blob.GetAddressOf(), errors.GetAddressOf());
            if (FAILED(hr)) {
                LogError() << "Wet-ground Hi-Z shader compilation failed: "
                    << (errors ? static_cast<const char*>(errors->GetBufferPointer()) : "no diagnostics");
                return false;
            }
            if (FAILED(device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(),
                nullptr, compiled[i].GetAddressOf()))) return false;
        }
        Microsoft::WRL::ComPtr<ID3DBlob> vertexBlob, vertexErrors;
        const char* vertexProfile = device->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0 ? "vs_5_0" : "vs_4_0";
        if (FAILED(D3DCompile(code, std::strlen(code), "WetGroundDepthHierarchy", nullptr, nullptr,
            "FullscreenVertex", vertexProfile, D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
            0, vertexBlob.GetAddressOf(), vertexErrors.GetAddressOf()))
            || FAILED(device->CreateVertexShader(vertexBlob->GetBufferPointer(), vertexBlob->GetBufferSize(),
                nullptr, m_WetDepthVS.ReleaseAndGetAddressOf()))) {
            LogError() << "Wet-ground Hi-Z fullscreen vertex shader creation failed.";
            return false;
        }
        m_WetDepthCopyPS = compiled[0];
        m_WetDepthReducePS = compiled[1];
    }
    if (!m_WetDepthHierarchy || width != m_WetDepthWidth || height != m_WetDepthHeight) {
        ReleaseWetGroundDepthHierarchy();
        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = width; desc.Height = height;
        desc.MipLevels = 0; desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R32_FLOAT;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, m_WetDepthHierarchy.GetAddressOf()))) return false;
        m_WetDepthHierarchy->GetDesc(&desc);
        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Format = desc.Format;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = desc.MipLevels;
        if (FAILED(device->CreateShaderResourceView(m_WetDepthHierarchy.Get(), &srvDesc,
            m_WetDepthHierarchySRV.GetAddressOf()))) { ReleaseWetGroundDepthHierarchy(); return false; }
        for (UINT mip = 0; mip < desc.MipLevels; ++mip) {
            srvDesc.Texture2D.MostDetailedMip = mip;
            srvDesc.Texture2D.MipLevels = 1;
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
            Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
            D3D11_RENDER_TARGET_VIEW_DESC rtvDesc = {};
            rtvDesc.Format = desc.Format;
            rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
            rtvDesc.Texture2D.MipSlice = mip;
            if (FAILED(device->CreateShaderResourceView(m_WetDepthHierarchy.Get(), &srvDesc, srv.GetAddressOf()))
                || FAILED(device->CreateRenderTargetView(m_WetDepthHierarchy.Get(), &rtvDesc, rtv.GetAddressOf()))) {
                ReleaseWetGroundDepthHierarchy(); return false;
            }
            m_WetDepthMipSRVs.push_back(srv);
            m_WetDepthMipRTVs.push_back(rtv);
        }
        m_WetDepthWidth = width; m_WetDepthHeight = height;
    }
    // Cache immutable states; no per-frame state allocation.
    if (!m_WetDepthBlendState || !m_WetDepthDepthState || !m_WetDepthRasterState) {
        D3D11_BLEND_DESC bd = {};
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
        bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        D3D11_DEPTH_STENCIL_DESC dd = {}; dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
        dd.StencilReadMask = dd.StencilWriteMask = 0xff;
        dd.FrontFace.StencilFunc = dd.BackFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
        dd.FrontFace.StencilFailOp = dd.FrontFace.StencilDepthFailOp = dd.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
        dd.BackFace = dd.FrontFace;
        D3D11_RASTERIZER_DESC rd = {}; rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
        if (FAILED(device->CreateBlendState(&bd, m_WetDepthBlendState.ReleaseAndGetAddressOf()))
            || FAILED(device->CreateDepthStencilState(&dd, m_WetDepthDepthState.ReleaseAndGetAddressOf()))
            || FAILED(device->CreateRasterizerState(&rd, m_WetDepthRasterState.ReleaseAndGetAddressOf()))) return false;
    }
    ID3D11RenderTargetView* oldRTVs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> oldDSV;
    context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, oldRTVs, oldDSV.GetAddressOf());
    Microsoft::WRL::ComPtr<ID3D11PixelShader> oldPS;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> oldVS;
    context->PSGetShader(oldPS.GetAddressOf(), nullptr, nullptr);
    context->VSGetShader(oldVS.GetAddressOf(), nullptr, nullptr);
    Microsoft::WRL::ComPtr<ID3D11GeometryShader> oldGS;
    Microsoft::WRL::ComPtr<ID3D11HullShader> oldHS;
    Microsoft::WRL::ComPtr<ID3D11DomainShader> oldDS;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> oldLayout;
    context->GSGetShader(oldGS.GetAddressOf(), nullptr, nullptr);
    context->HSGetShader(oldHS.GetAddressOf(), nullptr, nullptr);
    context->DSGetShader(oldDS.GetAddressOf(), nullptr, nullptr);
    context->IAGetInputLayout(oldLayout.GetAddressOf());
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> oldSRV0, oldSRV9;
    context->PSGetShaderResources(0, 1, oldSRV0.GetAddressOf());
    context->PSGetShaderResources(9, 1, oldSRV9.GetAddressOf());
    Microsoft::WRL::ComPtr<ID3D11BlendState> oldBlend;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> oldDepth;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> oldRaster;
    FLOAT factors[4] = {}; UINT sampleMask = 0, stencilRef = 0;
    context->OMGetBlendState(oldBlend.GetAddressOf(), factors, &sampleMask);
    context->OMGetDepthStencilState(oldDepth.GetAddressOf(), &stencilRef);
    context->RSGetState(oldRaster.GetAddressOf());
    D3D11_VIEWPORT oldVP[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};
    UINT vpCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    context->RSGetViewports(&vpCount, oldVP);
    D3D11_PRIMITIVE_TOPOLOGY oldTopology;
    context->IAGetPrimitiveTopology(&oldTopology);
    ID3D11ShaderResourceView* nullSRV = nullptr;
    context->PSSetShaderResources(0, 1, &nullSRV);
    context->PSSetShaderResources(9, 1, &nullSRV);
    context->OMSetRenderTargets(0, nullptr, nullptr);
    const FLOAT zero[4] = {};
    context->OMSetBlendState(m_WetDepthBlendState.Get(), zero, 0xffffffff);
    context->OMSetDepthStencilState(m_WetDepthDepthState.Get(), 0);
    context->RSSetState(m_WetDepthRasterState.Get());
    context->VSSetShader(m_WetDepthVS.Get(), nullptr, 0);
    context->IASetInputLayout(nullptr);
    context->GSSetShader(nullptr, nullptr, 0);
    context->HSSetShader(nullptr, nullptr, 0);
    context->DSSetShader(nullptr, nullptr, 0);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    for (UINT mip = 0; mip < UINT(m_WetDepthMipRTVs.size()); ++mip) {
        context->PSSetShaderResources(0, 1, &nullSRV);
        context->OMSetRenderTargets(0, nullptr, nullptr);
        ID3D11RenderTargetView* target = m_WetDepthMipRTVs[mip].Get();
        context->OMSetRenderTargets(1, &target, nullptr);
        ID3D11ShaderResourceView* input = mip ? m_WetDepthMipSRVs[mip - 1].Get() : depthSRV;
        context->PSSetShaderResources(0, 1, &input);
        context->PSSetShader(mip ? m_WetDepthReducePS.Get() : m_WetDepthCopyPS.Get(), nullptr, 0);
        D3D11_VIEWPORT vp = {};
        vp.Width = float(std::max(1u, width >> mip));
        vp.Height = float(std::max(1u, height >> mip));
        vp.MaxDepth = 1.0f;
        context->RSSetViewports(1, &vp);
        context->Draw(3, 0);
    }
    context->PSSetShaderResources(0, 1, &nullSRV);
    context->OMSetRenderTargets(0, nullptr, nullptr);
    context->PSSetShader(oldPS.Get(), nullptr, 0);
    context->VSSetShader(oldVS.Get(), nullptr, 0);
    context->GSSetShader(oldGS.Get(), nullptr, 0);
    context->HSSetShader(oldHS.Get(), nullptr, 0);
    context->DSSetShader(oldDS.Get(), nullptr, 0);
    context->IASetInputLayout(oldLayout.Get());
    context->OMSetBlendState(oldBlend.Get(), factors, sampleMask);
    context->OMSetDepthStencilState(oldDepth.Get(), stencilRef);
    context->RSSetState(oldRaster.Get());
    context->RSSetViewports(vpCount, oldVP);
    context->IASetPrimitiveTopology(oldTopology);
    context->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, oldRTVs, oldDSV.Get());
    for (auto* target : oldRTVs) if (target) target->Release();
    ID3D11ShaderResourceView* restored0 = oldSRV0.Get();
    ID3D11ShaderResourceView* restored9 = oldSRV9.Get();
    context->PSSetShaderResources(0, 1, &restored0);
    context->PSSetShaderResources(9, 1, &restored9);
    m_DepthHierarchyBuiltThisFrame = true;
    return true;
}

XRESULT D3D11PfxRenderer::RenderWetGroundSSR( ID3D11RenderTargetView* outputRTV, ID3D11ShaderResourceView* sceneSRV, ID3D11ShaderResourceView* depthSRV, ID3D11ShaderResourceView* normalsSRV, ID3D11ShaderResourceView* waterMaskSRV, ID3D11ShaderResourceView* materialSRV, ID3D11ShaderResourceView* lowCloudLayerSRV ) {
    auto* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    auto& context = engine->GetContext();
    auto* rainShadow = engine->Effects ? engine->Effects->GetRainShadowmap() : nullptr;
    auto* shadowMaps = engine->GetShadowMaps();
    // Hi-Z depth hierarchy is retired for puddles in favor of pure linear SSR on native depth:
    const bool depthHierarchyNeeded = false;
    const bool depthHierarchyReady = false;
    auto ps = engine->GetShaderManager().GetPShader( PShaderID::PS_PFX_WetGroundSSR );
    auto vs = engine->GetShaderManager().GetVShader( VShaderID::VS_PFX );
    ps->Apply();
    vs->Apply();
    WetGroundSSRConstantBuffer cb = {};
    auto& projection = Engine::GAPI->GetProjectionMatrix();
    cb.WG_ProjParams = float4( 1.0f / projection._11, 1.0f / projection._22, projection._43, projection._33 );
    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    XMStoreFloat4x4( &cb.WG_InvView, XMMatrixInverse( nullptr, view ) );
    XMStoreFloat4x4( &cb.WG_ViewProj, XMLoadFloat4x4( &projection ) * view );
    auto& rainCamera = engine->Effects->GetRainShadowmapCameraRepl();
    XMStoreFloat4x4( &cb.WG_RainViewProj, XMLoadFloat4x4( &rainCamera.ProjectionReplacement ) * XMLoadFloat4x4( &rainCamera.ViewReplacement ) );
    cb.WG_CameraPosition = Engine::GAPI->GetCameraPosition();
    cb.WG_Wetness = Engine::GAPI->GetSceneWetness();
    const INT2 resolution = engine->GetResolution();
    cb.WG_InvResolution = float2( 1.0f / std::max( resolution.x, 1 ), 1.0f / std::max( resolution.y, 1 ) );
    auto& rendererSettings = Engine::GAPI->GetRendererState().RendererSettings;
    // Do not reuse Water Reflections' EnableSSR/SSRStrength here. Those
    // controls are intentionally limited to water surfaces. The separate
    // Rain effects option controls wet-ground reflections and procedural
    // puddles together; rain impacts remain available independently.
    cb.WG_Strength = WET_GROUND_SSR_DEFAULT_STRENGTH;
    cb.WG_Time = Engine::GAPI->GetTimeSeconds();
    cb.WG_RainFXWeight = Engine::GAPI->GetRainFXWeight();
    cb.WG_RainFogColor = rendererSettings.RainFogColor;
    cb.WG_RainFogDensity = rendererSettings.RainFogDensity;
    cb.WG_FogRange = rendererSettings.FogRange;
    const bool rainPuddlesEnabled = rendererSettings.GetEffectiveRainPuddles();
    cb.WG_WetMaterialReflectionsStrength = 1.0f;
    cb.WG_ProceduralPuddlesStrength = rainPuddlesEnabled ? 1.0f : 0.0f;
    cb.WG_PuddleReflectionsStrength = rainPuddlesEnabled ? 1.0f : 0.0f;
    cb.WG_WetGroundRainImpactsStrength = 1.0f;
    cb.WG_PuddleAccumulation = rainPuddlesEnabled ? Engine::GAPI->GetPuddleAccumulation() : 0.0f;
    cb.WG_ReflectionsEnabled = 1.0f;
    cb.WG_CubemapCaptureOrigin = engine->GetDynamicWorldCubemapCaptureOrigin();
    cb.WG_CubemapCaptureRadius = 8500.0f;
    ps->GetBuffer( "WetGroundSSRConstantBuffer" ).Update( &cb ).Bind();

    if ( GSky* sky = Engine::GAPI->GetSky() )
    {
        ps->GetBuffer( "Atmosphere" ).Update( &sky->GetAtmosphereCB() ).Bind();
    }

    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> previousRTV;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> previousDSV;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> previousSampler0;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> previousSampler1;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> previousSampler2;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> previousHierarchyResource;
    context->PSGetShaderResources(9, 1, previousHierarchyResource.GetAddressOf());
    context->OMGetRenderTargets( 1, previousRTV.GetAddressOf(), previousDSV.GetAddressOf() );
    context->PSGetSamplers( 0, 1, previousSampler0.GetAddressOf() );
    context->PSGetSamplers( 1, 1, previousSampler1.GetAddressOf() );
    context->PSGetSamplers( 2, 1, previousSampler2.GetAddressOf() );
    context->OMSetRenderTargets( 1, &outputRTV, nullptr );
    ID3D11ShaderResourceView* resources[4] = { sceneSRV, depthSRV, normalsSRV, rainShadow->GetShaderResView().Get() };
    context->PSSetShaderResources( 0, 4, resources );
    engine->GetDistortionTexture()->BindToPixelShader( 4 );
    context->PSSetShaderResources( 5, 1, &waterMaskSRV );
    context->PSSetShaderResources( 6, 1, &materialSRV );
    context->PSSetShaderResources( 7, 1, &lowCloudLayerSRV );

    const bool worldCubemapActive = engine->AreRainPuddlesActive();
    ID3D11ShaderResourceView* reflectionCubeSRV = ( worldCubemapActive && engine->DynamicWorldCubemap && engine->DynamicWorldCubemap->GetShaderResView() )
        ? engine->DynamicWorldCubemap->GetShaderResView().Get()
        : nullptr;
    context->PSSetShaderResources( 8, 1, &reflectionCubeSRV );
    ID3D11ShaderResourceView* nullSRV = nullptr;
    context->PSSetShaderResources( 9, 1, &nullSRV );
    ID3D11SamplerState* samplers[3] = { engine->GetClampSamplerState(), shadowMaps->GetShadowmapSampler(), engine->GetCubeSamplerState() };
    context->PSSetSamplers( 0, 3, samplers );
    engine->SetDefaultStates();
    Engine::GAPI->GetRendererState().BlendState.SetDefault();
    Engine::GAPI->GetRendererState().BlendState.SetDirty();
    Engine::GAPI->GetRendererState().DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::CF_COMPARISON_ALWAYS;
    Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = false;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();
    Engine::GAPI->GetRendererState().RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
    Engine::GAPI->GetRendererState().RasterizerState.SetDirty();
    engine->SetViewport( ViewportInfo( 0, 0, resolution ) );
    DrawFullScreenQuad();

    ID3D11ShaderResourceView* nullResources[10] = {};
    context->PSSetShaderResources( 0, 10, nullResources );
    ID3D11ShaderResourceView* restoredHierarchyResource = previousHierarchyResource.Get();
    context->PSSetShaderResources(9, 1, &restoredHierarchyResource);
    ID3D11SamplerState* restoredSamplers[3] = { previousSampler0.Get(), previousSampler1.Get(), previousSampler2.Get() };
    context->PSSetSamplers( 0, 3, restoredSamplers );
    context->OMSetRenderTargets( 1, previousRTV.GetAddressOf(), previousDSV.Get() );
    return XR_SUCCESS;
}

/** Renders the HDR-Effect */
XRESULT D3D11PfxRenderer::RenderHDR( ID3D11RenderTargetView* output, ID3D11ShaderResourceView* backbuffer ) {
    return FX_HDR->Render( output, backbuffer );
}

XRESULT D3D11PfxRenderer::CompositeWaterfallOverlay(
    ID3D11ShaderResourceView* waterfallSRV,
    ID3D11RenderTargetView* outputRTV,
    INT2 outputResolution ) {
    auto* engine = reinterpret_cast<D3D11GraphicsEngine*>( Engine::GraphicsEngine );
    if ( !engine || !waterfallSRV || !outputRTV )
        return XR_FAILED;

    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> outputView;
    outputView = outputRTV;

    // The overlay contains premultiplied particle color and accumulated
    // opacity. Blend with One / InvSrcAlpha so the waterfall occludes the
    // scene behind it (especially at night) while preserving full-precision
    // highlights. Preserve destination alpha.
    auto& blendState = Engine::GAPI->GetRendererState().BlendState;
    blendState.SetDefault();
    blendState.BlendEnabled = true;
    blendState.SrcBlend = GothicBlendStateInfo::BF_ONE;
    blendState.DestBlend = GothicBlendStateInfo::BF_INV_SRC_ALPHA;
    blendState.BlendOp = GothicBlendStateInfo::BO_BLEND_OP_ADD;
    blendState.SrcBlendAlpha = GothicBlendStateInfo::BF_ZERO;
    blendState.DestBlendAlpha = GothicBlendStateInfo::BF_ONE;
    blendState.BlendOpAlpha = GothicBlendStateInfo::BO_BLEND_OP_ADD;
    blendState.SetDirty();
    const XRESULT result = CopyTextureToRTV( waterfallSRV, outputView, outputResolution );
    blendState.SetDefault();
    blendState.SetDirty();
    return result;
}

void D3D11PfxRenderer::ResetHDRAdaptation() {
    if ( FX_HDR ) {
        FX_HDR->ResetAdaptation();
    }
}

/** Renders the SMAA-Effect */
XRESULT D3D11PfxRenderer::RenderSMAA(ID3D11ShaderResourceView* backbuffer) {
    FX_SMAA->RenderPostFX( backbuffer );
    return XR_SUCCESS;
}

XRESULT D3D11PfxRenderer::RenderCAS( const Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& input, INT2 inputSize, const Microsoft::WRL::ComPtr<ID3D11RenderTargetView>& output, INT2 outputSize, RenderToTextureBuffer& intermediateBuffer ) {
    auto* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);

    PFX_CAS->SetSharpness( Engine::GAPI->GetRendererState().RendererSettings.SharpenFactor );
    PFX_CAS->Apply(
        input ? input : engine->GetHDRBackBuffer().GetShaderResView(),
        input ? inputSize : engine->GetResolution(),
        output ? output : engine->GetHDRBackBuffer().GetRenderTargetView(),
        output ? outputSize : engine->GetResolution(),
        intermediateBuffer );
    return XR_SUCCESS;
}

XRESULT D3D11PfxRenderer::RenderSimpleSharpen( const Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& source, INT2 sourceSize, RenderToTextureBuffer* dest, INT2 destSize ) {
    PFX_SimpleSharpen->Apply( source, sourceSize, dest, destSize );
    return XR_SUCCESS;
}

/** Draws a fullscreenquad */
XRESULT D3D11PfxRenderer::DrawFullScreenQuad() {
    D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    engine->UpdateRenderStates();

    engine->GetContext()->IASetPrimitiveTopology( D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );

    //Draw the mesh
    engine->GetContext()->Draw( 3, 0 );

    return XR_SUCCESS;
}

/** Unbinds texturesamplers from the pixel-shader */
XRESULT D3D11PfxRenderer::UnbindPSResources( int num ) {
    ID3D11ShaderResourceView** srv = new ID3D11ShaderResourceView*[num];
    ZeroMemory( srv, sizeof( ID3D11ShaderResourceView* ) * num );
    reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine)->GetContext()->PSSetShaderResources( 0, num, srv );
    delete[] srv;

    return XR_SUCCESS;
}

/** Copies the given texture to the given RTV */
XRESULT D3D11PfxRenderer::CopyTextureToRTV( const Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& texture, const Microsoft::WRL::ComPtr<ID3D11RenderTargetView>& rtv, INT2 targetResolution, bool useCustomPS, INT2 offset, ID3D11RenderTargetView* extraRTV ) {
    D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);

    D3D11_VIEWPORT oldVP;
    if ( targetResolution.x != 0 && targetResolution.y != 0 ) {
        UINT n = 1;
        engine->GetContext()->RSGetViewports( &n, &oldVP );

        D3D11_VIEWPORT vp;
        vp.TopLeftX = static_cast<float>(offset.x);
        vp.TopLeftY = static_cast<float>(offset.y);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        vp.Width = static_cast<float>(targetResolution.x);
        vp.Height = static_cast<float>(targetResolution.y);

        engine->GetContext()->RSSetViewports( 1, &vp );
    }

    // Save old rendertargets
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> oldRTV;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> oldDSV;
    engine->GetContext()->OMGetRenderTargets( 1, oldRTV.GetAddressOf(), oldDSV.GetAddressOf() );

    // Bind shaders
    if ( !useCustomPS ) {
        auto simplePS = engine->GetShaderManager().GetPShader( PShaderID::PS_PFX_Simple );
        simplePS->Apply();
    }

    engine->GetShaderManager().GetVShader( VShaderID::VS_PFX )->Apply();

    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    engine->GetContext()->PSSetShaderResources( 0, 1, srv.GetAddressOf() );

    Microsoft::WRL::ComPtr<ID3D11BlendState> oldBlendState;
    FLOAT oldBlendFactor[4] = {};
    UINT oldSampleMask = 0xffffffff;
    if ( extraRTV ) {
        engine->GetContext()->OMGetBlendState( oldBlendState.GetAddressOf(), oldBlendFactor, &oldSampleMask );

        static Microsoft::WRL::ComPtr<ID3D11BlendState> s_extraMaskBlendState;
        if ( !s_extraMaskBlendState ) {
            D3D11_BLEND_DESC blendDesc = {};
            blendDesc.IndependentBlendEnable = TRUE;
            blendDesc.RenderTarget[0].BlendEnable = FALSE;
            blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            blendDesc.RenderTarget[1].BlendEnable = TRUE;
            blendDesc.RenderTarget[1].SrcBlend = D3D11_BLEND_ONE;
            blendDesc.RenderTarget[1].DestBlend = D3D11_BLEND_ONE;
            blendDesc.RenderTarget[1].BlendOp = D3D11_BLEND_OP_ADD;
            blendDesc.RenderTarget[1].SrcBlendAlpha = D3D11_BLEND_ONE;
            blendDesc.RenderTarget[1].DestBlendAlpha = D3D11_BLEND_ONE;
            blendDesc.RenderTarget[1].BlendOpAlpha = D3D11_BLEND_OP_ADD;
            blendDesc.RenderTarget[1].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED;
            engine->GetDevice()->CreateBlendState( &blendDesc, s_extraMaskBlendState.GetAddressOf() );
        }
        if ( s_extraMaskBlendState ) {
            const FLOAT blendFactor[4] = {};
            engine->GetContext()->OMSetBlendState( s_extraMaskBlendState.Get(), blendFactor, 0xffffffff );
        }
    }

    ID3D11RenderTargetView* rtvs[2] = { rtv.Get(), extraRTV };
    engine->GetContext()->OMSetRenderTargets( extraRTV ? 2 : 1, rtvs, nullptr );

    if ( texture.Get() )
        engine->GetContext()->PSSetShaderResources( 0, 1, texture.GetAddressOf() );

    DrawFullScreenQuad();

    if ( extraRTV ) {
        engine->GetContext()->OMSetBlendState( oldBlendState.Get(), oldBlendFactor, oldSampleMask );
    }

    engine->GetContext()->PSSetShaderResources( 0, 1, srv.GetAddressOf() );
    engine->GetContext()->OMSetRenderTargets( 1, oldRTV.GetAddressOf(), oldDSV.Get() );

    if ( targetResolution.x != 0 && targetResolution.y != 0 ) {
        engine->GetContext()->RSSetViewports( 1, &oldVP );
    }

    return XR_SUCCESS;
}

/** Called on resize */
XRESULT D3D11PfxRenderer::OnResize( const INT2& newResolution ) {


    if ( PFX_FSR3 ) PFX_FSR3->Destroy();
    ReleaseWetGroundDepthHierarchy();
    m_texturePool->Clear(); // textures will be created on demand
    if ( !FeatureLevel10Compatibility ) {
        FX_SMAA->OnResize( newResolution );
    }

    return XR_SUCCESS;
}

XRESULT D3D11PfxRenderer::RenderGodRaysToTexture(
    ID3D11ShaderResourceView* backbuffer,
    ID3D11ShaderResourceView* depthCopy,
    ID3D11ShaderResourceView* lowClouds,
    ID3D11ShaderResourceView** outGodRaysSRV ) {
    return FX_GodRays->RenderToTexture( backbuffer, depthCopy, lowClouds, outGodRaysSRV );
}
XRESULT D3D11PfxRenderer::RenderVolumetricGodRaysToTexture(
    ID3D11ShaderResourceView* depthCopy,
    ID3D11ShaderResourceView* lowClouds,
    ID3D11ShaderResourceView** outGodRaysSRV ) {
    return FX_GodRays->RenderVolumetricToTexture( depthCopy, lowClouds, outGodRaysSRV );
}
XRESULT D3D11PfxRenderer::RenderCombinedGodRaysToTexture(
    ID3D11ShaderResourceView* backbuffer,
    ID3D11ShaderResourceView* depthCopy,
    ID3D11ShaderResourceView* lowClouds,
    ID3D11ShaderResourceView** outGodRaysSRV ) {
    return FX_GodRays->RenderCombinedToTexture( backbuffer, depthCopy, lowClouds, outGodRaysSRV );
}

XRESULT D3D11PfxRenderer::RenderPostFXComposition(
    ID3D11RenderTargetView* outputRTV,
    ID3D11ShaderResourceView* backbufferSRV,
    ID3D11ShaderResourceView* godraysSRV,
    ID3D11ShaderResourceView* depthSRV,
    bool compositionHeightFog,
    ID3D11RenderTargetView* transparencyAndCompositionMaskRTV,
    ID3D11RenderTargetView* reactiveMaskRTV ) {

    D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    auto& context = engine->GetContext();
    auto res = engine->GetResolution();

    // Set up shaders
    engine->GetShaderManager().GetVShader( VShaderID::VS_PFX )->Apply();
    auto compositionPS = engine->GetShaderManager().GetPShader( PShaderID::PS_PFX_Composition );
    compositionPS->Apply();

    // Update constants used by the height-fog composition permutation.
    auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    GSky* sky = Engine::GAPI->GetSky();
    CompositionControlConstantBuffer control = {};
    control.CC_HeightFogEnabled = compositionHeightFog ? 1.0f : 0.0f;
    control.CC_GodRaysEnabled = godraysSRV ? 1.0f : 0.0f;
    compositionPS->GetBuffer( "CompositionControl" ).Update( &control ).Bind();
    if ( compositionHeightFog ) {
        HeightfogConstantBuffer cb = {};
        {
            auto& proj = Engine::GAPI->GetProjectionMatrix();
            cb.HF_ProjParams = float4( 1.0f / proj._11, 1.0f / proj._22, proj._43, proj._33 );
        }
        XMStoreFloat4x4( &cb.InvView, XMMatrixInverse( nullptr, Engine::GAPI->GetViewMatrixXM() ) );
        cb.CameraPosition = Engine::GAPI->GetCameraPosition();
        cb.HF_GlobalDensity = settings.FogGlobalDensity;
        cb.HF_HeightFalloff = settings.FogHeightFalloff;
        float height = settings.FogHeight;
        cb.HF_RainGlobalDensity = settings.RainFogDensity;
        cb.HF_RainHeightFalloff = cb.HF_HeightFalloff;
        cb.HF_RainFogHeight = height;
        XMVECTOR color = XMLoadFloat3( settings.FogColorMod.toXMFLOAT3() );

        float fnear = 15000.0f;
        float ffar = 60000.0f;
        float secScale = std::min<float>( settings.SectionDrawRadius, settings.FogRange );

        cb.HF_WeightZNear = std::max( 0.0f, WORLD_SECTION_SIZE * ((secScale - 0.5f) * 0.7f) - (ffar - fnear) );
        cb.HF_WeightZFar = WORLD_SECTION_SIZE * ((secScale - 0.5f) * 0.8f);

        float atmoMax = 83200.0f;
        float atmoMin = 27799.9922f;
        cb.HF_WeightZFar = std::min( cb.HF_WeightZFar, atmoMax );
        cb.HF_WeightZNear = std::min( cb.HF_WeightZNear, atmoMin );
        cb.HF_RainWeightZNear = cb.HF_WeightZNear;
        cb.HF_RainWeightZFar = cb.HF_WeightZFar;
        cb.HF_FogOverride = std::clamp( Engine::GAPI->GetFogOverride(), 0.0f, 1.0f );

#if !defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F)
        float fogDensityFactor = 2;
#else
        float fogDensityFactor = pow( 15000.0f / Engine::GAPI->GetFarZ(), 4.0f );
#endif

        if ( Engine::GAPI->GetFogOverride() > 0.0f ) {
            height = Toolbox::lerp( height, Engine::GAPI->GetCameraPosition().y + 10000, Engine::GAPI->GetFogOverride() );
            color = Engine::GAPI->GetFogColor();
#if !defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F)
            cb.HF_HeightFalloff = Toolbox::lerp( cb.HF_HeightFalloff, 0.000001f, Engine::GAPI->GetFogOverride() );
#endif
            cb.HF_GlobalDensity = Toolbox::lerp( cb.HF_GlobalDensity, cb.HF_GlobalDensity * fogDensityFactor, Engine::GAPI->GetFogOverride() );
#if !defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F)
            cb.HF_WeightZNear = Toolbox::lerp( cb.HF_WeightZNear, WORLD_SECTION_SIZE * 0.09f, Engine::GAPI->GetFogOverride() );
            cb.HF_WeightZFar = Toolbox::lerp( cb.HF_WeightZFar, WORLD_SECTION_SIZE * 0.8, Engine::GAPI->GetFogOverride() );
#endif
        }

cb.HF_FogHeight = height;
cb.HF_ProjAB = float2( Engine::GAPI->GetProjectionMatrix()._33, Engine::GAPI->GetProjectionMatrix()._34 );
float rain = sky ? std::clamp( sky->GetAtmosphereCB().AC_RainFXWeight, 0.0f, 1.0f ) : 0.0f;
float nightWeight = sky ? std::clamp( -sky->GetAtmosphereCB().AC_LightPos.y * 4.0f, 0.0f, 1.0f ) : 0.0f;
float rainNightFogFade = std::clamp( (rain - 0.18f) / (0.88f - 0.18f), 0.0f, 1.0f );
rainNightFogFade = rainNightFogFade * rainNightFogFade * (3.0f - 2.0f * rainNightFogFade);
float targetNightFogRainFade = nightWeight * rainNightFogFade;
float currentTime = Engine::GAPI->GetTimeSeconds();
if ( !NightFogRainFadeInitialized ) {
    NightFogRainFadeInitialized = true;
    LastNightFogRainFadeTime = currentTime;
    NightFogRainFade = 0.0f;
}
float nightFogFadeDeltaTime = std::clamp( currentTime - LastNightFogRainFadeTime, 0.0f, 0.1f );
LastNightFogRainFadeTime = currentTime;
float nightFogFadeSpeed = targetNightFogRainFade > NightFogRainFade ? 0.35f : 0.55f;
float nightFogFadeStep = std::clamp( nightFogFadeDeltaTime * nightFogFadeSpeed, 0.0f, 1.0f );
NightFogRainFade = std::clamp( NightFogRainFade + (targetNightFogRainFade - NightFogRainFade) * nightFogFadeStep, 0.0f, 1.0f );
cb.HF_Pad3 = float2( NightFogRainFade, 0.0f );
XMFLOAT3 FogColorMod;
XMStoreFloat3( &FogColorMod, color );
cb.HF_FogColorMod = FogColorMod;
cb.HF_RainFogColor = settings.RainFogColor;
compositionPS->GetBuffer( "PFXBuffer" ).Update( &cb ).Bind();
    }
    if ( compositionHeightFog && sky ) {
        compositionPS->GetBuffer( "Atmosphere" ).Update( &sky->GetAtmosphereCB() ).Bind();
    }

    // Set viewport
    D3D11_VIEWPORT vp = {};
    vp.Width = static_cast<float>(res.x);
    vp.Height = static_cast<float>(res.y);
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    context->RSSetViewports( 1, &vp );

    const bool requestedFsr3Masks = transparencyAndCompositionMaskRTV && reactiveMaskRTV;
    ID3D11BlendState* fogMaskBlendState = requestedFsr3Masks
        ? GetFogCompositionBlendState() : nullptr;
    const bool writeFsr3Masks = requestedFsr3Masks && fogMaskBlendState;

    // Bind the scene output and, for FSR3, preserve/extend both masks. The
    // mask blend state uses MAX so earlier geometry and rain contributions are
    // not overwritten by this late full-screen composition pass.
    ID3D11RenderTargetView* rtvs[3] = {
        outputRTV,
        transparencyAndCompositionMaskRTV,
        reactiveMaskRTV
    };
    context->OMSetRenderTargets( writeFsr3Masks ? 3u : 1u, rtvs, nullptr );

    ID3D11ShaderResourceView* srvs[3] = {
        backbufferSRV, godraysSRV, depthSRV
    };
    context->PSSetShaderResources( 0, 3, srvs );

    // No blending - direct overwrite
    Engine::GAPI->GetRendererState().BlendState.SetDefault();
    Engine::GAPI->GetRendererState().BlendState.SetDirty();
    Engine::GAPI->GetRendererState().DepthState.DepthBufferCompareFunc =
        GothicDepthBufferStateInfo::CF_COMPARISON_ALWAYS;
    Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = false;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();

    // DrawFullScreenQuad updates the engine's cached blend state immediately
    // before drawing, so apply the mask-preserving state after that update and
    // issue the fullscreen triangle directly.
    engine->UpdateRenderStates();
    Microsoft::WRL::ComPtr<ID3D11BlendState> previousBlendState;
    FLOAT previousBlendFactor[4] = {};
    UINT previousSampleMask = 0xffffffff;
    context->OMGetBlendState( previousBlendState.GetAddressOf(), previousBlendFactor, &previousSampleMask );
    if ( writeFsr3Masks ) {
        const FLOAT blendFactor[4] = {};
        context->OMSetBlendState( fogMaskBlendState, blendFactor, 0xffffffff );
    }
    context->IASetPrimitiveTopology( D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
    context->Draw( 3, 0 );
    if ( writeFsr3Masks ) {
        context->OMSetBlendState( previousBlendState.Get(), previousBlendFactor, previousSampleMask );
    }

    // Release mask RTV bindings before FSR3 consumes the same textures as SRVs.
    context->OMSetRenderTargets( 1, &outputRTV, nullptr );

    // Unbind SRVs
    ID3D11ShaderResourceView* nullSRVs[3] = {};
    context->PSSetShaderResources( 0, 3, nullSRVs );

    // Restore default states
    Engine::GAPI->GetRendererState().DepthState.DepthBufferCompareFunc =
        GothicDepthBufferStateInfo::DEFAULT_DEPTH_COMP_STATE;
    Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = true;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();

    return XR_SUCCESS;
}

ID3D11BlendState* D3D11PfxRenderer::GetFogCompositionBlendState() {
    if ( m_FogCompositionBlendState ) {
        return m_FogCompositionBlendState.Get();
    }

    auto* engine = reinterpret_cast<D3D11GraphicsEngine*>( Engine::GraphicsEngine );
    if ( !engine || !engine->GetDevice().Get() ) {
        return nullptr;
    }

    D3D11_BLEND_DESC desc = {};
    desc.IndependentBlendEnable = TRUE;

    auto& sceneTarget = desc.RenderTarget[0];
    sceneTarget.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

    for ( UINT targetIndex = 1; targetIndex <= 2; ++targetIndex ) {
        auto& maskTarget = desc.RenderTarget[targetIndex];
        maskTarget.BlendEnable = TRUE;
        maskTarget.SrcBlend = D3D11_BLEND_ONE;
        maskTarget.DestBlend = D3D11_BLEND_ONE;
        maskTarget.BlendOp = D3D11_BLEND_OP_MAX;
        maskTarget.SrcBlendAlpha = D3D11_BLEND_ONE;
        maskTarget.DestBlendAlpha = D3D11_BLEND_ONE;
        maskTarget.BlendOpAlpha = D3D11_BLEND_OP_MAX;
        maskTarget.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED;
    }

    if ( FAILED( engine->GetDevice()->CreateBlendState(
        &desc, m_FogCompositionBlendState.GetAddressOf() ) ) ) {
        LogError() << "Fog: Failed to create FSR3 composition-mask blend state.";
        return nullptr;
    }
    return m_FogCompositionBlendState.Get();
}

XRESULT D3D11PfxRenderer::RenderLowCloudLayer(
    ID3D11RenderTargetView* cloudLayerRTV,
    ID3D11RenderTargetView* cloudDepthRTV,
    ID3D11RenderTargetView* skyCloudLayerRTV,
    ID3D11ShaderResourceView* sceneSRV,
    ID3D11ShaderResourceView* depthSRV ) {
    if ( !cloudLayerRTV || !cloudDepthRTV || !skyCloudLayerRTV || !sceneSRV || !depthSRV ) {
        return XR_SUCCESS;
    }

    D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    auto& context = engine->GetContext();
    GSky* sky = Engine::GAPI->GetSky();
    if ( !sky ) {
        return XR_SUCCESS;
    }

    auto lowCloudPS = engine->GetShaderManager().GetPShader( PShaderID::PS_PFX_LowClouds );
    auto vs = engine->GetShaderManager().GetVShader( VShaderID::VS_PFX );
    if ( !lowCloudPS || !vs ) {
        return XR_FAILED;
    }

    auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    HeightfogConstantBuffer cb = {};
    {
        auto& proj = Engine::GAPI->GetProjectionMatrix();
        cb.HF_ProjParams = float4( 1.0f / proj._11, 1.0f / proj._22, proj._43, proj._33 );
    }
    XMStoreFloat4x4( &cb.InvView, XMMatrixInverse( nullptr, Engine::GAPI->GetViewMatrixXM() ) );
    cb.CameraPosition = Engine::GAPI->GetCameraPosition();
    cb.HF_GlobalDensity = settings.FogGlobalDensity;
    const float baseFogDensity = cb.HF_GlobalDensity;
    cb.HF_HeightFalloff = settings.FogHeightFalloff;

    float height = settings.FogHeight;
    XMVECTOR color = XMLoadFloat3( settings.FogColorMod.toXMFLOAT3() );

    float fnear = 15000.0f;
    float ffar = 60000.0f;
    float secScale = std::min<float>( settings.SectionDrawRadius, settings.FogRange );

    cb.HF_WeightZNear = std::max( 0.0f, WORLD_SECTION_SIZE * ((secScale - 0.5f) * 0.7f) - (ffar - fnear) );
    cb.HF_WeightZFar = WORLD_SECTION_SIZE * ((secScale - 0.5f) * 0.8f);

    float atmoMax = 83200.0f;
    float atmoMin = 27799.9922f;
    cb.HF_WeightZFar = std::min( cb.HF_WeightZFar, atmoMax );
    cb.HF_WeightZNear = std::min( cb.HF_WeightZNear, atmoMin );
    cb.HF_FogOverride = std::clamp( Engine::GAPI->GetFogOverride(), 0.0f, 1.0f );

#if !defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F)
    float fogDensityFactor = 2;
#else
    float fogDensityFactor = pow( 15000.0f / Engine::GAPI->GetFarZ(), 4.0f );
#endif

    if ( Engine::GAPI->GetFogOverride() > 0.0f ) {
        height = Toolbox::lerp( height, Engine::GAPI->GetCameraPosition().y + 10000, Engine::GAPI->GetFogOverride() );
        color = Engine::GAPI->GetFogColor();
#if !defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F)
        cb.HF_HeightFalloff = Toolbox::lerp( cb.HF_HeightFalloff, 0.000001f, Engine::GAPI->GetFogOverride() );
#endif
        cb.HF_GlobalDensity = Toolbox::lerp( cb.HF_GlobalDensity, cb.HF_GlobalDensity * fogDensityFactor, Engine::GAPI->GetFogOverride() );
#if !defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F)
        cb.HF_WeightZNear = Toolbox::lerp( cb.HF_WeightZNear, WORLD_SECTION_SIZE * 0.09f, Engine::GAPI->GetFogOverride() );
        cb.HF_WeightZFar = Toolbox::lerp( cb.HF_WeightZFar, WORLD_SECTION_SIZE * 0.8, Engine::GAPI->GetFogOverride() );
#endif
    }

    cb.HF_FogHeight = height;
    cb.HF_ProjAB = float2( Engine::GAPI->GetProjectionMatrix()._33, Engine::GAPI->GetProjectionMatrix()._34 );

    float rain = sky->GetAtmosphereCB().AC_RainFXWeight;
    float rainFogColorWeight = std::min( 1.0f, rain * 2.0f );
    float daylightRainFog = std::max( 0.0f, std::min( 1.0f, (sky->GetAtmosphereCB().AC_LightPos.y + 0.05f) * 4.0f ) );
    daylightRainFog = daylightRainFog * daylightRainFog * (3.0f - 2.0f * daylightRainFog);
    rainFogColorWeight *= daylightRainFog;

    XMFLOAT3 fogColorMod;
    XMStoreFloat3( &fogColorMod, XMVectorLerpV( color, XMLoadFloat3( &settings.RainFogColor ), XMVectorSet( rainFogColorWeight, rainFogColorWeight, rainFogColorWeight, 0 ) ) );
    cb.HF_FogColorMod = fogColorMod;
    const float rainFogDensity = Toolbox::lerp( baseFogDensity, settings.RainFogDensity, std::clamp( rain, 0.0f, 1.0f ) );
    cb.HF_GlobalDensity = std::max( cb.HF_GlobalDensity, rainFogDensity );

    vs->Apply();

    const INT2 res = engine->GetResolution();

    Microsoft::WRL::ComPtr<ID3D11Resource> cloudLayerResource;
    cloudLayerRTV->GetResource( cloudLayerResource.GetAddressOf() );
    Microsoft::WRL::ComPtr<ID3D11Texture2D> cloudLayerTexture;
    if ( !cloudLayerResource || FAILED( cloudLayerResource.As( &cloudLayerTexture ) ) || !cloudLayerTexture ) {
        return XR_FAILED;
    }
    D3D11_TEXTURE2D_DESC cloudLayerDesc = {};
    cloudLayerTexture->GetDesc( &cloudLayerDesc );

    D3D11_VIEWPORT vp = {};
    vp.Width = static_cast<float>( cloudLayerDesc.Width );
    vp.Height = static_cast<float>( cloudLayerDesc.Height );
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    context->RSSetViewports( 1, &vp );

    const float clearValue[4] = {};
    context->ClearRenderTargetView( cloudLayerRTV, clearValue );
    context->ClearRenderTargetView( cloudDepthRTV, clearValue );
    context->ClearRenderTargetView( skyCloudLayerRTV, clearValue );

    ID3D11RenderTargetView* lowCloudRTVs[3] = { cloudLayerRTV, cloudDepthRTV, skyCloudLayerRTV };
    context->OMSetRenderTargets( 3, lowCloudRTVs, nullptr );

    lowCloudPS->Apply();
    lowCloudPS->GetBuffer( "PFXBuffer" ).Update( &cb ).Bind();
    lowCloudPS->GetBuffer( "Atmosphere" ).Update( &sky->GetAtmosphereCB() ).Bind();

    ID3D11ShaderResourceView* cloudSRVs[2] = { sceneSRV, depthSRV };
    context->PSSetShaderResources( 0, 2, cloudSRVs );

    Engine::GAPI->GetRendererState().BlendState.SetDefault();
    Engine::GAPI->GetRendererState().BlendState.SetDirty();
    Engine::GAPI->GetRendererState().DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::CF_COMPARISON_ALWAYS;
    Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = false;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();

    DrawFullScreenQuad();

    ID3D11ShaderResourceView* nullSRVs[2] = {};
    context->PSSetShaderResources( 0, 2, nullSRVs );

    vp.Width = static_cast<float>( res.x );
    vp.Height = static_cast<float>( res.y );
    context->RSSetViewports( 1, &vp );
    Engine::GAPI->GetRendererState().DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::DEFAULT_DEPTH_COMP_STATE;
    Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = true;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();

    return XR_SUCCESS;
}

XRESULT D3D11PfxRenderer::CompositeLowClouds(
    ID3D11RenderTargetView* outputRTV,
    ID3D11ShaderResourceView* sceneSRV,
    ID3D11ShaderResourceView* lowCloudLayerSRV,
    ID3D11ShaderResourceView* lowCloudDepthSRV,
    ID3D11ShaderResourceView* depthSRV,
    ID3D11ShaderResourceView* skyCloudLayerSRV ) {
    if ( !outputRTV || !sceneSRV || !lowCloudLayerSRV || !lowCloudDepthSRV || !depthSRV || !skyCloudLayerSRV ) {
        return XR_SUCCESS;
    }

    D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    auto& context = engine->GetContext();
    GSky* sky = Engine::GAPI->GetSky();
    if ( !sky ) {
        return XR_SUCCESS;
    }

    auto lowCloudCompositePS = engine->GetShaderManager().GetPShader( PShaderID::PS_PFX_LowCloudComposite );
    auto vs = engine->GetShaderManager().GetVShader( VShaderID::VS_PFX );
    if ( !lowCloudCompositePS || !vs ) {
        return XR_FAILED;
    }

    auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    HeightfogConstantBuffer cb = {};
    {
        auto& proj = Engine::GAPI->GetProjectionMatrix();
        cb.HF_ProjParams = float4( 1.0f / proj._11, 1.0f / proj._22, proj._43, proj._33 );
    }
    XMStoreFloat4x4( &cb.InvView, XMMatrixInverse( nullptr, Engine::GAPI->GetViewMatrixXM() ) );
    cb.CameraPosition = Engine::GAPI->GetCameraPosition();
    cb.HF_GlobalDensity = settings.FogGlobalDensity;
    const float baseFogDensity = cb.HF_GlobalDensity;
    cb.HF_HeightFalloff = settings.FogHeightFalloff;
    float height = settings.FogHeight;
    XMVECTOR color = XMLoadFloat3( settings.FogColorMod.toXMFLOAT3() );
    float fnear = 15000.0f;
    float ffar = 60000.0f;
    float secScale = std::min<float>( settings.SectionDrawRadius, settings.FogRange );
    cb.HF_WeightZNear = std::max( 0.0f, WORLD_SECTION_SIZE * ((secScale - 0.5f) * 0.7f) - (ffar - fnear) );
    cb.HF_WeightZFar = WORLD_SECTION_SIZE * ((secScale - 0.5f) * 0.8f);
    cb.HF_WeightZFar = std::min( cb.HF_WeightZFar, 83200.0f );
    cb.HF_WeightZNear = std::min( cb.HF_WeightZNear, 27799.9922f );
    cb.HF_FogOverride = std::clamp( Engine::GAPI->GetFogOverride(), 0.0f, 1.0f );
#if !defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F)
    float fogDensityFactor = 2;
#else
    float fogDensityFactor = pow( 15000.0f / Engine::GAPI->GetFarZ(), 4.0f );
#endif
    if ( Engine::GAPI->GetFogOverride() > 0.0f ) {
        height = Toolbox::lerp( height, Engine::GAPI->GetCameraPosition().y + 10000, Engine::GAPI->GetFogOverride() );
        color = Engine::GAPI->GetFogColor();
#if !defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F)
        cb.HF_HeightFalloff = Toolbox::lerp( cb.HF_HeightFalloff, 0.000001f, Engine::GAPI->GetFogOverride() );
#endif
        cb.HF_GlobalDensity = Toolbox::lerp( cb.HF_GlobalDensity, cb.HF_GlobalDensity * fogDensityFactor, Engine::GAPI->GetFogOverride() );
#if !defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F)
        cb.HF_WeightZNear = Toolbox::lerp( cb.HF_WeightZNear, WORLD_SECTION_SIZE * 0.09f, Engine::GAPI->GetFogOverride() );
        cb.HF_WeightZFar = Toolbox::lerp( cb.HF_WeightZFar, WORLD_SECTION_SIZE * 0.8, Engine::GAPI->GetFogOverride() );
#endif
    }
    cb.HF_FogHeight = height;
    cb.HF_ProjAB = float2( Engine::GAPI->GetProjectionMatrix()._33, Engine::GAPI->GetProjectionMatrix()._34 );
    float rain = sky->GetAtmosphereCB().AC_RainFXWeight;
    float rainFogColorWeight = std::min( 1.0f, rain * 2.0f );
    float daylightRainFog = std::max( 0.0f, std::min( 1.0f, (sky->GetAtmosphereCB().AC_LightPos.y + 0.05f) * 4.0f ) );
    daylightRainFog = daylightRainFog * daylightRainFog * (3.0f - 2.0f * daylightRainFog);
    rainFogColorWeight *= daylightRainFog;
    XMFLOAT3 fogColorMod;
    XMStoreFloat3( &fogColorMod, XMVectorLerpV( color, XMLoadFloat3( &settings.RainFogColor ), XMVectorSet( rainFogColorWeight, rainFogColorWeight, rainFogColorWeight, 0 ) ) );
    cb.HF_FogColorMod = fogColorMod;
    const float rainFogDensity = Toolbox::lerp( baseFogDensity, settings.RainFogDensity, std::clamp( rain, 0.0f, 1.0f ) );
    cb.HF_GlobalDensity = std::max( cb.HF_GlobalDensity, rainFogDensity );
    auto res = engine->GetResolution();
    D3D11_VIEWPORT vp = {};
    vp.Width = static_cast<float>( res.x );
    vp.Height = static_cast<float>( res.y );
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    context->RSSetViewports( 1, &vp );
    context->OMSetRenderTargets( 1, &outputRTV, nullptr );
    vs->Apply();
    lowCloudCompositePS->Apply();
    lowCloudCompositePS->GetBuffer( "PFXBuffer" ).Update( &cb ).Bind();
    lowCloudCompositePS->GetBuffer( "Atmosphere" ).Update( &sky->GetAtmosphereCB() ).Bind();
    ID3D11ShaderResourceView* compositeSRVs[5] = {
        sceneSRV,
        lowCloudLayerSRV,
        lowCloudDepthSRV,
        depthSRV,
        skyCloudLayerSRV
    };
    context->PSSetShaderResources( 0, 5, compositeSRVs );

    Engine::GAPI->GetRendererState().BlendState.SetDefault();
    Engine::GAPI->GetRendererState().BlendState.SetDirty();
    Engine::GAPI->GetRendererState().DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::CF_COMPARISON_ALWAYS;
    Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = false;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();

    DrawFullScreenQuad();

    ID3D11ShaderResourceView* nullCompositeSRVs[5] = {};
    context->PSSetShaderResources( 0, 5, nullCompositeSRVs );

    Engine::GAPI->GetRendererState().DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::DEFAULT_DEPTH_COMP_STATE;
    Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = true;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();

    return XR_SUCCESS;
}

XRESULT D3D11PfxRenderer::RenderLowClouds( ID3D11RenderTargetView* outputRTV,
                                           ID3D11ShaderResourceView* sceneSRV,
                                           ID3D11ShaderResourceView* depthSRV ) {
    if ( !outputRTV || !sceneSRV || !depthSRV ) {
        return XR_SUCCESS;
    }

    D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    auto res = engine->GetResolution();
    const INT2 cloudRes( std::max( 1, (res.x + 3) / 4 ), std::max( 1, (res.y + 3) / 4 ) );
    auto lowCloudLayer = m_texturePool->Acquire( TexturePool::Description{ cloudRes.x, cloudRes.y, DXGI_FORMAT_R16G16B16A16_FLOAT } );
    auto lowCloudDepth = m_texturePool->Acquire( TexturePool::Description{ cloudRes.x, cloudRes.y, DXGI_FORMAT_R32_FLOAT } );
    auto skyCloudLayer = m_texturePool->Acquire( TexturePool::Description{ cloudRes.x, cloudRes.y, DXGI_FORMAT_R16G16B16A16_FLOAT } );
    if ( !lowCloudLayer || !lowCloudDepth || !skyCloudLayer
        || !lowCloudLayer->GetRenderTargetView().Get() || !lowCloudLayer->GetShaderResView().Get()
        || !lowCloudDepth->GetRenderTargetView().Get() || !lowCloudDepth->GetShaderResView().Get()
        || !skyCloudLayer->GetRenderTargetView().Get() || !skyCloudLayer->GetShaderResView().Get() ) {
        return XR_FAILED;
    }

    XRESULT result = RenderLowCloudLayer(
        lowCloudLayer->GetRenderTargetView().Get(),
        lowCloudDepth->GetRenderTargetView().Get(),
        skyCloudLayer->GetRenderTargetView().Get(),
        sceneSRV,
        depthSRV );
    if ( result != XR_SUCCESS ) {
        return result;
    }

    return CompositeLowClouds(
        outputRTV,
        sceneSRV,
        lowCloudLayer->GetShaderResView().Get(),
        lowCloudDepth->GetShaderResView().Get(),
        depthSRV,
        skyCloudLayer->GetShaderResView().Get() );
}
XRESULT D3D11PfxRenderer::RenderXeGTAO( ID3D11ShaderResourceView* depthSRV,
                                        ID3D11ShaderResourceView* normalsSRV,
                                        ID3D11ShaderResourceView* npcMaskSRV,
                                        ID3D11RenderTargetView* outputRTV ) {
    if ( !PFX_XeGTAO ) return XR_FAILED;
    return PFX_XeGTAO->Render( depthSRV, normalsSRV, npcMaskSRV, outputRTV );
}

TextureHandle D3D11PfxRenderer::GetTempBuffer()
{
    D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    DXGI_FORMAT bbufferFormat = engine->GetBackBufferFormat(); // actually intermediate backbuffer format -> HDRBackbuffer
    auto res = engine->GetResolution();

    return m_texturePool->Acquire( TexturePool::Description{res.x, res.y, bbufferFormat });
}

TextureHandle D3D11PfxRenderer::GetBackbufferTempBuffer()
{
    D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    auto res = engine->GetBackbufferResolution();

    return m_texturePool->Acquire( TexturePool::Description{ res.x, res.y, DXGI_FORMAT_R16G16B16A16_FLOAT } );
}

TextureHandle D3D11PfxRenderer::GetTempBufferDS4()
{
    D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    DXGI_FORMAT bbufferFormat = engine->GetBackBufferFormat(); // actually intermediate backbuffer format -> HDRBackbuffer
    auto res = engine->GetResolution();

    return m_texturePool->Acquire( TexturePool::Description{ res.x / 4, res.y / 4, bbufferFormat } );
}

void D3D11PfxRenderer::FreeResources()
{
    auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    if ( this->FX_SMAA
        && settings.AntiAliasingMode != GothicRendererSettings::AA_SMAA ) {
        this->FX_SMAA->ReleaseResources();
    }
}
