// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>

#include "core/libraries/videoout/buffer.h"
#include "video_core/renderer_vulkan/host_passes/pp_pass.h"
#include "video_core/renderer_vulkan/host_passes/rcas_pass.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_swapchain.h"
#include "video_core/texture_cache/texture_cache.h"

namespace Frontend {
class WindowSDL;
}

namespace AmdGpu {
struct Liverpool;
}

namespace Vulkan {

struct Frame {
    u32 width;
    u32 height;
    VmaAllocation allocation;
    vk::Image image;
    vk::ImageView image_view;
    vk::Fence present_done;
    vk::Semaphore ready_semaphore;
    u64 ready_tick;
    bool is_hdr{false};
    u8 id{};
    vk::Format format{}; ///< resogun: of `image` (screenshots)
};

enum SchedulerType {
    Draw,
    Present,
    CpuFlip,
};

class Rasterizer;

class Presenter {
public:
    Presenter(Frontend::WindowSDL& window, AmdGpu::Liverpool* liverpool);
    ~Presenter();

    HostPasses::PostProcessingPass::Settings& GetPPSettingsRef() {
        return pp_settings;
    }


    Frontend::WindowSDL& GetWindow() const {
        return window;
    }

    Rasterizer& GetRasterizer() const {
        return *rasterizer.get();
    }

    bool IsHDRSupported() const {
        return swapchain.HasHDR();
    }

    void SetHDR(bool enable) {
        if (!IsHDRSupported()) {
            return;
        }
        swapchain.SetHDR(enable);
        pp_settings.hdr = enable ? 1 : 0;
    }

    VideoCore::Image& RegisterVideoOutSurface(
        const Libraries::VideoOut::BufferAttributeGroup& attribute, VAddr cpu_address) {
        vo_buffers_addr.emplace_back(cpu_address);
        auto desc = VideoCore::TextureCache::ImageDesc{attribute, cpu_address};
        const auto image_id = texture_cache.FindImage(desc);
        auto& image = texture_cache.GetImage(image_id);
        image.usage.vo_surface = 1u;
        return image;
    }

    bool IsVideoOutSurface(const AmdGpu::ColorBuffer& color_buffer) const;

    Frame* PrepareFrame(const Libraries::VideoOut::BufferAttributeGroup& attribute,
                        VAddr cpu_address);

    Frame* PrepareBlankFrame(bool present_thread);

    void Present(Frame* frame, bool is_reusing_frame = false, bool is_game_frame = true);
    /// resogun: a black frame with the loading screen (ResogunOverlay::SetLoading) only.
    void PresentLoadingFrame();
    Frame* PrepareLastFrame();

private:
    // resogun: the main menu movie's side shades (left, right edge-column medians in the frame
    // encoding, sampled from presented frames by SampleMenuShade for the post process and RCAS
    // passes); held shared so the deferred readback that fills it outlives a frame.
    struct MenuShadeState {
        std::mutex mutex;
        std::array<std::array<float, 3>, 2> shade{};
        std::atomic_bool pending{false};
    };
    std::shared_ptr<MenuShadeState> menu_shade_state{std::make_shared<MenuShadeState>()};
    // resogun: the sample SampleMenuShade recorded into the pending submission (present
    // thread only); FinishMenuShadeSample hands it to the deferred read after that submission.
    VkBuffer menu_shade_buffer{};
    VmaAllocation menu_shade_allocation{};
    void* menu_shade_mapped{};
    u32 menu_shade_height{};
    vk::Format menu_shade_format{};
    bool menu_shade_recorded{};
    /// resogun: copies `frame`'s two movie-edge columns (layout TransferSrcOptimal, as
    /// SampleForSplash reads it) and stores their medians as the side shades once the GPU is
    /// done; skipped while a previous sample is in flight, the movie is not playing, or the
    /// picture is not wider than 16:9.
    void SampleMenuShade(vk::CommandBuffer cmdbuf, const Frame& frame);
    /// resogun: queues the deferred read of the sample SampleMenuShade recorded, after the
    /// submission carrying its copy (Present calls this right after that Flush).
    void FinishMenuShadeSample(Scheduler& scheduler);
    Frame* GetRenderFrame();

    void RecreateFrame(Frame* frame, u32 width, u32 height);

    void SetExpectedGameSize(s32 width, s32 height);

private:
    float expected_ratio{1920.0 / 1080.0f};
    u32 expected_frame_width{1920};
    u32 expected_frame_height{1080};

    Frontend::WindowSDL& window;
    Instance instance;
    HostPasses::PostProcessingPass::Settings pp_settings{};
    HostPasses::PostProcessingPass pp_pass;
    HostPasses::RcasPass rcas_pass; ///< resogun: sharpening (ResogunSettings::sharpening)
    AmdGpu::Liverpool* liverpool;
    Scheduler draw_scheduler;
    u64 previous_frame_tick = 0; ///< resogun: one frame in flight (PrepareFrame)
    Scheduler present_scheduler;
    Scheduler flip_scheduler;
    Swapchain swapchain;
    Runtime runtime;
    std::unique_ptr<Rasterizer> rasterizer;
    VideoCore::TextureCache& texture_cache;
    vk::UniqueCommandPool command_pool;
    std::vector<Frame> present_frames;
    std::queue<Frame*> free_queue;
    Frame* last_submit_frame;
    std::mutex free_mutex;
    std::condition_variable free_cv;
    std::condition_variable_any frame_cv;
    std::vector<VAddr> vo_buffers_addr;
};

} // namespace Vulkan
