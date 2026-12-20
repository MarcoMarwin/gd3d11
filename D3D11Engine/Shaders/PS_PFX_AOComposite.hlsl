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
    // NPC pixels (1.0) receive 65% of AO_Strength.
    // Foliage/alpha-tested leaves (0.25) receive 45% of AO_Strength so overlapping leaf cards
    // keep natural canopy depth without turning into pitch-black blobs.
    float effectiveAOStrength = npcMask > 0.5f
        ? (AO_Strength * 0.65f)
        : (npcMask > 0.1f ? (AO_Strength * 0.45f) : AO_Strength);
    float finalVisibility = saturate( lerp( 1.0f, visibility, effectiveAOStrength ) );
    return float4( finalVisibility.xxx, 1.0 );
}
