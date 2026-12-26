#include "pch.h"
#include "D3D11PFX_HDR.h"
#include "Engine.h"
#include "D3D11GraphicsEngine.h"
#include "D3D11PfxRenderer.h"
#include "RenderToTextureBuffer.h"
#include "D3D11ShaderManager.h"
#include "D3D11VShader.h"
#include "D3D11PShader.h"
#include "D3D11CShader.h"
#include "D3D11ConstantBuffer.h"
#include "ConstantBufferStructs.h"
#include "GothicAPI.h"

#include <algorithm>
#include <cmath>
#include <vector>

extern bool FeatureLevel10Compatibility;

#define FFX_CPU
#include "include/FidelityFX/gpu/ffx_core.h"

// FidelityFX LPM still uses the legacy unprefixed CPU helper names.
#define opAAddOneF3 ffxOpAAddOneF3
#define opACpyF3 ffxOpACpyF3
#define opAMulF3 ffxOpAMulF3
#define opAMulOneF3 ffxOpAMulOneF3
#define opARcpF3 ffxOpARcpF3
#define packHalf2x16 ffxPackHalf2x16

static LPMConstantsBuffer* ActiveLPMSetupTarget = nullptr;

static void LpmSetupOut( uint32_t index, uint32_t* values ) {
    if ( ActiveLPMSetupTarget == nullptr || index >= 24 )
        return;

    for ( uint32_t component = 0; component < 4; ++component )
        ActiveLPMSetupTarget->LPM_Ctl[index][component] = values[component];
}

#include "include/FidelityFX/gpu/lpm/ffx_lpm.h"
#undef packHalf2x16
#undef opARcpF3
#undef opAMulOneF3
#undef opAMulF3
#undef opACpyF3
#undef opAAddOneF3
#undef FFX_CPU

namespace {
const LPMConstantsBuffer& GetLPMConstants() {
    static LPMConstantsBuffer constants = {};
    static bool initialized = false;
    if ( initialized )
        return constants;

    // Gothic's adapted frame maps average luminance to 18% gray. Keep the
    // matching 16.0 HDR maximum / 4-stop exposure and use LPM's official
    // look controls for stronger separation without changing scene exposure.
    FfxFloat32x3 saturation = { 0.12f, 0.12f, 0.12f };
    FfxFloat32x3 crosstalk = { 1.0f, 1.0f, 1.0f };

    ActiveLPMSetupTarget = &constants;
    FfxCalculateLpmConsts(
        FFX_TRUE,
        LPM_CONFIG_709_709,
        LPM_COLORS_709_709,
        0.0f,
        16.0f,
        4.0f,
        0.24f,
        1.15f,
        saturation,
        crosstalk );
    ActiveLPMSetupTarget = nullptr;
    initialized = true;
    return constants;
}

void BindLPMConstants( D3D11PShader* shader ) {
    shader->GetBuffer( "LPM_Constants" ).Update( &GetLPMConstants() ).Bind();
}
}

const int LUM_SIZE = 256;

D3D11PFX_HDR::D3D11PFX_HDR( D3D11PfxRenderer* rnd ) : D3D11PFX_Effect( rnd ) {
	D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);

	// Create lum-buffer
	LumBuffer1 = new RenderToTextureBuffer( engine->GetDevice().Get(), LUM_SIZE, LUM_SIZE, DXGI_FORMAT_R16_FLOAT, nullptr,
        DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN, static_cast<int>(log( LUM_SIZE ) / log( 2 )) );
	LumBuffer2 = new RenderToTextureBuffer( engine->GetDevice().Get(), LUM_SIZE, LUM_SIZE, DXGI_FORMAT_R16_FLOAT, nullptr,
        DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN, static_cast<int>(log( LUM_SIZE ) / log( 2 )) );
	LumBuffer3 = new RenderToTextureBuffer( engine->GetDevice().Get(), LUM_SIZE, LUM_SIZE, DXGI_FORMAT_R16_FLOAT, nullptr,
        DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN, static_cast<int>(log( LUM_SIZE ) / log( 2 )) );

	ResetAdaptation();
}

D3D11PFX_HDR::~D3D11PFX_HDR() {
	delete LumBuffer1;
	delete LumBuffer2;
	delete LumBuffer3;
}

void D3D11PFX_HDR::ResetAdaptation() {
    D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    if ( !engine || !LumBuffer1 || !LumBuffer2 || !LumBuffer3 ) {
        return;
    }

    // 18% gray produces exactly neutral exposure (1.0) in GetToneMapExposure.
    const float neutralLuminance[4] = { 0.18f, 0.18f, 0.18f, 0.18f };
    RenderToTextureBuffer* buffers[3] = { LumBuffer1, LumBuffer2, LumBuffer3 };
    for ( RenderToTextureBuffer* buffer : buffers ) {
        engine->GetContext()->ClearRenderTargetView( buffer->GetRenderTargetView().Get(), neutralLuminance );
        engine->GetContext()->GenerateMips( buffer->GetShaderResView().Get() );
    }
    ActiveLumBuffer = 0;
}

/** Draws this effect to the given buffer */
XRESULT D3D11PFX_HDR::Render( ID3D11RenderTargetView* output, ID3D11ShaderResourceView* backbuffer, INT2 targetResolution ) {
	D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
	if ( !engine || !output || !backbuffer ) {
		return XR_FAILED;
	}

	const INT2 resolvedTargetRes = ( targetResolution.x > 0 && targetResolution.y > 0 )
		? targetResolution
		: engine->GetResolution();

    engine->SetDefaultStates();
	Engine::GAPI->GetRendererState().BlendState.BlendEnabled = false;
	Engine::GAPI->GetRendererState().BlendState.SetDirty();
    engine->UpdateRenderStates();

	// Save old rendertargets
	Microsoft::WRL::ComPtr<ID3D11RenderTargetView> oldRTV;
	Microsoft::WRL::ComPtr<ID3D11DepthStencilView> oldDSV;
	engine->GetContext()->OMGetRenderTargets( 1, oldRTV.GetAddressOf(), oldDSV.GetAddressOf() );

	RenderToTextureBuffer* lum = CalcLuminance( backbuffer );

	const float bloomStrength = Engine::GAPI->GetRendererState().RendererSettings.BloomStrength;
	TextureHandle bloomBuffer;
	if ( bloomStrength > 0.001f ) {
		bloomBuffer = CreateBloomCompute( backbuffer, resolvedTargetRes );
		if ( !bloomBuffer ) {
			const INT2 ds4Res( std::max( 1, resolvedTargetRes.x / 4 ), std::max( 1, resolvedTargetRes.y / 4 ) );
			bloomBuffer = FxRenderer->GetTexturePool()->Acquire( TexturePool::Description{
				ds4Res.x,
				ds4Res.y,
				engine->GetBackBufferFormat(),
				static_cast<DXGI_USAGE>(D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE)
			} );
			if ( bloomBuffer ) {
				CreateBloom( lum, bloomBuffer.get(), backbuffer, resolvedTargetRes );
			}
		}
	}

	// Skip the full-screen temp-buffer copy whenever input SRV and output RTV back separate resources.
	Microsoft::WRL::ComPtr<ID3D11Resource> inRes;
	Microsoft::WRL::ComPtr<ID3D11Resource> outRes;
	backbuffer->GetResource( inRes.GetAddressOf() );
	output->GetResource( outRes.GetAddressOf() );
	TextureHandle tempBuffer;
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sceneSRV = backbuffer;
	if ( inRes.Get() == outRes.Get() ) {
		tempBuffer = FxRenderer->GetTexturePool()->Acquire( TexturePool::Description{
			resolvedTargetRes.x,
			resolvedTargetRes.y,
			engine->GetBackBufferFormat(),
			static_cast<DXGI_USAGE>(D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE)
		} );
		if ( !tempBuffer || !tempBuffer->GetRenderTargetView() || !tempBuffer->GetShaderResView() ) {
			engine->GetContext()->OMSetRenderTargets( 1, oldRTV.GetAddressOf(), oldDSV.Get() );
			return XR_FAILED;
		}
		FxRenderer->CopyTextureToRTV( backbuffer, tempBuffer->GetRenderTargetView(), resolvedTargetRes );
		sceneSRV = tempBuffer->GetShaderResView();
	}

    // Bind luminance & bloom (slot 0 sceneSRV is bound inside CopyTextureToRTV)
    lum->BindToPixelShader( engine->GetContext().Get(), 1 );
    if ( bloomBuffer ) {
        bloomBuffer->BindToPixelShader( engine->GetContext().Get(), 2 );
    } else {
        ID3D11ShaderResourceView* nullBloom = nullptr;
        engine->GetContext()->PSSetShaderResources( 2, 1, &nullBloom );
    }

    // Draw the HDR-Shader
    auto hps = engine->GetShaderManager().GetPShader( PShaderID::PS_PFX_HDR );
    hps->Apply();

    HDRSettingsConstantBuffer hcb = {};
    hcb.HDR_LumWhite = Engine::GAPI->GetRendererState().RendererSettings.HDRLumWhite;
    hcb.HDR_MiddleGray = Engine::GAPI->GetRendererState().RendererSettings.HDRMiddleGray;
    hcb.HDR_Threshold = Engine::GAPI->GetRendererState().RendererSettings.BloomThreshold;
    hcb.HDR_BloomStrength = bloomBuffer ? bloomStrength : 0.0f;
    hps->GetBuffer( "HDR_Settings" ).Update( &hcb ).Bind();
    BindLPMConstants( hps.get() );

    FxRenderer->CopyTextureToRTV( sceneSRV, output, resolvedTargetRes, true );

	// Restore rendertargets and unbind all HDR SRV slots (scene, luminance, bloom).
	ID3D11ShaderResourceView* nullSrvs[3] = {};
	engine->GetContext()->PSSetShaderResources( 0, 3, nullSrvs );
	engine->GetContext()->OMSetRenderTargets( 1, oldRTV.GetAddressOf(), oldDSV.Get() );

	return XR_SUCCESS;
}

/** Builds Kirides' 6-mip Jimenez/CoD compute bloom pyramid (SM5); returns empty on FL10/missing resources. */
TextureHandle D3D11PFX_HDR::CreateBloomCompute( ID3D11ShaderResourceView* backbuffer, INT2 targetResolution ) {
    if ( FeatureLevel10Compatibility || targetResolution.x < 4 || targetResolution.y < 4 ) {
        return {};
    }

    D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    auto& shaderManager = engine->GetShaderManager();
    auto prefilterCS = shaderManager.GetCShader( CShaderID::CS_PFX_Bloom_Prefilter );
    auto downsampleCS = shaderManager.GetCShader( CShaderID::CS_PFX_Bloom_Downsample );
    auto upsampleCS = shaderManager.GetCShader( CShaderID::CS_PFX_Bloom_Upsample );
    ID3D11SamplerState* clampSampler = engine->GetClampSamplerState();
    if ( !prefilterCS || !downsampleCS || !upsampleCS || !clampSampler ) {
        return {};
    }

    const DXGI_FORMAT fmt = engine->GetBackBufferFormat();
    UINT formatSupport = 0;
    if ( FAILED( engine->GetDevice()->CheckFormatSupport( fmt, &formatSupport ) )
        || (formatSupport & D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW) == 0 ) {
        return {};
    }

    constexpr int kBloomMaxMips = 6;
    constexpr int kBloomMinMipSize = 8;
    int mipCount = 0;
    for ( int i = 0; i < kBloomMaxMips; ++i ) {
        const int mw = targetResolution.x >> (i + 1);
        const int mh = targetResolution.y >> (i + 1);
        if ( mw < kBloomMinMipSize || mh < kBloomMinMipSize ) {
            break;
        }
        ++mipCount;
    }
    mipCount = std::max( mipCount, 1 );

    const auto bindFlags = static_cast<DXGI_USAGE>(D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE);
    std::vector<TextureHandle> down;
    down.reserve( mipCount );
    for ( int i = 0; i < mipCount; ++i ) {
        const int mw = std::max( 1, targetResolution.x >> (i + 1) );
        const int mh = std::max( 1, targetResolution.y >> (i + 1) );
        auto tex = FxRenderer->GetTexturePool()->Acquire( TexturePool::Description{ mw, mh, fmt, bindFlags } );
        if ( !tex || !tex->GetUnorderedAccessView() || !tex->GetShaderResView() ) {
            return {};
        }
        down.push_back( std::move( tex ) );
    }

    auto& context = engine->GetContext();
    ID3D11RenderTargetView* nullRtv = nullptr;
    context->OMSetRenderTargets( 1, &nullRtv, nullptr );

    Microsoft::WRL::ComPtr<ID3D11SamplerState> prevCsSampler;
    context->CSGetSamplers( 0, 1, prevCsSampler.GetAddressOf() );

    const auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    BloomConstantBuffer cb = {};
    cb.B_Threshold = settings.BloomThreshold;
    cb.B_Knee = 0.50f;
    cb.B_Intensity = settings.BloomStrength;
    cb.B_FilterRadius = 1.0f;

    ID3D11UnorderedAccessView* nullUAV = nullptr;
    ID3D11ShaderResourceView* nullSRVs[2] = {};
    ID3D11Buffer* nullCB = nullptr;

    // Pass 1: 13-tap Karis-weighted prefilter + soft-knee threshold -> down[0] (half res)
    prefilterCS->Apply();
    cb.B_TexelSize = float2( 1.0f / std::max( targetResolution.x, 1 ), 1.0f / std::max( targetResolution.y, 1 ) );
    prefilterCS->GetBuffer( "BloomConstantBuffer" ).Update( &cb ).Bind();
    context->CSSetSamplers( 0, 1, &clampSampler );
    context->CSSetShaderResources( 0, 1, &backbuffer );
    context->CSSetUnorderedAccessViews( 0, 1, down[0]->GetUnorderedAccessView().GetAddressOf(), nullptr );
    context->Dispatch( (down[0]->GetSizeX() + 7) / 8, (down[0]->GetSizeY() + 7) / 8, 1 );
    context->CSSetUnorderedAccessViews( 0, 1, &nullUAV, nullptr );
    context->CSSetShaderResources( 0, 1, nullSRVs );

    // Downsample chain: down[i-1] -> down[i]
    downsampleCS->Apply();
    for ( int i = 1; i < mipCount; ++i ) {
        cb.B_TexelSize = float2( 1.0f / std::max<UINT>( down[i - 1]->GetSizeX(), 1 ), 1.0f / std::max<UINT>( down[i - 1]->GetSizeY(), 1 ) );
        downsampleCS->GetBuffer( "BloomConstantBuffer" ).Update( &cb ).Bind();
        ID3D11ShaderResourceView* srv = down[i - 1]->GetShaderResView().Get();
        context->CSSetShaderResources( 0, 1, &srv );
        context->CSSetUnorderedAccessViews( 0, 1, down[i]->GetUnorderedAccessView().GetAddressOf(), nullptr );
        context->Dispatch( (down[i]->GetSizeX() + 7) / 8, (down[i]->GetSizeY() + 7) / 8, 1 );
        context->CSSetUnorderedAccessViews( 0, 1, &nullUAV, nullptr );
        context->CSSetShaderResources( 0, 1, nullSRVs );
    }

    // Additive 3x3 tent upsample chain: up[i] = down[i] + tent(prev)
    TextureHandle finalBloom;
    if ( mipCount >= 2 ) {
        std::vector<TextureHandle> up( mipCount );
        upsampleCS->Apply();
        for ( int i = mipCount - 2; i >= 0; --i ) {
            RenderToTextureBuffer* source = (i == mipCount - 2) ? down[mipCount - 1].get() : up[i + 1].get();
            const int mw = std::max( 1, targetResolution.x >> (i + 1) );
            const int mh = std::max( 1, targetResolution.y >> (i + 1) );
            up[i] = FxRenderer->GetTexturePool()->Acquire( TexturePool::Description{ mw, mh, fmt, bindFlags } );
            if ( !up[i] || !up[i]->GetUnorderedAccessView() || !up[i]->GetShaderResView() ) {
                context->CSSetShader( nullptr, nullptr, 0 );
                context->CSSetConstantBuffers( 0, 1, &nullCB );
                ID3D11SamplerState* restoreSampler = prevCsSampler.Get();
                context->CSSetSamplers( 0, 1, &restoreSampler );
                return {};
            }

            cb.B_TexelSize = float2( 1.0f / std::max<UINT>( source->GetSizeX(), 1 ), 1.0f / std::max<UINT>( source->GetSizeY(), 1 ) );
            upsampleCS->GetBuffer( "BloomConstantBuffer" ).Update( &cb ).Bind();
            ID3D11ShaderResourceView* upSRVs[2] = {
                source->GetShaderResView().Get(),
                down[i]->GetShaderResView().Get()
            };
            context->CSSetShaderResources( 0, 2, upSRVs );
            context->CSSetUnorderedAccessViews( 0, 1, up[i]->GetUnorderedAccessView().GetAddressOf(), nullptr );
            context->Dispatch( (up[i]->GetSizeX() + 7) / 8, (up[i]->GetSizeY() + 7) / 8, 1 );
            context->CSSetUnorderedAccessViews( 0, 1, &nullUAV, nullptr );
            context->CSSetShaderResources( 0, 2, nullSRVs );
        }
        finalBloom = std::move( up[0] );
    } else {
        finalBloom = std::move( down[0] );
    }

    context->CSSetShader( nullptr, nullptr, 0 );
    context->CSSetConstantBuffers( 0, 1, &nullCB );
    ID3D11SamplerState* restoreSampler = prevCsSampler.Get();
    context->CSSetSamplers( 0, 1, &restoreSampler );
    return finalBloom;
}

/** Builds a multi-resolution bloom pyramid and leaves the result in bloomTempBuffer. */
void D3D11PFX_HDR::CreateBloom( RenderToTextureBuffer* lum,
                                RenderToTextureBuffer* bloomTempBuffer,
                                ID3D11ShaderResourceView* backbuffer,
                                INT2 targetResolution ) {
    D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    auto& context = engine->GetContext();
    const INT2 fullRes = ( targetResolution.x > 0 && targetResolution.y > 0 )
        ? targetResolution
        : Engine::GraphicsEngine->GetResolution();
    const DXGI_FORMAT bloomFormat = engine->GetBackBufferFormat();
    const auto bloomBindFlags = static_cast<DXGI_USAGE>(D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);

    auto makeResolution = []( const INT2& source, int divisor ) {
        return INT2( std::max( 1, source.x / divisor ), std::max( 1, source.y / divisor ) );
    };

    auto acquireBloomBuffer = [&]( const INT2& resolution ) {
        return FxRenderer->GetTexturePool()->Acquire( TexturePool::Description{
            resolution.x,
            resolution.y,
            bloomFormat,
            bloomBindFlags
        } );
    };

    const INT2 ds4Res = makeResolution( fullRes, 4 );
    const INT2 ds8Res = makeResolution( fullRes, 8 );
    const INT2 ds16Res = makeResolution( fullRes, 16 );

    auto level0Temp = acquireBloomBuffer( ds4Res );
    auto level1 = acquireBloomBuffer( ds8Res );
    auto level1Temp = acquireBloomBuffer( ds8Res );
    auto level2 = acquireBloomBuffer( ds16Res );
    auto level2Temp = acquireBloomBuffer( ds16Res );
    auto level1Combined = acquireBloomBuffer( ds8Res );
    auto finalCombined = acquireBloomBuffer( ds4Res );

    engine->GetShaderManager().GetVShader( VShaderID::VS_PFX )->Apply();

    auto tonemapPS = engine->GetShaderManager().GetPShader( PShaderID::PS_PFX_Tonemap );
    tonemapPS->Apply();

    HDRSettingsConstantBuffer hcb = {};
    hcb.HDR_LumWhite = Engine::GAPI->GetRendererState().RendererSettings.HDRLumWhite;
    hcb.HDR_MiddleGray = Engine::GAPI->GetRendererState().RendererSettings.HDRMiddleGray;
    hcb.HDR_Threshold = Engine::GAPI->GetRendererState().RendererSettings.BloomThreshold;
    hcb.HDR_BloomStrength = Engine::GAPI->GetRendererState().RendererSettings.BloomStrength;
    tonemapPS->GetBuffer( "HDR_Settings" ).Update( &hcb ).Bind();

    FxRenderer->CopyTextureToRTV( backbuffer, bloomTempBuffer->GetRenderTargetView(), ds4Res, true );

    auto simplePS = engine->GetShaderManager().GetPShader( PShaderID::PS_PFX_Simple );
    auto gaussPS = engine->GetShaderManager().GetPShader( PShaderID::PS_PFX_GaussBlur );
    auto combinePS = engine->GetShaderManager().GetPShader( PShaderID::PS_PFX_BloomCombine );

    auto blurInto = [&]( RenderToTextureBuffer* input, RenderToTextureBuffer* output, RenderToTextureBuffer* scratch, const INT2& resolution, float blurSize ) {
        gaussPS->Apply();

        BlurConstantBuffer bcb = {};
        bcb.B_BlurSize = blurSize;
        bcb.B_PixelSize = float2( 1.0f / std::max<UINT>( output->GetSizeX(), 1 ), 0.0f );
        bcb.B_Threshold = 0.0f;
        bcb.B_ColorMod = float4( 1.0f, 1.0f, 1.0f, 1.0f );
        gaussPS->GetBuffer( "B_BlurSettings" ).Update( &bcb ).Bind();
        FxRenderer->CopyTextureToRTV( input->GetShaderResView(), scratch->GetRenderTargetView(), resolution, true );

        bcb.B_PixelSize = float2( 0.0f, 1.0f / std::max<UINT>( output->GetSizeY(), 1 ) );
        gaussPS->GetBuffer( "B_BlurSettings" ).Update( &bcb ).Bind();
        FxRenderer->CopyTextureToRTV( scratch->GetShaderResView(), output->GetRenderTargetView(), resolution, true );
    };

    blurInto( bloomTempBuffer, bloomTempBuffer, level0Temp.get(), ds4Res, 0.85f );

    simplePS->Apply();
    FxRenderer->CopyTextureToRTV( bloomTempBuffer->GetShaderResView(), level1->GetRenderTargetView(), ds8Res, true );
    blurInto( level1.get(), level1.get(), level1Temp.get(), ds8Res, 1.15f );

    simplePS->Apply();
    FxRenderer->CopyTextureToRTV( level1->GetShaderResView(), level2->GetRenderTargetView(), ds16Res, true );
    blurInto( level2.get(), level2.get(), level2Temp.get(), ds16Res, 1.45f );

    auto combineInto = [&]( RenderToTextureBuffer* baseBloom, RenderToTextureBuffer* wideBloom, RenderToTextureBuffer* output, const INT2& resolution, float baseWeight, float wideWeight ) {
        combinePS->Apply();
        BloomCombineConstantBuffer cb = {};
        cb.BC_BaseWeight = baseWeight;
        cb.BC_WideWeight = wideWeight;
        cb.BC_Pad = float2( 0.0f, 0.0f );
        combinePS->GetBuffer( "BloomCombineSettings" ).Update( &cb ).Bind();

        ID3D11ShaderResourceView* wideSrv = wideBloom->GetShaderResView().Get();
        context->PSSetShaderResources( 1, 1, &wideSrv );
        FxRenderer->CopyTextureToRTV( baseBloom->GetShaderResView(), output->GetRenderTargetView(), resolution, true );
    };

    combineInto( level1.get(), level2.get(), level1Combined.get(), ds8Res, 0.70f, 0.30f );
    combineInto( bloomTempBuffer, level1Combined.get(), finalCombined.get(), ds4Res, 0.60f, 0.40f );

    simplePS->Apply();
    FxRenderer->CopyTextureToRTV( finalCombined->GetShaderResView(), bloomTempBuffer->GetRenderTargetView(), ds4Res, true );

    ID3D11ShaderResourceView* nullSrvs[3] = {};
    context->PSSetShaderResources( 0, 3, nullSrvs );
}

/** Calcualtes the luminance */
RenderToTextureBuffer* D3D11PFX_HDR::CalcLuminance( ID3D11ShaderResourceView* backbuffer ) {
	D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);

	RenderToTextureBuffer* lumRTV = nullptr;
	RenderToTextureBuffer* lastLum = nullptr;
	RenderToTextureBuffer* currentLum = nullptr;

	// Figure out which buffers to use where
	switch ( ActiveLumBuffer ) {
	case 0:
		lumRTV = LumBuffer1;
		lastLum = LumBuffer2;
		currentLum = LumBuffer3;
		break;

	case 1:
		lumRTV = LumBuffer3;
		lastLum = LumBuffer1;
		currentLum = LumBuffer2;
		break;

	case 2:
		lumRTV = LumBuffer2;
		lastLum = LumBuffer3;
		currentLum = LumBuffer1;
		break;
	default:
		return nullptr;
	}

	auto lps = engine->GetShaderManager().GetPShader( PShaderID::PS_PFX_LumConvert );
	lps->Apply();

	// Convert the backbuffer to our luminance buffer
    FxRenderer->CopyTextureToRTV( backbuffer, currentLum->GetRenderTargetView(), INT2( LUM_SIZE, LUM_SIZE ), true );

	// Create the average luminance
	engine->GetContext()->GenerateMips( currentLum->GetShaderResView().Get() );

	auto aps = engine->GetShaderManager().GetPShader( PShaderID::PS_PFX_LumAdapt );
	aps->Apply();

	LumAdaptConstantBuffer lcb;
	lcb.LC_DeltaTime = std::clamp( Engine::GAPI->GetDeltaTime(), 0.0f, 0.1f );
	aps->GetBuffer( "LumConvertCB" ).Update( &lcb ).Bind();

	// Bind luminances
	lastLum->BindToPixelShader( engine->GetContext().Get(), 1 );
	currentLum->BindToPixelShader( engine->GetContext().Get(), 2 );

	// Convert the backbuffer to our luminance buffer
    FxRenderer->CopyTextureToRTV( nullptr, lumRTV->GetRenderTargetView(), INT2( LUM_SIZE, LUM_SIZE ), true );

	// Create the average luminance
	engine->GetContext()->GenerateMips( lumRTV->GetShaderResView().Get() );

	ID3D11ShaderResourceView* nullSrvs[3] = {};
	engine->GetContext()->PSSetShaderResources( 0, 3, nullSrvs );

	// Increment
	ActiveLumBuffer++;
	ActiveLumBuffer = (ActiveLumBuffer == 3 ? 0 : ActiveLumBuffer);

	return lumRTV;
}
