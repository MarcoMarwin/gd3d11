#pragma once
#include <d3d11_1.h>

/** Lightweight redundant-bind filter for IA input layout, index buffer, VS/HS/DS/PS, and primitive topology.
    Call InvalidateAll() after ClearState() or external D3D11 callers (ImGui, SMAA, FSR3). */
class D3D11PipelineStateCache {
public:
    static void InvalidateAll() {
        s_InputLayout = nullptr;
        s_VertexShader = nullptr;
        s_HullShader = nullptr;
        s_DomainShader = nullptr;
        s_PixelShader = nullptr;
        s_Topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
        s_IndexBuffer = nullptr;
        s_IndexFormat = DXGI_FORMAT_UNKNOWN;
        s_IndexOffset = 0;
    }

    static void SetInputLayout( ID3D11DeviceContext* context, ID3D11InputLayout* layout ) {
        if ( s_InputLayout == layout ) return;
        s_InputLayout = layout;
        context->IASetInputLayout( layout );
    }

    static void SetVertexShader( ID3D11DeviceContext* context, ID3D11VertexShader* shader ) {
        if ( s_VertexShader == shader ) return;
        s_VertexShader = shader;
        context->VSSetShader( shader, nullptr, 0 );
    }

    static void SetHullShader( ID3D11DeviceContext* context, ID3D11HullShader* shader ) {
        if ( s_HullShader == shader ) return;
        s_HullShader = shader;
        context->HSSetShader( shader, nullptr, 0 );
    }

    static void SetDomainShader( ID3D11DeviceContext* context, ID3D11DomainShader* shader ) {
        if ( s_DomainShader == shader ) return;
        s_DomainShader = shader;
        context->DSSetShader( shader, nullptr, 0 );
    }

    static void SetPixelShader( ID3D11DeviceContext* context, ID3D11PixelShader* shader ) {
        if ( s_PixelShader == shader ) return;
        s_PixelShader = shader;
        context->PSSetShader( shader, nullptr, 0 );
    }

    static void SetPrimitiveTopology( ID3D11DeviceContext* context, D3D11_PRIMITIVE_TOPOLOGY topology ) {
        if ( s_Topology == topology ) return;
        s_Topology = topology;
        context->IASetPrimitiveTopology( topology );
    }

    static void SetIndexBuffer( ID3D11DeviceContext* context, ID3D11Buffer* buffer, DXGI_FORMAT format, UINT offset = 0 ) {
        if ( s_IndexBuffer == buffer && s_IndexFormat == format && s_IndexOffset == offset ) return;
        s_IndexBuffer = buffer;
        s_IndexFormat = format;
        s_IndexOffset = offset;
        context->IASetIndexBuffer( buffer, format, offset );
    }

private:
    static inline ID3D11InputLayout* s_InputLayout = nullptr;
    static inline ID3D11VertexShader* s_VertexShader = nullptr;
    static inline ID3D11HullShader* s_HullShader = nullptr;
    static inline ID3D11DomainShader* s_DomainShader = nullptr;
    static inline ID3D11PixelShader* s_PixelShader = nullptr;
    static inline D3D11_PRIMITIVE_TOPOLOGY s_Topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    static inline ID3D11Buffer* s_IndexBuffer = nullptr;
    static inline DXGI_FORMAT s_IndexFormat = DXGI_FORMAT_UNKNOWN;
    static inline UINT s_IndexOffset = 0;
};
