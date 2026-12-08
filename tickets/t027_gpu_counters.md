[t027] GPU Counters and Timers

### Goal

Add counters and timers to the GPU so that we can measure performance of stages

### Breakdown

- Add new class, spock::GPUTimer, to the Conductor
- Query slots will be partitioned to each queue family (16 per family)
- Query the timestampValidBits in vk::QueueFamilyProperties per family
- Add a simple interface in Foundry to add timestamps to the command buffer
- And a clean way of reading these back when they're ready

Later:

- Extend to other query types, such as occlusion, pipeline statistics and performance query.

### Related

t003


### Claude
