SamplerState SS_PointClamp : register( s0 );
Texture2D TX_AO : register( t0 );
Texture2D TX_GBufferMaterial : register( t1 );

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
    const float rawVisibility = TX_AO.SampleLevel( SS_PointClamp, input.vTexcoord, 0 ).r;
    const float encodedSpecIntensity = TX_GBufferMaterial.SampleLevel( SS_PointClamp, input.vTexcoord, 0 ).x;
    // PS_Diffuse encodes NPC material class in the existing negative
    // specular-intensity range (-0.5 .. -2.0). Vegetation uses the lower
    // range and remains eligible for normal XeGTAO.
    const bool isNpcPixel = encodedSpecIntensity < -0.5f && encodedSpecIntensity >= -2.0f;
    float visibility = isNpcPixel
        ? 1.0f
        : saturate( lerp( 1.0, rawVisibility, AO_Strength ) );
    return float4( visibility.xxx, 1.0 );
}
