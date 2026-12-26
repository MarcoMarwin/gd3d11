#include "pch.h"
#include "D3D11PFX_SMAA.h"
#include "Logger.h"
#include "Engine.h"
#include "RenderToTextureBuffer.h"
#include "D3D11GraphicsEngine.h"
#include "D3D11PfxRenderer.h"
#include "D3D11PipelineStateCache.h"
#include "GothicAPI.h"

D3D11PFX_SMAA::D3D11PFX_SMAA( D3D11PfxRenderer* rnd ) : D3D11PFX_Effect( rnd ) {
    Init();
}

/** Creates needed resources */
bool D3D11PFX_SMAA::Init() {
    D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    ID3D11DeviceContext* pContext = engine->GetContext().Get();
    m_Native = std::make_unique<D3D11SMAA>(
        engine->GetDevice().Get(),
        pContext,
        Toolbox::ToWideChar( Engine::GAPI->GetStartDirectory() ) + L"\\system\\Remaster\\Shaders\\SMAA_Wrapper.hlsl",
        Toolbox::ToWideChar( Engine::GAPI->GetStartDirectory() ) + L"\\system\\Remaster\\Textures\\SMAA_AreaTex.dds",
        Toolbox::ToWideChar( Engine::GAPI->GetStartDirectory() ) + L"\\system\\Remaster\\Textures\\SMAA_SearchTex.dds");

    return true;
}

/** Renders the PostFX */
void D3D11PFX_SMAA::RenderPostFX( const Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& renderTargetSRV,
                                  const Microsoft::WRL::ComPtr<ID3D11RenderTargetView>& targetRTV,
                                  ID3D11ShaderResourceView* depthSRV ) {
    D3D11GraphicsEngine* engine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    ID3D11DeviceContext* pContext = engine->GetContext().Get();

    engine->SetDefaultStates();
    engine->UpdateRenderStates();

    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> OldRTV;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> OldDSV;

    pContext->OMGetRenderTargets( 1, OldRTV.GetAddressOf(), OldDSV.GetAddressOf() );

    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> resolvedTargetRTV = targetRTV ? targetRTV : OldRTV;
    const INT2 targetResolution = engine->GetBackbufferResolution();
    m_Native->OnResize( targetResolution.x, targetResolution.y );
    auto TempRTV = FxRenderer->GetBackbufferTempBuffer();
    if ( !renderTargetSRV || !resolvedTargetRTV || !TempRTV || !TempRTV->GetRenderTargetView() || !TempRTV->GetShaderResView() ) {
        pContext->OMSetRenderTargets( 1, OldRTV.GetAddressOf(), OldDSV.Get() );
        engine->SetDefaultStates( true );
        return;
    }

    // Neighborhood blending writes every pixel of TempRTV with blending disabled, so no pre-copy is needed.
    m_Native->Render( renderTargetSRV.Get(), TempRTV->GetRenderTargetView().Get(), FxRenderer->GetTexturePool(), depthSRV );
    D3D11PipelineStateCache::InvalidateAll();

    // Copy result back into target RTV
    FxRenderer->CopyTextureToRTV( TempRTV->GetShaderResView(), resolvedTargetRTV, targetResolution );

    pContext->OMSetRenderTargets( 1, resolvedTargetRTV.GetAddressOf(), OldDSV.Get() );

    ID3D11ShaderResourceView* const NoSRV[1] = { nullptr };
    pContext->PSSetShaderResources( 0, 1, NoSRV );

    engine->SetDefaultStates( true );
}

/** Called on resize */
/** Called on resize */
void D3D11PFX_SMAA::OnResize( const INT2& size ) {
    m_Native->OnResize( size.x, size.y );
}
