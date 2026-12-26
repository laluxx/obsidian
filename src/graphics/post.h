/// post — lens, atmosphere and tone mapping between the scene and the screen
#pragma once
#include "autofocus.h"
#include "context.h"

/// Public interface

/* Materials render radiance into this format, encoded by scene_color.glsl. */
#define OBS_SCENE_COLOR_FORMAT VK_FORMAT_R16G16B16A16_SFLOAT

typedef struct {
  bool enabled;
  float focus_distance; /* metres from the camera to the sharp plane */
  float aperture;       /* lens opening in metres; larger blurs more */
  float max_blur;       /* radius limit as a fraction of image height */
} ObsDofSettings;

#define OBS_DOF_SETTINGS_DEFAULT                                               \
  ((ObsDofSettings){.focus_distance = 4.0f, .aperture = 0.02f, .max_blur = 0.022f})

typedef enum { OBS_TONE_ACES = 0, OBS_TONE_AGX } ObsToneCurve;

/* The defaults reproduce plain ACES output; everything else is opt-in. */
typedef struct {
  ObsToneCurve curve;
  float exposure;      /* multiplies scene light; 1 is neutral */
  bool auto_exposure;  /* adapt like an eye, on top of `exposure` */
  float saturation;    /* AgX only */
  float bloom;         /* 0..1 share of light scattered by the lens */
  float vignette, grain;
  float occlusion;     /* 0..1 strength of screen-space ambient occlusion */
  float shafts;        /* brightness of sunlit air */
  float air_density;   /* per metre, for shafts */
  float haze[3];       /* radiance that distance fades towards */
  float haze_density;  /* per metre */
  float paint;         /* 0 a photograph .. 1 brush strokes */
  float toning;        /* 0..1: how far tones lean to the next two */
  float dark[3], bright[3]; /* for shadows and lights; grey leans nowhere */
} ObsPostSettings;

#define OBS_POST_SETTINGS_DEFAULT                                              \
  ((ObsPostSettings){.exposure = 1.0f, .saturation = 1.0f, .air_density = 0.012f})

extern ObsDofSettings dofSettings;
extern ObsPostSettings postSettings;

/* Sound one can see: waves that leave a few points of one room and bend the
 * light behind them. Each frame anew; NULL, or a `seen` of 0, for still air. */
#define OBS_WAVE_RAYS 256
#define OBS_WAVE_LINE 512
typedef struct {
  float at[4][4];        /* sources and their echoes; w = how loud */
  float low[3], high[3]; /* the room; outside of it nothing happens */
  float seen, part;      /* how much; steps since the newest set out */
  float ray[OBS_WAVE_RAYS][2], line[OBS_WAVE_LINE]; /* as in slow.h */
} ObsWaves;
void obs_post_set_waves(const ObsWaves *waves);

/* A bent pane of frosted glass over the picture, under the interface. Pixels
 * from the bottom left. NULL for none. */
typedef struct {
  float middle[2], half[2];
  float bend, lean;   /* taller towards its sides; one side higher than the other */
  float shown, clock, corner;
  int style;          /* clear, and drawn as in xray.glsl; 0 frosted */
} ObsGlassPane;
void obs_post_set_glass(const ObsGlassPane *pane);

/* Lets automatic exposure settle over time; without it, it holds still. */
void obs_post_advance(float delta_time);

/* Distance along the view, in metres, at each point of obs_focus_point(), a
 * few frames late. False until there is something to report. */
bool obs_post_focus_distances(float distance[OBS_FOCUS_POINTS]);

/// Renderer hooks

void obs_post_pipeline_create(VulkanContext *ctx);
void obs_post_pipeline_destroy(VulkanContext *ctx);
/* Needs the window's depth and transmission images. */
bool obs_post_window_create(VulkanContext *ctx, ObsWindow *w);
void obs_post_window_destroy(VulkanContext *ctx, ObsWindow *w);
void obs_post_shutdown(VulkanContext *ctx);

VkImage obs_post_scene_image(const ObsWindow *w, uint32_t frame);
/* The picture without focus or lens, blurred twice as wide with each of so many
 * mip levels, as a frame slot left it; 0 when nothing blurred it. */
uint32_t obs_post_blurred(const ObsWindow *w, uint32_t frame, VkImageView *view);
VkSampler obs_post_sampler(void);
VkImageView obs_post_scene_view(const ObsWindow *w, uint32_t frame);

/* Depth of the outlined meshes alone. Draw into it, or leave it, before
 * recording; false from obs_post_selection_begin() means it is unavailable. */
bool obs_post_selection_begin(VulkanContext *ctx, ObsWindow *w,
                              VkCommandBuffer cmd);
void obs_post_selection_end(ObsWindow *w, VkCommandBuffer cmd);

/* The looks that were wanted, side by side as look.h says; NULL before any. */
struct Texture2D *obs_post_small_looks(void);

/* Expects the scene and depth images in attachment layouts, and the swapchain
 * image untouched since it was acquired. Leaves the depth image and the
 * swapchain colour (all samples) ready for the interface pass. */
void obs_post_record(VulkanContext *ctx, ObsWindow *w, VkCommandBuffer cmd,
                     uint32_t image_index);
