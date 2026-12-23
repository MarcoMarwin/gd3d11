#include "pch.h"
#include "ShoreField.h"
#include "Engine.h"
#include "D3D11GraphicsEngineBase.h"
#include "D3D11Texture.h"
#include "GothicAPI.h"
#include "WorldObjects.h"
#include "zCMaterial.h"
#include <DirectXPackedVector.h>
#include <climits>
#include <chrono>
#include <vector>
#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace {
    constexpr int   kMaxResolution = 1024;
    constexpr float kMinCellSize = 64.0f;          // world units per texel
    constexpr float kSeaMargin = 4000.0f;          // how far past the land the field reaches out to sea
    constexpr float kFlatWaterNormalY = 0.77f;     // steeper water is a waterfall, not a surface
    constexpr float kFloorBelowSurface = 5.0f;     // ground this far under the water is its floor
    constexpr float kOverhangClearance = 250.0f;   // ground this high over a floor is a bridge or arch, not shore
    constexpr float kNoFloorDepth = 5000.0f;
    constexpr float kMaxDistance = 30000.0f;
    constexpr float kNone = -FLT_MAX;
    constexpr float kFar = 1e20f;                  // distance transform: not a site
    constexpr int   kBlurRadius = 2;               // texels; smooths the seaward direction
    constexpr float kMinIslandSpan = 3500.0f;      // world units (35m); smaller isolated land clusters in water are obstacles, not shores
    constexpr float kMinIslandArea = 8000000.0f;   // world units² (800m²); smaller isolated footprints don't generate their own circular surf

    enum class ETriangleKind { Skip, Water, Ground };

    struct Grid {
        int Width = 0;
        int Height = 0;
        float MinX = 0.0f;
        float MinZ = 0.0f;
        float Cell = 1.0f;
        size_t Index( int x, int z ) const { return static_cast<size_t>( z ) * Width + x; }
        size_t Count() const { return static_cast<size_t>( Width ) * Height; }
    };

    ETriangleKind ClassifyMesh( const MeshKey& key ) {
        if ( !key.Info ) return ETriangleKind::Skip;
        if ( key.Info->MaterialType == MaterialInfo::MT_Water || key.Info->MaterialType == MaterialInfo::MT_Ocean ) return ETriangleKind::Water;
        switch ( key.Info->MaterialType ) {
        case MaterialInfo::MT_Portal:
        case MaterialInfo::MT_WaterfallFoam:
        case MaterialInfo::MT_FullAlpha:
            return ETriangleKind::Skip;
        default:
            break;
        }
        if ( key.Material ) {
            const auto alphaFunc = key.Material->GetAlphaFunc();
            if ( alphaFunc > zRND_ALPHA_FUNC_NONE && alphaFunc != zRND_ALPHA_FUNC_TEST ) return ETriangleKind::Skip;
        }
        return ETriangleKind::Ground;
    }

    /** Calls visit( kind, a, b, c ) for every world mesh triangle; flat water only, waterfalls are skipped. */
    template <typename Visit>
    void ForEachTriangle( const std::map<int, std::map<int, WorldMeshSectionInfo>>& sections, Visit&& visit ) {
        for ( const auto& [sx, row] : sections ) {
            for ( const auto& [sz, section] : row ) {
                for ( const auto& [key, mesh] : section.WorldMeshes ) {
                    if ( !mesh ) continue;
                    const ETriangleKind kind = ClassifyMesh( key );
                    if ( kind == ETriangleKind::Skip ) continue;

                    const size_t vertexCount = mesh->Vertices.size();
                    auto position = [&]( VERTEX_INDEX i ) -> const XMFLOAT3& {
                        return reinterpret_cast<const XMFLOAT3&>( mesh->Vertices[i].Position );
                    };
                    for ( size_t i = 0; i + 2 < mesh->Indices.size(); i += 3 ) {
                        const VERTEX_INDEX i0 = mesh->Indices[i], i1 = mesh->Indices[i + 1], i2 = mesh->Indices[i + 2];
                        if ( i0 >= vertexCount || i1 >= vertexCount || i2 >= vertexCount ) continue;
                        const XMFLOAT3& a = position( i0 );
                        const XMFLOAT3& b = position( i1 );
                        const XMFLOAT3& c = position( i2 );
                        if ( kind == ETriangleKind::Water ) {
                            const XMVECTOR n = XMVector3Cross( XMVectorSubtract( XMLoadFloat3( &b ), XMLoadFloat3( &a ) ),
                                                               XMVectorSubtract( XMLoadFloat3( &c ), XMLoadFloat3( &a ) ) );
                            const float len = XMVectorGetX( XMVector3Length( n ) );
                            if ( len <= 0.0f || std::abs( XMVectorGetY( n ) ) < kFlatWaterNormalY * len ) continue;
                        }
                        visit( kind, a, b, c );
                    }
                }
            }
        }
    }

    /** Visits every texel center inside the triangle's xz projection with its height there, plus the texels
        of its corners, so slivers (cliff faces) and small triangles still leave a mark. */
    template <typename Write>
    void RasterizeTopDown( const Grid& g, const XMFLOAT3& a, const XMFLOAT3& b, const XMFLOAT3& c, Write&& write ) {
        // Grid space: texel centers sit on integer coordinates
        const float ax = ( a.x - g.MinX ) / g.Cell - 0.5f, az = ( a.z - g.MinZ ) / g.Cell - 0.5f;
        const float bx = ( b.x - g.MinX ) / g.Cell - 0.5f, bz = ( b.z - g.MinZ ) / g.Cell - 0.5f;
        const float cx = ( c.x - g.MinX ) / g.Cell - 0.5f, cz = ( c.z - g.MinZ ) / g.Cell - 0.5f;

        auto splat = [&]( float x, float z, float y ) {
            const int ix = static_cast<int>( std::lround( x ) );
            const int iz = static_cast<int>( std::lround( z ) );
            if ( ix >= 0 && iz >= 0 && ix < g.Width && iz < g.Height ) write( g.Index( ix, iz ), y );
        };
        splat( ax, az, a.y );
        splat( bx, bz, b.y );
        splat( cx, cz, c.y );

        const float area = ( bx - ax ) * ( cz - az ) - ( bz - az ) * ( cx - ax );
        if ( std::abs( area ) < 1e-6f ) return;
        const int x0 = std::max( 0, static_cast<int>( std::ceil( std::min( { ax, bx, cx } ) ) ) );
        const int x1 = std::min( g.Width - 1, static_cast<int>( std::floor( std::max( { ax, bx, cx } ) ) ) );
        const int z0 = std::max( 0, static_cast<int>( std::ceil( std::min( { az, bz, cz } ) ) ) );
        const int z1 = std::min( g.Height - 1, static_cast<int>( std::floor( std::max( { az, bz, cz } ) ) ) );
        const float invArea = 1.0f / area;
        for ( int z = z0; z <= z1; ++z ) {
            const float pz = static_cast<float>( z );
            for ( int x = x0; x <= x1; ++x ) {
                const float px = static_cast<float>( x );
                const float w0 = ( ( cx - bx ) * ( pz - bz ) - ( cz - bz ) * ( px - bx ) ) * invArea;
                const float w1 = ( ( ax - cx ) * ( pz - cz ) - ( az - cz ) * ( px - cx ) ) * invArea;
                const float w2 = 1.0f - w0 - w1;
                if ( w0 < 0.0f || w1 < 0.0f || w2 < 0.0f ) continue;
                write( g.Index( x, z ), w0 * a.y + w1 * b.y + w2 * c.y );
            }
        }
    }

    /** Felzenszwalb-Huttenlocher squared distance transform of one row or column, in texels. */
    void DistanceTransform1D( const float* f, float* d, int n, int* v, double* z ) {
        int k = 0;
        v[0] = 0;
        z[0] = -1e30;
        z[1] = 1e30;
        for ( int q = 1; q < n; ++q ) {
            double s;
            for ( ;; ) {
                const int p = v[k];
                s = ( ( static_cast<double>( f[q] ) + static_cast<double>( q ) * q )
                    - ( static_cast<double>( f[p] ) + static_cast<double>( p ) * p ) ) / ( 2.0 * q - 2.0 * p );
                if ( s > z[k] ) break;
                --k;   // z[0] is -inf, so this stops at 0
            }
            ++k;
            v[k] = q;
            z[k] = s;
            z[k + 1] = 1e30;
        }
        k = 0;
        for ( int q = 0; q < n; ++q ) {
            while ( z[k + 1] < q ) ++k;
            const double dq = static_cast<double>( q - v[k] );
            d[q] = static_cast<float>( dq * dq + f[v[k]] );
        }
    }

    /** In place: 0 at sites, kFar elsewhere -> squared distance in texels to the nearest site. */
    void DistanceTransform2D( std::vector<float>& field, const Grid& g ) {
        const int n = std::max( g.Width, g.Height );
        std::vector<float> f( n ), d( n );
        std::vector<int> v( n );
        std::vector<double> z( n + 1 );
        for ( int x = 0; x < g.Width; ++x ) {
            for ( int iz = 0; iz < g.Height; ++iz ) f[iz] = field[g.Index( x, iz )];
            DistanceTransform1D( f.data(), d.data(), g.Height, v.data(), z.data() );
            for ( int iz = 0; iz < g.Height; ++iz ) field[g.Index( x, iz )] = d[iz];
        }
        for ( int iz = 0; iz < g.Height; ++iz ) {
            float* rowData = &field[g.Index( 0, iz )];
            std::copy( rowData, rowData + g.Width, f.begin() );
            DistanceTransform1D( f.data(), rowData, g.Width, v.data(), z.data() );
        }
    }

    /** Separable box blur with clamped edges. */
    void BoxBlur( const std::vector<float>& src, std::vector<float>& dst, const Grid& g, int radius ) {
        std::vector<float> tmp( src.size() );
        const float norm = 1.0f / static_cast<float>( 2 * radius + 1 );
        for ( int iz = 0; iz < g.Height; ++iz ) {
            for ( int x = 0; x < g.Width; ++x ) {
                float sum = 0.0f;
                for ( int k = -radius; k <= radius; ++k ) sum += src[g.Index( std::clamp( x + k, 0, g.Width - 1 ), iz )];
                tmp[g.Index( x, iz )] = sum * norm;
            }
        }
        for ( int iz = 0; iz < g.Height; ++iz ) {
            for ( int x = 0; x < g.Width; ++x ) {
                float sum = 0.0f;
                for ( int k = -radius; k <= radius; ++k ) sum += tmp[g.Index( x, std::clamp( iz + k, 0, g.Height - 1 ) )];
                dst[g.Index( x, iz )] = sum * norm;
            }
        }
    }

    /** Smooths water depth with normalized convolution, skipping sentinel deep-water cells (>= 4500)
        so missing mesh floors or steep dropoffs don't create 1-cell stair-step artifacts. */
    void BlurDepth( std::vector<float>& depth, const Grid& g, int radius ) {
        std::vector<float> tmp = depth;
        for ( int iz = 0; iz < g.Height; ++iz ) {
            for ( int x = 0; x < g.Width; ++x ) {
                float sum = 0.0f;
                float weight = 0.0f;
                for ( int k = -radius; k <= radius; ++k ) {
                    const float val = depth[g.Index( std::clamp( x + k, 0, g.Width - 1 ), iz )];
                    if ( val < 4500.0f ) {
                        sum += val;
                        weight += 1.0f;
                    }
                }
                tmp[g.Index( x, iz )] = ( weight > 0.0f ) ? ( sum / weight ) : kNoFloorDepth;
            }
        }
        for ( int iz = 0; iz < g.Height; ++iz ) {
            for ( int x = 0; x < g.Width; ++x ) {
                float sum = 0.0f;
                float weight = 0.0f;
                for ( int k = -radius; k <= radius; ++k ) {
                    const float val = tmp[g.Index( x, std::clamp( iz + k, 0, g.Height - 1 ) )];
                    if ( val < 4500.0f ) {
                        sum += val;
                        weight += 1.0f;
                    }
                }
                depth[g.Index( x, iz )] = ( weight > 0.0f ) ? ( sum / weight ) : kNoFloorDepth;
            }
        }
    }

    template <typename T>
    void Release( std::vector<T>& v ) { std::vector<T>().swap( v ); }
}

ShoreField::~ShoreField() = default;

std::unique_ptr<ShoreField> ShoreField::Bake( const std::map<int, std::map<int, WorldMeshSectionInfo>>& sections ) {
    ZoneScoped;
    const auto start = std::chrono::steady_clock::now();

    // Bounds: where water and ground overlap, plus a margin out to sea
    XMFLOAT2 waterMin( FLT_MAX, FLT_MAX ), waterMax( -FLT_MAX, -FLT_MAX );
    XMFLOAT2 groundMin( FLT_MAX, FLT_MAX ), groundMax( -FLT_MAX, -FLT_MAX );
    ForEachTriangle( sections, [&]( ETriangleKind kind, const XMFLOAT3& a, const XMFLOAT3& b, const XMFLOAT3& c ) {
        XMFLOAT2& lo = kind == ETriangleKind::Water ? waterMin : groundMin;
        XMFLOAT2& hi = kind == ETriangleKind::Water ? waterMax : groundMax;
        for ( const XMFLOAT3* p : { &a, &b, &c } ) {
            lo.x = std::min( lo.x, p->x ); lo.y = std::min( lo.y, p->z );
            hi.x = std::max( hi.x, p->x ); hi.y = std::max( hi.y, p->z );
        }
    } );
    if ( waterMin.x > waterMax.x || groundMin.x > groundMax.x ) {
        LogInfo() << "Shore field: no flat water next to ground in this world";
        return nullptr;
    }

    Grid g;
    g.MinX = std::max( waterMin.x, groundMin.x ) - kSeaMargin;
    g.MinZ = std::max( waterMin.y, groundMin.y ) - kSeaMargin;
    const float maxX = std::min( waterMax.x, groundMax.x ) + kSeaMargin;
    const float maxZ = std::min( waterMax.y, groundMax.y ) + kSeaMargin;
    if ( maxX <= g.MinX || maxZ <= g.MinZ ) {
        LogInfo() << "Shore field: water and ground don't overlap";
        return nullptr;
    }
    g.Cell = std::max( kMinCellSize, std::max( maxX - g.MinX, maxZ - g.MinZ ) / kMaxResolution );
    g.Width = std::clamp( static_cast<int>( std::ceil( ( maxX - g.MinX ) / g.Cell ) ), 1, kMaxResolution );
    g.Height = std::clamp( static_cast<int>( std::ceil( ( maxZ - g.MinZ ) / g.Cell ) ), 1, kMaxResolution );

    std::vector<uint16_t> texels;
    std::vector<float> surfaceHeights;
    size_t landCount = 0;
    size_t waterCount = 0;
    size_t filteredObstacleCount = 0;
    size_t filteredObstacleCells = 0;
    try {
        // Water surface height, then the ground: the highest point under the water is its floor, anything at
        // or above the surface is dry land unless it is a bridge or arch high above a floor
        std::vector<float> water( g.Count(), kNone );
        std::vector<float> top( g.Count(), kNone );
        std::vector<float> floor( g.Count(), kNone );
        ForEachTriangle( sections, [&]( ETriangleKind kind, const XMFLOAT3& a, const XMFLOAT3& b, const XMFLOAT3& c ) {
            if ( kind != ETriangleKind::Water ) return;
            RasterizeTopDown( g, a, b, c, [&]( size_t i, float y ) { water[i] = std::max( water[i], y ); } );
        } );
        surfaceHeights.resize( g.Count(), -1.0e9f );
        for ( size_t i = 0; i < g.Count(); ++i ) {
            if ( water[i] != kNone ) {
                surfaceHeights[i] = water[i];
            }
        }
        ForEachTriangle( sections, [&]( ETriangleKind kind, const XMFLOAT3& a, const XMFLOAT3& b, const XMFLOAT3& c ) {
            if ( kind != ETriangleKind::Ground ) return;
            RasterizeTopDown( g, a, b, c, [&]( size_t i, float y ) {
                if ( water[i] != kNone && y < water[i] - kFloorBelowSurface ) floor[i] = std::max( floor[i], y );
                else top[i] = std::max( top[i], y );
            } );
        } );

        // Classify; `water` becomes the depth, `top`/`floor` the distance-transform inputs
        // Initial land classification based on geometry and overhangs
        std::vector<uint8_t> land( g.Count(), 0 );
        for ( size_t i = 0; i < g.Count(); ++i ) {
            land[i] = ( top[i] != kNone && ( floor[i] == kNone || top[i] - floor[i] < kOverhangClearance ) ) ? 1 : 0;
        }

        // Topological classification: identify isolated land clusters (obstacles/rocks vs true mainland/islands)
        // Connected component analysis on 8-connected land cells
        std::vector<uint32_t> labels( g.Count(), 0 );
        uint32_t nextLabel = 1;

        struct ComponentInfo {
            size_t cellCount = 0;
            int minX = INT_MAX;
            int maxX = INT_MIN;
            int minZ = INT_MAX;
            int maxZ = INT_MIN;
        };
        std::vector<ComponentInfo> components;
        components.push_back( {} ); // label 0 is water/unassigned

        std::vector<int> queue;
        for ( int iz = 0; iz < g.Height; ++iz ) {
            for ( int x = 0; x < g.Width; ++x ) {
                const size_t startIdx = g.Index( x, iz );
                if ( !land[startIdx] || labels[startIdx] != 0 ) continue;

                const uint32_t label = nextLabel++;
                ComponentInfo info;

                queue.clear();
                queue.push_back( static_cast<int>( startIdx ) );
                labels[startIdx] = label;

                size_t head = 0;
                while ( head < queue.size() ) {
                    const int curIdx = queue[head++];
                    const int cx = curIdx % g.Width;
                    const int cz = curIdx / g.Width;

                    info.cellCount++;
                    info.minX = std::min( info.minX, cx );
                    info.maxX = std::max( info.maxX, cx );
                    info.minZ = std::min( info.minZ, cz );
                    info.maxZ = std::max( info.maxZ, cz );

                    for ( int dz = -1; dz <= 1; ++dz ) {
                        const int nz = cz + dz;
                        if ( nz < 0 || nz >= g.Height ) continue;
                        for ( int dx = -1; dx <= 1; ++dx ) {
                            if ( dx == 0 && dz == 0 ) continue;
                            const int nx = cx + dx;
                            if ( nx < 0 || nx >= g.Width ) continue;

                            const size_t nIdx = g.Index( nx, nz );
                            if ( land[nIdx] && labels[nIdx] == 0 ) {
                                labels[nIdx] = label;
                                queue.push_back( static_cast<int>( nIdx ) );
                            }
                        }
                    }
                }
                components.push_back( info );
            }
        }

        // Find the dominant mainland component (largest cell count)
        uint32_t largestLabel = 0;
        size_t maxCells = 0;
        for ( uint32_t l = 1; l < components.size(); ++l ) {
            if ( components[l].cellCount > maxCells ) {
                maxCells = components[l].cellCount;
                largestLabel = l;
            }
        }

        // Identify obstacles (isolated clusters smaller than minimum island size)
        std::vector<bool> isObstacle( components.size(), false );
        for ( uint32_t l = 1; l < components.size(); ++l ) {
            if ( l == largestLabel ) continue; // Mainland is always preserved!

            const auto& c = components[l];
            const float extentX = static_cast<float>( c.maxX - c.minX + 1 ) * g.Cell;
            const float extentZ = static_cast<float>( c.maxZ - c.minZ + 1 ) * g.Cell;
            const float maxExtent = std::max( extentX, extentZ );
            const float area = static_cast<float>( c.cellCount ) * g.Cell * g.Cell;

            if ( maxExtent < kMinIslandSpan && area < kMinIslandArea ) {
                isObstacle[l] = true;
                filteredObstacleCells += c.cellCount;
                filteredObstacleCount++;
            }
        }

        // Reclassify obstacle cells: demote small isolated clusters from land (so they don't emit circular surf waves)
        for ( size_t i = 0; i < g.Count(); ++i ) {
            const uint32_t l = labels[i];
            if ( l > 0 && isObstacle[l] ) {
                land[i] = 0;
                // If the obstacle geometry is submerged (top < water), it acts as shallow seabed floor.
                // If it is above water (dock, pier, pole, moored boat), preserve the real seabed depth under it
                // instead of creating an artificial 0-depth plateau at the water surface!
                if ( top[i] != kNone && water[i] != kNone && top[i] < water[i] - kFloorBelowSurface ) {
                    floor[i] = ( floor[i] == kNone ) ? top[i] : std::max( floor[i], top[i] );
                }
            }
        }
        Release( labels );
        Release( queue );

        // Finalize classification: `water` becomes depth, `top`/`floor` distance-transform inputs
        for ( size_t i = 0; i < g.Count(); ++i ) {
            float depth = 0.0f;
            if ( !land[i] ) {
                depth = ( water[i] != kNone && floor[i] != kNone ) ? std::min( std::max( water[i] - floor[i], 0.0f ), kNoFloorDepth ) : kNoFloorDepth;
                ++waterCount;
            } else {
                ++landCount;
            }
            water[i] = depth;
            top[i] = land[i] ? 0.0f : kFar;
            floor[i] = land[i] ? kFar : 0.0f;
        }
        if ( landCount == 0 || waterCount == 0 ) {
            LogInfo() << "Shore field: no shoreline (" << landCount << " land, " << waterCount << " water texels)";
            return nullptr;
        }

        // Smooth depth transitions across grid cells and fill missing-floor edge gaps
        BlurDepth( water, g, kBlurRadius );

        DistanceTransform2D( top, g );     // to the nearest land
        DistanceTransform2D( floor, g );   // to the nearest water
        // Signed distance in world units, zero halfway between a land and a water texel
        for ( size_t i = 0; i < g.Count(); ++i ) {
            const float d = land[i] ? -( std::sqrt( floor[i] ) - 0.5f ) : ( std::sqrt( top[i] ) - 0.5f );
            top[i] = std::clamp( d * g.Cell, -kMaxDistance, kMaxDistance );
        }
        Release( land );

        // Seaward direction from the blurred distance; it shortens where two shores meet
        BoxBlur( top, floor, g, kBlurRadius );
        texels.resize( g.Count() * 4 );
        for ( int iz = 0; iz < g.Height; ++iz ) {
            for ( int x = 0; x < g.Width; ++x ) {
                const size_t i = g.Index( x, iz );
                const int xl = std::max( x - 1, 0 ), xr = std::min( x + 1, g.Width - 1 );
                const int zd = std::max( iz - 1, 0 ), zu = std::min( iz + 1, g.Height - 1 );
                const float gx = ( floor[g.Index( xr, iz )] - floor[g.Index( xl, iz )] ) / ( static_cast<float>( xr - xl ) * g.Cell );
                const float gz = ( floor[g.Index( x, zu )] - floor[g.Index( x, zd )] ) / ( static_cast<float>( zu - zd ) * g.Cell );
                texels[i * 4 + 0] = PackedVector::XMConvertFloatToHalf( floor[i] );
                texels[i * 4 + 1] = PackedVector::XMConvertFloatToHalf( water[i] );
                texels[i * 4 + 2] = PackedVector::XMConvertFloatToHalf( std::clamp( gx, -1.0f, 1.0f ) );
                texels[i * 4 + 3] = PackedVector::XMConvertFloatToHalf( std::clamp( gz, -1.0f, 1.0f ) );
            }
        }
    } catch ( const std::bad_alloc& ) {
        LogWarn() << "Shore field: out of memory for " << g.Width << "x" << g.Height << " texels, shore waves and foam fall back to screen space";
        return nullptr;
    }

    auto field = std::make_unique<ShoreField>();
    field->Texture = std::make_unique<D3D11Texture>();
    if ( field->Texture->Init( INT2( g.Width, g.Height ), D3D11Texture::TF_R16G16B16A16_FLOAT, 1, texels.data(), "ShoreField" ) != XR_SUCCESS ) {
        LogWarn() << "Shore field: texture creation failed (" << g.Width << "x" << g.Height << ")";
        return nullptr;
    }
    field->SurfaceHeightTexture = std::make_unique<D3D11Texture>();
    if ( field->SurfaceHeightTexture->Init( INT2( g.Width, g.Height ), D3D11Texture::TF_R32_FLOAT, 1, surfaceHeights.data(), "WaterSurfaceHeight" ) != XR_SUCCESS ) {
        LogWarn() << "Shore field: surface height texture creation failed (" << g.Width << "x" << g.Height << ")";
        field->SurfaceHeightTexture.reset();
    }
    field->Mapping = XMFLOAT4( g.MinX, g.MinZ, 1.0f / ( g.Width * g.Cell ), 1.0f / ( g.Height * g.Cell ) );
    field->Width = g.Width;
    field->Height = g.Height;
    field->MinX = g.MinX;
    field->MinZ = g.MinZ;
    field->Cell = g.Cell;
    field->SurfaceHeights = std::move( surfaceHeights );
    field->Distance.resize( g.Count() );
    field->Depth.resize( g.Count() );
    field->SeawardX.resize( g.Count() );
    field->SeawardZ.resize( g.Count() );
    for ( size_t i = 0; i < g.Count(); ++i ) {
        field->Distance[i] = texels[i * 4 + 0];
        field->Depth[i] = texels[i * 4 + 1];
        field->SeawardX[i] = texels[i * 4 + 2];
        field->SeawardZ[i] = texels[i * 4 + 3];
    }

    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::steady_clock::now() - start ).count();
    LogInfo() << "Shore field: " << g.Width << "x" << g.Height << " texels of " << g.Cell << " units, "
              << landCount << " land / " << waterCount << " water, " << ms << " ms";
    if ( filteredObstacleCount > 0 ) {
        LogInfo() << "Shore field: filtered " << filteredObstacleCount << " small obstacles/rocks ("
                  << filteredObstacleCells << " texels) from shore distance transform";
    }
    return field;
}

void ShoreField::Sample( float x, float z, float& distance, float& depth, float* seaward ) const {
    distance = 30000.0f;
    depth = 5000.0f;
    if ( seaward ) {
        seaward[0] = 0.0f;
        seaward[1] = 0.0f;
    }
    if ( Depth.empty() || Width <= 0 || Height <= 0 ) {
        return;
    }
    const float fx = ( x - MinX ) / Cell - 0.5f;
    const float fz = ( z - MinZ ) / Cell - 0.5f;
    if ( fx < -0.5f || fz < -0.5f || fx > Width - 0.5f || fz > Height - 0.5f ) {
        return;
    }
    const int x0 = std::clamp( static_cast<int>( std::floor( fx ) ), 0, Width - 1 );
    const int z0 = std::clamp( static_cast<int>( std::floor( fz ) ), 0, Height - 1 );
    const int x1 = std::min( x0 + 1, Width - 1 );
    const int z1 = std::min( z0 + 1, Height - 1 );
    const float tx = std::clamp( fx - static_cast<float>( x0 ), 0.0f, 1.0f );
    const float tz = std::clamp( fz - static_cast<float>( z0 ), 0.0f, 1.0f );
    auto lerp2 = [&]( const std::vector<uint16_t>& v ) {
        auto at = [&]( int ix, int iz ) {
            return PackedVector::XMConvertHalfToFloat( v[static_cast<size_t>( iz ) * Width + ix] );
        };
        const float top = at( x0, z0 ) + ( at( x1, z0 ) - at( x0, z0 ) ) * tx;
        const float bottom = at( x0, z1 ) + ( at( x1, z1 ) - at( x0, z1 ) ) * tx;
        return top + ( bottom - top ) * tz;
    };
    distance = lerp2( Distance );
    depth = lerp2( Depth );
    if ( seaward ) {
        seaward[0] = lerp2( SeawardX );
        seaward[1] = lerp2( SeawardZ );
    }
}

float ShoreField::SwellAt( float x, float z, float timeSeconds ) const {
    float distance, depth, seaward[2];
    Sample( x, z, distance, depth, seaward );
    const float coherence = std::min( std::sqrt( seaward[0] * seaward[0] + seaward[1] * seaward[1] ) * 1.25f, 1.0f );
    if ( coherence <= 0.001f || distance > 2600.0f || depth > 420.0f ) {
        return 0.0f;
    }

    auto smooth = []( float e0, float e1, float v ) {
        const float t = std::clamp( ( v - e0 ) / ( e1 - e0 ), 0.0f, 1.0f );
        return t * t * ( 3.0f - 2.0f * t );
    };
    // Matches OceanTess.hlsl and PS_Water.hlsl oblique wind refraction (135 deg) so swim height stays in sync.
    const float refractedDistance = distance - ( x * -0.70710678f + z * 0.70710678f ) * 0.28f;
    const float phase = refractedDistance / 900.0f + timeSeconds / 7.0f;
    const float cycle = phase - std::floor( phase );
    const float waveRise = std::sin( cycle * 6.2831853f ) * 0.5f + 0.5f;
    const float shallowMask = smooth( 10.0f, 75.0f, depth ) * ( 1.0f - smooth( 160.0f, 420.0f, depth ) );
    const float distMask = 1.0f - smooth( 1400.0f, 2600.0f, distance );
    return ( waveRise - 0.35f ) * 16.0f * shallowMask * distMask * coherence;
}

float ShoreField::SampleSurfaceHeight( float x, float z ) const {
    if ( SurfaceHeights.empty() || Width <= 0 || Height <= 0 ) {
        return -1.0e9f;
    }
    const int ix = static_cast<int>( std::floor( ( x - MinX ) / Cell ) );
    const int iz = static_cast<int>( std::floor( ( z - MinZ ) / Cell ) );
    if ( ix < 0 || iz < 0 || ix >= Width || iz >= Height ) {
        return -1.0e9f;
    }
    return SurfaceHeights[static_cast<size_t>( iz ) * Width + ix];
}
