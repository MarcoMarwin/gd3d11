#include "pch.h"
#include "AsyncVisualExtractor.h"
#include "Engine.h"
#include "ThreadPool.h"
#include "WorldConverter.h"
#include "WorldObjects.h"
#include "zCModel.h"
#include "zCMeshSoftSkin.h"

#include <chrono>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace AsyncVisualExtractor {
namespace {
    struct PendingJob {
        TaskHandle<void> Handle;
    };

    std::mutex g_Mutex;
    std::unordered_map<const SkeletalMeshVisualInfo*, PendingJob> g_PendingJobs;
    std::vector<void*> g_PendingReleases;
} // namespace

void ExtractSkeletal( zCModel* model, SkeletalMeshVisualInfo* info ) {
    if ( !model || !info ) {
        return;
    }

    auto* softSkinList = model->GetMeshSoftSkinList();
    if ( !softSkinList || softSkinList->NumInArray <= 0 ) {
        info->SoftSkinExtracted.store( true, std::memory_order_release );
        info->Ready.store( true, std::memory_order_release );
        return;
    }

    if ( Engine::IsShuttingDown() || !Engine::WorkerThreadPool ) {
        WorldConverter::ExtractSkeletalMeshFromVob( model, info );
        info->SoftSkinExtracted.store( true, std::memory_order_release );
        info->Ready.store( true, std::memory_order_release );
        return;
    }

    std::vector<zCMeshSoftSkin*> softSkins;
    softSkins.reserve( static_cast<size_t>(softSkinList->NumInArray) );
    for ( int i = 0; i < softSkinList->NumInArray; ++i ) {
        zCMeshSoftSkin* skin = softSkinList->Array[i];
        if ( skin ) {
            zCObject_AddRef( skin );
            softSkins.push_back( skin );
        }
    }

    if ( softSkins.empty() ) {
        info->SoftSkinExtracted.store( true, std::memory_order_release );
        info->Ready.store( true, std::memory_order_release );
        return;
    }

    std::string visualName = model->GetVisualName();

    std::lock_guard<std::mutex> lock( g_Mutex );
    if ( g_PendingJobs.find( info ) != g_PendingJobs.end() ) {
        // An active task for this SkeletalMeshVisualInfo is already in flight; release duplicate refs immediately.
        for ( zCMeshSoftSkin* skin : softSkins ) {
            zCObject_Release( skin );
        }
        return;
    }

    info->VisualName = visualName;
    info->Ready.store( false, std::memory_order_release );

    PendingJob job;
    job.Handle = Engine::WorkerThreadPool->enqueue(
        [softSkins = std::move( softSkins ), visualName = std::move( visualName ), info]( CancellationToken token ) {
            if ( !token.isCancelled() && !Engine::IsShuttingDown() ) {
                WorldConverter::ExtractSkeletalMeshFromVob( visualName, softSkins, info );
                if ( !token.isCancelled() ) {
                    info->SoftSkinExtracted.store( true, std::memory_order_release );
                    info->Ready.store( true, std::memory_order_release );
                }
            }

            std::lock_guard<std::mutex> releaseLock( g_Mutex );
            for ( zCMeshSoftSkin* skin : softSkins ) {
                g_PendingReleases.push_back( skin );
            }
        } );

    g_PendingJobs.emplace( info, std::move( job ) );
}

bool IsPending( const SkeletalMeshVisualInfo* info ) {
    if ( !info ) {
        return false;
    }
    std::lock_guard<std::mutex> lock( g_Mutex );
    return g_PendingJobs.find( info ) != g_PendingJobs.end();
}

void CancelAndWait( SkeletalMeshVisualInfo* info ) {
    if ( !info ) {
        return;
    }

    PendingJob job;
    bool found = false;
    {
        std::lock_guard<std::mutex> lock( g_Mutex );
        auto it = g_PendingJobs.find( info );
        if ( it != g_PendingJobs.end() ) {
            job = std::move( it->second );
            g_PendingJobs.erase( it );
            found = true;
        }
    }

    if ( found ) {
        job.Handle.cancel();
        if ( job.Handle.future.valid() ) {
            job.Handle.future.wait();
        }
    }

    FlushReleases();
}

void CancelAndWaitAll() {
    std::vector<PendingJob> jobs;
    {
        std::lock_guard<std::mutex> lock( g_Mutex );
        jobs.reserve( g_PendingJobs.size() );
        for ( auto& [key, job] : g_PendingJobs ) {
            jobs.push_back( std::move( job ) );
        }
        g_PendingJobs.clear();
    }

    for ( auto& job : jobs ) {
        job.Handle.cancel();
    }
    for ( auto& job : jobs ) {
        if ( job.Handle.future.valid() ) {
            job.Handle.future.wait();
        }
    }

    FlushReleases();
}

void DrainFinished() {
    {
        std::lock_guard<std::mutex> lock( g_Mutex );
        for ( auto it = g_PendingJobs.begin(); it != g_PendingJobs.end(); ) {
            if ( !it->second.Handle.future.valid()
                || it->second.Handle.future.wait_for( std::chrono::seconds( 0 ) ) == std::future_status::ready ) {
                it = g_PendingJobs.erase( it );
            } else {
                ++it;
            }
        }
    }

    FlushReleases();
}

void FlushReleases() {
    std::vector<void*> toRelease;
    {
        std::lock_guard<std::mutex> lock( g_Mutex );
        if ( g_PendingReleases.empty() ) {
            return;
        }
        toRelease.swap( g_PendingReleases );
    }

    for ( void* obj : toRelease ) {
        if ( obj ) {
            zCObject_Release( obj );
        }
    }
}

} // namespace AsyncVisualExtractor
