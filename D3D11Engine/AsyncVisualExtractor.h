#pragma once

class zCModel;
struct SkeletalMeshVisualInfo;

namespace AsyncVisualExtractor {

    /** Queues skeletal mesh extraction onto Engine::WorkerThreadPool (sets info->Ready when published). */
    void ExtractSkeletal( zCModel* model, SkeletalMeshVisualInfo* info );

    /** Returns true while an extraction job for `info` is currently queued or running. */
    bool IsPending( const SkeletalMeshVisualInfo* info );

    /** Cancels and waits for any in-flight extraction writing into `info`, then releases pending refs. */
    void CancelAndWait( SkeletalMeshVisualInfo* info );

    /** Cancels and waits for all in-flight extractions, then releases pending refs. */
    void CancelAndWaitAll();

    /** Prunes completed task handles and releases zCObject references on the main thread. */
    void DrainFinished();

    /** Releases any completed worker-retained Gothic zCObject references on the main thread. */
    void FlushReleases();

} // namespace AsyncVisualExtractor
