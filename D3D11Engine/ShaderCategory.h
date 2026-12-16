#pragma once
#include <cstdint>

/** Enum flags for shader categories to enable selective reloading */
enum class ShaderType : byte
{
    None = 0,
    Vertex = 1,
    Pixel = 2,
    Geometry = 3,
    Compute = 4,
    Hull = 5,
    Domain = 6,
};
enum class ShaderCategory : uint32_t {
    None = 0,

    // Shader type categories
    Vertex = 1 << 0,
    Pixel = 1 << 1,
    Geometry = 1 << 2,
    Compute = 1 << 3,
    Hull = 1 << 4,
    Domain = 1 << 5,
    AllTypes = Vertex | Pixel | Geometry | Compute | Hull | Domain,

    // Shader content categories
    LightsAndShadows = 1 << 8,
    Water = 1 << 9,
    Other = 1 << 10,
    Tonemapping = 1 << 11,
    SkyEffects = 1 << 12,
    AllContent = LightsAndShadows | Water | Other | Tonemapping | SkyEffects,

    // Combined: All types and all content
    All = AllTypes | AllContent
};

inline ShaderCategory operator|( ShaderCategory a, ShaderCategory b ) {
    return static_cast<ShaderCategory>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

inline ShaderCategory operator&( ShaderCategory a, ShaderCategory b ) {
    return static_cast<ShaderCategory>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}

inline ShaderCategory& operator|=( ShaderCategory& a, ShaderCategory b ) {
    a = a | b;
    return a;
}

inline bool HasCategory( ShaderCategory flags, ShaderCategory category ) {
    return (static_cast<uint32_t>(flags) & static_cast<uint32_t>(category)) != 0;
}

enum EVERTEX_INPUT_LAYOUT : std::uint8_t {
    VERTEX_INPUT_LAYOUT_NONE,
    VERTEX_INPUT_LAYOUT_1,
    VERTEX_INPUT_LAYOUT_3_VS_ExSkeletal,
    VERTEX_INPUT_LAYOUT_6_Lines,
    VERTEX_INPUT_LAYOUT_7_VS_XYZRHW_DIF_T1,
    VERTEX_INPUT_LAYOUT_10_VS_ExInstancedObj,
    VERTEX_INPUT_LAYOUT_11_VS_ParticlePoint,
    VERTEX_INPUT_LAYOUT_13,
    VERTEX_INPUT_LAYOUT_14_VS_ExNodeInstanced,
    VERTEX_INPUT_LAYOUT_15_VS_DecalInstanced,
    VERTEX_INPUT_LAYOUT_10_VS_ExInstancedObj_NoMotion,
    VERTEX_INPUT_LAYOUT_14_VS_ExNodeInstanced_NoMotion,
    VERTEX_INPUT_LAYOUT_POS_ONLY,
    VERTEX_INPUT_LAYOUT_WORLD_TESS,
    _VERTEX_INPUT_LAYOUT_COUNT,
};
