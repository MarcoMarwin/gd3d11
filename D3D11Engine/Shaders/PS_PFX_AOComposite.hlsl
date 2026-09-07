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
    visibility = npcMask > 0.5f
        ? 1.0f
        : saturate( lerp( 1.0f, visibility, AO_Strength ) );
    return float4( visibility.xxx, 1.0 );
}
