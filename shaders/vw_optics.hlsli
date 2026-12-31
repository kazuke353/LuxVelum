static const float kWaterF0 = 0.02;
static const float kInversePi = 0.31830989;
static const float kInverseFourPi = 0.0795775;
static const float kSunScatterFadePerYard = 0.005;
static const float kFoamRoughness = 0.8;
static const float kRoughnessExponent = 0.25;
static const float kMinRoughnessMoment = 1e-8;
static const float kRefractionUvPerSlopeYard = 0.005;
static const float kMaxRefractionDepth = 50;
static const float kShoreFadePerYard = 2;
static const float kFoamStateGain = 10;
static const float kFoamWrap = 0.25;
static const float kFoamCrestSharpness = 8;
static const float kCrestColourBlend = 0.5;
static const float kMinCosine = 1e-5;
static const float kMinPhaseDenominator = 1e-6;
static const float kMinSunAlpha = 1e-3;
static const float kSunDiscAlpha = 0.02;
static const float kGlintShoulder = 0.8;
static const float kMinGlintPeak = 1e-6;
static const float kMinAcrossLength = 1e-4;
static const float kMinVisibilityDenominator = 1e-5;

struct Refraction
{
    float3 copied;
    float3 scene;
    float pathDepth;
};

float3 HueKeepingLimit(float3 colour)
{
    return colour / max(1, max(colour.r, max(colour.g, colour.b)));
}

float FresnelSchlick(float cosine)
{
    return kWaterF0 + (1 - kWaterF0) * pow(1 - saturate(cosine), 5);
}

float PerceptualRoughness(float parameter, float variance)
{
    return saturate(pow(max(parameter * abs(parameter) + variance, kMinRoughnessMoment), kRoughnessExponent));
}

float EnvironmentRoughness(float foamCoverage, float variance)
{
    float waves = pow(max(variance, kMinRoughnessMoment), kRoughnessExponent);
    return saturate(waves + lerp(EnvironmentRoughnessParameter(), kFoamRoughness, foamCoverage));
}

float EnvironmentBrdf(float roughness, float NoV)
{
    float4 r = roughness * float4(-1, -0.0275, -0.572, 0.022) + float4(1, 0.0425, 1.04, -0.04);
    float a004 = min(r.x * r.x, exp2(-9.28 * NoV)) * r.x + r.y;
    float2 ab = float2(-1.04, 1.04) * a004 + r.zw;
    return kWaterF0 * ab.x + ab.y;
}

Refraction RefractScene(WaterPixel w, float2 slope)
{
    float2 refractedUv = w.uv + slope * kRefractionUvPerSlopeYard * min(kMaxRefractionDepth, w.sceneZ - w.waterZ);
    float refractedZ = CopiedViewDepth(sSceneDepth, refractedUv);
    bool unrefracted = refractedZ < w.waterZ;
    float2 colourUv = unrefracted ? w.uv : refractedUv;
    float colourZ = unrefracted ? w.sceneZ : refractedZ;
    Refraction r;
    r.copied = tex2Dlod(sSceneColour, float4(colourUv, 0, 0)).rgb;
    r.scene = GammaToLinear(WithoutStockFog(r.copied, colourZ));
    r.pathDepth = max(0, max(refractedZ, w.sceneZ) - w.waterZ);
    return r;
}

float3 Transmittance(float pathDepth)
{
    return exp(-AbsorptionPerYard() * pathDepth);
}

float3 InScattering(float3 V, float NoV, float crestTilt, float oxygen, float viewZ, float3 transmittance)
{
    float g = ScatteringAnisotropy();
    float cosTheta = -dot(V, ToLight());
    float phase = (1 - g * g) / pow(max(1 + g * g - 2 * g * cosTheta, kMinPhaseDenominator), 1.5);
    float4 intensity = cScatteringIntensities;
    float forward = crestTilt * (NoV * NoV * intensity.x + intensity.y);
    float foamed = saturate(ToLight().z) * oxygen * intensity.w * kInversePi;
    float normaliser = 1 / max(1, intensity.z + foamed + forward);
    float3 sun = SunVisibility() * SunTransmission() * kPi * SunColour();
    float3 direct = (forward * phase * kInverseFourPi + foamed) * normaliser * sun;
    float3 surrounding = exp(-kSunScatterFadePerYard * viewZ) * kInverseFourPi * sun + SkyScatter();
    float3 colour = lerp(TroughScatteringColour(), CrestScatteringColour(), kCrestColourBlend);
    return (1 - transmittance) * (direct + intensity.z * surrounding) * colour;
}

float WrappedFoamDiffuse(float NoL, float3 L)
{
    return saturate(NoL + kFoamWrap * saturate(L.z));
}

float3 FoamLight(float3 N, float foamState)
{
    float3 L = ToLight();
    float NoL = clamp(dot(N, L), kMinCosine, 1);
    float state = saturate(foamState * kFoamStateGain);
    float crest = saturate(state * state * (3 - 2 * state) * L.z);
    float diffuse = lerp(WrappedFoamDiffuse(NoL, L), pow(NoL, kFoamCrestSharpness), crest) * SunVisibility();
    return GammaToLinear(saturate(cClientAmbientEncoded.rgb + cClientSunEncoded.rgb * diffuse));
}

float3 AcrossTheView(float3 N, float3 V)
{
    float3 across = cross(float3(0, 0, 1), V);
    across = length(across) > kMinAcrossLength ? across : float3(1, 0, 0);
    return normalize(across - N * dot(across, N));
}

float SunGlint(float roughness, float3 N, float3 V, float3 L)
{
    float3 H = normalize(V + L);
    float NoH = saturate(dot(N, H));
    float NoL = saturate(dot(N, L));
    float NoV = max(dot(N, V), kMinCosine);
    float alpha = max(roughness * roughness, kMinSunAlpha);
    float alongAlpha = saturate(alpha + kSunDiscAlpha);
    float discAlpha = alongAlpha;
    float acrossAlpha = saturate(alpha + GlintDiscAlpha());
    float3 across = AcrossTheView(N, V);
    float3 along = cross(N, across);
    float hAcross = dot(H, across) / acrossAlpha;
    float hAlong = dot(H, along) / alongAlpha;
    float lobe = hAcross * hAcross + hAlong * hAlong + NoH * NoH;
    float distribution = alpha * alpha / (kPi * discAlpha * acrossAlpha * alongAlpha * alongAlpha * lobe * lobe);
    float visibility = 0.5 / max(NoL * (NoV * (1 - alpha) + alpha) + NoV * (NoL * (1 - alpha) + alpha),
                                 kMinVisibilityDenominator);
    return distribution * visibility * FresnelSchlick(dot(V, H)) * NoL;
}

float3 SoftGlint(float3 glint)
{
    float peak = max(glint.r, max(glint.g, glint.b));
    float softened = kGlintShoulder * (1 - exp(-peak / kGlintShoulder));
    return glint * (peak > kMinGlintPeak ? softened / peak : 0);
}
