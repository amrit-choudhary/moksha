/**
 * List of game constants.
 */

#pragma once

#include <cstddef>
#include <cstdint>

namespace ME {
namespace Constants {

// Renderer constants
constexpr size_t FramesInFlight = 2;  // frames the CPU may record while the GPU still works on earlier ones

// Scene constants
constexpr size_t MaxMeshCount = 128;
constexpr size_t MaxQuadCount = 8;
constexpr size_t MaxTextureCount = 128;
constexpr size_t MaxSpriteTextureCount = 128;
constexpr size_t MaxTextureAtlasPropertiesCount = 128;
constexpr size_t MaxShaderCount = 128;
constexpr size_t MaxMaterialCount = 128;
constexpr size_t MaxSamplerCount = 16;
constexpr size_t MaxTransformCount = 1'000;
constexpr size_t MaxMeshRendererCount = 1'000;

constexpr size_t MaxSpriteTransformCount = 1'000;
constexpr size_t MaxSpriteRendererCount = 1'000;

constexpr size_t MaxInstancedSpriteTransformCount = 100'000;
constexpr size_t MaxInstancedSpriteRendererCount = 100'000;
constexpr size_t MaxSpriteInstanceDataCount = 100'000;

constexpr size_t MaxUISpriteTransformCount = 10'000;
constexpr size_t MaxUISpriteRendererCount = 10'000;
constexpr size_t MaxUISpriteInstanceDataCount = 10'000;

constexpr size_t MaxTextTransformsCount = 1'000;
constexpr size_t MaxTextRendererCount = 1'000;
constexpr size_t MaxTextInstanceDataCount = 10'000;

// UI element tree constants
constexpr size_t MaxUIElementCount = 512;       // total UIElement instances registered at once
constexpr size_t MaxUIChildrenPerElement = 16;  // fixed children array size per UIElement

// Debug system constants
constexpr size_t MaxDebugSlotCount = 16;     // persistent, index-addressed debug text rows
constexpr size_t MaxDebugLogLineCount = 16;  // transient, time-limited debug text rows

constexpr size_t MaxConstantBuffersCount = 256;
constexpr size_t MaxDescriptorsOnDescriptorHeap = 4096;

// Physics constants
constexpr size_t MaxStaticColliderCount = 100'000;
constexpr size_t MaxDynamicColliderCount = 100'000;
constexpr size_t MaxPhysicsLayerCount = 16;

// Animation constants
constexpr size_t AnimGameFrameRate = 60;
constexpr size_t MaxSpriteAnimClipsOnAnimator = 8;

// Audio constants
constexpr size_t MaxSimultaneousSounds = 32;
constexpr size_t MaxAudioSources = 64;
constexpr size_t MaxAudioListeners = 4;
constexpr size_t MaxLoadedSFXCount = 64;
constexpr size_t MaxLoadedMusicCount = 16;

// Timer constants
constexpr size_t MaxTimerCount = 256;  // simultaneously scheduled timers per TimerManager

// Job constants
constexpr uint32_t MaxQueuedJobCount = 1'024;         // jobs waiting for a worker at once, per JobSystem
constexpr uint32_t MaxParallelForChunkCount = 64;     // chunks one ParallelFor splits its range into, at most
constexpr uint32_t MaxJobWorkerCount = 16;            // frame worker threads per JobSystem
constexpr uint32_t MaxBackgroundJobWorkerCount = 4;   // background threads per JobSystem
constexpr uint32_t MaxQueuedBackgroundJobCount = 64;  // background jobs waiting at once, per JobSystem
constexpr uint32_t MaxAutoJobWorkerCount = 8;         // frame workers "auto" picks, at most
constexpr uint32_t MaxAutoMobileJobWorkerCount = 3;   // frame workers "auto" picks on iOS and Android, at most

// Server constants
constexpr size_t MaxServerClients = 255;  // connected clients per GameServer; client IDs are one byte

}  // namespace Constants
}  // namespace ME
