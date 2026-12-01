#include "pch.h"
#include "GMesh.h"

#include "Engine.h"
#include "GothicAPI.h"

#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace {
    struct ObjFaceVertex {
        int posIdx;
        int texIdx;
        int normIdx;

        bool operator==( const ObjFaceVertex& other ) const noexcept {
            return posIdx == other.posIdx && texIdx == other.texIdx && normIdx == other.normIdx;
        }
    };

    struct ObjFaceVertexHash {
        size_t operator()( const ObjFaceVertex& v ) const noexcept {
            size_t h = static_cast<size_t>(v.posIdx) * 73856093u;
            h ^= static_cast<size_t>(v.texIdx) * 19349663u;
            h ^= static_cast<size_t>(v.normIdx) * 83492791u;
            return h;
        }
    };

    int ResolveObjIndex( int rawIndex, size_t elementCount ) {
        if ( rawIndex > 0 ) {
            const size_t idx = static_cast<size_t>(rawIndex - 1);
            return idx < elementCount ? static_cast<int>(idx) : -1;
        }
        if ( rawIndex < 0 ) {
            const long long idx = static_cast<long long>(elementCount) + rawIndex;
            return (idx >= 0 && static_cast<size_t>(idx) < elementCount) ? static_cast<int>(idx) : -1;
        }
        return -1;
    }

    ObjFaceVertex ParseFaceToken( const std::string& token, size_t posCount, size_t texCount, size_t normCount ) {
        int rawV = 0;
        int rawVt = 0;
        int rawVn = 0;

        const size_t firstSlash = token.find( '/' );
        if ( firstSlash == std::string::npos ) {
            rawV = std::atoi( token.c_str() );
        } else {
            rawV = std::atoi( token.substr( 0, firstSlash ).c_str() );
            const size_t secondSlash = token.find( '/', firstSlash + 1 );
            if ( secondSlash == std::string::npos ) {
                rawVt = std::atoi( token.substr( firstSlash + 1 ).c_str() );
            } else {
                if ( secondSlash > firstSlash + 1 ) {
                    rawVt = std::atoi( token.substr( firstSlash + 1, secondSlash - firstSlash - 1 ).c_str() );
                }
                if ( secondSlash + 1 < token.size() ) {
                    rawVn = std::atoi( token.substr( secondSlash + 1 ).c_str() );
                }
            }
        }

        return {
            ResolveObjIndex( rawV, posCount ),
            ResolveObjIndex( rawVt, texCount ),
            ResolveObjIndex( rawVn, normCount )
        };
    }

    std::string ExtractTextureStem( std::string texture ) {
        const size_t lastSlashIdx = texture.find_last_of( "\\/" );
        if ( lastSlashIdx != std::string::npos ) {
            texture.erase( 0, lastSlashIdx + 1 );
        }
        const size_t periodIdx = texture.rfind( '.' );
        if ( periodIdx != std::string::npos ) {
            texture.erase( periodIdx );
        }
        return texture;
    }

    std::unordered_map<std::string, std::string> LoadMtlDiffuseMap( const std::filesystem::path& objPath, const std::string& mtlFile ) {
        std::unordered_map<std::string, std::string> materials;
        std::filesystem::path mtlPath = objPath.parent_path() / mtlFile;
        std::ifstream mtlStream( mtlPath );
        if ( !mtlStream.is_open() ) {
            return materials;
        }

        std::string currentMtl;
        std::string line;
        while ( std::getline( mtlStream, line ) ) {
            std::istringstream iss( line );
            std::string cmd;
            if ( !(iss >> cmd) || cmd[0] == '#' ) {
                continue;
            }
            if ( cmd == "newmtl" ) {
                iss >> std::ws;
                std::getline( iss, currentMtl );
            } else if ( cmd == "map_Kd" && !currentMtl.empty() ) {
                iss >> std::ws;
                std::string mapPath;
                std::getline( iss, mapPath );
                materials[currentMtl] = ExtractTextureStem( mapPath );
            }
        }
        return materials;
    }
}

GMesh::GMesh() {}

GMesh::~GMesh() {
    for ( unsigned int i = 0; i < Meshes.size(); i++ ) {
        SAFE_DELETE( Meshes[i] );
    }
    Meshes.clear();
}

/** Load a mesh from file */
XRESULT GMesh::LoadMesh( const std::string& file, float scale ) {
    char dir[260];
    GetCurrentDirectoryA( 260, dir );
    LogInfo() << "Loading custom mesh " << dir << "\\" << file;

    // Check file format
    const size_t dotPos = file.find_last_of( '.' );
    if ( dotPos != std::string::npos && file.substr( dotPos + 1 ) == "mcache" ) {
        return LoadCached( file );
    }

    std::ifstream objStream( file );
    if ( !objStream.is_open() ) {
        LogError() << "Failed to open custom Mesh: " << file;
        return XR_FAILED;
    }

    std::vector<float3> positions;
    std::vector<float2> texcoords;
    std::vector<float3> normals;
    std::unordered_map<std::string, std::string> mtlTextures;
    std::string activeTexture;

    struct MeshBatch {
        std::string textureName;
        std::vector<ExVertexStruct> vertices;
        std::vector<VERTEX_INDEX> indices;
        std::unordered_map<ObjFaceVertex, VERTEX_INDEX, ObjFaceVertexHash> vertexMap;
    };

    std::vector<MeshBatch> batches;
    auto startNewBatch = [&]( const std::string& textureName ) -> MeshBatch& {
        batches.emplace_back();
        batches.back().textureName = textureName;
        return batches.back();
    };

    const std::filesystem::path objPath( file );
    std::string line;
    while ( std::getline( objStream, line ) ) {
        std::istringstream iss( line );
        std::string cmd;
        if ( !(iss >> cmd) || cmd[0] == '#' ) {
            continue;
        }

        if ( cmd == "v" ) {
            float x = 0.0f, y = 0.0f, z = 0.0f;
            if ( iss >> x >> y >> z ) {
                positions.push_back( float3( x, y, z ) );
            }
        } else if ( cmd == "vt" ) {
            float u = 0.0f, v = 0.0f;
            if ( iss >> u >> v ) {
                texcoords.push_back( float2( u, v ) );
            }
        } else if ( cmd == "vn" ) {
            float nx = 0.0f, ny = 0.0f, nz = 0.0f;
            if ( iss >> nx >> ny >> nz ) {
                normals.push_back( float3( nx, ny, nz ) );
            }
        } else if ( cmd == "mtllib" ) {
            iss >> std::ws;
            std::string mtlFile;
            std::getline( iss, mtlFile );
            auto loadedMtls = LoadMtlDiffuseMap( objPath, mtlFile );
            mtlTextures.insert( loadedMtls.begin(), loadedMtls.end() );
        } else if ( cmd == "usemtl" ) {
            iss >> std::ws;
            std::string mtlName;
            std::getline( iss, mtlName );
            auto it = mtlTextures.find( mtlName );
            activeTexture = (it != mtlTextures.end()) ? it->second : std::string();
            startNewBatch( activeTexture );
        } else if ( cmd == "f" ) {
            std::vector<ObjFaceVertex> faceVerts;
            std::string token;
            while ( iss >> token ) {
                ObjFaceVertex fv = ParseFaceToken( token, positions.size(), texcoords.size(), normals.size() );
                if ( fv.posIdx >= 0 ) {
                    faceVerts.push_back( fv );
                }
            }

            if ( faceVerts.size() < 3 ) {
                continue;
            }

            if ( batches.empty() ) {
                startNewBatch( activeTexture );
            }

            const size_t triCount = faceVerts.size() - 2;
            for ( size_t t = 0; t < triCount; ++t ) {
                if ( batches.back().vertices.size() + 3 >= 0xFFFF || batches.back().indices.size() + 3 >= 0xFFFF ) {
                    startNewBatch( activeTexture );
                }

                MeshBatch& batch = batches.back();
                const ObjFaceVertex tri[3] = { faceVerts[0], faceVerts[t + 1], faceVerts[t + 2] };
                for ( int k = 0; k < 3; ++k ) {
                    auto existing = batch.vertexMap.find( tri[k] );
                    if ( existing != batch.vertexMap.end() ) {
                        batch.indices.push_back( existing->second );
                        continue;
                    }

                    ExVertexStruct vert = {};
                    const float3& p = positions[tri[k].posIdx];
                    vert.Position = float3( p.x * scale, p.y * scale, p.z * scale );
                    if ( tri[k].normIdx >= 0 ) {
                        vert.Normal = normals[tri[k].normIdx];
                    }
                    if ( tri[k].texIdx >= 0 ) {
                        vert.TexCoord = texcoords[tri[k].texIdx];
                    }
                    vert.Color = 0xFFFFFFFF;

                    const VERTEX_INDEX idx = static_cast<VERTEX_INDEX>(batch.vertices.size());
                    batch.vertices.push_back( vert );
                    batch.vertexMap.emplace( tri[k], idx );
                    batch.indices.push_back( idx );
                }
            }
        }
    }

    for ( auto& batch : batches ) {
        if ( batch.vertices.empty() || batch.indices.empty() ) {
            continue;
        }
        MeshInfo* mi = new MeshInfo;
        mi->Create( batch.vertices.data(), static_cast<unsigned int>(batch.vertices.size()), batch.indices.data(), static_cast<unsigned int>(batch.indices.size()) );
        Meshes.push_back( mi );
        Textures.push_back( batch.textureName );
    }

    LogInfo() << "Loaded " << std::to_string( Meshes.size() ) << " submeshes from custom OBJ";
    return Meshes.empty() ? XR_FAILED : XR_SUCCESS;
}

/** Draws all buffers this holds */
void GMesh::DrawMesh() {
    for ( unsigned int i = 0; i < Meshes.size(); i++ ) {
        Engine::GAPI->DrawMeshInfo( nullptr, Meshes[i] );
    }
}

/** Loads the cache-file-format */
XRESULT GMesh::LoadCached( const std::string& file ) {
    FILE* f = fopen( file.c_str(), "rb" );

    LogInfo() << "Loading cached mesh: " << file;

    if ( !f ) {
        LogWarn() << "Failed to find cached mesh: " << file;
        return XR_FAILED;
    }

    // Read version
    int Version;
    fread( &Version, sizeof( Version ), 1, f );

    // Read num submeshes
    int NumSubmeshes;
    fread( &NumSubmeshes, sizeof( NumSubmeshes ), 1, f );

    for ( int i = 0; i < NumSubmeshes; i++ ) {
        MeshInfo* mi = new MeshInfo;

        int fnSize;
        fread( &fnSize, sizeof( fnSize ), 1, f );

        std::string texName;
        texName.resize( fnSize );
        if ( fnSize > 0 ) {
            fread( &texName[0], fnSize, 1, f );
        }

        int numVertices;
        fread( &numVertices, sizeof( numVertices ), 1, f );

        ExVertexStruct* vertices = new ExVertexStruct[numVertices];
        fread( vertices, sizeof( ExVertexStruct ) * numVertices, 1, f );

        int numIndices;
        fread( &numIndices, sizeof( numIndices ), 1, f );

        VERTEX_INDEX* indices = new VERTEX_INDEX[numIndices];
        fread( indices, sizeof( VERTEX_INDEX ) * numIndices, 1, f );

        mi->Create( vertices, numVertices, indices, numIndices );

        delete[] vertices;
        delete[] indices;

        Meshes.push_back( mi );
        Textures.push_back( texName );
    }

    fclose( f );

    return XR_SUCCESS;
}
