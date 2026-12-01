#include "pch.h"
#include "D3D11TemporalState.h"

#include <FidelityFX/host/ffx_fsr3upscaler.h>
#include <algorithm>

#include "Engine.h"
#include "D3D11GraphicsEngine.h"
#include "GothicAPI.h"
#include "RuntimeDllLoader.h"

D3D11TemporalState::D3D11TemporalState()
    : m_JitterIndex( 0 )
    , m_CurrentJitter( 0.0f, 0.0f )
    , m_CurrentJitterUnscaled( 0.0f, 0.0f )
    , m_PrevCameraPos( 0.0f, 0.0f, 0.0f )
    , m_PrevCameraForward( 0.0f, 0.0f, 1.0f )
    , m_HasPrevCamera( false )
    , m_ResetPending( true ) {
    XMStoreFloat4x4( &m_UnjitteredViewProj, XMMatrixIdentity() );
}

void D3D11TemporalState::AdvanceJitter() {
    const INT2 renderSize = Engine::GraphicsEngine->GetResolution();
    const INT2 displaySize = Engine::GraphicsEngine->GetBackbufferResolution();
    const bool hasFfx = EnsureFidelityFXLoaded();
    const int32_t phaseCount = hasFfx ? ffxFsr3UpscalerGetJitterPhaseCount( renderSize.x, displaySize.x ) : 0;

    if ( phaseCount > 0 ) {
        m_JitterIndex = (m_JitterIndex + 1) % phaseCount;
    } else {
        m_JitterIndex = 0;
    }

    float jitterX = 0.0f;
    float jitterY = 0.0f;
    if ( hasFfx && phaseCount > 0 ) {
        ffxFsr3UpscalerGetJitterOffset( &jitterX, &jitterY, m_JitterIndex, phaseCount );
    }

    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    Engine::GAPI->SetViewTransformXM( view );

    // Detect camera teleports or sudden snap cuts so FSR3 resets stale temporal history.
    XMFLOAT3 camPos;
    XMFLOAT3 camForward;
    XMStoreFloat3( &camPos, Engine::GAPI->GetCameraPositionXM() );
    XMStoreFloat3( &camForward, XMVector3Normalize( XMMatrixInverse( nullptr, view ).r[2] ) );
    if ( !m_HasPrevCamera ) {
        m_ResetPending = true;
        m_HasPrevCamera = true;
    } else {
        const float dx = camPos.x - m_PrevCameraPos.x;
        const float dy = camPos.y - m_PrevCameraPos.y;
        const float dz = camPos.z - m_PrevCameraPos.z;
        const float distSq = dx * dx + dy * dy + dz * dz;
        const float forwardDot = camForward.x * m_PrevCameraForward.x
            + camForward.y * m_PrevCameraForward.y
            + camForward.z * m_PrevCameraForward.z;
        constexpr float teleportResetDistanceSq = 1500.0f * 1500.0f;
        if ( distSq > teleportResetDistanceSq || forwardDot < -0.25f ) {
            m_ResetPending = true;
        }
    }
    m_PrevCameraPos = camPos;
    m_PrevCameraForward = camForward;

    auto projF = Engine::GAPI->GetProjectionMatrix();
    projF._13 = 0.0f;
    projF._23 = 0.0f;

    XMMATRIX viewProj = XMMatrixMultiply( XMLoadFloat4x4( &projF ), view );
    XMStoreFloat4x4( &m_UnjitteredViewProj, viewProj );

    m_CurrentJitterUnscaled = XMFLOAT2( jitterX, jitterY );

    const float width = static_cast<float>(std::max( 1, renderSize.x ));
    const float height = static_cast<float>(std::max( 1, renderSize.y ));
    m_CurrentJitter = XMFLOAT2( jitterX / width, jitterY / height );

    projF._13 = m_CurrentJitter.x * 2.0f;
    projF._23 = -m_CurrentJitter.y * 2.0f;

    Engine::GAPI->GetRendererState().TransformState.TransformProj = projF;
}

void D3D11TemporalState::OnDisabled() {
    m_CurrentJitter = XMFLOAT2( 0.0f, 0.0f );
    m_CurrentJitterUnscaled = XMFLOAT2( 0.0f, 0.0f );
    m_JitterIndex = 0;
    m_HasPrevCamera = false;
    m_ResetPending = true;

    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    auto projF = Engine::GAPI->GetProjectionMatrix();
    projF._13 = 0.0f;
    projF._23 = 0.0f;

    XMMATRIX viewProj = XMMatrixMultiply( XMLoadFloat4x4( &projF ), view );
    XMStoreFloat4x4( &m_UnjitteredViewProj, viewProj );
}