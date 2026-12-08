// Copyright (c) 2026 Jon Creighton
// SPDX-License-Identifier: MIT

#include "gpu_fixture.h"
#include "spock/profiler.h"

#include <catch2/catch_test_macros.hpp>

#include <stdexcept>
#include <string>
#include <type_traits>

// Apps hold one profiler per queue, so they must fit in a container.
static_assert(std::is_move_constructible_v<spock::Profiler>);
static_assert(!std::is_copy_constructible_v<spock::Profiler>);

namespace
{
    constexpr uint32_t FRAMES_IN_FLIGHT{2};

    void submitAndWait(spock::Foundry const &foundry, vk::raii::CommandBuffer const &commandBuffer)
    {
        foundry.graphicsQueue().submit(vk::SubmitInfo({}, {}, *commandBuffer));
        foundry.waitIdle();
    }

    // Records a frame in the given slot, with one timer unless timerName is empty, and waits for it.
    void runFrame(
        spock::Foundry const &foundry,
        spock::Profiler &profiler,
        vk::raii::CommandBuffer const &commandBuffer,
        uint32_t frameIndex,
        std::string const &timerName)
    {
        commandBuffer.begin({});
        profiler.beginFrame(commandBuffer, frameIndex);
        if (!timerName.empty())
        {
            spock::TimerGuard timer(profiler, commandBuffer, timerName);
        }
        commandBuffer.end();
        submitAndWait(foundry, commandBuffer);
    }
}

TEST_CASE("Profiler reads a slot's timers when that slot comes round again", "[gpu][profiler]")
{
    auto fixture = spock_test::createGpuFixture();
    if (!fixture) SKIP("No usable headless Vulkan device");
    auto const &foundry = *fixture->foundry;
    spock::Profiler profiler(fixture->foundry, foundry.queueFamilies().graphics, FRAMES_IN_FLIGHT, 4);
    if (!profiler.enabled()) SKIP("The graphics queue has no timestamps");
    auto commandBuffer = spock::createCommandBuffer(foundry.device(), foundry.commandPool());

    runFrame(foundry, profiler, commandBuffer, 0, "first");
    CHECK(profiler.getTimestamps({}).empty());

    // Slot 1 has not recorded anything yet, so slot 0's timers must not show up here.
    runFrame(foundry, profiler, commandBuffer, 1, "second");
    CHECK(profiler.getTimestamps({}).empty());

    runFrame(foundry, profiler, commandBuffer, 0, "");
    auto const results = profiler.getTimestamps({});
    REQUIRE(results.size() == 1);
    REQUIRE(results.count("first") == 1);
    CHECK(results.at("first") >= 0.0);
}

TEST_CASE("Profiler skips timers beyond its capacity", "[gpu][profiler]")
{
    auto fixture = spock_test::createGpuFixture();
    if (!fixture) SKIP("No usable headless Vulkan device");
    auto const &foundry = *fixture->foundry;
    spock::Profiler profiler(fixture->foundry, foundry.queueFamilies().graphics, FRAMES_IN_FLIGHT, 1);
    if (!profiler.enabled()) SKIP("The graphics queue has no timestamps");
    auto commandBuffer = spock::createCommandBuffer(foundry.device(), foundry.commandPool());

    commandBuffer.begin({});
    profiler.beginFrame(commandBuffer, 0);
    uint32_t const kept = profiler.startTimer(commandBuffer, "kept");
    uint32_t const skipped = profiler.startTimer(commandBuffer, "skipped");
    CHECK(kept != spock::Profiler::NO_TIMER);
    CHECK(skipped == spock::Profiler::NO_TIMER);
    CHECK_NOTHROW(profiler.stopTimer(commandBuffer, skipped));
    profiler.stopTimer(commandBuffer, kept);
    commandBuffer.end();
    submitAndWait(foundry, commandBuffer);

    runFrame(foundry, profiler, commandBuffer, 0, "");
    auto const results = profiler.getTimestamps({});
    CHECK(results.size() == 1);
    CHECK(results.count("kept") == 1);
}

TEST_CASE("Profiler rejects a frame index outside its frames in flight", "[gpu][profiler]")
{
    auto fixture = spock_test::createGpuFixture();
    if (!fixture) SKIP("No usable headless Vulkan device");
    auto const &foundry = *fixture->foundry;
    spock::Profiler profiler(fixture->foundry, foundry.queueFamilies().graphics, FRAMES_IN_FLIGHT, 4);
    auto commandBuffer = spock::createCommandBuffer(foundry.device(), foundry.commandPool());

    commandBuffer.begin({});
    CHECK_THROWS_AS(profiler.beginFrame(commandBuffer, FRAMES_IN_FLIGHT), std::out_of_range);
    commandBuffer.end();
}
