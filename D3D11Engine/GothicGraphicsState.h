#pragma once
#pragma warning( push )
#pragma warning( disable : 26495 )

#include "pch.h"
#include "BasePipelineStates.h"

/** Struct handling all the graphical states set by the game. Can be used as Constantbuffer */
const int GSWITCH_FOG = 1;
const int GSWITCH_ALPHAREF = 2;
const int GSWITCH_LIGHING = 4;
const int GSWITCH_REFLECTIONS = 8;
const int GSWITCH_LINEAR_DEPTH = 16;
const int GSWITCH_FSR3_REACTIVE = 32;
const int GSWITCH_FSR3_DIALOG_REACTIVE = 64;
const int GSWITCH_DISABLE_RAIN_EFFECTS = 128;
const int GSWITCH_NORMALMAP_OPENGL = 256;
const int GSWITCH_INVERT_DISPLACEMENT = 512;
constexpr float VISUAL_FX_DRAW_RADIUS_FIXED = 10000.0f;
// Keep settings helpers independent from ConstantBufferStructs.h include
// order. The CSM resource/shader layout currently supports four cascades.
constexpr int MAX_SUPPORTED_CSM_CASCADES = 4;

enum RenderStage {
    STAGE_DRAW_UNKNOWN = 0,
    _STAGE_DRAW_DX11_START,
    STAGE_DRAW_WORLD,
    STAGE_DRAW_SKELETAL,
    STAGE_DRAW_SKY,
    _STAGE_DRAW_DX11_END,
    STAGE_DRAW_HUD,
    STAGE_DRAW_SHADOWS,
    STAGE_DRAW_PRESENT = 0xFFFF,
};

/** A single fixed function stage */
struct FixedFunctionStage {
    enum EColorOp {
        CO_DISABLE = 1,
        CO_SELECTARG1 = 2,
        CO_SELECTART2 = 3,

        CO_MODULATE = 4,
        CO_MODULATE2X = 5,
        CO_MODULATE4X = 6,

        CO_ADD = 7,
        CO_SUBTRACT = 10
    };

    enum ETextureArg {
        TA_DIFFUSE = 0,
        TA_CURRENT = 1,
        TA_TEXTURE = 2,
        TA_TFACTOR = 3
    };

    /** Sets the default values for this struct */
    void SetDefault() {}

    EColorOp ColorOp;
    ETextureArg ColorArg1;
    ETextureArg ColorArg2;

    EColorOp AlphaOp;
    ETextureArg AlphaArg1;
    ETextureArg AlphaArg2;

    int FFS_Pad1;
    int FFS_Pad2;
};

struct GothicGraphicsState {
    /** Sets the default values for this struct */
    void SetDefault() {
        FF_FogWeight = 0.0f;
        FF_FogColor = float3( 1.0f, 1.0f, 1.0f );
        FF_FogNear = 1.0f;
        FF_FogFar = 10000.0f;

        FF_AmbientLighting = float3( 1.0f, 1.0f, 1.0f );
        FF_TextureFactor = float4( 1.0f, 1.0f, 1.0f, 1.0f );

        FF_AlphaRef = 170.0f / 255.0f;

        FF_GSwitches = 0;

        FF_Stages[0].ColorOp = FixedFunctionStage::EColorOp::CO_MODULATE;
        FF_Stages[1].ColorOp = FixedFunctionStage::EColorOp::CO_DISABLE;
        FF_Stages[0].ColorArg1 = FixedFunctionStage::ETextureArg::TA_TEXTURE;
        FF_Stages[0].ColorArg2 = FixedFunctionStage::ETextureArg::TA_DIFFUSE;
    }

    /** Sets one of the GraphicsFlags */
    void SetGraphicsSwitch( int flag, bool enabled ) {
        if ( enabled )
            FF_GSwitches |= flag;
        else
            FF_GSwitches &= ~flag;
    }

    /** Fog section */
    float FF_FogWeight;
    float3 FF_FogColor;

    float FF_FogNear;
    float FF_FogFar;
    float FF_zNear;
    float FF_zFar;

    /** Lighting section */
    float3 FF_AmbientLighting;
    float FF_Time;

    /** Texture factor section */
    float4 FF_TextureFactor;

    /** Alpha ref section
        G2: zRnd_D3D uses 0xb0 = 170 as default alpha ref
            and combines this with calculated per-vob distance-calculated alpha values.
    */
    float FF_AlphaRef;

    /** Graphical Switches (Takes GSWITCH_*) */
    unsigned int FF_GSwitches;
    float2 ggs_Pad3;

    FixedFunctionStage FF_Stages[2];
};

__declspec(align(4)) struct GothicPipelineState {
    /** Sets this state dirty, which means that it will be updated before next rendering */
    void SetDirty() {
        StateDirty = true;
        HashThis( reinterpret_cast<char*>(this), StructSize );
    }

    /** Hashes the whole struct */
    void HashThis( char* data, int size ) {
        Hash = 0;

        // Start hashing at the data of the other structs, skip the data of this one
        for ( int i = sizeof( GothicPipelineState ); i < size; i += 4 ) {
            DWORD d;
            memcpy( &d, data + i, 4 );

            Toolbox::hash_combine( Hash, d );
        }
    }

    bool operator==( const GothicPipelineState& o ) const {
        return Hash == o.Hash;
    }

    bool StateDirty;
    size_t Hash;
    int StructSize;
};

struct GothicPipelineKeyHasher {
    static const size_t bucket_size = 10; // mean bucket size that the container should try not to exceed
    static const size_t min_buckets = (1 << 10); // minimum number of buckets, power of 2, >0

    static std::size_t hash_value( float value ) {
        std::hash<float> hasher;
        return hasher( value );
    }

    static void hash_combine( std::size_t& seed, float value ) {
        seed ^= hash_value( value ) + 0x9e3779b9 + (seed << 6) + (seed >> 2);
    }

    std::size_t operator()( const GothicPipelineState& k ) const {
        return k.Hash;
    }
};

namespace GothicStateCache {
    /** Hashmap for caching the state-objects */
    __declspec(selectany) std::unordered_map<GothicDepthBufferStateInfo, BaseDepthBufferState*, GothicPipelineKeyHasher> s_DepthBufferMap;
    __declspec(selectany) std::unordered_map<GothicBlendStateInfo, BaseBlendStateInfo*, GothicPipelineKeyHasher> s_BlendStateMap;
    __declspec(selectany) std::unordered_map<GothicRasterizerStateInfo, BaseRasterizerStateInfo*, GothicPipelineKeyHasher> s_RasterizerStateMap;
};

/** Depth buffer state information */
class BaseDepthBufferState;

struct GothicDepthBufferStateInfo : public GothicPipelineState {
    GothicDepthBufferStateInfo() {
        StructSize = sizeof( GothicDepthBufferStateInfo );
        Padding0 = Padding1 = false;
    }

    /** Layed out for D3D11 */
    enum ECompareFunc {
        CF_COMPARISON_NEVER = 1,
        CF_COMPARISON_LESS = 2,
        CF_COMPARISON_EQUAL = 3,
        CF_COMPARISON_LESS_EQUAL = 4,
        CF_COMPARISON_GREATER = 5,
        CF_COMPARISON_NOT_EQUAL = 6,
        CF_COMPARISON_GREATER_EQUAL = 7,
        CF_COMPARISON_ALWAYS = 8
    };

    static const ECompareFunc DEFAULT_DEPTH_COMP_STATE = CF_COMPARISON_GREATER_EQUAL;

    /** Sets the default values for this struct */
    void SetDefault() {
        DepthBufferEnabled = true;
        DepthWriteEnabled = true;
        DepthBufferCompareFunc = DEFAULT_DEPTH_COMP_STATE;
        Padding0 = false;
        Padding1 = false;
    }

    /** Depthbuffer settings */
    bool DepthBufferEnabled;
    bool DepthWriteEnabled;
    bool Padding0;
    bool Padding1;
    ECompareFunc DepthBufferCompareFunc;

    /** Deletes all cached states */
    static void DeleteCachedObjects() {
        for ( const auto& [k, depthBufferState] : GothicStateCache::s_DepthBufferMap ) {
            delete depthBufferState;
        }
        GothicStateCache::s_DepthBufferMap.clear();
    }

    GothicDepthBufferStateInfo Clone() {
        GothicDepthBufferStateInfo c;
        c.DepthBufferEnabled = DepthBufferEnabled;
        c.DepthWriteEnabled = DepthWriteEnabled;
        c.DepthBufferCompareFunc = DepthBufferCompareFunc;

        c.StateDirty = StateDirty;
        c.Hash = Hash;
        c.StructSize = StructSize;
        return c;
    }

    void ApplyTo( GothicDepthBufferStateInfo& c ) {
        c.DepthBufferEnabled = DepthBufferEnabled;
        c.DepthWriteEnabled = DepthWriteEnabled;
        c.DepthBufferCompareFunc = DepthBufferCompareFunc;

        c.StructSize = StructSize;
        c.SetDirty();
    }
};

/** Blend state information */
class BaseBlendStateInfo;

struct GothicBlendStateInfo : public GothicPipelineState {
    GothicBlendStateInfo() {
        StructSize = sizeof( GothicBlendStateInfo );
        Padding = false;
    }

    /** Layed out for D3D11 */
    enum EBlendFunc {
        BF_ZERO = 1,
        BF_ONE = 2,
        BF_SRC_COLOR = 3,
        BF_INV_SRC_COLOR = 4,
        BF_SRC_ALPHA = 5,
        BF_INV_SRC_ALPHA = 6,
        BF_DEST_ALPHA = 7,
        BF_INV_DEST_ALPHA = 8,
        BF_DEST_COLOR = 9,
        BF_INV_DEST_COLOR = 10,
        BF_SRC_ALPHA_SAT = 11,
        BF_BLEND_FACTOR = 14,
        BF_INV_BLEND_FACTOR = 15,
        BF_SRC1_COLOR = 16,
        BF_INV_SRC1_COLOR = 17,
        BF_SRC1_ALPHA = 18,
        BF_INV_SRC1_ALPHA = 19
    };

    /** Layed out for D3D11 */
    enum EBlendOp {
        BO_BLEND_OP_ADD = 1,
        BO_BLEND_OP_SUBTRACT = 2,
        BO_BLEND_OP_REV_SUBTRACT = 3,
        BO_BLEND_OP_MIN = 4,
        BO_BLEND_OP_MAX = 5
    };

    /** Sets the default values for this struct */
    void SetDefault() {
        SrcBlend = BF_SRC_ALPHA;
        DestBlend = BF_INV_SRC_ALPHA;
        BlendOp = BO_BLEND_OP_ADD;
        SrcBlendAlpha = BF_ONE;
        DestBlendAlpha = BF_ZERO;
        BlendOpAlpha = BO_BLEND_OP_ADD;
        BlendEnabled = false;
        AlphaToCoverage = false;
        ColorWritesEnabled = true;
    }

    /** Sets up alphablending */
    void SetAlphaBlending() {
        SrcBlend = BF_SRC_ALPHA;
        DestBlend = BF_INV_SRC_ALPHA;
        BlendOp = BO_BLEND_OP_ADD;
        SrcBlendAlpha = BF_ONE;
        DestBlendAlpha = BF_ZERO;
        BlendOpAlpha = BO_BLEND_OP_ADD;
        BlendEnabled = true;
        AlphaToCoverage = false;
        ColorWritesEnabled = true;
    }

    /** Sets up additive blending */
    void SetAdditiveBlending() {
        SrcBlend = BF_SRC_ALPHA;
        DestBlend = BF_ONE;
        BlendOp = BO_BLEND_OP_ADD;
        SrcBlendAlpha = BF_ONE;
        DestBlendAlpha = BF_ZERO;
        BlendOpAlpha = BO_BLEND_OP_ADD;
        BlendEnabled = true;
        AlphaToCoverage = false;
        ColorWritesEnabled = true;
    }

    /** Sets up modualte blending */
    void SetModulateBlending() {
        SrcBlend = BF_DEST_COLOR;
        DestBlend = BF_ZERO;
        BlendOp = BO_BLEND_OP_ADD;
        SrcBlendAlpha = BF_ONE;
        DestBlendAlpha = BF_ZERO;
        BlendOpAlpha = BO_BLEND_OP_ADD;
        BlendEnabled = true;
        AlphaToCoverage = false;
        ColorWritesEnabled = true;
    }

    /** Sets up modualte blending */
    void SetModulate2Blending() {
        SrcBlend = BF_DEST_COLOR;
        DestBlend = BF_SRC_COLOR;
        BlendOp = BO_BLEND_OP_ADD;
        SrcBlendAlpha = BF_ONE;
        DestBlendAlpha = BF_ZERO;
        BlendOpAlpha = BO_BLEND_OP_ADD;
        BlendEnabled = true;
        AlphaToCoverage = false;
        ColorWritesEnabled = true;
    }

    EBlendFunc SrcBlend;
    EBlendFunc DestBlend;
    EBlendOp BlendOp;
    EBlendFunc SrcBlendAlpha;
    EBlendFunc DestBlendAlpha;
    EBlendOp BlendOpAlpha;
    bool BlendEnabled;
    bool AlphaToCoverage;
    bool ColorWritesEnabled;
    bool Padding;

    /** Deletes all cached states */
    static void DeleteCachedObjects() {
        for ( const auto& [k, blendState] : GothicStateCache::s_BlendStateMap ) {
            delete blendState;
        }
        GothicStateCache::s_BlendStateMap.clear();
    }

    GothicBlendStateInfo Clone() {
        GothicBlendStateInfo c;
        c.SrcBlend = SrcBlend;
        c.DestBlend = DestBlend;
        c.BlendOp = BlendOp;
        c.SrcBlendAlpha = SrcBlendAlpha;
        c.DestBlendAlpha = DestBlendAlpha;
        c.BlendOpAlpha = BlendOpAlpha;
        c.BlendEnabled = BlendEnabled;
        c.AlphaToCoverage = AlphaToCoverage;
        c.ColorWritesEnabled = ColorWritesEnabled;

        c.StateDirty = StateDirty;
        c.Hash = Hash;
        c.StructSize = StructSize;
        return c;
    }

    void ApplyTo( GothicBlendStateInfo& c ) {
        c.SrcBlend = SrcBlend;
        c.DestBlend = DestBlend;
        c.BlendOp = BlendOp;
        c.SrcBlendAlpha = SrcBlendAlpha;
        c.DestBlendAlpha = DestBlendAlpha;
        c.BlendOpAlpha = BlendOpAlpha;
        c.BlendEnabled = BlendEnabled;
        c.AlphaToCoverage = AlphaToCoverage;
        c.ColorWritesEnabled = ColorWritesEnabled;

        c.StructSize = StructSize;
        c.SetDirty();
    }
};

/** Blend state information */
class BaseRasterizerStateInfo;

struct GothicRasterizerStateInfo : public GothicPipelineState {
    GothicRasterizerStateInfo() {
        StructSize = sizeof( GothicRasterizerStateInfo );
        Padding = false;
    }

    /** Layed out for D3D11 */
    enum ECullMode {
        CM_CULL_NONE = 1,
        CM_CULL_FRONT = 2,
        CM_CULL_BACK = 3
    };

    /** Sets the default values for this struct */
    void SetDefault() {
        CullMode = CM_CULL_BACK;
        ZBias = 0;
        FrontCounterClockwise = false;
        Wireframe = false;
        DepthClipEnable = false;
    }

    ECullMode CullMode;
    bool FrontCounterClockwise;
    bool DepthClipEnable;
    bool Wireframe;
    bool Padding;
    int ZBias;

    /** Deletes all cached states */
    static void DeleteCachedObjects() {
        for ( const auto& [k, rasterizerState] : GothicStateCache::s_RasterizerStateMap ) {
            delete rasterizerState;
        }
        GothicStateCache::s_RasterizerStateMap.clear();
    }
};

/** Sampler state information */
struct GothicSamplerStateInfo : public GothicPipelineState {
    GothicSamplerStateInfo() {
        StructSize = sizeof( GothicSamplerStateInfo );
    }

    /** Layed out for D3D11 */
    enum ETextureAddress {
        TA_WRAP = 1,
        TA_MIRROR = 2,
        TA_CLAMP = 3,
        TA_BORDER = 4,
        TA_MIRROR_ONCE = 5
    };

    /** Sets the default values for this struct */
    void SetDefault() {
        AddressU = TA_WRAP;
        AddressV = TA_WRAP;
    }

    ETextureAddress AddressU;
    ETextureAddress AddressV;
};

/** Transforms set by gothic. All of these must be transposed before sent to a shader! */
struct GothicTransformInfo {
    /** Sets the default values for this struct */
    void SetDefault() {
        XMMATRIX const& idMatrix = XMMatrixIdentity();
        XMStoreFloat4x4( &TransformWorld, idMatrix );
        XMStoreFloat4x4( &TransformView, idMatrix );
        XMStoreFloat4x4( &TransformProj, idMatrix );
    }

    /** This is actually world * view. Gothic never sets the view matrix */
    XMFLOAT4X4 TransformWorld;

    /** Though never really set by Gothic, it's listed here for completeness sake */
    XMFLOAT4X4 TransformView;

    /** Projectionmatrix */
    XMFLOAT4X4 TransformProj;
    XMFLOAT4X4 TransformProjUnjittered;
};

struct XeGTAOConfig {
    int QualityLevel = 1;   // 0 low, 1 medium, 2 high, 3 ultra
    int DenoisePasses = 3;  // 1 sharp, 2 medium, 3 soft
    float Radius = 200.0f;  // Broad, softly filtered Gothic-scale AO radius.
};

// Runtime mode; Settings.ini persists the public enable/disable switch.
enum class AOMode : int {
    AO_NONE = 0,
    AO_XEGTAO = 1,
};

struct GothicRendererSettings {
    enum EPointLightShadowMode {
        PLS_DISABLED = 0,
        PLS_STATIC_ONLY = 1,
        PLS_UPDATE_DYNAMIC = 2,
        _PLS_NUM_SETTINGS
    };
    enum E_PrecipitationMode : int {
        PRECIP_OFF = 0,
        PRECIP_NORMAL = 1,
        PRECIP_WINTER = 2,
    };
    static constexpr E_PrecipitationMode PrecipitationModeOrDefault( int value ) {
        return (value >= PRECIP_OFF && value <= PRECIP_WINTER)
            ? static_cast<E_PrecipitationMode>(value)
            : PRECIP_NORMAL;
    }
    enum E_SnowCoverMode : int {
        SNOW_COVER_OFF = 0,
        SNOW_COVER_ON = 1,
        SNOW_COVER_PERMANENT = 2,
    };

    enum E_NormalmapConvention : int {
        NORMALMAP_DIRECTX = 0,
        NORMALMAP_OPENGL = 1,
    };

    enum E_DisplacementPolarity : int {
        DISPLACEMENT_STANDARD = 0,
        DISPLACEMENT_INVERTED = 1,
    };
    static constexpr E_SnowCoverMode SnowCoverModeOrDefault( int value ) {
        return (value >= SNOW_COVER_OFF && value <= SNOW_COVER_PERMANENT)
            ? static_cast<E_SnowCoverMode>(value)
            : SNOW_COVER_ON;
    }
    enum E_WeatherSystem : int {
        WEATHER_OFF = 0,
        WEATHER_SIMPLE = 1,
        WEATHER_STANDARD = 2,
        WEATHER_WINTER = 3,
    };
    static constexpr E_WeatherSystem WeatherSystemOrDefault( int value ) {
        return (value >= WEATHER_OFF && value <= WEATHER_WINTER)
            ? static_cast<E_WeatherSystem>(value)
            : WEATHER_STANDARD;
    }
    // Wind is a binary feature. Keep an explicit int-sized enum here because
    // this settings struct is exported to external Gothic consumers.
    enum class EWindEffectsState : int {
        DISABLED = 0,
        ENABLED = 1,
    };

    enum E_ShadowFrustumCulling {
        SHD_FRUSTUM_CULLING_DISABLED = 0,
        SHD_FRUSTUM_CULLING_AGGRESSIVE = 1,
        SHD_FRUSTUM_CULLING_CONSERVATIVE = 2,
    };

    enum E_AntiAliasingMode {
        AA_NONE = 0,
        AA_SMAA = 1,
        AA_FSR3 = 2,
        _AA_NUM_MODES
    };

    enum E_SharpeningMode {
        SHARPEN_NONE = 0,
        SHARPEN_SIMPLE = 1,
        SHARPEN_CAS = 2,
        _SHARPEN_NUM_MODES
    };

    enum E_GraphicsPreset {
        GRAPHICS_CUSTOM = 0,
        // Value 1 is reserved; these IDs are persisted in Settings.ini.
        GRAPHICS_LOW = 2,
        GRAPHICS_MEDIUM = 3,
        GRAPHICS_HIGH = 4,
        GRAPHICS_VERY_HIGH = 5
    };

    enum E_D3D11Language {
        D3D11_LANGUAGE_ENGLISH = 0,
        D3D11_LANGUAGE_GERMAN = 1,
        D3D11_LANGUAGE_POLISH = 2,
        D3D11_LANGUAGE_RUSSIAN = 3,
    };

    // Runtime state only. Settings.ini persists AntiAliasingMode, from
    // which the active upscaler is derived.
    enum E_Upscaler {
        UPSCALER_DEFAULT = 0,
        UPSCALER_FSR_3 = 1,
        _UPSCALER_NUM_MODES
    };

    enum E_ShadowFilterMode {
        SHADOW_FILTER_DISABLED = 0,
        SHADOW_FILTER_SIMPLE = 1,
        SHADOW_FILTER_PCSS = 2,
    };

    enum E_ShadowQuality {
        SHADOW_QUALITY_OFF = 0,
        // Value 1 stays reserved so the remaining profile IDs do not shift.
        SHADOW_QUALITY_LOW = 2,
        SHADOW_QUALITY_MEDIUM = 3,
        SHADOW_QUALITY_HIGH = 4,
        // Keep Extreme at its existing persisted value; Very High is appended
        // so older Settings.ini files cannot change meaning.
        SHADOW_QUALITY_EXTREME = 5,
        SHADOW_QUALITY_VERY_HIGH = 6,
        _SHADOW_QUALITY_NUM_MODES
    };

    // Runtime PCF/PCSS quality; avoids shader recompilation when AA/FSR3 changes.
    enum E_ShadowKernelQuality {
        SHADOW_KERNEL_PCF_LOW = 0,
        SHADOW_KERNEL_PCF_MEDIUM = 1,
        SHADOW_KERNEL_PCSS = 2,
    };

    enum E_RendererMode {
        RM_Deferred = 0,
        RM_ForwardPlus = 1,
    };
    enum E_GodRayMode {
        GODRAYS_OFF = 0,
        GODRAYS_LOW = 1,
        GODRAYS_HIGH = 2,
    };

    float GetEffectiveVisualFXDrawRadius() const {
        return VISUAL_FX_DRAW_RADIUS_FIXED;
    }

    /** Sets the default values for this struct */
    void SetDefault() {
        SectionDrawRadius = 5;

        FpsLimit = 0;
        FpsLimitLastEnabled = 60;
        DrawVOBs = true;
        DrawWorldMesh = 3;
        DrawSkeletalMeshes = true;
        DrawMobs = true;
        DrawDynamicVOBs = true;

        DrawParticleEffects = true;

        DrawSky = true;
        DrawFog = true;
        FogRange = SWITCH_ENGINE12(1.0f, 3.0f);
        EnableHDR = true;
        ReplaceSunDirection = false;
        AtmosphericScattering = true; // Use original sky
        ShowSkeletalVertexNormals = false;
        EnableDynamicLighting = true;

        DrawG1ForestPortals = false;    //enables the textures around forests and some doors to darken them
                                        //these are only applicable to G1, they don't appear to have been used in G2
        DrawRainThroughTransformFeedback = false; // Default to compute shaders

        FastShadows = false;
        MaxNumFaces = 0;
        IndoorVobDrawRadius = 5000.0f;
        OutdoorVobDrawRadius = 100000.0f; // Advanced-only large-object distance; F11 presets must not override it.
        SkeletalMeshDrawRadius = 6000.0f;
        OutdoorSmallVobDrawRadius = 12500.0f;
        SmallVobSize = 1500.0f;


#ifdef  BUILD_SPACER_NET
        OutdoorSmallVobDrawRadius = 30000.0f;
        IndoorVobDrawRadius = 10000.0f;
        SectionDrawRadius = 8;
#endif //  BUILD_SPACER_NET


#ifdef BUILD_GOTHIC_1_08k
        SetupOldWorldSpecificValues();
#else
        SetupNewWorldSpecificValues();
#endif

        SunLightColor = float3::FromColor( 255, 255, 255 );
        SunLightStrength = 1.5f;

        HDRLumWhite = 11.2f;
        HDRMiddleGray = 0.8f;
        BloomThreshold = 0.9f;

        WireframeVobs = false;
        WireframeWorld = false;
        DrawShadowGeometry = true;
        FixViewFrustum = false;
        DisableWatermark = true;
        DisableRendering = false;
        DisableDrawcalls = false;

        AntiAliasingMode = E_AntiAliasingMode::AA_SMAA;

        textureMaxSize = 16384;
        ShadowQuality = E_ShadowQuality::SHADOW_QUALITY_MEDIUM;
        AdvancedPerformanceOptions = false;
        // The shipped defaults are the complete Medium graphics profile so
        // the preset selector stays on Medium until the user changes a value.
        ShadowMapSize = 1024;
        CSMShadowKernel = E_ShadowKernelQuality::SHADOW_KERNEL_PCF_MEDIUM;
        PointlightShadowMapSize = 256;
        PointlightShadowKernel = E_ShadowKernelQuality::SHADOW_KERNEL_PCSS;
        EnablePointlightDynamicCasters = true;
        WorldShadowRangeScale = 1.0f;
        // The stored field keeps the four-slot ABI layout; the runtime CSM
        // renderer uses three active cascades.
        NumShadowCascades = MAX_SUPPORTED_CSM_CASCADES;
        ShadowCascadePCFLimit = 1;
        ShadowFrustumCullingMode = E_ShadowFrustumCulling::SHD_FRUSTUM_CULLING_CONSERVATIVE;

        ShadowStrength = 0.40f;
        ShadowAOStrength = 0.50f;
        WorldAOStrength = 0.50f;
        ShadowSoftness = 1.0f; // CSM: 1.0 = default softness, higher = softer shadows
        PointlightShadowSoftness = 2.0f;
        // Advanced-menu values are persisted with an Advanced_ prefix in
        // Settings.ini when the Advanced master switch is enabled.
        AdvancedWaterAnimation = true;
        AdvancedCityWindowTransparency = true;
        AdvancedBacklitVegetation = true;
        GrassDetailsLevel = 4;
        RainPuddles = true;

        BloomStrength = 1.0f;
        WindEffectsStrength = 1.0f; // UI-normalized: 1.0 maps to the former effective 2.0 wind strength.
        VegetationAlphaToCoverage = true;

        BrightnessValue = 1.0f;
        GammaValue = 1.0f;
        SaturationValue = 1.0f;

        PCSSLightSize = 0.140f;
        ShadowFilterMode = E_ShadowFilterMode::SHADOW_FILTER_PCSS;

        EnableShadows = true;
        // Retained for renderer-settings ABI compatibility. Threaded shadow
        // culling was removed and this field is intentionally unused.
        ThreadedShadowCulling = false;
        EnableVSync = false;
        DoZPrepass = false;
        SortRenderQueue = false;
        EnableSSR = true;
        SSRStrength = 1.0f; // UI-normalized: 1.0 equals the former 1.4 slider value.
        WaterCubemapStrength = 1.0f;
        EnableSSS = true;
        SSSIntensity = 1.0f; // Default Backlit Vegetation intensity.
        EnableParticleLighting = true;
        ParticleLightingStrength = 1.0f;
        EnableDoF = true;
        DoFGaussBlur = false;
        DoFFocusDistance = 12000.0f;
        DoFFocusRange = 8000.0f;
        DoFBokehRadius = 3.5f;
        DoFMaxBlur = 12.0f;
        DoFNearBlurDistance = 150.0f;
        DoFNearBlurStrength = 2.0f;
        EnableMotionBlur = true;
        MotionBlurStrength = 1.0f;

        WindEffectsEnabled = EWindEffectsState::ENABLED;
        HeroAffectsObjects = true;
        EnablePointlightShadows = PLS_UPDATE_DYNAMIC;
        // Reserved slots keep the exported GothicRendererSettings layout
        // compatible with older Ikarus/plugin consumers. They are not used
        // by the renderer or exposed as settings.
        ReservedPointlightUpdatePolicy = false;
        ReservedPointlightUpdateIntervalMs = 0;
        ReservedPointlightUpdateBudget = 0;
        EnableTiledLighting = true;
        RendererMode = RM_Deferred;
        DrawSectionIntersections = true;
        EnableGodRays = true;
        GodRayMode = E_GodRayMode::GODRAYS_LOW;
        // 100 preserves Gothics native camera projection; higher values widen both projection axes equally.
        FOVHoriz = 100.0f;
        FOVVert = 100.0f;

        SharpeningMode = E_SharpeningMode::SHARPEN_CAS;
        SharpenFactor = 0.2f;

        RainRadiusRange = 5000.0f;
        RainHeightRange = 1000.0f;
        RainNumParticles = 45000;
        RainMoveParticles = true;
        RainGlobalVelocity = XMFLOAT3( 250, -1000, 0 );
        RainUseInitialSet = false;
        RainSceneWettness = 0.0f;
        RainSunLightStrength = 0.50f;
        RainFogColor = XMFLOAT3( 0.28f, 0.28f, 0.28f );
        RainFogDensity = 0.00078f;

        NightRainMidColor = XMFLOAT3( 0.028f, 0.040f, 0.060f );
        NightRainFarColor = XMFLOAT3( 0.030f, 0.045f, 0.070f );
        NightRainSkyColor = XMFLOAT3( 0.070f, 0.074f, 0.078f );
        NightRainWorldHazeStrength = 0.26f;
        NightRainSkyHazeStrength = 0.75f;
        NightRainMidInfluence = 0.82f;
        NightRainVeryFarInfluence = 1.08f;
        NightRainFarMaxLuma = 0.086f;
        NightRainVeryFarMaxLuma = 0.070f;
        DayRainAtmosphereStrength = 1.0f;
        DynamicCloudDensity = 1.0f;
        DynamicCloudScale = 1.0f;
        DynamicCloudHeight = 1.0f;
        DynamicCloudDistance = 1.0f;
        DynamicCloudSpeed = 1.0f;
        DynamicCloudSunLight = 1.0f;
#ifdef BUILD_GOTHIC_1_08k
        DynamicCloudDayColor = XMFLOAT3( 0.90f, 0.80f, 0.65f );
#else
        DynamicCloudDayColor = XMFLOAT3( 1.05f, 1.15f, 1.15f );
#endif
        DynamicCloudRainColor = XMFLOAT3( 0.70f, 0.70f, 0.70f );
        DynamicCloudNightColor = XMFLOAT3( 0.50f, 0.55f, 0.55f );
        OceanWaterColor = XMFLOAT3( 0.72f, 0.88f, 0.95f );
        OceanWaterColorStrength = 0.0f;
        NightNearBrightness = 1.0f;
        NightFogBrightness = 0.70f;
#ifdef BUILD_GOTHIC_1_08k
        NightFogBrightness = 0.35f;
#endif
        NightDarkeningStart = 1000.0f;
        NightDarkeningRange = 12000.0f;
        NightDarkeningMax = 1.0f;

        WeatherSystem = WEATHER_STANDARD;
        WeatherWetReflections = true;
        WeatherSnowCoverMode = SNOW_COVER_ON;
        ApplyWeatherSystemSettings();
        EnableFootsteps = true;

        GodRayDecay = 0.97f;
        GodRayWeight = 0.85f;
        GodRayDensity = 0.70f;
        GodRayStrength = 1.0f;
        GodRayColorMod = float3( 1.0f, 0.8f, 0.6f );

        AoMode = AOMode::AO_XEGTAO;
        AOStrength = 1.0f;
        XegtaoSettings = XeGTAOConfig{};

        RECT desktopRect;
        GetClientRect( GetDesktopWindow(), &desktopRect );

        // Match the resolution with the current desktop resolution
        LoadedResolution = INT2( desktopRect.right, desktopRect.bottom );

        ResolutionScalePercent = 100;
        Upscaler = E_Upscaler::UPSCALER_DEFAULT;

        GothicUIScale = 1.0f;
        LimitLightIntesity = true;
        AllowNormalmaps = true;
        EnableParallaxOcclusionMapping = true;
        ParallaxOcclusionStrength = 1.0f;
        SurfaceDetailStrength = 1.0f;
        AdvancedDisplacementMapsEnabled = true;
        NormalmapConvention = NORMALMAP_DIRECTX;
        DisplacementPolarity = DISPLACEMENT_STANDARD;
        AdvancedNormalmapStrength = 1.0f;
        AdvancedDisplacementStrength = 1.0f;

        AllowNumpadKeys = false;
        EnableDebugLog = true;
        EnableCustomFontRendering = true;

        ForceFOV = false;

        ChangeWindowPreset = 0;
        StretchWindow = true;
        SmoothShadowCameraUpdate = true;
        SmoothShadowFrequency = 500.0f;
        DisplayFlip = true;
        LowLatency = true;
        HDR_Monitor = false;
        EnableInactiveFpsLock = true;
        MTResoureceManager = false;
        // Use the 32-bit HDR scene format by default. The D3D11 backend
        // falls back to R16G16B16A16_FLOAT when the device lacks support.
        CompressBackBuffer = true;
        AnimateStaticVobs = true;
        RunInSpacerNet = false;
        BinkVideoRunning = false;
        EnableWaterAnimation = true;
        PausedFpsLimit = 30;
        EnablePortalCulling = true;
        PortalCullingNearRadius = 600.0f;
        EnablePortalShadowSkip = false;
        ThreadedShadowCulling = true;

        GraphicsPreset = E_GraphicsPreset::GRAPHICS_MEDIUM;
        D3D11Language = E_D3D11Language::D3D11_LANGUAGE_ENGLISH;

        ResetDebugSettings();
    }

    void ResetDebugSettings() {
        DebugSettings = {};
        DebugSettings.Culling.CullBspSections = true;
        DebugSettings.Culling.CullVobs = true;
        DebugSettings.ShadowCascades.LazyCascadeUpdate = true;
        // Kirides baseline: discard only casters smaller than two shadow texels
        // in the cascade they enter. This removes unstable sub-texel noise.
        ShadowCasterMinTexels = 2.0f;
        DebugSettings.FeatureSet.EnableDriverExtensions = true;
        // Match the Kirides DX11-Nightly baseline. This BVH covers world
        // sections only; it is not general per-VOB occlusion culling.
        DebugSettings.FeatureSet.UseWorldSectionBVH = true;
        DebugSettings.FeatureSet.UseScreenSpaceShadowMask = false;
    }

    void ApplyOldWorldSkyColorValues() {
        FogColorMod = float3::FromColor( 189, 146, 107 );
        DynamicCloudDayColor = XMFLOAT3( 0.90f, 0.80f, 0.65f );
    }

    void ApplyNewWorldSkyColorValues() {
        FogColorMod = float3::FromColor( 180, 180, 255 );
        DynamicCloudDayColor = XMFLOAT3( 1.05f, 1.15f, 1.15f );
    }

    void ApplySkyColorValues( bool useOldWorldSky ) {
        if ( useOldWorldSky ) {
            ApplyOldWorldSkyColorValues();
        } else {
            ApplyNewWorldSkyColorValues();
        }
    }

    void ApplyWorldNightFogBrightness( bool useOldWorldNightFog ) {
        NightFogBrightness = useOldWorldNightFog ? 0.35f : 0.70f;
    }

    void SetupOldWorldSpecificValues() {
        FogGlobalDensity = 0.00002f;
        FogHeightFalloff = 0.00018f;
        FogHeight = 4000;
        OceanWaterColor = XMFLOAT3( 0.72f, 0.82f, 0.84f );
        OceanWaterColorStrength = 0.65f;
        ApplyOldWorldSkyColorValues();
        ApplyWorldNightFogBrightness( true );
    }

    void SetupNewWorldSpecificValues() {
        FogGlobalDensity = 0.00004f;
        FogHeightFalloff = 0.0005f;
        FogHeight = 800;
        OceanWaterColor = XMFLOAT3( 0.78f, 0.90f, 0.92f );
        OceanWaterColorStrength = 0.55f;
        ApplyNewWorldSkyColorValues();
        ApplyWorldNightFogBrightness( false );
    }

    void SetupAddonWorldSpecificValues() {
        FogGlobalDensity = 0.00004f;
        FogHeightFalloff = 0.0005f;
        FogHeight = 0;
        OceanWaterColor = XMFLOAT3( 0.72f, 0.88f, 0.95f );
        OceanWaterColorStrength = 0.0f;
        ApplyNewWorldSkyColorValues();
        ApplyWorldNightFogBrightness( false );
    }

    void DisableEverything() {}

    E_ShadowFrustumCulling GetEffectiveShadowFrustumCullingMode() const {
        // This is an internal renderer setting, not an Advanced-menu option.
        // It must not change when the Advanced master switch is toggled.
        return ShadowFrustumCullingMode;
    }

    bool IsShadowFrustumCullingEnabled() const {
        return GetEffectiveShadowFrustumCullingMode() != SHD_FRUSTUM_CULLING_DISABLED
            && GetEffectiveShadowCascadeCount() > 1;
    }

    int GetStoredShadowCascadeCount() const {
        // Keep the legacy field for settings/ABI compatibility, but the
        // renderer no longer exposes or persists a variable CSM count.
        return MAX_SUPPORTED_CSM_CASCADES;
    }

    int GetEffectiveShadowCascadeCount() const {
        // The resource layout reserves four slots, but the active renderer
        // uses three cascades. Keep one as the no-CSM runtime sentinel.
        return EnableShadows ? 3 : 1;
    }

    int GetEffectiveShadowCascadePCFLimit( bool pcssActive = true ) const {
        // Keep the filter policy fixed: 8-tap PCF uses the higher-quality
        // filter for the closest cascade. PCSS uses it for the first two
        // cascades. If PCSS is unavailable (for example in atlas mode),
        // its PCF fallback uses only the closest cascade.
        if ( !EnableShadows || CSMShadowKernel == E_ShadowKernelQuality::SHADOW_KERNEL_PCF_LOW )
            return 0;

        return CSMShadowKernel == E_ShadowKernelQuality::SHADOW_KERNEL_PCSS && pcssActive
            ? 2
            : 1;
    }

    static E_ShadowQuality ShadowQualityFromShadowMapSize( int size ) {
        if ( size <= 512 ) return E_ShadowQuality::SHADOW_QUALITY_LOW;
        if ( size <= 1024 ) return E_ShadowQuality::SHADOW_QUALITY_MEDIUM;
        if ( size <= 2048 ) return E_ShadowQuality::SHADOW_QUALITY_HIGH;
        if ( size <= 4096 ) return E_ShadowQuality::SHADOW_QUALITY_VERY_HIGH;
        return E_ShadowQuality::SHADOW_QUALITY_EXTREME;
    }

    static float DefaultShadowSoftnessForQuality( E_ShadowQuality quality ) {
        return static_cast<int>( quality ) >= static_cast<int>( E_ShadowQuality::SHADOW_QUALITY_HIGH )
            ? 2.0f
            : 1.0f;
    }

    static EWindEffectsState WindEffectsStateOrDefault(
        int state,
        EWindEffectsState defaultState = EWindEffectsState::ENABLED ) {
        switch ( state ) {
        case static_cast<int>( EWindEffectsState::DISABLED ):
        case static_cast<int>( EWindEffectsState::ENABLED ):
            return static_cast<EWindEffectsState>( state );
        default:
            return defaultState;
        }
    }

    static AOMode AmbientOcclusionModeOrDefault( int mode ) {
        switch ( mode ) {
        case static_cast<int>( AOMode::AO_NONE ):
        case static_cast<int>( AOMode::AO_XEGTAO ):
            return static_cast<AOMode>( mode );
        default:
            return AOMode::AO_XEGTAO;
        }
    }

    static E_AntiAliasingMode AntiAliasingModeOrDefault( int mode ) {
        switch ( mode ) {
        case static_cast<int>( E_AntiAliasingMode::AA_NONE ):
        case static_cast<int>( E_AntiAliasingMode::AA_SMAA ):
        case static_cast<int>( E_AntiAliasingMode::AA_FSR3 ):
            return static_cast<E_AntiAliasingMode>( mode );
        default:
            return E_AntiAliasingMode::AA_SMAA;
        }
    }

    static E_D3D11Language D3D11LanguageOrDefault( int language ) {
        switch ( language ) {
        case static_cast<int>( E_D3D11Language::D3D11_LANGUAGE_ENGLISH ):
        case static_cast<int>( E_D3D11Language::D3D11_LANGUAGE_GERMAN ):
        case static_cast<int>( E_D3D11Language::D3D11_LANGUAGE_POLISH ):
        case static_cast<int>( E_D3D11Language::D3D11_LANGUAGE_RUSSIAN ):
            return static_cast<E_D3D11Language>( language );
        default:
            return E_D3D11Language::D3D11_LANGUAGE_ENGLISH;
        }
    }

    static E_ShadowKernelQuality ShadowKernelQualityOrDefault(
        int kernel,
        E_ShadowKernelQuality defaultKernel ) {
        switch ( kernel ) {
        case static_cast<int>( E_ShadowKernelQuality::SHADOW_KERNEL_PCF_LOW ):
        case static_cast<int>( E_ShadowKernelQuality::SHADOW_KERNEL_PCF_MEDIUM ):
        case static_cast<int>( E_ShadowKernelQuality::SHADOW_KERNEL_PCSS ):
            return static_cast<E_ShadowKernelQuality>( kernel );
        default:
            return defaultKernel;
        }
    }

    static E_ShadowQuality ShadowQualityOrDefault(
        int quality,
        E_ShadowQuality defaultQuality = E_ShadowQuality::SHADOW_QUALITY_MEDIUM ) {
        switch ( quality ) {
        case static_cast<int>(E_ShadowQuality::SHADOW_QUALITY_OFF):
        case static_cast<int>(E_ShadowQuality::SHADOW_QUALITY_LOW):
        case static_cast<int>(E_ShadowQuality::SHADOW_QUALITY_MEDIUM):
        case static_cast<int>(E_ShadowQuality::SHADOW_QUALITY_HIGH):
        case static_cast<int>(E_ShadowQuality::SHADOW_QUALITY_EXTREME):
        case static_cast<int>(E_ShadowQuality::SHADOW_QUALITY_VERY_HIGH):
            return static_cast<E_ShadowQuality>(quality);
        default:
            // Removed/invalid values are ignored instead of being mapped to
            // another selectable quality.
            return defaultQuality;
        }
    }

    static E_Upscaler UpscalerOrDefault( int upscaler ) {
        switch ( upscaler ) {
        case static_cast<int>(E_Upscaler::UPSCALER_DEFAULT):
        case static_cast<int>(E_Upscaler::UPSCALER_FSR_3):
            return static_cast<E_Upscaler>(upscaler);
        default:
            return E_Upscaler::UPSCALER_DEFAULT;
        }
    }

    static E_GraphicsPreset GraphicsPresetOrDefault( int preset ) {
        switch ( preset ) {
        case static_cast<int>(E_GraphicsPreset::GRAPHICS_CUSTOM):
        case static_cast<int>(E_GraphicsPreset::GRAPHICS_LOW):
        case static_cast<int>(E_GraphicsPreset::GRAPHICS_MEDIUM):
        case static_cast<int>(E_GraphicsPreset::GRAPHICS_HIGH):
        case static_cast<int>(E_GraphicsPreset::GRAPHICS_VERY_HIGH):
            return static_cast<E_GraphicsPreset>(preset);
        default:
            // Invalid or missing persisted values use the shipped Medium
            // profile. Explicit Custom remains a valid preset value.
            return E_GraphicsPreset::GRAPHICS_MEDIUM;
        }
    }

    static int SnapCSMShadowMapSize( int size ) {
        constexpr int levels[] = { 512, 1024, 2048, 4096, 8192 };
        const int clampedSize = std::clamp( size, levels[0], levels[4] );
        int nearest = levels[0];
        int nearestDistance = std::abs( clampedSize - nearest );
        for ( int level : levels ) {
            const int distance = std::abs( clampedSize - level );
            if ( distance < nearestDistance ) {
                nearest = level;
                nearestDistance = distance;
            }
        }
        return nearest;
    }

    static int SnapPointlightShadowMapSize( int size ) {
        constexpr int levels[] = { 128, 256, 512 };
        const int clampedSize = std::clamp( size, levels[0], levels[2] );
        int nearest = levels[0];
        int nearestDistance = std::abs( clampedSize - nearest );
        for ( int level : levels ) {
            const int distance = std::abs( clampedSize - level );
            if ( distance < nearestDistance ) {
                nearest = level;
                nearestDistance = distance;
            }
        }
        return nearest;
    }

    void ApplyShadowQualitySettings() {
        ShadowQuality = ShadowQualityOrDefault( static_cast<int>(ShadowQuality) );

        switch ( ShadowQuality ) {
        case E_ShadowQuality::SHADOW_QUALITY_OFF:
            EnableShadows = false;
            CSMShadowKernel = E_ShadowKernelQuality::SHADOW_KERNEL_PCF_LOW;
            EnablePointlightShadows = EPointLightShadowMode::PLS_DISABLED;
            PointlightShadowKernel = E_ShadowKernelQuality::SHADOW_KERNEL_PCF_LOW;
            EnablePointlightDynamicCasters = false;
            WorldShadowRangeScale = 0.5f;
            // Keep the legacy field normalized to the fixed four-cascade
            // layout. GetEffectiveShadowCascadeCount() still uses 1 as the
            // internal no-CSM runtime sentinel while shadows are disabled.
            NumShadowCascades = MAX_SUPPORTED_CSM_CASCADES;
            ShadowCascadePCFLimit = 0;
            ShadowSoftness = DefaultShadowSoftnessForQuality( ShadowQuality );
            // Keep the inactive CSM resource at the minimum supported size.
            // EnableShadows=false still prevents CSM rendering/sampling.
            ShadowMapSize = 512;
            PointlightShadowMapSize = 128;
            break;
        case E_ShadowQuality::SHADOW_QUALITY_LOW:
            EnableShadows = true;
            // Keep the low preset inexpensive for pointlights, but use the
            // stable 8-tap PCF CSM path for the nearest world-shadow cascade.
            CSMShadowKernel = E_ShadowKernelQuality::SHADOW_KERNEL_PCF_MEDIUM;
            EnablePointlightShadows = EPointLightShadowMode::PLS_UPDATE_DYNAMIC;
            PointlightShadowKernel = E_ShadowKernelQuality::SHADOW_KERNEL_PCF_LOW;
            EnablePointlightDynamicCasters = true;
            WorldShadowRangeScale = 0.75f;
            NumShadowCascades = MAX_SUPPORTED_CSM_CASCADES;
            ShadowCascadePCFLimit = 1;
            ShadowSoftness = DefaultShadowSoftnessForQuality( ShadowQuality );
            ShadowMapSize = 512;
            PointlightShadowMapSize = 128;
            break;
        case E_ShadowQuality::SHADOW_QUALITY_MEDIUM:
            EnableShadows = true;
            CSMShadowKernel = E_ShadowKernelQuality::SHADOW_KERNEL_PCF_MEDIUM;
            EnablePointlightShadows = EPointLightShadowMode::PLS_UPDATE_DYNAMIC;
            PointlightShadowKernel = E_ShadowKernelQuality::SHADOW_KERNEL_PCSS;
            EnablePointlightDynamicCasters = true;
            WorldShadowRangeScale = 1.0f;
            NumShadowCascades = MAX_SUPPORTED_CSM_CASCADES;
            ShadowCascadePCFLimit = 1;
            ShadowSoftness = DefaultShadowSoftnessForQuality( ShadowQuality );
            ShadowMapSize = 1024;
            PointlightShadowMapSize = 256;
            break;
        case E_ShadowQuality::SHADOW_QUALITY_HIGH:
            EnableShadows = true;
            // High uses the stable 8-tap PCF path for CSM. PCSS remains
            // reserved for Very High and Extreme world-shadow profiles.
            CSMShadowKernel = E_ShadowKernelQuality::SHADOW_KERNEL_PCF_MEDIUM;
            EnablePointlightShadows = EPointLightShadowMode::PLS_UPDATE_DYNAMIC;
            PointlightShadowKernel = E_ShadowKernelQuality::SHADOW_KERNEL_PCSS;
            EnablePointlightDynamicCasters = true;
            WorldShadowRangeScale = 1.25f;
            NumShadowCascades = MAX_SUPPORTED_CSM_CASCADES;
            ShadowCascadePCFLimit = 1;
            ShadowSoftness = 1.0f;
            ShadowMapSize = 2048;
            PointlightShadowMapSize = 256;
            break;
        case E_ShadowQuality::SHADOW_QUALITY_VERY_HIGH:
            EnableShadows = true;
            CSMShadowKernel = E_ShadowKernelQuality::SHADOW_KERNEL_PCSS;
            EnablePointlightShadows = EPointLightShadowMode::PLS_UPDATE_DYNAMIC;
            PointlightShadowKernel = E_ShadowKernelQuality::SHADOW_KERNEL_PCSS;
            EnablePointlightDynamicCasters = true;
            WorldShadowRangeScale = 1.5f;
            NumShadowCascades = MAX_SUPPORTED_CSM_CASCADES;
            ShadowCascadePCFLimit = 2;
            ShadowSoftness = DefaultShadowSoftnessForQuality( ShadowQuality );
            ShadowMapSize = 4096;
            PointlightShadowMapSize = 256;
            break;
        case E_ShadowQuality::SHADOW_QUALITY_EXTREME:
            EnableShadows = true;
            CSMShadowKernel = E_ShadowKernelQuality::SHADOW_KERNEL_PCSS;
            EnablePointlightShadows = EPointLightShadowMode::PLS_UPDATE_DYNAMIC;
            PointlightShadowKernel = E_ShadowKernelQuality::SHADOW_KERNEL_PCSS;
            EnablePointlightDynamicCasters = true;
            WorldShadowRangeScale = 1.75f;
            NumShadowCascades = MAX_SUPPORTED_CSM_CASCADES;
            ShadowCascadePCFLimit = 2;
            ShadowSoftness = DefaultShadowSoftnessForQuality( ShadowQuality );
            ShadowMapSize = 8192;
            PointlightShadowMapSize = 256;
            break;
        default:
            ShadowQuality = E_ShadowQuality::SHADOW_QUALITY_MEDIUM;
            ApplyShadowQualitySettings();
            break;
        }
        // Keep the internal compatibility enum aligned with the public
        // Enabled/Dynamic shadows switches. This prevents a preset with
        // dynamic casters disabled from accidentally entering the dynamic
        // resource/update path before the Advanced menu is opened.
        if ( EnablePointlightShadows != EPointLightShadowMode::PLS_DISABLED ) {
            EnablePointlightShadows = EnablePointlightDynamicCasters
                ? EPointLightShadowMode::PLS_UPDATE_DYNAMIC
                : EPointLightShadowMode::PLS_STATIC_ONLY;
        }
        // Medium and above use the softer 2.0 pointlight profile, while CSM
        // softness remains at its own quality-specific value.
        PointlightShadowSoftness = static_cast<int>( ShadowQuality )
            >= static_cast<int>( E_ShadowQuality::SHADOW_QUALITY_MEDIUM )
            ? 2.0f
            : ShadowSoftness;
    }

    // Pointlight shadows use the static path by default. Enabling animated
    // casters permits the dynamic overlay for eligible light sources.
    bool UseDynamicPointlightNpcShadows() const {
        return EnablePointlightDynamicCasters
            && EnablePointlightShadows == EPointLightShadowMode::PLS_UPDATE_DYNAMIC;
    }

    bool AreWindEffectsEnabled() const {
        return WindEffectsEnabled == EWindEffectsState::ENABLED;
    }

    E_ShadowKernelQuality GetShadowKernelQuality() const {
        return CSMShadowKernel;
    }

    E_ShadowKernelQuality GetPointlightShadowKernelQuality() const {
        return PointlightShadowKernel;
    }

    /** Rendering options */
    int FpsLimit;
    int FpsLimitLastEnabled;
    bool DrawVOBs;
    bool DrawDynamicVOBs;
    int DrawWorldMesh;
    bool DrawSkeletalMeshes;
    bool DrawMobs;
    bool DrawParticleEffects;
    bool DrawSky;
    bool DrawFog;
    float FogRange;
    EWindEffectsState WindEffectsEnabled;
    bool HeroAffectsObjects;
    bool DrawG1ForestPortals;
    bool DrawRainThroughTransformFeedback;
    bool EnableHDR;
    bool EnableVSync;
    bool FastShadows;
    bool ReplaceSunDirection;
    bool AtmosphericScattering;
    bool ShowSkeletalVertexNormals;
    bool EnableDynamicLighting;
    bool WireframeWorld;
    bool WireframeVobs;
    E_ShadowFilterMode ShadowFilterMode;
    float PCSSLightSize;
    bool EnableShadows;
    // Deprecated ABI field. The threaded shadow-culling implementation was
    // removed; keep this slot so external settings consumers retain offsets.
    bool ThreadedShadowCulling;
    int ShadowCascadePCFLimit;
    E_ShadowFrustumCulling ShadowFrustumCullingMode;
    bool DrawShadowGeometry;
    bool VegetationAlphaToCoverage;
    bool DisableWatermark;
    bool DisableRendering;
    bool DisableDrawcalls;
    // Deferred depth prepass can reduce G-buffer overdraw in GPU-bound scenes.
    bool DoZPrepass;
    bool EnableAutoupdates;
    bool EnableSSR;
    float SSRStrength;
    float WaterCubemapStrength;
    bool EnableSSS;
    float SSSIntensity;
    bool EnableParticleLighting;
    float ParticleLightingStrength;
    bool EnableDoF;
    bool DoFGaussBlur;
    float DoFFocusDistance;
    float DoFFocusRange;
    float DoFBokehRadius;
    float DoFMaxBlur;
    float DoFNearBlurDistance;
    float DoFNearBlurStrength;
    bool EnableMotionBlur;
    bool SortRenderQueue;
    EPointLightShadowMode EnablePointlightShadows;
    // ABI padding for removed pointlight update controls. These fields must
    // remain inert so GDX_GetRendererSettings() keeps its historical layout.
    bool ReservedPointlightUpdatePolicy;
    bool EnableTiledLighting;
    E_RendererMode RendererMode;
    bool DrawSectionIntersections;

    int MaxNumFaces;

    float SharpenFactor;

    int SectionDrawRadius;
    float IndoorVobDrawRadius;
    float OutdoorVobDrawRadius;
    float SkeletalMeshDrawRadius;
    float OutdoorSmallVobDrawRadius;
    float SmallVobSize;
    float WorldShadowRangeScale;
    int NumShadowCascades;
    float GammaValue;
    float BrightnessValue;
    float SaturationValue;
    int ShadowMapSize;
    int PointlightShadowMapSize;
    int textureMaxSize;

    float WindEffectsStrength;
    float FogGlobalDensity;
    float FogHeightFalloff;
    float FogHeight;
    float3 FogColorMod;
    float3 SunLightColor;
    float SunLightStrength;
    INT2 LoadedResolution;
    int ResolutionScalePercent;
    E_Upscaler Upscaler;

    float HDRLumWhite;
    float HDRMiddleGray;
    float BloomThreshold;
    float BloomStrength;
    float MotionBlurStrength;
    float GothicUIScale;
    float FOVHoriz;
    float FOVVert;

    float ShadowStrength;
    float ShadowAOStrength;
    float WorldAOStrength;
    float ShadowSoftness;

    float GodRayDecay;
    float GodRayWeight;
    float GodRayDensity;
    float GodRayStrength;
    float3 GodRayColorMod;
    bool EnableGodRays;

    XeGTAOConfig XegtaoSettings;
    AOMode AoMode;
    float AOStrength;

    bool FixViewFrustum;

    float RainRadiusRange;
    float RainHeightRange;
    UINT RainNumParticles;
    bool RainMoveParticles;
    bool RainUseInitialSet;
    XMFLOAT3 RainGlobalVelocity;
    float RainSceneWettness;

    float RainSunLightStrength;
    XMFLOAT3 RainFogColor;
    float RainFogDensity;

    bool EnableRain;

    bool LimitLightIntesity;
    bool AllowNormalmaps;
    bool EnableParallaxOcclusionMapping;
    float ParallaxOcclusionStrength;

    bool AllowNumpadKeys;
    bool EnableDebugLog;

    bool EnableCustomFontRendering;
    bool ForceFOV;
    bool DisplayFlip;
    bool LowLatency;
    bool HDR_Monitor;
    bool StretchWindow;
    int ChangeWindowPreset;
    bool SmoothShadowCameraUpdate;
    float SmoothShadowFrequency;
    bool EnableInactiveFpsLock;
    bool MTResoureceManager;
    bool CompressBackBuffer;
    bool AnimateStaticVobs;
    bool RunInSpacerNet;
    bool BinkVideoRunning;
    bool EnableWaterAnimation;
    E_AntiAliasingMode AntiAliasingMode;
    E_SharpeningMode SharpeningMode;
    E_GraphicsPreset GraphicsPreset;
    
    struct {
        struct {
            bool DisplayVelocity;
        } Velocity;
        struct {
            bool LazyCascadeUpdate;
            float ExtendBack;
            float ExtendFront;
            float ExtendSide;
            float Lambda;
            float Bias;
        } ShadowCascades;
        struct {
            bool CullVobs;
            bool CullBspSections;
        } Culling;
        struct {
            bool EnableDriverExtensions;
            bool UseWorldSectionBVH;
            bool UseMDI;
            bool UseLayeredRendering;
            bool UseShadowAtlas;
            bool UseScreenSpaceShadowMask;
            bool ForceFeatureLevel10;
        } FeatureSet;
    } DebugSettings;

    // Appended to preserve every pre-existing renderer-settings field offset.
    E_D3D11Language D3D11Language;
    bool EnableDynamicClouds;
    XMFLOAT3 NightRainMidColor;
    XMFLOAT3 NightRainFarColor;
    XMFLOAT3 NightRainSkyColor;
    float NightRainWorldHazeStrength;
    float NightRainSkyHazeStrength;
    float NightRainMidInfluence;
    float NightRainVeryFarInfluence;
    float NightRainFarMaxLuma;
    float NightRainVeryFarMaxLuma;
    float DayRainAtmosphereStrength;
    float DynamicCloudDensity;
    float DynamicCloudScale;
    float DynamicCloudHeight;
    float DynamicCloudDistance;
    float DynamicCloudSpeed;
    float DynamicCloudSunLight;
    XMFLOAT3 DynamicCloudDayColor;
    XMFLOAT3 DynamicCloudRainColor;
    XMFLOAT3 DynamicCloudNightColor;
    XMFLOAT3 OceanWaterColor;
    float OceanWaterColorStrength;
    float NightNearBrightness;
    float NightFogBrightness;
    float NightDarkeningStart;
    float NightDarkeningRange;
    float NightDarkeningMax;
    E_GodRayMode GodRayMode;
    // Appended so existing renderer-settings field offsets remain unchanged.
    E_ShadowQuality ShadowQuality;
    // Appended so every pre-existing renderer-settings field offset remains unchanged.
    float ShadowCasterMinTexels;
    // Master switch for all Advanced-menu overrides and test options. It is
    // persisted as Advanced/Enabled in Settings.ini.
    bool AdvancedPerformanceOptions;
    // Advanced-menu world/visual test switches. They are persisted with the
    // Advanced_ prefix when the master switch is enabled.
    bool AdvancedWaterAnimation;
    bool AdvancedCityWindowTransparency;
    // Normal F11 option. It controls procedural puddles; standard wet-ground
    // reflections, rain particles, impacts, and the rain shadowmap
    // remain independent.
    bool RainPuddles;
    // Advanced shadow controls. Shadow Quality initializes these values; the
    // pointlight dynamic-caster field can be changed independently in the
    // Advanced menu while preserving settings/profile compatibility.
    bool EnablePointlightDynamicCasters;
    E_ShadowKernelQuality CSMShadowKernel;
    E_ShadowKernelQuality PointlightShadowKernel;
    // ABI padding for removed pointlight update controls. These fields are not
    // user settings and must never affect runtime behaviour.
    int ReservedPointlightUpdateIntervalMs;
    int ReservedPointlightUpdateBudget;
    // Advanced-only pointlight softness override.
    float PointlightShadowSoftness;
    // Appended so all existing renderer-settings field offsets remain stable.
    // Backlit vegetation is enabled by default and can be disabled only by
    // the Advanced master switch.
    bool AdvancedBacklitVegetation;
    // Normal F11 option. Level 4 keeps all isolated two-triangle grass cards;
    // lower levels keep a uniform share at every distance. Larger connected
    // polygons remain untouched.
    int GrassDetailsLevel;
    static constexpr int PausedFpsLimitMin = 10;
    static constexpr int PausedFpsLimitMax = 100;
    int PausedFpsLimit = 30;
    /** Skip indoor VOBs/lights in rooms unreachable through active portals (outdoor portal worlds). */
    bool EnablePortalCulling;
    /** Rooms within this distance of the camera are never portal-culled. */
    float PortalCullingNearRadius;
    /** Skip outdoor sun-shadow cascades while fully enclosed indoors with no visible outdoor portal. */
    bool EnablePortalShadowSkip;
    /** Appended at end to keep existing field offsets stable: precipitation mode (Off/Normal/Winter) & footsteps toggle. */
    E_PrecipitationMode PrecipitationMode = PRECIP_NORMAL;
    bool EnableFootsteps = true;
    /** Appended at end to keep existing field offsets stable: F11 Weather System (Off/Simple/Standard/Winter). */
    E_WeatherSystem WeatherSystem = WEATHER_STANDARD;
    bool WeatherWetReflections = true;
    E_SnowCoverMode WeatherSnowCoverMode = SNOW_COVER_ON;
    /** Appended at end to keep existing field offsets stable: Surface Detail strength & Advanced Normalmap/Displacement controls. */
    float SurfaceDetailStrength = 1.0f;
    bool AdvancedDisplacementMapsEnabled = true;
    E_NormalmapConvention NormalmapConvention = NORMALMAP_DIRECTX;
    E_DisplacementPolarity DisplacementPolarity = DISPLACEMENT_STANDARD;
    float AdvancedNormalmapStrength = 1.0f;
    float AdvancedDisplacementStrength = 1.0f;

    void ApplyWeatherSystemSettings() {
        WeatherSystem = WeatherSystemOrDefault( static_cast<int>(WeatherSystem) );
        switch ( WeatherSystem ) {
        case WEATHER_OFF:
            EnableDynamicClouds = false;
            RainPuddles = false;
            EnableRain = false;
            PrecipitationMode = PRECIP_OFF;
            WeatherWetReflections = false;
            WeatherSnowCoverMode = SNOW_COVER_OFF;
            break;
        case WEATHER_SIMPLE:
            EnableDynamicClouds = false;
            RainPuddles = false;
            EnableRain = true;
            PrecipitationMode = PRECIP_NORMAL;
            WeatherWetReflections = false;
            WeatherSnowCoverMode = SNOW_COVER_OFF;
            break;
        case WEATHER_WINTER:
            EnableDynamicClouds = true;
            RainPuddles = true;
            EnableRain = true;
            PrecipitationMode = PRECIP_WINTER;
            WeatherWetReflections = true;
            WeatherSnowCoverMode = SNOW_COVER_PERMANENT;
            break;
        case WEATHER_STANDARD:
        default:
            EnableDynamicClouds = true;
            RainPuddles = true;
            EnableRain = true;
            PrecipitationMode = PRECIP_NORMAL;
            WeatherWetReflections = true;
            WeatherSnowCoverMode = SNOW_COVER_ON;
            break;
        }
    }

    E_WeatherSystem GetEffectiveWeatherSystem() const {
        return WeatherSystemOrDefault( static_cast<int>(WeatherSystem) );
    }

    E_SnowCoverMode GetEffectiveSnowCoverMode() const {
        return SnowCoverModeOrDefault( static_cast<int>(WeatherSnowCoverMode) );
    }

    bool MatchesWeatherSystemPreset( E_WeatherSystem preset ) const {
        const E_PrecipitationMode precip = GetEffectivePrecipitationMode();
        const E_SnowCoverMode snowCover = GetEffectiveSnowCoverMode();
        switch ( preset ) {
        case WEATHER_OFF:
            return precip == PRECIP_OFF && !EnableDynamicClouds && !RainPuddles
                && !WeatherWetReflections && snowCover == SNOW_COVER_OFF;
        case WEATHER_SIMPLE:
            return precip == PRECIP_NORMAL && !EnableDynamicClouds && !RainPuddles
                && !WeatherWetReflections && snowCover == SNOW_COVER_OFF;
        case WEATHER_WINTER:
            return precip == PRECIP_WINTER && EnableDynamicClouds && RainPuddles
                && WeatherWetReflections && snowCover == SNOW_COVER_PERMANENT;
        case WEATHER_STANDARD:
        default:
            return precip == PRECIP_NORMAL && EnableDynamicClouds && RainPuddles
                && WeatherWetReflections && snowCover == SNOW_COVER_ON;
        }
    }

    bool DetectMatchingWeatherSystemPreset( E_WeatherSystem& outPreset ) const {
        constexpr E_WeatherSystem presets[] = {
            WEATHER_OFF,
            WEATHER_SIMPLE,
            WEATHER_STANDARD,
            WEATHER_WINTER,
        };
        for ( const auto preset : presets ) {
            if ( MatchesWeatherSystemPreset( preset ) ) {
                outPreset = preset;
                return true;
            }
        }
        return false;
    }

    bool WeatherSystemMatchesCurrentSettings() const {
        return MatchesWeatherSystemPreset( GetEffectiveWeatherSystem() );
    }

    bool GetEffectiveDynamicClouds() const {
        return EnableDynamicClouds;
    }

    bool GetEffectiveWaterAnimation() const {
        return AdvancedWaterAnimation;
    }

    bool GetEffectiveRainPuddles() const {
        return RainPuddles;
    }

    bool GetEffectiveWetReflections() const {
        return WeatherWetReflections;
    }

    bool GetEffectiveRainEffects() const {
        return GetEffectiveRain();
    }

    bool GetEffectiveSnowAccumulation() const {
        return GetEffectiveSnowCoverMode() != SNOW_COVER_OFF;
    }

    bool GetEffectivePermanentSnowCover() const {
        return GetEffectiveSnowCoverMode() == SNOW_COVER_PERMANENT;
    }

    bool GetEffectiveCityWindowTransparency() const {
        return !AdvancedPerformanceOptions || AdvancedCityWindowTransparency;
    }

    bool GetEffectiveBacklitVegetation() const {
        return !AdvancedPerformanceOptions || AdvancedBacklitVegetation;
    }

    bool GetEffectiveMotionBlur() const {
        return EnableMotionBlur;
    }

    E_PrecipitationMode GetEffectivePrecipitationMode() const {
        return PrecipitationModeOrDefault( static_cast<int>(PrecipitationMode) );
    }

    bool GetEffectiveWinterPrecipitation() const {
        return GetEffectivePrecipitationMode() == PRECIP_WINTER;
    }

    bool GetEffectiveFootsteps() const {
        return !AdvancedPerformanceOptions || EnableFootsteps;
    }

    static E_NormalmapConvention NormalmapConventionOrDefault( int value ) {
        return value == NORMALMAP_OPENGL ? NORMALMAP_OPENGL : NORMALMAP_DIRECTX;
    }

    static E_DisplacementPolarity DisplacementPolarityOrDefault( int value ) {
        return value == DISPLACEMENT_INVERTED ? DISPLACEMENT_INVERTED : DISPLACEMENT_STANDARD;
    }

    bool GetEffectiveNormalmaps() const {
        return AllowNormalmaps;
    }

    bool GetEffectiveDisplacementMaps() const {
        return AllowNormalmaps && EnableParallaxOcclusionMapping
            && (!AdvancedPerformanceOptions || AdvancedDisplacementMapsEnabled);
    }

    float GetEffectiveSurfaceDetailStrength() const {
        return AllowNormalmaps ? std::clamp( SurfaceDetailStrength, 0.0f, 2.0f ) : 0.0f;
    }

    float GetEffectiveNormalmapStrength() const {
        return GetEffectiveSurfaceDetailStrength()
            * (AdvancedPerformanceOptions ? std::clamp( AdvancedNormalmapStrength, 0.0f, 2.0f ) : 1.0f);
    }

    float GetEffectiveDisplacementStrength() const {
        return GetEffectiveDisplacementMaps()
            ? GetEffectiveSurfaceDetailStrength()
                * (AdvancedPerformanceOptions ? std::clamp( AdvancedDisplacementStrength, 0.0f, 2.0f ) : 1.0f)
            : 0.0f;
    }

    E_NormalmapConvention GetEffectiveNormalmapConvention() const {
        return AdvancedPerformanceOptions
            ? NormalmapConventionOrDefault( static_cast<int>(NormalmapConvention) )
            : NORMALMAP_DIRECTX;
    }

    E_DisplacementPolarity GetEffectiveDisplacementPolarity() const {
        return AdvancedPerformanceOptions
            ? DisplacementPolarityOrDefault( static_cast<int>(DisplacementPolarity) )
            : DISPLACEMENT_STANDARD;
    }

    bool GetEffectiveRain() const {
        return GetEffectivePrecipitationMode() != PRECIP_OFF;
    }

    bool GetEffectiveLazyCascadeUpdate() const {
        return DebugSettings.ShadowCascades.LazyCascadeUpdate;
    }

    bool GetEffectiveDoZPrepass() const {
        return DoZPrepass;
    }

    bool GetEffectiveWorldSectionBVH() const {
        return DebugSettings.FeatureSet.UseWorldSectionBVH;
    }

    bool AreGodRaysEnabled() const {
        return EnableGodRays;
    }

    void NormalizeGodRayMode( bool featureLevel10Compatibility ) {
        if ( !EnableGodRays ) {
            GodRayMode = E_GodRayMode::GODRAYS_OFF;
            return;
        }
        GodRayMode = featureLevel10Compatibility
            ? E_GodRayMode::GODRAYS_LOW
            : E_GodRayMode::GODRAYS_HIGH;
    }
    static int SnapFSRResolutionScale( int value ) {
        constexpr int levels[] = { 100, 83, 75, 66, 50, 33 };
        const int clampedValue = std::clamp( value, 33, 100 );
        int nearestLevel = levels[0];
        int nearestDistance = nearestLevel > clampedValue
            ? nearestLevel - clampedValue
            : clampedValue - nearestLevel;

        for ( int level : levels ) {
            const int distance = level > clampedValue
                ? level - clampedValue
                : clampedValue - level;
            if ( distance < nearestDistance ) {
                nearestLevel = level;
                nearestDistance = distance;
        }
        }
        return nearestLevel;
    }

    void FixupUpscalingSettings() {
        AntiAliasingMode = AntiAliasingModeOrDefault( static_cast<int>( AntiAliasingMode ) );
        Upscaler = UpscalerOrDefault( static_cast<int>(Upscaler) );
        if ( AntiAliasingMode == E_AntiAliasingMode::AA_FSR3 ) {
            Upscaler = E_Upscaler::UPSCALER_FSR_3;
            ResolutionScalePercent = SnapFSRResolutionScale( ResolutionScalePercent );
            return;
        }
        ResolutionScalePercent = std::clamp( ResolutionScalePercent, 100, 200 );
        Upscaler = E_Upscaler::UPSCALER_DEFAULT;
    }

    bool GetUsesTemporalReconstruction() const {
        return AntiAliasingMode == E_AntiAliasingMode::AA_FSR3;
    }
};

struct GothicRendererInfo {
    GothicRendererInfo() {
        VOBVerticesDataSize = 0;
        SkeletalVerticesDataSize = 0;
        Reset();
    }

    void Reset() {
        FrameDrawnTriangles = 0;
        FrameDrawnVobs = 0;
        FPS = 0;
        FrameVobUpdates = 0;
        FrameNumSectionsDrawn = 0;

        FarPlane = 0;
        NearPlane = 0;
        FrameDrawnLights = 0;
        WorldMeshDrawCalls = 0;
        FramePipelineStates = 0;

        StateChanges = 0;
        memset( StateChangesByState, 0, sizeof( StateChangesByState ) );
        RenderStage = STAGE_DRAW_UNKNOWN;
    }

    enum EStateChange {
        SC_TX,
        SC_GS,
        SC_RTVDSV,
        SC_DS,
        SC_HS,
        SC_PS,
        SC_IL,
        SC_VS,
        SC_IB,
        SC_VB,
        SC_RS,
        SC_CB,
        SC_DSS,
        SC_SMPL,
        SC_BS,
        SC_NUM_STATES // Total number of states we have
    };

    unsigned int StateChanges;
    unsigned int StateChangesByState[SC_NUM_STATES];
    unsigned int FramePipelineStates;

    int FrameDrawnTriangles;
    int FrameDrawnVobs;
    int FrameVobUpdates;
    int FrameNumSectionsDrawn;
    int FPS;
    float FarPlane;
    float NearPlane;
    int FrameDrawnLights;
    int WorldMeshDrawCalls;

    unsigned int VOBVerticesDataSize;
    unsigned int SkeletalVerticesDataSize;
    RenderStage RenderStage;
    
    bool IsRenderStageDx11() const {
        return RenderStage > _STAGE_DRAW_DX11_START && RenderStage < _STAGE_DRAW_DX11_END;
    }
};

/** This handles more device specific settings */
struct GothicRendererState {
    GothicRendererState() {
        DepthState.SetDefault();
        BlendState.SetDefault();
        RasterizerState.SetDefault();
        GraphicsState.SetDefault();
        SamplerState.SetDefault();
        TransformState.SetDefault();
        RendererSettings.SetDefault();

        DepthState.SetDirty();
        BlendState.SetDirty();
        RasterizerState.SetDirty();
        SamplerState.SetDirty();
    }

    GothicDepthBufferStateInfo DepthState;

    GothicBlendStateInfo BlendState;

    GothicRasterizerStateInfo RasterizerState;

    GothicSamplerStateInfo SamplerState;

    GothicGraphicsState GraphicsState;
    GothicTransformInfo TransformState;
    GothicRendererSettings RendererSettings;
    GothicRendererInfo RendererInfo;
};
#pragma warning( pop )

