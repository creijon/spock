// Copyright (c) 2026 Jon Creighton
// SPDX-License-Identifier: MIT

#include "spock/profiler.h"

#include "spock/foundry.h"
#include "spock/utils.h"

#include <stdexcept>
#include <string>

namespace spock
{
    Profiler::Profiler(
        FoundryPtr const &foundry,
        uint32_t queueFamilyIndex,
        uint32_t framesInFlight,
        uint32_t maxTimestamps)
        : m_framesInFlight(framesInFlight)
        , m_queriesPerFrame(maxTimestamps * 2)
    {
        auto deviceProps = foundry->physicalDevice().getProperties();
        m_timestampPeriod = deviceProps.limits.timestampPeriod;

        auto queueProps = foundry->physicalDevice().getQueueFamilyProperties();
        uint32_t validBits = queueProps.at(queueFamilyIndex).timestampValidBits;
        if (validBits == 0) {
            writeLog("Profiler: queue family " + std::to_string(queueFamilyIndex) + " has no timestamps, timers are disabled\n");
            return;
        }
        m_timestampMask = (validBits == 64) ? ~0ULL : ((1ULL << validBits) - 1);

        vk::QueryPoolCreateInfo queryPoolInfo{
            vk::QueryPoolCreateFlags(),
            vk::QueryType::eTimestamp,
            m_framesInFlight * m_queriesPerFrame
        };
        m_queryPool = vk::raii::QueryPool(foundry->device(), queryPoolInfo);
    }

    void Profiler::beginFrame(vk::raii::CommandBuffer const &commandBuffer, uint32_t frameIndex)
    {
        if (frameIndex >= m_framesInFlight) {
            throw std::out_of_range("Profiler::beginFrame: frame index " + std::to_string(frameIndex) + " is out of range");
        }
        if (!enabled()) {
            return;
        }

        m_currentFrame = frameIndex;
        auto& frameData = m_frameTimers[m_currentFrame];

        resolvePreviousFrame(frameData);
        frameData.clear();
        m_nextQueryOffset = 0;

        uint32_t baseQuery = m_currentFrame * m_queriesPerFrame;
        commandBuffer.resetQueryPool(*m_queryPool, baseQuery, m_queriesPerFrame);
    }

    uint32_t Profiler::startTimer(
        vk::raii::CommandBuffer const& commandBuffer,
        const std::string& name,
        vk::PipelineStageFlagBits stage)
    {
        if (!enabled()) {
            return NO_TIMER;
        }
        if (m_nextQueryOffset + 2 > m_queriesPerFrame) {
            if (!m_overflowLogged) {
                writeLog("Profiler: more than " + std::to_string(m_queriesPerFrame / 2) + " timers in a frame, the rest are skipped\n");
                m_overflowLogged = true;
            }
            return NO_TIMER;
        }

        uint32_t baseQuery = m_currentFrame * m_queriesPerFrame;
        uint32_t startIdx = baseQuery + m_nextQueryOffset;
        uint32_t endIdx = startIdx + 1;
        m_nextQueryOffset += 2;

        commandBuffer.writeTimestamp(stage, *m_queryPool, startIdx);
        m_frameTimers[m_currentFrame].push_back({ name, startIdx, endIdx });

        return startIdx;
    }

    void Profiler::stopTimer(
        vk::raii::CommandBuffer const& commandBuffer,
        uint32_t startIdx,
        vk::PipelineStageFlagBits stage)
    {
        if (startIdx == NO_TIMER) {
            return;
        }
        commandBuffer.writeTimestamp(stage, *m_queryPool, startIdx + 1);
    }

    std::unordered_map<std::string, double> Profiler::getTimestamps(vk::QueueFlags queueFlags) const
    {
        return m_latestResultsMs;
    }

    void Profiler::resolvePreviousFrame(const std::vector<TimerEntry>& entries)
    {
        if (entries.empty()) {
            return;
        }
        
        uint32_t baseQuery = m_currentFrame * m_queriesPerFrame;
        uint32_t queryCount = static_cast<uint32_t>(entries.size() * 2);

        auto [result, rawTimestamps] = m_queryPool.getResults<uint64_t>(
            baseQuery,
            queryCount,
            queryCount * sizeof(uint64_t),
            sizeof(uint64_t),
            vk::QueryResultFlagBits::e64 // Non-blocking: the frame's timeline wait has already completed this slot
        );

        // Keep the last results until a complete frame is available.
        if (result != vk::Result::eSuccess) {
            return;
        }

        m_latestResultsMs.clear();
        for (size_t i = 0; i < entries.size(); ++i) {
            uint64_t start = rawTimestamps[i * 2] & m_timestampMask;
            uint64_t end = rawTimestamps[i * 2 + 1] & m_timestampMask;

            // Subtraction handles wrap-around cleanly when masked properly
            uint64_t deltaTicks = (end - start) & m_timestampMask;
            double ms = (static_cast<double>(deltaTicks) * m_timestampPeriod) / 1e6;

            m_latestResultsMs[entries[i].name] = ms;
        }
    }
}
