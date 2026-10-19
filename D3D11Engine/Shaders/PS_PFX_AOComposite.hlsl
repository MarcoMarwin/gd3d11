SamplerState SS_PointClamp : register( s0 );
Texture2D TX_AO : register( t0 );
Texture2D TX_NpcMask : register( t1 );

cbuffer AOCompositeConstantBuffer : register( b0 )
{
    float AO_Strength;
    float3 AO_Padding;
}

struct PS_INPUT
{
    float2 vTexcoord : TEXCOORD0;
    float3 vEyeRay   : TEXCOORD1;
    float4 vPosition : SV_POSITION;
};

float4 PSMain( PS_INPUT input ) : SV_TARGET
{
    float visibility = TX_AO.SampleLevel( SS_PointClamp, input.vTexcoord, 0 ).r;
    float npcMask = TX_NpcMask.Load( int3( int2( input.vPosition.xy ), 0 ) ).r;
    // World pixels receive full AO_Strength.
    // NPC pixels receive a balanced AO strength (65% of AO_Strength) to sculpt
    // natural depth in eye sockets, nostrils, jawline, and clothing folds without
    // excessive darkening or harshness on animated faces.
    float effectiveAOStrength = npcMask > 0.5f ? (AO_Strength * 0.65f) : AO_Strength;
    float finalVisibility = saturate( lerp( 1.0f, visibility, effectiveAOStrength ) );
    return float4( finalVisibility.xxx, 1.0 );
}
