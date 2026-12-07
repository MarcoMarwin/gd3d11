#pragma once
#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>
#include "D3D11VertexBuffer.h"
#include "ShaderCacheHash.h"

namespace MeshOptimizeCache {

constexpr size_t MAX_MEMORY_CACHE_BYTES = 256u * 1024u * 1024u;

struct MemoryEntry {
    std::vector<uint8_t> VerticesBytes;
    std::vector<VERTEX_INDEX> Indices;
    std::vector<VERTEX_INDEX> ShadowIndices;
    bool HasShadow = false;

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
        entry.HasShadow = (shadowIndices != nullptr);
        if ( shadowIndices && !shadowIndices->empty() ) {
            entry.ShadowIndices = *shadowIndices;
        }

        g_MemoryBytes += entry.ByteSize();
        g_MemoryEntries.emplace( key, std::move( entry ) );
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
    std::vector<VERTEX_INDEX>* outShadowIndices )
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
                && it->second.HasShadow == wantShadow ) {
                std::memcpy( vertices, it->second.VerticesBytes.data(), it->second.VerticesBytes.size() );
                std::memcpy( indices, it->second.Indices.data(), indexCount * sizeof( VERTEX_INDEX ) );
                if ( outShadowIndices ) {
                    *outShadowIndices = it->second.ShadowIndices;
                }
                return;
            }
        }
    }

    vb->OptimizeFaces( indices, reinterpret_cast<byte*>(vertices),
        static_cast<unsigned int>(indexCount), static_cast<unsigned int>(vertexCount), static_cast<unsigned int>(stride) );
    vb->OptimizeVertices( indices, reinterpret_cast<byte*>(vertices),
        static_cast<unsigned int>(indexCount), static_cast<unsigned int>(vertexCount), static_cast<unsigned int>(stride), outShadowIndices );

    detail::StoreInMemory( key, vertices, vertexCount, stride, indices, indexCount, outShadowIndices );
}

} // namespace MeshOptimizeCache
