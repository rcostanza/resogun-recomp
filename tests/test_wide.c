/* The non-16:9 resizing (src/runtime_game.c): which render targets widen or narrow, and the stubs that
 * runtime_game_widen puts in front of the engine's create functions, run on stand-ins with the
 * same prologues in an image-sized RWX buffer. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include "../src/runtime_game.c"

int resogun_frame_rate(void) { return 60; }
static int scene_height_stub=1080; /* render_resolution's scene height, set per scenario below */
int resogun_scene_height(void) { return scene_height_stub; }
void resogun_set_frame_rate(int rate) { (void)rate; }
int resogun_cheats(void) { return 0; }
int resogun_game_held(void) { return 0; }
int runtime_verbose(void) { return 0; }
void *runtime_low_map(size_t size, int prot) {
    (void)prot;
#ifdef _WIN32
    return VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
#else
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? NULL : p;
#endif
}

/* A stand-in create function: the engine's prologue, then returns `result` (89 c8: ecx, 89 d0:
 * edx) and unwinds as the real epilogue does. */
static void stand_in(unsigned char *at, unsigned char frame, unsigned char result) {
    const unsigned char code[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53,
                                  0x48, 0x83, 0xec, frame, 0x89, result, 0x48, 0x83, 0xc4, frame, 0x5b, 0x41,
                                  0x5c, 0x41, 0x5d, 0x41, 0x5e, 0x41, 0x5f, 0x5d, 0xc3};
    memcpy(at, code, sizeof code);
}

/* A stand-in camera setter: the engine's first 14 bytes, then returns fov + projection m5 as the
 * function sees them (addss xmm0, [rdx+0x14]; ret). */
static void camera_stand_in(unsigned char *at) {
    memcpy(at, camera_head, sizeof camera_head);
    const unsigned char tail[] = {0xf3, 0x0f, 0x58, 0x42, 0x14, 0xc3};
    memcpy(at + sizeof camera_head, tail, sizeof tail);
}
typedef float (ABI *SetCamera)(void *self, const float *view, const float *projection, float fov, float near_z,
                               float far_z, float aspect);
static int close_to(float a, float b) { return fabsf(a - b) < 1e-4f; }

typedef uint32_t (ABI *CreateTarget)(void *self, const char *name, uint32_t format, uint32_t width, uint32_t height, void *options);
typedef uint32_t (ABI *CreateDepth)(void *self, const char *name, uint32_t width, uint32_t height, uint32_t a, void *options);

/* A stand-in returning its height argument instead of its width (render targets: mov eax, r8d). */
static void stand_in_height(unsigned char *at, unsigned char frame) {
    const unsigned char code[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53,
                                  0x48, 0x83, 0xec, frame, 0x41, 0x8b, 0xc0, 0x48, 0x83, 0xc4, frame, 0x5b, 0x41,
                                  0x5c, 0x41, 0x5d, 0x41, 0x5e, 0x41, 0x5f, 0x5d, 0xc3};
    memcpy(at, code, sizeof code);
}

/* An image runtime_game_widen accepts: the size table, the three create stand-ins, the camera. */
static unsigned char *ready_image(size_t size, const uint32_t table[4]) {
    unsigned char *image = runtime_low_map(size, 0);
    assert(image);
    memset(image, 0xcc, size);
    memcpy(image + 0xa5d120, table, 4 * sizeof(uint32_t));
    stand_in(image + 0x476aa0, 0x28, 0xc8);
    stand_in(image + 0x478840, 0x18, 0xd0);
    stand_in(image + 0x478910, 0x18, 0xd0);
    camera_stand_in(image + 0x420bd0);
    return image;
}

int main(void) {
    /* 21:9 at 2560x1080: 5120 at 2160 lines, so x4/3. */
    assert(runtime_game_wide_width("mrt_albedo", 1920, 1080, 5120) == 2560);
    assert(runtime_game_wide_width("mrt_albedo", 1920, 2160, 5120) == 2560); /* checkerboard: half of 5120 */
    assert(runtime_game_wide_width("screen_tmp_b", 3840, 2160, 5120) == 5120);
    assert(runtime_game_wide_width("ssao_occlusion", 960, 540, 5120) == 1280);
    assert(runtime_game_wide_width("menu_overlay", 1920, 1080, 5040) == 2520); /* the pause menu */
    /* Not 16:9 or 8:9, the main menu's cards, or no widening at all. */
    assert(runtime_game_wide_width("bloom_1_2_target", 960, 544, 5120) == 960);
    assert(runtime_game_wide_width("shadow_array", 1024, 1024, 5120) == 1024);
    assert(runtime_game_wide_width("menu_slide_8", 1728, 972, 5120) == 1728);
    assert(runtime_game_wide_width("dummy_depth_xp_bar", 1728, 972, 5120) == 1728);
    assert(runtime_game_wide_width("mrt_albedo", 1920, 1080, 3840) == 1920);
    /* 16:10 at 2160 lines is 3456 pixels; its 1080p target is half. */
    assert(runtime_game_wide_width("mrt_albedo", 1920, 1080, 3456) == 1728);
    assert(runtime_game_wide_width("mrt_albedo", 1920, 2160, 3456) == 1728);
    assert(runtime_game_wide_width(NULL, 1920, 1080, 7680) == 3840); /* 32:9 */
    /* 3440x1440 (5168): widths stay even. */
    assert(runtime_game_wide_width("x", 960, 540, 5168) == 1292);
    /* 4:3 (2880): narrowed by 3/4, the checkerboard to 1440x2160. */
    assert(runtime_game_wide_width("mrt_albedo", 1920, 1080, 2880) == 1440);
    assert(runtime_game_wide_width("mrt_albedo", 1920, 2160, 2880) == 1440);
    assert(runtime_game_wide_width("ssao_occlusion", 960, 540, 2880) == 720);
    assert(runtime_game_wide_width("menu_slide_8", 1728, 972, 2880) == 1728);

    const size_t size = 0xa5d200;
    unsigned char *image = runtime_low_map(size, 0);
    assert(image);
    memset(image, 0xcc, size);
    /* Not eboot 01.10: nothing is touched. */
    assert(!runtime_game_widen(image, 5120));
    const uint32_t table[4] = {1920, 1080, 3840, 2160};
    memcpy(image + 0xa5d120, table, sizeof table);
    stand_in(image + 0x476aa0, 0x28, 0xc8);
    stand_in(image + 0x478840, 0x18, 0xd0);
    stand_in(image + 0x478910, 0x18, 0xd0);
    assert(!runtime_game_widen(image, 5120)); /* the camera setter is missing yet */
    camera_stand_in(image + 0x420bd0);
    assert(runtime_game_widen(image, 5120));
    const uint32_t *sizes = (const uint32_t *)(image + 0xa5d120);
    assert(sizes[0] == 2560 && sizes[1] == 1080 && sizes[2] == 5120 && sizes[3] == 2160);

    const CreateTarget target = (CreateTarget)(image + 0x476aa0);
    const CreateDepth depth = (CreateDepth)(image + 0x478840), depth_ex = (CreateDepth)(image + 0x478910);
    assert(target(NULL, "mrt_albedo", 0xfac00a, 1920, 1080, NULL) == 2560);
    assert(target(NULL, "menu_slide_1", 0xfac00a, 1728, 960, NULL) == 1728);
    assert(depth(NULL, "mrt_z", 1920, 1080, 1, NULL) == 2560);
    assert(depth_ex(NULL, "mrt_z", 1920, 2160, 1, NULL) == 2560);
    assert(depth(NULL, "dummy_depth", 1728, 960, 1, NULL) == 1728);

    /* The main menu's camera at 2560x1080 as the engine builds it (fov pi/4, aspect 64/27): the
     * setter gets the 16:9 vertical scale the same camera has at 1920x1080 (m5 4.02369) and the
     * fov that gives it with the engine's tan(fov/2)/sqrt(1+aspect); the caller's matrix stays. */
    const SetCamera camera = (SetCamera)(image + 0x420bd0);
    const float view[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float menu[16] = {1.86981f, 0, 0, 0, 0, 4.43215f, 0, 0, 0, 0, 1.07143f, 1, 0, 0, -21.42857f, 0};
    const float aspect = 5120.0f / 2160.0f, fov = 0.785398f;
    const float wide_fov = 2.0f * atanf(tanf(fov * 0.5f) * sqrtf((1.0f + aspect) / (1.0f + 16.0f / 9.0f)));
    assert(close_to(camera(NULL, view, menu, fov, 20, 300, aspect), wide_fov + 4.02369f));
    assert(menu[0] == 1.86981f && menu[5] == 4.43215f);
    /* Cameras of other shapes, and orthographic ones (w = 1), are left alone. */
    assert(close_to(camera(NULL, view, menu, fov, 20, 300, 1.0f), fov + 4.43215f));
    float ortho[16] = {1 / aspect, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -1, 1};
    assert(close_to(camera(NULL, view, ortho, 1.5708f, 1, 2, aspect), 1.5708f + 1.0f));

    /* 4:3 on a second image: the same camera at 1440x1080 (aspect 4/3, m5 sqrt(1+a)/tan(fov/2))
     * gets 16:9's horizontal scale instead, so it shows 16:9's width and more above and below:
     * m0 = 4.02369 * 9/16 and m5 = m0 * 4/3. */
    unsigned char *narrow = runtime_low_map(size, 0);
    assert(narrow);
    memset(narrow, 0xcc, size);
    memcpy(narrow + 0xa5d120, table, sizeof table);
    stand_in(narrow + 0x476aa0, 0x28, 0xc8);
    stand_in(narrow + 0x478840, 0x18, 0xd0);
    stand_in(narrow + 0x478910, 0x18, 0xd0);
    camera_stand_in(narrow + 0x420bd0);
    assert(runtime_game_widen(narrow, 2880));
    sizes = (const uint32_t *)(narrow + 0xa5d120);
    assert(sizes[0] == 1440 && sizes[2] == 2880);
    assert(((CreateTarget)(narrow + 0x476aa0))(NULL, "mrt_albedo", 0xfac00a, 1920, 1080, NULL) == 1440);
    assert(((CreateDepth)(narrow + 0x478910))(NULL, "mrt_z", 1920, 2160, 1, NULL) == 1440);
    const float a43 = 4.0f / 3.0f, m5_43 = sqrtf(1.0f + a43) / tanf(fov * 0.5f), m5_out = 4.02369f * 0.75f;
    float menu43[16] = {m5_43 / a43, 0, 0, 0, 0, m5_43, 0, 0, 0, 0, 1.07143f, 1, 0, 0, -21.42857f, 0};
    const float fov43 = 2.0f * atanf(tanf(fov * 0.5f) * m5_43 / m5_out);
    assert(close_to(((SetCamera)(narrow + 0x420bd0))(NULL, view, menu43, fov, 20, 300, a43), fov43 + m5_out));
    /* The screen's orthographic camera (x +-4/3, y +-1) zooms out to 16:9's width: m5 1 -> 0.75. */
    float ortho43[16] = {0.75f, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -1, 1};
    assert(close_to(((SetCamera)(narrow + 0x420bd0))(NULL, view, ortho43, 1.5708f, 1, 2, a43), 1.5708f + 0.75f));
    assert(ortho43[5] == 1.0f);

    /* 16:10 (3456x2160): the game narrows the scene to 1728x1080 and retains 16:9's width. */
    unsigned char *sixteen_ten = runtime_low_map(size, 0);
    assert(sixteen_ten);
    memset(sixteen_ten, 0xcc, size);
    memcpy(sixteen_ten + 0xa5d120, table, sizeof table);
    stand_in(sixteen_ten + 0x476aa0, 0x28, 0xc8);
    stand_in(sixteen_ten + 0x478840, 0x18, 0xd0);
    stand_in(sixteen_ten + 0x478910, 0x18, 0xd0);
    camera_stand_in(sixteen_ten + 0x420bd0);
    assert(runtime_game_widen(sixteen_ten, 3456));
    sizes = (const uint32_t *)(sixteen_ten + 0xa5d120);
    assert(sizes[0] == 1728 && sizes[2] == 3456);
    assert(((CreateTarget)(sixteen_ten + 0x476aa0))(NULL, "mrt_albedo", 0xfac00a, 1920, 1080, NULL) == 1728);
    const float a1610 = 16.0f / 10.0f;
    const float m5_1610 = sqrtf(1.0f + a1610) / tanf(fov * 0.5f);
    float menu1610[16] = {m5_1610 / a1610, 0, 0, 0, 0, m5_1610, 0, 0, 0, 0, 1.07143f, 1, 0, 0, -21.42857f, 0};
    const float scale1610 = fminf(sqrtf((1.0f + 16.0f / 9.0f) / (1.0f + a1610)),
                                  sqrtf((1.0f + 16.0f / 9.0f) / (1.0f + a1610)) * a1610 * 9.0f / 16.0f);
    const float fov1610 = 2.0f * atanf(tanf(fov * 0.5f) / scale1610);
    assert(close_to(((SetCamera)(sixteen_ten + 0x420bd0))(NULL, view, menu1610, fov, 20, 300, a1610),
                    fov1610 + m5_1610 * scale1610));

    /* 720p at 16:9: the table's rows and every scene target scale by 2/3 in both dimensions
     * (render targets' height in r8d, depth buffers' in ecx); the main menu's cards and the
     * shadow maps keep their size, the bloom pyramid scales with its padded heights
     * (960x544 -> 640x362). The camera is untouched: the picture is still 16:9. */
    scene_height_stub = 720;
    {
        unsigned char *img = ready_image(size, table);
        stand_in_height(img + 0x476aa0, 0x28); /* the target site returns its height here */
        stand_in(img + 0x478910, 0x18, 0xc8);  /* the depth site returns its height (ecx) here */
        assert(runtime_game_widen(img, 3840));
        sizes = (const uint32_t *)(img + 0xa5d120);
        assert(sizes[0] == 1280 && sizes[1] == 720 && sizes[2] == 2560 && sizes[3] == 1440);
        const CreateTarget target_h = (CreateTarget)(img + 0x476aa0);
        const CreateDepth depth_h = (CreateDepth)(img + 0x478910);
        assert(target_h(NULL, "mrt_albedo", 0xfac00a, 1920, 1080, NULL) == 720);
        assert(target_h(NULL, "bloom_1_2_target", 0xfac00a, 960, 544, NULL) == 362);
        assert(target_h(NULL, "menu_slide_8", 0xfac00a, 1728, 972, NULL) == 972);
        assert(depth_h(NULL, "mrt_z", 1920, 1080, 1, NULL) == 720);
        assert(depth_h(NULL, "bloom_1_2_target", 960, 544, 1, NULL) == 362);
        assert(((CreateDepth)(img + 0x478840))(NULL, "ssao_occlusion", 960, 540, 1, NULL) == 640);
        assert(((CreateDepth)(img + 0x478840))(NULL, "bloom_1_2_target", 960, 544, 1, NULL) == 640);
        assert(((CreateDepth)(img + 0x478840))(NULL, "shadow_array", 1024, 1024, 1, NULL) == 1024);
        float menu16[16] = {1.86981f, 0, 0, 0, 0, 4.02369f, 0, 0, 0, 0, 1.07143f, 1, 0, 0, -21.42857f, 0};
        assert(close_to(((SetCamera)(img + 0x420bd0))(NULL, view, menu16, fov, 20, 300, 3840.0f / 2160.0f),
                        fov + 4.02369f));
    }
    /* 480p at 16:9: 1920x1080 -> 854x480, the display row to match. */
    scene_height_stub = 480;
    {
        unsigned char *img = ready_image(size, table);
        assert(runtime_game_widen(img, 3840));
        sizes = (const uint32_t *)(img + 0xa5d120);
        assert(sizes[0] == 854 && sizes[1] == 480 && sizes[2] == 1708 && sizes[3] == 960);
        assert(((CreateTarget)(img + 0x476aa0))(NULL, "mrt_albedo", 0xfac00a, 1920, 1080, NULL) == 854);
        assert(((CreateDepth)(img + 0x478840))(NULL, "ssao_occlusion", 960, 540, 1, NULL) == 426);
    }
    /* 21:9 at 720p: widened to 2560x1080, then scaled to 1706x720, the table's row with it. */
    scene_height_stub = 720;
    {
        unsigned char *img = ready_image(size, table);
        assert(runtime_game_widen(img, 5120));
        sizes = (const uint32_t *)(img + 0xa5d120);
        assert(sizes[0] == 1706 && sizes[1] == 720 && sizes[2] == 3412 && sizes[3] == 1440);
        assert(((CreateTarget)(img + 0x476aa0))(NULL, "mrt_albedo", 0xfac00a, 1920, 1080, NULL) == 1706);
        assert(((CreateDepth)(img + 0x478840))(NULL, "ssao_occlusion", 960, 540, 1, NULL) == 854);
    }
    /* Auto at an exact base height (1280x800's 800 lines): the table and every scene target scale
     * by 800/1080, bloom included (960x544 -> 712x402). */
    scene_height_stub = 800;
    {
        unsigned char *img = ready_image(size, table);
        stand_in_height(img + 0x476aa0, 0x28);
        assert(runtime_game_widen(img, 3840));
        sizes = (const uint32_t *)(img + 0xa5d120);
        assert(sizes[0] == 1422 && sizes[1] == 800 && sizes[2] == 2844 && sizes[3] == 1600);
        assert(((CreateTarget)(img + 0x476aa0))(NULL, "mrt_albedo", 0xfac00a, 1920, 1080, NULL) == 800);
        assert(((CreateTarget)(img + 0x476aa0))(NULL, "bloom_1_2_target", 0xfac00a, 960, 544, NULL) == 402);
        assert(((CreateDepth)(img + 0x478840))(NULL, "ssao_occlusion", 960, 540, 1, NULL) == 712);
    }
    /* A target already created at the display size (sdr2hdr_tmp for video, sized from the patched
     * table) is not scaled again: at 1440 lines it stays 2560x1440 (not 3414x1920, which cropped
     * the intro), at 720 lines 1280x720 (not 854x480). */
    scene_height_stub = 1440;
    {
        unsigned char *img = ready_image(size, table);
        assert(runtime_game_widen(img, 3840));
        assert(((CreateTarget)(img + 0x476aa0))(NULL, "sdr2hdr_tmp", 0xfac00a, 2560, 1440, NULL) == 2560);
    }
    scene_height_stub = 720;
    {
        unsigned char *img = ready_image(size, table);
        stand_in_height(img + 0x476aa0, 0x28);
        assert(runtime_game_widen(img, 3840));
        assert(((CreateTarget)(img + 0x476aa0))(NULL, "sdr2hdr_tmp", 0xfac00a, 1280, 720, NULL) == 720);
    }
    /* Auto at an exact base height above the native scene (1440 lines): the table and targets
     * scale up by 4/3 (the Pro row twice the base row, unused in base mode). */
    scene_height_stub = 1440;
    {
        unsigned char *img = ready_image(size, table);
        stand_in_height(img + 0x476aa0, 0x28);
        assert(runtime_game_widen(img, 3840));
        sizes = (const uint32_t *)(img + 0xa5d120);
        assert(sizes[0] == 2560 && sizes[1] == 1440 && sizes[2] == 5120 && sizes[3] == 2880);
        assert(((CreateTarget)(img + 0x476aa0))(NULL, "mrt_albedo", 0xfac00a, 1920, 1080, NULL) == 1440);
        assert(((CreateDepth)(img + 0x478840))(NULL, "ssao_occlusion", 960, 540, 1, NULL) == 1280);
    }
    /* A scene height over 2160 is clamped back to the native scene. */
    scene_height_stub = 3000;
    {
        unsigned char *img = ready_image(size, table);
        assert(runtime_game_widen(img, 3840));
        sizes = (const uint32_t *)(img + 0xa5d120);
        assert(sizes[0] == 1920 && sizes[1] == 1080 && sizes[2] == 3840 && sizes[3] == 2160);
    }
    scene_height_stub = 1080;
    puts("wide: ok");
    return 0;
}
