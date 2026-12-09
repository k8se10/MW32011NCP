// rt_gi_composite.hlsl -- adds the ray-traced coloured bounce light (rt_ao_x64.cpp's GI texture) to the lit
// picture. s0 = scene, s1 = GI (A8R8G8B8, each channel stored as sqrt of the bounce light, possibly at a lower
// resolution than the scene, sampled bilinear). c0.x = strength (1 = the RayTracingGIStrength 100% setting).
// Compile: fxc -T ps_3_0 -E main -O3 -Fh src/rt_gi_composite_ps.h -Vn g_rtGiCompositePixelShaderBytecode
sampler2D scene : register(s0);
sampler2D gi : register(s1);
float4 c0 : register(c0);

float4 main(float2 uv : TEXCOORD0) : COLOR0
{
    float4 s = tex2D(scene, uv);
    float3 g = tex2D(gi, uv).rgb;
    g = g * g;
    // Bounce light is reflected by the surface it lands on, so it scales with that surface's own colour; the
    // small floor lets very dark surfaces take a little of it too.
    float3 add = g * (0.05 + s.rgb) * (c0.x * 0.6);
    return float4(s.rgb + add, s.a);
}
