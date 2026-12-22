#pragma once
#include <unordered_map>
#include "D3D11GraphicsEngineBase.h"
#include "D3D11DeferredRenderer.h"
#include "D3D11ForwardPlusRenderer.h"
#include "fpslimiter.h"
#include "GothicAPI.h"
#include "D3D11ShadowMap.h"
#include "D3D11ShaderManager.h"
#include "D3D11TracyDebug.h"
#include "ConstantBufferPool.h"
#include "D3D11PipelineStateCache.h"

struct RenderToDepthStencilBuffer;

class D3D11IndirectBuffer;
class D3D11ConstantBuffer;
class D3D11VertexBuffer;
class D3D11ShaderManager;

class D3D11NVAPI;
class D3D11TemporalState;

enum D3D11ENGINE_RENDER_STAGE {
    DES_Z_PRE_PASS,
    DES_MAIN,
    DES_SHADOWMAP,
    DES_SHADOWMAP_CUBE,
    DES_GHOST
};

enum ShadowCubeCasterMask : unsigned int {
    SHADOW_CASTER_WORLD = 1u << 0,
    SHADOW_CASTER_VOBS = 1u << 1,
    SHADOW_CASTER_MOBS = 1u << 2,
    SHADOW_CASTER_ANIMATED = 1u << 3,
    SHADOW_CASTER_ALL = SHADOW_CASTER_WORLD | SHADOW_CASTER_VOBS | SHADOW_CASTER_MOBS | SHADOW_CASTER_ANIMATED,
};

const unsigned int DRAWVERTEXARRAY_BUFFER_SIZE = 4096 * sizeof( ExVertexStruct );
const unsigned int POLYS_BUFFER_SIZE = 1024 * sizeof( ExVertexStruct );
const unsigned int PARTICLES_BUFFER_SIZE = 3072 * sizeof( ParticleInstanceInfo );
const int NUM_MAX_BONES = 96;
const int unsigned INSTANCING_BUFFER_SIZE = sizeof( VobInstanceInfo ) * 2048;

class D3D11PointLight;
class D3D11VShader;
class D3D11PShader;
class D3D11PfxRenderer;
class D3D11LineRenderer;
class zCVobLight;
class zCVob;
struct VobLightInfo;
class GMesh;
struct MeshInfo;
struct RenderToTextureBuffer;
class D3D11Effect;
class D3D11Ocean;

struct AlphaMeshData {
    MeshKey mk;
    MeshInfo* mi;
    MeshVisualInfo* vi;
    unsigned int StartInstanceNum = 0;
    bool VegetationCardCull = false;
    std::vector<VobInstanceInfo> instances;
};

class D3D11GraphicsEngine : public D3D11GraphicsEngineBase {
public:
    D3D11GraphicsEngine();
    ~D3D11GraphicsEngine() override;

    /** Called after the fake-DDraw-Device got created */
    XRESULT Init() override;

    /** Selects the active scene renderer based on the RendererMode setting */
    void SelectActiveRenderer();

    /** Called when the game created its window */
    XRESULT SetWindow( HWND hWnd ) override;

    /** Reset BackBuffer */
    void OnResetBackBuffer();
    void EnsureUpscaledHDRBuffer();

    /** Get BackBuffer Format */
    DXGI_FORMAT GetBackBufferFormat();

    /** Syncs Gothic's logical view/camera state to the real game resolution. */
    void SyncGothicResolutionState( bool refreshCamera );

    XRESULT RecreateBuffers();
    /** Called on window resize/resolution change */
    XRESULT OnResize( INT2 newSize ) override;

    /** Called when the game wants to render a new frame */
    XRESULT OnBeginFrame() override;

    XRESULT TriggerResize( INT2 resolution ) override {
        NewResolution = resolution;
        return XR_SUCCESS;
    }

    /** Called when the game ended it's frame */
    XRESULT OnEndFrame() override;

    void WaitForFrameLatencyWaitable() override;
    int ResolveFrameLimit() const override;
    void FrameLimiterBeginFrame() override;
    void FrameLimiterEndFrame() override;
    void PausedFrameLimiterBeginFrame() override;
    void PausedFrameLimiterEndFrame() override;

    /** Called to set the current viewport */
    XRESULT SetViewport( const ViewportInfo& viewportInfo ) override;

    /** Called when the game wants to clear the bound rendertarget */
    XRESULT Clear( const float4& color ) override;

    /** Fetches a list of available display modes */
    XRESULT FetchDisplayModeList();
    XRESULT FetchDisplayModeListDXGI();
    XRESULT FetchDisplayModeListWindows();

    /** Returns a list of available display modes */
    XRESULT GetDisplayModeList( std::vector<DisplayModeInfo>* modeList, bool includeSuperSampling = false ) override;

    /** Presents the current frame to the screen */
    XRESULT Present() override;

    /** Saves a screenshot */
    void SaveScreenshot() override;

    void DrawString( const std::string& str, float x, float y, const zFont* font, zColor& fontColor ) override;


    /** Draws a vertexbuffer, non-indexed */
    XRESULT DrawVertexBuffer( D3D11VertexBuffer* vb, unsigned int numVertices, unsigned int stride = sizeof( ExVertexStruct ) ) override;
    XRESULT DrawVertexBufferIndexed( D3D11VertexBuffer* vb, D3D11VertexBuffer* ib, unsigned int numIndices, unsigned int indexOffset = 0 ) override;
    XRESULT DrawVertexBufferIndexedUINT( D3D11VertexBuffer* vb, D3D11VertexBuffer* ib, unsigned int numIndices, unsigned int indexOffset ) override;
    XRESULT DrawDynamicVertexBufferIndexed( std::vector<ExVertexStruct>& vertices, D3D11VertexBuffer* ib, unsigned int numIndices, unsigned int indexOffset ) override;

    /** Draws a vertexbuffer, instanced */
    XRESULT DrawVertexBufferInstanced( D3D11VertexBuffer* vb, unsigned int numVertices, unsigned int numInstances, unsigned int stride = sizeof( ExVertexStruct ) );
    XRESULT DrawVertexBufferInstancedIndexed( D3D11VertexBuffer* vb, D3D11VertexBuffer* ib, unsigned int numIndices, unsigned int numInstances, unsigned int indexOffset = 0 );

    /** Draws a vertexbuffer, non-indexed, binding the FF-Pipe values */
    XRESULT DrawVertexBufferFF( D3D11VertexBuffer* vb, unsigned int numVertices, unsigned int startVertex, unsigned int stride = sizeof( ExVertexStruct ) ) override;

    /** Binds viewport information to the given constantbuffer slot */
    XRESULT BindViewportInformation( VShaderID shader, int slot ) override;

    /** Sets up a draw call for a VS_Ex-Mesh */
    void SetupVS_ExMeshDrawCall() override;
    void SetupVS_ExConstantBuffer() override;
    void SetupVS_ExPerInstanceConstantBuffer() override;

    /** Colorspace for HDR-Monitors on Windows 10 */
    void UpdateColorSpace_SwapChain();

    /** Sets up texture with normalmap and fxmap for rendering */
    bool BindTextureNRFX( zCTexture* tex, bool bindShader, bool updateMaterialInfo = true, float materialClassMarker = 0.0f, const zCVob* sourceVob = nullptr );
    bool BindUntexturedSkeletalMaterial( zCMaterial* mat, SkeletalVobInfo* vi, float materialClassMarker = 0.0f, bool bindShader = true );
    D3D11Texture* GetSolidColorTexture( uint32_t bgraColor );

    /** Draws a skeletal mesh */
    XRESULT DrawSkeletalVertexNormals(SkeletalVobInfo* vi, const XMFLOAT4X4& world, const std::span<XMFLOAT4X4> transforms, float4 color, float fatness =
                                          1.0f);
    XRESULT DrawSkeletalMesh( SkeletalVobInfo* vi, const std::span<XMFLOAT4X4> transforms, float4 color, const XMFLOAT4X4& world, float fatness = 1.0f ) override;
    XRESULT DrawSkeletalMesh_Layered(SkeletalVobInfo* vi, const std::span<XMFLOAT4X4> transforms, float4 color, XMFLOAT4X4& world, float fatness = 1.0f);

    /** Draws a batch of skeletal mesh vobs */
    void DrawSkeletalMeshVobs( const std::vector<SkeletalVobInfo*>& vis, float distance, bool updateState, bool drawAttachments,
        bool useLayeredShadowPath = false );

    /** Draws a screen fade effects */
    XRESULT DrawScreenFade( void* camera ) override;

    /** Draws a vertexarray, non-indexed */
    XRESULT DrawVertexArray( ExVertexStruct* vertices, unsigned int numVertices, unsigned int startVertex = 0, unsigned int stride = sizeof( ExVertexStruct ) ) override;

    /** Draws a vertexarray, indexed */
    XRESULT DrawIndexedVertexArray( ExVertexStruct* vertices, unsigned int numVertices, D3D11VertexBuffer* ib, unsigned int numIndices, unsigned int stride = sizeof( ExVertexStruct ) ) override;

    /** Draws a batch of instanced geometry */
    XRESULT DrawInstanced( D3D11VertexBuffer* vb, D3D11VertexBuffer* ib, unsigned int numIndices, D3D11VertexBuffer* instanceData, unsigned int instanceDataStride, unsigned int numInstances, unsigned int vertexStride = sizeof( ExVertexStruct ), unsigned int startInstanceNum = 0, unsigned int indexOffset = 0, unsigned int instanceBufferOffset = 0 ) override;

    /** Called when a vob was removed from the world */
    XRESULT OnVobRemovedFromWorld( zCVob* vob ) override;
    void OnWorldReset() override;

    /** Called when a key got pressed */
    XRESULT OnKeyDown( unsigned int key ) override;

    /** Binds the active PixelShader */
    XRESULT BindActivePixelShader() override;
    XRESULT BindActiveVertexShader() override;

    /** Draws quadmarks in a simple way */
    void DrawQuadMarks();
    void DrawMQuadMarks();

    /** Gets the depthbuffer */
    RenderToDepthStencilBuffer* GetDepthBuffer() const { return DepthStencilBuffer.get(); }
    RenderToTextureBuffer* GetDepthBufferCopy() const { return DepthStencilBufferCopy.get(); }
    RenderToTextureBuffer* GetHDRBackBufferPtr() const { return HDRBackBuffer.get(); }

    /** Returns the HDRBackbuffer for regular geometry and effects */
    RenderToTextureBuffer& GetHDRBackBuffer() const { return *HDRBackBuffer; }

    /** Unbinds the texture at the given slot */
    XRESULT UnbindTexture( int slot ) override;

    /** Sets up the default rendering state */
    void SetDefaultStates( bool force = false );

    /** Returns the current resolution (Maybe supersampled)*/
    INT2 GetResolution() override { return m_scaledResolution; };

    /** Returns the actual resolution of the backbuffer (not supersampled) */
    INT2 GetBackbufferResolution() override { return Resolution; };
    
    INT2 GetScaledResolution() const { return m_scaledResolution; }

    /** Returns the data of the backbuffer */
    void GetBackbufferData( bool thumbnail, byte** data, INT2& buffersize, int& pixelsize ) override;

    /** Returns the line renderer object */
    BaseLineRenderer* GetLineRenderer() override;

    /** ---------------- Gothic rendering functions -------------------- */

    /** Draws the world mesh */
    XRESULT DrawWorldMesh( bool noTextures = false ) override;
    /** Draws a list of mesh infos */
    XRESULT DrawMeshInfoListAlphablended( const std::vector<std::pair<MeshKey, MeshInfo*>>& list );

    /** Draws the static VOBs */
    XRESULT DrawVOBs( bool noTextures = false ) override;

    /** Draws PolyStrips (weapon and particle trails) */
    XRESULT DrawPolyStrips( bool noTextures = false ) override;

    /** Draws a VOB (used for inventory) */
    void DrawVobSingle( VobInfo* vob, zCCamera& camera ) override;

    /** Draws everything around the given position */
    void ShadowPass_DrawWorldMesh_Indirect( const std::vector<WorldMeshSectionInfo*>& visibleSections,
        const Frustum* cullingFrustum = nullptr,
        bool includeWater = false,
        bool allowWindowCutouts = false );
    void ShadowPass_DrawWorldMesh( const std::vector<WorldMeshSectionInfo*>& visibleSections,
        const Frustum* cullingFrustum = nullptr,
        bool includeWater = false,
        bool allowWindowCutouts = false );

    void XM_CALLCONV DrawWorldAroundForWorldShadow( FXMVECTOR position, float sectionRange, const RenderShadowmapsParams& params );
    void XM_CALLCONV DrawWorldAround( FXMVECTOR position,
        float range,
        bool cullFront = true,
        bool indoor = false,
        bool noNPCs = false,
        std::list<VobInfo*>* renderedVobs = nullptr, std::list<SkeletalVobInfo*>* renderedMobs = nullptr, std::vector<std::pair<MeshKey, MeshInfo*>>* worldMeshCache = nullptr,
        unsigned int casterMask = SHADOW_CASTER_ALL );
    void XM_CALLCONV DrawWorldAround_Layered( FXMVECTOR position,
        float range,
        bool cullFront = true,
        bool indoor = false,
        bool noNPCs = false,
        std::list<VobInfo*>* renderedVobs = nullptr, std::list<SkeletalVobInfo*>* renderedMobs = nullptr, std::vector<std::pair<MeshKey, MeshInfo*>>* worldMeshCache = nullptr,
        unsigned int casterMask = SHADOW_CASTER_ALL );

    /** Update morph mesh visual */
    void UpdateMorphMeshVisual();

    /** Draws the static vobs instanced */
    XRESULT DrawVOBsInstanced();
    XRESULT DrawFrameAlphaMeshes();
    XRESULT DrawWindowAlphaMeshes();

    /** Set wind props in const buffer */
    void ApplyWindProps( VS_ExConstantBuffer_Wind& windBuff );

    /** Called when we started to render the world */
    XRESULT OnStartWorldRendering() override;

    /** Draws the sky using the GSky-Object */
    XRESULT DrawSky() override;

    /** Renders the shadowmaps for the sun */
    void XM_CALLCONV RenderShadowmaps( FXMVECTOR cameraPosition, RenderToDepthStencilBuffer* target = nullptr, bool cullFront = true, bool dontCull = false, Microsoft::WRL::ComPtr<ID3D11DepthStencilView> dsvOverwrite = nullptr, Microsoft::WRL::ComPtr<ID3D11RenderTargetView> debugRTV = nullptr, bool includeWater = false );

    /** Renders the shadowmaps for a pointlight */
    void XM_CALLCONV RenderShadowCube( FXMVECTOR position,
        float range,
        const RenderToDepthStencilBuffer& targetCube,
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView> face,
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> debugRTV,
        bool cullFront = true,
        bool indoor = false,
        bool noNPCs = false,
        std::list<VobInfo*>* renderedVobs = nullptr, std::list<SkeletalVobInfo*>* renderedMobs = nullptr, std::vector<std::pair<MeshKey, MeshInfo*>>* worldMeshCache = nullptr,
        bool clearDepth = true,
        unsigned int casterMask = SHADOW_CASTER_ALL );


    /** Recreates the renderstates */
    XRESULT UpdateRenderStates() override;

    /** Draws a fullscreenquad, copying the given texture to the viewport */
    void DrawQuad( INT2 position, INT2 size ) override;

    /** Sets the current rendering stage */
    void SetRenderingStage( D3D11ENGINE_RENDER_STAGE stage );

    /** Returns the current rendering stage */
    D3D11ENGINE_RENDER_STAGE GetRenderingStage();

    /** Update focus window state */
    void UpdateFocus( HWND hWnd, bool focus_state );

    /** Update clipping cursor onto window */
    void UpdateClipCursor( HWND hWnd );

    /** Message-Callback for the main window */
    LRESULT OnWindowMessage( HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam ) override;

    static void UpdateShouldBlockGameInput();
    /** Reloads shaders */
    XRESULT ReloadShaders( ShaderCategory categories = ShaderCategory::All) override;

    /** Draws the given mesh infos as water */
    void PrepareWaterZPrepass( ID3D11RenderTargetView* waterCoverageRTV );
    void SetupWaterVertexPipeline();
    bool PrepareOceanTessellation( ConstantBufferAllocation& outAlloc, ID3D11ShaderResourceView*& outShoreSrv );
    void BindOceanTessellation( const ConstantBufferAllocation& alloc, ID3D11ShaderResourceView* shoreSrv );
    void UnbindOceanTessellation();
    void DrawWaterSurfaces() override;
    void DrawWaterSurfaces( ID3D11RenderTargetView* waterMaskRTV,
                            ID3D11RenderTargetView* fsr3ReactiveMaskRTV = nullptr,
                            ID3D11ShaderResourceView* lowCloudLayerSRV = nullptr,
                            ID3D11RenderTargetView* waterCoverageRTV = nullptr,
                            ID3D11ShaderResourceView* materialClassSRV = nullptr,
                            ID3D11ShaderResourceView* godRaysSRV = nullptr );

    /** Handles an UI-Event */
    void OnUIEvent( EUIEvent uiEvent ) override;

    /** Draws the given list of decals */
    void DrawDecalList( const std::vector<zCVob*>& decals, bool lighting, ID3D11RenderTargetView* reactiveMaskRTV = nullptr );

    ID3D11BlendState* GetDecalReactiveBlendState( int alphaFunc );

    /** Draws underwater effects */
    void DrawUnderwaterEffects();

    /** Binds the right shader for the given texture */
    bool BindShaderForTexture( zCTexture* texture, bool forceAlphaTest = false, int zMatAlphaFunc = 0, MaterialInfo::EMaterialType materialInfo = MaterialInfo::MT_None, bool allowWetNormalFallback = false );

    /** Copies the depth stencil buffer to DepthStencilBufferCopy */
    void CopyDepthStencil();

    /** Draws particle meshes */
    void DrawFrameParticleMeshes( std::unordered_map<zCVob*, MeshVisualInfo*>& progMeshes ) override;

    /** Draws particle effects */
    void DrawFrameParticles(std::map<ParticleBatchKey, std::vector<ParticleInstanceInfo>>& particles, std::map<ParticleBatchKey, ParticleRenderInfo>& info, RenderToTextureBuffer
                            * bufferParticleColor, RenderToTextureBuffer* bufferParticleDistortion, RenderToTextureBuffer* bufferParticleReactiveMask = nullptr,
                            RenderToTextureBuffer* bufferWaterfallColor = nullptr) override;

    /** Returns the settings window availability */
    bool HasSettingsWindow();

    /** Returns a dummy cube-rendertarget used for pointlight shadowmaps */
    RenderToTextureBuffer* GetDummyCubeRT() const { return ShadowMaps ? ShadowMaps->GetDummyCubeRT() : nullptr; }

    void EnsureTempVertexBufferSize( std::unique_ptr<D3D11VertexBuffer>& buffer, UINT size );

    float UpdateCustomFontMultiplierFontRendering( float multiplier );

    // TODO: Remove from here, put into D3D11ShadowMaps
    D3D11PointLight* DebugPointlight;

    // Using a list here to determine which lights to update, since we don't want to update every light every frame.
    std::list<VobLightInfo*> FrameShadowUpdateLights;
    
    /** Effects wrapper */
    std::unique_ptr<D3D11Effect> Effects;
    std::unique_ptr<D3D11Ocean> Ocean;

    D3D11PfxRenderer* GetPfxRenderer() const { return PfxRenderer.get(); }
    D3D11Texture* GetDistortionTexture() const { return DistortionTexture.get(); }
    D3D11Texture* GetBlueNoiseTexture() const { return BlueNoiseTexture.get(); }
    D3D11Texture* GetWhiteTexture() const { return WhiteTexture.get(); }

    RenderToTextureBuffer* GetVelocityBuffer() const { return VelocityBuffer.get(); }
    D3D11TemporalState* GetTemporalState() const { return TemporalState.get(); }
    const std::vector<SkeletalVobInfo*>& GetFrameVisibleSkeletalVobs() const { return m_FrameGeometryCache.cachedMobs; }
    const std::vector<SkeletalVobInfo*>& GetFrameVisibleNpcVobs() const { return m_FrameGeometryCache.visibleNpcs; }
    void RegisterFrameVisibleNpcVob( SkeletalVobInfo* vobInfo ) {
        if ( vobInfo ) {
            m_FrameGeometryCache.visibleNpcs.push_back( vobInfo );
        }
    }

    const XMFLOAT4X4& GetPrevViewProjMatrix() const { return m_PrevViewProjMatrix; }
    void StorePrevViewProjMatrix();

    auto GetClampSamplerState() -> auto { return ClampSamplerState.Get(); }
    auto GetCubeSamplerState() -> auto { return CubeSamplerState.Get(); }
    auto GetPointSamplerState() -> auto { return PointSamplerState.Get(); }
    auto GetLinearSamplerState() -> auto { return LinearSamplerState.Get(); }

    D3D11ShadowMap* GetShadowMaps() const { return ShadowMaps.get(); }

    void GetFootprintTrackParams( float3& outOriginAndSize, float& outEnabled ) const override;
    ID3D11ShaderResourceView* GetFootprintTrackSRV() const;
    void UpdateFootprintTrackMap();

    void SetFrameNeedsJitter() { m_FrameNeedsJitter = true; }

    void StoreVobPreviousTransforms();

    std::unique_ptr<GraphicsEventRecord> RecordGraphicsEvent( GraphicsEventName region ) override {
        return std::make_unique<D3DGraphicsEventRecord>( m_UserDefinedAnnotation.Get(), region );
    }

private:
    static constexpr uint32_t kTransientPoolFrameCount = 3;

    struct FrameIndirectBufferPool {
        struct Slot {
            std::unique_ptr<D3D11IndirectBuffer> Buffer;
            Microsoft::WRL::ComPtr<ID3D11Query> Fence;
            bool FencePending = false;
            uint32_t Capacity = 0;
            uint32_t Offset = 0;
        };

        std::array<Slot, kTransientPoolFrameCount> Slots;
        uint32_t FrameIndex = 0;
    };

    struct FrameInstancingBufferPool {
        struct Slot {
            std::unique_ptr<D3D11VertexBuffer> Buffer;
            Microsoft::WRL::ComPtr<ID3D11Query> Fence;
            bool FencePending = false;
            uint32_t Capacity = 0;
            uint32_t Offset = 0;
        };

        std::array<Slot, kTransientPoolFrameCount> Slots;
        uint32_t FrameIndex = 0;
    };

    struct FrameIndirectAllocation {
        D3D11IndirectBuffer* Buffer = nullptr;
        uint32_t OffsetInBytes = 0;
    };

    struct FrameInstancingAllocation {
        D3D11VertexBuffer* Buffer = nullptr;
        uint32_t OffsetInBytes = 0;
    };

    void BeginFrameTransientBufferPools();
    void EndFrameTransientBufferPools();
    void WaitForTransientPoolFence( Microsoft::WRL::ComPtr<ID3D11Query>& fence, bool& fencePending );
    FrameIndirectAllocation AcquireFrameIndirectAllocation( FrameIndirectBufferPool& pool, const void* initData, unsigned int sizeInBytes, const char* debugName );
    FrameInstancingAllocation AcquireFrameInstancingAllocation( FrameInstancingBufferPool& pool, unsigned int sizeInBytes, const char* debugName );

    bool ShouldUploadInstanceMotionVectors() const;
    unsigned int VobInstanceUploadStride() const;
    unsigned int NodeAttachmentUploadStride() const;

protected:

    std::unique_ptr<FpsLimiter> m_FrameLimiter;
    std::unique_ptr<FpsLimiter> m_PausedFrameLimiter;
    unsigned int m_LastSeenMainLoopTick = 0;
    bool m_PacingPausedFrame = false;
    int m_LastFrameLimit;
    std::unique_ptr<RenderToTextureBuffer> UpscaledHDRBuffer;


    /** D3D11 Objects */
    Microsoft::WRL::ComPtr<ID3D11SamplerState> ClampSamplerState;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> CubeSamplerState;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> PointSamplerState;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> LinearSamplerState;

    /** Swapchain buffers */
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> BackbufferRTV;
    std::unique_ptr<RenderToTextureBuffer> DepthStencilBufferCopy;
    // DummyShadowCubemapTexture moved into ShadowMaps
    std::unique_ptr<D3D11ShadowMap> ShadowMaps;

    /** Deferred renderer (GBuffer pass, lighting pass, shader selection) */
    D3D11DeferredRenderer DeferredRenderer;

    /** Forward+ renderer (depth prepass, light culling, lit geometry pass) */
    D3D11ForwardPlusRenderer ForwardPlusRenderer{ DeferredRenderer };

    /** Active scene renderer, selected by RendererMode setting */
    ISceneRenderer* ActiveSceneRenderer = nullptr;

    /** Temp-Arrays for storing data to be put in constant buffers */
    float2 Temp2Float2[2];
    std::unique_ptr<D3D11VertexBuffer> DynamicInstancingBuffer;
    std::unique_ptr<D3D11VertexBuffer> NodeAttachmentInstancingBuffer;
    std::unique_ptr<D3D11VertexBuffer> DynamicVertexBuffer;

    /** Post processing */
    std::unique_ptr<D3D11PfxRenderer> PfxRenderer;

    /** Sky */
    std::unique_ptr<D3D11Texture> DistortionTexture;
    std::unique_ptr<D3D11Texture> WhiteTexture;
    std::unique_ptr<D3D11Texture> BlueNoiseTexture;

    /** Shadowing */
    std::vector<VobInfo*> RenderedVobs;

    /** Modulate Quad Marks */
    std::vector<std::pair<zCQuadMark*, const QuadMarkInfo*>> MulQuadMarks;

    /** The current rendering stage */
    D3D11ENGINE_RENDER_STAGE RenderingStage;

    /** List of water surfaces for this frame */
    std::unordered_map<zCTexture*, std::vector<MeshInfo*>> FrameWaterSurfaces;

    /** List of worldmeshes we have to render using alphablending */
    std::vector<std::pair<MeshKey, MeshInfo*>> FrameTransparencyMeshes;

    /** List of portal worldmeshes we have to render using alphablending */
    std::vector<std::pair<MeshKey, MeshInfo*>> FrameTransparencyMeshesPortal;



    INT2 m_scaledResolution;
    INT2 m_swapchainResolution;
public:
    bool SupportsTiledDeferredUAVLoad() const { return !FeatureLevel10Compatibility && m_SupportsTiledDeferredUAVLoad; }
    bool CanUsePooledMaterialCB() const { return PerObjectMaterialInfoPooledBuffer && m_SupportsConstantBufferNoOverwrite && m_SupportsConstantBufferOffsetting; }
    bool CanUseDynamicConstantBufferPool() const { return m_DynamicCBPoolReady && DynamicConstantBufferPool && m_SupportsConstantBufferNoOverwrite && m_SupportsConstantBufferOffsetting; }
    ConstantBufferPool* GetDynamicConstantBufferPool() const { return CanUseDynamicConstantBufferPool() ? DynamicConstantBufferPool.get() : nullptr; }

    /** Lighting */
    GMesh* InverseUnitSphereMesh;
    /** Sky Reflection (Water & Sky, 100% Build 236 pure dynamic sky cubemap) */
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> ReflectionCube;
    std::unique_ptr<RenderToTextureBuffer> DynamicSkyCubemap;
    void CreateDynamicSkyCubemapResources();
    void RenderDynamicSkyCubemap();

    /** Dynamic World/Geometry Cubemap (strictly for puddles/WetGround SSR during rain) */
    std::unique_ptr<RenderToTextureBuffer> DynamicWorldCubemap;
    std::unique_ptr<RenderToTextureBuffer> PendingWorldCubemap;
    DirectX::XMFLOAT3 m_PendingWorldCubemapOrigin = { 0.0f, 0.0f, 0.0f };
    bool m_WorldCubemapCapturePending = false;
    unsigned int m_PendingWorldCubemapFaceCount = 0;
    std::unique_ptr<RenderToDepthStencilBuffer> DynamicWorldDepthBuffer;
    bool m_WorldCubemapNeedsFullUpdate = true;
    bool m_WorldCubemapWasActive = false;
    uint32_t m_WorldCubemapFrameCounter = 0;
    DirectX::XMFLOAT3 m_LastWorldCubemapCamPos = { 0.0f, 0.0f, 0.0f };
    DirectX::XMFLOAT3 m_WorldCubemapCaptureOrigin = { 0.0f, 0.0f, 0.0f };
    DirectX::XMFLOAT3 m_PrevWorldCubemapCaptureOrigin = { 0.0f, 0.0f, 0.0f };
    bool m_WorldCubemapOriginInitialized = false;
    int m_LastPrimaryHorizontalFace = 4;
    float m_LastWorldCubemapSunY = -2.0f;
    float m_LastWorldCubemapRain = -1.0f;
    float m_WorldCubemapBlend = 1.0f;
    DirectX::XMFLOAT3 GetDynamicWorldCubemapCaptureOrigin() const;
    float GetDynamicWorldCubemapBlend() const { return m_WorldCubemapBlend; }
    bool IsDetachedWorldCubemapCamera() const;
    void CreateDynamicWorldCubemapResources();
    void RenderDynamicWorldCubemap();
    bool RenderDynamicWorldCubemapFace( int face, GSky* sky, const DirectX::XMVECTOR* originOverride = nullptr );
    bool AreRainPuddlesActive() const;
    void DrawWindowReveals();
private:
    struct FrameGeometryCache;

    XRESULT DrawAlphaMeshList( std::vector<AlphaMeshData>& alphaMeshes,
        bool windowGlassOnly );
    bool PrepareAndBindWindMetadata( const std::vector<MeshVisualInfo*>& activeVisuals );
    void UnbindWindMetadata();
    bool GetVegetationCardCullDraw( MeshInfo* mesh, bool shadowIndices,
        D3D11VertexBuffer*& indexBuffer, unsigned int& indexCount );
    ID3D11ShaderResourceView* GetWindowGlassReplacementSRV();
    void EnsureFrameVobVisibilityCollected();
    void RebuildWindowCutoutVolumeCache();
    unsigned int UpdateAndBindWindowCutouts( bool daylightPass = false, const XMFLOAT3* pointlightOrigin = nullptr, float pointlightRange = 0.0f );
    void UnbindWindowCutouts();

    struct CachedWindowCutoutVolume {
        VobInfo* Vob = nullptr;
        WindowCutoutVolume Volume = {};
        uint32_t ThinAxis = 2;
    };

    std::vector<AlphaMeshData> m_AlphaMeshes;
    std::vector<AlphaMeshData> m_WindowAlphaMeshes;
    std::vector<VobLightInfo*> m_FrameLights;
    std::vector<VobWindMetadata> m_WindMetadataStaging;

    /** Optional per-visual wind metadata for FL11+ instanced VOB rendering. */
    std::unique_ptr<D3D11VertexBuffer> WindMetadataBuffer;
    std::unique_ptr<D3D11Texture> WindowGlassReplacementTexture;
    std::unique_ptr<D3D11ConstantBuffer> WindowCutoutConstantsBuffer;
    Microsoft::WRL::ComPtr<ID3D11Buffer> WindowRevealVertexBuffer;
    UINT WindowRevealVertexCapacity = 0;
    std::unique_ptr<D3D11Texture> WindowRevealTexture;
    bool WindowRevealTextureAttempted = false;
    std::vector<CachedWindowCutoutVolume> WindowCutoutVolumeCache;
    uint64_t WindowCutoutCacheGeneration = static_cast<uint64_t>(-1);
    std::vector<VobInfo*> m_CollectedCameraVobs;
    std::vector<SkeletalVobInfo*> m_CollectedCameraMobs;
    uint64_t m_CollectedVobWorldGeneration = static_cast<uint64_t>(-1);
public:
    std::vector<VobLightInfo*>& GetFrameLights() { return m_FrameLights; }
private:

    /** Per-frame geometry cache: culling and draw-arg building is done once per frame.
     *  The Z-prepass populates this; the lit geometry pass reuses it. */
    struct FrameGeometryCache {
        struct CachedWorldMeshDraw {
            zCTexture* Texture = nullptr;
            MeshInfo* Mesh = nullptr;
            MaterialInfo* MeshMaterialInfo = nullptr;
            float DistanceSq = 0.0f;
            bool AlphaTest = false;
        };

        /// Snapshot of a static-mesh visual and its per-frame instance data.
        /// Avoids reliance on MeshVisualInfo::Instances across shadow-map passes.
        struct CachedVobVisual {
            MeshVisualInfo* Visual = nullptr;
            std::vector<VobInstanceInfo> Instances;
            unsigned int                 StartInstanceNum = 0;
            bool                         WindowFallbackOpaque = false;
            bool                         VegetationCardCull = false;
        };

        struct SortKeyBuilder {
        public:
            uint64_t sortKey;
        public:
            uint8_t GetAlphaType() const {
                return (sortKey >> alpha_type_offset) & alpha_type_mask;
            }

            SortKeyBuilder& withAlphaType( uint8_t alphaType ) {
                sortKey = (sortKey & ~alpha_type_mask) | ((static_cast<uint64_t>(alphaType) & alpha_type_mask) << alpha_type_offset);
                return *this;
            }

            SortKeyBuilder& withTexture( uint64_t texture_id ) {
                uint64_t textureId = texture_id;
                sortKey = (sortKey & ~texture_id_mask) | ((textureId & texture_id_mask) << texture_id_offset);
                return *this;
            }

            SortKeyBuilder& withMesh( uint16_t mesh_id ) {
                sortKey = (sortKey & ~mesh_id_mask) | ((static_cast<uint64_t>(mesh_id) & mesh_id_mask) << mesh_id_offset);
                return *this;
            }

            operator uint64_t() { return sortKey; }

        private:
            static const uint64_t alpha_type_mask = 0b11ull;
            static const uint64_t alpha_type_offset = 62;

            static const uint64_t texture_id_mask = 0xFFFFFFFF;
            static const uint64_t texture_id_offset = 16;

            static const uint64_t mesh_id_mask = 0xFFFF;
            static const uint64_t mesh_id_offset = 0;
        };

        struct CachedInstancedMeshDraw {
        public:
            uint64_t sortKey;
            unsigned int VisualIndex = 0;
            MeshKey Mesh;
            MeshInfo* MeshEntry = nullptr;
            bool UseShadowIndex = false;
            bool UseShadowLodIndex = false;
        };

        bool worldMeshBuilt    = false;  ///< CollectVisibleSections + MDI arg build + buffer upload done
        bool vobVisibilityCollected = false; ///< Final camera VOB list collected once for VOBs and window cutouts
        bool vobInstancesUploaded = false; ///< CollectVisibleVobs + DynamicInstancingBuffer upload done
        bool vobWindMetadataPrepared = false; ///< Wind metadata prepared for cached vob visuals
        bool skeletalBonesUploaded = false; ///< FL11 packed skeletal bone buffers uploaded for this frame
        bool nodeAttachmentInstancesUploaded = false; ///< Main/prepass node attachment upload reused between passes

        struct CachedNodeAttachmentBatch {
            MeshInfo* mesh = nullptr;
            zCTexture* texture = nullptr;
            zCMaterial* material = nullptr;
            float materialClassMarker = 0.0f;
            unsigned int startInstance = 0;
            unsigned int instanceCount = 0;
            bool needAlpha = false;
        };

        std::vector<WorldMeshSectionInfo*> visibleSections;
        std::vector<MeshDrawRange> visibleMeshRanges;
        std::vector<D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS> drawIndirectArgs;
        std::vector<CachedWorldMeshDraw> sortedDepthWorldMeshes;
        std::vector<VobInfo*> visibleWindowVobs;
        D3D11IndirectBuffer*           MainWorldIndirectArgsBuffer = nullptr;
        D3D11VertexBuffer*             MainVobInstancingBuffer = nullptr;
        uint32_t                       MainVobInstancingBufferOffset = 0;
        std::vector<SkeletalVobInfo*>  nodeAttachmentVisOrder;
        std::vector<CachedNodeAttachmentBatch> nodeAttachmentBatches;
        D3D11VertexBuffer*             NodeAttachmentInstancingBuffer = nullptr;
        uint32_t                       NodeAttachmentInstancingBufferOffset = 0;
        std::vector<VobWindMetadata>   vobWindMetadata;
        std::vector<CachedVobVisual>    vobVisuals;
        std::vector<CachedInstancedMeshDraw> sortedInstancedMeshes;
        std::vector<SkeletalVobInfo*>   cachedMobs;
        std::vector<SkeletalVobInfo*>   visibleNpcs;

        // Bone ranges are keyed by the vob instead of by one draw-list order.
        // CSM cascades and pointlight cubes use different subsets of the same
        // animated vobs, so an order-based cache could not be reused there.
        struct CachedSkeletalBoneData {
            VS_ExConstantBuffer_SkeletalBoneRange Range = {};
            zCModel* Model = nullptr;
            BaseVisualInfo* VisualInfo = nullptr;
        };
        std::unordered_map<SkeletalVobInfo*, CachedSkeletalBoneData> skeletalBoneCache;
        std::vector<XMFLOAT4X4> skeletalBoneTransforms;
        std::vector<XMFLOAT4X4> skeletalPrevBoneTransforms;

        void Reset() {
            worldMeshBuilt      = false;
            vobVisibilityCollected = false;
            vobInstancesUploaded = false;
            vobWindMetadataPrepared = false;
            skeletalBonesUploaded = false;
            nodeAttachmentInstancesUploaded = false;
            visibleSections.clear();
            visibleMeshRanges.clear();
            drawIndirectArgs.clear();
            sortedDepthWorldMeshes.clear();
            visibleWindowVobs.clear();
            MainWorldIndirectArgsBuffer = nullptr;
            MainVobInstancingBuffer = nullptr;
            MainVobInstancingBufferOffset = 0;
            nodeAttachmentVisOrder.clear();
            nodeAttachmentBatches.clear();
            NodeAttachmentInstancingBuffer = nullptr;
            NodeAttachmentInstancingBufferOffset = 0;
            vobWindMetadata.clear();
            vobVisuals.clear();
            sortedInstancedMeshes.clear();
            cachedMobs.clear();
            visibleNpcs.clear();
            skeletalBoneCache.clear();
            skeletalBoneTransforms.clear();
            skeletalPrevBoneTransforms.clear();
        }
    };
    FrameGeometryCache m_FrameGeometryCache;

    FrameIndirectBufferPool m_MainWorldIndirectPool;
    FrameIndirectBufferPool m_ShadowWorldIndirectPool;
    FrameInstancingBufferPool m_MainVobInstancingPool;
    FrameInstancingBufferPool m_ShadowVobInstancingPool;
    FrameInstancingBufferPool m_MainNodeAttachmentInstancingPool;
    FrameInstancingBufferPool m_ShadowNodeAttachmentInstancingPool;
    FrameInstancingBufferPool m_UIVertexPool;
    FrameInstancingBufferPool m_DecalInstancingPool;

    /** Water surface indirect buffer and prepared per-frame draw batches */
    struct WaterTextureBatch {
        zCTexture* texture;
        unsigned int argsOffset;
        unsigned int drawCount;
    };
    std::unique_ptr<D3D11IndirectBuffer> WaterIndirectBuffer;
    std::vector<D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS> m_WaterDrawArgs;
    std::vector<WaterTextureBatch> m_WaterBatches;
    bool m_WaterZPrepassReady = false;

    /** FL11 packed structured buffers for skeletal skinning (shared by main and shadow stages per frame). */
    std::unique_ptr<D3D11VertexBuffer> SkeletalBoneTransformsBuffer;
    std::unique_ptr<D3D11VertexBuffer> SkeletalPrevBoneTransformsBuffer;

    /** FL11 packed structured buffers for non-reusable stages (shadow/cube/debug paths). */
    std::unique_ptr<D3D11VertexBuffer> SkeletalBoneTransformsBufferTransient;
    std::unique_ptr<D3D11VertexBuffer> SkeletalPrevBoneTransformsBufferTransient;

    /** Cached bone transforms for batched skeletal mesh drawing */
    std::vector<XMFLOAT4X4> BoneTransformCache;

    /** Constantbuffers for view-distances */
    std::unique_ptr<D3D11ConstantBuffer> InfiniteRangeConstantBuffer;
    std::unique_ptr<D3D11ConstantBuffer> OutdoorSmallVobsConstantBuffer;
    std::unique_ptr<D3D11ConstantBuffer> OutdoorVobsConstantBuffer;
    std::unique_ptr<ConstantBufferPool> PerObjectMaterialInfoPooledBuffer;
    std::unique_ptr<ConstantBufferPool> DynamicConstantBufferPool;
    bool m_DynamicCBPoolReady = false;
    std::unique_ptr<D3D11ConstantBuffer> m_FallbackMaterialCB;
    void BindPerObjectMaterialCB( UINT slot, const void* data, UINT sizeInBytes );

    /** Quads for decals/particles */
    D3D11VertexBuffer* QuadVertexBuffer;
    D3D11VertexBuffer* QuadIndexBuffer;


    /** Temporary vertex buffers */
    std::unique_ptr<D3D11VertexBuffer> TempPolysVertexBuffer;
    std::unique_ptr<D3D11VertexBuffer> TempParticlesVertexBuffer;

    /** Cached display modes */
    std::vector<DisplayModeInfo> CachedDisplayModes;
    DXGI_RATIONAL CachedRefreshRate;

    /** Low latency object handle */
    HANDLE frameLatencyWaitableObject;

    /** Last DXGI maximum frame latency configured for the swapchain */
    UINT m_ConfiguredMaximumFrameLatency;

    /** If true, we will save a screenshot after the next frame */
    bool SaveScreenshotNextFrame;

    bool m_flipWithTearing;
    bool m_swapchainflip;
    bool m_lowlatency;
    bool m_HDR;
    bool m_CompressedBackBufferSupported = false;
    bool m_SupportsR16F_UAV = false;
    bool m_SupportsTiledDeferredUAVLoad = false;
    bool m_SupportsConstantBufferNoOverwrite = true;
    bool m_SupportsConstantBufferOffsetting = true;
    bool m_isWindowActive;
    bool m_FrameNeedsJitter;
    float unionCurrentCustomFontMultiplier;

    std::unique_ptr<RenderToTextureBuffer> VelocityBuffer;
    std::unique_ptr<D3D11TemporalState> TemporalState;
    std::unique_ptr<RenderToTextureBuffer> RainExclusionMaskBuffer;
    std::unique_ptr<RenderToTextureBuffer> WaterCoverageBuffer;
    std::unique_ptr<RenderToTextureBuffer> m_FootprintTrackMaps[2];
    int m_FootprintTrackIndex = 0;
    XMFLOAT2 m_FootprintTrackOrigin = XMFLOAT2( 0.0f, 0.0f );
    bool m_FootprintTrackInitialized = false;
    bool m_FootprintTrackHasContent = false;
    float m_FootprintTrackActiveSeconds = 0.0f;
    float m_FootprintFadeAccumSeconds = 0.0f;
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_FootprintMaxBlendState;
    std::unordered_map<int, Microsoft::WRL::ComPtr<ID3D11BlendState>> m_DecalReactiveBlendStates;
    XMFLOAT4X4 m_PrevViewProjMatrix;
    
    INT2 NewResolution;
    int m_previousResolutionScalePercent;
    bool m_resizeInProgress;
    
    void CreateAndBindDefaultSampler();
};
