#include "character_last.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

namespace
{
constexpr uintptr_t kM2ModelWorldTranslation = 0xB4 + 0x30;

const ClientCodeGuard kOpaqueListLayout[] = {
    {"opaque list element index read", 0x008239E0, 16,
     {0x8B, 0x55, 0x10, 0x8B, 0x04, 0xBA, 0x8D, 0x1C, 0xBA, 0x8B, 0x55, 0x0C, 0x8B, 0xC8, 0xC1, 0xE1}},
    {"opaque list element stride and type read", 0x008239F0, 16,
     {0x04, 0x03, 0xC8, 0x8D, 0x04, 0x8A, 0x8B, 0x08, 0x83, 0xF9, 0x02, 0x74, 0x15, 0x8B, 0x50, 0x04}},
    {"opaque list left-out model test", 0x00823A00, 12,
     {0xF7, 0x42, 0x10, 0x00, 0x20, 0x00, 0x00, 0x74, 0x09, 0x83, 0xF9, 0x04}},
    {"opaque list element type dispatch", 0x00823A7A, 7, {0xFF, 0x24, 0x85, 0x90, 0x3C, 0x82, 0x00}},
    {"opaque list instanced group advance", 0x00823A9F, 10,
     {0x8B, 0x4E, 0x50, 0x8B, 0x51, 0x1C, 0x8D, 0x7C, 0x17, 0xFF}},
    {"opaque list element types 0 to 3", 0x00823C90, 16,
     {0x81, 0x3A, 0x82, 0x00, 0x8A, 0x3A, 0x82, 0x00, 0x93, 0x3A, 0x82, 0x00, 0xAB, 0x3A, 0x82, 0x00}},
    {"opaque list element types 4 and 5", 0x00823CA0, 8, {0xB4, 0x3A, 0x82, 0x00, 0xCC, 0x3A, 0x82, 0x00}},
    {"opaque pass first list call", 0x00823D19, 11, {0x8D, 0x8D, 0x44, 0xFF, 0xFF, 0xFF, 0xE8, 0x0C, 0xF4, 0xFF, 0xFF}},
    {"opaque pass second list only for pass 0", 0x00823D24, 10,
     {0x85, 0xFF, 0x75, 0x18, 0x8B, 0x4E, 0x48, 0x8B, 0x56, 0x4C}},
    {"opaque pass second list call", 0x00823D35, 11,
     {0x8D, 0x8D, 0x44, 0xFF, 0xFF, 0xFF, 0xE8, 0xF0, 0xF3, 0xFF, 0xFF}},
    {"opaque list draw prologue", 0x00823130, 16,
     {0x55, 0x8B, 0xEC, 0x81, 0xEC, 0xC0, 0x00, 0x00, 0x00, 0x83, 0x7D, 0x14, 0x00, 0x56, 0x8B, 0xF1}},
    {"M2 model parent read", 0x0082E36A, 13,
     {0x8B, 0x46, 0x48, 0x85, 0xC0, 0x74, 0x0E, 0xF6, 0x40, 0x04, 0x01, 0x75, 0x08}},
};

const ClientCodeGuard kOpaqueMaterialLayout[] = {
    {"plain element batch read", 0x008203D8, 6, {0x8B, 0x46, 0x50, 0x8B, 0x50, 0x28}},
    {"plain element material read", 0x008203ED, 13,
     {0x0F, 0xB7, 0x4A, 0x0A, 0x8B, 0x56, 0x48, 0x8B, 0x52, 0x74, 0x8D, 0x0C, 0x8A}},
    {"instanced element batch read", 0x00820B09, 6, {0x8B, 0x46, 0x50, 0x8B, 0x50, 0x28}},
    {"instanced element material read", 0x00820B1E, 13,
     {0x0F, 0xB7, 0x4A, 0x0A, 0x8B, 0x56, 0x48, 0x8B, 0x52, 0x74, 0x8D, 0x0C, 0x8A}},
    {"lit element material read", 0x00820764, 9, {0x8B, 0xCA, 0x0F, 0xB7, 0x51, 0x0A, 0x8B, 0x48, 0x74}},
    {"opaque or alpha key blend mode test", 0x00822733, 6, {0x66, 0x83, 0x78, 0x02, 0x01, 0x77}},
    {"M2 model shared data read", 0x00823A20, 6, {0x8B, 0x50, 0x2C, 0x89, 0x56, 0x68}},
    {"M2 model header read", 0x00823A5A, 9, {0x8B, 0x88, 0x50, 0x01, 0x00, 0x00, 0x89, 0x4E, 0x48}},
};

using ElementMark = bool OpaqueElement::*;

struct ElementUnit
{
    uint32_t first;
    uint32_t end;
    bool apart;
    bool merging;
};

bool Instanced(const OpaqueElement& e)
{
    return e.drawn && e.type == kInstancedElement;
}

bool Merging(const OpaqueElement& e)
{
    return e.drawn && e.type == kMergingElement;
}

CharacterLastRefusal GroupIntoUnits(const OpaqueElement* elements, uint32_t count, ElementMark apart,
                                    std::vector<ElementUnit>& units)
{
    units.clear();
    for (uint32_t i = 0; i < count;)
    {
        const OpaqueElement& e = elements[i];
        const uint32_t size = Instanced(e) ? e.groupSize : 1;
        if (size == 0)
            return CharacterLastRefusal::SplitGroup;
        const uint32_t end = size < count - i ? i + size : count;
        for (uint32_t m = i + 1; m < end; ++m)
            if (elements[m].*apart != e.*apart)
                return CharacterLastRefusal::SplitGroup;
        units.push_back({i, end, e.*apart, Merging(e)});
        i = end;
    }
    return CharacterLastRefusal::None;
}

bool MergingNeighboursMeet(const std::vector<ElementUnit>& units, bool apart)
{
    int previous = -1;
    for (int k = 0; k < static_cast<int>(units.size()); ++k)
    {
        if (units[k].apart != apart)
            continue;
        if (previous >= 0 && previous != k - 1 && units[previous].merging && units[k].merging)
            return true;
        previous = k;
    }
    return false;
}

bool MergingNeighbourAcrossTheSplit(const std::vector<ElementUnit>& units)
{
    for (size_t k = 1; k < units.size(); ++k)
        if (units[k].apart != units[k - 1].apart && units[k].merging && units[k - 1].merging)
            return true;
    return false;
}

float SquaredDistance(const float* a, const float* b)
{
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
}

template <typename T>
T ReadAt(uintptr_t address)
{
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(T));
    return value;
}

bool ReadElement(uintptr_t element, uint32_t& type, uint32_t& groupSize, uintptr_t& model, uint32_t& modelFlags)
{
    __try
    {
        type = ReadAt<uint32_t>(element + kOpaqueElementType);
        groupSize = ReadAt<uint32_t>(element + kOpaqueElementGroupSize);
        model = ReadAt<uintptr_t>(element + kOpaqueElementModel);
        modelFlags = model ? ReadAt<uint32_t>(model + kM2ModelFlags) : 0;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

bool ReadModelRootAndPlace(uintptr_t model, uintptr_t& root, int& hops, float* world)
{
    __try
    {
        root = model;
        hops = 0;
        for (uintptr_t parent = ReadAt<uintptr_t>(root + kM2ModelParent); parent && hops < kParentHops;
             parent = ReadAt<uintptr_t>(root + kM2ModelParent))
        {
            root = parent;
            ++hops;
        }
        for (int axis = 0; axis < 3; ++axis)
            world[axis] = ReadAt<float>(root + kM2ModelWorldTranslation + axis * sizeof(float));
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

CharacterLastRefusal SplitApart(const OpaqueElement* inListOrder, const uint32_t* indices, uint32_t count,
                                ElementMark apart, std::vector<uint32_t>& others, std::vector<uint32_t>& moved)
{
    others.clear();
    moved.clear();
    std::vector<ElementUnit> units;
    const CharacterLastRefusal grouping = GroupIntoUnits(inListOrder, count, apart, units);
    if (grouping != CharacterLastRefusal::None)
        return grouping;
    bool any = false;
    for (const ElementUnit& u : units)
        any = any || u.apart;
    if (!any)
        return CharacterLastRefusal::NoCharacterElements;
    if (MergingNeighbourAcrossTheSplit(units) || MergingNeighboursMeet(units, false) ||
        MergingNeighboursMeet(units, true))
        return CharacterLastRefusal::MergingNeighbour;
    for (const ElementUnit& u : units)
    {
        std::vector<uint32_t>& destination = u.apart ? moved : others;
        destination.insert(destination.end(), indices + u.first, indices + u.end);
    }
    return CharacterLastRefusal::None;
}

bool DrawsACutout(uintptr_t element, uint32_t type, uintptr_t model)
{
    if (type > kLastElementTypeWithABatch || !model)
        return false;
    __try
    {
        const uintptr_t batch = ReadAt<uintptr_t>(element + kOpaqueElementBatch);
        const uintptr_t shared = ReadAt<uintptr_t>(model + kM2ModelShared);
        const uintptr_t header = ReadAt<uintptr_t>(shared + kM2SharedHeader);
        const uintptr_t materials = ReadAt<uintptr_t>(header + kM2HeaderMaterials);
        const uintptr_t material = materials + ReadAt<uint16_t>(batch + kM2BatchMaterialIndex) * kM2MaterialStride;
        return ReadAt<uint16_t>(material + kM2MaterialBlendMode) == kAlphaKeyBlendMode;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

void ShareTheFirstMaterialInGroups(std::vector<OpaqueElement>& elements)
{
    for (size_t i = 0; i < elements.size();)
    {
        const size_t size = Instanced(elements[i]) && elements[i].groupSize ? elements[i].groupSize : 1;
        const size_t end = std::min(elements.size(), i + size);
        for (size_t member = i + 1; member < end; ++member)
            elements[member].cutout = elements[i].cutout;
        i = end;
    }
}
}

CharacterLastRefusal SplitCharacterLast(const OpaqueElement* inListOrder, const uint32_t* indices, uint32_t count,
                                        std::vector<uint32_t>& others, std::vector<uint32_t>& character)
{
    return SplitApart(inListOrder, indices, count, &OpaqueElement::character, others, character);
}

CharacterLastRefusal SplitCutoutsLast(const OpaqueElement* inListOrder, const uint32_t* indices, uint32_t count,
                                      std::vector<uint32_t>& solids, std::vector<uint32_t>& cutouts)
{
    return SplitApart(inListOrder, indices, count, &OpaqueElement::cutout, solids, cutouts);
}

std::vector<OpaqueElement> WithoutTheCharacter(const std::vector<OpaqueElement>& elements)
{
    std::vector<OpaqueElement> others;
    for (const OpaqueElement& element : elements)
        if (!element.character)
            others.push_back(element);
    return others;
}

const char* DescribeCharacterLastRefusal(CharacterLastRefusal refusal)
{
    switch (refusal)
    {
    case CharacterLastRefusal::None:
        return "drawn last";
    case CharacterLastRefusal::NoCharacterElements:
        return "no element of the own character";
    case CharacterLastRefusal::SplitGroup:
        return "an instanced group mixes the character with other models";
    case CharacterLastRefusal::MergingNeighbour:
        return "a merging element would meet another";
    case CharacterLastRefusal::UnreadableElement:
        return "an element could not be read";
    }
    return "unknown";
}

void CharacterModels::BeginFrame(const float* focus, bool focusReadable)
{
    m_focusReadable = focusReadable;
    if (focusReadable)
        std::memcpy(m_focus, focus, sizeof(m_focus));
    m_tested.clear();
}

CharacterModelKind CharacterModels::KindOf(uintptr_t model)
{
    if (!m_focusReadable || !model)
        return CharacterModelKind::Other;
    for (const CharacterModelTest& t : m_tested)
        if (t.model == model)
            return t.kind;
    const CharacterModelKind kind = Classify(model);
    m_tested.push_back({model, kind});
    return kind;
}

unsigned CharacterModels::Count(CharacterModelKind kind) const
{
    unsigned count = 0;
    for (const CharacterModelTest& t : m_tested)
        count += t.kind == kind ? 1u : 0u;
    return count;
}

CharacterModelKind CharacterModels::Classify(uintptr_t model) const
{
    uintptr_t root = 0;
    int hops = 0;
    float world[3] = {};
    if (!ReadModelRootAndPlace(model, root, hops, world))
        return CharacterModelKind::Other;
    if (!(SquaredDistance(world, m_focus) <= kCharacterRootReach * kCharacterRootReach))
        return CharacterModelKind::Other;
    return hops == 0 ? CharacterModelKind::Root : CharacterModelKind::Attached;
}

bool DescribeOpaqueList(const void* elements, const uint32_t* indices, uint32_t count, CharacterModels& models,
                        bool readsMaterials, std::vector<OpaqueElement>& out)
{
    out.resize(count);
    const uintptr_t base = reinterpret_cast<uintptr_t>(elements);
    for (uint32_t i = 0; i < count; ++i)
    {
        uint32_t type = 0;
        uint32_t groupSize = 0;
        uintptr_t model = 0;
        uint32_t modelFlags = 0;
        if (!ReadElement(base + kOpaqueElementStride * indices[i], type, groupSize, model, modelFlags))
            return false;
        const bool drawn = type == kInstancedElement || type == kMergingElement ||
                           (modelFlags & kM2ModelLeftOutOfTheList) == 0;
        const bool cutout =
            readsMaterials && drawn && DrawsACutout(base + kOpaqueElementStride * indices[i], type, model);
        out[i] = {type, groupSize, drawn, models.KindOf(model) != CharacterModelKind::Other, cutout};
    }
    ShareTheFirstMaterialInGroups(out);
    return true;
}

namespace engine
{
bool OpaqueListLayoutMatches(const ClientCodeView& code)
{
    for (const ClientCodeGuard& guard : kOpaqueListLayout)
        if (!ClientGuardMatches(code, guard))
            return false;
    return true;
}

bool OpaqueMaterialLayoutMatches(const ClientCodeView& code)
{
    for (const ClientCodeGuard& guard : kOpaqueMaterialLayout)
        if (!ClientGuardMatches(code, guard))
            return false;
    return true;
}
}
