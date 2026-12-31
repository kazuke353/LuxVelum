#pragma once

#include "client_code.h"

#include <cstdint>
#include <vector>

constexpr uintptr_t kOpaqueListDraw = 0x00823130;
constexpr uintptr_t kOpaqueFirstListSite = 0x00823D1F;
constexpr uintptr_t kOpaqueSecondListSite = 0x00823D3B;
constexpr uintptr_t kOpaqueElementStride = 0x44;
constexpr uintptr_t kOpaqueElementType = 0x00;
constexpr uintptr_t kOpaqueElementModel = 0x04;
constexpr uintptr_t kOpaqueElementGroupSize = 0x1C;
constexpr uintptr_t kOpaqueElementBatch = 0x28;
constexpr uint32_t kLastElementTypeWithABatch = 2;
constexpr uintptr_t kM2BatchMaterialIndex = 0x0A;
constexpr uintptr_t kM2ModelShared = 0x2C;
constexpr uintptr_t kM2SharedHeader = 0x150;
constexpr uintptr_t kM2HeaderMaterials = 0x74;
constexpr uintptr_t kM2MaterialStride = 4;
constexpr uintptr_t kM2MaterialBlendMode = 2;
constexpr uint16_t kAlphaKeyBlendMode = 1;
constexpr uintptr_t kM2ModelFlags = 0x10;
constexpr uint32_t kM2ModelLeftOutOfTheList = 0x2000;
constexpr uintptr_t kM2ModelParent = 0x48;
constexpr uint32_t kInstancedElement = 2;
constexpr uint32_t kMergingElement = 4;
constexpr int kParentHops = 4;
constexpr float kCharacterRootReach = 0.5f;

enum class CharacterLastRefusal : uint8_t
{
    None,
    NoCharacterElements,
    SplitGroup,
    MergingNeighbour,
    UnreadableElement,
};

constexpr int kCharacterLastRefusals = 5;

struct OpaqueElement
{
    uint32_t type;
    uint32_t groupSize;
    bool drawn;
    bool character;
    bool cutout = false;
};

CharacterLastRefusal SplitCharacterLast(const OpaqueElement* inListOrder, const uint32_t* indices, uint32_t count,
                                        std::vector<uint32_t>& others, std::vector<uint32_t>& character);
CharacterLastRefusal SplitCutoutsLast(const OpaqueElement* inListOrder, const uint32_t* indices, uint32_t count,
                                      std::vector<uint32_t>& solids, std::vector<uint32_t>& cutouts);
std::vector<OpaqueElement> WithoutTheCharacter(const std::vector<OpaqueElement>& elements);
const char* DescribeCharacterLastRefusal(CharacterLastRefusal refusal);

enum class CharacterModelKind : uint8_t
{
    Other,
    Root,
    Attached,
};

struct CharacterModelTest
{
    uintptr_t model;
    CharacterModelKind kind;
};

class CharacterModels
{
public:
    void BeginFrame(const float* focus, bool focusReadable);
    CharacterModelKind KindOf(uintptr_t model);
    bool FocusReadable() const { return m_focusReadable; }
    unsigned Count(CharacterModelKind kind) const;

private:
    CharacterModelKind Classify(uintptr_t model) const;

    float m_focus[3] = {};
    bool m_focusReadable = false;
    std::vector<CharacterModelTest> m_tested;
};

bool DescribeOpaqueList(const void* elements, const uint32_t* indices, uint32_t count, CharacterModels& models,
                        bool readsMaterials, std::vector<OpaqueElement>& out);

namespace engine
{
bool OpaqueListLayoutMatches(const ClientCodeView& code);
bool OpaqueMaterialLayoutMatches(const ClientCodeView& code);
}
