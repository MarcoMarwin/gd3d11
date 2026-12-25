#pragma once
#include "pch.h"
#include <DirectXMath.h>
#include <vector>
#include <unordered_map>

class zCBspTree;
class zCBspBase;
class zCBspSector;
class zCPolygon;
class zCVob;
struct BspInfo;

/** Screen-space (NDC, [-1..1]) axis-aligned box. Default-constructed state is EMPTY. */
struct ScreenBox2D {
    float MinX = 1.0f;
    float MinY = 1.0f;
    float MaxX = -1.0f;
    float MaxY = -1.0f;

    bool IsEmpty() const { return MinX > MaxX || MinY > MaxY; }

    static ScreenBox2D FullViewport() { return ScreenBox2D{ -1.0f, -1.0f, 1.0f, 1.0f }; }

    void Add( float x, float y ) {
        MinX = std::min( MinX, x ); MinY = std::min( MinY, y );
        MaxX = std::max( MaxX, x ); MaxY = std::max( MaxY, y );
    }

    void Merge( const ScreenBox2D& o ) {
        if ( o.IsEmpty() ) return;
        MinX = std::min( MinX, o.MinX ); MinY = std::min( MinY, o.MinY );
        MaxX = std::max( MaxX, o.MaxX ); MaxY = std::max( MaxY, o.MaxY );
    }

    ScreenBox2D ClippedTo( const ScreenBox2D& o ) const {
        return ScreenBox2D{ std::max( MinX, o.MinX ), std::max( MinY, o.MinY ),
                            std::min( MaxX, o.MaxX ), std::min( MaxY, o.MaxY ) };
    }

    bool Overlaps( const ScreenBox2D& o ) const {
        return !(MinX > o.MaxX || MaxX < o.MinX || MinY > o.MaxY || MaxY < o.MinY);
    }

    bool Contains( const ScreenBox2D& o ) const {
        return o.IsEmpty() || (MinX <= o.MinX && MinY <= o.MinY && MaxX >= o.MaxX && MaxY >= o.MaxY);
    }
};

/** Sector/portal visibility for portal-compiled worlds. */
class BspPortalCuller {
public:
    static constexpr uint16_t SECTOR_OUTDOOR = 0xFFFF;

    void BuildFromWorld( zCBspTree* tree );
    void Clear();

    bool IsActive() const { return Enabled && !Sectors.empty(); }
    void SetEnabled( bool enabled ) { Enabled = enabled; }
    void SetNearSectorRadius( float units ) { NearSectorRadius = units; }

    void Solve( DirectX::FXMMATRIX worldToClip, const DirectX::XMFLOAT3& cameraPosition, zCVob* cameraVob );

    bool IsLeafVisible( const BspInfo& leaf ) const;
    bool IsBoxVisibleInLeafSectors( const BspInfo& leaf, const DirectX::XMFLOAT3& bbMin, const DirectX::XMFLOAT3& bbMax ) const;
    bool IsOutdoorVisible() const { return !IsActive() || OutdoorVisible; }

    struct Stats {
        int NumSectors = 0;
        int NumPortals = 0;
        int ActiveSectors = 0;
        int UnreachableSectors = 0;
        bool CameraOutdoor = true;
        bool OutdoorVisible = true;
        uint16_t CameraSector = SECTOR_OUTDOOR;
        uint16_t EnclosedInSector = SECTOR_OUTDOOR;
        uint16_t OutdoorSeenFromSector = SECTOR_OUTDOOR;
        int EnclosureWalkSectors = 0;
        bool CameraRoomOpensOutdoor = false;
    };
    const Stats& GetLastStats() const { return LastStats; }

private:
    struct Portal {
        std::vector<DirectX::XMFLOAT3> Verts;
        DirectX::XMFLOAT3 Center{};
        DirectX::XMFLOAT3 PlaneNormal{};
        float PlaneDistance = 0.0f;
        uint16_t TargetSector = SECTOR_OUTDOOR;
    };

    struct Sector {
        std::vector<uint32_t> OutgoingPortals;
        std::vector<uint32_t> IncomingOutdoorPortals;
        DirectX::XMFLOAT3 BoundsMin{ FLT_MAX, FLT_MAX, FLT_MAX };
        DirectX::XMFLOAT3 BoundsMax{ -FLT_MAX, -FLT_MAX, -FLT_MAX };
        bool HasBounds = false;
        bool AlwaysActive = false;
    };

    void BuildReachability();
    zCBspBase* FindLeaf( const DirectX::XMFLOAT3& position ) const;
    uint16_t FindSectorBelow( const DirectX::XMFLOAT3& position ) const;
    void TraceFloorPolyDown( zCBspBase* node, const DirectX::XMFLOAT3& position,
        float& bestY, zCPolygon*& bestPoly ) const;
    bool ComputeOutdoorVisible( uint16_t fromSector );
    static ScreenBox2D ProjectPolygon( DirectX::FXMMATRIX worldToClip, const DirectX::XMFLOAT3* verts, size_t numVerts );
    void ActivateSector( uint16_t sector, const ScreenBox2D& aperture, uint16_t cameFrom, int depth );

    bool IsSectorActive( uint16_t s ) const {
        return s < Stamps.size() && (Stamps[s] == CurrentStamp || Sectors[s].AlwaysActive);
    }

    bool Enabled = true;
    float NearSectorRadius = 600.0f;

    std::vector<Portal> Portals;
    std::vector<Sector> Sectors;
    std::unordered_map<zCBspSector*, uint16_t> SectorIdByPtr;
    zCBspBase* BspRoot = nullptr;
    std::vector<uint32_t> OutdoorEntryPortals;

    std::vector<uint32_t> Stamps;
    std::vector<ScreenBox2D> Apertures;
    uint32_t CurrentStamp = 0;

    DirectX::XMMATRIX SolveWorldToClip{};
    DirectX::XMFLOAT3 SolveCameraPos{};
    int VisitBudget = 0;
    bool WarnedBudget = false;
    bool OutdoorVisible = true;
    static constexpr int kOutdoorHideFrames = 3;
    int OutdoorHiddenFrames = 0;

    Stats LastStats{};
};
