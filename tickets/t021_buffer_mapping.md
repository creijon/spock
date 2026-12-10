[t021] Buffer Mapping

### Goal

Buffer mapping is inconsistent.

- upload() and copyToDevice() call mapMemory() even when the buffer is already persistently mapped via map(), which is invalid.
- The vector upload() and copyToDevice() don't flush, so they are wrong for non-coherent memory.

### Related

t004


### Claude

__Me:__ Plan out the work on supporting async uploads for buffers

__Claude:__ (2026-12-10)

#### The problem today

- Every device-local buffer upload goes through `oneTimeSubmit()` (`helpers.h`), which ends with `queue.waitIdle()`, so the CPU stops until the GPU has finished the copy.
- The staging buffer is a temporary in `BufferWrapper::upload(foundry, ...)` (`wrappers.h`). The wait is the only thing that makes destroying it safe.
- In s14 that means about 311 MiB of splats plus 39 MiB of positions, so for a moment the data exists twice: once in staging, once on the device.
- Only s09 and s14 call this overload.

#### The new lifespan

| Lifespan | Starts | Ends at which wait | Owner |
|---|---|---|---|
| Upload in flight (staging buffers and the command buffer) | `submit()` | The uploader's timeline reaches the batch's value. Normally the host just checks the value without blocking. | `Uploader` |

It's shorter than a scene and isn't tied to a frame.

#### Design (recommendations)

1. **A new `Uploader` class, owned by the App next to the Foundry.** The Foundry is shared as const and kept minimal, and the Uploader has to change state. The Uploader keeps the `FoundryPtr`. Code that only uses the Uploader during a call takes `Uploader&`, the same rule as for the Foundry.
2. **It owns one timeline semaphore, its own command pool, and a list of batches.** Each batch is a command buffer, its staging buffers and its timeline value.
   - `upload(dst, data, offset)` records a copy into the open batch.
   - `submit()` closes the batch and returns `UploadTicket {semaphore, value}`.
   - `isComplete(ticket)` reads the counter without waiting.
   - `wait(ticket)` blocks, with a timeout like the frame pool's.
   - `collect()` frees finished batches. It runs once per frame.
   - The destructor waits for the timeline.
3. **The rule for using an uploaded buffer:** until the host sees the ticket complete, every frame that uses the buffer adds the ticket to `frame.extraWaitSemaphores`, with the stage mask of first use.
   - The semaphore wait provides the memory dependency.
   - It costs nothing once the copy is done.
   - The same rule still works when uploads move to the transfer queue.
   - Add it every frame, not once, because `Conductor::abandonFrame()` clears the extra waits.
4. **Use the graphics queue first.** Same queue family means no ownership transfers, the same reasoning as the s14 compute-queue revert. On the same queue, the copy still runs in order with the rendering. Real overlap only comes in step 6.

#### Steps

0. **The mapping fixes in the Goal, at least on the upload path.** `BufferWrapper::upload()` for host-visible memory now writes through an existing mapping and flushes, but `copyToDevice()` still maps the memory itself and doesn't flush. The Uploader should fill staging through the staging buffer's own `map()` and `flush()`, not `copyToDevice()`. DONE (2026-12-10)
   - Added `BufferWrapper::upload(data, count, stride)`; the vector overload forwards to it.
   - Removed `copyToDevice()`; the samples call `buffer.upload(data, count)` instead.
   - The device-local `upload()`, `TextureWrapper::setImage` and `Loader::cubemap` fill staging through the staging buffer's own `map()`/`upload()` and `flush()`. The texture's staging buffer now stays mapped for its lifetime.
   - New tests: pointer upload with a stride (mapped for the upload and persistently mapped), and a device-local upload read back through staging.
   - Image memory is still mapped directly (`TextureWrapper`'s linear path, s10); that's images, not buffers.
1. **`Uploader` core, with tests in `spock/tests`.**
   - Upload, then wait, then read back and compare.
   - `isComplete` goes from false to true.
   - `collect()` frees staging. Expose an in-flight batch count for the test.
   - Destroying the Uploader with a batch in flight is safe.
2. **Replace the device-local `BufferWrapper::upload(foundry, ...)` overload** with the Uploader, and update s09 and s14. `Foundry::submit()` and `submitCompute()` stay blocking for now.
3. **Move s14 over.**
   - `createResources` returns a ticket.
   - The renderer adds the ticket wait until the upload is complete.
   - Measure the time to the first frame and the CPU hitch, before and after.
   - Expect only the GPU wait to go. `loadPly` and the memcpy into staging still run on the main thread (see step 8).
4. **Scene switch without `waitIdle`.** Keep drawing the old scene until the new ticket completes, then swap. The old buffers are freed once the frames that used them have finished. This is the "lives longer than a frame, shorter than the scene" lifespan, so it touches t010. A single wait at the swap, as with resize, is the simpler option.
5. **A staging ring, with large uploads split into chunks.** This puts a limit on staging memory instead of doubling it, and avoids one memory allocation per upload. It's best done after t004: VMA also lets unified memory and ReBAR devices (Apple Silicon, Android) skip staging entirely.
6. **A dedicated transfer queue.**
   - Request `eTransfer`, which the Foundry already supports.
   - Create buffers shared across the two queue families. The `concurrentQueueFamilies` parameter of `BufferWrapper` already does this.
   - Callers don't change, because of the rule in design point 3.
   - Check the overlap with the Profiler.
7. **Images** (`ImageWrapper::upload`, `Loader`). They need layout transitions as well. This step finishes t016.
8. **Loading on a worker thread.** The file read and staging fill would move off the main thread. That needs its own command pool and a lock around queue submits, so it belongs with t006.

#### Open decisions

- **Uploader placement:** a separate class owned by the App (recommended), or part of the Foundry.
- **Order with t004:** VMA before or after steps 1–3. Recommended after: VMA then changes only the allocation inside `BufferWrapper`, and the Uploader API stays the same.
- **Scene switching:** keep the old scene drawing during the upload (step 4), or accept one wait at the swap.
