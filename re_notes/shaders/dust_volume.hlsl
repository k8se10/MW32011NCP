// dust_volume.hlsl -- depth-aware, wind-blown dust (ps_3_0), the replacement for Dome's sprite
// sandstorm (2026-12-09). Marches each pixel's view ray from the camera to the scene depth through
// a procedural, wind-scrolled density field and blends a dust colour over the scene by the
// accumulated optical depth. Because it is volumetric and stops at the depth buffer, nothing can
// produce a hard line where a sprite would cut through geometry.
//
// Compile: fxc /T ps_3_0 /E main /Fh dust_volume_ps.h /Vn g_dustVolumePixelShaderBytecode dust_volume.hlsl
sampler2D scene    : register(s0);
sampler2D depthTex : register(s1);   // engine FLOAT_Z (R32F linear depth), point sampled

float4 camOrigin : register(c0);     // xyz camera origin (game units), w time (seconds)
float4 camRight  : register(c1);     // xyz right * tanX, w density (optical depth per unit)
float4 camUp     : register(c2);     // xyz up * tanY,    w max march distance
float4 camFwd    : register(c3);     // xyz forward,      w noise scale (1/unit)
float4 wind      : register(c4);     // xy unit wind direction, z speed (units/s), w streak stretch
float4 dustCol   : register(c5);     // rgb dust colour, w max opacity
float4 misc      : register(c6);     // x ambient floor, y depth is distance (1) or view z (0), z debug, w unused

float hash(float2 p)
{
    return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453);
}

float vnoise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash(i);
    float b = hash(i + float2(1.0, 0.0));
    float c = hash(i + float2(0.0, 1.0));
    float d = hash(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float density(float3 p, float time)
{
    float2 along = wind.xy;
    float2 perp = float2(-along.y, along.x);
    float2 q = p.xy - along * (wind.z * time);                  // advect with the wind
    float2 c = float2(dot(q, along) / wind.w, dot(q, perp)) * camFwd.w; // stretch the gusts along the wind
    float n = vnoise(c) * 0.6 + vnoise(c * 2.3 + 7.7) * 0.4;
    float layer = vnoise(float2(p.z * camFwd.w * 2.0, dot(q, along) * camFwd.w * 0.2));
    n = n * (0.6 + 0.8 * layer);
    return saturate((n - 0.30) * 1.6);                            // gaps between gusts
}

float4 main(float2 uv : TEXCOORD0) : COLOR0
{
    float3 col = tex2D(scene, uv).rgb;
    float raw = tex2Dlod(depthTex, float4(uv, 0.0, 0.0)).r;
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float3 dir = camFwd.xyz + camRight.xyz * ndc.x + camUp.xyz * ndc.y;
    float t = (misc.y > 0.5) ? raw / length(dir) : raw;
    if (!(t > 0.0) || t > camUp.w) t = camUp.w;                   // sky / invalid depth: march to the limit
    if (misc.z > 0.5 && misc.z < 1.5) return float4(frac(t / 200.0).xxx, 1.0);   // debug 1: distance bands

    float jitter = hash(uv * 977.0 + frac(camOrigin.w));
    float stepLen = t / 14.0;
    float tau = 0.0;
    [loop]
    for (int k = 0; k < 14; k++)
    {
        float3 p = camOrigin.xyz + dir * ((k + jitter) * stepLen);
        tau += density(p, camOrigin.w) * stepLen;
    }
    tau *= camRight.w;
    if (misc.z > 1.5) return float4(saturate(tau).xxx, 1.0);     // debug 2: dust amount only

    float opacity = (1.0 - exp(-tau)) * dustCol.w;
    float luma = dot(col, float3(0.299, 0.587, 0.114));
    float lit = misc.x + (1.0 - misc.x) * saturate(luma * 1.5);   // dust is darker in dark rooms
    col = lerp(col, dustCol.rgb * lit, opacity);
    return float4(col, 1.0);
}
