#include "pch.h"
#include <algorithm>
#include <cmath>
#include "D3D11LegacyDeferredShading.h"

#include "D3D11GraphicsEngine.h"
#include "D3D11PipelineStateCache.h"
#include "D3D11Effect.h"
#include "RenderToTextureBuffer.h"
#include "D3D11PointLight.h"
#include "Engine.h"
#include "GothicAPI.h"
#include "ConstantBufferStructs.h"
#include "D3D11_Helpers.h"
#include "zCVobLight.h"
#include "GMesh.h"
#include "GSky.h"
#include "ShoreField.h"

XRESULT D3D11LegacyDeferredShading::DrawPointlightLights(
    std::vector<VobLightInfo*>& lights,
    RenderToTextureBuffer& color,
    RenderToTextureBuffer& normals,
    RenderToTextureBuffer& specular,
    ID3D11ShaderResourceView* depthSRV ) {
    auto graphicsEngine = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    auto _ = graphicsEngine->RecordGraphicsEvent( GE_NAME( "LegacyPointlightLights" ) );
    auto& context = graphicsEngine->GetContext();
    auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    const float shadowFadeStartRatio = 0.75f;

    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    Engine::GAPI->SetViewTransformXM( view );
    view = XMMatrixTranspose( view );

    graphicsEngine->SetActiveVertexShader( VShaderID::VS_ExPointLight );
    graphicsEngine->SetActivePixelShader( PShaderID::PS_DS_PointLight );

    auto psPointLight = graphicsEngine->GetShaderManager().GetPShader( PShaderID::PS_DS_PointLight );
    auto psPointLightDynShadow = graphicsEngine->GetShaderManager().GetPShader( PShaderID::PS_DS_PointLightDynShadow );
    auto plBuf = psPointLight->GetBuffer( "DS_PointLightConstantBuffer" );
    auto plDynBuf = psPointLightDynShadow->GetBuffer( "DS_PointLightConstantBuffer" );
    if ( GSky* sky = Engine::GAPI->GetSky() ) {
        auto& atmoCB = sky->GetAtmosphereCB();
        psPointLight->GetBuffer( "Atmosphere" ).Update( &atmoCB ).Bind();
        if ( psPointLightDynShadow ) {
            psPointLightDynShadow->GetBuffer( "Atmosphere" ).Update( &atmoCB ).Bind();
        }
    }

    Engine::GAPI->GetRendererState().BlendState.SetAdditiveBlending();
    if ( settings.LimitLightIntesity ) {
        Engine::GAPI->GetRendererState().BlendState.BlendOp = GothicBlendStateInfo::BO_BLEND_OP_MAX;
    }
    Engine::GAPI->GetRendererState().BlendState.SetDirty();

    Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = false;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();

    Engine::GAPI->GetRendererState().RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_BACK;
    Engine::GAPI->GetRendererState().RasterizerState.SetDirty();

    graphicsEngine->SetupVS_ExMeshDrawCall();
    graphicsEngine->SetupVS_ExConstantBuffer();

    context->OMSetRenderTargets( 1, graphicsEngine->GetHDRBackBuffer().GetRenderTargetView().GetAddressOf(), graphicsEngine->GetDepthBuffer()->GetReadOnlyDepthStencilView().Get() );

    DS_PointLightConstantBuffer plcb = {};

    XMVECTOR heroPosition = XMVectorZero();
    zCVob* hero = Engine::GAPI->GetPlayerVob();
    if ( hero ) {
        const XMFLOAT3 heroPositionWorld = hero->GetPositionWorld();
        heroPosition = XMLoadFloat3( &heroPositionWorld );
    }

    {
        auto& proj = Engine::GAPI->GetProjectionMatrix();
        plcb.PL_ProjParams = float4( 1.0f / proj._11, 1.0f / proj._22, proj._43, proj._33 );
        plcb.PL_JitterOffset = float2( proj._13 * 0.5f, -proj._23 * 0.5f );
    }
    XMStoreFloat4x4( &plcb.PL_InvView, XMMatrixInverse( nullptr, XMLoadFloat4x4( &Engine::GAPI->GetRendererState().TransformState.TransformView ) ) );
    if ( graphicsEngine->Effects ) {
        const auto& rainCam = graphicsEngine->Effects->GetRainShadowmapCameraRepl();
        XMStoreFloat4x4( &plcb.PL_RainViewProj,
            XMLoadFloat4x4( &rainCam.ProjectionReplacement ) * XMLoadFloat4x4( &rainCam.ViewReplacement ) );
    } else {
        XMStoreFloat4x4( &plcb.PL_RainViewProj, XMMatrixIdentity() );
    }

    plcb.PL_ViewportSize = Engine::GraphicsEngine->GetResolution();

    color.BindToPixelShader( context.Get(), 0 );
    normals.BindToPixelShader( context.Get(), 1 );
    specular.BindToPixelShader( context.Get(), 7 );
    context->PSSetShaderResources( 2, 1, &depthSRV );
    if ( graphicsEngine->Effects && graphicsEngine->Effects->GetRainShadowmap() ) {
        graphicsEngine->Effects->GetRainShadowmap()->BindToPixelShader( context.Get(), 4 );
    }
    ID3D11ShaderResourceView* footprintSRV = graphicsEngine->GetFootprintTrackSRV();
    context->PSSetShaderResources( 18, 1, &footprintSRV );
    ShoreField* shoreField = Engine::GAPI->GetShoreField();
    ID3D11ShaderResourceView* waterSurfaceSRV = (shoreField && shoreField->GetSurfaceHeightTexture())
        ? shoreField->GetSurfaceHeightTexture()->GetShaderResourceView().Get() : nullptr;
    context->PSSetShaderResources( 19, 1, &waterSurfaceSRV );
    ID3D11ShaderResourceView* rainShadowFarSRV = (graphicsEngine->Effects && graphicsEngine->Effects->GetRainShadowmapFar())
        ? graphicsEngine->Effects->GetRainShadowmapFar()->GetShaderResView().Get() : nullptr;
    context->PSSetShaderResources( 22, 1, &rainShadowFarSRV );

    ID3D11SamplerState* linearSampler = graphicsEngine->GetDefaultSamplerState();
    context->PSSetSamplers( 0, 1, &linearSampler );
    if ( D3D11ShadowMap* shadowMaps = graphicsEngine->GetShadowMaps() ) {
        shadowMaps->BindSampler( context.Get(), 2 );
    }

    const auto& sphereMeshes = graphicsEngine->InverseUnitSphereMesh ? graphicsEngine->InverseUnitSphereMesh->GetMeshes() : std::vector<MeshInfo*>{};
    MeshInfo* singleSphereMesh = (sphereMeshes.size() == 1
        && sphereMeshes[0]
        && sphereMeshes[0]->MeshVertexBuffer
        && sphereMeshes[0]->MeshIndexBuffer) ? sphereMeshes[0] : nullptr;
    if ( singleSphereMesh ) {
        UINT vbOffset = 0;
        UINT vbStride = sizeof( ExVertexStruct );
        context->IASetVertexBuffers( 0, 1, singleSphereMesh->MeshVertexBuffer->GetVertexBuffer().GetAddressOf(), &vbStride, &vbOffset );
        D3D11PipelineStateCache::SetIndexBuffer( context.Get(), singleSphereMesh->MeshIndexBuffer->GetVertexBuffer().Get(), sizeof( VERTEX_INDEX ) == 2 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT, 0 );
        D3D11PipelineStateCache::SetPrimitiveTopology( context.Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
    }

    for ( auto const& light : lights ) {
        zCVobLight* vob = light->Vob;

        if ( !light->IsEffectivelyEnabled() ) continue;

        if ( settings.EnablePointlightShadows > 0 ) {
            D3D11PointLight* pl = light->LightShadowBuffers ? static_cast<D3D11PointLight*>(light->LightShadowBuffers.get()) : nullptr;

            // An allocated cubemap is not necessarily usable yet. This can
            // happen during first allocation or immediately after a mode/
            // resolution change; keep the light unshadowed until its static
            // base pass has completed instead of sampling cleared depth.
            if ( pl && pl->IsInited() && pl->HasShadowMap( 0 )
                && pl->IsStaticShadowReady() ) {
                if ( graphicsEngine->GetActivePS() != psPointLightDynShadow ) {
                    graphicsEngine->SetActivePS( psPointLightDynShadow )->Apply();
                }
            } else if ( graphicsEngine->GetActivePS() != psPointLight ) {
                graphicsEngine->SetActivePS( psPointLight )->Apply();
            }
        }

        if ( vob && !light->IsRendererLight )
            vob->DoAnimation();

        plcb.PL_Color = float4( light->GetEffectiveLightColor() );
        const float rendererLightIntensity = light->GetEffectiveLightIntensity();
        plcb.PL_Color.x *= rendererLightIntensity;
        plcb.PL_Color.y *= rendererLightIntensity;
        plcb.PL_Color.z *= rendererLightIntensity;
        if ( !light->AllowsPointlightShadows && !light->IsDynamicVobLight && !light->IsVisualFXLight ) {
            plcb.PL_Color.x *= 0.35f;
            plcb.PL_Color.y *= 0.35f;
            plcb.PL_Color.z *= 0.35f;
        }
        plcb.PL_Range = light->GetEffectiveLightRange();
        plcb.Pl_PositionWorld = light->GetEffectivePositionWorld();
        plcb.PL_Outdoor = light->IsIndoorVob ? 0.0f : 1.0f;
        plcb.PL_IgnoreIndoorOutdoorLimit = light->IgnoreIndoorOutdoorLimit ? 1.0f : 0.0f;
        float dist;
        XMStoreFloat( &dist, XMVector3Length( XMLoadFloat3( plcb.Pl_PositionWorld.toXMFLOAT3() ) - Engine::GAPI->GetCameraPositionXM() ) );

        plcb.PL_ShadowSoftness = settings.PointlightShadowSoftness * 2.0f;
        plcb.PL_ShadowFilterMode = static_cast<uint32_t>( settings.GetPointlightShadowKernelQuality() );
        // Dynamic pointlight shadows also control shadow reception on NPCs.
        plcb.PL_ShadowFilterPad = settings.UseDynamicPointlightNpcShadows() ? 0u : 1u;

        // Preserve PCSS around the camera and hero. Distant lights use a stable
        // four-tap PCF path; the sign is an internal shader quality marker.
        float heroDistance = FLT_MAX;
        if ( hero ) {
            XMStoreFloat( &heroDistance, XMVector3Length(
                XMLoadFloat3( plcb.Pl_PositionWorld.toXMFLOAT3() ) - heroPosition ) );
        }
        const float fullQualityRadius = plcb.PL_Range + 1200.0f;
        if ( plcb.PL_ShadowFilterMode == static_cast<uint32_t>( GothicRendererSettings::SHADOW_KERNEL_PCSS )
            && plcb.PL_ShadowSoftness > 0.01f
            && dist > fullQualityRadius && heroDistance > fullQualityRadius ) {
            plcb.PL_ShadowSoftness = -plcb.PL_ShadowSoftness;
        }

        const float lightRange = plcb.PL_Range;
        const float shadowFadeEnd = std::max( settings.GetEffectiveVisualFXDrawRadius() - lightRange, 1.0f );
        const float shadowFadeStart = shadowFadeEnd * shadowFadeStartRatio;
        const float shadowFadeT = std::clamp(
            (shadowFadeEnd - dist) / std::max( shadowFadeEnd - shadowFadeStart, 1.0f ), 0.0f, 1.0f );
        plcb.PL_ShadowStrength = shadowFadeT * shadowFadeT * (3.0f - 2.0f * shadowFadeT);

        if ( dist + plcb.PL_Range <
            settings.GetEffectiveVisualFXDrawRadius() ) {
            float fadeEnd =
                settings.GetEffectiveVisualFXDrawRadius();

            float fadeFactor = std::min(
                1.0f,
                std::max( 0.0f, ((fadeEnd - (dist + plcb.PL_Range)) / plcb.PL_Range) ) );
            plcb.PL_Color.x *= fadeFactor;
            plcb.PL_Color.y *= fadeFactor;
            plcb.PL_Color.z *= fadeFactor;
        }

        float lightFactor = 1.2f;

        plcb.PL_Color.x *= lightFactor;
        plcb.PL_Color.y *= lightFactor;
        plcb.PL_Color.z *= lightFactor;

        FXMVECTOR Pl_PositionWorld = XMLoadFloat3( plcb.Pl_PositionWorld.toXMFLOAT3() );
        XMStoreFloat3( plcb.Pl_PositionView.toXMFLOAT3(),
            XMVector3TransformCoord( Pl_PositionWorld, view ) );

        XMStoreFloat3( plcb.PL_LightScreenPos.toXMFLOAT3(),
            XMVector3TransformCoord( Pl_PositionWorld, XMLoadFloat4x4( &Engine::GAPI->GetProjectionMatrix() ) ) );

        if ( dist < plcb.PL_Range ) {
            if ( Engine::GAPI->GetRendererState().DepthState.DepthBufferEnabled ) {
                Engine::GAPI->GetRendererState().DepthState.DepthBufferEnabled = false;
                Engine::GAPI->GetRendererState().RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_FRONT;
                Engine::GAPI->GetRendererState().DepthState.SetDirty();
                Engine::GAPI->GetRendererState().RasterizerState.SetDirty();
                graphicsEngine->UpdateRenderStates();
            }
        } else {
            if ( !Engine::GAPI->GetRendererState().DepthState.DepthBufferEnabled ) {
                Engine::GAPI->GetRendererState().DepthState.DepthBufferEnabled = true;
                Engine::GAPI->GetRendererState().RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_BACK;
                Engine::GAPI->GetRendererState().DepthState.SetDirty();
                Engine::GAPI->GetRendererState().RasterizerState.SetDirty();
                graphicsEngine->UpdateRenderStates();
            }
        }

        plcb.PL_LightScreenPos.x = plcb.PL_LightScreenPos.x / 2.0f + 0.5f;
        plcb.PL_LightScreenPos.y = plcb.PL_LightScreenPos.y / -2.0f + 0.5f;

        auto& activePlBuf = (graphicsEngine->GetActivePS() == psPointLightDynShadow) ? plDynBuf : plBuf;
        activePlBuf.Update( &plcb ).Bind();
        activePlBuf.BindToVertexShader( 1 );

        if ( settings.EnablePointlightShadows > 0 ) {
            if ( light->LightShadowBuffers )
                static_cast<D3D11PointLight*>(light->LightShadowBuffers.get())->OnRenderLight();
        }

        if ( singleSphereMesh ) {
            context->DrawIndexed( static_cast<UINT>(singleSphereMesh->Indices.size()), 0, 0 );
        } else {
            graphicsEngine->InverseUnitSphereMesh->DrawMesh();
        }

        Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnLights++;
    }

    ID3D11ShaderResourceView* nullSRV = nullptr;
    context->PSSetShaderResources( 4, 1, &nullSRV );
    context->PSSetShaderResources( 18, 1, &nullSRV );
    context->PSSetShaderResources( 19, 1, &nullSRV );
    context->PSSetShaderResources( 22, 1, &nullSRV );

    return XR_SUCCESS;
}
