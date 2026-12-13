# Planned: job system and parallel for

Goal: let engine systems and games split CPU work across cores: a **job system** (submit small tasks, wait on a
counter) and **`ParallelFor`** (split an index range into chunks, built on the job system).

**Status (2026-12-14):** steps 1, 2, 3, 3b, 4a and the client/server hook-up of step 5 are done. `JobSystem`
(`Submit`, `SubmitBackground`, `Wait`, `JobCounter::IsDone`) and `ParallelFor` work with 0 workers only (everything
runs inline on the caller). 4a is written but not yet built/tested or committed by the user.
**Next: plan 4b** (workers for frame jobs) with the user before any code: settle its open points one by one
(queue-full behavior, whether `Wait` spins before sleeping, how tests run with N workers), write them into 4b, then code.

## Where it lives
- `moksha/shared/jobs/`, namespace `ME::Jobs`, in `Moksha_Shared`, so clients, servers and tools can all use it.
- `job_system.h/.cpp` (`JobSystem`, `JobCounter`), `parallel_for.h/.cpp` (`ParallelFor`).
- Owned like `PhysicsSystem`: `ClientApp` (and the server apps) hold one `JobSystem` with an explicit
  `Init()` / `End()`, and the client hands it to the game through `Engine::jobs`. No global, no singleton.

## Rules it must follow (from the root CLAUDE.md)
- **The engine must not require threads.** `Init(workerCount = 0)` is a valid, fully working mode: every job runs
  inline on the calling thread. The web build (no pthreads) and headless tests always work this way, and every
  other mode must give the same results.
- **The app loop never blocks.** Waiting on a counter never sleeps the main thread while work is queued: the waiter
  runs queued jobs itself (the "main thread helps" rule), so a frame can't stall on idle workers. Jobs must not
  wait on work that is not already submitted.
- **No exceptions, no `std::vector`.** Fixed-capacity job queue (ring buffer, size set at `Init`); `Submit` returns
  `false` when full and the caller runs the job inline instead.
- **No OS calls outside platform folders.** Threads use `std::thread` / `std::mutex` / `std::condition_variable`
  (standard library). Anything OS-specific (thread names, affinity, core count beyond
  `std::thread::hardware_concurrency`) goes in `moksha/shared/platform/`.
- Callbacks use bound context (function pointer + `void*`), like `Delegate`.

## API sketch (target, may change per step)
```cpp
namespace ME::Jobs {
using JobFn = void (*)(void* context);
using RangeFn = void (*)(void* context, uint32_t begin, uint32_t end);

class JobCounter { public: std::atomic<uint32_t> pending{0}; };  // 0 = all done

class JobSystem {
   public:
    bool Init(uint32_t workerCount, uint32_t queueCapacity);  // 0 workers = run inline
    void End();                                                // joins workers; queue must be empty
    bool Submit(JobFn fn, void* context, JobCounter* counter); // false = queue full
    void Wait(JobCounter& counter);                            // runs queued jobs until counter is 0
    uint32_t GetWorkerCount() const;
};

// Calls fn on [0, count) in chunks of at least minChunk; returns when every chunk is done.
void ParallelFor(JobSystem& jobs, uint32_t count, uint32_t minChunk, RangeFn fn, void* context);
}
```
A typed `Bind<T, &T::Method>` helper, as in `Delegate`, can come later.

## Steps
Each step builds and runs on its own; stop after each one.
1. **Skeleton** (done): this doc, empty `moksha/shared/jobs/` files. Re-run `cmake -B build` (new `.cpp`s).
2. **Inline job system** (done, 2026-11-20): `Init` / `End` / `Submit` / `Wait` with 0 workers: `Submit` runs the job at once and
   decrements the counter. Tests in `tests/jobs/` (counter reaches 0, context passed through, Init/Submit errors).
   `queueCapacity` is accepted but unused until step 4.
3. **`ParallelFor`, inline** (done, 2026-12-05):
   - `bool ParallelFor(JobSystem&, count, minChunk, RangeFn fn, context)`, `RangeFn = void(*)(void*, begin, end)`
     called once per chunk over `[begin, end)`. False (and a log) only for a null `fn`.
   - Chunks: `count / minChunk` (rounded down, so none is smaller than `minChunk`), at least 1, at most
     workers + 1 (one per worker plus the caller; revisit in step 4), hard cap `Constants::MaxParallelForChunkCount` (64).
     Sizes differ by at most 1, larger chunks first (10 in 3 → 4, 3, 3).
   - Chunks 1..N-1 go to `Submit`; the caller runs chunk 0, then `Wait`s. A chunk `Submit` refuses runs on the caller,
     so every index runs exactly once, even without `Init`. Per-chunk data: fixed array on the caller's stack.
   - Edge cases: count 0 → true, `fn` never called; `minChunk` 0 → 1; count < `minChunk` → one chunk.
   - Chunk math public in `ME::Jobs`: `GetChunkCount(count, minChunk, maxChunks)`,
     `GetChunkRange(count, chunkCount, index, outBegin, outEnd)`.
   - Tests (`tests/jobs/parallel_for_tests.cpp`): chunk count cases, ranges tile `[0, count)` with no gaps or overlap,
     every index visited once, count 0, null `fn`, no `Init`.
   - Docs: cookbook `ParallelFor` recipe (results must not depend on chunk order), `game_guide.md` `jobs` line,
     `moksha/shared/CLAUDE.md`, mark this step done.
3b. **Member functions: `MakeJob`** (done, 2026-12-06). Same idea as `Delegate::Make`: a template
   generates the `void*` thunk at compile time; no heap, no virtual call.
   - `class Job { JobFn fn; void* context; }` and `class RangeJob { RangeFn fn; void* context; }` (public members).
   - `MakeJob<T, &T::Method>(T* object)` for `void T::Method()`; `MakeRangeJob<T, &T::Method>(T* object)` for
     `void T::Method(uint32_t begin, uint32_t end)`. A free function fills `Job{fn, context}` directly.
   - Overloads taking them: `Submit(const Job&, JobCounter*)`, `ParallelFor(JobSystem&, count, minChunk, const RangeJob&)`
     (and `SubmitBackground(const Job&, JobCounter*)` in step 4). The `(fn, context)` forms stay.
   - `ParallelFor`'s internal per-chunk class is renamed `ChunkJob`, so `RangeJob` is free for the public type.
   - Tests: a member job runs on the right object; a member range job visits every index once.
   - Docs: cookbook Jobs and ParallelFor recipes use the member form (`MakeJob<GameMain, &GameMain::BuildPaths>(this)`).
4. **Worker threads** (draft split, 2026-12-14; to review). Apps keep passing 0 workers until 4d, so 4a-4c change
   nothing in running games.
   - **4a. Background API, inline** (done 2026-12-14). No threads.
     - `SubmitBackground(fn, context, counter)` and `SubmitBackground(const Job&, counter)`; with 0 workers they run
       inline exactly like `Submit`. Same errors: null `fn` or no `Init` → false, nothing runs.
     - `bool JobCounter::IsDone() const` (`pending == 0`, never waits). A method on the counter, since polling needs
       only the counter; `Wait` stays on `JobSystem` because it helps run jobs.
     - Fire and forget (`counter` null): the job owns its context and frees it. If `SubmitBackground` returns false
       the job never ran, so the **caller keeps ownership** and frees the context itself.
     - Tests (`job_system_tests.cpp`): runs once with its context, counter back to 0; `IsDone` true when unused,
       false inside the job, true after; fire-and-forget job deletes its heap context; `MakeJob` form; null `fn` and
       no `Init` return false.
     - Docs: cookbook "Background jobs" (polled loading screen; save = serialize in job, `Vfs` write on main thread
       once `IsDone`; fire-and-forget freeing old level data; rules: counter outlives job, game `End()` waits,
       split long work on the web), `game_guide.md` `jobs` line, `moksha/shared/CLAUDE.md`, mark 4a done.
   - **4b. Workers for frame jobs** (next; draft, not yet discussed): `std::thread` workers, one `std::mutex` + `std::condition_variable`, a
     fixed-capacity ring of `{Job, JobCounter*}` sized by `queueCapacity` (allocated in `Init`). `Submit` queues;
     `Wait` runs queued frame jobs, then sleeps on the condition variable until its counter is 0; `End` drains the
     queue, then stops and joins the workers. No-nesting check: refuse calls from a worker thread id. Link
     `Threads::Threads`; `ME_WEB` forces 0 workers. Tests run with 0 and N workers.
   - **4c. Background queue:** a second ring; workers take frame jobs first, background jobs only when the frame
     queue is empty and fewer than `backgroundWorkers` are already on one. `Wait` never runs a background job.
     `Init(workers, backgroundWorkers, queueCapacity)`. `End` drains both queues.
   - **4d. Config hook-up:** `AppConfig::jobWorkers` / `backgroundJobWorkers`, `[jobs] workers= backgroundWorkers=`,
     command line, `ServerApp` reads `[jobs]`. Default worker count, cap and per-platform rules decided here.
     First step where games actually run in parallel. Docs: guide settings line, cookbook, CLAUDE.md files.
   - **4e. Verification:** a stress test (many tiny jobs, repeated `ParallelFor`); Raspberry Pi (Linux ARM64),
     an Android device, and a ThreadSanitizer build (clang/gcc `-fsanitize=thread`; MSVC has none).
   - Open (to settle per sub-step): what `Submit` does when the queue is full; whether `Wait` spins briefly before
     sleeping; default worker count and cap; workers in the headless client.
5. **Hook-up**: done early (2026-11-20): `ClientApp` (`Engine::jobs`) and `ServerApp` (`GetJobs()`) each own a
   `JobSystem` (0 workers, `Constants::MaxQueuedJobCount`); guide and cookbook updated. Left: worker count from `AppConfig`
   (`settings.ini` `[jobs] workers=`, default `hardware_concurrency() - 1`, capped, 0 on web). Update
   `game_guide.md`, `game_cookbook.md` (a `ParallelFor` recipe) and `moksha/shared/CLAUDE.md`.
6. **First engine user** (optional): pick one system whose loop is independent per element and measure it.

## Background jobs (part of step 4; decided 2026-12-06)
Long work that spans frames (map generation, saving, loading), kept apart from per-frame jobs.
- `SubmitBackground(fn, context, counter)` and `JobCounter::IsDone()` (reads the counter, never waits).
  - **Fire and forget:** `counter` = null. The job owns its context and frees it itself; the engine never does.
  - **Checked:** a counter that outlives the job (a member), polled with `IsDone` every frame or now and then
    (loading screen). `Wait` on it still works when the result is needed now.
- Two queues: frame jobs (`Submit`) first; background jobs only when the frame queue is empty, and on at most
  `backgroundWorkers` workers at once. `Wait` helps only with frame jobs, so the main thread never picks up a long one.
- `End()` runs every queued job (background too) before stopping workers, so a save started before quitting
  completes. Game `End()` waits on its checked counters before deleting what those jobs use.
- **Config:** `AppConfig::jobWorkers` and `AppConfig::backgroundJobWorkers` (engine default 1); the game overrides in
  `CreateGame`, then `settings.ini` `[jobs] workers= backgroundWorkers=`, then the command line. `ClientApp` passes
  them to `JobSystem::Init`; `ServerApp` reads the same `[jobs]` keys from its `settings.ini`.
- **0 workers (web):** `SubmitBackground` runs the job inline, like `Submit`; a long job freezes that frame, which is
  expected on one thread. Long work on the web is split across frames by the game; the cookbook says so.
- **Jobs and `Vfs`:** jobs never call `Vfs` (not checked for use off the main thread; web `user_data/` syncs to
  IndexedDB). Saving: copy the data on the main thread, serialize/compress it in a checked background job, then
  write it with `Vfs` on the main thread once `IsDone`. Making `Vfs` safe off the main thread is a separate, later task.

## Later (not planned in detail)
- Lock-free or per-worker queues with stealing, if the single locked queue shows up in profiles.
- Job dependencies / continuations (run B when counter A reaches 0).
- Thread names in debuggers/profilers (`shared/platform/`).
- `Vfs` safe off the main thread, so a fire-and-forget job can write a save itself.
- A pthreads web build (`-pthread`, cross-origin isolation headers in `cmake/web/shell.html.in`).

## Open questions
- ~~Who may submit~~ Decided 2026-12-06: **no nested jobs for now.** Only the thread that owns the `JobSystem` (the
  main thread) calls `Submit`, `SubmitBackground`, `Wait` and `ParallelFor`; a job never does. In step 4 the
  `JobSystem` keeps its workers' thread ids and logs an error (and refuses) when a worker calls them, without a
  global or `thread_local`. Nesting can come later; it needs a worker that waits to help run queued jobs.
- Should mobile cap workers lower (big.LITTLE cores, battery), e.g. at 3?
- Determinism: results from `ParallelFor` must not depend on chunk order; anything reduced across chunks (sums,
  `FP_24_8` physics) needs per-chunk outputs combined in index order. Document this as a rule for game code.
