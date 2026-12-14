#pragma once
#include "pch.h"
#include "WorldConverter.h"
#include "GothicAPI.h"

/** Wrapper-class for some generic effects */

class D3D11GraphicsEngineBase;
class D3D11VertexBuffer;
struct RenderToDepthStencilBuffer;
class D3D11Effect {
public:
    D3D11Effect();
    ~D3D11Effect();

    /** Draws GPU-based rain. */
    XRESULT DrawRain( bool outputResolution = false, bool useRainExclusionMask = false );
    XRESULT DrawRain_CS( bool outputResolution = false, bool useRainExclusionMask = false );

    XRESULT LoadRainResources();

    /** Renders the rain-shadowmap */
    XRESULT DrawRainShadowmap();
    XRESULT DrawRainShadowmapFar();

    /** Async GPU RainShadowmap exposure query for NPCs & monsters (2-frame staging ring, zero GPU stall) */
    void UpdateActorRainExposure( D3D11GraphicsEngineBase* engine );
    void InvalidateActorExposure( const zCVob* vob = nullptr );

    /** Returns the current rain-shadowmap camera replacement */
    CameraReplacement& GetRainShadowmapCameraRepl() { return RainShadowmapCameraRepl; }
    CameraReplacement& GetRainShadowmapFarCameraRepl() { return RainShadowmapFarCameraRepl; }

    /** Returns the rain shadowmap */
    RenderToDepthStencilBuffer* GetRainShadowmap() { return RainShadowmap.get(); }
    RenderToDepthStencilBuffer* GetRainShadowmapFar() { return RainShadowmapFar.get(); }
protected:

    /** Fills vectors of random raindrop data, split into mutable and immutable parts */
    void FillRandomRaindropData( std::vector<RainParticleDynamic>& dynamicData, std::vector<RainParticleStatic>& staticData );
    bool EnsureRainSurfaceDepthSampler( ID3D11Device1* device );
    ID3D11BlendState* GetRainReactiveBlendState();
    AdvanceRainConstantBuffer BuildAdvanceRainConstantBuffer( bool outputResolution, bool useRainExclusionMask, bool snowLandingActive, float snowBlend, int moveOrParticleCount );
    XRESULT RenderPrecipitationLayers( D3D11GraphicsEngineBase* e, UINT numParticles, const float3& pad1, float rainWeight, float snowWeight, float snowAccumulation );

    /** Rain */
    D3D11VertexBuffer* RainBufferStatic;
    D3D11VertexBuffer* RainBufferInitial;
    D3D11VertexBuffer* RainBufferDrawFrom;
    D3D11VertexBuffer* RainBufferStreamTo;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> RainTextureArray;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> RainTextureArraySRV;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> SnowTextureArray;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> SnowTextureArraySRV;
    std::unique_ptr<RenderToDepthStencilBuffer> RainShadowmap;
    std::unique_ptr<RenderToDepthStencilBuffer> RainShadowmapFar;
    CameraReplacement RainShadowmapCameraRepl;
    CameraReplacement RainShadowmapFarCameraRepl;

    Microsoft::WRL::ComPtr<ID3D11SamplerState> m_RainDropShadowSamplerState;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> m_RainSurfaceDepthSamplerState;
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_RainReactiveBlendState;

    Microsoft::WRL::ComPtr<ID3D11Buffer> m_ActorExposureCB;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_ActorExposureUAVBuf;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> m_ActorExposureUAV;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_ActorExposureStaging[2];
    std::vector<zCVob*> m_ActorExposureVobs[2];
    bool m_ActorExposurePending[2] = { false, false };
    UINT m_ActorExposureParity = 0;
};

