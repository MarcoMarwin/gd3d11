//--------------------------------------------------------------------------------------
// Hull + Domain shaders for tessellated 3D FFT ocean waves integrated with ShoreField surf.
//--------------------------------------------------------------------------------------
cbuffer OceanTessCB : register( b0 )
{
	matrix OT_View;
	matrix OT_ViewProj;
	float4 OT_Camera;       // xyz = camera world pos, w = timeSeconds
	float4 OT_Tile;         // cascade tile lengths
	float4 OT_ShoreMap;     // xy = minXZ, zw = invSize
	float4 OT_Params;       // x = texels, y = unitsPerMetre, z = shoreFieldState, w = drift
	float4 OT_WaveParams;   // x = waveStrength (F11 Water Waves), y = swellScale, z = stormBoost, w = unused
};

Texture2DArray<float4> TX_OceanDisp : register( t0 );
Texture2DArray<float4> TX_OceanDeriv : register( t1 );
Texture2D TX_ShoreField : register( t2 );
SamplerState SS_Linear : register( s0 );
SamplerState SS_Clamp : register( s1 );

#define OceanTile OT_Tile
#define OceanTexels OT_Params.x
#define OceanUnitsPerMetre OT_Params.y
#define OceanFetchDisp(c, uv, lod) TX_OceanDisp.SampleLevel(SS_Linear, float3(uv, (float)(c)), lod)
#define OceanFetchDeriv(c, uv, lod) TX_OceanDeriv.SampleLevel(SS_Linear, float3(uv, (float)(c)), lod)
#include <include/OceanSurface.hlsl>

static const float kOceanPixelsPerEdge = 18.0f;

float4 OceanShoreFieldAt( float2 xz )
{
	float2 uv = (xz - OT_ShoreMap.xy) * OT_ShoreMap.zw;
	if ( OT_Params.z < 0.5f || any( uv < 0.0f ) || any( uv > 1.0f ) )
		return float4( 30000.0f, 5000.0f, 0.0f, 0.0f );
	float4 field = TX_ShoreField.SampleLevel( SS_Clamp, uv, 0 );
	float2 edgeDist = min( uv, 1.0f - uv );
	float borderFade = smoothstep( 0.0f, 0.03f, min( edgeDist.x, edgeDist.y ) );
	field.x = lerp( 30000.0f, field.x, borderFade );
	field.y = lerp( 5000.0f, field.y, borderFade );
	field.zw *= borderFade;
	return field;
}

float ComputeOceanShoreSwellHeight( float2 xz, float4 field, float time )
{
	float shoreDist = field.x;
	float shoreDepth = field.y;
	float coherence = saturate( length( field.zw ) * 1.25f );
	if ( coherence <= 0.001f || shoreDist > 2600.0f || shoreDepth > 420.0f )
		return 0.0f;

	// Matches PS_Water's WaterSurfAt(isOcean = true) wavelength/period/wind refraction so 3D swell lifts in sync with shore surf.
	float refractedDist = shoreDist - dot( xz, float2( -0.70710678f, 0.70710678f ) ) * 0.28f;
	float phase = refractedDist / 900.0f + time / 7.0f;
	float cycle = frac( phase );
	float waveRise = sin( cycle * 6.2831853f ) * 0.5f + 0.5f;
	float shallowMask = smoothstep( 10.0f, 75.0f, shoreDepth ) * (1.0f - smoothstep( 160.0f, 420.0f, shoreDepth ));
	float distMask = 1.0f - smoothstep( 1400.0f, 2600.0f, shoreDist );
	return (waveRise - 0.35f) * 16.0f * shallowMask * distMask * coherence;
}

struct TessVertex
{
	float3 pos  : POSITION;
	float3 wnrm : NORMAL;
	float2 uv   : TEXCOORD0;
	float4 col  : TEXCOORD1;
};

struct PatchTess
{
	float edge[3] : SV_TessFactor;
	float inside  : SV_InsideTessFactor;
};

float OceanEdgeFactor( float3 a, float3 b, float maxTess )
{
	float dist = length( 0.5f * (a + b) - OT_Camera.xyz );
	float spacing = max( dist * 0.0014f * kOceanPixelsPerEdge, 165.0f );
	return clamp( length( a - b ) / spacing, 1.0f, maxTess );
}

PatchTess OceanPatchConstants( InputPatch<TessVertex, 3> p )
{
	PatchTess t;
	float4 c0 = mul( float4( p[0].pos, 1.0f ), OT_ViewProj );
	float4 c1 = mul( float4( p[1].pos, 1.0f ), OT_ViewProj );
	float4 c2 = mul( float4( p[2].pos, 1.0f ), OT_ViewProj );
	float m = 1.40f;
	bool outside =
		(c0.x < -c0.w * m && c1.x < -c1.w * m && c2.x < -c2.w * m) ||
		(c0.x >  c0.w * m && c1.x >  c1.w * m && c2.x >  c2.w * m) ||
		(c0.y < -c0.w * m && c1.y < -c1.w * m && c2.y < -c2.w * m) ||
		(c0.y >  c0.w * m && c1.y >  c1.w * m && c2.y >  c2.w * m) ||
		(c0.w < 0.0f && c1.w < 0.0f && c2.w < 0.0f);

	float3 patchCenter = (p[0].pos + p[1].pos + p[2].pos) * (1.0f / 3.0f);
	float patchDist = length( patchCenter - OT_Camera.xyz );
	float distTessFade = 1.0f - smoothstep( 10000.0f, 22000.0f, patchDist );
	float maxTess = lerp( 1.0f, lerp( 8.0f, 20.0f, saturate( OT_WaveParams.x ) ), distTessFade );
	float f0 = OceanEdgeFactor( p[1].pos, p[2].pos, maxTess );
	float f1 = OceanEdgeFactor( p[2].pos, p[0].pos, maxTess );
	float f2 = OceanEdgeFactor( p[0].pos, p[1].pos, maxTess );
	t.edge[0] = outside ? 0.0f : f0;
	t.edge[1] = outside ? 0.0f : f1;
	t.edge[2] = outside ? 0.0f : f2;
	t.inside = outside ? 0.0f : max( f0, max( f1, f2 ) );
	return t;
}

[domain( "tri" )]
[partitioning( "fractional_odd" )]
[outputtopology( "triangle_cw" )]
[outputcontrolpoints( 3 )]
[patchconstantfunc( "OceanPatchConstants" )]
TessVertex HSMain( InputPatch<TessVertex, 3> p, uint id : SV_OutputControlPointID )
{
	return p[id];
}

// Matches PS_Water's PS_INPUT layout verbatim.
struct DS_OUTPUT
{
	float2 vTexcoord      : TEXCOORD0;
	float2 vTexcoord2     : TEXCOORD1;
	float4 vDiffuse       : TEXCOORD2;
	float3 vNormalWS      : TEXCOORD4;
	float3 vWorldPosition : TEXCOORD5;
	float4 vPosition      : SV_POSITION;
};

[domain( "tri" )]
DS_OUTPUT DSMain( PatchTess t, float3 bary : SV_DomainLocation, const OutputPatch<TessVertex, 3> p )
{
	float3 pos = p[0].pos * bary.x + p[1].pos * bary.y + p[2].pos * bary.z;
	float3 wnrm = normalize( p[0].wnrm * bary.x + p[1].wnrm * bary.y + p[2].wnrm * bary.z );

	float dist = length( pos - OT_Camera.xyz );
	float farFade = 1.0f - smoothstep( 22000.0f, 26000.0f, dist );
	float flatness = smoothstep( 0.64278761f, 0.77714596f, abs( wnrm.y ) );
	float waveScale = saturate( OT_WaveParams.x ) * flatness * lerp( 1.0f, 1.12f, saturate( OT_WaveParams.z ) ) * farFade;

	if ( farFade > 0.001f && flatness > 0.001f )
	{
		float4 field = OceanShoreFieldAt( pos.xz );
		float2 weights = OceanShoreWeights( field.y, field.x );
		if ( waveScale > 0.001f && (weights.x > 0.001f || weights.y > 0.001f) )
		{
			// Filter out high-frequency short ripples from 3D vertex displacement and shape swells
			// into distinct, widely-spaced crests over calm water (_________/\_________/\).
			float footprintM = max( dist * 0.0014f * kOceanPixelsPerEdge / OceanUnitsPerMetre, 2.20f );
			float3 disp = OceanEvaluateOffset( pos.xz, footprintM, weights, OT_Params.w ) * waveScale;
			float crestRef = 60.0f;
			if ( disp.y > 0.0f )
				disp.y = pow( saturate( disp.y / crestRef ), 1.45f ) * crestRef + max( disp.y - crestRef, 0.0f );
			else
				disp.y *= 0.25f;
			disp.xz *= 0.55f;
			pos += disp;
		}

		if ( OT_Params.z > 0.5f && OT_WaveParams.y > 0.001f )
		{
			pos.y += ComputeOceanShoreSwellHeight( pos.xz, field, OT_Camera.w ) * OT_WaveParams.y * flatness * farFade;
		}
	}

	DS_OUTPUT o;
	o.vTexcoord = p[0].uv * bary.x + p[1].uv * bary.y + p[2].uv * bary.z;
	float4 viewPos = mul( float4( pos, 1.0f ), OT_View );
	o.vTexcoord2 = float2( viewPos.z, length( viewPos.xyz ) );
	o.vDiffuse = p[0].col * bary.x + p[1].col * bary.y + p[2].col * bary.z;
	o.vNormalWS = wnrm;
	o.vWorldPosition = pos;
	o.vPosition = mul( float4( pos, 1.0f ), OT_ViewProj );
	return o;
}
