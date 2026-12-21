#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <vector>
#include <DirectXMath.h>

class D3D11Texture;
struct WorldMeshSectionInfo;

/** World-space shoreline field, baked from the world mesh at world load. Per texel (RGBA16F): signed distance to
    the nearest shoreline in world units (positive over water), water depth, and the seaward direction, whose
    length drops where two shores meet. Drives the shore waves and foam in PS_Water.hlsl. */
class ShoreField {
public:
    ~ShoreField();

    /** Null when the world has no flat water near land, or the bake fails. */
    static std::unique_ptr<ShoreField> Bake( const std::map<int, std::map<int, WorldMeshSectionInfo>>& sections );

    D3D11Texture* GetTexture() const { return Texture.get(); }
    D3D11Texture* GetSurfaceHeightTexture() const { return SurfaceHeightTexture.get(); }

    /** xy = world xz of the field's corner, zw = 1 / its extent: uv = ( xz - xy ) * zw. */
    const DirectX::XMFLOAT4& GetMapping() const { return Mapping; }

    /** CPU sampling of baked shoreline distance, water depth, and optional unnormalized seaward xz direction. */
    void Sample( float x, float z, float& distance, float& depth, float* seaward = nullptr ) const;

    /** CPU twin of ComputeOceanShoreSwellHeight in OceanTess.hlsl. */
    float SwellAt( float x, float z, float timeSeconds ) const;

    /** Returns baked flat water surface Y at (x, z), or -1e9f if none. */
    float SampleSurfaceHeight( float x, float z ) const;

private:
    std::unique_ptr<D3D11Texture> Texture;
    std::unique_ptr<D3D11Texture> SurfaceHeightTexture;
    DirectX::XMFLOAT4 Mapping = {};
    std::vector<uint16_t> Distance;
    std::vector<uint16_t> Depth;
    std::vector<uint16_t> SeawardX;
    std::vector<uint16_t> SeawardZ;
    std::vector<float> SurfaceHeights;
    int Width = 0;
    int Height = 0;
    float MinX = 0.0f;
    float MinZ = 0.0f;
    float Cell = 1.0f;
};
