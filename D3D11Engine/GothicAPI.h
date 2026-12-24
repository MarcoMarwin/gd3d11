#pragma once

#include "pch.h"
#include <atomic>
#include <mutex>
#include "AlignedAllocator.h"
#include "Frustum.h"
#include "GothicGraphicsState.h"
#include "WorldConverter.h"
#include "zCTree.h"
#include "zCPolyStrip.h"
#include "zTypes.h"
#include "RenderQueue.h"
#include "RenderToTextureBuffer.h"
#include "ShaderIDs.h"
#include "BspPortalCuller.h"
#include "SpatialBVH.h"

static const char* MENU_SETTINGS_FILE = "system\\Remaster\\Settings.ini";
const float INDOOR_LIGHT_DISTANCE_SCALE_FACTOR = 0.5f;

class zCFlash;
class zCBspBase;
class zCModelPrototype;
class ShoreField;
struct ScreenSpaceLine;
struct LineVertex;

struct RndCullContext {
    RndCullContext():
    frustum({}),
    cameraPosition({0,0,0}),
    stage(RenderStage::STAGE_DRAW_UNKNOWN),
    minVobSize(0.0f),
    queue(nullptr),
    drawDistances({}),
    drawDistancesSq({}),
    drawFlags({})
    {
    }
    
    Frustum frustum;
    XMFLOAT3 cameraPosition;
    RenderStage stage;
    /** Optional shadow-caster size threshold in world units. Zero keeps regular main-view behavior. */
    float minVobSize;
    /** Non-null on the main camera pass when BspPortalCuller is active. */
    const BspPortalCuller* portalCuller = nullptr;

    RenderQueue* queue;
    
    struct
    {
        float OutdoorVobs;
        float OutdoorVobsSmall;
        float IndoorVobs;
        float VisualFX;
    } drawDistances;

    struct
    {
        float OutdoorVobs;
        float OutdoorVobsSmall;
        float IndoorVobs;
        float VisualFX;
    } drawDistancesSq;

    struct
    {
        bool DrawVOBs;
        bool DrawMobs;
        bool EnableDynamicLighting;
        bool CullVobs;
        bool CollectIndoorVobs;
        bool CollectLargeVobs;
        bool CollectSmallVobs;
        bool CollectMobs;
        bool CollectLights;
        bool SkipVobFrustumCull;
    } drawFlags;
};

enum EBspTreeCollectFlags : unsigned int {
    COLLECT_VOBS = 1 << 0,
    COLLECT_LIGHTS = 1 << 1,
    COLLECT_MOBS = 1 << 2,
    COLLECT_INDOOR_VOBS = 1 << 3,

    COLLECT_ALL_VOBS = COLLECT_VOBS | COLLECT_INDOOR_VOBS,
    
    COLLECT_MUTATE = 1 << 30,
    COLLECT_ALL_MUTATE = 0xFFFFFFFF,
    COLLECT_ALL_NO_MUTATE = COLLECT_ALL_MUTATE & ~COLLECT_MUTATE,
};

struct BspInfo {
    BspInfo() {
        NumStaticLights = 0;
        OriginalNode = nullptr;
        Front = nullptr;
        Back = nullptr;
        ExpandedBBox = {};
    }

    BspInfo( BspInfo&& other ) noexcept {
        Vobs = std::move( other.Vobs );
        IndoorVobs = std::move( other.IndoorVobs );
        SmallVobs = std::move( other.SmallVobs );
        Lights = std::move( other.Lights );
        IndoorLights = std::move( other.IndoorLights );
        Mobs = std::move( other.Mobs );
        NodePolygons = std::move( other.NodePolygons );
        SectorIds = std::move( other.SectorIds );
        NumStaticLights = other.NumStaticLights;
        OriginalNode = other.OriginalNode;
        Front = other.Front;
        Back = other.Back;
        ExpandedBBox = other.ExpandedBBox;
    }

    BspInfo( const BspInfo& ) = delete;
    BspInfo& operator=( const BspInfo& ) = delete;
    ~BspInfo() = default;

    bool IsEmpty() {
        return Vobs.empty() && IndoorVobs.empty() && SmallVobs.empty() && Lights.empty() && IndoorLights.empty();
    }

    std::vector<VobInfo*> Vobs;
    std::vector<VobInfo*> IndoorVobs;
    std::vector<VobInfo*> SmallVobs;
    std::vector<VobLightInfo*> Lights;
    std::vector<VobLightInfo*> IndoorLights;
    std::vector<SkeletalVobInfo*> Mobs;

    // This is filled in case we have loaded a custom worldmesh
    std::vector<zCPolygon*> NodePolygons;

    /** Sectors (rooms) this leaf holds polys of, as indices into BspPortalCuller's sector array. */
    std::vector<uint16_t> SectorIds;

    int NumStaticLights;

    // Original bsp-node
    zCBspBase* OriginalNode;
    BspInfo* Front;
    BspInfo* Back;
    // Union of OriginalNode->BBox3D and contained VOB/light bounds so tall VOBs
    // (e.g. trees above flat ground leaves) are not culled when looking upward.
    zTBBox3D ExpandedBBox;
};

/** Pre-built linear cache of all BSP leaf bounding boxes for SIMD-accelerated frustum culling.
 *  Stores Min/Max extents in Structure-of-Arrays layout, 32-byte aligned for AVX2 batch processing.
 *  Padded to a multiple of 8 entries with sentinel values that always fail culling tests. */
struct BspLeafLinearCache {
    VectorA32<float> MinX, MinY, MinZ;
    VectorA32<float> MaxX, MaxY, MaxZ;
    std::vector<BspInfo*> Leaves;
    uint32_t Count = 0;

    void Build( BspInfo* root );
    void Clear();
};


struct CameraReplacement {
    XMFLOAT4X4 ViewReplacement = XMFLOAT4X4( 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 );
    XMFLOAT4X4 ProjectionReplacement = XMFLOAT4X4( 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 );
    XMFLOAT3 PositionReplacement = XMFLOAT3( 0, 0, 0 );
    XMFLOAT3 LookAtReplacement = XMFLOAT3( 0, 0, 0 );
    
    Frustum frustum;
};

/** Version of this struct */
const int MATERIALINFO_VERSION = 5;
struct FootprintStamp {
    XMFLOAT3 Position = XMFLOAT3( 0.0f, 0.0f, 0.0f );
    float HeadingRadians = 0.0f;
    float Scale = 1.0f;
    float Strength = 1.0f;
    float IsRightFoot = 0.0f;
    float SurfaceY = 0.0f;
    float ProfileType = 0.0f; // 0 = boot, 1 = heavy, 2 = paw, 3 = claw2, 4 = claw3, 5 = insect
};

struct MaterialInfo {
	enum EMaterialType {
		MT_None,
		MT_Water,
		MT_Ocean,
		MT_Portal,
		MT_WaterfallFoam,
		MT_FullAlpha,
	};
	MaterialInfo() : PixelShader(static_cast<PShaderID>(0)), MaterialType(MT_None)
	{
		buffer.SpecularIntensity = 0.1f;
		buffer.SpecularPower = 60.0f;
		buffer.NormalmapStrength = 1.0f;
		buffer.DisplacementFactor = 0.35f;
		buffer.WetGroundSSRStrength = 1.0f;
		buffer.Padding0 = 0.0f;
		buffer.Padding1 = 0.0f;
		buffer.Padding2 = 0.0f; // Soft footprint surface: 0 = hard/auto, 1 = sand, 2 = static snow, -1 = force none
		buffer.Color = 0xFFFFFFFF;
	}
	~MaterialInfo() = default;
	MaterialInfo( MaterialInfo&& other ) = default;
	MaterialInfo& operator=( MaterialInfo&& ) = default;
	MaterialInfo(const MaterialInfo&) = delete;
	MaterialInfo& operator=( const MaterialInfo& ) = delete;

	void WriteToFile( const std::string& name );
	void LoadFromFile( const std::string_view name );

	struct Buffer {
		float SpecularIntensity;
		float SpecularPower;
		float NormalmapStrength;
		float DisplacementFactor;
		float WetGroundSSRStrength;
		float Padding0;
		float Padding1;
		float Padding2;
		float4 Color;

		bool operator==( const Buffer& other ) const noexcept {
			return SpecularIntensity == other.SpecularIntensity &&
				SpecularPower == other.SpecularPower &&
				NormalmapStrength == other.NormalmapStrength &&
				DisplacementFactor == other.DisplacementFactor &&
				WetGroundSSRStrength == other.WetGroundSSRStrength &&
				Padding0 == other.Padding0 &&
				Padding1 == other.Padding1 &&
				Padding2 == other.Padding2 &&
				Color == other.Color;
		}
	};
	PShaderID PixelShader;
	EMaterialType MaterialType;
	Buffer buffer;
	float SmoothNormals = 0.0f;

	bool IsSame( MaterialInfo* other ) {
		if ( other == nullptr )
			return false;
		return PixelShader == other->PixelShader
			&& MaterialType == other->MaterialType
			&& buffer == other->buffer;
	}
};
static_assert( sizeof( MaterialInfo::Buffer ) == 48 );

struct ParticleFrameData {
    unsigned char* Buffer;
    unsigned int BufferPosition;
    unsigned int BufferSize;
    unsigned int NeededSize;
};

struct PolyStripInfo {
    std::vector<ExVertexStruct> vertices;
    zCMaterial* material = nullptr;
    zCVob* vob = nullptr;
    float alphaScale = 1.0f;
    float rgbScale = 1.0f;
};

/** Class used to communicate between Gothic and the Engine */
class zCPolygon;
class zCTexture;
class zCParticleFX;
class zCVisual;
class GSky;
class GMesh;
class zCBspBase;
class GInventory;
class zCVobLight;
class MyDirectDrawSurface7;
class zCMorphMesh;
class zCDecal;

struct WaterDisplacementWake {
    zCVob* Owner = nullptr;
    XMFLOAT3 Position = XMFLOAT3( 0.0f, 0.0f, 0.0f );
    XMFLOAT3 Velocity = XMFLOAT3( 0.0f, 0.0f, 0.0f );
    float Strength = 0.0f;
    float Mode = 0.0f; // 0 = swimming, 1 = wading
    float Age = 0.0f; // seconds since this individual wave was emitted
};

class GothicAPI {
    friend struct MaterialInfo;
public:
    GothicAPI();
    ~GothicAPI();

    /** Call to OnRemoveVob(all skeletal vobs) and OnAddVob(all skeletal vobs) in case of invisibility */
    void ReloadVobs();
    /** Call to OnRemoveVob(player) and OnAddVob(player) in case of invisibility */
    void ReloadPlayerVob();

    inline const std::string& GetGameName() const { return m_gameName; }
    inline void SetGameName( std::string value ) { m_gameName = std::move(value); }

    /** Called when the game starts */
    void OnGameStart();

    /** Called when the window got set */
    void OnSetWindow( HWND hWnd );

    /** Message-Callback for the main window */
    LRESULT OnWindowMessage( HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam );

    /** Sends a message to the original gothic-window */
    void SendMessageToGameWindow( UINT msg, WPARAM wParam, LPARAM lParam );

    /** Called when the game is about to load a new level */
    void OnLoadWorld( const std::string& levelName, int loadMode );

    /** Called when the game loaded a new level */
    void OnGeometryLoaded( zCBspTree* tree );

    /** Called when the game is done loading the world */
    void OnWorldLoaded();

    /** Loads optional per-mod and per-world environment settings. */
    void LoadRendererWorldSettings( GothicRendererSettings& s );
    void LoadRendererWorldSettings( GothicRendererSettings& s, const char* iniFile );
    void LoadRendererGlobalSettings( GothicRendererSettings& s, const char* iniFile );

    /** Persists the global F11 settings. */
    void SaveRendererGlobalSettings( const GothicRendererSettings& s, const char* iniFile );

    /** Called to update the multi thread resource manager state */
    void UpdateMTResourceManager();

    /** Called to update the compress backbuffer state */
    void UpdateCompressBackBuffer();

    /** Called to update the texture quality */
    void UpdateTextureMaxSize();

    /** Called to update the world, before rendering */
    void OnWorldUpdate();

    /** Called when a VOB got added to the BSP-Tree or the world */
    void OnAddVob( zCVob* vob, zCWorld* world );

    /** Called when a VOB got removed from the world */
    void OnRemovedVob( zCVob* vob, zCWorld* world );

    /** Called on a SetVisual-Call of a vob */
    void OnSetVisual( zCVob* vob );

    /** Called when a material got removed */
    void OnMaterialDeleted( zCMaterial* mat );

    /** Called when a particle system got removed */
    void OnParticleFXDeleted( zCParticleFX* pfx );

    /** Called when a visual got removed */
    void OnVisualDeleted( zCVisual* visual );

    /** Called when a vob moved */
    void OnVobMoved( zCVob* vob );

    /** Called when a material got removed */
    void OnMaterialCreated( zCMaterial* mat );

    /** Returns the GraphicsState */
    GothicRendererState& GetRendererState();

    /** Returns in which directory we started in */
    const std::string& GetStartDirectory();

    /** Draws the world-mesh */
    void DrawWorldMeshNaive();

    /** Draws a skeletal mesh-vob */
    void DrawSkeletalMeshVob( SkeletalVobInfo* vi, float distance, bool updateState = true );

    void DrawSkeletalMeshVob_Layered( SkeletalVobInfo* vi, float distance, bool updateState = true );

    void DrawTransparencyVobs();
    void DrawSkeletalVN();

    /** Draws the inventory */
    void DrawInventory( zCWorld* world, zCCamera& camera );

    /** Draws a morphmesh */
    void DrawMorphMesh( zCMorphMesh* msh, std::map<zCMaterial*, std::vector<MeshInfo*>>& meshes,
        float materialClassMarker = 0.0f, const zCVob* sourceVob = nullptr );
    void DrawMorphMesh_Layered( zCMorphMesh* msh, std::map<zCMaterial*, std::vector<MeshInfo*>>& meshes );

    /** Locks the resource CriticalSection */
    void EnterResourceCriticalSection();

    /** Unlocks the resource CriticalSection */
    void LeaveResourceCriticalSection();

    /** Draws a MeshInfo */
    void DrawMeshInfo( zCMaterial* mat, MeshInfo* msh );
    void DrawMeshInfo_Layered( zCMaterial* mat, MeshInfo* msh );

    /** Draws a zCParticleFX */
    void DrawParticleFX( zCVob* source, zCParticleFX* fx, ParticleFrameData& data );


    /** Gets a list of visible decals */
    void GetVisibleDecalList( std::vector<zCVob*>& decals );

    /** Returns a list of visible particle-effects */
    void GetVisibleParticleEffectsList( std::vector<zCVob*>& pfxList );

    /** Sets the Projection matrix */
    void XM_CALLCONV SetProjTransformXM( const XMMATRIX proj );

    /** Gets the Projection matrix */
    XMFLOAT4X4 GetProjTransform();

    /** Sets the world matrix */
    void XM_CALLCONV  SetWorldTransformXM( XMMATRIX world, bool transpose = false );


    /** Sets the world matrix */
    void XM_CALLCONV SetViewTransformXM( XMMATRIX view, bool transpose = false );

    /** Sets the world matrix */
    void SetViewTransform( const XMFLOAT4X4& view, bool transpose = false );

    /** Sets the world matrix */
    void SetWorldViewTransform( const XMFLOAT4X4& world, const XMFLOAT4X4& view );

    /** Sets the world matrix */
    void XM_CALLCONV SetWorldViewTransform( XMMATRIX world, CXMMATRIX view );

    /** Sets the world matrix */
    void ResetWorldTransform();

    /** Gets if player is NOT in dialog */
    int DialogFinished();

    /** Sets the world matrix */
    void ResetViewTransform();

    /** Debugging */
    void DrawTriangle( float3 pos );

    /** Add particle effect */
    void AddParticleEffect( zCVob* vob );

    /** Destroy particle effect */
    void DestroyParticleEffect( zCVob* vob );

    /** Removes the given quadmark */
    void RemoveQuadMark( zCQuadMark* mark );

    /** Returns wether the camera is underwater or not */
    bool IsUnderWater();

    /** Returns true if the camera is underwater and writes the water surface Y above it. */
    bool GetWaterSurfaceHeightAtCamera( float& outWaterY );

    /** Returns the quadmark info for the given mark. Creates a new one if needed. */
    QuadMarkInfo* GetQuadMarkInfo( zCQuadMark* mark );

    /** Returns all quad marks */
    const std::unordered_map<zCQuadMark*, QuadMarkInfo>& GetQuadMarks();

    /** Add new zCFlash object */
    void AddFlash( zCFlash* flash, zCVob* vob );

    /** Remove zCFlash object */
    void RemoveFlash( zCFlash* flash );

    /** Add this frame thunder poly strip */
    void AddThunderPolyStrip( zCPolyStrip* polyStrip );

    /** Returns the loaded sections */
    std::map<int, std::map<int, WorldMeshSectionInfo>>& GetWorldSections();

    /** Returns the baked shoreline field for coastal waves and foam */
    ShoreField* GetShoreField();

    /** Returns the wrapped world mesh */
    MeshInfo* GetWrappedWorldMesh();

    /** Returns the loaded skeletal mesh vobs */
    std::vector<SkeletalVobInfo*>& GetSkeletalMeshVobs();
    std::vector<SkeletalVobInfo*>& GetAnimatedSkeletalMeshVobs();
    std::vector<SkeletalVobInfo*>& GetPointlightAnimatedSkeletalMeshVobs();
    std::vector<VobInfo*>& GetPointlightAnimatedVobCasters();
    std::vector<VobInfo*>& GetDynamicallyAddedVobs();

    /** Returns the current cameraposition */
    XMFLOAT3 GetCameraPosition();
    FXMVECTOR XM_CALLCONV GetCameraPositionXM();
    zTCam_ClipType GetCameraBBox3DInFrustum(const zTBBox3D& box, int clipFlags = EGothicCullFlags::CullAll);
    zTCam_ClipType GetCameraBBox3DInFrustum(const zCVob* vob, int clipFlags, bool isLocalCamera);

    /** Returns the view matrix */
    void GetViewMatrix( XMFLOAT4X4* view );
    XMMATRIX XM_CALLCONV GetViewMatrixXM();

    /** Returns the view matrix */
    void GetInverseViewMatrixXM( XMFLOAT4X4* invView );

    /** Returns the projection-matrix */
    XMFLOAT4X4& GetProjectionMatrix();

    /** Unprojects a pixel-position on the screen */
    void XM_CALLCONV UnprojectXM(float2 p, XMVECTOR& worldPos, XMVECTOR& worldDir);

    /** Unprojects the current cursor, returns it's direction in world-space */
    XMVECTOR XM_CALLCONV UnprojectCursorXM();

    /** Traces the worldmesh and returns the hit-location */
    bool TraceWorldMesh( const XMFLOAT3& origin, const XMFLOAT3& dir, XMFLOAT3& hit, std::string* hitTextureName = nullptr, XMFLOAT3* hitTriangle = nullptr, MeshInfo** hitMesh = nullptr, zCMaterial** hitMaterial = nullptr, bool* hitTriangleIndoor = nullptr, bool useSectionBVH = false );

    /** Traces vobs with static mesh visual */
    VobInfo* TraceStaticMeshVobsBB( const XMFLOAT3& origin, const XMFLOAT3& dir, XMFLOAT3& hit, zCMaterial** hitMaterial = nullptr );
    SkeletalVobInfo* TraceSkeletalMeshVobsBB( const XMFLOAT3& origin, const XMFLOAT3& dir, XMFLOAT3& hit );

    /** Traces a visual info. Returns -1 if not hit, distance otherwise */
    float TraceVisualInfo( const XMFLOAT3& origin, const XMFLOAT3& dir, BaseVisualInfo* visual, zCMaterial** hitMaterial = nullptr );

    /** Returns the GSky-Object */
    GSky* GetSky() const;

    /** Returns the far Z */
    float GetFarZ();

    /** Returns the fog-color */
    FXMVECTOR GetFogColor();

    /** Returns true if the game is overwriting the fog color with a fog-zone */
    float GetFogOverride();

    /** Returns the inventory */
    GInventory* GetInventory();

    /** Returns if the material is currently active */
    bool IsMaterialActive( zCMaterial* mat );

    /** Sets the current input state. Keeps an internal count of how many times it was disabled. */
    void SetEnableGothicInput( bool value );

    /** Returns the midpoint of the current world */
    WorldInfo* GetLoadedWorldInfo() { return LoadedWorldInfo.get(); }
    /** True only after the world VOB/BSP caches have been published completely. */
    bool IsWorldRenderCacheReady() const {
        return WorldRenderCacheReady.load( std::memory_order_acquire );
    }

    /** Returns wether the camera is indoor or not */
    bool IsCameraIndoor();

    /** Returns gothics fps-counter */
    int GetFramesPerSecond();

    /** Returns true, if the game was paused */
    bool IsGamePaused();

    /** Returns true while an in-game menu holds the game paused */
    bool IsIngameMenuPaused();

    /** Checks if a game is being saved now */
    bool IsSavingGameNow();

    /** Checks if a game is being saved or loaded now */
    bool IsInSavingLoadingState();

    /** Returns total time */
    float GetTotalTime();

    /** Returns total time DWORD */
    DWORD GetTotalTimeDW();

    /** Returns the current frame time */
    float GetFrameTimeSec();

    /** Returns global time */
    float GetTimeSeconds();

    /** Builds the static mesh instancing cache */
    void BuildStaticMeshInstancingCache();

    /** Draws the AABB for the BSP-Tree using the line renderer*/
    void DebugDrawBSPTree();

    /** Recursive helper function to draw the BSP-Tree */
    void DebugDrawTreeNode( zCBspBase* base, zTBBox3D boxCell, int clipFlags = 63 );

    /** Draws particles, in a simple way */
    void DrawParticlesSimple(
        RenderToTextureBuffer* bufferParticleColor,
        RenderToTextureBuffer* bufferParticleDistortion,
        RenderToTextureBuffer* bufferParticleReactiveMask = nullptr,
        RenderToTextureBuffer* bufferWaterfallColor = nullptr);

    /** Prepares poly strips for feeding into renderer (weapon and effect trails) */
    void CalcPolyStripMeshes();
    void CalcFlashMeshes();
    void CapturePolyStripPoly( zCPolygon* poly );
    bool IsCapturingPolyStripPolys() const { return CapturingPolyStripPolys; }

    /** Moves the given vob from a BSP-Node to the dynamic vob list */
    void MoveVobFromBspToDynamic( VobInfo* vob );
    void MoveVobFromBspToDynamic( SkeletalVobInfo* vob );

    std::vector<VobInfo*>::iterator MoveVobFromBspToDynamic( VobInfo* vob, std::vector<VobInfo*>* source );

    /** Collects vobs using gothics BSP-Tree */
    void CollectVisibleVobs(
        std::vector<VobInfo*>& vobs,
        std::vector<VobLightInfo*>& lights,
        std::vector<SkeletalVobInfo*>& mobs,
        EGothicCullFlags cullFlags = EGothicCullFlags::CullAll,
        EBspTreeCollectFlags collectFlags = EBspTreeCollectFlags::COLLECT_ALL_MUTATE,
        bool skipVobFrustumCull = false);

    void CollectVisibleVobs( const RndCullContext& ctx );

    /** Collects visible sections from the current camera perspective */
    void CollectVisibleSections( std::vector<WorldMeshSectionInfo*>& sections,
        const Frustum* queryFrustum = nullptr,
        bool useSectionRadiusFilter = true );

    /** Returns whether a world mesh intersects the given frustum (true when no bounds are available). */
    bool IsWorldMeshVisibleInFrustum( const WorldMeshInfo* mesh, const Frustum& frustum ) const;

    /** Builds our BspTreeVobMap */
    void BuildBspVobMapCache();

    /** Resolves pointlight-shadow eligibility. */
    void ConfigurePointlightShadowSource( VobLightInfo* lightInfo ) const;

    /** Resolves flame and parent-VOB pointlight associations. */
    void ConfigureAllPointlightShadowSources();
    void ConfigureCityWindows();

    /** Returns the new node from tha base node */
    BspInfo* GetNewBspNode( zCBspBase* base );

    /** Returns our bsp-root-node */
    BspInfo* GetNewRootNode();

    /** Sets/Gets the far-plane */
    void SetFarPlane( float value );
    float GetFarPlane();

    /** Sets/Gets the far-plane */
    void SetNearPlane( float value );
    float GetNearPlane();

    /** Reloads all textures */
    void ReloadTextures();

    /** Returns true if the given string can be found in the commandline */
    bool HasCommandlineParameter( const std::string& param );

    /** Gets the int-param from the ini. String must be UPPERCASE. */
    int GetIntParamFromConfig( const std::string& param );

    /** Sets the given int param into the internal ini-cache. That does not set the actual value for the game! */
    void SetIntParamFromConfig( const std::string& param, int value );

    /** Resets the object, like at level load */
    void ResetWorld();

    /** Resets only the vobs */
    void ResetVobs();

    /** Releases pointlight shadow resources. */
    void ReleasePointlightShadowResources();

    /** Releases renderer-owned pointlights and shadows. */
    void ReleasePointlightResources();

    /** Get material by texture name */
    zCMaterial* GetMaterialByTextureName( const std::string& name );
    void GetMaterialListByTextureName( const std::string& name, std::list<zCMaterial*>& list );

    /** Returns the time since the last frame */
    float GetDeltaTime();

    /** If this returns true, the property holds the name of the currently bound texture. If that is the case, any MyDirectDrawSurfaces should not bind themselfes
        to the pipeline, but rather check if there are additional textures to load */
    bool IsInTextureTestBindMode( std::string& currentBoundTexture );

    /** Sets the current texture test bind mode status */
    void SetTextureTestBindMode( bool enable, const std::string& currentTexture );

    /** Sets the CameraReplacementPtr */
    void SetCameraReplacementPtr( CameraReplacement* ptr ) { CameraReplacementPtr = ptr; }
    CameraReplacement* GetCameraReplacementPtr() const { return CameraReplacementPtr; }

    /** Lets Gothic draw its sky */
    void DrawSkyGothicOriginal();

    /** Reset's the material info that were previously gathered */
    void ResetMaterialInfo();

    /** Returns the material info associated with the given material */
    MaterialInfo* GetMaterialInfoFrom( zCTexture* tex );
    MaterialInfo* GetMaterialInfoFrom( zCTexture* tex, const std::string_view textureName );

    /** Adds a surface */
    void AddSurface( const std::string& name, MyDirectDrawSurface7* surface );

    /** Gets a surface by texturename */
    MyDirectDrawSurface7* GetSurface( const std::string& name );

    /** Removes a surface */
    void RemoveSurface( MyDirectDrawSurface7* surface );

    /** Loads missing normal/FX/displacement maps for already resident surfaces when Surface Detail is enabled live. */
    void ReloadSurfaceDetailMaps();

    /** Returns true if any normalmaps are resident or found in the replacement search roots. */
    bool HasAvailableNormalmaps();
    void RefreshAvailableNormalmapsCache();

    /** Returns a texture from the given surface */
    zCTexture* GetTextureBySurface( MyDirectDrawSurface7* surface );

    /** Resets all vob-stats drawn this frame */
    void ResetVobFrameStats();

    /** Sets the currently bound texture */
    void SetBoundTexture( int idx, zCTexture* tex );
    zCTexture* GetBoundTexture( int idx );

    /** Returns gothics output window */
    HWND GetOutputWindow() { return OutputWindow; }

    /** Teleports the player to the given location */
    void SetPlayerPosition( const XMFLOAT3& pos );

    /** Returns the player-vob */
    zCVob* GetPlayerVob();

    /** Collects nearby NPC positions for local vegetation interaction. */
    size_t CollectNearbyNpcInteractionPositions( const XMFLOAT3& center, float maxDistanceWorld, size_t maxCount, float4* outPositions );

    /** Updates the small set of active water-displacement wakes. */
    void UpdateWaterDisplacement();

    /** Returns the wakes prepared for the current frame's water shader. */
    const std::vector<WaterDisplacementWake>& GetWaterDisplacementWakes() const { return WaterDisplacementWakes; }

    /** Tracks player and nearby NPC footsteps on snow and sand surfaces. */
    void UpdateFootprints();

    /** Moves pending footprint stamps produced this frame out to the renderer. */
    std::vector<FootprintStamp> ConsumePendingFootprints( bool& outResetTrackMap ) {
        outResetTrackMap = FootprintResetPending;
        FootprintResetPending = false;
        std::vector<FootprintStamp> stamps;
        stamps.swap( PendingFootprintStamps );
        return stamps;
    }

    /** Returns the map of static mesh visuals */
    const gtl::flat_hash_map<zCProgMeshProto*, MeshVisualInfo*>& GetStaticMeshVisuals() { return StaticMeshVisuals; }

    /** Returns all registered VOB instances grouped by their Gothic visual. */
    const gtl::flat_hash_map<zCVisual*, std::vector<BaseVobInfo*>>& GetVobsByVisual() const { return VobsByVisual; }

    /** Changes whenever static city-window pointers or configuration change. */
    uint64_t GetCityWindowConfigurationGeneration() const { return CityWindowConfigurationGeneration; }

    /** Returns the collection of PolyStrip meshes infos */
    const std::map<zCTexture*, PolyStripInfo>& GetPolyStripInfos() { return PolyStripInfos; };

    /** Returns the main-thread id */
    DWORD GetMainThreadID();

    /** Returns the current cursor position, in pixels */
    POINT GetCursorPosition();

    /** Returns whether Gothic's outdoor sky controller is currently set to snow weather. */
    bool IsSnowWeather() const;

    /** Advances smooth rain/snow crossfade and progressive snow accumulation for the current frame. */
    void UpdatePrecipitationState();

    /** Submits async RainShadowmap exposure probes for active NPCs/monsters and updates snow/drying state. */
    void SubmitActorExposureResults( zCVob* const* vobs, const float* exposures, size_t count );
    void CollectActorWeatherProbes( std::vector<zCVob*>& outVobs, std::vector<DirectX::XMFLOAT4>& outProbes, size_t maxCount );
    void GetActorWeatherState( const zCVob* vob, float& outSnowCover, float& outWetness ) const;
    bool HasActiveActorWeather() const;

    /** Returns the current precipitation weight of the rain-fx (including snow). The bigger value of ours and gothics is returned. */
    float GetRainFXWeight();

    /** Returns only liquid rain intensity, smoothly crossfading during rain/snow transitions. */
    float GetLiquidRainFXWeight();

    /** Returns only falling snow intensity, smoothly crossfading during rain/snow transitions. */
    float GetSnowFXWeight();

    /** Returns the smooth precipitation crossfade blend (0 = rain, 1 = snow). */
    float GetSnowWeatherBlend() const { return SnowWeatherBlend; }

    /** Returns the progressive ground snow cover accumulation [0..1] when snow cover is enabled. */
    float GetSnowAccumulation() const {
        if ( !RendererState.RendererSettings.GetEffectiveSnowAccumulation() ) {
            return 0.0f;
        }
        return RendererState.RendererSettings.GetEffectivePermanentSnowCover() ? 1.0f : SnowAccumulation;
    }

    /** Returns smooth post-rain/post-snow visibility fade [0..1] for distant low clouds. */
    float GetDynamicCloudVisibility() const { return DynamicCloudRecoveryFade; }

    /** Monotonic serial incremented when console time jumps reset weather state. */
    uint32_t GetWeatherTimeJumpSerial() const { return WeatherTimeJumpSerial; }

    /** Monotonic serial incremented on world/save loads so render caches invalidate cleanly. */
    uint32_t GetWorldLoadSerial() const { return WorldLoadSerial; }

/** Returns the wetness of the scene. Lasts longer than RainFXWeight */
float GetSceneWetness();
/** Returns the slowly accumulated wetness used only for procedural puddle formation when enabled. */
float GetPuddleAccumulation() const
{
    return RendererState.RendererSettings.GetEffectiveRainPuddles() ? PuddleAccumulation : 0.0f;
}

    /** Saves the users settings from the menu */
    XRESULT SaveMenuSettings( const std::string& file );

    /** Loads the users settings from the menu */
    XRESULT LoadMenuSettings( const std::string& file );

    /** Adds a staging texture to the list of the staging textures for this frame */
    void AddStagingTexture( UINT mip, ID3D11Texture2D* stagingTexture, ID3D11Texture2D* texture );

    /** Gets a list of the staging textures for this frame */
    std::list<std::pair<std::pair<UINT, ID3D11Texture2D*>, ID3D11Texture2D*>>& GetStagingTextures() {return FrameStagingTextures;}

    /** Adds a mip map generation deferred command */
    void AddMipMapGeneration( D3D11Texture* texture );

    /** Removes any pending deferred commands referencing a destroyed texture */
    void RemovePendingTextureCommands( D3D11Texture* texture );

    /** Gets a list of the mip map generation commands for this frame */
    std::list<D3D11Texture*>& GetMipMapGeneration() {return FrameMipMapGenerations;}

    /** Adds a texture to the list of the loaded textures for this frame */
    void AddFrameLoadedTexture( MyDirectDrawSurface7* srf );

    /** Sets loaded textures of this frame ready */
    void SetFrameProcessedTexturesReady();

    /** Returns if the given vob is registered in the world */
    SkeletalVobInfo* GetSkeletalVobByVob( zCVob* vob );

    /** Returns the frame particle info collected from all DrawParticleFX-Calls */
    std::map<ParticleBatchKey, ParticleRenderInfo>& GetFrameParticleInfo();
    /** Returns whether this frame contains visible waterfall particle instances. */
    bool HasFrameWaterfallParticles() const { return FrameHasWaterfallParticles; }

    /** Checks if the normalmaps are there */
    bool CheckNormalmapFilesOld();

    /** Returns the gamma value from the ingame menu */
    float GetGammaValue();

    /** Returns the brightness value from the ingame menu */
    float GetBrightnessValue();

    /** Returns the saturation value from the ingame menu */
    float GetSaturationValue();

    /** Returns the sections intersecting the given boundingboxes */
    void GetIntersectingSections( const XMFLOAT3& min, const XMFLOAT3& max, std::vector<WorldMeshSectionInfo*>& sections );

    /** Generates zCPolygons for the loaded sections */
    void CreatezCPolygonsForSections();

    /** Collects polygons in the given AABB */
    void CollectPolygonsInAABB( const zTBBox3D& bbox, zCPolygon**& polyList, int& numFound );

    /** Loads the data out of a zCModel and stores it in the cache */
    SkeletalMeshVisualInfo* LoadzCModelData( zCModel* model );
    SkeletalMeshVisualInfo* LoadzCModelData( oCNPC* npc );

    /** Returns lowest lod of zCModel polys */
    int GetLowestLODNumPolys_SkeletalMesh( zCModel* model );
    float3* GetLowestLODPoly_SkeletalMesh( zCModel* model, const int polyId, float3*& polyNormal );

    /** Prints a message to the screen for the given amount of time */
    void PrintMessageTimed( const INT2& position, const std::string& strMessage, float time = 3000.0f, DWORD color = 0xFFFFFFFF );

    /** Returns whether the renderer UI uses German localization. */
    bool IsGermanMenuLanguage();

    /** Prints information about the mod to the screen for a couple of seconds */
    void PrintModInfo();

    /** Reset gothic render states so the engine will set them anew */
    void ResetRenderStates();

    void SetCanClearVobsByVisual( bool enabled = true ) {
        _canClearVobsByVisual = enabled;
    }

    /** Collects visible world mesh cluster ranges sorted/merged per WorldMeshInfo. */
    bool CollectVisibleMeshRanges( const Frustum& frustum,
        bool useSectionRadiusFilter,
        std::vector<MeshDrawRange>& outRanges,
        bool merge = true );

    BspPortalCuller& GetPortalCuller() { return PortalCuller; }
    const BspPortalCuller& GetPortalCuller() const { return PortalCuller; }
    bool AreSunShadowsFullyOccluded() const;

    /** Get sky timescale variable */
    float GetSkyTimeScale();
    
    static void ProcessVobAnimation( zCVob* vob, zTAnimationMode aniMode, VobInstanceInfo& vobInstance );

private:
    struct WorldMeshClusterRef {
        static constexpr uint32_t WHOLE_MESH_CLUSTER = UINT32_MAX;
        DirectX::BoundingBox Bounds = {};
        DirectX::XMFLOAT3 Center = {};
        WorldMeshInfo* Mesh = nullptr;
        MeshKey Key{};
        uint32_t ClusterIndex = WHOLE_MESH_CLUSTER;
    };

    void BuildWorldMeshClusterBVH();
    void ClearWorldMeshClusterBVH();

    struct WorldSectionBVHNode {
        DirectX::BoundingBox Bounds = {};
        uint32_t LeftChild = 0;
        uint32_t RightChild = 0;
        uint32_t LeafStart = 0;
        uint32_t LeafCount = 0;

        bool IsLeaf() const { return LeafCount > 0; }
    };

    void BuildWorldSectionBVH();
    void ClearWorldSectionBVH();
    void QueryWorldSectionBVH( const Frustum& frustum,
        std::vector<WorldMeshSectionInfo*>& sections,
        bool useSectionRadiusFilter,
        bool useLegacyCameraFrustum,
        bool useAabbDistanceFilter );
    bool UseWorldSectionBVH() const;
    zCTexture* GetParticleLightingTextureReplacement(
        zCTexture* texture, bool* replacementRequired = nullptr );

    /** Collects polygons in the given AABB */
    void CollectPolygonsInAABBRec( BspInfo* base, const zTBBox3D& bbox, std::vector<zCPolygon*>& list );

    /** Cleans empty BSPNodes */
    void CleanBSPNodes();


    /** Helper function for going through the bsp-tree */
    void BuildBspVobMapCacheHelper( zCBspBase* base );
    void BuildBspLeafLinearCache();

    struct UnderwaterBubble {
        XMFLOAT3 Position = XMFLOAT3( 0.0f, 0.0f, 0.0f );
        XMFLOAT3 Velocity = XMFLOAT3( 0.0f, 0.0f, 0.0f );
        float Radius = 1.5f;
        float Age = 0.0f;
        float MaxAge = 2.0f;
        float SurfaceY = 0.0f;
        float Phase = 0.0f;
    };

    void AddWaterDisplacementWake(
        zCVob* owner,
        const XMFLOAT3& position, const XMFLOAT3& velocity,
        float strength, float mode, float age );
    const std::vector<UnderwaterBubble>& GetUnderwaterBubbles() const { return UnderwaterBubbles; }

    /** Puts the custom-polygons into the bsp-tree */
    void PutCustomPolygonsIntoBspTree();
    void PutCustomPolygonsIntoBspTreeRec( BspInfo* base );

    /** Hooked Window-Proc from the game */
    static LRESULT CALLBACK GothicWndProc( HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam );

    /** Goes through the given zCTree and registeres all found vobs */
    void TraverseVobTree( zCTree<zCVob>* tree );

    /** Goes through the given zCTree and calls handler for each found vob */
    void TraverseVobTree( zCTree<zCVob>* tree , std::function<void( zCVob* )> handler);

    /** Saved Graphics state */
    GothicRendererState RendererState;

    /** Loaded world mitpoint */
    std::unique_ptr<WorldInfo> LoadedWorldInfo;

    /** Currently bound textures from gothic */
    zCTexture* BoundTextures[8];

    std::map<ParticleBatchKey, std::vector<ParticleInstanceInfo>> FrameParticles;
    std::map<ParticleBatchKey, ParticleRenderInfo> FrameParticleInfo;
    bool FrameHasWaterfallParticles = false;

    /** Loaded game sections */
    std::map<int, std::map<int, WorldMeshSectionInfo>> WorldSections;
    std::vector<WorldSectionBVHNode> WorldSectionBVHNodes;
    std::vector<WorldMeshSectionInfo*> WorldSectionBVHSections;
    bool WorldSectionBVHValid = false;
    SpatialBVH::BuildResult<WorldMeshClusterRef> WorldMeshClusterTree;
    BspPortalCuller PortalCuller;
    MeshInfo* WrappedWorldMesh;
    std::unique_ptr<ShoreField> ShoreFieldData;
    bool ShoreFieldBaked = false;

    /** List of vobs with skeletal meshes (Having a zCModel-Visual) */
    std::vector<SkeletalVobInfo*> SkeletalMeshVobs;
    std::vector<SkeletalVobInfo*> AnimatedSkeletalVobs;
    // Pointlight animated skeletal casters include initially loaded NPCs and
    // skeletal VOBs attached to NPCs, even while they are inside the BSP.
    std::vector<SkeletalVobInfo*> PointlightAnimatedSkeletalVobs;
    // Ordinary VOB items attached to NPCs, such as held tools, need the same
    // dynamic pointlight pass but are not skeletal mesh entries.
    std::vector<VobInfo*> PointlightAnimatedVobCasters;
    std::vector<TransparencyVobInfo> TransparencyVobs;
    std::vector<SkeletalVobInfo*> VNSkeletalVobs;

    /** List of Vobs having a zCParticleFX-Visual */
    std::vector<zCVob*> ParticleEffectVobs;
    std::vector<zCVob*> DecalVobs;
    std::unordered_map<zCVob*, std::string> tempParticleNames;

    struct WaterDisplacementActorState {
        XMFLOAT3 Position = XMFLOAT3( 0.0f, 0.0f, 0.0f );
        XMFLOAT3 Velocity = XMFLOAT3( 0.0f, 0.0f, 0.0f );
        float Speed = 0.0f;
        float WakeStrength = 0.0f;
        float WakeMode = 0.0f;
        float WakeEmitTimer = 0.0f;
        float TreadEmitTimer = 0.0f;
        float BubbleEmitTimer = 0.0f;
        float FallVelocityY = 0.0f;
        bool Initialized = false;
        bool WakeMoving = false;
        bool WasActiveInWater = false;
        uint64_t LastSeenUpdate = 0;
    };

    std::vector<WaterDisplacementWake> WaterDisplacementWakes;
    std::vector<UnderwaterBubble> UnderwaterBubbles;
    std::unordered_map<zCVob*, WaterDisplacementActorState> WaterDisplacementActors;
    uint64_t WaterDisplacementUpdateSerial = 0;
    DWORD WaterDisplacementLastFrame = ~DWORD( 0 );

    struct FootprintActorState {
        XMFLOAT3 Position = XMFLOAT3( 0.0f, 0.0f, 0.0f );
        float StepAccumulated = 0.0f;
        bool Initialized = false;
        bool NextRightFoot = false;
        uint64_t LastSeenUpdate = 0;
        const void* CachedVisual = nullptr;
        std::string CachedVisualKey;
        float ProfileType = 0.0f;
        float PrintScale = 1.0f;
        float LateralSpread = 12.0f;
        float StepWalk = 74.0f;
        float StepSneak = 56.0f;
        float StepSprint = 98.0f;
        float StrengthScale = 1.0f;
        float FootOutwardAngle = 0.0f;
        float FrontFootOutwardAngle = 0.0f;
        bool PrintsEnabled = true;
        float PrevDirX = 0.0f;
        float PrevDirZ = 0.0f;
        bool HasPrevDir = false;
        bool WasMoving = false;
        int LastBodyState = -1;
        bool TrackFrontLegs = false;
        struct LimbPairState {
            int LeftNodeIndex = -1;
            int RightNodeIndex = -1;
            bool LeftPlanted = false;
            bool RightPlanted = false;
            float PrevLeftRelY = 0.0f;
            float PrevRightRelY = 0.0f;
            bool LeftDescending = false;
            bool RightDescending = false;
            bool HasSample = false;
            float MinObservedRelY = 0.0f;

            void ResetSample() {
                LeftPlanted = false;
                RightPlanted = false;
                LeftDescending = false;
                RightDescending = false;
                HasSample = false;
            }
        };
        LimbPairState RearLegs;
        LimbPairState FrontLegs;
        bool FootNodesSearched = false;
        bool WasStrafing = false;
        bool WasAirborne = false;
        int LastStampedFoot = -1;
    };

    std::vector<FootprintStamp> PendingFootprintStamps;
    std::unordered_map<zCVob*, FootprintActorState> FootprintActors;
    uint64_t FootprintUpdateSerial = 0;
    DWORD FootprintLastFrame = ~DWORD( 0 );
    bool FootprintResetPending = false;

    /** List of Meshes derived from a zCParticleFX-Visual */
    std::unordered_map<zCVob*, MeshVisualInfo*> ParticleEffectProgMeshes;

    /** Poly strip Visuals */
    std::set<zCPolyStrip*> PolyStripVisuals;
    std::set<zCPolyStrip*> WeaponPolyStripVisuals;

    /** Flash Visuals */
    std::unordered_map<zCFlash*, zCVob*> FlashVisuals;
    std::vector<zCPolyStrip*> FrameThunderPolyStrips;

    /** Set of Materials */
    std::set<zCMaterial*> LoadedMaterials;

    /** List of meshes rendered for this frame */
    std::set<MeshVisualInfo*> FrameMeshInstances;

    /** Map for static mesh visuals */
    gtl::flat_hash_map<zCProgMeshProto*, MeshVisualInfo*> StaticMeshVisuals;

    /** Collection of poly strip infos (includes mesh and material data) */
    std::map<zCTexture*, PolyStripInfo> PolyStripInfos;
    bool CapturingPolyStripPolys = false;
    float ActivePolyStripAlphaScale = 1.0f;
    float ActivePolyStripRgbScale = 1.0f;

    /** Map for skeletal mesh visuals */
    gtl::flat_hash_map<std::string, SkeletalMeshVisualInfo*> SkeletalMeshVisuals;
    gtl::flat_hash_map<oCNPC*, SkeletalMeshVisualInfo*> SkeletalMeshNpcs;

    /** Set of all vobs we registered by now */
    gtl::flat_hash_set<zCVob*> RegisteredVobs;

    /** List of dynamically added vobs */
    std::vector<VobInfo*> DynamicallyAddedVobs;

    /** Map of vobs and VobIndfos */
    gtl::flat_hash_map<zCVob*, VobInfo*> VobMap;
    /** Renderer-owned pointlights for flame systems and oil lamps. */
    std::vector<std::unique_ptr<VobLightInfo>> RendererPointLights;
public:
    // temporarily, to allow CollectVisibleVobsHelper to be templated for inlining optimizations
    gtl::flat_hash_map<zCVobLight*, VobLightInfo*> VobLightMap;
    const std::vector<std::unique_ptr<VobLightInfo>>& GetRendererPointLights() const {
        return RendererPointLights;
    }
    // Exposed for CollectLeafVobs/CollectVisibleVobsWithLeafCache (file-static helpers)
    BspLeafLinearCache LeafLinearCache;
    struct FootprintCreatureRule {
        std::vector<std::string> Keywords;
        bool PrintsEnabled = true;
        float Profile = 0.0f;
        float Scale = 1.0f;
        float Spread = 12.0f;
        float StepSneak = 48.0f;
        float StepWalk = 66.0f;
        float StepSprint = 98.0f;
        float StrengthScale = 1.0f;
        float OutwardAngle = 0.0f;
        float FrontOutwardAngle = 0.0f;
        bool TrackFrontLegs = false;
    };
private:
    // Explicit lifecycle flag. LeafLinearCache.Count alone is insufficient:
    // during ResetVobs it can remain non-zero while world-owned objects are
    // already being dismantled.
    std::atomic_bool WorldRenderCacheReady{ false };
    std::atomic_bool ResettingVobs{ false };
    gtl::flat_hash_map<zCVob*, SkeletalVobInfo*> SkeletalVobMap;

    /** Map of VobInfo-Lists for zCBspLeafs */
    std::unordered_map<zCBspBase*, BspInfo> BspLeafVobLists;

    /** Map for the material infos */
    gtl::flat_hash_map<zCTexture*, std::unique_ptr<MaterialInfo>> MaterialInfos;

    /** In-memory material database loaded exclusively from editable materials.json */
    gtl::flat_hash_map<std::string, MaterialInfo::Buffer> MaterialDatabase;
    gtl::flat_hash_map<std::string, float> MaterialSmoothNormalsDatabase;
    bool MaterialDatabaseLoaded = false;
    void LoadMaterialDatabase();
    void SaveMaterialDatabase();

    std::vector<FootprintCreatureRule> FootprintCreatureRules;
    std::vector<std::string> FootprintDisabledKeywords;
    bool FootprintDatabaseLoaded = false;
    void LoadFootprintDatabase();

    /** Maps visuals to vobs */
    gtl::flat_hash_map<zCVisual*, std::vector<BaseVobInfo*>> VobsByVisual;

    /** Invalidates renderer-side city-window caches without retaining stale VOB pointers. */
    uint64_t CityWindowConfigurationGeneration = 0;

    /** Map of textures */
    gtl::flat_hash_map<std::string, MyDirectDrawSurface7*> SurfacesByName;
    mutable std::mutex SurfacesMutex;
    bool m_HasAvailableNormalmaps = false;
    bool m_NormalmapsChecked = false;

    /** Pre-resolved particle texture pairs used while dynamic particle darkening is active. */
    std::array<MyDirectDrawSurface7*, 4> ParticleDarkSurfaces{};
    std::array<MyDirectDrawSurface7*, 4> ParticleBrightSurfaces{};
    /** Bright Gothic texture resources requested lazily when only a Dark variant is resident. */
    std::array<zCTexture*, 4> ParticleBrightTextures{};
    std::array<bool, 4> ParticleBrightTextureLoadAttempted{};

    /** Directory we started in */
    std::string StartDirectory;

    /** Resource critical section */
    CRITICAL_SECTION ResourceCriticalSection;

    /** Sky renderer */
    std::unique_ptr<GSky> SkyRenderer;

    /** Inventory manager */
    std::unique_ptr<GInventory> Inventory;

    /** Saved Wnd-Proc pointer from the game */
    LONG_PTR OriginalGothicWndProc;

    /** Whether we test texture binds to figure out what surface uses which zCTexture object */
    bool TextureTestBindMode;
    std::string BoundTestTexture;

    /** Replacement values for the camera */
    CameraReplacement* CameraReplacementPtr;

    /** Gothics output window */
    HWND OutputWindow;

    /** Current camera, stored to find out about camera switches */
    zCCamera* CurrentCamera;

    /** The id of the main thread */
    DWORD MainThreadID;

    /** Textures loaded this frame */
    std::list<std::pair<std::pair<UINT, ID3D11Texture2D*>, ID3D11Texture2D*>> FrameStagingTextures;
    std::list<D3D11Texture*> FrameMipMapGenerations;
    std::list<MyDirectDrawSurface7*> FrameLoadedTextures;

    /** Quad marks loaded in the world */
    std::unordered_map<zCQuadMark*, QuadMarkInfo> QuadMarks;

    /** Map of parameters from the .ini */
    std::map<std::string, int> ConfigIntValues;

    /** The overall wetness of the current scene */
    float SceneWetness = 0.0f;

    /** Slowly accumulated wetness used only for procedural puddle formation. */
    float PuddleAccumulation = 0.0f;

    /** Smoothed precipitation intensity and dynamic rain <-> snow crossfade state. */
    bool PrecipitationStateInitialized = false;
    float SmoothedPrecipitationWeight = 0.0f;
    float SnowWeatherBlend = 0.0f;
    float LiquidRainFXWeight = 0.0f;
    float SnowFXWeight = 0.0f;
    float SnowAccumulation = 0.0f;
    float SnowMeltDelayElapsed = 0.0f;
    bool SnowThawingActive = false;
    float DynamicCloudRecoveryFade = 1.0f;
    bool ForcedWinterSkyWeather = false;
    uint32_t WeatherTimeJumpSerial = 0;
    uint32_t WorldLoadSerial = 0;

    struct ActorWeatherState {
        float GpuExposure = 1.0f;
        bool HasGpuExposure = false;
        bool NeedsInitialWeatherSeed = true;
        float SnowCover = 0.0f;
        float Wetness = 0.0f;
        uint64_t LastSeenUpdate = 0;
    };
    std::unordered_map<const zCVob*, ActorWeatherState> ActorWeatherStates;
    uint64_t ActorWeatherUpdateSerial = 0;
    void UpdateActorWeatherStates( float dt, bool snapToTimeJump = false );

    bool _canRain;

    /** Used to only allow deterministic VOB cleanup (e.g. on loading a world.)*/
    bool _canClearVobsByVisual;
    bool m_DebugMode;

    std::string m_gameName;
};
