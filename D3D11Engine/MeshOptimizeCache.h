#pragma once
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include <Windows.h>
#include "D3D11VertexBuffer.h"
#include "ShaderCacheHash.h"

namespace MeshOptimizeCache {

constexpr uint32_t MESH_OPT_MAGIC = 0x54504F4Du; // 'MOPT'
constexpr uint32_t MESH_OPT_VERSION = 1u;
constexpr size_t MAX_MEMORY_CACHE_BYTES = 256u * 1024u * 1024u;
constexpr size_t DISK_CACHE_MIN_INDICES = 60u;

#pragma pack(push, 1)
struct DiskCacheHeader {
    uint32_t Magic;
    uint32_t Version;
    uint64_t KeyHash;
    uint32_t Stride;
    uint32_t VertexCount;
    uint32_t IndexCount;
    uint32_t ShadowIndexCount;
};
#pragma pack(pop)

struct MemoryEntry {
    std::vector<uint8_t> VerticesBytes;
    std::vector<VERTEX_INDEX> Indices;
    std::vector<VERTEX_INDEX> ShadowIndices;

    size_t ByteSize() const noexcept {
        return VerticesBytes.size()
            + Indices.size() * sizeof( VERTEX_INDEX )
            + ShadowIndices.size() * sizeof( VERTEX_INDEX );
    }
};

namespace detail {
    inline std::mutex g_Mutex;
    inline bool g_MemoryEnabled = false;
    inline size_t g_MemoryBytes = 0;
    inline std::unordered_map<uint64_t, MemoryEntry> g_MemoryEntries;

    inline uint64_t ComputeKey(
        const VERTEX_INDEX* indices,
        size_t indexCount,
        const void* vertices,
        size_t vertexCount,
        size_t stride,
        bool wantShadow ) noexcept
    {
        uint64_t h = ShaderCacheHash::FNV1A_OFFSET_BASIS;
        const uint64_t s64 = static_cast<uint64_t>(stride);
        const uint64_t vc64 = static_cast<uint64_t>(vertexCount);
        const uint64_t ic64 = static_cast<uint64_t>(indexCount);
        const uint8_t sw = wantShadow ? 1u : 0u;
        ShaderCacheHash::HashCombinePod( h, s64 );
        ShaderCacheHash::HashCombinePod( h, vc64 );
        ShaderCacheHash::HashCombinePod( h, ic64 );
        ShaderCacheHash::HashCombinePod( h, sw );
        ShaderCacheHash::HashCombineBytes( h, indices, indexCount * sizeof( VERTEX_INDEX ) );
        ShaderCacheHash::HashCombineBytes( h, vertices, vertexCount * stride );
        return h;
    }

    inline std::filesystem::path MakeDiskPath( const std::filesystem::path& startDir, uint64_t key ) {
        const std::string hex = ShaderCacheHash::ToHexString( key );
        return startDir / L"system" / L"GD3D11" / L"cache" / L"meshes" / hex.substr( 0, 2 ) / (hex + ".mopt");
    }

    inline void StoreInMemory(
        uint64_t key,
        const void* vertices,
        size_t vertexCount,
        size_t stride,
        const VERTEX_INDEX* indices,
        size_t indexCount,
        const std::vector<VERTEX_INDEX>* shadowIndices )
    {
        std::lock_guard<std::mutex> lock( g_Mutex );
        if ( !g_MemoryEnabled || g_MemoryEntries.find( key ) != g_MemoryEntries.end() ) {
            return;
        }

        const size_t vBytes = vertexCount * stride;
        const size_t iBytes = indexCount * sizeof( VERTEX_INDEX );
        const size_t sBytes = shadowIndices ? shadowIndices->size() * sizeof( VERTEX_INDEX ) : 0;
        if ( g_MemoryBytes + vBytes + iBytes + sBytes > MAX_MEMORY_CACHE_BYTES ) {
            return;
        }

        MemoryEntry entry;
        entry.VerticesBytes.resize( vBytes );
        std::memcpy( entry.VerticesBytes.data(), vertices, vBytes );
        entry.Indices.assign( indices, indices + indexCount );
        if ( shadowIndices && !shadowIndices->empty() ) {
            entry.ShadowIndices = *shadowIndices;
        }

        g_MemoryBytes += entry.ByteSize();
        g_MemoryEntries.emplace( key, std::move( entry ) );
    }

    inline bool TryLoadFromDisk(
        const std::filesystem::path& cacheFile,
        uint64_t key,
        void* vertices,
        size_t vertexCount,
        size_t stride,
        VERTEX_INDEX* indices,
        size_t indexCount,
        std::vector<VERTEX_INDEX>* outShadowIndices )
    {
        std::error_code ec;
        if ( !std::filesystem::exists( cacheFile, ec ) ) {
            return false;
        }

        std::ifstream in( cacheFile, std::ios::binary );
        if ( !in ) {
            return false;
        }

        DiskCacheHeader header = {};
        in.read( reinterpret_cast<char*>(&header), sizeof( header ) );
        if ( !in || header.Magic != MESH_OPT_MAGIC || header.Version != MESH_OPT_VERSION
            || header.KeyHash != key || header.Stride != static_cast<uint32_t>(stride)
            || header.VertexCount != static_cast<uint32_t>(vertexCount)
            || header.IndexCount != static_cast<uint32_t>(indexCount) ) {
            return false;
        }
        if ( outShadowIndices == nullptr && header.ShadowIndexCount != 0 ) {
            return false;
        }

        const size_t vBytes = vertexCount * stride;
        const size_t iBytes = indexCount * sizeof( VERTEX_INDEX );
        const size_t sBytes = static_cast<size_t>(header.ShadowIndexCount) * sizeof( VERTEX_INDEX );

        std::vector<uint8_t> tmpVerts( vBytes );
        std::vector<VERTEX_INDEX> tmpIndices( indexCount );
        std::vector<VERTEX_INDEX> tmpShadow( header.ShadowIndexCount );

        in.read( reinterpret_cast<char*>(tmpVerts.data()), static_cast<std::streamsize>(vBytes) );
        in.read( reinterpret_cast<char*>(tmpIndices.data()), static_cast<std::streamsize>(iBytes) );
        if ( sBytes > 0 ) {
            in.read( reinterpret_cast<char*>(tmpShadow.data()), static_cast<std::streamsize>(sBytes) );
        }
        if ( !in ) {
            return false;
        }

        std::memcpy( vertices, tmpVerts.data(), vBytes );
        std::memcpy( indices, tmpIndices.data(), iBytes );
        if ( outShadowIndices ) {
            *outShadowIndices = std::move( tmpShadow );
        }
        return true;
    }

    inline void SaveToDisk(
        const std::filesystem::path& cacheFile,
        uint64_t key,
        const void* vertices,
        size_t vertexCount,
        size_t stride,
        const VERTEX_INDEX* indices,
        size_t indexCount,
        const std::vector<VERTEX_INDEX>* shadowIndices )
    {
        std::error_code ec;
        std::filesystem::create_directories( cacheFile.parent_path(), ec );
        if ( ec ) {
            return;
        }

        const std::filesystem::path tmpPath = cacheFile.wstring() + L".tmp."
            + std::to_wstring( GetCurrentProcessId() ) + L"." + std::to_wstring( GetCurrentThreadId() );

        {
            std::ofstream out( tmpPath, std::ios::binary | std::ios::trunc );
            if ( !out ) {
                return;
            }

            DiskCacheHeader header = {};
            header.Magic = MESH_OPT_MAGIC;
            header.Version = MESH_OPT_VERSION;
            header.KeyHash = key;
            header.Stride = static_cast<uint32_t>(stride);
            header.VertexCount = static_cast<uint32_t>(vertexCount);
            header.IndexCount = static_cast<uint32_t>(indexCount);
            header.ShadowIndexCount = shadowIndices ? static_cast<uint32_t>(shadowIndices->size()) : 0u;

            out.write( reinterpret_cast<const char*>(&header), sizeof( header ) );
            out.write( reinterpret_cast<const char*>(vertices), static_cast<std::streamsize>(vertexCount * stride) );
            out.write( reinterpret_cast<const char*>(indices), static_cast<std::streamsize>(indexCount * sizeof( VERTEX_INDEX )) );
            if ( shadowIndices && !shadowIndices->empty() ) {
                out.write( reinterpret_cast<const char*>(shadowIndices->data()),
                    static_cast<std::streamsize>(shadowIndices->size() * sizeof( VERTEX_INDEX )) );
            }

            out.flush();
            if ( !out ) {
                out.close();
                DeleteFileW( tmpPath.c_str() );
                return;
            }
        }

        if ( !MoveFileExW( tmpPath.c_str(), cacheFile.c_str(), MOVEFILE_REPLACE_EXISTING ) ) {
            DeleteFileW( tmpPath.c_str() );
        }
    }
} // namespace detail

inline void SetMemoryCache( bool enabled ) {
    std::lock_guard<std::mutex> lock( detail::g_Mutex );
    detail::g_MemoryEnabled = enabled;
    if ( !enabled ) {
        detail::g_MemoryEntries.clear();
        detail::g_MemoryBytes = 0;
    }
}

inline void OptimizeCached(
    D3D11VertexBuffer* vb,
    VERTEX_INDEX* indices,
    size_t indexCount,
    void* vertices,
    size_t vertexCount,
    size_t stride,
    std::vector<VERTEX_INDEX>* outShadowIndices,
    const std::filesystem::path& startDir )
{
    if ( !vb || !indices || !vertices || indexCount == 0 || vertexCount == 0 || stride == 0 ) {
        return;
    }

    const bool wantShadow = (outShadowIndices != nullptr);
    const uint64_t key = detail::ComputeKey( indices, indexCount, vertices, vertexCount, stride, wantShadow );

    {
        std::lock_guard<std::mutex> lock( detail::g_Mutex );
        if ( detail::g_MemoryEnabled ) {
            auto it = detail::g_MemoryEntries.find( key );
            if ( it != detail::g_MemoryEntries.end()
                && it->second.VerticesBytes.size() == vertexCount * stride
                && it->second.Indices.size() == indexCount
                && ((outShadowIndices == nullptr) == it->second.ShadowIndices.empty()) ) {
                std::memcpy( vertices, it->second.VerticesBytes.data(), it->second.VerticesBytes.size() );
                std::memcpy( indices, it->second.Indices.data(), indexCount * sizeof( VERTEX_INDEX ) );
                if ( outShadowIndices ) {
                    *outShadowIndices = it->second.ShadowIndices;
                }
                return;
            }
        }
    }

    const bool useDisk = !startDir.empty() && indexCount >= DISK_CACHE_MIN_INDICES;
    const std::filesystem::path cacheFile = useDisk ? detail::MakeDiskPath( startDir, key ) : std::filesystem::path();
    if ( useDisk && detail::TryLoadFromDisk( cacheFile, key, vertices, vertexCount, stride, indices, indexCount, outShadowIndices ) ) {
        detail::StoreInMemory( key, vertices, vertexCount, stride, indices, indexCount, outShadowIndices );
        return;
    }

    vb->OptimizeFaces( indices, reinterpret_cast<byte*>(vertices),
        static_cast<unsigned int>(indexCount), static_cast<unsigned int>(vertexCount), static_cast<unsigned int>(stride) );
    vb->OptimizeVertices( indices, reinterpret_cast<byte*>(vertices),
        static_cast<unsigned int>(indexCount), static_cast<unsigned int>(vertexCount), static_cast<unsigned int>(stride), outShadowIndices );

    detail::StoreInMemory( key, vertices, vertexCount, stride, indices, indexCount, outShadowIndices );
    if ( useDisk ) {
        detail::SaveToDisk( cacheFile, key, vertices, vertexCount, stride, indices, indexCount, outShadowIndices );
    }
}

} // namespace MeshOptimizeCache
