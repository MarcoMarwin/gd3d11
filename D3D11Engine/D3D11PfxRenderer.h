#pragma once
#include "pch.h"
#include "ShaderIDs.h"
#include "TexturePool.h"
#include <vector>

class D3D11PFX_FSR3;
class D3D11PFX_CAS;
struct RenderToTextureBuffer;
class D3D11PFX_Blur;
class D3D11PFX_HeightFog;
class D3D11PFX_DistanceBlur;
class D3D11PFX_HDR;
class D3D11PFX_SMAA;
class D3D11PFX_GodRays;
class D3D11PFX_DepthOfField;
class D3D11PFX_SimpleSharpen;
class D3D11PFX_XeGTAO;

class D3D11PfxRenderer {
public:
    D3D11PfxRenderer();
    ~D3D11PfxRenderer();

    /** Called on resize */
    XRESULT OnResize( const INT2& newResolution );

    /** Blurs the given texture */
    XRESULT BlurTexture( RenderToTextureBuffer* texture, bool leaveResultInD4_2 = false, float scale = 1.0f, const XMFLOAT4& colorMod = XMFLOAT4( 1, 1, 1, 1 ), PShaderID finalCopyShader = PShaderID::PS_PFX_Simple );

    /** Renders the heightfog */
    XRESULT RenderHeightfog();

    /** Renders the distance blur effect */
    XRESULT RenderDistanceBlur(ID3D11ShaderResourceView* diffuse );

    /** Renders the HDR-Effect */
    XRESULT RenderHDR(ID3D11RenderTargetView* output, ID3D11ShaderResourceView* backbuffer, INT2 targetResolution = INT2( 0, 0 ));
    /** Composites the full-precision waterfall-particle overlay into output. */
    XRESULT CompositeWaterfallOverlay( ID3D11ShaderResourceView* waterfallSRV,
                                       ID3D11RenderTargetView* outputRTV,
                                       INT2 outputResolution );
    void ResetHDRAdaptation();

    /** Renders the SMAA-Effect */
    XRESULT RenderSMAA(ID3D11ShaderResourceView* backbuffer, ID3D11RenderTargetView* targetRTV = nullptr);

    XRESULT RenderCAS( const Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& input, INT2 inputSize, const Microsoft::WRL::ComPtr<ID3D11RenderTargetView>& output, INT2 outputSize, RenderToTextureBuffer& intermediateBuffer );
    XRESULT RenderSimpleSharpen( const Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& source, INT2 sourceSize, RenderToTextureBuffer* dest, INT2 destSize );

    /** Renders the godrays-Effect */
    XRESULT RenderGodRays( ID3D11ShaderResourceView* backbuffer, ID3D11ShaderResourceView* depth, ID3D11ShaderResourceView* lowClouds = nullptr );

    /** Renders the depth-of-field effect */
    XRESULT RenderDepthOfField(ID3D11ShaderResourceView* backbuffer, ID3D11ShaderResourceView* waterMaskSRV, ID3D11ShaderResourceView* specularSRV);

    /** Renders modern cinematic motion blur */
    XRESULT RenderMotionBlur(
        ID3D11RenderTargetView* outputRTV,
        ID3D11ShaderResourceView* sceneSRV,
        ID3D11ShaderResourceView* depthSRV
    );
    void ResetMotionBlurHistory();

    XRESULT RenderWetGroundSSR(
        ID3D11RenderTargetView* outputRTV,
        ID3D11ShaderResourceView* sceneSRV,
        ID3D11ShaderResourceView* depthSRV,
        ID3D11ShaderResourceView* normalsSRV,
        ID3D11ShaderResourceView* waterMaskSRV,
        ID3D11ShaderResourceView* materialSRV,
        ID3D11ShaderResourceView* lowCloudLayerSRV,
        ID3D11RenderTargetView* reactiveMaskRTV = nullptr
    );

    /** Copies the given texture to the given RTV */
    XRESULT CopyTextureToRTV( const Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& texture, const Microsoft::WRL::ComPtr<ID3D11RenderTargetView>& rtv, INT2 targetResolution = INT2( 0, 0 ), bool useCustomPS = false, INT2 offset = INT2( 0, 0 ), ID3D11RenderTargetView* extraRTV = nullptr );

    /** Unbinds texturesamplers from the pixel-shader */
    XRESULT UnbindPSResources( int num );

    /** Draws a fullscreenquad */
    XRESULT DrawFullScreenQuad();

    /** Renders radial godrays mask+zoom to a pool texture, skipping the final additive blit */
    XRESULT RenderGodRaysToTexture( ID3D11ShaderResourceView* backbuffer,
                                    ID3D11ShaderResourceView* depthCopy,
                                    ID3D11ShaderResourceView* lowClouds,
                                    ID3D11ShaderResourceView** outGodRaysSRV );
    /** Renders volumetric godrays to a pool texture, skipping the final additive blit */
    XRESULT RenderVolumetricGodRaysToTexture( ID3D11ShaderResourceView* depthCopy,
                                              ID3D11ShaderResourceView* lowClouds,
                                              ID3D11ShaderResourceView** outGodRaysSRV );
    XRESULT RenderCombinedGodRaysToTexture( ID3D11ShaderResourceView* backbuffer,
                                            ID3D11ShaderResourceView* depthCopy,
                                            ID3D11ShaderResourceView* lowClouds,
                                            ID3D11ShaderResourceView** outGodRaysSRV );

    XRESULT RenderLowCloudLayer( ID3D11RenderTargetView* cloudLayerRTV,
                                 ID3D11RenderTargetView* cloudDepthRTV,
                                 ID3D11RenderTargetView* skyCloudLayerRTV,
                                 ID3D11ShaderResourceView* sceneSRV,
                                 ID3D11ShaderResourceView* depthSRV );

    XRESULT CompositeLowClouds( ID3D11RenderTargetView* outputRTV,
                                ID3D11ShaderResourceView* sceneSRV,
                                ID3D11ShaderResourceView* lowCloudLayerSRV,
                                ID3D11ShaderResourceView* lowCloudDepthSRV,
                                ID3D11ShaderResourceView* depthSRV,
                                ID3D11ShaderResourceView* skyCloudLayerSRV );

    XRESULT RenderLowClouds( ID3D11RenderTargetView* outputRTV,
                             ID3D11ShaderResourceView* sceneSRV,
                             ID3D11ShaderResourceView* depthSRV );


    /** Renders the PostFX composition pass. */
    XRESULT RenderPostFXComposition( ID3D11RenderTargetView* outputRTV,
                                     ID3D11ShaderResourceView* backbufferSRV,
                                     ID3D11ShaderResourceView* godraysSRV,
                                     ID3D11ShaderResourceView* depthSRV,
                                     bool compositionHeightFog,
                                     ID3D11RenderTargetView* transparencyAndCompositionMaskRTV = nullptr,
                                     ID3D11RenderTargetView* reactiveMaskRTV = nullptr,
                                     bool waterScenePrepass = false );

    XRESULT RenderXeGTAO( ID3D11ShaderResourceView* depthSRV,
                            ID3D11ShaderResourceView* normalsSRV,
                            ID3D11ShaderResourceView* npcMaskSRV,
                            ID3D11RenderTargetView* outputRTV );

    /** Accessors */
    TextureHandle GetTempBuffer();
    TextureHandle GetBackbufferTempBuffer();
    TextureHandle GetTempBufferDS4();

    D3D11PFX_CAS* GetCAS() { return PFX_CAS.get(); }
    D3D11PFX_FSR3* GetFSR3() { return PFX_FSR3.get(); }

    bool BuildSceneDepthHierarchy( ID3D11ShaderResourceView* depthSRV );
    bool BuildWetGroundDepthHierarchy( ID3D11ShaderResourceView* depthSRV ) { return BuildSceneDepthHierarchy( depthSRV ); }
    ID3D11ShaderResourceView* GetSceneDepthHierarchySRV() const { return nullptr; }
    void ReleaseSceneDepthHierarchy();

    void OnEndFrame() {
        m_texturePool->GiveTick();
        m_depthStencilPool->GiveTick();
        m_DepthHierarchyBuiltThisFrame = false;
        FreeResources();
    }

    // Release optional resources, including SMAA buffers.
    void FreeResources();

    TexturePool* GetTexturePool() { return m_texturePool.get(); }
    DepthStencilPool* GetDepthStencilPool() { return m_depthStencilPool.get(); }
private:
    void ReleaseWetGroundDepthHierarchy() { ReleaseSceneDepthHierarchy(); }
    bool m_DepthHierarchyBuiltThisFrame = false;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_WetDepthHierarchy;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_WetDepthHierarchySRV;
    std::vector<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>> m_WetDepthMipSRVs;
    std::vector<Microsoft::WRL::ComPtr<ID3D11RenderTargetView>> m_WetDepthMipRTVs;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> m_WetDepthVS;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_WetDepthCopyPS;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_WetDepthReducePS;
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_WetDepthBlendState;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_WetDepthDepthState;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_WetDepthRasterState;
    UINT m_WetDepthWidth = 0;
    UINT m_WetDepthHeight = 0;
    ID3D11BlendState* GetFogCompositionBlendState( bool inPlaceSceneBlend = false );

    /** Blur effect referenced here because it's often needed by PFX */
    std::unique_ptr<D3D11PFX_Blur> FX_Blur;
    std::unique_ptr<D3D11PFX_HeightFog> FX_HeightFog;
    std::unique_ptr<D3D11PFX_DistanceBlur> FX_DistanceBlur;
    std::unique_ptr<D3D11PFX_HDR> FX_HDR;
    std::unique_ptr<D3D11PFX_SMAA> FX_SMAA;
    std::unique_ptr<D3D11PFX_GodRays> FX_GodRays;
    std::unique_ptr<D3D11PFX_DepthOfField> FX_DepthOfField;


    std::unique_ptr<D3D11PFX_CAS> PFX_CAS;
    std::unique_ptr<D3D11PFX_SimpleSharpen> PFX_SimpleSharpen;
    std::unique_ptr<D3D11PFX_FSR3> PFX_FSR3;
    std::unique_ptr<D3D11PFX_XeGTAO> PFX_XeGTAO;
    std::unique_ptr<TexturePool> m_texturePool;
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_FogCompositionBlendState;
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_FogCompositionInPlaceBlendState;
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_ExtraMaskBlendState;
    float NightFogRainFade = 0.0f;
float LastNightFogRainFadeTime = 0.0f;
bool NightFogRainFadeInitialized = false;
std::unique_ptr<DepthStencilPool> m_depthStencilPool;
    DirectX::XMFLOAT4X4 m_MotionBlurPrevViewProj = {};
    DirectX::XMFLOAT3 m_MotionBlurPrevCamPos = {};
    DirectX::XMFLOAT3 m_MotionBlurPrevCamForward = {};
    float m_MotionBlurPrevCameraMode = -1.0f;
    bool m_MotionBlurHasPrev = false;
};
