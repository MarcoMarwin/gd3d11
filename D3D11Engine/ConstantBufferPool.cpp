#include "pch.h"
#include "ConstantBufferPool.h"
#include "Logger.h"
#include "D3D11_Helpers.h"
#include <algorithm>
#include <bit>
#include <cstring>

namespace {
    uint32_t HashBytes( const void* data, uint32_t size ) {
        constexpr uint32_t c1 = 0xcc9e2d51;
        constexpr uint32_t c2 = 0x1b873593;
        const uint8_t* p = static_cast<const uint8_t*>( data );
        uint32_t h = 0;

        for ( uint32_t n = size / 4; n; --n, p += 4 ) {
            uint32_t k;
            memcpy( &k, p, sizeof( k ) );
            k *= c1; k = std::rotl( k, 15 ); k *= c2;
            h ^= k; h = std::rotl( h, 13 ); h = h * 5 + 0xe6546b64;
        }

        uint32_t k = 0;
        switch ( size & 3 ) {
        case 3: k ^= static_cast<uint32_t>( p[2] ) << 16; [[fallthrough]];
        case 2: k ^= static_cast<uint32_t>( p[1] ) << 8; [[fallthrough]];
        case 1: k ^= p[0]; k *= c1; k = std::rotl( k, 15 ); k *= c2; h ^= k;
        }

        h ^= size;
        h ^= h >> 16; h *= 0x85ebca6b;
        h ^= h >> 13; h *= 0xc2b2ae35;
        h ^= h >> 16;
        return h;
    }
}

void ConstantBufferPool::Initialize( ID3D11Device* device, uint32_t totalSizeInBytes, const char* debugName, bool allowNoOverwrite ) {
    m_bufferSize = totalSizeInBytes;
    m_currentOffset = 0;
    m_frameIndex = 0;
    m_wrapWarned = false;
    m_allowNoOverwrite = allowNoOverwrite;
    m_debugName = debugName ? debugName : "ConstantBufferPool";

    m_cache.assign( std::bit_ceil( std::max<uint32_t>( m_bufferSize / 256, 1u ) ), CacheEntry{} );
    m_cacheShadow.clear();
    m_cacheStamp = 1;

    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext( &context );
    context.As( &m_Context );

    D3D11_FEATURE_DATA_D3D11_OPTIONS d3d11Options = {};
    if ( !m_Context
        || FAILED( device->CheckFeatureSupport( D3D11_FEATURE_D3D11_OPTIONS, &d3d11Options, sizeof( d3d11Options ) ) )
        || !d3d11Options.ConstantBufferOffsetting ) {
        m_Context.Reset();
        m_bufferSize = 0;
        m_cache.clear();
        m_cacheShadow.clear();
        for ( FrameSlot& frameSlot : m_frames ) {
            frameSlot.Buffer.Reset();
            frameSlot.FrameFence.Reset();
            frameSlot.FencePending = false;
        }
        LogInfo() << m_debugName << ": disabled (ConstantBufferOffsetting unavailable on this device/driver).";
        return;
    }

    D3D11_BUFFER_DESC bufferDesc = {};
    bufferDesc.ByteWidth = m_bufferSize;
    bufferDesc.Usage = D3D11_USAGE_DYNAMIC;
    bufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bufferDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

    D3D11_QUERY_DESC queryDesc = {};
    queryDesc.Query = D3D11_QUERY_EVENT;

    for ( uint32_t i = 0; i < FrameCount; i++ ) {
        FrameSlot& frameSlot = m_frames[i];
        device->CreateBuffer( &bufferDesc, nullptr, frameSlot.Buffer.ReleaseAndGetAddressOf() );
        device->CreateQuery( &queryDesc, frameSlot.FrameFence.ReleaseAndGetAddressOf() );
        frameSlot.FencePending = false;

        SetDebugName( frameSlot.Buffer.Get(), m_debugName + "_frame" + std::to_string( i ) );
    }
}

void ConstantBufferPool::WaitForSlot( FrameSlot& slot ) {
    if ( !slot.FencePending || !m_Context || !slot.FrameFence ) {
        slot.FencePending = false;
        return;
    }

    BOOL signaled = FALSE;
    while ( m_Context->GetData( slot.FrameFence.Get(), &signaled, sizeof( signaled ), 0 ) != S_OK ) {
        Sleep( 0 );
    }

    slot.FencePending = false;
}

void ConstantBufferPool::ResetCache() {
    m_cacheShadow.clear();
    if ( ++m_cacheStamp == 0 ) {
        std::fill( m_cache.begin(), m_cache.end(), CacheEntry{} );
        m_cacheStamp = 1;
    }
}

void ConstantBufferPool::BeginFrame() {
    m_frameIndex = (m_frameIndex + 1) % FrameCount;
    WaitForSlot( m_frames[m_frameIndex] );

    m_currentOffset = 0;
    m_wrapWarned = false;
    m_frameAllocations = 0;
    m_frameCacheHits = 0;
    ResetCache();
}

ConstantBufferAllocation ConstantBufferPool::Allocate( ID3D11DeviceContext* context, const void* pData, uint32_t sizeInBytes, bool allowNoOverwrite ) {
    if ( !context || !pData || sizeInBytes == 0 || m_bufferSize == 0 ) {
        return {};
    }

    uint32_t alignedSize = (sizeInBytes + 255) & ~255;
    if ( alignedSize > m_bufferSize ) {
        return {};
    }

    const bool canNoOverwrite = allowNoOverwrite && m_allowNoOverwrite;
    FrameSlot& slot = m_frames[m_frameIndex];
    if ( !slot.Buffer ) {
        return {};
    }
    ++m_frameAllocations;

    const bool cacheable = sizeInBytes > 0 && sizeInBytes <= MaxCachedSize && !m_cache.empty();
    const uint32_t hash = cacheable ? HashBytes( pData, sizeInBytes ) : 0;
    const uint32_t mask = static_cast<uint32_t>( m_cache.size() ) - 1;

    if ( cacheable && canNoOverwrite ) {
        for ( uint32_t probe = 0, i = hash & mask; probe < MaxCacheProbes; ++probe, i = (i + 1) & mask ) {
            const CacheEntry& e = m_cache[i];
            if ( e.Stamp != m_cacheStamp ) break;
            if ( e.Hash == hash && e.Size == sizeInBytes
                && memcmp( m_cacheShadow.data() + e.ShadowOffset, pData, sizeInBytes ) == 0 ) {
                ++m_frameCacheHits;
                ConstantBufferAllocation hit;
                hit.pBuffer = slot.Buffer.Get();
                hit.offsetInBytes = e.BufferOffset;
                hit.sizeInBytes = alignedSize;
                return hit;
            }
        }
    }

    if ( !canNoOverwrite || m_currentOffset + alignedSize > m_bufferSize ) {
        m_currentOffset = 0;
        ResetCache();
        if ( canNoOverwrite && !m_wrapWarned ) {
            m_wrapWarned = true;
            LogWarn() << m_debugName << " wrapped mid-frame (size " << m_bufferSize
                << " bytes) allocating " << sizeInBytes << " bytes after "
                << m_frameAllocations << " allocations (" << m_frameCacheHits << " cache hits).";
        }
    }

    const D3D11_MAP mapType = ( !canNoOverwrite || m_currentOffset == 0 )
        ? D3D11_MAP_WRITE_DISCARD
        : D3D11_MAP_WRITE_NO_OVERWRITE;
    D3D11_MAPPED_SUBRESOURCE mappedResource;
    if ( FAILED( context->Map( slot.Buffer.Get(), 0, mapType, 0, &mappedResource ) ) || !mappedResource.pData ) {
        return {};
    }
    memcpy( static_cast<uint8_t*>(mappedResource.pData) + m_currentOffset, pData, sizeInBytes );
    context->Unmap( slot.Buffer.Get(), 0 );

    ConstantBufferAllocation alloc;
    alloc.pBuffer = slot.Buffer.Get();
    alloc.offsetInBytes = m_currentOffset;
    alloc.sizeInBytes = alignedSize;

    if ( cacheable && canNoOverwrite ) {
        for ( uint32_t probe = 0, i = hash & mask; probe < MaxCacheProbes; ++probe, i = (i + 1) & mask ) {
            CacheEntry& e = m_cache[i];
            if ( e.Stamp == m_cacheStamp ) continue;
            const uint8_t* bytes = static_cast<const uint8_t*>( pData );
            e.Hash = hash;
            e.Size = sizeInBytes;
            e.BufferOffset = m_currentOffset;
            e.ShadowOffset = static_cast<uint32_t>( m_cacheShadow.size() );
            e.Stamp = m_cacheStamp;
            m_cacheShadow.insert( m_cacheShadow.end(), bytes, bytes + sizeInBytes );
            break;
        }
    }

    m_currentOffset += alignedSize;
    return alloc;
}

ConstantBufferAllocation ConstantBufferPool::Allocate( const void* pData, uint32_t sizeInBytes ) {
    return Allocate( m_Context.Get(), pData, sizeInBytes, m_allowNoOverwrite );
}

void ConstantBufferPool::BindPS( uint32_t slot, const ConstantBufferAllocation& a ) {
    if ( !m_Context || !a.pBuffer ) return;
    UINT first = a.offsetInBytes / 16;
    UINT num = a.sizeInBytes / 16;
    m_Context->PSSetConstantBuffers1( slot, 1, &a.pBuffer, &first, &num );
}

void ConstantBufferPool::BindVS( uint32_t slot, const ConstantBufferAllocation& a ) {
    if ( !m_Context || !a.pBuffer ) return;
    UINT first = a.offsetInBytes / 16;
    UINT num = a.sizeInBytes / 16;
    m_Context->VSSetConstantBuffers1( slot, 1, &a.pBuffer, &first, &num );
}

void ConstantBufferPool::BindCS( uint32_t slot, const ConstantBufferAllocation& a ) {
    if ( !m_Context || !a.pBuffer ) return;
    UINT first = a.offsetInBytes / 16;
    UINT num = a.sizeInBytes / 16;
    m_Context->CSSetConstantBuffers1( slot, 1, &a.pBuffer, &first, &num );
}

void ConstantBufferPool::BindGS( uint32_t slot, const ConstantBufferAllocation& a ) {
    if ( !m_Context || !a.pBuffer ) return;
    UINT first = a.offsetInBytes / 16;
    UINT num = a.sizeInBytes / 16;
    m_Context->GSSetConstantBuffers1( slot, 1, &a.pBuffer, &first, &num );
}

void ConstantBufferPool::BindDS( uint32_t slot, const ConstantBufferAllocation& a ) {
    if ( !m_Context || !a.pBuffer ) return;
    UINT first = a.offsetInBytes / 16;
    UINT num = a.sizeInBytes / 16;
    m_Context->DSSetConstantBuffers1( slot, 1, &a.pBuffer, &first, &num );
}

void ConstantBufferPool::BindHS( uint32_t slot, const ConstantBufferAllocation& a ) {
    if ( !m_Context || !a.pBuffer ) return;
    UINT first = a.offsetInBytes / 16;
    UINT num = a.sizeInBytes / 16;
    m_Context->HSSetConstantBuffers1( slot, 1, &a.pBuffer, &first, &num );
}

void ConstantBufferPool::EndFrame() {
    FrameSlot& slot = m_frames[m_frameIndex];
    if ( m_Context && slot.FrameFence ) {
        m_Context->End( slot.FrameFence.Get() );
        slot.FencePending = true;
    }
}
