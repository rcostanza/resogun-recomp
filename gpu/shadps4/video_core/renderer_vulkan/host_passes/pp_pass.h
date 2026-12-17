//  SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
//  SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>

#include "common/types.h"
#include "video_core/renderer_vulkan/vk_common.h"

namespace Vulkan {
class Frame;
}

namespace Vulkan::HostPasses {

class PostProcessingPass {
public:
    struct Settings {
        float gamma = 1.0f;
        u32 hdr = 0;
        u32 srgb_input = 0;
        // resogun: x (0..1) of the main menu movie's left edge while it plays on a picture wider
        // than 16:9 (its right edge is 1 - menu_left), 0 when it does not: the post process pass
        // fills the sides beside the movie with its edge shade (post_process.frag).
        float menu_left = 0.0f;
        // resogun: that shade per side (left rgb, right rgb) in the frame's encoding, sampled
        // from presented frames (Presenter::SampleMenuShade): computing it per pixel in the
        // passes cost the menu its frame rate.
        std::array<float, 6> menu_shade{};
    };

    void Create(vk::Device device, vk::Format surface_format);

    void Render(vk::CommandBuffer cmdbuf, vk::ImageView input, vk::Extent2D input_size,
                Frame& output, Settings settings);

private:
    vk::UniquePipeline pipeline{};
    vk::UniquePipelineLayout pipeline_layout{};
    vk::UniqueDescriptorSetLayout desc_set_layout{};
    vk::UniqueSampler sampler{};
};

} // namespace Vulkan::HostPasses
