// rt_gi_composite.hlsl -- adds the ray-traced coloured bounce light (rt_ao_x64.cpp's GI texture) to the lit
// picture. s0 = scene, s1 = GI (A8R8G8B8, each channel stored as sqrt of the bounce light, possibly at a lower
// resolution than the scene, sampled bilinear). c0.x = GI strength (1 = the RayTracingGIStrength 100% setting), c0.y = occlusion strength (0..1).
// The GI texture's alpha is the traced occlusion (0 open .. 1 fully blocked).
// Compile: fxc -T ps_3_0 -E main -O3 -Fh src/rt_gi_composite_ps.h -Vn g_rtGiCompositePixelShaderBytecode
sampler2D scene : register(s0);
sampler2D gi : register(s1);
float4 c0 : register(c0);

float4 main(float2 uv : TEXCOORD0) : COLOR0
{
    float4 s = tex2D(scene, uv);
    float4 gt = tex2D(gi, uv);
    float3 g = gt.rgb;
    g = g * g;
    // Bounce light is reflected by the surface it lands on, so it scales with that surface's own colour; the
    // small floor lets very dark surfaces take a little of it too.
    float3 add = g * (0.05 + s.rgb) * (c0.x * 3.0);
    float3 lit = s.rgb * (1.0 - saturate(gt.a * c0.y));
    return float4(lit + add, s.a);
}
