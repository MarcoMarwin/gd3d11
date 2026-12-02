#pragma once
#include <d3d11_1.h>

/** Lightweight redundant-bind filter for IA input layout, VS, PS, and primitive topology.
    Call InvalidateAll() after ClearState() or external D3D11 callers (ImGui, SMAA, FSR3). */
class D3D11PipelineStateCache {
public:
    static void InvalidateAll() {
        s_InputLayout = nullptr;
        s_VertexShader = nullptr;
        s_PixelShader = nullptr;
        s_Topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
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

private:
    static inline ID3D11InputLayout* s_InputLayout = nullptr;
    static inline ID3D11VertexShader* s_VertexShader = nullptr;
    static inline ID3D11PixelShader* s_PixelShader = nullptr;
    static inline D3D11_PRIMITIVE_TOPOLOGY s_Topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
};
