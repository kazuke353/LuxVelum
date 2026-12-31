#pragma once

namespace draw_order_survey_checks
{
constexpr uintptr_t kTree = 0x1000;
constexpr uintptr_t kOtherTree = 0x2000;
constexpr uintptr_t kCharacter = 0x3000;
constexpr uintptr_t kStaff = 0x4000;
constexpr uintptr_t kNeighbour = 0x5000;
constexpr float kCharacterDistanceSquared = 36.0f;

SurveyedBatch Batch(uintptr_t model, DrawnModelKind kind, float distanceSquared, DrawStage stage)
{
    return {model, kind, distanceSquared, stage};
}

void CheckTheOwnCharacterIsFoundInTheDrawOrder()
{
    const DrawnModelKind own = DrawnModelKind::OwnCharacter;
    const DrawnModelKind attached = DrawnModelKind::AttachedToTheCharacter;
    const DrawnModelKind other = DrawnModelKind::Other;
    const SurveyedBatch batches[] = {
        Batch(kTree, other, 900.0f, DrawStage::OpaqueModels),
        Batch(kStaff, attached, kCharacterDistanceSquared, DrawStage::OpaqueModels),
        Batch(kCharacter, own, kCharacterDistanceSquared, DrawStage::OpaqueModels),
        Batch(kCharacter, own, kCharacterDistanceSquared, DrawStage::OpaqueModels),
        Batch(kOtherTree, other, 3600.0f, DrawStage::OpaqueModels),
        Batch(kTree, other, 900.0f, DrawStage::OpaqueModels),
        Batch(kNeighbour, other, 40.0f, DrawStage::OpaqueModels),
        Batch(kTree, other, 900.0f, DrawStage::AfterTheLiquid),
    };
    const int count = static_cast<int>(sizeof(batches) / sizeof(batches[0]));
    const DrawOrderSummary summary = SummariseDrawOrder(batches, count);
    const DrawOrderStage& opaque = summary.stages[static_cast<int>(DrawStage::OpaqueModels)];
    const DrawOrderStage& after = summary.stages[static_cast<int>(DrawStage::AfterTheLiquid)];
    char runs[256];
    DescribeDrawOrderRuns(batches, count, DrawStage::OpaqueModels, runs, sizeof(runs));
    std::printf("     draw order: opaque %u batches, %u of the character, %u other before, %u other after from %u "
                "models; runs %s\n",
                opaque.batches, opaque.characterBatches, opaque.otherBatchesBeforeTheCharacter,
                opaque.otherBatchesAfterTheCharacter, opaque.otherModelsAfterTheCharacter, runs);
    Check(summary.characterFound && opaque.batches == 7 && opaque.characterBatches == 3 &&
              opaque.otherBatchesBeforeTheCharacter == 1 && opaque.otherBatchesAfterTheCharacter == 3 &&
              opaque.otherModelsAfterTheCharacter == 3 && after.batches == 1 && after.characterBatches == 0,
          "the draw order survey counts the own character's and its attachments' batches and the other batches and "
          "models drawn after them in each pass");
    Check(std::strncmp(runs, "other 1 (30-30 yd), attached 1 (6-6 yd), own 2 (6-6 yd), other 3", 64) == 0,
          "the draw order survey describes the opaque pass as runs of the own character and the other models");
}

OpaqueElement Element(uint32_t type, bool character, uint32_t groupSize = 1)
{
    return {type, groupSize, true, character};
}

void CheckTheOwnCharacterIsMovedToTheEndOfTheOpaqueList()
{
    const OpaqueElement list[] = {Element(0, false), Element(1, true), Element(3, true), Element(0, false),
                                  Element(2, false, 2), Element(2, false), Element(5, true)};
    const uint32_t indices[] = {10, 11, 12, 13, 14, 15, 16};
    std::vector<uint32_t> others;
    std::vector<uint32_t> character;
    const CharacterLastRefusal moved = SplitCharacterLast(list, indices, 7, others, character);
    const std::vector<uint32_t> expectedOthers = {10, 13, 14, 15};
    const std::vector<uint32_t> expectedCharacter = {11, 12, 16};
    Check(moved == CharacterLastRefusal::None && others == expectedOthers && character == expectedCharacter,
          "the opaque list keeps the other elements in their order and moves the own character's after them");

    const OpaqueElement mixedGroup[] = {Element(0, false), Element(2, true, 2), Element(2, false)};
    const CharacterLastRefusal split = SplitCharacterLast(mixedGroup, indices, 3, others, character);
    const OpaqueElement merging[] = {Element(4, false), Element(1, true), Element(4, false)};
    const CharacterLastRefusal meeting = SplitCharacterLast(merging, indices, 3, others, character);
    const OpaqueElement mergingCharacter[] = {Element(4, false), Element(4, true), Element(0, false)};
    const CharacterLastRefusal beside = SplitCharacterLast(mergingCharacter, indices, 3, others, character);
    const OpaqueElement none[] = {Element(0, false), Element(4, false)};
    const CharacterLastRefusal absent = SplitCharacterLast(none, indices, 2, others, character);
    Check(split == CharacterLastRefusal::SplitGroup && meeting == CharacterLastRefusal::MergingNeighbour &&
              beside == CharacterLastRefusal::MergingNeighbour && absent == CharacterLastRefusal::NoCharacterElements,
          "the opaque list stays as the client built it when an instanced group mixes the character with other "
          "models, when merging elements would meet or touch the character's, and when the character is absent");
}

OpaqueElement CutoutElement(uint32_t type, bool character, uint32_t groupSize = 1)
{
    OpaqueElement element = Element(type, character, groupSize);
    element.cutout = true;
    return element;
}

void CheckPlantsAreMovedBehindTheGround()
{
    const std::vector<OpaqueElement> list = {Element(0, false),       CutoutElement(1, true), CutoutElement(0, false),
                                             CutoutElement(2, false, 2), CutoutElement(2, false), Element(1, true),
                                             Element(4, false)};
    const uint32_t indices[] = {20, 21, 22, 23, 24, 25, 26};
    std::vector<uint32_t> others;
    std::vector<uint32_t> character;
    std::vector<uint32_t> solids;
    std::vector<uint32_t> cutouts;
    const CharacterLastRefusal moved = SplitCharacterLast(list.data(), indices, 7, others, character);
    const std::vector<OpaqueElement> remaining = WithoutTheCharacter(list);
    const CharacterLastRefusal apart = SplitCutoutsLast(remaining.data(), others.data(),
                                                        static_cast<uint32_t>(others.size()), solids, cutouts);
    const std::vector<uint32_t> expectedSolids = {20, 26};
    const std::vector<uint32_t> expectedCutouts = {22, 23, 24};
    const std::vector<uint32_t> expectedCharacter = {21, 25};
    Check(moved == CharacterLastRefusal::None && apart == CharacterLastRefusal::None &&
              remaining.size() == others.size() && solids == expectedSolids && cutouts == expectedCutouts &&
              character == expectedCharacter,
          "the opaque list is drawn as solid models, then cut-out ones such as plants, then the own character with its "
          "own cut-outs, each in the client's order");

    const OpaqueElement merging[] = {Element(4, false), CutoutElement(0, false), Element(4, false)};
    const CharacterLastRefusal meeting = SplitCutoutsLast(merging, indices, 3, solids, cutouts);
    const OpaqueElement bare[] = {Element(0, false), Element(1, false)};
    const CharacterLastRefusal none = SplitCutoutsLast(bare, indices, 2, solids, cutouts);
    Check(meeting == CharacterLastRefusal::MergingNeighbour && none == CharacterLastRefusal::NoCharacterElements,
          "cut-out models stay in place when merging elements would meet without them, and a list without any stays "
          "whole");
}
}
