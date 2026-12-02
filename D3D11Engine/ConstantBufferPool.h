#pragma once
#include <wrl/client.h>
#include <d3d11_1.h>
#include <cstdint>
#include <array>
#include <string>
#include <vector>

struct ConstantBufferAllocation {
    ID3D11Buffer* pBuffer = nullptr;
    uint32_t offsetInBytes = 0;
    uint32_t sizeInBytes = 0;

    bool operator==( const ConstantBufferAllocation& other ) const {
        return pBuffer == other.pBuffer && offsetInBytes == other.offsetInBytes && sizeInBytes == other.sizeInBytes;
    }
};

/** 3-frame D3D11_QUERY_EVENT-fenced dynamic constant buffer ring with MurmurHash3 intra-frame
    deduplication and MAP_WRITE_NO_OVERWRITE sub-allocation (with DISCARD fallback). */
class ConstantBufferPool {
public:
    static constexpr uint32_t FrameCount = 3;

private:
    struct FrameSlot {
        Microsoft::WRL::ComPtr<ID3D11Buffer> Buffer;
        Microsoft::WRL::ComPtr<ID3D11Query> FrameFence;
        bool FencePending = false;
    };

    static constexpr uint32_t MaxCachedSize = 1024;
    static constexpr uint32_t MaxCacheProbes = 16;
    struct CacheEntry {
        uint32_t Hash = 0;
        uint32_t Size = 0;
        uint32_t BufferOffset = 0;
        uint32_t ShadowOffset = 0;
        uint32_t Stamp = 0;
    };

    std::array<FrameSlot, FrameCount> m_frames;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext1> m_Context;
    uint32_t m_bufferSize = 0;
    uint32_t m_currentOffset = 0;
    uint32_t m_frameIndex = 0;
    bool m_wrapWarned = false;
    bool m_allowNoOverwrite = true;
    std::string m_debugName;

    std::vector<CacheEntry> m_cache;
    std::vector<uint8_t> m_cacheShadow;
    uint32_t m_cacheStamp = 1;
    uint32_t m_frameAllocations = 0;
    uint32_t m_frameCacheHits = 0;

    void WaitForSlot( FrameSlot& slot );
    void ResetCache();

public:
    void Initialize( ID3D11Device* device, uint32_t totalSizeInBytes = 4 * 1024 * 1024, const char* debugName = nullptr, bool allowNoOverwrite = true );

    void BeginFrame();
    ConstantBufferAllocation Allocate( ID3D11DeviceContext* context, const void* pData, uint32_t sizeInBytes, bool allowNoOverwrite = true );
    ConstantBufferAllocation Allocate( const void* pData, uint32_t sizeInBytes );
    void BindPS( uint32_t slot, const ConstantBufferAllocation& allocation );
    void BindVS( uint32_t slot, const ConstantBufferAllocation& allocation );
    void BindCS( uint32_t slot, const ConstantBufferAllocation& allocation );
    void BindGS( uint32_t slot, const ConstantBufferAllocation& allocation );
    void BindDS( uint32_t slot, const ConstantBufferAllocation& allocation );
    void BindHS( uint32_t slot, const ConstantBufferAllocation& allocation );
    void EndFrame();

    ID3D11Buffer* GetBuffer() const { return m_frames[m_frameIndex].Buffer.Get(); }
    uint32_t GetGeneration() const { return m_cacheStamp; }
};
