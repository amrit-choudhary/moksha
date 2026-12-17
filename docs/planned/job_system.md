# Planned: job system and parallel for

Goal: let engine systems and games split CPU work across cores: a **job system** (submit small tasks, wait on a
counter) and **`ParallelFor`** (split an index range into chunks, built on the job system).

**Status (2026-12-17):** steps 1, 2, 3, 3b, 4a, 4b, 4c, 4d and the client/server hook-up of step 5 are done. `JobSystem`
(`Submit`, `SubmitBackground`, `Wait`, `JobCounter::IsDone`, frame workers, background threads) and `ParallelFor`
work; 4b and 4c are committed, 4d passes all tests (commit pending). From 4d games really run jobs in parallel (windowed client: auto
workers). 4e's code (stress tests, web settings fix) passes all tests on
Windows. **Next: the user runs the 4e device checklist** (see step 4e); then step 6 (samples use the job system).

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
   - **4b. Workers for frame jobs** (done 2026-12-17).
     - `Init(workerCount, queueCapacity)` starts `workerCount` `std::thread`s, held in a fixed array capped by a new
       `Constants::MaxJobWorkerCount` (16); more → false. The queue is a private head/count ring of
       `{Job, JobCounter*}` with `queueCapacity` slots, allocated once in `Init` and freed in `End` (`RingBuffer`
       overwrites when full, so it is not used).
     - One `std::mutex` guards the ring; two `std::condition_variable`s: "work queued" (workers sleep on it) and
       "a job finished" (`Wait` sleeps on it).
     - Worker loop: sleep until a job is queued or stopping; pop under the lock, run it outside the lock, decrement
       its counter (release); when a counter reaches 0, notify "job finished" (under the lock, so no lost wake-up).
     - **Queue full:** `Submit` runs the job inline on the caller and returns true. false stays for real errors
       (null `fn`, no `Init`, wrong thread), so callers never need a fallback branch.
     - `Wait(counter)`: while the counter is not 0, pop and run queued jobs on the caller; when the queue is empty,
       sleep on "job finished" until the counter is 0. **No spin** before sleeping; revisit with the samples (step 6).
     - `End()`: sets a stop flag, wakes all workers; they empty the queue, then exit; joined.
     - **No-nesting check: owner thread id.** `Init` stores `std::this_thread::get_id()`; `Submit`,
       `SubmitBackground`, `Wait` and `End` from any other thread log an error and refuse (one compare; also catches
       threads that are not our workers). Replaces the earlier "keep worker ids" idea.
     - **Web:** `ME_WEB` builds have no threads: `Init` with workers > 0 logs a warning and runs with 0 (inline), so
       a game's config still works there. `GetWorkerCount` then returns 0.
     - CMake: `find_package(Threads REQUIRED)` and link `Threads::Threads` to `Moksha_Shared`, except on web.
     - `SubmitBackground` still calls `Submit` (frame queue); its own queue comes in 4c. Apps keep passing 0 workers.
     - Tests (with 3 workers): many jobs all finish (atomic total); `ParallelFor` visits every index exactly once
       (atomic count per index); queue capacity 2 with 100 jobs all run (full → inline); `End` runs what is still
       queued; `Submit` from inside a job is refused; `Init` above the cap fails. `InitRejectsWorkersForNow` goes.
     - Docs: header comments, `moksha/shared/CLAUDE.md`; guide/cookbook only lose "inline for now" in 4d, when
       games actually get workers.
   - **4c. Background queue** (done 2026-12-17).
     - **Dedicated background threads** (replaces the shared-pool draft): `backgroundWorkerCount` threads take only
       background jobs; frame workers take only frame jobs. Frame work never loses a worker to a long job, and
       `workerCount = 0, backgroundWorkerCount = 1` is valid (frame jobs inline, saves off the main thread).
     - **`Init(const JobSystemSettings&)`** replaces `Init(workers, capacity)`. `class JobSystemSettings` (in
       `job_system.h`): `workerCount = 0`, `backgroundWorkerCount = 0`, `queueCapacity = MaxQueuedJobCount`,
       `backgroundQueueCapacity = MaxQueuedBackgroundJobCount`. Default settings = inline mode, safe everywhere.
       New constants: `MaxBackgroundJobWorkerCount = 4`, `MaxQueuedBackgroundJobCount = 64`. Errors: a count above
       its cap, or a pool with threads and queue capacity 0 → false. Web forces both counts to 0 (one warning).
     - Queues: a small private ring class used for both; one mutex; condition variables "frame work queued",
       "background work queued", "a job finished". Background threads notify "job finished" like frame workers.
     - `SubmitBackground`: same errors as `Submit` (null `fn`, no `Init`, not the owner thread → false). 0 background
       workers → runs inline, true. **Background queue full → false with a warning;** nothing runs and the caller
       keeps ownership of the context (4a rule), so it can retry next frame. Never runs a long job inline when full.
     - `Wait` helps only with the frame queue; waiting on a background counter sleeps until it is done.
     - `End`: stop flag, wake both pools; each empties its own queue, then exits; all joined.
     - Call sites: `ClientApp` and `ServerApp` pass default `JobSystemSettings` (0 and 0) until 4d.
     - Tests: a test-local helper builds settings; existing tests move to it. New (1 background worker): a background
       job runs off the caller's thread (records its thread id) and `Wait` on its counter returns; frame workers 0 +
       background 1 works; full background queue (capacity 1, first job held on a flag until released) → false and
       the context is untouched; `End` runs queued background jobs; fire-and-forget job frees its context on the
       thread; caps and zero capacity fail. Thread-dependent tests skipped on web.
     - Docs: header comments, cookbook "Background jobs" (full queue → false, retry; "no background threads, always
       on web" runs inline), `moksha/shared/CLAUDE.md`. Guide `jobs` line unchanged until 4d.
   - **4d. Config hook-up** (done 2026-12-17). First step where games actually run in parallel.
     - `AppConfig::jobWorkers` (`int32_t`, `-1` = auto) and `AppConfig::backgroundJobWorkers` (`uint32_t`, default 1).
       Windowed client default: auto. **Headless client default: 0** (`#if defined(ME_HEADLESS)` in `app_config.h`,
       like `debugOverlay`'s `NDEBUG` default): headless clients run many per machine (bots, load tests, the Pi).
     - Layers as for every `AppConfig` field: engine default, the game's `CreateGame`, `settings.ini`
       `[jobs] workers= backgroundWorkers=`, then the command line (`--workers=4 --backgroundWorkers=0`).
       `workers` accepts `auto`, `-1` or 0..`MaxJobWorkerCount`; `backgroundWorkers` 0..`MaxBackgroundJobWorkerCount`.
       Anything else: the usual "ignoring" warning, value unchanged.
     - **Auto** (`ME::Jobs::GetAutoWorkerCount()`, new `moksha/shared/jobs/job_config.h/.cpp`, shared by client and
       server): `std::thread::hardware_concurrency() - 1` (0 when it reports 0 or 1), capped at
       `Constants::MaxAutoJobWorkerCount` (8; a single locked queue gains little beyond it), and on `ME_IOS` /
       `ME_ANDROID` at `Constants::MaxAutoMobileJobWorkerCount` (3: big.LITTLE cores, heat, battery). Web: 0.
       Explicit values still go up to `MaxJobWorkerCount` (16).
     - The same file holds the shared parsing: `ParseJobWorkerCount(value, outCount)` (accepts `auto`), `ParseBackgroundJobWorkerCount` and
       `MakeJobSystemSettings(workers, backgroundWorkers)` (resolves auto, clamps to the caps with a warning, keeps default queue capacities).
     - `ClientApp`: `jobSystem.Init(MakeJobSystemSettings(config.jobWorkers, config.backgroundJobWorkers))`; logs the
       resulting counts once. **`ServerApp`: reads `[jobs]` from its `settings.ini`; default 0 frame workers,
       1 background** (servers may share a host). No command line or `CreateGame` layer on the server, like its port.
     - Tests (`tests/jobs/job_config_tests.cpp`): auto is within [0, cap]; parsing `auto`, `-1`, numbers, out of range
       and junk; `MakeJobSystemSettings` resolves auto and passes explicit counts through. (`AppConfig` has no tests: the
       test executable links only `Moksha_Shared`, which is why the parsing lives in the shared helper.)
     - Docs: `game_guide.md` (`jobs` line loses "inline for now"; `[jobs]` in the settings list; jobs now really run in
       parallel, so the data rules matter), `game_cookbook.md` (Jobs/ParallelFor text; a `settings.ini [jobs]` example,
       `CreateGame` override), `moksha/client/CLAUDE.md`, `moksha/server/CLAUDE.md`, `moksha/shared/CLAUDE.md`.
   - **4e. Verification** (code written 2026-12-17; checklist open). ThreadSanitizer is left out for now (see Later).
     - Fix: on web `MakeJobSystemSettings` returns 0 and 0 without a warning, so the default
       `backgroundJobWorkers = 1` does not make `Init` log "no threads on web" on every start. `Init` keeps that
       warning for explicit thread counts. Test: on web both counts are 0.
     - **Stress tests in the normal suite** (`tests/jobs/job_stress_tests.cpp`), sized to run well under a second in
       Debug so every run on every machine repeats them (races show up through repetition):
       - Many tiny jobs: rounds of ~1000 jobs, 8 workers + 2 background, frame queue capacity 16 (wraps the ring
         and takes the full → inline path), a fresh counter per round, totals checked.
       - Repeated `ParallelFor` (minChunk 1, so the most chunks) with per-index visit counts: each index once.
       - Init/End churn: repeated Init (4 workers, 1 background), a few jobs, End; totals checked.
       - Mixed frame + background jobs on one counter while `Wait` helps.
       On web they run inline (no threads) and still pass.
     - **No timings** in tests (Debug and shared machines make them noise); the `Wait` spin question waits for a
       real workload in step 6.
     - **Device checklist** (the user runs it; record date and result here):
       - [ ] Windows: tests run ~10 times in a row. (2026-12-17: full suite passes, stress tests included.)
       - [ ] Mac: tests several times; a sample with workers on.
       - [ ] Raspberry Pi (Linux ARM64, gcc): tests and the server build and run.
       - [ ] Android: a windowed sample logs `Jobs: 3 workers, 1 background workers` and runs normally.
       - [ ] iOS: same log line (3 workers) and runs normally.
       - [ ] Web: tests pass in node; a sample starts with no job warning.
     - Docs: mark 4e done in this file once the checklist is filled.
5. **Hook-up**: done early (2026-11-20): `ClientApp` (`Engine::jobs`) and `ServerApp` (`GetJobs()`) each own a
   `JobSystem` (default settings: no threads); guide and cookbook updated. Worker counts from the config: step 4d.
6. **Samples use the job system** (decided 2026-12-17; done in the `moksha_samples` repo, no engine change). The samples
   are the engine's test harness: they exercise `ParallelFor`, `Submit`/`Wait` and `SubmitBackground` + `IsDone`
   through the game-facing API only, following `game_guide.md` and the cookbook. Needs the engine with 4d/4e committed
   and pushed, and the samples' engine pin bumped. Anything awkward found there feeds back into the engine API.
   Measure there (`--workers=0` vs auto) to settle the `Wait` spin question.
7. **First engine user** (later, optional): pick one engine system whose loop is independent per element and
   measure it.

## Background jobs (part of step 4; decided 2026-12-06)
Long work that spans frames (map generation, saving, loading), kept apart from per-frame jobs.
- `SubmitBackground(fn, context, counter)` and `JobCounter::IsDone()` (reads the counter, never waits).
  - **Fire and forget:** `counter` = null. The job owns its context and frees it itself; the engine never does.
  - **Checked:** a counter that outlives the job (a member), polled with `IsDone` every frame or now and then
    (loading screen). `Wait` on it still works when the result is needed now.
- Two queues on separate threads (4c): frame workers take only frame jobs, `backgroundWorkers` dedicated threads take
  only background jobs. `Wait` helps only with frame jobs, so the main thread never picks up a long one.
- `End()` runs every queued job (background too) before stopping workers, so a save started before quitting
  completes. Game `End()` waits on its checked counters before deleting what those jobs use.
- **Config:** `AppConfig::jobWorkers` and `AppConfig::backgroundJobWorkers` (engine default 1); the game overrides in
  `CreateGame`, then `settings.ini` `[jobs] workers= backgroundWorkers=`, then the command line. `ClientApp` passes
  them to `JobSystem::Init`; `ServerApp` reads the same `[jobs]` keys from its `settings.ini`.
- **0 background workers (always on web):** `SubmitBackground` runs the job inline, like `Submit`; a long job freezes that frame, which is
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
- A ThreadSanitizer build (deferred from 4e, 2026-12-17): e.g. a `MOKSHA_SANITIZER` CMake option (none / thread /
  address / undefined) on `Moksha_Options`; run on the Mac (Apple clang). Raspberry Pi OS's 64-bit kernel likely
  gives too small an address space for TSan on ARM64; MSVC has no TSan.
- Whether `Wait` should spin briefly before sleeping: measure in the samples (step 6).

## Open questions
- ~~Who may submit~~ Decided 2026-12-06: **no nested jobs for now.** Only the thread that owns the `JobSystem` (the
  main thread) calls `Submit`, `SubmitBackground`, `Wait` and `ParallelFor`; a job never does. From 4b the
  `JobSystem` stores its owner's thread id at `Init` and logs an error (and refuses) when any other thread calls
  them, without a global or `thread_local`. Nesting can come later; it needs a worker that waits to help run queued jobs.
- ~~Should mobile cap workers lower~~ Decided 2026-12-17: auto caps at 3 on iOS and Android (step 4d).
- Determinism: results from `ParallelFor` must not depend on chunk order; anything reduced across chunks (sums,
  `FP_24_8` physics) needs per-chunk outputs combined in index order. Document this as a rule for game code.
