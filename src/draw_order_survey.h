#pragma once

#include <cstddef>
#include <cstdint>

enum class DrawStage : uint8_t
{
    OpaqueModels,
    OpaqueModelsAfterTheSplit,
    BeforeTheLiquid,
    AfterTheLiquid,
};

constexpr int kDrawStages = 4;

enum class DrawnModelKind : uint8_t
{
    OwnCharacter,
    AttachedToTheCharacter,
    Other,
};

constexpr int kSurveyedBatchesPerFrame = 4096;
constexpr unsigned long kFirstDrawOrderSurveyMs = 10000;
constexpr unsigned long kDrawOrderSurveyIntervalMs = 15000;
constexpr int kDrawOrderSurveysPerSession = 12;
constexpr int kDescribedRunsPerStage = 16;

struct SurveyedBatch
{
    uintptr_t model;
    DrawnModelKind kind;
    float cameraDistanceSquared;
    DrawStage stage;
};

struct DrawOrderStage
{
    unsigned batches;
    unsigned characterBatches;
    unsigned otherBatchesBeforeTheCharacter;
    unsigned otherBatchesAfterTheCharacter;
    unsigned otherModelsAfterTheCharacter;
};

struct DrawOrderSummary
{
    bool characterFound;
    DrawOrderStage stages[kDrawStages];
};

DrawOrderSummary SummariseDrawOrder(const SurveyedBatch* batches, int count);
void DescribeDrawOrderRuns(const SurveyedBatch* batches, int count, DrawStage stage, char* text, size_t size);

class DrawOrderSurvey
{
public:
    void BeginFrame(unsigned long nowMs, bool hooksReady);
    bool Surveying() const { return m_surveying; }
    void EnterStage(DrawStage stage) { m_stage = stage; }
    void Record(uintptr_t model, DrawnModelKind kind, float cameraDistanceSquared);
    void FinishFrame(bool focusReadable);

private:
    bool m_surveying = false;
    bool m_started = false;
    unsigned long m_startMs = 0;
    unsigned long m_lastSurveyMs = 0;
    int m_surveys = 0;
    int m_count = 0;
    unsigned m_dropped = 0;
    DrawStage m_stage = DrawStage::OpaqueModels;
    SurveyedBatch m_batches[kSurveyedBatchesPerFrame] = {};
};
