#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <string_view>

namespace ShaderCacheHash {

constexpr uint64_t FNV1A_OFFSET_BASIS = 14695981039346656037ULL;
constexpr uint64_t FNV1A_PRIME = 1099511628211ULL;

inline uint64_t HashBytes( const void* data, size_t size, uint64_t seed = FNV1A_OFFSET_BASIS ) noexcept {
    uint64_t h = seed;
    const uint8_t* bytes = static_cast<const uint8_t*>( data );
    for ( size_t i = 0; i < size; ++i ) {
        h ^= bytes[i];
        h *= FNV1A_PRIME;
    }
    return h;
}

inline void HashCombineBytes( uint64_t& h, const void* data, size_t size ) noexcept {
    const uint64_t len = static_cast<uint64_t>( size );
    h = HashBytes( &len, sizeof( len ), h );
    if ( data && size > 0 ) {
        h = HashBytes( data, size, h );
    }
}

inline void HashCombineString( uint64_t& h, std::string_view sv ) noexcept {
    HashCombineBytes( h, sv.data(), sv.size() );
}

inline void HashCombineCString( uint64_t& h, const char* s ) noexcept {
    if ( s ) {
        HashCombineString( h, std::string_view( s ) );
    } else {
        const uint64_t nullMarker = 0xFFFFFFFFFFFFFFFFULL;
        h = HashBytes( &nullMarker, sizeof( nullMarker ), h );
    }
}

template <typename T>
inline void HashCombinePod( uint64_t& h, const T& val ) noexcept {
    h = HashBytes( &val, sizeof( T ), h );
}

inline std::string ToHexString( uint64_t value ) {
    static constexpr char kHexDigits[] = "0123456789abcdef";
    std::string out( 16, '0' );
    for ( int i = 15; i >= 0; --i ) {
        out[static_cast<size_t>( i )] = kHexDigits[value & 0xF];
        value >>= 4;
    }
    return out;
}

} // namespace ShaderCacheHash
