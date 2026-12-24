//--------------------------------------------------------------------------------------
// 3D Underwater Air Bubbles Shader (Fresnel rim + specular highlight, hardware Z-tested)
//--------------------------------------------------------------------------------------
cbuffer BubbleData : register( b0 )
{
	float4x4 UB_ViewProj;
	float3 UB_CamRight;
	float UB_Time;
	float3 UB_CamUp;
	float UB_DayLight;
	float4 UB_BubblesPosRadius[128]; // xyz = world pos, w = radius
	float4 UB_BubblesParams[128];    // x = alpha, y = phase, zw = unused
};

struct VS_OUTPUT
{
	float4 vPosition : SV_POSITION;
	float2 vLocalUV  : TEXCOORD0;
	float  vAlpha    : TEXCOORD1;
};

VS_OUTPUT VSMain( uint vid : SV_VertexID )
{
	static const float2 kCorners[6] =
	{
		float2( -1.0f, -1.0f ),
		float2( -1.0f,  1.0f ),
		float2(  1.0f,  1.0f ),
		float2( -1.0f, -1.0f ),
		float2(  1.0f,  1.0f ),
		float2(  1.0f, -1.0f )
	};

	uint idx = vid / 6;
	uint corner = vid % 6;
	float2 off = kCorners[corner];
	float4 posRad = UB_BubblesPosRadius[idx];
	float4 params = UB_BubblesParams[idx];

	float3 wsPos = posRad.xyz + ( UB_CamRight * off.x + UB_CamUp * off.y ) * posRad.w;

	VS_OUTPUT Output;
	Output.vPosition = mul( float4( wsPos, 1.0f ), UB_ViewProj );
	Output.vLocalUV = off;
	Output.vAlpha = params.x;
	return Output;
}

float4 PSMain( VS_OUTPUT Input ) : SV_TARGET
{
	float r2 = dot( Input.vLocalUV, Input.vLocalUV );
	if ( r2 >= 1.0f )
	{
		discard;
	}

	float nz = sqrt( max( 0.0f, 1.0f - r2 ) );
	float3 sphereN = float3( Input.vLocalUV.x, Input.vLocalUV.y, nz );

	float fresnel = pow( saturate( 1.0f - nz ), 2.2f );
	float3 lightDir = normalize( float3( 0.42f, 0.74f, 0.52f ) );
	float spec = pow( saturate( dot( sphereN, lightDir ) ), 28.0f );

	float lightScale = lerp( 0.35f, 1.0f, saturate( UB_DayLight ) );
	float3 rimColor = float3( 0.65f, 0.90f, 1.00f ) * ( 0.55f * fresnel + 0.12f ) * lightScale;
	float3 specColor = float3( 0.95f, 0.99f, 1.00f ) * ( spec * 1.15f * lightScale );
	float3 color = rimColor + specColor;

	float alpha = saturate( ( 0.06f + 0.58f * fresnel + 0.75f * spec ) * Input.vAlpha );
	return float4( color, alpha );
}
