<!-- The markdown version of spock_lifespans.html. The figures are in images/. Keep the two in step. -->

# Lifespans in Spock

How long each Vulkan object lives, which synchronisation ends each lifespan, and which class owns each one.

The figures use one colour per lifespan:

| Colour | Lifespan | Owner |
| --- | --- | --- |
| Blue | Device | `Foundry` |
| Green | Scene | `Renderer` subclass |
| Amber | Surface | `Window` |
| Purple | Swapchain | `Presenter` |
| Pink | Swapchain image | `Presenter` |
| Teal | Frame in flight | `FrameStatePool` |

## Fig. 1: Lifespans over a run

![Timeline of Spock lifespans. The device lasts the whole run. Scene A ends at a scene load and scene B starts. The surface is missing during an Android pause. A new Presenter, with its own swapchain, is built on resize and on resume. Frames in flight survive the resize and the pause, and are only rebuilt with a new scene. Each lifespan ends where the host waits for the GPU.](images/lifespans_fig1.svg)

Shorter lifespans nest inside longer ones, and each one ends where the host waits for the GPU. The Foundry doesn't keep the surface, so the device, scene and frames survive an Android pause, and only the Presenter is rebuilt. A resize also replaces only the Presenter. No `FrameState` holds anything sized to the swapchain, so only a new scene ends the frames, because s09's `FrameState` holds a sort buffer sized to the splat count.

## Fig. 2: One frame slot, one swapchain image

![Five frames across the compute queue, host, graphics queue and present engine. Frame slot 0 is used by f0 and then f3; its timeline semaphore frees it when f0's GPU work ends. Image 0 is used by f0 and then f4; f0's render-finished semaphore is only known to be free when f4 acquires image 0 again. In between, a per-slot semaphore would be reused while the present engine may still hold it.](images/lifespans_fig2.svg)

The timeline semaphore frees slot 0 when f0's GPU work ends, and f3 reuses the slot straight away. f0's render-finished semaphore is consumed by the present engine, and the host only knows it is free when f4 acquires image 0 again. A semaphore indexed by slot would be reused inside the hatched window, so the Presenter indexes them by image (`d516f67`) and hands the right one to `Conductor::submit()` through `renderSignal()`. Compute work joins the same submission through `extraWaitSemaphores`, as in s13.

## Fig. 3: Who owns each lifespan

![Class ownership, coloured by lifespan. The Conductor owns the frame pool, the Renderer and the Presenter, runs the frame loop and the submit, and handles resizes and surface changes. The Renderer owns the scene resources and the render pass, built once for the formats. The Presenter is one object per swapchain: the swapchain, image views, framebuffers, depth buffer and per-image render-finished semaphores, built in its constructor. The Foundry owns the device and is shared by all of them.](images/lifespans_fig3.svg)

Colours show which lifespan each member belongs to. Each class owns one lifespan: the Conductor the frames in flight, the Renderer the scene, and the Presenter a single swapchain with its per-image semaphores, so a resize replaces the whole Presenter. The Conductor declares the renderer, the Presenter and the frame pool in that order, so the frames are destroyed first and the renderer last.

### Why it's arranged this way

- **The render pass is in the Renderer.** It depends only on the colour and depth formats, so the Renderer builds it once, and pipelines can still be built while there's no surface.
- **The frame pool is in the Conductor.** It survives resizes and lost surfaces, because no `FrameState` subclass holds anything sized to the swapchain (s13's per-frame image is a fixed 512×512), so only a scene change needs new frames. The frames are destroyed before the renderer, so they can hold descriptor sets from the renderer's pool.
- **The Presenter lives as long as its swapchain.** It's replaced rather than rebuilt: its constructor builds the swapchain and everything sized to it, and its destructor frees them.
- **The Conductor does the submit.** The timeline that frees a frame belongs with the pool, so the Presenter only hands over its acquire wait and render-finished signal, through `acquireWait()` and `renderSignal()`, and presents.

## Fig. 4: A window resize

![Trace of a window resize. After frame f7 the App sees the size change and calls resizeWindow(). The host waits until the graphics queue has finished f5 to f7, which still draw into Presenter 1. The new Presenter is built while the old one exists, taking over its swapchain as oldSwapchain, then the old Presenter is destroyed on assignment and the Renderer is given the new extent. The frames in flight and the Renderer carry on, and f8's slot is handed out without a wait.](images/lifespans_fig4.svg)

A resize replaces only the Presenter. The host waits for the GPU once, builds the new Presenter while the old one still exists so that its swapchain can be handed over, and the old one is destroyed when the new one is assigned. The Renderer and the frames carry on, and the next frame doesn't wait.

### Step by step

1. **Notice.** After every frame, `App::renderFrame()` compares `Window::framebufferSize()` with the size it last built for. It also takes the same path when `Conductor::renderFrame()` returns `eErrorOutOfDateKHR` from the acquire, or `eSuboptimalKHR` or `eErrorOutOfDateKHR` from the present. A 0×0 size means the window is minimised, so it's skipped and checked again on the next frame.
2. **Wait.** `Conductor::resizeWindow()` calls `Foundry::waitIdle()`, because frames already submitted may still be drawing into the old Presenter's framebuffers and depth buffer. One wait for the whole device is simpler than tracking which frames used the old Presenter, and resizes are rare.
3. **Build.** `createPresenter()` builds the new Presenter while the old one still exists and passes the old one as `oldPresenter`, so `Foundry::createSwapchain()` hands its swapchain over as `oldSwapchain`. The new extent is the surface's `currentExtent` when the surface reports one. Otherwise it's the requested size, clamped to the surface's limits. Either way, width and height are swapped for a 90° or 270° `preTransform`. The constructor then builds the image views, the render-finished semaphores, the depth buffer and the framebuffers.
4. **Swap.** Assigning the new Presenter to `m_presenter` destroys the old one, with its framebuffers, depth buffer, image views, semaphores and retired swapchain.
5. **Tell the Renderer.** `setExtent()` receives the extent the swapchain was actually created with. `recordFrame()` sets the render area, viewport and scissor from it. Pipelines take the viewport and scissor as dynamic state, so the render pass and pipelines are kept.

### What stays the same

- **The frames carry on.** No `FrameState` holds anything sized to the swapchain, so the pool isn't touched. After the wait, every slot's timeline has reached its value, so the first frame after the resize is handed out without waiting.
- **A skipped frame costs nothing.** If the acquire fails with `eErrorOutOfDateKHR`, `renderFrame()` returns before anything is submitted. The slot's timeline value stays where it was, so the next borrow of that slot doesn't wait (Fig. 5).
- **Rotation on Android takes the same path.** The manifest's `configChanges` keeps the activity alive. From Android 10, the present returns `eSuboptimalKHR` after a rotation, including a 180° turn that doesn't change the size. The swapchain takes the surface's current transform. The renderers don't rotate their output yet (T002).
- **A lost surface isn't a resize.** A swapchain can't outlive its surface. So when Android takes the window away, `releaseSurface()` waits for the GPU and destroys the Presenter. Later, `setSurface()` checks that the new surface still uses the render pass's colour format and builds a fresh Presenter with no `oldSwapchain`, because a swapchain can only be handed over to one for the same surface.

## Fig. 5: The frame pool

![The FrameStatePool holds a ring of three FrameStates and lends out the one at m_nextFrame. Each FrameState holds a command buffer, a binary semaphore for the acquired image, a timeline semaphore with the value to wait for, the image index, extra semaphores, and the subclass's own resources. A borrow waits for the slot's timeline, acquires an image, records, and submits, signalling the next timeline value. Releasing the guard moves on to the next slot. If no image is acquired, nothing is submitted. If recording throws, abandonFrame() makes an empty submission that signals the timeline.](images/lifespans_fig5.svg)

The pool's only wait is on a slot's timeline semaphore, for the value that the slot's last submission will signal. Every path through a borrow either signals that value or leaves it unchanged, so the pool never waits for a value that nothing will signal.

### How the pool works

- **Built on the first frame.** The Conductor creates the pool in the first `renderFrame()`, not in its constructor, so the Renderer subclass has already built what its frames refer to. The pool calls the Renderer's `createFrameFunc()` once per slot, `framesInFlight` times (3 by default). If the Renderer doesn't set one, the pool makes plain `FrameState`s.
- **One borrow at a time.** `acquireFrame()` lends out the slot at `m_nextFrame` through a `FrameStateGuard`, which can't be copied or moved. Calling `acquireFrame()` again before the guard is gone throws `std::logic_error`. The guard's destructor moves `m_nextFrame` on however the borrow ended, so the slots are always used in turn.
- **The wait.** Before lending a slot out, the host waits for the slot's `timeline` to reach `timelineValue`. A slot that has never been submitted is at 0, so it doesn't wait. If the GPU doesn't get there within 5 seconds, the pool throws `std::runtime_error` instead of hanging.
- **The value only moves with a submission.** `Conductor::submit()` signals `timelineValue + 1`, and increments `timelineValue` only after the queue has accepted the submission, so a failed submit leaves nothing to wait for. If no image is acquired (`eErrorOutOfDateKHR` after a resize, or a timeout), nothing is submitted and the value doesn't change. If recording throws, `abandonFrame()` submits no commands but still waits on the acquire semaphore and signals the timeline.
- **Why the acquire semaphore can belong to the slot.** Only the slot's own submission waits on it, and that submission signals the slot's timeline. So by the time the pool's wait returns, the semaphore has been consumed and is free for the next `acquireNextImage()`. The render-finished semaphore has no such guarantee, so it belongs to the image instead (Fig. 2).
- **What subclasses add.** Anything that's written every frame needs one copy per slot. s04 keeps a vertex buffer of debug lines. s09 keeps a uniform buffer, a sort buffer and a descriptor set, allocated on first use. s13 keeps a compute command buffer, an image, descriptor sets and a compute timeline, which joins the graphics submit through `extraWaitSemaphores`.
- **Destruction.** The pool's destructor waits for the device to be idle before the frames are destroyed. The Conductor declares the pool last, so it's destroyed before the Presenter and the Renderer.

---

Drawn from `app.cpp`, `conductor.cpp`, `presenter.cpp`, `frame_state.cpp`, `renderer.cpp` and `helpers.cpp`, samples s04, s09 and s13, and commit `d516f67`.
