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
	float4 UB_BubblesPosRadius[384]; // xyz = world pos, w = radius
	float4 UB_BubblesParams[384];    // x = alpha, y = phase, zw = unused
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

	float r = sqrt( r2 );
	float edgeSoft = pow( 1.0f - smoothstep( 0.35f, 1.0f, r ), 1.6f );
	float nz = sqrt( max( 0.0f, 1.0f - r2 ) );
	float3 sphereN = float3( Input.vLocalUV.x, Input.vLocalUV.y, nz );

	float fresnel = pow( saturate( 1.0f - nz ), 1.6f ) * edgeSoft;
	float3 lightDir = normalize( float3( 0.42f, 0.74f, 0.52f ) );
	float spec = pow( saturate( dot( sphereN, lightDir ) ), 12.0f ) * edgeSoft;

	float lightScale = lerp( 0.14f, 1.15f, saturate( UB_DayLight ) );
	float specMix = saturate( spec * 1.4f );
	float3 color = lerp( float3( 0.68f, 0.88f, 0.96f ), float3( 0.98f, 1.00f, 1.00f ), specMix ) * lightScale;

	float alphaScale = lerp( 0.72f, 1.00f, saturate( UB_DayLight ) );
	float alpha = saturate( ( 0.06f * edgeSoft + 0.58f * fresnel + 0.78f * spec ) * Input.vAlpha * alphaScale );
	return float4( color, alpha );
}
