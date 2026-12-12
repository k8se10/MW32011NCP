// rt_gi_composite.hlsl -- adds the ray-traced coloured bounce light (rt_ao_x64.cpp's GI texture) to the lit
// picture and applies the traced occlusion. s0 = scene, s1 = GI (A8R8G8B8, each colour channel stored as sqrt of
// the bounce light, often at a lower resolution than the scene), s2 = the engine's linear depth (R32F, any size).
// c0.x = GI strength (1 = the RayTracingGIStrength 100% setting), c0.y = occlusion strength (0..1).
// c1.xy = 1 / GI texture size, c1.z = 1 when the depth image is bound (else plain bilinear), c1.w unused.
// The GI texture's alpha is the traced occlusion (0 open .. 1 fully blocked).
//
// Depth-aware upsample (2026-12-12): the trace runs at a fraction of the screen size, and bilinear upsampling
// smeared a wall's occlusion across every silhouette in front of it (the squared outline through the weapon and
// props). The four nearest GI texels are now weighted by how close their depth is to this pixel's depth, so a
// pixel only takes light from texels on the same surface.
// Compile: fxc -T ps_3_0 -E main -O3 -Fh src/rt_gi_composite_ps.h -Vn g_rtGiCompositePixelShaderBytecode
sampler2D scene : register(s0);
sampler2D gi : register(s1);
sampler2D depthTex : register(s2);
float4 c0 : register(c0);
float4 c1 : register(c1);

float4 main(float2 uv : TEXCOORD0) : COLOR0
{
    float4 s = tex2D(scene, uv);
    float4 gt;
    if (c1.z > 0.5) {
        // Position in GI texels, with texel centres at .5; f = fractional bilinear weight.
        float2 gp = uv / c1.xy - 0.5;
        float2 base = floor(gp);
        float2 f = gp - base;
        float2 uv0 = (base + 0.5) * c1.xy;
        float dc = min(tex2D(depthTex, uv).x, 100000.0);
        float4 acc = 0;
        float wsum = 0;
        float4 best = 0;
        float bestW = -1;
        [unroll] for (float i = 0; i < 4; i++) {
            float2 o = float2(fmod(i, 2.0), floor(i * 0.5));
            float2 tuv = uv0 + o * c1.xy;
            float bw = (o.x > 0.5 ? f.x : 1.0 - f.x) * (o.y > 0.5 ? f.y : 1.0 - f.y);
            float di = min(tex2D(depthTex, tuv).x, 100000.0);
            float rel = abs(di - dc) / max(dc, 1.0);
            float w = bw / (1.0 + 400.0 * rel * rel);
            float4 g4 = tex2D(gi, tuv);
            acc += g4 * w;
            wsum += w;
            if (w > bestW) { bestW = w; best = g4; }
        }
        gt = wsum > 0.0005 ? acc / wsum : best;
    } else {
        gt = tex2D(gi, uv);
    }
    float3 g = gt.rgb;
    g = g * g;
    // Bounce light is reflected by the surface it lands on, so it scales with that surface's own colour; the
    // small floor lets very dark surfaces take a little of it too.
    float3 add = g * (0.05 + s.rgb) * (c0.x * 3.0);
    float3 lit = s.rgb * (1.0 - saturate(gt.a * c0.y));
    return float4(lit + add, s.a);
}
