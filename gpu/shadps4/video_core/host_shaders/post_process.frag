// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#version 450

layout (location = 0) in vec2 uv;
layout (location = 0) out vec4 color;

layout (binding = 0) uniform sampler2D texSampler;

layout (push_constant) uniform settings {
    float gamma;
    bool hdr;
    bool srgb_input;
    float menu_left; // resogun: main menu movie's left edge on a wider picture, 0 = off
    float menu_shade[6]; // resogun: its edge shade per side (left rgb, right rgb), encoded
} pp;

const float cutoff = 0.0031308, a = 1.055, b = 0.055, d = 12.92;
vec3 gamma(vec3 rgb) {
    return mix(
        a * pow(rgb, vec3(1.0 / (2.4 + 1.0 - pp.gamma))) - b,
        d * rgb / pp.gamma,
        lessThan(rgb, vec3(cutoff))
    );
}

// Exact inverse of gamma() at unit gamma, for buffers that are sRGB encoded but must be sampled
// through a UNORM view because Vulkan has no sRGB variant of the 10-bit format.
vec3 degamma(vec3 rgb) {
    return mix(
        pow(max(rgb + b, 0.0) / a, vec3(2.4)),
        rgb / d,
        lessThan(rgb, vec3(d * cutoff))
    );
}

vec4 fetch(vec2 at) {
    vec4 c = texture(texSampler, at);
    if (pp.srgb_input && !pp.hdr) c.rgb = degamma(c.rgb);
    return c;
}

// resogun: a frame larger than the output (render_resolution=4k on a smaller screen) is
// filtered down over each output pixel's whole footprint: a grid of up to 4x4 bilinear taps spread
// across it, averaged in linear light. One bilinear tap reads only 2x2 texels, so at 4K -> 1440p
// (1.5 texels per pixel) it skipped texels and edges shimmered. At or below 1:1 it is one tap.
void main() {
    vec2 footprint = fwidth(uv) * vec2(textureSize(texSampler, 0));
    ivec2 taps = ivec2(clamp(ceil(footprint - 0.01), vec2(1.0), vec2(4.0)));
    vec2 step_uv = fwidth(uv) / vec2(taps);
    vec4 color_linear = vec4(0.0);
    for (int y = 0; y < taps.y; ++y) {
        for (int x = 0; x < taps.x; ++x) {
            color_linear += fetch(uv + (vec2(x, y) + 0.5 - vec2(taps) * 0.5) * step_uv);
        }
    }
    color_linear /= float(taps.x * taps.y);
    // resogun: on a wider-than-16:9 picture the main menu's background movie (video/menu.mp4,
    // 16:9) covers only the middle, between x = pp.menu_left and 1 - pp.menu_left (the presenter
    // sets menu_left while the movie plays); beside it the frame is the clear colour (black),
    // apart from the movie's own texels leaking past its edge through this pass's filtering.
    // Draw the sides over that with the movie's edge shade (menu_shade, sampled from presented
    // frames by the presenter: their edge columns' median, in this frame's encoding).
    // Nothing else is drawn beside the movie (the menus stay within its bounds), so the whole
    // side goes.
    if (pp.menu_left > 0.0) {
        const float right = 1.0 - pp.menu_left;
        if (uv.x < pp.menu_left || uv.x > right) {
            const int side = uv.x < pp.menu_left ? 0 : 3;
            const vec3 shade = vec3(pp.menu_shade[side], pp.menu_shade[side + 1], pp.menu_shade[side + 2]);
            color_linear.rgb = pp.hdr ? shade : degamma(shade);
        }
    }
    if (pp.hdr) {
        color = color_linear;
    } else {
        color = vec4(gamma(color_linear.rgb), color_linear.a);
    }
}
