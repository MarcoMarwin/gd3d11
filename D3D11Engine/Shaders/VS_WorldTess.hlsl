//--------------------------------------------------------------------------------------
// VS_WorldTess.hlsl - Vertex Shader for Terrain/Rock Phong Tessellation
//--------------------------------------------------------------------------------------

struct VS_INPUT
{
    float3 vPosition     : POSITION;
    float3 vNormal       : NORMAL;
    float2 vTex1         : TEXCOORD0;
    float2 vTex2         : TEXCOORD1;
    uint   dwColor       : DIFFUSE;
    float3 vSmoothNormal : TEXCOORD2;
    float  fTessWeight   : TEXCOORD3;
};

struct VS_OUTPUT
{
    float3 vWorldPos       : WORLDPOS;
    float3 vSmoothNormalWS : SMOOTHNORMAL;
    float3 vVertexNormalWS : VERTEXNORMAL;
    float2 vTexcoord       : TEXCOORD0;
    float2 vTexcoord2      : TEXCOORD1;
    float4 vDiffuse        : TEXCOORD2;
    float  vTessWeight     : TESSWEIGHT;
};

float3 SafeNormalize( float3 v )
{
    float lenSq = dot( v, v );
    return (lenSq > 1e-12f) ? (v * rsqrt( lenSq )) : float3( 0.0f, 1.0f, 0.0f );
}

float4 UnpackDiffuseColor( uint c )
{
    return float4(
        ((c >> 16) & 0xFF) / 255.0f,
        ((c >> 8)  & 0xFF) / 255.0f,
        ( c        & 0xFF) / 255.0f,
        ((c >> 24) & 0xFF) / 255.0f
    );
}

VS_OUTPUT VSMain( VS_INPUT Input )
{
    VS_OUTPUT Output;

    // DrawWorldMesh vertices and normals are already in World Space
    Output.vWorldPos       = Input.vPosition;
    Output.vVertexNormalWS = SafeNormalize( Input.vNormal );
    Output.vSmoothNormalWS = SafeNormalize( Input.vSmoothNormal );
    Output.vTexcoord       = Input.vTex1;
    Output.vTexcoord2      = Input.vTex2;
    Output.vDiffuse        = UnpackDiffuseColor( Input.dwColor );
    Output.vTessWeight     = Input.fTessWeight;

    return Output;
}
