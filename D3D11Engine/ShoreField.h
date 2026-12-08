#pragma once
#include <map>
#include <memory>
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

private:
    std::unique_ptr<D3D11Texture> Texture;
    std::unique_ptr<D3D11Texture> SurfaceHeightTexture;
    DirectX::XMFLOAT4 Mapping = {};
};
