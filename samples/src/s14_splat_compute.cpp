// Copyright (c) 2026 Jon Creighton
// SPDX-License-Identifier: MIT

// This sample implements a 3D Gaussian Splatting renderer, extending s09 to sort the splats with compute shaders on the compute queue.
// Some code in it was derived from:
// Feldman, Benjamin. (May 2026). “3D Gaussian Splatting in a Weekend”. bfeldman.me.
// https://bfeldman.me/3dgs-weekend/
// Uses the Vulkan radix sort compute shaders from the VkRadixSort project:
// https://github.com/MircoWerner/VkRadixSort

#include "splat_loader.h"

#include "spock/app.h"
#include "spock/assets.h"
#include "spock/camera.h"
#include "spock/creators.h"
#include "spock/file_watcher.h"
#include "spock/helpers.h"
#include "spock/math.h"
#include "spock/profiler.h"
#include "spock/renderer.h"
#include "spock/shaders.h"
#include "spock/utils.h"
#include "spock/wrappers.h"

#include <vulkan/vulkan_raii.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <exception>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using QuadVertex = glm::vec2;

static constexpr QuadVertex quadCorners[]
{
    {-1.0f, -1.0f},
    {1.0f, -1.0f},
    {-1.0f, 1.0f},
    {1.0f, 1.0f},
};
static constexpr uint32_t QUAD_VERTEX_COUNT = std::size(quadCorners);

// The radix sort values must match the VkRadixSort shaders, as in s12.
static constexpr uint32_t WORKGROUP_SIZE = 256;   // also local_size_x in splat_depth.comp
static constexpr uint32_t RADIX_SORT_BINS = 256;
static constexpr uint32_t BLOCKS_PER_WORKGROUP = 32;
static constexpr uint32_t SHIFT_COUNT = 4;         // four 8-bit passes sort a 32-bit key
static constexpr uint32_t REQUIRED_SUBGROUP_SIZE = 32;
static_assert(SHIFT_COUNT % 2 == 0, "The sorted keys and values must end up back in buffer A");

static constexpr std::chrono::nanoseconds COMPUTE_TIMEOUT{std::chrono::seconds(5)};

struct SortPushConstants
{
    uint32_t numElements;
    uint32_t shift;
    uint32_t numWorkgroups;
    uint32_t numBlocksPerWorkgroup;
};

// Matches the push constants in splat_depth.comp.
struct DepthPushConstants
{
    glm::mat4 view;
    uint32_t splatCount;
};

static uint32_t ceilDiv(uint32_t numerator, uint32_t denominator)
{
    return (numerator + denominator - 1) / denominator;
}

// Padded to match the std140 layout of the FrameConstants uniform block in splat.vert
struct FrameConstants
{
    glm::mat4 view;
    glm::mat4 proj;
    glm::vec4 cameraPos;
    glm::vec4 viewport;
};

static const std::string SHADER_PATH = "shaders/";
static const std::string VERTEX_SHADER = "splat.vert";
static const std::string FRAGMENT_SHADER = "splat.frag";
static const std::string DEPTH_SHADER = "splat_depth.comp";

static const std::string SORT_SHADER_PATH = "shaders/VkRadixSort/";
static const std::string HISTOGRAM_SHADER = "multi_radixsort_histograms.comp";
static const std::string RADIXSORT_SHADER = "multi_radixsort.comp";

static const std::array<std::string, 5> SPLAT_FILES = {
    "amphimallon",
    "pachnoda",
    "tomatoes",
    "tetrarthria",
    "vegetables"
};

static const std::string SPLAT_PATH = "splats/";

static const std::string COMPUTE_TIMER = "compute";
static const std::string GRAPHICS_TIMER = "graphics";

// Each frame in flight has its own sort buffers, so the sort for one frame can overlap the drawing of another.
class SplatFrameState : public spock::FrameState
{
public:
    explicit SplatFrameState(spock::FoundryPtr const &foundry)
        : spock::FrameState(foundry)
        , computeCommandBuffer(spock::createCommandBuffer(foundry->device(), foundry->computeCommandPool()))
        , computeTimeline(foundry->device().createSemaphore(
            vk::StructureChain<vk::SemaphoreCreateInfo, vk::SemaphoreTypeCreateInfo>{
                {}, { vk::SemaphoreType::eTimeline, 0 } }.get()))
    {
    }

    void createResources(
        spock::FoundryPtr const &foundry,
        vk::raii::DescriptorPool const &descriptorPool,
        vk::raii::DescriptorSetLayout const &descriptorSetLayout,
        vk::raii::DescriptorSetLayout const &depthSetLayout,
        vk::raii::DescriptorSetLayout const &histogramSetLayout,
        vk::raii::DescriptorSetLayout const &sortSetLayout,
        spock::BufferWrapper const &splatStorage,
        uint32_t splatCount,
        uint32_t numWorkgroups,
        std::vector<uint32_t> const &sharedQueueFamilies)
    {
        // The renderer creates frames on the first render after construction, resize or a scene load.
        if (descriptorSet != nullptr) return;

        uniforms = spock::BufferWrapper(foundry, sizeof(FrameConstants), vk::BufferUsageFlagBits::eUniformBuffer);

        const vk::DeviceSize elementsBytes = vk::DeviceSize(splatCount) * sizeof(uint32_t);
        const vk::DeviceSize histogramBytes = vk::DeviceSize(numWorkgroups) * RADIX_SORT_BINS * sizeof(uint32_t);

        // splat.vert reads the sorted keys and values as instance attributes.
        vk::BufferUsageFlags elementsUsage =
            vk::BufferUsageFlagBits::eStorageBuffer |
            vk::BufferUsageFlagBits::eVertexBuffer;

        // Ping-pong buffers: each radix sort pass reads one and writes the other.
        // The sort ends in A, which the graphics queue reads, so only A is shared with it.
        keysA = spock::BufferWrapper(
            foundry,
            elementsBytes,
            elementsUsage,
            vk::MemoryPropertyFlagBits::eDeviceLocal,
            sharedQueueFamilies);
        keysB = spock::BufferWrapper(
            foundry,
            elementsBytes,
            elementsUsage,
            vk::MemoryPropertyFlagBits::eDeviceLocal);
        valuesA = spock::BufferWrapper(
            foundry,
            elementsBytes,
            elementsUsage,
            vk::MemoryPropertyFlagBits::eDeviceLocal,
            sharedQueueFamilies);
        valuesB = spock::BufferWrapper(
            foundry,
            elementsBytes,
            elementsUsage,
            vk::MemoryPropertyFlagBits::eDeviceLocal);

        // Fully overwritten by the histogram shader every pass, so it never needs clearing.
        histograms = spock::BufferWrapper(
            foundry,
            histogramBytes,
            vk::BufferUsageFlagBits::eStorageBuffer,
            vk::MemoryPropertyFlagBits::eDeviceLocal);

        vk::raii::Device const &device = foundry->device();
        auto allocateSet = [&](vk::raii::DescriptorSetLayout const &layout)
        {
            return std::move(vk::raii::DescriptorSets(device, {descriptorPool, *layout}).front());
        };
        descriptorSet = allocateSet(descriptorSetLayout);
        depthSet = allocateSet(depthSetLayout);
        histogramSetForA = allocateSet(histogramSetLayout);
        histogramSetForB = allocateSet(histogramSetLayout);
        sortSetAtoB = allocateSet(sortSetLayout);
        sortSetBtoA = allocateSet(sortSetLayout);

        spock::updateDescriptorSets(device, descriptorSet, {uniforms, splatStorage}, {});
        spock::updateDescriptorSets(device, depthSet, {splatStorage, keysA, valuesA}, {});
        spock::updateDescriptorSets(device, histogramSetForA, {keysA, histograms}, {});
        spock::updateDescriptorSets(device, histogramSetForB, {keysB, histograms}, {});
        spock::updateDescriptorSets(device, sortSetAtoB, {keysA, keysB, valuesA, valuesB, histograms}, {});
        spock::updateDescriptorSets(device, sortSetBtoA, {keysB, keysA, valuesB, valuesA, histograms}, {});
    }

    void update(FrameConstants const &constants)
    {
        memcpy(uniforms.map(), &constants, sizeof(constants));
    }

    spock::BufferWrapper uniforms;
    vk::raii::DescriptorSet descriptorSet{nullptr};

    // Sorting buffers
    spock::BufferWrapper keysA;
    spock::BufferWrapper valuesA;
    spock::BufferWrapper keysB;
    spock::BufferWrapper valuesB;
    spock::BufferWrapper histograms;

    vk::raii::DescriptorSet depthSet{nullptr};
    vk::raii::DescriptorSet histogramSetForA{nullptr};
    vk::raii::DescriptorSet histogramSetForB{nullptr};
    vk::raii::DescriptorSet sortSetAtoB{nullptr};
    vk::raii::DescriptorSet sortSetBtoA{nullptr};

    vk::raii::CommandBuffer computeCommandBuffer{nullptr};
    // Signalled with computeTimelineValue when the frame's sort completes.
    vk::raii::Semaphore const computeTimeline{nullptr};
    uint64_t computeTimelineValue{0};
    uint32_t graphicsTimer{spock::Profiler::NO_TIMER};
};

class SplatComputeRenderer : public spock::Renderer
{
public:
    SplatComputeRenderer(
        spock::FoundryPtr const &foundry,
        vk::Format colorFormat,
        uint32_t framesInFlight)
        : spock::Renderer(
            foundry,
            colorFormat,
            framesInFlight,
            {0.05f, 0.08f, 0.15f, 1.0f},
            {1.0f, 0},
            false)
        , m_computeProfiler(foundry, foundry->queueFamilies().compute, framesInFlight, 1)
        , m_graphicsProfiler(foundry, foundry->queueFamilies().graphics, framesInFlight, 1)
    {
        m_createFrameFunc = [](spock::FoundryPtr const& foundry)
        {
            return std::make_unique<SplatFrameState>(foundry);
        };
    }

    // The latest GPU times of the sort and render pass in milliseconds, or 0 before they have a result.
    double computeTime() const { return latestTime(m_computeProfiler, COMPUTE_TIMER); }
    double graphicsTime() const { return latestTime(m_graphicsProfiler, GRAPHICS_TIMER); }

    void update(SplatScene const &scene, spock::OrbitCamera const &camera, vk::Extent2D const &viewExtents)
    {
        // App::update runs before frame acquisition, so only prepare host data here.
        m_frameConstants = FrameConstants{
            camera.view(),
            camera.projection(viewExtents),
            glm::vec4(camera.position(), 1.0f),
            glm::vec4(viewExtents.width, viewExtents.height, 0.0f, 0.0f)
        };
    }

    void createResources(SplatScene const& scene)
    {
        // Runs before the first frame: frames would hold descriptor sets from the pool this replaces.
        waitIdle();
        m_splatCount = uint32_t(scene.instances.size());
        m_numWorkgroups = ceilDiv(ceilDiv(m_splatCount, BLOCKS_PER_WORKGROUP), WORKGROUP_SIZE);

        vk::raii::Device const &device = m_foundry->device();

        m_descriptorSetLayout = spock::createDescriptorSetLayout(
            device,
            vk::ShaderStageFlagBits::eVertex,
            {vk::DescriptorType::eUniformBuffer, vk::DescriptorType::eStorageBuffer});
        m_pipelineLayout = std::move(vk::raii::PipelineLayout(device, { {}, *m_descriptorSetLayout }));

        m_depthSetLayout = spock::createDescriptorSetLayout(device, vk::ShaderStageFlagBits::eCompute, vk::DescriptorType::eStorageBuffer, 3);
        vk::PushConstantRange depthPushConstants{vk::ShaderStageFlagBits::eCompute, 0, sizeof(DepthPushConstants)};
        m_depthPipelineLayout = std::move(vk::raii::PipelineLayout(device, { {}, *m_depthSetLayout, depthPushConstants }));

        m_histogramSetLayout = spock::createDescriptorSetLayout(device, vk::ShaderStageFlagBits::eCompute, vk::DescriptorType::eStorageBuffer, 2);
        m_sortSetLayout = spock::createDescriptorSetLayout(device, vk::ShaderStageFlagBits::eCompute, vk::DescriptorType::eStorageBuffer, 5);
        std::array<vk::DescriptorSetLayout, 2> sortSetLayouts{*m_histogramSetLayout, *m_sortSetLayout};
        vk::PushConstantRange sortPushConstants{vk::ShaderStageFlagBits::eCompute, 0, sizeof(SortPushConstants)};
        m_sortPipelineLayout = std::move(vk::raii::PipelineLayout(device, { {}, sortSetLayouts, sortPushConstants }));

        // Each frame's storage buffers: 1 for drawing, 3 for the depths, 2 x 2 for the histograms and 2 x 5 for the sort.
        m_descriptorPool = spock::createDescriptorPool(
            device,
            {{vk::DescriptorType::eUniformBuffer, m_framesInFlight},
             {vk::DescriptorType::eStorageBuffer, m_framesInFlight * (1 + 3 + 2 * 2 + 2 * 5)}});

        // Upload the splat data into a storage buffer.
        m_splatStorage = spock::BufferWrapper(
            m_foundry,
            sizeof(SplatInstance) * m_splatCount,
            vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eTransferDst,
            vk::MemoryPropertyFlagBits::eDeviceLocal,
            sharedQueueFamilies());
        m_splatStorage.upload(m_foundry, scene.instances);

        // Create a small vertex buffer for the quad rendering.
        m_quadBuffer = spock::BufferWrapper(
            m_foundry,
            QUAD_VERTEX_COUNT * sizeof(QuadVertex),
            vk::BufferUsageFlagBits::eVertexBuffer);
        spock::copyToDevice(m_quadBuffer.deviceMemory(), quadCorners, QUAD_VERTEX_COUNT);

        createPipeline();
        createComputePipelines();
    }

    void createPipeline(vk::ShaderStageFlags shaderStages = vk::ShaderStageFlagBits::eAllGraphics)
    {
        try
        {
            if ((m_vertShader == nullptr) || (shaderStages & vk::ShaderStageFlagBits::eVertex))
            {
                m_vertShader = spock::loadShader(m_foundry->device(), vk::ShaderStageFlagBits::eVertex, SHADER_PATH + VERTEX_SHADER);
            }

            if ((m_fragShader == nullptr) || (shaderStages & vk::ShaderStageFlagBits::eFragment))
            {
                m_fragShader = spock::loadShader(m_foundry->device(), vk::ShaderStageFlagBits::eFragment, SHADER_PATH + FRAGMENT_SHADER);
            }
        }
        catch (std::exception const& e)
        {
            spock::writeLog(std::string(e.what()));
        }
        if (m_vertShader != nullptr && m_fragShader != nullptr)
        {
            std::vector<vk::PipelineShaderStageCreateInfo> shaderStagesInfo{
                {{}, vk::ShaderStageFlagBits::eVertex, *m_vertShader, "main"},
                {{}, vk::ShaderStageFlagBits::eFragment, *m_fragShader, "main"},
            };

            spock::VertexFormat vertexFormat;
            vertexFormat.addAttributes({ {vk::Format::eR32G32Sfloat, 0} }, sizeof(QuadVertex));
            // The sorted depths and splat indices, one of each per instance.
            vertexFormat.addAttributes({ {vk::Format::eR32Sfloat, 0} }, sizeof(float), 1, vk::VertexInputRate::eInstance);
            vertexFormat.addAttributes({ {vk::Format::eR32Uint, 0} }, sizeof(uint32_t), 2, vk::VertexInputRate::eInstance);

            m_graphicsPipeline = spock::createGraphicsPipeline(
                m_foundry->device(),
                shaderStagesInfo,
                m_pipelineLayout,
                m_renderPass,
                vertexFormat,
                vk::PrimitiveTopology::eTriangleStrip,
                vk::CullModeFlagBits::eNone,
                false);
            spock::writeLog("Shaders compiled successfully.\n");
        }
    }

    void createComputePipelines()
    {
        vk::raii::Device const &device = m_foundry->device();
        vk::raii::ShaderModule depthShader = spock::loadShader(device, vk::ShaderStageFlagBits::eCompute, SHADER_PATH + DEPTH_SHADER);
        vk::raii::ShaderModule histogramShader = spock::loadShader(device, vk::ShaderStageFlagBits::eCompute, SORT_SHADER_PATH + HISTOGRAM_SHADER);
        vk::raii::ShaderModule sortShader = spock::loadShader(device, vk::ShaderStageFlagBits::eCompute, SORT_SHADER_PATH + RADIXSORT_SHADER);

        vk::PipelineShaderStageCreateInfo depthStageInfo({}, vk::ShaderStageFlagBits::eCompute, *depthShader, "main");
        vk::PipelineShaderStageCreateInfo histogramStageInfo({}, vk::ShaderStageFlagBits::eCompute, *histogramShader, "main");
        vk::PipelineShaderStageCreateInfo sortStageInfo({}, vk::ShaderStageFlagBits::eCompute, *sortShader, "main");

        // multi_radixsort.comp indexes shared arrays by gl_SubgroupID with a fixed subgroup size, so pin it where the device can.
        vk::PipelineShaderStageRequiredSubgroupSizeCreateInfo requiredSubgroupSize{REQUIRED_SUBGROUP_SIZE};
        auto subgroupSizeControlProperties =
            m_foundry->physicalDevice()
                .getProperties2<vk::PhysicalDeviceProperties2, vk::PhysicalDeviceSubgroupSizeControlProperties>()
                .get<vk::PhysicalDeviceSubgroupSizeControlProperties>();
        if (subgroupSizeControlProperties.requiredSubgroupSizeStages & vk::ShaderStageFlagBits::eCompute)
        {
            sortStageInfo.pNext = &requiredSubgroupSize;
        }

        m_depthPipeline = spock::createComputePipeline(device, depthStageInfo, m_depthPipelineLayout);
        m_histogramPipeline = spock::createComputePipeline(device, histogramStageInfo, m_sortPipelineLayout);
        m_sortPipeline = spock::createComputePipeline(device, sortStageInfo, m_sortPipelineLayout);
    }

protected:
    // Sorts the splats on the compute queue, then makes the graphics submission wait for the sort.
    void prepare(spock::FrameState &frame) override
    {
        auto& frameData = static_cast<SplatFrameState&>(frame);
        frameData.createResources(
            m_foundry,
            m_descriptorPool,
            m_descriptorSetLayout,
            m_depthSetLayout,
            m_histogramSetLayout,
            m_sortSetLayout,
            m_splatStorage,
            m_splatCount,
            m_numWorkgroups,
            sharedQueueFamilies());
        frameData.update(m_frameConstants);

        m_graphicsProfiler.beginFrame(frameData.commandBuffer, frameData.frameIndex);
        frameData.graphicsTimer = m_graphicsProfiler.startTimer(frameData.commandBuffer, GRAPHICS_TIMER);

        // The pool's wait doesn't cover an abandoned frame's sort, as no graphics submission waited for it.
        vk::Result waitResult = m_foundry->device().waitSemaphores(
            vk::SemaphoreWaitInfo({}, *frameData.computeTimeline, frameData.computeTimelineValue),
            static_cast<uint64_t>(COMPUTE_TIMEOUT.count()));
        if (waitResult != vk::Result::eSuccess)
        {
            throw std::runtime_error("Waiting for the compute timeline failed: " + vk::to_string(waitResult));
        }

        auto& computeCommandBuffer = frameData.computeCommandBuffer;
        computeCommandBuffer.begin({vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
        m_computeProfiler.beginFrame(computeCommandBuffer, frameData.frameIndex);
        uint32_t const computeTimer = m_computeProfiler.startTimer(computeCommandBuffer, COMPUTE_TIMER);
        vk::MemoryBarrier computeBarrier(vk::AccessFlagBits::eShaderWrite, vk::AccessFlagBits::eShaderRead);

        // Write each splat's depth and index into buffer A.
        computeCommandBuffer.bindPipeline(vk::PipelineBindPoint::eCompute, m_depthPipeline);
        computeCommandBuffer.bindDescriptorSets(vk::PipelineBindPoint::eCompute, m_depthPipelineLayout, 0, {frameData.depthSet}, nullptr);
        spock::pushConstants(computeCommandBuffer, m_depthPipelineLayout, vk::ShaderStageFlagBits::eCompute, DepthPushConstants{m_frameConstants.view, m_splatCount});
        computeCommandBuffer.dispatch(ceilDiv(m_splatCount, WORKGROUP_SIZE), 1, 1);
        computeCommandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader, vk::PipelineStageFlagBits::eComputeShader, {}, computeBarrier, nullptr, nullptr);

        // Each pass sorts on the next 8 bits of the key, ping-ponging between buffers A and B.
        vk::DescriptorSet histogramSets[2] = {*frameData.histogramSetForA, *frameData.histogramSetForB};
        vk::DescriptorSet sortSets[2] = {*frameData.sortSetAtoB, *frameData.sortSetBtoA};
        for (uint32_t iteration = 0; iteration < SHIFT_COUNT; ++iteration)
        {
            uint32_t parity = iteration % 2;
            SortPushConstants pushConstants{m_splatCount, iteration * 8, m_numWorkgroups, BLOCKS_PER_WORKGROUP};
            spock::pushConstants(computeCommandBuffer, m_sortPipelineLayout, vk::ShaderStageFlagBits::eCompute, pushConstants);

            computeCommandBuffer.bindPipeline(vk::PipelineBindPoint::eCompute, m_histogramPipeline);
            computeCommandBuffer.bindDescriptorSets(vk::PipelineBindPoint::eCompute, m_sortPipelineLayout, 0, histogramSets[parity], nullptr);
            computeCommandBuffer.dispatch(m_numWorkgroups, 1, 1);
            computeCommandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader, vk::PipelineStageFlagBits::eComputeShader, {}, computeBarrier, nullptr, nullptr);

            computeCommandBuffer.bindPipeline(vk::PipelineBindPoint::eCompute, m_sortPipeline);
            computeCommandBuffer.bindDescriptorSets(vk::PipelineBindPoint::eCompute, m_sortPipelineLayout, 1, sortSets[parity], nullptr);
            computeCommandBuffer.dispatch(m_numWorkgroups, 1, 1);
            computeCommandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader, vk::PipelineStageFlagBits::eComputeShader, {}, computeBarrier, nullptr, nullptr);
        }
        m_computeProfiler.stopTimer(computeCommandBuffer, computeTimer);
        computeCommandBuffer.end();

        // Signal the next timeline value when the sort completes.
        uint64_t const signalValue = frameData.computeTimelineValue + 1;
        vk::TimelineSemaphoreSubmitInfo timelineInfo({}, signalValue);
        vk::SubmitInfo submitInfo({}, {}, *computeCommandBuffer, *frameData.computeTimeline, &timelineInfo);
        m_foundry->computeQueue().submit(submitInfo);
        frameData.computeTimelineValue = signalValue;

        // The graphics submission waits for that value before reading the sorted splats as vertex attributes.
        frameData.extraWaitSemaphores.push_back(
            {*frameData.computeTimeline, signalValue, vk::PipelineStageFlagBits::eVertexInput});
    }

    void finishFrame(spock::FrameState &frame) override
    {
        auto& frameData = static_cast<SplatFrameState&>(frame);
        m_graphicsProfiler.stopTimer(frameData.commandBuffer, frameData.graphicsTimer);
    }

    void render(spock::FrameState &frame) override
    {
        // The graphics pipeline might be null if the shader compilation failed, so don't try to render in that case.
        if (m_graphicsPipeline == nullptr) return;

        auto& frameData = static_cast<SplatFrameState&>(frame);
        auto& commandBuffer = frameData.commandBuffer;

        // Bind the pipeline, and the quad and sorted splats as vertex buffers.
        commandBuffer.bindPipeline(vk::PipelineBindPoint::eGraphics, m_graphicsPipeline);
        commandBuffer.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, m_pipelineLayout, 0, {frameData.descriptorSet}, nullptr);
        commandBuffer.bindVertexBuffers(0, { m_quadBuffer.buffer(), frameData.keysA.buffer(), frameData.valuesA.buffer() }, { 0, 0, 0 });

        commandBuffer.draw(QUAD_VERTEX_COUNT, m_splatCount, 0, 0);
    }

private:
    // Buffers used on both queues are shared concurrently when the queues are in different families.
    std::vector<uint32_t> sharedQueueFamilies() const
    {
        spock::QueueFamilies const &families = m_foundry->queueFamilies();
        if (families.compute == families.graphics) return {};
        return {families.graphics, families.compute};
    }

    static double latestTime(spock::Profiler const &profiler, std::string const &timerName)
    {
        auto const times = profiler.getTimestamps({});
        auto const found = times.find(timerName);
        return (found != times.end()) ? found->second : 0.0;
    }

    vk::raii::DescriptorSetLayout m_descriptorSetLayout{nullptr};
    vk::raii::DescriptorPool m_descriptorPool{nullptr};
    vk::raii::PipelineLayout m_pipelineLayout{nullptr};
    vk::raii::Pipeline m_graphicsPipeline{nullptr};

    vk::raii::ShaderModule m_vertShader{ nullptr };
    vk::raii::ShaderModule m_fragShader{ nullptr };

    vk::raii::DescriptorSetLayout m_depthSetLayout{nullptr};
    vk::raii::PipelineLayout m_depthPipelineLayout{nullptr};
    vk::raii::Pipeline m_depthPipeline{nullptr};

    vk::raii::DescriptorSetLayout m_histogramSetLayout{nullptr};
    vk::raii::DescriptorSetLayout m_sortSetLayout{nullptr};
    vk::raii::PipelineLayout m_sortPipelineLayout{nullptr};
    vk::raii::Pipeline m_histogramPipeline{nullptr};
    vk::raii::Pipeline m_sortPipeline{nullptr};

    // Constant data.
    spock::BufferWrapper m_splatStorage;    // The splat data.
    spock::BufferWrapper m_quadBuffer;      // The quad that is instanced.

    uint32_t m_splatCount{0};
    uint32_t m_numWorkgroups{0};
    FrameConstants m_frameConstants{};

    // One profiler per queue: they share a queue when the device has no separate compute family.
    spock::Profiler m_computeProfiler;
    spock::Profiler m_graphicsProfiler;
};

class SplatComputeApp : public spock::App
{
public:
    SplatComputeApp(uint32_t windowWidth, uint32_t windowHeight, uint32_t sceneIndex)
        : spock::App(
            "Splat Compute",
            windowWidth,
            windowHeight)
        , m_sceneIndex(sceneIndex)
        , m_watcher((spock::assetDirectory() / SHADER_PATH).string())
    {
    }

protected:
    spock::FoundryPtr createFoundry() const override
    {
        std::vector<char const*> extensions{
            VK_KHR_16BIT_STORAGE_EXTENSION_NAME,
            VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME,
            VK_KHR_STORAGE_BUFFER_STORAGE_CLASS_EXTENSION_NAME,
            VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME
        };

        vk::PhysicalDeviceSubgroupSizeControlFeatures subgroupSizeControl{ VK_TRUE, VK_TRUE };

        vk::PhysicalDeviceShaderFloat16Int8Features float16Int8{
            VK_TRUE,
            VK_FALSE,
            &subgroupSizeControl
        };

        vk::PhysicalDevice16BitStorageFeatures storage16{
            VK_TRUE,
            VK_TRUE,
            VK_FALSE,
            VK_FALSE,
            &float16Int8
        };

        spock::DeviceRequirements requirements{
            vk::QueueFlagBits::eGraphics | vk::QueueFlagBits::eCompute,
            vk::PhysicalDeviceType::eDiscreteGpu,
            extensions,
            {},
            &storage16
        };

        return std::make_shared<const spock::Foundry>(
            m_instance,
            m_window.surface(),
            requirements);
    }

    std::unique_ptr<spock::Renderer> createRenderer(vk::Format colorFormat, uint32_t framesInFlight) override
    {
        auto renderer = std::make_unique<SplatComputeRenderer>(m_foundry, colorFormat, framesInFlight);

        loadScene();
        renderer->createResources(m_scene);

        m_camera.setFocus(glm::vec3(m_sceneBounds));
        m_camera.setDistanceRange(m_sceneBounds.w * 1.5f, m_sceneBounds.w * 5.0f);
        m_camera.setDistance(m_sceneBounds.w * 4.0f);

        return renderer;
    }

    void update() override
    {
        SplatComputeRenderer &renderer = this->renderer<SplatComputeRenderer>();

        vk::Offset2D cursor = m_window.cursorPosition();

        if (m_window.scrollWheelOffsetY() != 0.0)
        {
            static const float wheelSensitivity = 0.1f;
            m_camera.setDistance(m_window.scrollWheelOffsetY() * wheelSensitivity + m_camera.distance());
        }
        
        if (m_window.isMouseButtonPressed(spock::MouseButton::Left))
        {
            static const float sensitivity = 0.005f;

            m_camera.update(glm::vec2(
                static_cast<float>(m_previousCursor.x - cursor.x) * sensitivity,
                static_cast<float>(cursor.y - m_previousCursor.y) * sensitivity));
        }

        renderer.update(m_scene, m_camera, m_window.extents());
        m_previousCursor = cursor;

        // Check the file watcher for any modified shader files and rebuild the pipeline if necessary.
        auto modifiedFiles = m_watcher.takeModified();
        vk::ShaderStageFlags modifiedShaders{0};
        if (modifiedFiles.contains(VERTEX_SHADER)) modifiedShaders |= vk::ShaderStageFlagBits::eVertex;
        if (modifiedFiles.contains(FRAGMENT_SHADER)) modifiedShaders |= vk::ShaderStageFlagBits::eFragment;

        if (modifiedShaders)
        {
            // If the shader source is changed then rebuild the shaders and recreate the graphics pipeline.
            renderer.waitIdle();
            renderer.createPipeline(modifiedShaders);
        }

        printGpuTimes(renderer);
    }

private:
    void printGpuTimes(SplatComputeRenderer const &renderer)
    {
        auto const now = std::chrono::steady_clock::now();
        if (now - m_lastGpuPrint < std::chrono::seconds(1)) return;
        m_lastGpuPrint = now;

        std::ostringstream message;
        message << std::fixed << std::setprecision(3)
            << "GPU compute: " << renderer.computeTime() << " ms, "
            << "graphics: " << renderer.graphicsTime() << " ms\n";
        spock::writeLog(message.str());
    }

    void loadScene()
    {
        std::string filename = SPLAT_PATH + SPLAT_FILES[m_sceneIndex] + "/scene.ply";

        try
        {
            loadPly(filename, m_scene);
        }
        catch (const std::exception& e)
        {
            throw std::runtime_error("Failed to load splat PLY file: " + std::string(e.what()));
        }

        m_sceneBounds = m_scene.computeBounds();
    }

    SplatScene m_scene;
    glm::vec4 m_sceneBounds{};
    uint32_t m_sceneIndex{ 1 };

    vk::Offset2D m_previousCursor{};
    spock::OrbitCamera m_camera{glm::vec3(0.0f), 5.0f, 5.0f, 45.0f, 0.01f, 100.0f};

    spock::FileWatcher m_watcher;
    std::chrono::steady_clock::time_point m_lastGpuPrint{std::chrono::steady_clock::now()};
};

int main(int argc, char** argv)
{
    uint32_t sceneIndex = 2;

    if (argc > 1)
    {
        try
        {
            size_t parsedChars = 0;
            int parsed = std::stoi(argv[1], &parsedChars);
            if (parsedChars != std::string(argv[1]).size())
            {
                throw std::out_of_range("splat index out of range");
            }
            parsed = std::clamp(parsed, 0, static_cast<int>(SPLAT_FILES.size() - 1));
            sceneIndex = static_cast<uint32_t>(parsed);
        }
        catch (std::exception const&)
        {
            std::cerr << "Usage: splat [index]\n";
            std::cerr << "  index: an integer selecting which splat scene to load:\n";
            for (size_t i = 0; i < SPLAT_FILES.size(); ++i)
            {
                std::cerr << "    " << i << ": " << SPLAT_FILES[i] << "\n";
            }
            return -1;
        }
    }

    return spock::runApp<SplatComputeApp>(500, 500, sceneIndex);
}
