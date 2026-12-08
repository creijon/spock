// Copyright (c) 2026 Jon Creighton
// SPDX-License-Identifier: MIT

#pragma once

#include <vulkan/vulkan_raii.hpp>

#include "types.h"

#include <map>
#include <string>
#include <vector>

namespace spock
{

	class Profiler
	{
	public:
		Profiler(
			FoundryPtr const &foundry,
            uint32_t framesInFlight,
			uint32_t maxTimestamps);
		~Profiler();

		Profiler(Profiler const &) = delete;
		Profiler &operator=(Profiler const &) = delete;

		void beginFrame(vk::CommandBuffer const &commandBuffer);

		uint32_t startTimer(
			const std::string& name,
			vk::PipelineStageFlagBits stage = vk::PipelineStageFlagBits::eTopOfPipe);

		void stopTimer(
			uint32_t timerIndex,
			vk::PipelineStageFlagBits stage = vk::PipelineStageFlagBits::eBottomOfPipe);

		std::unordered_map<std::string, uint64_t> getTimestamps(vk::QueueFlags queueFlags) const;

	private:
		struct TimerEntry {
			std::string name;
			uint32_t startQuery;
			uint32_t endQuery;
		};

		void resolvePreviousFrame(const std::vector<TimerEntry>& entries);

		vk::raii::QueryPool m_queryPool{ nullptr };
		float m_timestampPeriod = 1.0f;
		uint64_t m_timestampMask = ~0ULL;

		uint32_t m_framesInFlight = 0;
		uint32_t m_queriesPerFrame = 0;
		uint32_t m_currentFrame = 0;
		uint32_t m_nextQueryOffset = 0;

		std::unordered_map<uint32_t, std::vector<TimerEntry>> m_frameTimers;
		std::unordered_map<std::string, double> m_latestResultsMs;
	};

	class TimerGuard
	{
	public:
		TimerGuard(Profiler& profiler,
				   const std::string& name,
				   vk::PipelineStageFlagBits stage = vk::PipelineStageFlagBits::eTopOfPipe)
			: m_profiler(profiler)
			, m_name(name)
			, m_stage(stage)
		{
			m_timerIndex = m_profiler.startTimer(name, m_stage);
		}

		~TimerGuard() {
			m_profiler.stopTimer(m_timerIndex, m_stage);
		}

		TimerGuard(const TimerGuard&) = delete;
		TimerGuard& operator=(const TimerGuard&) = delete;

	private:
		Profiler& m_profiler;
		vk::PipelineStageFlagBits m_stage;
		uint32_t m_timerIndex;
	};

} // namespace spock
