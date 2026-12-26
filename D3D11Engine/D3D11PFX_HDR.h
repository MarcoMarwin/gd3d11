#pragma once
#include "D3D11PFX_Effect.h"
#include "TexturePool.h"

struct RenderToTextureBuffer;
class D3D11PFX_HDR :
    public D3D11PFX_Effect {
public:
    D3D11PFX_HDR( D3D11PfxRenderer* rnd );
    ~D3D11PFX_HDR() override;

    /** Draws this effect to the given buffer */
    XRESULT Render( RenderToTextureBuffer* fxbuffer ) override { return XR_FAILED; };
    XRESULT Render( ID3D11RenderTargetView* output, ID3D11ShaderResourceView* backbuffer, INT2 targetResolution = INT2( 0, 0 ) );
    void ResetAdaptation();

protected:
    /** Calcualtes the luminance */
    RenderToTextureBuffer* CalcLuminance( ID3D11ShaderResourceView* backbuffer );

    /** Builds the 6-mip Jimenez/CoD compute bloom pyramid (SM5); returns empty handle on FL10/failure. */
    TextureHandle CreateBloomCompute( ID3D11ShaderResourceView* backbuffer, INT2 targetResolution );

    /** FL10 / pixel-shader fallback bloom pyramid into bloomTempBuffer. */
    void CreateBloom( RenderToTextureBuffer* lum,
                      RenderToTextureBuffer* bloomTempBuffer,
                      ID3D11ShaderResourceView* backbuffer,
                      INT2 targetResolution );

    RenderToTextureBuffer* LumBuffer1;
    RenderToTextureBuffer* LumBuffer2;
    RenderToTextureBuffer* LumBuffer3;
    int ActiveLumBuffer;
};
