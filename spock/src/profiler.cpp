// Copyright (c) 2026 Jon Creighton
// SPDX-License-Identifier: MIT

#include "spock/profiler.h"

#include "spock/foundry.h"

namespace spock
{
	Profiler::Profiler(
		FoundryPtr const &foundry,
		uint32_t framesInFlight,
		uint32_t maxTimestamps)
	{
		vk::QueryPoolCreateInfo queryPoolInfo{
			vk::QueryType::eTimestamp,
			framesInFlight * maxTimestamps
		};
		m_queryPool = vk::raii::QueryPool(foundry->device(), queryPoolInfo);
	}

	void Profiler::beginFrame(vk::CommandBuffer const &commandBuffer)
	{
		
	}

	uint32_t Profiler::startTimer(
		const std::string& name,
		vk::PipelineStageFlagBits stage = vk::PipelineStageFlagBits::eTopOfPipe)
	{
		
	}

	void Profiler::stopTimer(
		uint32_t timerIndex,
		vk::PipelineStageFlagBits stage = vk::PipelineStageFlagBits::eBottomOfPipe)
		{

		}

	std::vector<uint64_t> Profiler::getTimestamps(vk::QueueFlags queueFlags) const
	{
		
	}
}
