#include "pch.h"
#include "BspPortalCuller.h"

#include "GothicAPI.h"
#include "Engine.h"
#include "Logger.h"
#include "zCBspTree.h"
#include "zCMaterial.h"
#include "zCPolygon.h"
#include "zCVob.h"

using namespace DirectX;

namespace {
    constexpr int MAX_SECTOR_DEPTH = 40;
    constexpr int MAX_SECTOR_VISITS = 4096;
    constexpr float CLIP_W_EPSILON = 1e-4f;
}

void BspPortalCuller::Clear() {
    Portals.clear();
    Sectors.clear();
    SectorIdByPtr.clear();
    BspRoot = nullptr;
    OutdoorEntryPortals.clear();
    Stamps.clear();
    Apertures.clear();
    CurrentStamp = 0;
    WarnedBudget = false;
    OutdoorVisible = true;
    OutdoorHiddenFrames = 0;
    LastStats = Stats{};
}

void BspPortalCuller::BuildFromWorld( zCBspTree* tree ) {
    Clear();

    if ( !tree )
        return;

    if ( tree->GetBspTreeMode() != zBSP_MODE_OUTDOOR )
        return;

    zCArray<zCBspSector*>& sectorList = tree->GetSectorList();
    if ( sectorList.NumInArray <= 0 || !sectorList.Array )
        return;

    const int numSectors = sectorList.NumInArray;
    if ( numSectors > SECTOR_OUTDOOR ) {
        LogWarn() << "BspPortalCuller: world has " << numSectors
            << " sectors, more than the 16-bit sector id space allows - portal culling disabled";
        return;
    }

    Sectors.resize( numSectors );
    BspRoot = tree->GetRootNode();

    SectorIdByPtr.reserve( numSectors * 2 );
    for ( int i = 0; i < numSectors; i++ ) {
        if ( sectorList.Array[i] )
            SectorIdByPtr.emplace( sectorList.Array[i], static_cast<uint16_t>(i) );
    }

    auto idOf = [&]( zCBspSector* s ) -> uint16_t {
        if ( !s ) return SECTOR_OUTDOOR;
        auto it = SectorIdByPtr.find( s );
        return it != SectorIdByPtr.end() ? it->second : SECTOR_OUTDOOR;
    };

    int numLeafsTagged = 0;
    for ( int i = 0; i < numSectors; i++ ) {
        zCBspSector* sector = sectorList.Array[i];
        if ( !sector ) continue;
        const uint16_t sectorId = static_cast<uint16_t>(i);

        zCArray<zCBspBase*>& nodes = sector->GetSectorNodes();
        for ( int n = 0; n < nodes.NumInArray; n++ ) {
            zCBspBase* leaf = nodes.Array[n];
            if ( !leaf ) continue;

            BspInfo* info = Engine::GAPI->GetNewBspNode( leaf );
            if ( !info ) continue;

            if ( std::find( info->SectorIds.begin(), info->SectorIds.end(), sectorId ) == info->SectorIds.end() ) {
                info->SectorIds.push_back( sectorId );
                numLeafsTagged++;
            }

            Sector& s = Sectors[sectorId];
            s.BoundsMin.x = std::min( s.BoundsMin.x, leaf->BBox3D.Min.x );
            s.BoundsMin.y = std::min( s.BoundsMin.y, leaf->BBox3D.Min.y );
            s.BoundsMin.z = std::min( s.BoundsMin.z, leaf->BBox3D.Min.z );
            s.BoundsMax.x = std::max( s.BoundsMax.x, leaf->BBox3D.Max.x );
            s.BoundsMax.y = std::max( s.BoundsMax.y, leaf->BBox3D.Max.y );
            s.BoundsMax.z = std::max( s.BoundsMax.z, leaf->BBox3D.Max.z );
            s.HasBounds = true;
        }

        zCArray<zCPolygon*>& portals = sector->GetSectorPortals();
        for ( int p = 0; p < portals.NumInArray; p++ ) {
            zCPolygon* poly = portals.Array[p];
            if ( !poly ) continue;

            zCMaterial* mat = poly->GetMaterial();
            if ( !mat ) continue;

            const uint8_t numVerts = poly->GetNumPolyVertices();
            zCVertex** verts = poly->getVertices();
            if ( numVerts < 3 || !verts ) continue;

            Portal portal;
            portal.Verts.reserve( numVerts );
            bool vertsOk = true;
            for ( uint8_t v = 0; v < numVerts; v++ ) {
                if ( !verts[v] ) { vertsOk = false; break; }
                portal.Verts.push_back( *verts[v]->Position.toXMFLOAT3() );
            }
            if ( !vertsOk ) continue;

            const zTPlane& plane = poly->GetPolyPlane();
            portal.PlaneNormal = plane.Normal;
            portal.PlaneDistance = plane.Distance;

            XMFLOAT3 centerSum{ 0.0f, 0.0f, 0.0f };
            for ( const XMFLOAT3& v : portal.Verts ) {
                centerSum.x += v.x;
                centerSum.y += v.y;
                centerSum.z += v.z;
            }
            const float invVerts = 1.0f / static_cast<float>(portal.Verts.size());
            portal.Center = { centerSum.x * invVerts, centerSum.y * invVerts, centerSum.z * invVerts };

            zCBspSector* front = mat->GetBspSectorFront();
            zCBspSector* back = mat->GetBspSectorBack();

            if ( !front ) {
                portal.TargetSector = idOf( back );
                if ( portal.TargetSector == SECTOR_OUTDOOR ) continue;

                const uint32_t entryIdx = static_cast<uint32_t>(Portals.size());
                OutdoorEntryPortals.push_back( entryIdx );
                Sectors[portal.TargetSector].IncomingOutdoorPortals.push_back( entryIdx );
                Portals.push_back( std::move( portal ) );
            } else {
                portal.TargetSector = idOf( back );

                const uint32_t portalIdx = static_cast<uint32_t>(Portals.size());
                Portals.push_back( std::move( portal ) );

                const uint16_t owner = idOf( front );
                Sectors[owner != SECTOR_OUTDOOR ? owner : sectorId].OutgoingPortals.push_back( portalIdx );
            }
        }
    }

    Stamps.assign( numSectors, 0 );
    Apertures.assign( numSectors, ScreenBox2D{} );
    CurrentStamp = 0;

    BuildReachability();

    LastStats.NumSectors = numSectors;
    LastStats.NumPortals = static_cast<int>(Portals.size());

    LogInfo() << "BspPortalCuller: " << numSectors << " sectors, " << Portals.size()
        << " portals (" << OutdoorEntryPortals.size() << " outdoor entries), "
        << numLeafsTagged << " leaf/sector links";
    if ( LastStats.UnreachableSectors > 0 ) {
        LogWarn() << "BspPortalCuller: " << LastStats.UnreachableSectors << " of " << numSectors
            << " sectors cannot be reached from outdoor through any portal chain - leaving active";
    }
}

void BspPortalCuller::BuildReachability() {
    std::vector<uint16_t> queue;
    std::vector<bool> reached( Sectors.size(), false );

    for ( uint32_t portalIdx : OutdoorEntryPortals ) {
        const uint16_t target = Portals[portalIdx].TargetSector;
        if ( target < Sectors.size() && !reached[target] ) {
            reached[target] = true;
            queue.push_back( target );
        }
    }

    while ( !queue.empty() ) {
        const uint16_t s = queue.back();
        queue.pop_back();
        for ( uint32_t portalIdx : Sectors[s].OutgoingPortals ) {
            const uint16_t target = Portals[portalIdx].TargetSector;
            if ( target < Sectors.size() && !reached[target] ) {
                reached[target] = true;
                queue.push_back( target );
            }
        }
    }

    int unreachable = 0;
    for ( size_t i = 0; i < Sectors.size(); i++ ) {
        if ( !reached[i] ) {
            Sectors[i].AlwaysActive = true;
            unreachable++;
        }
    }
    LastStats.UnreachableSectors = unreachable;
}

zCBspBase* BspPortalCuller::FindLeaf( const XMFLOAT3& position ) const {
    zCBspBase* node = BspRoot;
    int guard = 256;
    while ( node && !node->IsLeaf() && --guard > 0 ) {
        zCBspNode* n = static_cast<zCBspNode*>(node);
        const float side = n->Plane.Normal.x * position.x
                         + n->Plane.Normal.y * position.y
                         + n->Plane.Normal.z * position.z
                         - n->Plane.Distance;
        zCBspBase* next = side > 0.0f ? n->Front : n->Back;
        if ( !next ) break;
        node = next;
    }
    return (node && node->IsLeaf()) ? node : nullptr;
}

void BspPortalCuller::TraceFloorPolyDown( zCBspBase* node, const XMFLOAT3& position,
    float& bestY, zCPolygon*& bestPoly ) const {
    if ( !node )
        return;

    const zTBBox3D& box = node->BBox3D;
    if ( position.x < box.Min.x || position.x > box.Max.x ) return;
    if ( position.z < box.Min.z || position.z > box.Max.z ) return;
    if ( box.Min.y > position.y ) return;
    if ( box.Max.y < bestY ) return;

    for ( int i = 0; i < node->NumPolys; i++ ) {
        zCPolygon* poly = node->PolyList[i];
        if ( !poly ) continue;

        zCMaterial* mat = poly->GetMaterial();
        if ( mat && mat->GetFlags().noCollDet ) continue;

        const uint8_t numVerts = poly->GetNumPolyVertices();
        zCVertex** verts = poly->getVertices();
        if ( numVerts < 3 || !verts ) continue;

        const zTPlane& plane = poly->GetPolyPlane();
        if ( plane.Normal.y < 1e-4f ) continue;

        bool inside = false;
        for ( uint8_t a = 0, b = numVerts - 1; a < numVerts; b = a++ ) {
            if ( !verts[a] || !verts[b] ) { inside = false; break; }
            const float az = verts[a]->Position.z, bz = verts[b]->Position.z;
            const float ax = verts[a]->Position.x, bx = verts[b]->Position.x;
            if ( (az > position.z) != (bz > position.z)
                && position.x < ax + (bx - ax) * (position.z - az) / (bz - az) ) {
                inside = !inside;
            }
        }
        if ( !inside ) continue;

        const float y = (plane.Distance - plane.Normal.x * position.x - plane.Normal.z * position.z)
            / plane.Normal.y;
        if ( y <= position.y && y > bestY ) {
            bestY = y;
            bestPoly = poly;
        }
    }

    if ( node->IsNode() ) {
        zCBspNode* n = static_cast<zCBspNode*>(node);
        TraceFloorPolyDown( n->Front, position, bestY, bestPoly );
        TraceFloorPolyDown( n->Back, position, bestY, bestPoly );
    }
}

uint16_t BspPortalCuller::FindSectorBelow( const XMFLOAT3& position ) const {
    float bestY = position.y - 50000.0f;
    zCPolygon* hitPoly = nullptr;
    TraceFloorPolyDown( BspRoot, position, bestY, hitPoly );

    if ( !hitPoly || !hitPoly->GetPolyFlags()->SectorPoly )
        return SECTOR_OUTDOOR;

    zCMaterial* mat = hitPoly->GetMaterial();
    if ( !mat )
        return SECTOR_OUTDOOR;

    zCBspSector* front = mat->GetBspSectorFront();
    if ( hitPoly->IsPortal() && !front )
        return SECTOR_OUTDOOR;
    if ( !front )
        return SECTOR_OUTDOOR;

    auto it = SectorIdByPtr.find( front );
    return it != SectorIdByPtr.end() ? it->second : SECTOR_OUTDOOR;
}

ScreenBox2D BspPortalCuller::ProjectPolygon( FXMMATRIX worldToClip, const XMFLOAT3* verts, size_t numVerts ) {
    ScreenBox2D box;
    if ( numVerts < 3 ) return box;

    XMVECTOR prev = XMVector4Transform( XMVectorSetW( XMLoadFloat3( &verts[numVerts - 1] ), 1.0f ), worldToClip );
    float prevW = XMVectorGetW( prev );
    bool prevIn = prevW > CLIP_W_EPSILON;

    for ( size_t i = 0; i < numVerts; i++ ) {
        XMVECTOR cur = XMVector4Transform( XMVectorSetW( XMLoadFloat3( &verts[i] ), 1.0f ), worldToClip );
        const float curW = XMVectorGetW( cur );
        const bool curIn = curW > CLIP_W_EPSILON;

        if ( curIn != prevIn ) {
            const float t = (CLIP_W_EPSILON - prevW) / (curW - prevW);
            XMVECTOR mid = XMVectorLerp( prev, cur, t );
            const float midW = std::max( XMVectorGetW( mid ), CLIP_W_EPSILON );
            box.Add( XMVectorGetX( mid ) / midW, XMVectorGetY( mid ) / midW );
        }

        if ( curIn ) {
            box.Add( XMVectorGetX( cur ) / curW, XMVectorGetY( cur ) / curW );
        }

        prev = cur;
        prevW = curW;
        prevIn = curIn;
    }

    if ( box.IsEmpty() )
        return box;

    return box.ClippedTo( ScreenBox2D::FullViewport() );
}

void BspPortalCuller::ActivateSector( uint16_t sector, const ScreenBox2D& aperture, uint16_t cameFrom, int depth ) {
    if ( sector >= Sectors.size() || aperture.IsEmpty() )
        return;

    if ( depth > MAX_SECTOR_DEPTH )
        return;

    if ( --VisitBudget < 0 ) {
        if ( !WarnedBudget ) {
            WarnedBudget = true;
            LogWarn() << "BspPortalCuller: sector activation budget (" << MAX_SECTOR_VISITS
                << ") exhausted - culling stays conservative.";
        }
        return;
    }

    const bool firstVisit = Stamps[sector] != CurrentStamp;
    if ( firstVisit ) {
        Stamps[sector] = CurrentStamp;
        Apertures[sector] = aperture;
    } else {
        if ( Apertures[sector].Contains( aperture ) )
            return;
        Apertures[sector].Merge( aperture );
    }

    for ( uint32_t portalIdx : Sectors[sector].OutgoingPortals ) {
        const Portal& portal = Portals[portalIdx];

        const float side = portal.PlaneNormal.x * SolveCameraPos.x
                         + portal.PlaneNormal.y * SolveCameraPos.y
                         + portal.PlaneNormal.z * SolveCameraPos.z
                         - portal.PlaneDistance;
        if ( side < 0.0f )
            continue;

        ScreenBox2D portalBox = ProjectPolygon( SolveWorldToClip, portal.Verts.data(), portal.Verts.size() );
        if ( portalBox.IsEmpty() )
            continue;

        portalBox = portalBox.ClippedTo( aperture );
        if ( portalBox.IsEmpty() )
            continue;

        if ( portal.TargetSector == SECTOR_OUTDOOR )
            continue;

        if ( portal.TargetSector == cameFrom )
            continue;

        ActivateSector( portal.TargetSector, portalBox, sector, depth + 1 );
    }
}

void BspPortalCuller::Solve( FXMMATRIX worldToClip, const XMFLOAT3& cameraPosition, zCVob* cameraVob ) {
    if ( !IsActive() )
        return;

    ZoneScopedN( "BspPortalCuller::Solve" );

    CurrentStamp++;
    if ( CurrentStamp == 0 ) {
        std::fill( Stamps.begin(), Stamps.end(), 0u );
        CurrentStamp = 1;
    }

    SolveWorldToClip = worldToClip;
    SolveCameraPos = cameraPosition;
    VisitBudget = MAX_SECTOR_VISITS;

    uint16_t cameraSector = SECTOR_OUTDOOR;
    bool cameraOutdoor = true;
    bool ambiguous = false;
    uint16_t cameraEnclosedIn = SECTOR_OUTDOOR;

    static thread_local std::vector<uint16_t> camSectors;
    camSectors.clear();

    if ( !cameraVob ) {
        ambiguous = true;
    } else {
        if ( zCPolygon* ground = cameraVob->GetGroundPoly() ) {
            if ( !ground->IsPortal() ) {
                if ( zCMaterial* mat = ground->GetMaterial() ) {
                    if ( zCBspSector* front = mat->GetBspSectorFront() ) {
                        auto it = SectorIdByPtr.find( front );
                        if ( it != SectorIdByPtr.end() )
                            camSectors.push_back( it->second );
                    }
                }
            }
        }

        if ( zCBspBase* leaf = FindLeaf( cameraPosition ) ) {
            if ( BspInfo* info = Engine::GAPI->GetNewBspNode( leaf ) ) {
                for ( uint16_t s : info->SectorIds ) {
                    if ( std::find( camSectors.begin(), camSectors.end(), s ) == camSectors.end() )
                        camSectors.push_back( s );
                }
            }
        }

        if ( !camSectors.empty() ) {
            cameraOutdoor = false;
            cameraSector = camSectors[0];
        }

        cameraEnclosedIn = FindSectorBelow( cameraPosition );
    }

    const ScreenBox2D fullScreen = ScreenBox2D::FullViewport();

    if ( !ambiguous && NearSectorRadius > 0.0f ) {
        const float radiusSq = NearSectorRadius * NearSectorRadius;
        for ( size_t i = 0; i < Sectors.size(); i++ ) {
            const Sector& s = Sectors[i];
            if ( !s.HasBounds ) continue;

            const float dx = std::max( 0.0f, std::max( s.BoundsMin.x - cameraPosition.x, cameraPosition.x - s.BoundsMax.x ) );
            const float dy = std::max( 0.0f, std::max( s.BoundsMin.y - cameraPosition.y, cameraPosition.y - s.BoundsMax.y ) );
            const float dz = std::max( 0.0f, std::max( s.BoundsMin.z - cameraPosition.z, cameraPosition.z - s.BoundsMax.z ) );
            if ( dx * dx + dy * dy + dz * dz < radiusSq ) {
                ActivateSector( static_cast<uint16_t>(i), fullScreen, SECTOR_OUTDOOR, 0 );
            }
        }
    }

    if ( ambiguous ) {
        std::fill( Stamps.begin(), Stamps.end(), CurrentStamp );
        std::fill( Apertures.begin(), Apertures.end(), fullScreen );
    } else if ( !cameraOutdoor ) {
        for ( uint16_t s : camSectors )
            ActivateSector( s, fullScreen, SECTOR_OUTDOOR, 0 );
    } else {
        constexpr float kVisibleDoorFullRadiusSq = 1600.0f * 1600.0f;
        constexpr float kDoorPortalPadNdc = 0.15f;
        for ( uint32_t portalIdx : OutdoorEntryPortals ) {
            const Portal& portal = Portals[portalIdx];

            const float side = portal.PlaneNormal.x * cameraPosition.x
                             + portal.PlaneNormal.y * cameraPosition.y
                             + portal.PlaneNormal.z * cameraPosition.z
                             - portal.PlaneDistance;
            if ( side < 0.0f )
                continue;

            ScreenBox2D portalBox = ProjectPolygon( worldToClip, portal.Verts.data(), portal.Verts.size() );
            if ( portalBox.IsEmpty() )
                continue;

            const float dx = portal.Center.x - cameraPosition.x;
            const float dy = portal.Center.y - cameraPosition.y;
            const float dz = portal.Center.z - cameraPosition.z;
            if ( dx * dx + dy * dy + dz * dz < kVisibleDoorFullRadiusSq ) {
                ActivateSector( portal.TargetSector, fullScreen, SECTOR_OUTDOOR, 0 );
            } else {
                portalBox.MinX = std::max( -1.0f, portalBox.MinX - kDoorPortalPadNdc );
                portalBox.MinY = std::max( -1.0f, portalBox.MinY - kDoorPortalPadNdc );
                portalBox.MaxX = std::min( 1.0f, portalBox.MaxX + kDoorPortalPadNdc );
                portalBox.MaxY = std::min( 1.0f, portalBox.MaxY + kDoorPortalPadNdc );
                ActivateSector( portal.TargetSector, portalBox, SECTOR_OUTDOOR, 0 );
            }
        }
    }

    for ( size_t i = 0; i < Sectors.size(); i++ ) {
        if ( Sectors[i].AlwaysActive ) {
            Stamps[i] = CurrentStamp;
            Apertures[i] = fullScreen;
        }
    }

    LastStats.EnclosedInSector = cameraEnclosedIn;
    LastStats.OutdoorSeenFromSector = SECTOR_OUTDOOR;
    LastStats.EnclosureWalkSectors = 0;
    LastStats.CameraRoomOpensOutdoor = false;
    const bool instantOutdoorVisible = ambiguous || cameraEnclosedIn == SECTOR_OUTDOOR
        || ComputeOutdoorVisible( cameraEnclosedIn );
    if ( instantOutdoorVisible ) {
        OutdoorHiddenFrames = 0;
        OutdoorVisible = true;
    } else if ( OutdoorHiddenFrames < kOutdoorHideFrames ) {
        ++OutdoorHiddenFrames;
        OutdoorVisible = OutdoorHiddenFrames < kOutdoorHideFrames;
    } else {
        OutdoorVisible = false;
    }

    int active = 0;
    for ( uint32_t s : Stamps ) {
        if ( s == CurrentStamp ) active++;
    }
    LastStats.ActiveSectors = active;
    LastStats.CameraOutdoor = cameraOutdoor;
    LastStats.CameraSector = cameraSector;
    LastStats.OutdoorVisible = OutdoorVisible;

    ZoneText( "activeSectors", std::size( "activeSectors" ) - 1 );
    ZoneValue( active );
}

bool BspPortalCuller::ComputeOutdoorVisible( uint16_t fromSector ) {
    LastStats.OutdoorSeenFromSector = SECTOR_OUTDOOR;
    LastStats.EnclosureWalkSectors = 0;
    LastStats.CameraRoomOpensOutdoor = false;
    if ( fromSector >= Sectors.size() )
        return true;

    static thread_local std::vector<uint8_t> visited;
    static thread_local std::vector<ScreenBox2D> apertures;
    static thread_local std::vector<std::pair<uint16_t, uint16_t>> stack;
    visited.assign( Sectors.size(), 0 );
    apertures.assign( Sectors.size(), ScreenBox2D{} );
    stack.clear();

    const auto reachesOutdoor = [this]( uint32_t portalIdx, const ScreenBox2D& aperture ) {
        const Portal& portal = Portals[portalIdx];
        ScreenBox2D box = ProjectPolygon( SolveWorldToClip, portal.Verts.data(), portal.Verts.size() );
        return !box.IsEmpty() && !box.ClippedTo( aperture ).IsEmpty();
    };

    if ( !Sectors[fromSector].IncomingOutdoorPortals.empty() ) {
        LastStats.CameraRoomOpensOutdoor = true;
        return true;
    }
    for ( uint32_t portalIdx : Sectors[fromSector].OutgoingPortals ) {
        if ( Portals[portalIdx].TargetSector == SECTOR_OUTDOOR ) {
            LastStats.CameraRoomOpensOutdoor = true;
            return true;
        }
    }

    visited[fromSector] = 1;
    apertures[fromSector] = ScreenBox2D::FullViewport();
    stack.push_back( { fromSector, SECTOR_OUTDOOR } );

    int budget = MAX_SECTOR_VISITS;
    while ( !stack.empty() ) {
        if ( --budget < 0 )
            return true;

        const auto [sector, cameFrom] = stack.back();
        stack.pop_back();
        const ScreenBox2D aperture = apertures[sector];
        LastStats.EnclosureWalkSectors++;

        for ( uint32_t portalIdx : Sectors[sector].IncomingOutdoorPortals ) {
            if ( reachesOutdoor( portalIdx, aperture ) ) {
                LastStats.OutdoorSeenFromSector = sector;
                return true;
            }
        }

        for ( uint32_t portalIdx : Sectors[sector].OutgoingPortals ) {
            const Portal& portal = Portals[portalIdx];

            if ( portal.TargetSector == SECTOR_OUTDOOR ) {
                if ( reachesOutdoor( portalIdx, aperture ) ) {
                    LastStats.OutdoorSeenFromSector = sector;
                    return true;
                }
                continue;
            }

            const float side = portal.PlaneNormal.x * SolveCameraPos.x
                             + portal.PlaneNormal.y * SolveCameraPos.y
                             + portal.PlaneNormal.z * SolveCameraPos.z
                             - portal.PlaneDistance;
            if ( side < 0.0f )
                continue;

            ScreenBox2D box = ProjectPolygon( SolveWorldToClip, portal.Verts.data(), portal.Verts.size() );
            if ( box.IsEmpty() )
                continue;
            box = box.ClippedTo( aperture );
            if ( box.IsEmpty() )
                continue;

            if ( portal.TargetSector == cameFrom )
                continue;

            const uint16_t next = portal.TargetSector;
            if ( next >= Sectors.size() )
                continue;

            if ( !visited[next] ) {
                visited[next] = 1;
                apertures[next] = box;
                stack.push_back( { next, sector } );
            } else if ( !apertures[next].Contains( box ) ) {
                apertures[next].Merge( box );
                stack.push_back( { next, sector } );
            }
        }
    }

    return false;
}

bool BspPortalCuller::IsLeafVisible( const BspInfo& leaf ) const {
    if ( leaf.SectorIds.empty() )
        return true;

    for ( uint16_t s : leaf.SectorIds ) {
        if ( IsSectorActive( s ) )
            return true;
    }
    return false;
}

bool BspPortalCuller::IsBoxVisibleInLeafSectors( const BspInfo& leaf, const XMFLOAT3& bbMin, const XMFLOAT3& bbMax ) const {
    if ( leaf.SectorIds.empty() )
        return true;

    ScreenBox2D aperture;
    for ( uint16_t s : leaf.SectorIds ) {
        if ( IsSectorActive( s ) )
            aperture.Merge( Apertures[s] );
    }
    if ( aperture.IsEmpty() )
        return false;

    if ( aperture.MinX <= -1.0f && aperture.MinY <= -1.0f && aperture.MaxX >= 1.0f && aperture.MaxY >= 1.0f )
        return true;

    const XMFLOAT3 corners[8] = {
        { bbMin.x, bbMin.y, bbMin.z }, { bbMax.x, bbMin.y, bbMin.z },
        { bbMin.x, bbMax.y, bbMin.z }, { bbMax.x, bbMax.y, bbMin.z },
        { bbMin.x, bbMin.y, bbMax.z }, { bbMax.x, bbMin.y, bbMax.z },
        { bbMin.x, bbMax.y, bbMax.z }, { bbMax.x, bbMax.y, bbMax.z },
    };

    ScreenBox2D boxOnScreen;
    bool anyInFront = false;
    for ( const XMFLOAT3& c : corners ) {
        XMVECTOR clip = XMVector4Transform( XMVectorSetW( XMLoadFloat3( &c ), 1.0f ), SolveWorldToClip );
        const float w = XMVectorGetW( clip );
        if ( w <= CLIP_W_EPSILON ) {
            return true;
        }
        anyInFront = true;
        boxOnScreen.Add( XMVectorGetX( clip ) / w, XMVectorGetY( clip ) / w );
    }

    if ( !anyInFront || boxOnScreen.IsEmpty() )
        return false;

    return boxOnScreen.Overlaps( aperture );
}
