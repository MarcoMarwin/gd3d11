#pragma once
#include "pch.h"
#include <mutex>
#include "zCProgMeshProto.h"

class MeshManager {

public:
    MeshManager() = default;

    int32_t RecordMesh( zCSubMesh* subMesh ) {
        std::lock_guard<std::mutex> lock( m_mutex );
        auto it = m_meshIds.find( subMesh );
        if ( it == m_meshIds.end() ) {
            int32_t id = static_cast<int32_t>(m_meshIds.size()) + 1;
            m_meshIds[subMesh] = id;
            return id;
        }
        return it->second;
    }

    void DropCaches() {
        std::lock_guard<std::mutex> lock( m_mutex );
        m_meshIds.clear();
    }

private:
    std::mutex m_mutex;
    std::unordered_map<zCSubMesh*, int32_t> m_meshIds;
};
