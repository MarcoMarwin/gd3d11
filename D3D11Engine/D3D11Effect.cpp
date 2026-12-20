#include "pch.h"
#include "D3D11Effect.h"
#include "D3D11GraphicsEngineBase.h"
#include "Engine.h"
#include "D3D11ShaderManager.h"
#include "GothicAPI.h"
#include "D3D11VertexBuffer.h"
#include "D3D11VShader.h"
#include "D3D11GShader.h"
#include "D3D11PShader.h"
#include "D3D11ConstantBuffer.h"
#include "GSky.h"
#include <DDSTextureLoader.h>
#include "RenderToTextureBuffer.h"
#include "D3D11_Helpers.h"
#include "D3D11PipelineStateCache.h"

// Required by the rain-shadowmap path.
#include "D3D11GraphicsEngine.h"
#include "oCGame.h"
#include "zFILE_VDFS.h"

constexpr float snowSpeedFactor = 0.15f;

namespace {
    const float2 snowScale( 1.15f, 1.15f );
    const float2 rainScale( 2.85f, 3.65f );

    float2 ComputeRainParticleScale( bool isSnow, const float3& pad1, const GothicRendererState& state ) {
        float2 scale = isSnow ? snowScale : rainScale;
        if ( !isSnow && state.RendererSettings.AntiAliasingMode == GothicRendererSettings::AA_FSR3
            && state.RendererSettings.Upscaler == GothicRendererSettings::UPSCALER_FSR_3 ) {
            if ( pad1.y > 0.5f ) {
                scale.x *= 1.6f;
                scale.y *= 1.1f;
            } else if ( pad1.z > 0.0f ) {
                scale.x *= 1.25f;
            }
        }
        return scale;
    }
}

D3D11Effect::D3D11Effect() {
    RainBufferStatic = nullptr;
    RainBufferDrawFrom = nullptr;
    RainBufferStreamTo = nullptr;
    RainBufferInitial = nullptr;
}

D3D11Effect::~D3D11Effect() {
    delete RainBufferStatic;
    delete RainBufferInitial;
    delete RainBufferDrawFrom;
    delete RainBufferStreamTo;
}

ID3D11BlendState* D3D11Effect::GetRainReactiveBlendState() {
    if ( m_RainReactiveBlendState ) {
        return m_RainReactiveBlendState.Get();
    }

    auto* engine = reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine);
    if ( !engine || !engine->GetDevice().Get() || engine->GetDevice()->GetFeatureLevel() < D3D_FEATURE_LEVEL_10_1 ) {
        return nullptr;
    }

    D3D11_BLEND_DESC desc = {};
    desc.IndependentBlendEnable = TRUE;

    auto& colorTarget = desc.RenderTarget[0];
    colorTarget.BlendEnable = TRUE;
    colorTarget.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    colorTarget.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    colorTarget.BlendOp = D3D11_BLEND_OP_ADD;
    colorTarget.SrcBlendAlpha = D3D11_BLEND_ONE;
    colorTarget.DestBlendAlpha = D3D11_BLEND_ZERO;
    colorTarget.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    colorTarget.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

    auto& reactiveTarget = desc.RenderTarget[1];
    reactiveTarget.BlendEnable = TRUE;
    reactiveTarget.SrcBlend = D3D11_BLEND_ONE;
    reactiveTarget.DestBlend = D3D11_BLEND_ONE;
    reactiveTarget.BlendOp = D3D11_BLEND_OP_MAX;
    reactiveTarget.SrcBlendAlpha = D3D11_BLEND_ONE;
    reactiveTarget.DestBlendAlpha = D3D11_BLEND_ONE;
    reactiveTarget.BlendOpAlpha = D3D11_BLEND_OP_MAX;
    reactiveTarget.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED;

    if ( FAILED( engine->GetDevice()->CreateBlendState( &desc, m_RainReactiveBlendState.GetAddressOf() ) ) ) {
        LogError() << "Rain: Failed to create independent FSR3 reactive-mask blend state.";
        return nullptr;
    }
    return m_RainReactiveBlendState.Get();
}

/** Loads a texture array from numbered DDS files. */
HRESULT LoadTextureArray( Microsoft::WRL::ComPtr<ID3D11Device1> pd3dDevice, Microsoft::WRL::ComPtr<ID3D11DeviceContext1> context, const char* sTexturePrefix, int iNumTextures, ID3D11Texture2D** ppTex2D, ID3D11ShaderResourceView** ppSRV );

/** Fills the mutable and immutable raindrop data. */
void D3D11Effect::FillRandomRaindropData( std::vector<RainParticleDynamic>& dynamicData, std::vector<RainParticleStatic>& staticData ) {
    // Based on NVIDIA's rain sample.

    float radius = Engine::GAPI->GetRendererState().RendererSettings.RainRadiusRange;
    float height = Engine::GAPI->GetRendererState().RendererSettings.RainHeightRange;

    for ( size_t i = 0; i < dynamicData.size(); i++ ) {
        // Vogel-disc distribution for rain particle placement
        const float normalizedRadius = sqrt( (static_cast<float>(i) + 0.5f)
            / static_cast<float>(dynamicData.size()) );
        const float angle = static_cast<float>(i) * 2.39996323f
            + (Toolbox::frand() - 0.5f) * 0.12f;
        const float SeedX = cos( angle ) * normalizedRadius * radius * 0.5f;
        const float SeedZ = sin( angle ) * normalizedRadius * radius * 0.5f;
        float SeedY = Toolbox::frand() * height;

        //add some random speed to the particles, to prevent all the particles from following exactly the same trajectory
        //additionally, random speeds in the vertical direction ensure that temporal aliasing is minimized
        float SpeedX = 40.0f * (Toolbox::frand() / 20.0f);
        float SpeedZ = 40.0f * (Toolbox::frand() / 20.0f);
        float SpeedY = 40.0f * (Toolbox::frand() / 10.0f);

        // Mutable data
        RainParticleDynamic& dynamic = dynamicData[i];
        dynamic.position = float3( SeedX + Engine::GAPI->GetCameraPosition().x, SeedY + Engine::GAPI->GetCameraPosition().y, SeedZ + Engine::GAPI->GetCameraPosition().z );
        dynamic.velocity = XMFLOAT3( SpeedX, SpeedY, SpeedZ );

        // Immutable data
        RainParticleStatic& immutable = staticData[i];
        immutable.seed = float3( SeedX, SeedY, SeedZ );
        immutable.randomBrightness = Toolbox::frand();

        //get an integer between 1 and 8 inclusive to decide which of the 8 types of rain textures the particle will use
        short* s = reinterpret_cast<short*>(&immutable.drawMode);
        s[0] = static_cast<short>( floor( Toolbox::frand() * 8 + 1 ) );
        s[1] = static_cast<short>( floor( Toolbox::frand() * 0xFFFF ) ); // Just a random number
    }
}

AdvanceRainConstantBuffer D3D11Effect::BuildAdvanceRainConstantBuffer( bool outputResolution, bool useRainExclusionMask, bool snowLandingActive, float snowBlend, int moveOrParticleCount ) {
    D3D11GraphicsEngineBase* e = reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine);
    GothicRendererState& state = Engine::GAPI->GetRendererState();

    auto velocity = state.RendererSettings.RainGlobalVelocity;
    const float speedScale = 1.0f + (snowSpeedFactor - 1.0f) * std::clamp( snowBlend, 0.0f, 1.0f );
    velocity = XMFLOAT3( velocity.x * speedScale, velocity.y * speedScale, velocity.z * speedScale );

    AdvanceRainConstantBuffer acb = {};
    XMFLOAT3 LightPosition_XMFloat3;
    XMStoreFloat3( &LightPosition_XMFloat3, XMLoadFloat3( &Engine::GAPI->GetSky()->GetAtmosphereSettings().LightDirection ) * Engine::GAPI->GetSky()->GetAtmosphereSettings().OuterRadius + Engine::GAPI->GetCameraPositionXM() );
    acb.AR_LightPosition = LightPosition_XMFloat3;
    acb.AR_FPS = state.RendererInfo.FPS;
    acb.AR_Radius = state.RendererSettings.RainRadiusRange;
    acb.AR_Height = state.RendererSettings.RainHeightRange;
    acb.AR_CameraPosition = Engine::GAPI->GetCameraPosition();
    acb.AR_GlobalVelocity = velocity;
    acb.AR_MoveRainParticles = moveOrParticleCount;
    acb.AR_Pad1.x = useRainExclusionMask ? 1.0f : 0.0f;
    acb.AR_Pad1.y = !outputResolution
        && state.RendererSettings.AntiAliasingMode == GothicRendererSettings::AA_FSR3
        && state.RendererSettings.Upscaler == GothicRendererSettings::UPSCALER_FSR_3 ? 1.0f : 0.0f;
    acb.AR_Pad1.z = outputResolution
        ? static_cast<float>(e->GetResolution().x) / static_cast<float>(e->GetBackbufferResolution().x)
        : 0.0f;
    acb.AR_SnowLandingActive = snowLandingActive ? 1.0f : 0.0f;
    return acb;
}

XRESULT D3D11Effect::RenderPrecipitationLayers( D3D11GraphicsEngineBase* e, UINT numParticles, const float3& pad1, float rainWeight, float snowWeight, float snowAccumulation ) {
    GothicRendererState& state = Engine::GAPI->GetRendererState();
    auto particleVS = e->GetShaderManager().GetVShader( VShaderID::VS_ParticlePointShaded );
    if ( !particleVS || !particleVS->GetShader().Get() ) {
        return XR_FAILED;
    }

    auto rainPS = e->GetShaderManager().GetPShader( PShaderID::PS_Rain );
    auto snowPS = e->GetShaderManager().GetPShader( PShaderID::PS_Rain_Snow );

    const bool drawRainLayer = rainWeight > 0.005f && rainPS && rainPS->GetShader().Get();
    const bool drawSnowLayer = snowWeight > 0.005f && snowPS && snowPS->GetShader().Get();
    if ( !drawRainLayer && !drawSnowLayer ) {
        return XR_SUCCESS;
    }

    state.BlendState.SetAlphaBlending();
    state.BlendState.SetDirty();
    state.DepthState.DepthWriteEnabled = false;
    state.DepthState.SetDirty();
    state.RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
    state.RasterizerState.SetDirty();

    D3D11PipelineStateCache::SetPrimitiveTopology( e->GetContext().Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP );
    e->UpdateRenderStates();

    Microsoft::WRL::ComPtr<ID3D11BlendState> previousBlendState;
    FLOAT previousBlendFactor[4] = {};
    UINT previousSampleMask = 0xffffffff;
    e->GetContext()->OMGetBlendState( previousBlendState.GetAddressOf(), previousBlendFactor, &previousSampleMask );
    if ( ID3D11BlendState* rainBlendState = GetRainReactiveBlendState() ) {
        const FLOAT blendFactor[4] = {};
        e->GetContext()->OMSetBlendState( rainBlendState, blendFactor, 0xffffffff );
    }

    e->GetContext()->GSSetShader( nullptr, 0, 0 );
    e->SetActiveVertexShader( VShaderID::VS_ParticlePointShaded );
    particleVS->Apply();

    ParticlePointShadingConstantBuffer scb = {};
    scb.View = GetRainShadowmapCameraRepl().ViewReplacement;
    scb.Projection = GetRainShadowmapCameraRepl().ProjectionReplacement;
    particleVS->GetBuffer( "ParticlePointShadingConstantBuffer" ).Update( &scb ).Bind();

    RainShadowmap->BindToVertexShader( e->GetContext().Get(), 0 );
    if ( !FeatureLevel10Compatibility && RainBufferStatic && RainBufferStatic->GetShaderResourceView() ) {
        e->GetContext()->VSSetShaderResources( 1, 1, RainBufferStatic->GetShaderResourceView().GetAddressOf() );
    }
    e->GetContext()->VSSetSamplers( 2, 1, m_RainDropShadowSamplerState.GetAddressOf() );
    e->SetupVS_ExConstantBuffer();

    UINT stride = sizeof( RainParticleDynamic );
    UINT offset = 0;
    e->GetContext()->IASetVertexBuffers( 0, 1, RainBufferDrawFrom->GetVertexBuffer().GetAddressOf(), &stride, &offset );

    if ( !e || !e->GetContext() ) {
        return XR_FAILED;
    }
    if ( ID3D11SamplerState* defaultSampler = e->GetDefaultSamplerState() ) {
        e->GetContext()->PSSetSamplers( 0, 1, &defaultSampler );
    }

    auto drawLayer = [&]( bool isSnowLayer, float layerWeight, const std::shared_ptr<D3D11PShader>& ps ) {
        e->SetActivePixelShader( isSnowLayer ? PShaderID::PS_Rain_Snow : PShaderID::PS_Rain );
        ps->Apply();

        ParticleGSInfoConstantBuffer gcb = {};
        gcb.CameraPosition = Engine::GAPI->GetCameraPosition();
        gcb.PGS_RainFxWeight = layerWeight;
        gcb.PGS_RainHeight = state.RendererSettings.RainHeightRange;
        gcb.PGS_Pad = isSnowLayer ? (1.0f + std::clamp( snowAccumulation, 0.0f, 1.0f )) : 0.0f;
        gcb.PGS_RainScale = ComputeRainParticleScale( isSnowLayer, pad1, state );
        particleVS->GetBuffer( "ParticleGSInfo" ).Update( &gcb ).Bind();

        e->GetContext()->PSSetShaderResources( 0, 1, isSnowLayer
            ? SnowTextureArraySRV.GetAddressOf()
            : RainTextureArraySRV.GetAddressOf() );
        e->GetContext()->DrawInstanced( 4, numParticles, 0, 0 );
    };

    if ( drawRainLayer ) {
        drawLayer( false, rainWeight, rainPS );
    }
    if ( drawSnowLayer ) {
        drawLayer( true, snowWeight, snowPS );
    }

    D3D11PipelineStateCache::SetPrimitiveTopology( e->GetContext().Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
    e->GetContext()->OMSetBlendState( previousBlendState.Get(), previousBlendFactor, previousSampleMask );
    return XR_SUCCESS;
}

namespace {
    enum class ERainBufferMode : uint8_t {
        None = 0,
        StreamOut,
        Compute
    };
    ERainBufferMode g_LastRainBufferMode = ERainBufferMode::None;
}

/** Draws GPU-based rain. */
XRESULT D3D11Effect::DrawRain( bool outputResolution, bool useRainExclusionMask ) {
    D3D11GraphicsEngineBase* e = reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine);
    GothicRendererState& state = Engine::GAPI->GetRendererState();

    // Get shaders
    auto streamOutGS = e->GetShaderManager().GetGShader( GShaderID::GS_ParticleStreamOut );
    auto particleAdvanceVS = e->GetShaderManager().GetVShader( VShaderID::VS_AdvanceRain );
    if ( !streamOutGS || !streamOutGS->GetShader().Get()
        || !particleAdvanceVS || !particleAdvanceVS->GetShader().Get() ) {
        return XR_FAILED;
    }

    const float rainWeight = Engine::GAPI->GetLiquidRainFXWeight();
    const float snowWeight = Engine::GAPI->GetSnowFXWeight();
    const float snowBlend = Engine::GAPI->GetSnowWeatherBlend();
    const float snowAccum = Engine::GAPI->GetSnowAccumulation();
    // Allow snowflakes to alight and melt gently whenever snow is actively falling
    const bool snowLandingActive = (snowWeight > 0.01f) || (snowBlend > 0.25f);

    // Particle count setup
    UINT numParticles = state.RendererSettings.RainNumParticles;

    static float lastRadius = state.RendererSettings.RainRadiusRange;
    static float lastHeight = state.RendererSettings.RainHeightRange;
    static UINT lastNumParticles = numParticles;
    static bool firstFrame = true;

    // Create resources if not already done or when switching from compute rain buffers
    if ( !RainBufferDrawFrom || !RainBufferInitial || !RainBufferStreamTo
        || g_LastRainBufferMode != ERainBufferMode::StreamOut
        || lastHeight != state.RendererSettings.RainHeightRange
        || lastRadius != state.RendererSettings.RainRadiusRange
        || lastNumParticles != numParticles ) {
        delete RainBufferStatic; RainBufferStatic = nullptr;
        delete RainBufferDrawFrom; RainBufferDrawFrom = nullptr;
        delete RainBufferStreamTo; RainBufferStreamTo = nullptr;
        delete RainBufferInitial; RainBufferInitial = nullptr;

        e->CreateVertexBuffer( &RainBufferStatic );
        e->CreateVertexBuffer( &RainBufferDrawFrom );
        e->CreateVertexBuffer( &RainBufferStreamTo );
        e->CreateVertexBuffer( &RainBufferInitial );

        // Fill the vectors with random raindrop data
        std::vector<RainParticleDynamic> dynamicParticles( numParticles );
        std::vector<RainParticleStatic> staticParticles( numParticles );
        FillRandomRaindropData( dynamicParticles, staticParticles );

        // FL10 vertex shaders synthesize static rain attributes per instanceID to avoid StructuredBuffer on vs_4_0.
        if ( !FeatureLevel10Compatibility ) {
            RainBufferStatic->Init( &staticParticles[0], staticParticles.size() * sizeof( RainParticleStatic ), D3D11VertexBuffer::B_SHADER_RESOURCE, D3D11VertexBuffer::U_IMMUTABLE, D3D11VertexBuffer::CA_NONE, "D3D11Effect::DrawRain::RainBufferStatic", sizeof( RainParticleStatic ) );
        }

        // Create mutable vertexbuffers (position + velocity only)
        RainBufferInitial->Init( &dynamicParticles[0], dynamicParticles.size() * sizeof( RainParticleDynamic ), (D3D11VertexBuffer::EBindFlags)(D3D11VertexBuffer::B_VERTEXBUFFER), D3D11VertexBuffer::U_DEFAULT, D3D11VertexBuffer::CA_NONE, "D3D11Effect::DrawRain::RainBufferInitial" );
        RainBufferDrawFrom->Init( &dynamicParticles[0], dynamicParticles.size() * sizeof( RainParticleDynamic ), (D3D11VertexBuffer::EBindFlags)(D3D11VertexBuffer::B_VERTEXBUFFER | D3D11VertexBuffer::B_STREAM_OUT), D3D11VertexBuffer::U_DEFAULT, D3D11VertexBuffer::CA_NONE, "D3D11Effect::DrawRain::RainBufferDrawFrom" );
        RainBufferStreamTo->Init( &dynamicParticles[0], dynamicParticles.size() * sizeof( RainParticleDynamic ), (D3D11VertexBuffer::EBindFlags)(D3D11VertexBuffer::B_VERTEXBUFFER | D3D11VertexBuffer::B_STREAM_OUT), D3D11VertexBuffer::U_DEFAULT, D3D11VertexBuffer::CA_NONE, "D3D11Effect::DrawRain::RainBufferStreamTo" );

        firstFrame = true;
        g_LastRainBufferMode = ERainBufferMode::StreamOut;

        LoadRainResources();
    }

    lastHeight = state.RendererSettings.RainHeightRange;
    lastRadius = state.RendererSettings.RainRadiusRange;
    lastNumParticles = numParticles;

    AdvanceRainConstantBuffer acb = BuildAdvanceRainConstantBuffer(
        outputResolution, useRainExclusionMask, snowLandingActive, snowBlend,
        state.RendererSettings.RainMoveParticles ? 1 : 0 );
    auto advRainBuf = particleAdvanceVS->GetBuffer( "AdvanceRainConstantBuffer" );
    if ( !advRainBuf.GetRawBuffer() ) {
        return XR_FAILED;
    }
    advRainBuf.Update( &acb ).BindToPixelShader( 1 );

    if ( firstFrame || (state.RendererSettings.RainMoveParticles && !Engine::GAPI->IsGamePaused()) ) {
        D3D11VertexBuffer* b = firstFrame ? RainBufferInitial : RainBufferDrawFrom;
        firstFrame = false;

        UINT stride = sizeof( RainParticleDynamic );
        UINT offset = 0;

        e->GetContext()->IASetVertexBuffers( 0, 1, b->GetVertexBuffer().GetAddressOf(), &stride, &offset );
        if ( !FeatureLevel10Compatibility && RainBufferStatic && RainBufferStatic->GetShaderResourceView() ) {
            e->GetContext()->VSSetShaderResources( 1, 1, RainBufferStatic->GetShaderResourceView().GetAddressOf() );
        }
        RainShadowmap->BindToVertexShader( e->GetContext().Get(), 0 );
        e->GetContext()->VSSetSamplers( 1, 1, m_RainSurfaceDepthSamplerState.GetAddressOf() );

        ParticlePointShadingConstantBuffer scb = {};
        scb.View = GetRainShadowmapCameraRepl().ViewReplacement;
        scb.Projection = GetRainShadowmapCameraRepl().ProjectionReplacement;
        auto advShadingBuf = particleAdvanceVS->GetBuffer( "ParticlePointShadingConstantBuffer" );
        if ( advShadingBuf.GetRawBuffer() ) {
            advShadingBuf.Update( &scb ).Bind();
        }
        advRainBuf.Bind();

        e->GetContext()->SOSetTargets( 1, RainBufferStreamTo->GetVertexBuffer().GetAddressOf(), &offset );

        D3D11PipelineStateCache::SetPixelShader( e->GetContext().Get(), nullptr );
        particleAdvanceVS->Apply();
        streamOutGS->Apply();

        D3D11PipelineStateCache::SetPrimitiveTopology( e->GetContext().Get(), D3D11_PRIMITIVE_TOPOLOGY_POINTLIST );
        e->SetDefaultStates();
        e->UpdateRenderStates();

        e->GetContext()->DrawInstanced( 1, numParticles, 0, 0 );

        Microsoft::WRL::ComPtr<ID3D11Buffer> bobjStream;
        e->GetContext()->SOSetTargets( 1, bobjStream.ReleaseAndGetAddressOf(), 0 );
        std::swap( RainBufferDrawFrom, RainBufferStreamTo );
    }

    return RenderPrecipitationLayers( e, numParticles, acb.AR_Pad1, rainWeight, snowWeight, snowAccum );
}

XRESULT D3D11Effect::DrawRain_CS( bool outputResolution, bool useRainExclusionMask ) {
    D3D11GraphicsEngineBase* e = reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine);
    GothicRendererState& state = Engine::GAPI->GetRendererState();

    // Get compute shader
    auto advanceRainCS = e->GetShaderManager().GetCShader( CShaderID::CS_AdvanceRain );
    if ( !advanceRainCS || !advanceRainCS->GetShader().Get() ) {
        return XR_FAILED;
    }

    const float rainWeight = Engine::GAPI->GetLiquidRainFXWeight();
    const float snowWeight = Engine::GAPI->GetSnowFXWeight();
    const float snowBlend = Engine::GAPI->GetSnowWeatherBlend();
    const float snowAccum = Engine::GAPI->GetSnowAccumulation();
    // Allow snowflakes to alight and melt gently whenever snow is actively falling
    const bool snowLandingActive = (snowWeight > 0.01f) || (snowBlend > 0.25f);

    UINT numParticles = state.RendererSettings.RainNumParticles;

    static float lastRadius = state.RendererSettings.RainRadiusRange;
    static float lastHeight = state.RendererSettings.RainHeightRange;
    static UINT lastNumParticles = numParticles;

    if ( !RainBufferDrawFrom || !RainBufferStatic
        || g_LastRainBufferMode != ERainBufferMode::Compute
        || lastHeight != state.RendererSettings.RainHeightRange
        || lastRadius != state.RendererSettings.RainRadiusRange
        || (lastNumParticles + 127) / 128 != (numParticles + 127) / 128 ) {
        delete RainBufferStatic; RainBufferStatic = nullptr;
        delete RainBufferDrawFrom; RainBufferDrawFrom = nullptr;
        delete RainBufferStreamTo; RainBufferStreamTo = nullptr;
        delete RainBufferInitial; RainBufferInitial = nullptr;

        e->CreateVertexBuffer( &RainBufferStatic );
        e->CreateVertexBuffer( &RainBufferDrawFrom );

        UINT alignedCount = ((numParticles + 127) / 128) * 128;

        std::vector<RainParticleDynamic> dynamicParticles( alignedCount );
        std::vector<RainParticleStatic> staticParticles( alignedCount );
        FillRandomRaindropData( dynamicParticles, staticParticles );

        RainBufferStatic->Init( &staticParticles[0], staticParticles.size() * sizeof( RainParticleStatic ), D3D11VertexBuffer::B_SHADER_RESOURCE, D3D11VertexBuffer::U_DEFAULT, D3D11VertexBuffer::CA_NONE, "D3D11Effect::DrawRain_CS::RainBufferStatic", sizeof( RainParticleStatic ) );
        RainBufferDrawFrom->Init( &dynamicParticles[0], dynamicParticles.size() * sizeof( RainParticleDynamic ), (D3D11VertexBuffer::EBindFlags)(D3D11VertexBuffer::B_VERTEXBUFFER | D3D11VertexBuffer::B_UNORDERED_ACCESS), D3D11VertexBuffer::U_DEFAULT, D3D11VertexBuffer::CA_NONE, "D3D11Effect::DrawRain_CS::RainBufferDrawFrom", sizeof( float ) );

        g_LastRainBufferMode = ERainBufferMode::Compute;
        LoadRainResources();
    }

    lastHeight = state.RendererSettings.RainHeightRange;
    lastRadius = state.RendererSettings.RainRadiusRange;
    lastNumParticles = numParticles;

    AdvanceRainConstantBuffer acb = BuildAdvanceRainConstantBuffer(
        outputResolution, useRainExclusionMask, snowLandingActive, snowBlend,
        static_cast<int>(numParticles) );
    auto advRainCB = advanceRainCS->GetBuffer( "AdvanceRainConstantBuffer" );
    if ( !advRainCB.GetRawBuffer() ) {
        return XR_FAILED;
    }
    advRainCB.Update( &acb ).BindToPixelShader( 1 );

    if ( state.RendererSettings.RainMoveParticles && !Engine::GAPI->IsGamePaused() ) {
        advanceRainCS->Apply();
        advRainCB.Bind();

        ParticlePointShadingConstantBuffer scb = {};
        scb.View = GetRainShadowmapCameraRepl().ViewReplacement;
        scb.Projection = GetRainShadowmapCameraRepl().ProjectionReplacement;
        auto advShadingCB = advanceRainCS->GetBuffer( "ParticlePointShadingConstantBuffer" );
        if ( advShadingCB.GetRawBuffer() ) {
            advShadingCB.Update( &scb ).Bind();
        }

        ID3D11ShaderResourceView* csSRVs[2] = {
            RainBufferStatic ? RainBufferStatic->GetShaderResourceView().Get() : nullptr,
            RainShadowmap ? RainShadowmap->GetShaderResView().Get() : nullptr
        };
        e->GetContext()->CSSetShaderResources( 0, 2, csSRVs );
        e->GetContext()->CSSetSamplers( 1, 1, m_RainSurfaceDepthSamplerState.GetAddressOf() );
        e->GetContext()->CSSetUnorderedAccessViews( 0, 1, RainBufferDrawFrom->GetUnorderedAccessView().GetAddressOf(), nullptr );
        e->GetContext()->Dispatch( (numParticles + 127) / 128, 1, 1 );

        ID3D11Buffer* emptyBufs[2] = { nullptr, nullptr };
        ID3D11UnorderedAccessView* emptyUAV = nullptr;
        ID3D11ShaderResourceView* emptySRVs[2] = { nullptr, nullptr };
        ID3D11SamplerState* emptySampler = nullptr;
        e->GetContext()->CSSetConstantBuffers( 0, 2, emptyBufs );
        e->GetContext()->CSSetShaderResources( 0, 2, emptySRVs );
        e->GetContext()->CSSetSamplers( 1, 1, &emptySampler );
        e->GetContext()->CSSetUnorderedAccessViews( 0, 1, &emptyUAV, nullptr );
        e->GetContext()->CSSetShader( nullptr, nullptr, 0 );
    }

    return RenderPrecipitationLayers( e, numParticles, acb.AR_Pad1, rainWeight, snowWeight, snowAccum );
}

XRESULT D3D11Effect::LoadRainResources()
{
    D3D11GraphicsEngineBase* e = reinterpret_cast<D3D11GraphicsEngineBase*>(Engine::GraphicsEngine);

    std::string path;
    path.resize( MAX_PATH );
    path.resize(GetModuleFileNameA( nullptr, path.data(), path.size()-1 ));

    std::filesystem::path basePath = std::filesystem::path( path ).parent_path() / "Remaster" / "Textures";

    if ( !RainTextureArray.Get() ) {
        HRESULT hr = S_OK;
        // Load textures...
        LogInfo() << "Loading rain-drop textures";
        ZoneScopedN( "LoadRainTextures" );
        LE( LoadTextureArray( e->GetDevice().Get(), e->GetContext().Get(), "\\_work\\Data\\Textures\\Remaster\\Raindrops\\cv0_vPositive_", 370, &RainTextureArray, &RainTextureArraySRV ) );
        if (!SUCCEEDED(hr)) {
            // try old file paths
            LE( LoadTextureArray( e->GetDevice().Get(), e->GetContext().Get(), (basePath / "Raindrops"/"cv0_vPositive_").string().c_str(), 370, &RainTextureArray, &RainTextureArraySRV ) );
        }
    }

    if ( !SnowTextureArray.Get() ) {
        HRESULT hr = S_OK;
        // Load textures...
        LogInfo() << "Loading snow flake textures";
        ZoneScopedN( "LoadSnowTextures" );
        LE( LoadTextureArray( e->GetDevice().Get(), e->GetContext().Get(), "\\_work\\Data\\Textures\\Remaster\\Snowflakes\\Snow_", 256, &SnowTextureArray, &SnowTextureArraySRV ) );
        if (!SUCCEEDED(hr)) {
            LE( LoadTextureArray( e->GetDevice().Get(), e->GetContext().Get(), (basePath / "Snowflakes"/"Snow_").string().c_str(), 256, &SnowTextureArray, &SnowTextureArraySRV ) );
        }
    }

    if ( !RainShadowmap.get() ) {
        const int s = 2048;
        RainShadowmap = std::make_unique<RenderToDepthStencilBuffer>( e->GetDevice().Get(), s, s, DXGI_FORMAT_R16_TYPELESS, nullptr, DXGI_FORMAT_D16_UNORM, DXGI_FORMAT_R16_UNORM );
        SetDebugName( RainShadowmap->GetDepthStencilView().Get(), "RainShadowmap->DepthStencilView" );
        SetDebugName( RainShadowmap->GetShaderResView().Get(), "RainShadowmap->ShaderResView" );
        SetDebugName( RainShadowmap->GetTexture().Get(), "RainShadowmap->Texture" );
    }

    if ( !m_RainDropShadowSamplerState ) {
        // same as in D3D11ShadowMap.cpp
        D3D11_SAMPLER_DESC samplerDesc = {};
        samplerDesc.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_MIP_LINEAR;
        samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
        samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
        samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        samplerDesc.MipLODBias = 0;
        samplerDesc.MaxAnisotropy = 1;
        samplerDesc.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
        samplerDesc.MinLOD = -FLT_MAX;
        samplerDesc.MaxLOD = FLT_MAX;

        HRESULT hr;
        LE( e->GetDevice()->CreateSamplerState(&samplerDesc, m_RainDropShadowSamplerState.GetAddressOf()));
        SetDebugName( m_RainDropShadowSamplerState.Get(), "RainDropSamplerState" );
    }

    EnsureRainSurfaceDepthSampler( e->GetDevice().Get() );

    return XR_SUCCESS;
}

bool D3D11Effect::EnsureRainSurfaceDepthSampler( ID3D11Device1* device ) {
    if ( m_RainSurfaceDepthSamplerState ) {
        return true;
    }
    if ( !device ) {
        return false;
    }
    D3D11_SAMPLER_DESC depthSamplerDesc = {};
    depthSamplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    depthSamplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    depthSamplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    depthSamplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    depthSamplerDesc.MaxAnisotropy = 1;
    depthSamplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    depthSamplerDesc.MinLOD = -FLT_MAX;
    depthSamplerDesc.MaxLOD = FLT_MAX;

    if ( FAILED( device->CreateSamplerState( &depthSamplerDesc, m_RainSurfaceDepthSamplerState.GetAddressOf() ) ) ) {
        return false;
    }
    SetDebugName( m_RainSurfaceDepthSamplerState.Get(), "RainSurfaceDepthSamplerState" );
    return true;
}

void D3D11Effect::InvalidateActorExposure( const zCVob* vob ) {
    if ( !vob ) {
        for ( int i = 0; i < 2; ++i ) {
            m_ActorExposureVobs[i].clear();
            m_ActorExposurePending[i] = false;
        }
        return;
    }
    for ( int i = 0; i < 2; ++i ) {
        for ( zCVob*& entry : m_ActorExposureVobs[i] ) {
            if ( entry == vob ) {
                entry = nullptr;
            }
        }
    }
}

/** Renders the rain-shadowmap */
XRESULT D3D11Effect::DrawRainShadowmap() {
    D3D11GraphicsEngine* e = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine); // TODO: This has to be a cast to D3D11GraphicsEngineBase!
    if ( !RainShadowmap ) {
        const int s = 2048;
        RainShadowmap = std::make_unique<RenderToDepthStencilBuffer>( e->GetDevice().Get(), s, s,
            DXGI_FORMAT_R16_TYPELESS, nullptr, DXGI_FORMAT_D16_UNORM, DXGI_FORMAT_R16_UNORM );
        SetDebugName( RainShadowmap->GetDepthStencilView().Get(), "RainShadowmap->DepthStencilView" );
        SetDebugName( RainShadowmap->GetShaderResView().Get(), "RainShadowmap->ShaderResView" );
        SetDebugName( RainShadowmap->GetTexture().Get(), "RainShadowmap->Texture" );
    }

    if ( !RainShadowmap ) {
        return XR_SUCCESS;
    }

    CameraReplacement& cr = RainShadowmapCameraRepl;

    // Get the section we are currently in
    XMVECTOR p = Engine::GAPI->GetCameraPositionXM();
    XMVECTOR rainVelocity = XMLoadFloat3( &Engine::GAPI->GetRendererState().RendererSettings.RainGlobalVelocity );
    if ( XMVectorGetX( XMVector3LengthSq( rainVelocity ) ) < 0.0001f ) {
        rainVelocity = XMVectorSet( 0, -1, 0, 0 );
    }
    XMVECTOR dir = XMVector3Normalize( rainVelocity * -1.0f );

    // Set the camera height well above high cliffs and rooftops in this section
    p += dir * 10000.0f;

    XMVECTOR lookAt = p - dir;

    XMVECTOR forward = XMVector3Normalize( lookAt - p );
    XMVECTOR up = XMVectorSet( 0, 1, 0, 0 );
    if ( fabsf( XMVectorGetX( XMVector3Dot( forward, up ) ) ) > 0.95f ) {
        up = XMVectorSet( 0, 0, 1, 0 );
    }

    // Create shadowmap view-matrix
    XMMATRIX crViewReplacement = XMMatrixLookAtLH( p, lookAt, up );

    const auto size = RainShadowmap->GetSizeX();
    const auto legacySingleShadowMapScaleFactor = Toolbox::GetRecommendedWorldShadowRangeScaleForSize( size );

    XMMATRIX crProjectionReplacement = XMMatrixOrthographicLH(
        size * legacySingleShadowMapScaleFactor,
        size * legacySingleShadowMapScaleFactor,
        1,
        25000.0f
    );

    XMStoreFloat4x4( &cr.ViewReplacement, XMMatrixTranspose( crViewReplacement ) );
    XMStoreFloat4x4( &cr.ProjectionReplacement, XMMatrixTranspose( crProjectionReplacement ) );
    XMStoreFloat3( &cr.PositionReplacement, p );
    XMStoreFloat3( &cr.LookAtReplacement, lookAt );

    cr.frustum.BuildOrthographic( crViewReplacement,
        size * legacySingleShadowMapScaleFactor,
        size * legacySingleShadowMapScaleFactor,
        1.0f,
        25000.f );

    if ( !cr.frustum.IsValid() ) {
        // Keep rain occlusion alive even if a custom rain direction produced a degenerate camera basis.
        XMVECTOR fallbackUp = XMVectorSet( 1, 0, 0, 0 );
        crViewReplacement = XMMatrixLookAtLH( p, lookAt, fallbackUp );
        XMStoreFloat4x4( &cr.ViewReplacement, XMMatrixTranspose( crViewReplacement ) );
        cr.frustum.BuildOrthographic( crViewReplacement,
            size * legacySingleShadowMapScaleFactor,
            size * legacySingleShadowMapScaleFactor,
            1.0f,
            25000.f );
    }

    if ( !cr.frustum.IsValid() ) {
        return XR_SUCCESS;
    }

    // Replace gothics camera
    Engine::GAPI->SetCameraReplacementPtr( &cr );

    // Use a valid, deliberately high alpha threshold for rain occlusion.
    // Thin vegetation texels remain rain-permeable instead of being submitted
    // as fully opaque rain blockers.
    float oldAlphaRef = Engine::GAPI->GetRendererState().GraphicsState.FF_AlphaRef;
    Engine::GAPI->GetRendererState().GraphicsState.FF_AlphaRef = 0.75f;

    // Bind the FF-Info to the first PS slot
    auto PS_Diffuse = e->GetShaderManager().GetPShader( PShaderID::PS_Diffuse );
    if ( PS_Diffuse ) {
        PS_Diffuse->GetBuffer( "FFPipelineConstantBuffer" ).Update( &Engine::GAPI->GetRendererState().GraphicsState ).Bind();
    }

    // Disable stuff like NPCs and usable things as they don't need to cast rain-shadows
    bool oldDrawSkel = Engine::GAPI->GetRendererState().RendererSettings.DrawSkeletalMeshes;
    Engine::GAPI->GetRendererState().RendererSettings.DrawSkeletalMeshes = false;

    // Draw rain-shadowmap

    // Save old rendertargets
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> oldRTV;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> oldDSV;
    e->GetContext()->OMGetRenderTargets( 1, oldRTV.GetAddressOf(), oldDSV.GetAddressOf() );

    // Render front and back faces (dontCull = true) AND water surfaces (includeWater = true)
    // so roofs, awnings, overhangs, and water bodies block precipitation and underwater snow.
    e->RenderShadowmaps( p, RainShadowmap.get(), false, true, nullptr, nullptr, true );

    // Restore old settings
    e->GetContext()->OMSetRenderTargets( 1, oldRTV.GetAddressOf(), oldDSV.Get() );
    Engine::GAPI->GetRendererState().RendererSettings.DrawSkeletalMeshes = oldDrawSkel;
    Engine::GAPI->GetRendererState().GraphicsState.FF_AlphaRef = oldAlphaRef;
    if ( PS_Diffuse ) {
        PS_Diffuse->GetBuffer( "FFPipelineConstantBuffer" ).Update( &Engine::GAPI->GetRendererState().GraphicsState ).Bind();
    }

    e->SetDefaultStates();

    // Restore gothics camera
    Engine::GAPI->SetCameraReplacementPtr( nullptr );

    return XR_SUCCESS;
}

XRESULT D3D11Effect::DrawRainShadowmapFar() {
    D3D11GraphicsEngine* e = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    if ( !RainShadowmapFar ) {
        const int s = 1024;
        RainShadowmapFar = std::make_unique<RenderToDepthStencilBuffer>( e->GetDevice().Get(), s, s,
            DXGI_FORMAT_R16_TYPELESS, nullptr, DXGI_FORMAT_D16_UNORM, DXGI_FORMAT_R16_UNORM );
        SetDebugName( RainShadowmapFar->GetDepthStencilView().Get(), "RainShadowmapFar->DepthStencilView" );
        SetDebugName( RainShadowmapFar->GetShaderResView().Get(), "RainShadowmapFar->ShaderResView" );
        SetDebugName( RainShadowmapFar->GetTexture().Get(), "RainShadowmapFar->Texture" );
    }

    if ( !RainShadowmapFar ) {
        return XR_SUCCESS;
    }

    CameraReplacement& cr = RainShadowmapFarCameraRepl;

    XMVECTOR p = Engine::GAPI->GetCameraPositionXM();
    XMVECTOR rainVelocity = XMLoadFloat3( &Engine::GAPI->GetRendererState().RendererSettings.RainGlobalVelocity );
    if ( XMVectorGetX( XMVector3LengthSq( rainVelocity ) ) < 0.0001f ) {
        rainVelocity = XMVectorSet( 0, -1, 0, 0 );
    }
    XMVECTOR dir = XMVector3Normalize( rainVelocity * -1.0f );

    p += dir * 10000.0f;
    XMVECTOR lookAt = p - dir;

    XMVECTOR forward = XMVector3Normalize( lookAt - p );
    XMVECTOR up = XMVectorSet( 0, 1, 0, 0 );
    if ( fabsf( XMVectorGetX( XMVector3Dot( forward, up ) ) ) > 0.95f ) {
        up = XMVectorSet( 0, 0, 1, 0 );
    }

    XMMATRIX crViewReplacement = XMMatrixLookAtLH( p, lookAt, up );

    constexpr float farRangeWorld = 51200.0f;
    XMMATRIX crProjectionReplacement = XMMatrixOrthographicLH(
        farRangeWorld,
        farRangeWorld,
        1.0f,
        25000.0f
    );

    XMStoreFloat4x4( &cr.ViewReplacement, XMMatrixTranspose( crViewReplacement ) );
    XMStoreFloat4x4( &cr.ProjectionReplacement, XMMatrixTranspose( crProjectionReplacement ) );
    XMStoreFloat3( &cr.PositionReplacement, p );
    XMStoreFloat3( &cr.LookAtReplacement, lookAt );

    cr.frustum.BuildOrthographic( crViewReplacement, farRangeWorld, farRangeWorld, 1.0f, 25000.0f );

    if ( !cr.frustum.IsValid() ) {
        XMVECTOR fallbackUp = XMVectorSet( 1, 0, 0, 0 );
        crViewReplacement = XMMatrixLookAtLH( p, lookAt, fallbackUp );
        XMStoreFloat4x4( &cr.ViewReplacement, XMMatrixTranspose( crViewReplacement ) );
        cr.frustum.BuildOrthographic( crViewReplacement, farRangeWorld, farRangeWorld, 1.0f, 25000.0f );
    }

    if ( !cr.frustum.IsValid() ) {
        return XR_SUCCESS;
    }

    Engine::GAPI->SetCameraReplacementPtr( &cr );

    float oldAlphaRef = Engine::GAPI->GetRendererState().GraphicsState.FF_AlphaRef;
    Engine::GAPI->GetRendererState().GraphicsState.FF_AlphaRef = 0.75f;

    auto PS_Diffuse = e->GetShaderManager().GetPShader( PShaderID::PS_Diffuse );
    if ( PS_Diffuse ) {
        PS_Diffuse->GetBuffer( "FFPipelineConstantBuffer" ).Update( &Engine::GAPI->GetRendererState().GraphicsState ).Bind();
    }

    bool oldDrawSkel = Engine::GAPI->GetRendererState().RendererSettings.DrawSkeletalMeshes;
    Engine::GAPI->GetRendererState().RendererSettings.DrawSkeletalMeshes = false;

    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> oldRTV;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> oldDSV;
    e->GetContext()->OMGetRenderTargets( 1, oldRTV.GetAddressOf(), oldDSV.GetAddressOf() );

    e->RenderShadowmaps( p, RainShadowmapFar.get(), false, true, nullptr, nullptr, true );

    e->GetContext()->OMSetRenderTargets( 1, oldRTV.GetAddressOf(), oldDSV.Get() );
    Engine::GAPI->GetRendererState().RendererSettings.DrawSkeletalMeshes = oldDrawSkel;
    Engine::GAPI->GetRendererState().GraphicsState.FF_AlphaRef = oldAlphaRef;
    if ( PS_Diffuse ) {
        PS_Diffuse->GetBuffer( "FFPipelineConstantBuffer" ).Update( &Engine::GAPI->GetRendererState().GraphicsState ).Bind();
    }

    e->SetDefaultStates();
    Engine::GAPI->SetCameraReplacementPtr( nullptr );

    return XR_SUCCESS;
}

void D3D11Effect::UpdateActorRainExposure( D3D11GraphicsEngineBase* engine ) {
    if ( !engine || !engine->GetDevice() || !engine->GetContext() || !RainShadowmap
        || FeatureLevel10Compatibility || !Engine::GAPI ) {
        return;
    }

    const bool allowNpcSnow = Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveSnowAccumulation();
    const bool needSnowProbes = allowNpcSnow && Engine::GAPI->GetSnowFXWeight() > 0.02f;
    if ( !needSnowProbes
        && Engine::GAPI->GetLiquidRainFXWeight() <= 0.02f
        && !Engine::GAPI->HasActiveActorWeather() ) {
        InvalidateActorExposure( nullptr );
        return;
    }

    if ( !EnsureRainSurfaceDepthSampler( engine->GetDevice().Get() ) ) {
        return;
    }

    auto actorExposureCS = engine->GetShaderManager().GetCShader( CShaderID::CS_ActorRainExposure );
    if ( !actorExposureCS || !actorExposureCS->GetShader() ) {
        return;
    }

    constexpr UINT kMaxProbes = 64;
    if ( !m_ActorExposureCB || !m_ActorExposureUAVBuf || !m_ActorExposureUAV
        || !m_ActorExposureStaging[0] || !m_ActorExposureStaging[1] ) {
        auto resetActorResources = [&]() {
            m_ActorExposureCB.Reset();
            m_ActorExposureUAVBuf.Reset();
            m_ActorExposureUAV.Reset();
            m_ActorExposureStaging[0].Reset();
            m_ActorExposureStaging[1].Reset();
        };
        resetActorResources();

        struct ActorRainExposureCBData {
            XMFLOAT4X4 AE_RainViewProj;
            UINT AE_ActorCount;
            float AE_Pad[3];
            XMFLOAT4 AE_Actors[kMaxProbes];
        };
        D3D11_BUFFER_DESC cbDesc = {};
        cbDesc.ByteWidth = sizeof( ActorRainExposureCBData );
        cbDesc.Usage = D3D11_USAGE_DYNAMIC;
        cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if ( FAILED( engine->GetDevice()->CreateBuffer( &cbDesc, nullptr, m_ActorExposureCB.GetAddressOf() ) ) ) {
            resetActorResources();
            return;
        }

        D3D11_BUFFER_DESC uavBufDesc = {};
        uavBufDesc.ByteWidth = kMaxProbes * sizeof( float );
        uavBufDesc.Usage = D3D11_USAGE_DEFAULT;
        uavBufDesc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        uavBufDesc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        uavBufDesc.StructureByteStride = sizeof( float );
        if ( FAILED( engine->GetDevice()->CreateBuffer( &uavBufDesc, nullptr, m_ActorExposureUAVBuf.GetAddressOf() ) ) ) {
            resetActorResources();
            return;
        }

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
        uavDesc.Format = DXGI_FORMAT_UNKNOWN;
        uavDesc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
        uavDesc.Buffer.FirstElement = 0;
        uavDesc.Buffer.NumElements = kMaxProbes;
        if ( FAILED( engine->GetDevice()->CreateUnorderedAccessView( m_ActorExposureUAVBuf.Get(), &uavDesc, m_ActorExposureUAV.GetAddressOf() ) ) ) {
            resetActorResources();
            return;
        }

        D3D11_BUFFER_DESC stgDesc = {};
        stgDesc.ByteWidth = kMaxProbes * sizeof( float );
        stgDesc.Usage = D3D11_USAGE_STAGING;
        stgDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        for ( int i = 0; i < 2; ++i ) {
            if ( FAILED( engine->GetDevice()->CreateBuffer( &stgDesc, nullptr, m_ActorExposureStaging[i].GetAddressOf() ) ) ) {
                resetActorResources();
                return;
            }
        }
    }

    auto& context = engine->GetContext();
    // Drain whichever pending staging slot has completed (prevents ping-pong deadlock after STILL_DRAWING).
    for ( UINT s = 0; s < 2; ++s ) {
        const UINT slot = (m_ActorExposureParity + 1u + s) & 1u;
        if ( m_ActorExposurePending[slot] && m_ActorExposureStaging[slot] ) {
            D3D11_MAPPED_SUBRESOURCE readMapped = {};
            const HRESULT mapHr = context->Map( m_ActorExposureStaging[slot].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &readMapped );
            if ( SUCCEEDED( mapHr ) && readMapped.pData ) {
                if ( !m_ActorExposureVobs[slot].empty() ) {
                    const float* results = reinterpret_cast<const float*>(readMapped.pData);
                    Engine::GAPI->SubmitActorExposureResults(
                        m_ActorExposureVobs[slot].data(),
                        results,
                        m_ActorExposureVobs[slot].size() );
                }
                context->Unmap( m_ActorExposureStaging[slot].Get(), 0 );
                m_ActorExposurePending[slot] = false;
                m_ActorExposureVobs[slot].clear();
            }
        }
    }

    const UINT writeSlot = m_ActorExposureParity & 1u;
    if ( m_ActorExposurePending[writeSlot] ) {
        return;
    }

    static thread_local std::vector<XMFLOAT4> probePositions;
    probePositions.clear();
    Engine::GAPI->CollectActorWeatherProbes( m_ActorExposureVobs[writeSlot], probePositions, kMaxProbes );
    if ( probePositions.empty() ) {
        m_ActorExposureParity ^= 1u;
        return;
    }

    D3D11_MAPPED_SUBRESOURCE cbMapped = {};
    if ( SUCCEEDED( context->Map( m_ActorExposureCB.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &cbMapped ) ) ) {
        struct ActorRainExposureCBData {
            XMFLOAT4X4 AE_RainViewProj;
            UINT AE_ActorCount;
            float AE_Pad[3];
            XMFLOAT4 AE_Actors[kMaxProbes];
        };
        auto* cbData = reinterpret_cast<ActorRainExposureCBData*>(cbMapped.pData);
        XMStoreFloat4x4( &cbData->AE_RainViewProj,
            XMLoadFloat4x4( &RainShadowmapCameraRepl.ProjectionReplacement ) * XMLoadFloat4x4( &RainShadowmapCameraRepl.ViewReplacement ) );
        cbData->AE_ActorCount = static_cast<UINT>(probePositions.size());
        cbData->AE_Pad[0] = cbData->AE_Pad[1] = cbData->AE_Pad[2] = 0.0f;
        for ( size_t i = 0; i < probePositions.size(); ++i ) {
            cbData->AE_Actors[i] = probePositions[i];
        }
        context->Unmap( m_ActorExposureCB.Get(), 0 );
    }

    ID3D11Buffer* cbs[1] = { m_ActorExposureCB.Get() };
    ID3D11ShaderResourceView* srvs[1] = { RainShadowmap->GetShaderResView().Get() };
    ID3D11UnorderedAccessView* uavs[1] = { m_ActorExposureUAV.Get() };
    ID3D11SamplerState* samplers[1] = { m_RainSurfaceDepthSamplerState.Get() };

    actorExposureCS->Apply();
    context->CSSetConstantBuffers( 0, 1, cbs );
    context->CSSetShaderResources( 0, 1, srvs );
    context->CSSetSamplers( 0, 1, samplers );
    context->CSSetUnorderedAccessViews( 0, 1, uavs, nullptr );
    context->Dispatch( 1, 1, 1 );

    ID3D11Buffer* emptyCB = nullptr;
    ID3D11ShaderResourceView* emptySRV = nullptr;
    ID3D11UnorderedAccessView* emptyUAV = nullptr;
    ID3D11SamplerState* emptySampler = nullptr;
    context->CSSetConstantBuffers( 0, 1, &emptyCB );
    context->CSSetShaderResources( 0, 1, &emptySRV );
    context->CSSetSamplers( 0, 1, &emptySampler );
    context->CSSetUnorderedAccessViews( 0, 1, &emptyUAV, nullptr );
    context->CSSetShader( nullptr, nullptr, 0 );

    context->CopyResource( m_ActorExposureStaging[writeSlot].Get(), m_ActorExposureUAVBuf.Get() );
    m_ActorExposurePending[writeSlot] = true;
    m_ActorExposureParity ^= 1u;
}

//--------------------------------------------------------------------------------------
// LoadTextureArray loads a texture array and associated view from a series
// of textures on disk.
//--------------------------------------------------------------------------------------
HRESULT LoadTextureArray( Microsoft::WRL::ComPtr<ID3D11Device1> pd3dDevice, Microsoft::WRL::ComPtr<ID3D11DeviceContext1> context, const char* sTexturePrefix, int iNumTextures, ID3D11Texture2D** ppTex2D, ID3D11ShaderResourceView** ppSRV ) {
    if ( !ppTex2D ) {
        LogError() << "invalid argument: ppTex2D. should not be null";
        return E_FAIL;
    }

    HRESULT hr = S_OK;

    // First, try to load from the single packed DDS file via VDFS
    std::string singleFilePath = "";
    if ( strstr( sTexturePrefix, "Raindrops" ) ) {
        singleFilePath = R"(\system\Remaster\Textures\raindrops.dds)";
    } else if ( strstr( sTexturePrefix, "Snowflakes" ) ) {
        singleFilePath = R"(\system\Remaster\Textures\SnowFlakes.dds)";
    }

    if ( !singleFilePath.empty() ) {
        auto file = zFILE_VDFS::Create( singleFilePath.c_str() );
        if ( file->Exists() && file->Open( false ) == 0 ) {
            auto size = file->Size();
            std::vector<uint8_t> storage( size );
            file->Read( storage.data(), size );
            file->Close();

            Microsoft::WRL::ComPtr<ID3D11Resource> pRes;
            hr = CreateDDSTextureFromMemoryEx(
                pd3dDevice.Get(),
                storage.data(),
                size,
                0,
                D3D11_USAGE_DEFAULT,
                D3D11_BIND_SHADER_RESOURCE,
                0,
                0,
                DDS_LOADER_DEFAULT,
                pRes.GetAddressOf(),
                ppSRV
            );
            if ( SUCCEEDED( hr ) ) {
                Microsoft::WRL::ComPtr<ID3D11Texture2D> pTexture;
                hr = pRes.As( &pTexture );
                if ( SUCCEEDED( hr ) ) {
                    *ppTex2D = pTexture.Detach();
                    LogInfo() << "Successfully loaded texture array from single VDFS file: " << singleFilePath;
                    return S_OK;
                }
            }
            LogWarn() << "Failed to load single packed DDS file from VDFS memory: " << singleFilePath << ", falling back to individual files...";
        }
    }

    // Fallback: load individual files
    D3D11_TEXTURE2D_DESC desc = {};
    DXGI_FORMAT texFormat = DXGI_FORMAT_UNKNOWN;
    CHAR str[MAX_PATH];

    std::vector<uint8_t> storage{};
    for ( int i = 0; i < iNumTextures; i++ ) {
        sprintf( str, "%s%.4d.dds", sTexturePrefix, i );

        auto file = zFILE_VDFS::Create( str );
        if ( !file->Exists() ) {
            LogError() << "File does not exist: " << str;
            return E_FAIL;
        }
        auto retOpen = file->Open( false );
        if ( retOpen != 0 ) {
            LogError() << "Failed to open filepath: " << str;
            return E_FAIL;
        }
        auto size = file->Size();

        if ( storage.size() < size ) {
            storage.resize( size*2 );
        }
        auto numRead = file->Read( storage.data(), size );
        auto retClose = file->Close();

        Microsoft::WRL::ComPtr<ID3D11Resource> pRes;
        LE( CreateDDSTextureFromMemoryEx( pd3dDevice.Get(), storage.data(), size, 0, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_WRITE, 0, DDS_LOADER_DEFAULT, pRes.GetAddressOf(), nullptr));
        if ( pRes.Get() ) {
            Microsoft::WRL::ComPtr<ID3D11Texture2D> pTemp;
            pRes.As( &pTemp );
            if ( !pTemp.Get() ) {
                LogError() << "Could not get ID3D11Texture2D!";
                return E_FAIL;
            }
            pTemp->GetDesc( &desc );

            if ( !(*ppTex2D) ) {
                if ( desc.Format == DXGI_FORMAT_BC4_UNORM || desc.Format == DXGI_FORMAT_R8_UNORM ) {
                    texFormat = desc.Format;
                } else {
                    return E_FAIL;
                }

                desc.Usage = D3D11_USAGE_DEFAULT;
                desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                desc.CPUAccessFlags = 0;
                desc.ArraySize = iNumTextures;
                LE( pd3dDevice->CreateTexture2D( &desc, nullptr, ppTex2D ) );
                if ( !(*ppTex2D) )
                    return E_FAIL;
            }

            if ( texFormat != desc.Format )
                return E_FAIL;

            for ( UINT iMip = 0; iMip < desc.MipLevels; iMip++ ) {
                context->CopySubresourceRegion( (*ppTex2D),
                    D3D11CalcSubresource( iMip, i, desc.MipLevels ),
                    0,
                    0,
                    0,
                    pTemp.Get(),
                    iMip,
                    nullptr );
            }

            pRes.Reset();
            pTemp.Reset();
        } else {
            return E_FAIL;
        }
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC SRVDesc = {};
    SRVDesc.Format = desc.Format;
    SRVDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
    SRVDesc.Texture2DArray.MipLevels = desc.MipLevels;
    SRVDesc.Texture2DArray.ArraySize = iNumTextures;
    LE( pd3dDevice->CreateShaderResourceView( *ppTex2D, &SRVDesc, ppSRV ) );

    return hr;
}
