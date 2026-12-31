#pragma once

#include <d3dcommon.h>

namespace grass_wind_checks
{
constexpr int kWindRow = 4;
constexpr int kCrossWindRow = 5;
constexpr int kUnitRow = 2;
constexpr int kPartingRow = 3;
constexpr int kCameraRow = 0;

GrassWindFrame Standing()
{
    GrassWindFrame frame = {};
    frame.camera[0] = -9000.0f;
    frame.camera[1] = 400.0f;
    frame.camera[2] = 70.0f;
    frame.focus[0] = -8990.0f;
    frame.focus[1] = 405.0f;
    frame.focus[2] = 65.0f;
    frame.focusValid = true;
    frame.seconds = 12345.678;
    return frame;
}

float WindAmplitude(const float rows[kGrassConstantCount][4])
{
    return std::hypot(rows[kWindRow][0], rows[kWindRow][1]) +
           std::hypot(rows[kCrossWindRow][0], rows[kCrossWindRow][1]);
}

using AssembleFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, UINT,
                                     ID3DBlob**, ID3DBlob**);
constexpr UINT kSkipValidation = 1u << 1;
constexpr uint32_t kEndToken = 0x0000FFFFu;
constexpr uint32_t kCommentOpcode = 0xFFFEu;
constexpr uint32_t kOpcodeMask = 0xFFFFu;
constexpr unsigned kCommentLengthShift = 16;
constexpr uint32_t kCommentLengthMask = 0x7FFFu;
constexpr const char* kVertexShaderHead = "vs_3_0\n    dcl_position v0\n    dcl_texcoord v3\n"
                                          "    dcl_position o0\n    dcl_texcoord o1.xy\n";
constexpr const char* kGrassBody = "    def c13, 0, 1, 0, 0\n    dp4 r0.x, c4, v0\n    add r0, r0, c3\n"
                                   "    mov o0, r0\n    mov o1.xy, v3\n";

AssembleFn MicrosoftAssembler()
{
    HMODULE module = LoadLibraryA("d3dcompiler_47.dll");
    return module ? reinterpret_cast<AssembleFn>(GetProcAddress(module, "D3DAssemble")) : nullptr;
}

std::vector<uint32_t> WithoutComments(const std::vector<uint32_t>& code)
{
    std::vector<uint32_t> kept(code.empty() ? 0 : 1, code.empty() ? 0 : code[0]);
    for (size_t at = 1; at < code.size();)
    {
        const bool comment = (code[at] & kOpcodeMask) == kCommentOpcode && code[at] != kEndToken;
        const size_t skip = comment ? 1 + ((code[at] >> kCommentLengthShift) & kCommentLengthMask) : 1;
        if (!comment)
            kept.push_back(code[at]);
        at += skip;
    }
    return kept;
}

std::vector<uint32_t> MicrosoftAssembled(const std::string& source)
{
    static const AssembleFn assemble = MicrosoftAssembler();
    ID3DBlob* code = nullptr;
    ID3DBlob* errors = nullptr;
    const HRESULT hr = assemble ? assemble(source.c_str(), source.size(), "grassCheck", nullptr, nullptr,
                                           kSkipValidation, &code, &errors)
                                : E_FAIL;
    if (FAILED(hr) || !code)
    {
        std::printf("     Microsoft's assembler refused the check shader: %s\n",
                    errors ? static_cast<const char*>(errors->GetBufferPointer()) : "no d3dcompiler_47.dll");
        if (errors)
            errors->Release();
        return {};
    }
    std::vector<uint32_t> tokens(code->GetBufferSize() / sizeof(uint32_t));
    std::memcpy(tokens.data(), code->GetBufferPointer(), tokens.size() * sizeof(uint32_t));
    code->Release();
    if (errors)
        errors->Release();
    return WithoutComments(tokens);
}

std::vector<uint32_t> BodyOf(const std::vector<uint32_t>& code)
{
    return code.size() > 2 ? std::vector<uint32_t>(code.begin() + 1, code.end() - 1) : std::vector<uint32_t>{};
}

std::vector<uint32_t> MotionOf(const std::vector<uint32_t>& code)
{
    const size_t head = MicrosoftAssembled(kVertexShaderHead).size();
    return head > 1 && code.size() > head ? std::vector<uint32_t>(code.begin() + head - 1, code.end() - 1)
                                          : std::vector<uint32_t>{};
}

bool IsGrass(const std::vector<uint32_t>& code)
{
    return !code.empty() && IsGrassShader(code.data(), static_cast<uint32_t>(code.size() * sizeof(uint32_t)));
}

std::vector<uint32_t> Swaying(const std::vector<uint32_t>& code, bool sampledWeights = true)
{
    return WithGrassMotion(code.data(), static_cast<uint32_t>(code.size() * sizeof(uint32_t)), sampledWeights);
}

std::string WithMotionAfterAnchor(const std::string& source, bool sampledWeights)
{
    const std::string anchor = "add r0, r0, c3\n";
    const std::string version = "vs_3_0\n";
    std::string injected = source;
    injected.insert(injected.find(anchor) + anchor.size(), GrassMotionSource(sampledWeights));
    if (sampledWeights)
        injected.insert(injected.find(version) + version.size(), GrassWeightSamplerSource());
    return injected;
}

constexpr float kBladeHeight = 1.2f;
constexpr float kNear = 1.0e-4f;

void AddQuad(std::vector<GrassBladeVertex>& vertices, std::vector<uint32_t>& indices, float x, float low, float high,
             float u, float lowV, float highV)
{
    const uint32_t first = static_cast<uint32_t>(vertices.size());
    vertices.insert(vertices.end(), {{x, 0.0f, low, u, lowV},
                                     {x + 0.1f, 0.0f, low, u + 0.05f, lowV},
                                     {x, 0.0f, high, u, highV},
                                     {x + 0.1f, 0.0f, high, u + 0.05f, highV}});
    indices.insert(indices.end(), {first, first + 1, first + 2, first + 2, first + 1, first + 3});
}

float StillWeight(float above)
{
    const float still = GrassStillBase();
    return std::clamp((above - still) / (1.0f - still), 0.0f, 1.0f);
}

void AddClosedBox(std::vector<GrassBladeVertex>& vertices, std::vector<uint32_t>& indices, float x, float size)
{
    const float corners[8][3] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0},
                                 {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
    const int faces[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {2, 3, 7, 6}, {1, 2, 6, 5}, {3, 0, 4, 7}};
    for (const auto& face : faces)
    {
        const uint32_t first = static_cast<uint32_t>(vertices.size());
        for (int corner = 0; corner < 4; ++corner)
        {
            const float* p = corners[face[corner]];
            vertices.push_back({x + p[0] * size, p[1] * size, p[2] * size, 0.1f + 0.02f * corner, 0.1f});
        }
        indices.insert(indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
    }
}

void AddOpenBasePyramid(std::vector<GrassBladeVertex>& vertices, std::vector<uint32_t>& indices, float x, float size)
{
    const float base[3][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.5f, 0.9f}};
    for (int side = 0; side < 3; ++side)
    {
        const uint32_t first = static_cast<uint32_t>(vertices.size());
        const float* from = base[side];
        const float* to = base[(side + 1) % 3];
        vertices.push_back({x + from[0] * size, from[1] * size, 0.0f, 0.3f, 0.3f});
        vertices.push_back({x + to[0] * size, to[1] * size, 0.0f, 0.32f, 0.3f});
        vertices.push_back({x + 0.5f * size, 0.3f * size, size, 0.31f, 0.32f});
        indices.insert(indices.end(), {first, first + 1, first + 2});
    }
}

void CheckSolidClutterStaysStill()
{
    std::vector<GrassBladeVertex> vertices;
    std::vector<uint32_t> indices;
    AddClosedBox(vertices, indices, 0.0f, kBladeHeight);
    AddOpenBasePyramid(vertices, indices, 6.0f, kBladeHeight);
    const size_t cardFirst = vertices.size();
    AddQuad(vertices, indices, 3.0f, 0.0f, kBladeHeight, 0.60f, 0.95f, 0.60f);
    const uint32_t card = static_cast<uint32_t>(cardFirst);
    indices.insert(indices.end(), {card, card + 2, card + 1, card + 2, card + 3, card + 1});
    const GrassBladeHeights heights = GrassBladeWeights(vertices, indices);
    float boxTop = 0.0f;
    for (size_t i = 0; i < cardFirst; ++i)
        boxTop = std::max(boxTop, heights.weights[i]);
    std::printf("     solid clutter: closed box and open-based stone highest weight %.2f, two-sided card tip %.2f; %u "
                "blades, %u solid\n",
                boxTop, heights.weights[cardFirst + 2], heights.blades, heights.solids);
    Check(boxTop == 0.0f && std::abs(heights.weights[cardFirst + 2] - 1.0f) < kNear && heights.blades == 3 &&
              heights.solids == 2,
          "a solid among the grass clutter, closed like a skull on Scourge ground or open only at its base like a "
          "stone shard at Northshire Abbey, stays still, while a "
          "card drawn from both sides, whose faces close every edge but hold no volume, still sways as grass");

    GrassWeightMap debris = EmptyGrassWeightMap();
    AddBladesToWeightMap(vertices, indices, debris);
    const float cardTipInDebris = GrassWeightTexelAt(GrassWeightTexels(debris), vertices[cardFirst + 2].u,
                                                     vertices[cardFirst + 2].v);
    std::printf("     a texture whose blades include solids: %u of %u solid, card tip weight %.2f\n", debris.solids,
                debris.blades, cardTipInDebris);
    Check(HoldsStillClutter(debris) && cardTipInDebris == 0.0f,
          "a texture whose clutter holds solids, as the bones and skulls of the Dead Scar share one, keeps all of its "
          "clutter still, its open bones as well, while a grass texture without solids sways");
}

void CheckGrassBladeWeights()
{
    std::vector<GrassBladeVertex> vertices;
    std::vector<uint32_t> indices;
    AddQuad(vertices, indices, 0.0f, 0.0f, kBladeHeight, 0.50f, 0.95f, 0.60f);
    AddQuad(vertices, indices, 2.0f, 0.0f, 0.5f * kBladeHeight, 0.20f, 0.90f, 0.80f);
    AddQuad(vertices, indices, 2.0f, 0.5f * kBladeHeight, kBladeHeight, 0.30f, 0.40f, 0.30f);
    AddQuad(vertices, indices, 4.0f, 0.0f, 0.5f * kGrassBladeMinHeight, 0.70f, 0.20f, 0.10f);
    const GrassBladeHeights heights = GrassBladeWeights(vertices, indices);
    std::printf("     blade weights: upright blade base %.2f tip %.2f; blade cut at a texcoord seam: base %.2f, seam "
                "%.2f and %.2f, tip %.2f; flat blade %.2f; %u blades, tallest %.2f yd\n",
                heights.weights[0], heights.weights[2], heights.weights[4], heights.weights[6], heights.weights[8],
                heights.weights[10], heights.weights[14], heights.blades, heights.tallest);
    Check(heights.blades == 3 && std::abs(heights.tallest - kBladeHeight) < kNear && heights.weights[0] == 0.0f &&
              std::abs(heights.weights[2] - 1.0f) < kNear && heights.weights[4] == 0.0f &&
              std::abs(heights.weights[6] - StillWeight(0.5f)) < kNear &&
              std::abs(heights.weights[8] - StillWeight(0.5f)) < kNear &&
              std::abs(heights.weights[10] - 1.0f) < kNear && heights.weights[14] == 0.0f,
          "the grass wind weighs each vertex by its height in its own blade, whatever part of the texture the blade "
          "is drawn from: the base stays still and the tip takes the full wind, a blade cut at a texcoord seam is "
          "joined back at its shared corners, and a blade lying flat does not sway");

    std::vector<uint32_t> drawIndices = {5003, 5001, 5002, 5001, 5007, 5003};
    const GrassVertexRange range = RebasedGrassIndices(drawIndices);
    Check(range.first == 5001 && range.count == 7 &&
              drawIndices == std::vector<uint32_t>({2, 0, 1, 0, 6, 2}),
          "the blade survey reads only the vertices a grass draw's indices reach, from the lowest to the highest, "
          "and counts the indices from the first of them");

    const DWORD dynamicLock = GrassSurveyLockFlags(D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY);
    const DWORD managedLock = GrassSurveyLockFlags(D3DUSAGE_WRITEONLY);
    Check(dynamicLock == (D3DLOCK_READONLY | D3DLOCK_NOOVERWRITE) && managedLock == D3DLOCK_READONLY,
          "the blade survey reads the client's dynamic grass buffers without waiting for the GPU, since it only "
          "reads what the client wrote before the draw, and other buffers read-only");

    GrassWeightMap map = EmptyGrassWeightMap();
    AddBladesToWeightMap(vertices, indices, map);
    const std::vector<float> texels = GrassWeightTexels(map);
    const float tip = GrassWeightTexelAt(texels, vertices[2].u, vertices[2].v);
    const float base = GrassWeightTexelAt(texels, vertices[0].u, vertices[0].v);
    const float wrapped = GrassWeightTexelAt(texels, vertices[2].u + 1.0f, vertices[2].v - 1.0f);
    const float untouched = GrassWeightTexelAt(texels, 0.95f, 0.05f);
    const float stock = std::sqrt(GrassSwayWeightAt(0.05f));
    std::printf("     weight map: tip %.2f, base %.2f, tip through a wrapped texcoord %.2f, a texel no blade uses "
                "%.3f (stock %.3f)\n",
                tip, base, wrapped, untouched, stock);
    Check(std::abs(tip - 1.0f) < kNear && base == 0.0f && wrapped == tip &&
              std::abs(untouched - stock) < 1.0e-2f,
          "the weight map of a grass texture gives each vertex the weight of its height in its blade at its "
          "texcoord, wrapped as the texture wraps, and the stock texcoord weighting where no surveyed blade lies");
}

IDirect3DDevice9* DeviceWithoutGraphics(IDirect3D9* d3d)
{
    D3DPRESENT_PARAMETERS pp = {};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferFormat = D3DFMT_UNKNOWN;
    pp.BackBufferWidth = pp.BackBufferHeight = 16;
    pp.hDeviceWindow = GetDesktopWindow();
    IDirect3DDevice9* dev = nullptr;
    const HRESULT hr = d3d ? d3d->CreateDevice(0, D3DDEVTYPE_NULLREF, pp.hDeviceWindow,
                                               D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &dev)
                           : E_FAIL;
    if (FAILED(hr))
        std::printf("a device without graphics could not be created (0x%08lX)\n", hr);
    return SUCCEEDED(hr) ? dev : nullptr;
}

bool BelongsTo(IDirect3DTexture9* texture, const IDirect3DDevice9* dev)
{
    IDirect3DDevice9* owner = nullptr;
    if (!texture || FAILED(texture->GetDevice(&owner)) || !owner)
        return false;
    owner->Release();
    return owner == dev;
}

IDirect3DTexture9* WeightsForADrawOn(IDirect3DDevice9* dev)
{
    return GrassWeightTextureForDraw(dev, D3DPT_TRIANGLELIST, 0, 0, 1);
}

void CheckGrassWeightsFollowAReplacedDevice()
{
    const HMODULE library = LoadLibraryW(L"d3d9.dll");
    const auto create = reinterpret_cast<IDirect3D9*(WINAPI*)(UINT)>(
        library ? GetProcAddress(library, "Direct3DCreate9") : nullptr);
    IDirect3D9* d3d = create ? create(D3D_SDK_VERSION) : nullptr;
    IDirect3DDevice9* replaced = DeviceWithoutGraphics(d3d);
    IDirect3DDevice9* current = DeviceWithoutGraphics(d3d);
    Check(replaced && current, "two devices for the grass weight check");
    if (replaced && current)
    {
        Check(BelongsTo(WeightsForADrawOn(replaced), replaced), "grass weights are made on the device that draws");
        IDirect3DTexture9* const weights = WeightsForADrawOn(current);
        Check(BelongsTo(weights, current),
              "a new device gets grass weights of its own while the replaced one is still alive");
        ReleaseGrassWeightTextures(replaced);
        Check(BelongsTo(WeightsForADrawOn(current), current) && WeightsForADrawOn(current) == weights,
              "the replaced device's late release leaves the new device's grass weights alone");
    }
    ReleaseGrassWeightTextures(current);
    if (current)
        current->Release();
    if (replaced)
        replaced->Release();
    if (d3d)
        d3d->Release();
}

void CheckGrassWind()
{
    CheckGrassWeightsFollowAReplacedDevice();
    CheckGrassBladeWeights();
    CheckSolidClutterStaysStill();
    Check(MotionOf(MicrosoftAssembled(std::string(kVertexShaderHead) + GrassMotionSource(false))) ==
                  GrassMotionTokens(false) &&
              BodyOf(MicrosoftAssembled("vs_3_0\n    add r0, r0, c3\n")) == GrassAnchorTokens() &&
              !GrassMotionTokens(true).empty() && !GrassMotionTokens(false).empty(),
          "Luxvelum writes the grass motion and its anchor into the same bytecode as Microsoft's shader assembler, so "
          "the grass needs no d3dcompiler_47.dll, whose Wine build disassembles to text it cannot assemble again");

    const std::string grassSource = std::string(kVertexShaderHead) + kGrassBody;
    const std::vector<uint32_t> grass = MicrosoftAssembled(grassSource);
    const std::vector<uint32_t> lit = MicrosoftAssembled(std::string(kVertexShaderHead) +
                                                         "    def c13, 0, 1, 0, 0\n    add r0, r0, c3\n"
                                                         "    mad_sat r0.xyz, c17, r0.x, r1\n    mov o1.xy, v3\n");
    const std::vector<uint32_t> skinned = MicrosoftAssembled(
        "vs_3_0\n    def c0, 3, 1, 0, 0\n    dcl_position v0\n    dcl_texcoord v3\n    mova a0.x, v3.x\n"
        "    dp4 r0.x, c31[a0.x], v0\n    add r0.xyw, -r0.xyzz, c21.xyzz\n");
    const std::vector<uint32_t> bladeless = MicrosoftAssembled(
        "vs_3_0\n    def c13, 0, 1, 0, 0\n    dcl_position v0\n    dcl_texcoord v4\n    dcl_texcoord o1\n"
        "    add r0, r0, c3\n    mov o1, v4\n");
    const std::vector<uint32_t> shaderModel2 = MicrosoftAssembled(
        "vs_2_0\n    def c13, 0, 1, 0, 0\n    dcl_position v0\n    dcl_texcoord v3\n    dp4 r0.x, c4, v0\n"
        "    add r0, r0, c3\n    mov oPos, r0\n    mov oT0.xy, v3\n");
    Check(!shaderModel2.empty() && !IsGrass(shaderModel2) && Swaying(shaderModel2).empty(),
          "a vs_2_0 shader is never taken for grass nor spliced: the motion's one-source sincos is vs_3_0 only");
    Check(IsGrass(grass) && !IsGrass(lit) && !IsGrass(skinned) && !IsGrass(bladeless),
          "a vertex shader is taken for grass by its bytecode, the view-space step the motion follows, the unit "
          "constant c13 and the blade texcoord v3, and never when it reads c14..c21 itself, as the 844-byte M2 "
          "shader of the owner's client does (its length matched one of the module's grass shaders)");

    const std::vector<uint32_t> swaying = Swaying(grass);
    const std::vector<uint32_t> expected = MicrosoftAssembled(WithMotionAfterAnchor(grassSource, true));
    const std::vector<uint32_t> expectedStock = MicrosoftAssembled(WithMotionAfterAnchor(grassSource, false));
    const std::vector<uint32_t> unmoved =
        MicrosoftAssembled("vs_3_0\n    dcl_position v0\n    dcl_position o0\n    mov o0, v0\n");
    std::printf("     grass check shader %zu tokens, with the motion %zu, Microsoft's assembly of the motion inserted "
                "into its text %zu\n",
                grass.size(), swaying.size(), expected.size());
    Check(!swaying.empty() && swaying == expected && Swaying(grass, false) == expectedStock && !unmoved.empty() &&
              Swaying(unmoved).empty(),
          "the grass motion is spliced into the bytecode right after the shader moves the blade into view space, "
          "with the weight map's sampler declared first, token for token what Microsoft's assembler makes of the "
          "motion inserted into the disassembly, and a shader without that step is left alone");

    float on[kGrassConstantCount][4];
    GrassWindConstants(Standing(), {true, true, 1.0f}, on);
    float stronger[kGrassConstantCount][4];
    GrassWindConstants(Standing(), {true, true, 2.0f}, stronger);
    float still[kGrassConstantCount][4];
    GrassWindConstants(Standing(), {false, true, 1.0f}, still);
    float unparted[kGrassConstantCount][4];
    GrassWindConstants(Standing(), {true, false, 1.0f}, unparted);
    GrassWindFrame noFocus = Standing();
    noFocus.focusValid = false;
    float alone[kGrassConstantCount][4];
    GrassWindConstants(noFocus, {true, true, 1.0f}, alone);
    std::printf("     grass wind amplitude %.3f yd, doubled %.3f, off %.3f; parting at the character %.2f, off %.2f, "
                "without a character %.2f\n",
                WindAmplitude(on), WindAmplitude(stronger), WindAmplitude(still), on[kPartingRow][1],
                unparted[kPartingRow][1], alone[kPartingRow][1]);
    Check(WindAmplitude(on) > 0.0f && std::fabs(WindAmplitude(stronger) - 2.0f * WindAmplitude(on)) < 1.0e-6f &&
              WindAmplitude(still) == 0.0f && still[kUnitRow][3] == 0.0f,
          "GrassWindStrength scales the sway and GrassWind=0 stills it, lean included");
    Check(on[kPartingRow][1] > 0.0f && unparted[kPartingRow][1] == 0.0f && alone[kPartingRow][1] == 0.0f &&
              on[kUnitRow][0] == Standing().focus[0] && on[kCameraRow][0] == Standing().camera[0],
          "the grass parts around the unit the camera follows, and not at all with GrassParting=0 or without a "
          "unit to follow");
}
}
