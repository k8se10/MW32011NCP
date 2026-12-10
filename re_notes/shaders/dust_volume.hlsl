// dust_volume.hlsl -- depth-aware, wind-blown dust (ps_3_0), the replacement for Dome's sprite
// sandstorm (2026-12-09). Marches each pixel's view ray from the camera to the scene depth through
// a procedural, wind-scrolled density field and blends a dust colour over the scene by the
// accumulated optical depth. Because it is volumetric and stops at the depth buffer, nothing can
// produce a hard line where a sprite would cut through geometry.
//
// Compile: fxc /T ps_3_0 /E main /Fh dust_volume_ps.h /Vn g_dustVolumePixelShaderBytecode dust_volume.hlsl
sampler2D scene    : register(s0);
sampler2D depthTex : register(s1);   // engine FLOAT_Z (R32F linear depth), point sampled
sampler3D shelterTex : register(s2); // wind shelter map (0 = calm: under a roof or behind a wall), trilinear

float4 camOrigin : register(c0);     // xyz camera origin (game units), w time (seconds)
float4 camRight  : register(c1);     // xyz right * tanX, w density (optical depth per unit)
float4 camUp     : register(c2);     // xyz up * tanY,    w max march distance
float4 camFwd    : register(c3);     // xyz forward,      w noise scale (1/unit)
float4 wind      : register(c4);     // xy unit wind direction, z speed (units/s), w streak stretch
float4 dustCol   : register(c5);     // rgb dust colour, w max opacity
float4 surgeP    : register(c7);     // x surge strength, y surge length (units), z front speed as a fraction of wind speed
float4 coatA     : register(c8);     // x build-up ramp 0..1, y max coating opacity, z pattern scale (1/unit), w ground height (world z)
float4 grain     : register(c10);    // x flying-grain strength, y grain size, z grain presence threshold (higher = fewer), w wisp edge softness
float4 gridOrg   : register(c11);    // xyz shelter map origin, w 1 when a map is bound
float4 gridInv   : register(c12);    // xyz 1 / shelter map extent, w how much dust leaks into sheltered air (0..1)
float4 coatB     : register(c9);     // x coating height at full build-up (units), y diagonal slant of the drift lines, z pool radius on the ground (units)
float4 misc      : register(c6);     // x ambient floor, y depth is distance (1) or view z (0), z debug, w invalid-depth cutoff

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

float exposureAt(float3 p)
{
    float3 u = (p - gridOrg.xyz) * gridInv.xyz;
    float inside = (u.x >= 0.0 && u.y >= 0.0 && u.z >= 0.0 && u.x <= 1.0 && u.y <= 1.0 && u.z <= 1.0) ? 1.0 : 0.0;
    float e = tex3Dlod(shelterTex, float4(saturate(u), 0.0)).r;
    e = lerp(gridInv.w, 1.0, e);
    return lerp(1.0, e, gridOrg.w * inside);
}

float density(float3 p, float time)
{
    float2 along = wind.xy;
    float2 perp = float2(-along.y, along.x);
    float2 q = p.xy - along * (wind.z * time);                  // advect with the wind
    float2 c = float2(dot(q, along) / wind.w, dot(q, perp)) * camFwd.w; // stretch the gusts along the wind
    float n = vnoise(c) * 0.55 + vnoise(c * 2.3 + 7.7) * 0.3 + vnoise(c * 6.1 + 3.1) * 0.15;
    float layer = vnoise(float2(p.z * camFwd.w * 2.0, dot(q, along) * camFwd.w * 0.2));
    n = n * (0.6 + 0.8 * layer);
    float gust = smoothstep(0.46 - grain.w, 0.46 + grain.w, n);   // defined wisps with clear air between them
    // Surge fronts: bands of much denser dust that sweep along with the wind, with calmer stretches between them.
    float front = vnoise(float2((dot(p.xy, along) - wind.z * surgeP.z * time) / surgeP.y, 17.0));
    float surge = pow(saturate((front - 0.42) * 2.4), 2.0);
    return gust * (0.35 + surgeP.x * 3.0 * surge) * exposureAt(p);
}

// Flying grains: layers of sparse, hard-edged streaks, each a fixed fraction of the screen (about a pixel
// wide, a few pixels long) whatever the layer's distance, stretched along the wind and carried by it. A
// grain is hidden when a surface is nearer than its layer, so nothing shows through walls.
float particles(float3 dir, float t, float time)
{
    float2 along = wind.xy;
    float2 perp = float2(-along.y, along.x);
    float tanY = length(camUp.xyz);
    float acc = 0.0;
    [unroll]
    for (int L = 0; L < 4; L++)
    {
        float dL = 80.0 * pow(2.3, L);                       // 80, 184, 423, 973 units from the camera
        float sL = dL * 2.0 * tanY / (150.0 / grain.y);      // one cell is 1/150 of the screen height
        float3 p = camOrigin.xyz + dir * dL;
        float2 q = p.xy - along * (wind.z * time * (0.85 + 0.1 * L));
        float3 f = float3(dot(q, along) / (sL * 3.0), dot(q, perp) / sL, p.z / sL);   // 3 cells of length per cell of width
        float3 cell = floor(f);
        float3 fr = frac(f) - 0.5;
        float h = hash(cell.xy * 1.37 + cell.z * 37.1 + L * 11.0);
        float3 center = float3(hash(cell.xy + 3.3 + cell.z), hash(cell.xy + 7.9), hash(cell.yx + 1.1 + cell.z)) - 0.5;
        float3 dd = (fr - center * 0.7) * float3(1.0 / 0.30, 1.0 / 0.10, 1.0 / 0.30);
        float speck = (h > grain.z) ? saturate(1.6 - length(dd) * 1.6) : 0.0;   // hard edge, one to two pixels wide
        speck *= exposureAt(p);
        float seen = saturate((t - dL - 50.0) / (dL * 0.05 + 25.0));   // a grain must be clearly in front of the surface
        acc += speck * seen * (1.0 - L * 0.15);
    }
    return acc;
}

float4 main(float2 uv : TEXCOORD0) : COLOR0
{
    float3 col = tex2D(scene, uv).rgb;
    float raw = tex2Dlod(depthTex, float4(uv, 0.0, 0.0)).r;
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float3 dir = camFwd.xyz + camRight.xyz * ndc.x + camUp.xyz * ndc.y;
    float tScene = (misc.y > 0.5) ? raw / length(dir) : raw;
    float validDepth = (raw > 0.0 && raw < misc.w && tScene < camUp.w) ? 1.0 : 0.0;
    float t = (tScene > 0.0 && tScene < camUp.w) ? tScene : camUp.w;   // sky / invalid depth: march to the limit

    // Surface orientation from the depth buffer: world position and its screen-space derivatives (kept
    // outside any branch, gradient instructions need uniform flow).
    float3 P = camOrigin.xyz + dir * t;
    float3 dPx = ddx(P);
    float3 dPy = ddy(P);
    float3 nrm = cross(dPx, dPy);
    float3 n = nrm / max(length(nrm), 1e-5);
    n = (dot(n, dir) > 0.0) ? -n : n;
    float2 uvStep = float2(abs(ddx(uv.x)), abs(ddy(uv.y)));
    float pxWorld = max(length(dPy), 1e-3);
    float edgeOk = (length(dPx) < t * 0.03 && length(dPy) < t * 0.03) ? 1.0 : 0.0;   // reject depth discontinuities

    if (raw <= 0.0 || raw >= misc.w) return float4(col, 1.0);        // not a real distance (viewmodel, cleared depth): no dust
    if (misc.z > 0.5 && misc.z < 1.5) return float4(frac(t / 200.0).xxx, 1.0);   // debug 1: distance bands

    float jitter = hash(uv * 977.0 + frac(camOrigin.w));
    float stepLen = t / 14.0;
    float tau = 0.0;
    [loop]
    for (int k = 0; k < 14; k++)
    {
        float sd = (k + jitter) * stepLen;
        float3 p = camOrigin.xyz + dir * sd;
        // Dust thins out over the last ~100 units before a surface instead of piling up against it.
        float nearSurface = (validDepth > 0.5) ? smoothstep(0.0, 100.0, t - sd) : 1.0;
        tau += density(p, camOrigin.w) * stepLen * nearSurface;
    }
    tau *= camRight.w;
    if (misc.z > 1.5) return float4(saturate(tau).xxx, 1.0);     // debug 2: dust amount only

    // Beer-Lambert participating medium (how Frostbite and most modern games do haze and dust): the scene
    // behind is attenuated by a transmittance T = exp(-tau * extinction) per colour channel, and light the
    // dust scatters toward the eye is added in proportion to how much was removed. This replaces a lerp toward
    // a flat dust colour, which pulled every pixel toward one brightness and washed the colours out. Sand
    // absorbs blue more than red, so what shows through shifts warm instead of going grey, and the scene's own
    // contrast and saturation survive because it is multiplied, not replaced.
    float luma = dot(col, float3(0.299, 0.587, 0.114));
    float lit = misc.x + (1.0 - misc.x) * saturate(luma * 1.5);   // dust is darker in dark rooms
    float shade = lerp(1.3, 0.7, saturate(tau * 1.6));            // thick wisps read darker, thin edges catch the light
    float3 ext = float3(0.85, 1.0, 1.35);
    float3 T = max(exp(-tau * ext * (dustCol.w * 1.6)), 0.4);     // never fully replaces the scene
    float3 scat = dustCol.rgb * lit * shade * 0.55;                // dust scatters less light than the surface it covers
    float sc = 1.0 - dot(T, float3(0.3333, 0.3333, 0.3333));
    float3 chroma = clamp(col / max(luma, 0.06), 0.35, 1.9);   // the scene's own colour, before the haze
    col = col * T + scat * sc;
    col = lerp(col, (dustCol.rgb * (0.55 + 0.8 * lit) + 0.04) * lerp(float3(1, 1, 1), chroma, 0.6), saturate(particles(dir, t, camOrigin.w) * grain.x) * 0.85);

    // Sand drifts against wind-facing walls: thin diagonal streaks, thickest near the base, building up
    // over time to a cap (coatA.x ramps 0..1, coatA.y is the cap).
    float2 along = wind.xy;
    float2 perp = float2(-along.y, along.x);
    float windward = saturate(-dot(n.xy, along) * 1.5) * saturate((1.0 - abs(n.z)) * 2.0);
    float h = P.z - coatA.w;
    float reach = coatB.x * (0.25 + 0.75 * coatA.x);
    float lowFade = pow(saturate(1.0 - h / reach), 1.5) * step(-30.0, h);
    float pc = dot(P.xy, perp);
    float across = pc - P.z * coatB.y;                  // slanted drift lines
    float lineAxis = P.z + pc * coatB.y;
    float streak = vnoise(float2(across * coatA.z, lineAxis * coatA.z * 0.12)) * 0.75
                 + vnoise(float2(across * coatA.z * 4.0, lineAxis * coatA.z * 0.5)) * 0.25;
    float cover = saturate((coatA.x * 1.3 - streak * 0.8) * 3.0);
    float coat = cover * lowFade * windward * edgeOk * validDepth * coatA.y * exposureAt(P + n * 32.0);
    float grain = 0.85 + 0.3 * hash(floor(P.xy * 0.5) + P.z * 0.37);
    col = lerp(col, dustCol.rgb * lit * grain, saturate(coat));

    // Sand pooled on the ground around the bases of anything that rises above it: look at the depth around this
    // pixel, and where a raised surface is close by the floor here is sand, thickest against the base, with
    // soft ripples across the wind.
    float pool = 0.0;
    [unroll]
    for (int ring = 0; ring < 2; ring++)
    {
        [unroll]
        for (int i = 0; i < 8; i++)
        {
            float ang = i * 0.785398;
            float rr = coatB.z * (ring == 0 ? 1.0 : 0.4);
            float2 uv2 = uv + float2(cos(ang), sin(ang)) * (rr / pxWorld) * uvStep;
            float raw2 = tex2Dlod(depthTex, float4(uv2, 0.0, 0.0)).r;
            float2 ndc2 = float2(uv2.x * 2.0 - 1.0, 1.0 - uv2.y * 2.0);
            float3 dir2 = camFwd.xyz + camRight.xyz * ndc2.x + camUp.xyz * ndc2.y;
            float t2 = (misc.y > 0.5) ? raw2 / length(dir2) : raw2;
            float3 d3 = camOrigin.xyz + dir2 * t2 - P;
            float hd = length(d3.xy);
            float ok = (raw2 > 0.0 && raw2 < misc.w) ? 1.0 : 0.0;
            float side = lerp(0.65, 1.0, saturate(dot(d3.xy, along) / max(hd, 1.0) * 0.5 + 0.5));
            pool = max(pool, ok * side * saturate((d3.z - 25.0) / 80.0) * saturate(1.0 - hd / (coatB.z * 1.2)));
        }
    }
    float ground = saturate((n.z - 0.6) * 4.0);
    float ripple = 0.5 + 0.5 * sin(dot(P.xy, along) * 0.045 + vnoise(P.xy * 0.012) * 6.0);
    float poolA = pow(pool, 0.7) * ground * edgeOk * validDepth * saturate(coatA.x * 1.4) * saturate(coatA.y * 1.15) * exposureAt(P + float3(0, 0, 40));
    col = lerp(col, dustCol.rgb * lit * (0.82 + 0.3 * ripple) * grain, saturate(poolA));
    return float4(col, 1.0);
}
