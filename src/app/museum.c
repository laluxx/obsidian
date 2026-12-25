/// museum — walkable showcase of the engine's features
#include "museum.h"
#include "museum_build.h"
#include "museum_hall.h"
#include "shatter.h"
#include "museum_matter.h"
#include "museum_panel.h"
#include "museum_sound.h"

#include "animation_editor.h"
#include "camera.h"
#include "character.h"
#include "context.h"
#include "editor.h"
#include "editor_frames.h"
#include "gltf_loader.h"
#include "grass.h"
#include "physics.h"
#include "post.h"
#include "renderer.h"
#include "authored.h"
#include "scene.h"
#include "scene_buffers.h"
#include "vulkan_setup.h"
#include "window.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The pavilion runs north (-z) from its entrance at z = 2, open to the east,
 * where a timber deck steps down to the meadow. A second wing lies west, and
 * two rooms, for objects and for the workshop, close it off to the north. */
#define HALL_WEST -8.0f
#define HALL_EAST 8.0f
#define HALL_SOUTH 2.0f
#define HALL_NORTH -28.0f
#define WING_WEST -21.0f
#define ANNEX_NORTH -45.0f
#define WING_SOUTH -9.0f
#define WALL 0.32f
#define CEILING 4.2f
#define DECK_EAST 12.4f
#define DECK_TOP -0.16f
#define MEADOW -0.64f

#define BLADE_HEIGHT 0.42f
#define BLADE_WIDTH 0.011f
#define VISITOR_REACH 0.75f
#define FIELD_CELL 0.5f
#define FIELD_NX 177u
#define FIELD_NZ 177u
#define FIELD_WEST -36.0f
#define FIELD_NORTH -58.0f

#define BALLS 16
#define CRATES 10
#define DOMINOES 26
#define BARS 8
#define LAMPS 11
#define LIGHTS 8 /* what the shader takes; the nearest are chosen */
#define GLOWS 5
#define LOOK_LIMIT 88.0f

static const float WIND_WAY[2] = {-0.8f, 0.45f};

/// Exhibits

typedef struct {
  const char *title, *note;
  float x, z;
  float plinth;     /* pedestal height; 0 stands on the floor */
  float footprint;  /* pedestal width and depth */
  const char *path; /* NULL when the exhibit is built below */
  float yaw;        /* degrees */
  float height;     /* fitted height in metres; negative is a plain scale */
  float facing;     /* side its visitors stand on: 0 is +x, 90 is +z */
  ObsSurface feels; /* what no texture tells: that a shoe is soft */
} Exhibit;

typedef enum {
  /* Hall one: surfaces */
  CHART, AVOCADO, CORSET, SHOE, LENS, CLOCK,
  /* Hall two: light */
  DRAGON, PRISM, CHESS, AMBER,
  /* Hall three: motion */
  FOX, WALKER, SPHERE, LOOSE,
  /* Hall four: sound */
  FLOORS, CHIMES, ORBIT,
  /* Hall five: matter */
  GLOW, WAVES, PRISMS, LAB, DOMINO,
  /* Hall six: objects */
  BOOMBOX, BOTTLE, CAMERA, FISH, WATCH, TOYCAR, CONCEPT, TEACUP, CHAIR, SOFA, OPAL,
  BARN, FRIDGE,
  /* Hall seven: workshop */
  GARAGE, RAISED, PROPS, COALS, PLANT, SKELETONS, FIGURE,
  /* Meadow */
  WIND, LANTERN, SCULPTURE,
  /* Hall eight: force */
  ARENA, BOTTLES, CRUSHER, WEIGHTS,
  EXHIBIT_COUNT
} ExhibitId;

#define GLTF "./assets/gltf/"
#define LOCAL "./assets/new/" /* only on machines that have them */
static const Exhibit EXHIBITS[EXHIBIT_COUNT] = {
    [CHART] = {"Metal and roughness", "Image-based lighting across the whole range",
               -7.6f, -4.6f, 0, 0, NULL, 0, 0, 0},
    [AVOCADO] = {"Avocado", "Textures against bare clay", -3.2f, -2.9f, 1.05f,
                 0.55f, GLTF "Avocado.glb", 25.0f, 0.42f, 90, OBS_SURFACE_WOOD},
    [CORSET] = {"Corset", "Every thread is a normal map", 0.6f, -5.6f, 0.95f, 0.6f,
                GLTF "Corset.glb", 0.0f, 0.75f, 90},
    [SHOE] = {"Shoe", "One mesh, three materials", 4.6f, -3.2f, 1.05f, 0.6f,
              GLTF "MaterialsVariantsShoe.glb", -30.0f, 0.24f, 90, OBS_SURFACE_CARPET},
    [LENS] = {"The lens", "Switch off parts of the camera, one at a time", -2.2f,
              -0.2f, 0, 0, NULL, 0, 0, 90},
    [CLOCK] = {"The sun", "Shadows, sky and air follow it", 3.0f, -0.2f, 0, 0, NULL,
               0, 0, 90},
    [DRAGON] = {"Dragon", "Light tinted by depth, or only by its surface", -5.4f,
                -13.9f, 0.9f, 1.0f, GLTF "DragonAttenuation.glb", 90.0f, 0.95f, 0},
    [PRISM] = {"Prism dragon", "Dispersion splits refracted light", -5.4f, -16.5f,
               0.9f, 1.0f, GLTF "DragonDispersion.glb", 90.0f, 0.95f, 0},
    [CHESS] = {"A beautiful game", "Contact-hardening shadows, 32 pieces", 1.0f,
               -13.8f, 0.72f, 1.7f, GLTF "ABeautifulGame/glTF/ABeautifulGame.gltf",
               20.0f, 0.36f, 90},
    [AMBER] = {"Mosquito in amber", "Refraction around a trapped detail", 5.5f,
               -12.4f, 1.15f, 0.5f,
               GLTF "MosquitoInAmber/glTF-Binary/MosquitoInAmber.glb", -90.0f, 0.34f,
               180},
    [FOX] = {"Fox", "Skinned on the GPU, gaits blended", -5.2f, -21.2f, 0.25f, 1.9f,
             GLTF "Fox.glb", 60.0f, -0.0105f, 0},
    [WALKER] = {"Walker", "Time is a dial", -5.2f, -25.6f, 0.25f, 1.4f,
                GLTF "CesiumMan.glb", 90.0f, -1.0f, 0},
    [SPHERE] = {"Morphing sphere", "Blend-shape targets", -1.2f, -25.6f, 1.0f, 0.6f,
                GLTF "AnimatedMorphSphere.glb", 0.0f, 0.5f, 90},
    [LOOSE] = {"Loose bodies", "Walk into them, or throw a ball", 3.4f, -23.4f, 0, 0,
               NULL, 0, 0, 90},
    [FLOORS] = {"Seven floors", "Footsteps computed from what is underfoot", -14.0f,
                -10.9f, 0, 0, NULL, 0, 0, 90},
    [CHIMES] = {"Chimes", "Click a bar, or hit it with a ball", -16.4f, -18.35f, 0,
                0, NULL, 0, 0, 90},
    [ORBIT] = {"A sound in the room", "Close your eyes and follow it", -15.4f, -15.0f,
               0, 0, NULL, 0, 0, 0},
    [GLOW] = {"Emission", "Each lamp is twice as bright as the last", -20.5f, -23.4f,
              0, 0, NULL, 0, 0, 0},
    [WAVES] = {"Morph stress", "Eight targets on one mesh", -18.0f, -26.4f, 0.85f,
               1.5f, GLTF "MorphStressTest.glb", 0.0f, 0.22f, 90},
    [PRISMS] = {"Prisms", "Rising index of refraction and dispersion", -14.6f, -26.4f,
                0.95f, 1.2f, GLTF "DispersionTest.glb", 0.0f, 0.62f, 90},
    [LAB] = {"Material lab", "Mix your own", -10.8f, -26.2f, 0.75f, 0.9f, NULL, 0, 0,
             90},
    [DOMINO] = {"Dominoes", "Rigid bodies, one push", -15.2f, -22.4f, 0, 0, NULL, 0, 0,
                0},
    [BOOMBOX] = {"Boom box", "It really plays, and its sound stays where it is", -5.6f,
                 -32.4f, 1.0f, 0.6f, GLTF "BoomBox.glb", 0.0f, 0.42f, 90},
    [BOTTLE] = {"Water bottle", "Struck steel, computed from its texture", -2.9f, -32.4f,
                1.05f, 0.5f, GLTF "WaterBottle.glb", 0.0f, 0.42f, 90},
    [CAMERA] = {"Antique camera", "Hold still, please", -0.1f, -32.4f, 0.4f, 1.0f,
                GLTF "AntiqueCamera.glb", 0.0f, 1.45f, 90, OBS_SURFACE_WOOD},
    [FISH] = {"Barramundi", "Scales are roughness, not geometry", 2.7f, -32.4f, 1.05f,
              0.6f, GLTF "BarramundiFish.glb", 90.0f, 0.36f, 90, OBS_SURFACE_CARPET},
    [WATCH] = {"Chronograph", "Four editions, and it keeps time", -5.6f, -37.6f, 1.05f,
               0.5f, GLTF "ChronographWatch.glb", 0.0f, 0.42f, 90},
    [TOYCAR] = {"Toy car", "Worn paint over metal", -2.9f, -37.6f, 1.0f, 0.75f,
                GLTF "ToyCar.glb", 30.0f, 0.24f, 90, OBS_SURFACE_METAL},
    [CONCEPT] = {"Concept car", "Two hundred thousand triangles, three paints", 1.2f,
                 -37.4f, 0.35f, 2.5f, GLTF "CarConcept.glb", 60.0f, 0.62f, 90,
                 OBS_SURFACE_METAL},
    [TEACUP] = {"Teacup", "Porcelain; tap it", 5.2f, -36.6f, 1.05f, 0.5f,
                GLTF "DiffuseTransmissionTeacup.glb", 30.0f, 0.16f, 90},
    [CHAIR] = {"Velvet chair", "Cloth, brushed two ways", -5.8f, -42.9f, 0.12f, 1.3f,
               GLTF "SheenChair.glb", 20.0f, 0.80f, 90, OBS_SURFACE_CARPET},
    [SOFA] = {"Sofa", "Five fabrics on one frame", -2.4f, -43.2f, 0.12f, 2.6f,
              GLTF "GlamVelvetSofa.glb", 0.0f, 0.80f, 90, OBS_SURFACE_CARPET},
    [OPAL] = {"Opal lamp", "Clear glass inside clear glass", 0.7f, -43.2f, 0.9f, 0.6f,
              GLTF "IridescenceLamp.glb", 0.0f, 0.60f, 90},
    [BARN] = {"Barn lamp", "A filament behind glass", 2.8f, -43.2f, 0.95f, 0.6f,
              GLTF "AnisotropyBarnLamp.glb", 0.0f, 0.48f, 90, OBS_SURFACE_METAL},
    [FRIDGE] = {"Refrigerator", "Glass, bottles and a door that opens", 5.7f, -43.8f, 0.06f,
                1.2f, GLTF "CommercialRefrigerator.glb", 0.0f, 2.15f, 90,
                OBS_SURFACE_METAL},
    [GARAGE] = {"Cutter", "Rust, scrap and three coats of paint", -15.6f, -37.2f, 0, 0,
                LOCAL "cutter-low.glb", 0.0f, -1.0f, 90, OBS_SURFACE_METAL},
    [RAISED] = {"Cutter, raised", "The same car, from below", -15.6f, -37.2f, 0, 0,
                LOCAL "cutter-high.glb", 0.0f, -1.0f, 90, OBS_SURFACE_METAL},
    [PROPS] = {"Workshop", "Paint, gas and spare wheels", -15.6f, -37.2f, 0, 0,
               LOCAL "garage-props.glb", 0.0f, -1.0f, 90, OBS_SURFACE_METAL},
    [COALS] = {"Pot of coals", "Copper, lit from the inside", -9.9f, -36.4f, 0.85f, 0.7f,
               GLTF "PotOfCoals.glb", 0.0f, 0.38f, 180, OBS_SURFACE_METAL},
    [PLANT] = {"Fireflies", "Three small paths around one plant", -19.8f, -31.2f, 0.7f,
               0.9f, GLTF "DiffuseTransmissionPlant.glb", 0.0f, 0.95f, 0,
               OBS_SURFACE_CARPET},
    [SKELETONS] = {"Skeletons in skeletons", "One rig, instanced over and over", -19.6f,
                   -43.2f, 0.3f, 1.4f, GLTF "RecursiveSkeletons.glb", 0.0f, 0.62f, 90},
    [FIGURE] = {"Rigged figure", "Nineteen joints", -10.2f, -43.2f, 0.3f, 1.2f,
                GLTF "RiggedFigure.glb", 0.0f, 1.7f, 90},
    [WIND] = {"Meadow", "Grown on the GPU, blade by blade", 12.1f, -1.4f, 0, 0, NULL, 0,
              0, 180},
    [LANTERN] = {"Lantern", "Physically based wood, metal and flame", 17.2f, -5.4f, 0,
                 0, GLTF "Lantern.glb", -90.0f, 2.9f, 180},
    [SCULPTURE] = {"Distance field", "Raymarched shapes melting together", 22.0f,
                   -19.0f, 0, 0, NULL, 0, 0, 90},
    [ARENA] = {"Breaking point", "Throw something: glass, china, timber, stone, and one that never gives",
               -15.1f, 5.6f, 0, 0, NULL, 0, 0, 270},
    [BOTTLES] = {"Bottles", "Take one out, carry it, and do not let it fall", -18.9f, -1.3f, 0, 0,
                 NULL, 0, 0, 90},
    [CRUSHER] = {"Under pressure", "Four hundred tonnes, applied slowly", -11.35f, -1.3f, 0, 0, NULL,
               0, 0, 90},
    [WEIGHTS] = {"How much can it carry", "Six millimetres of glass, twenty kilograms at a time",
                 -15.6f, 10.9f, 0, 0, NULL, 0, 0, 270},
};

typedef struct { float position[3]; float reach; } Spot;

typedef enum { FOCUS_AUTO, FOCUS_MANUAL, FOCUS_OFF } FocusMode;

/* An exhibit that came from a file, and what its buttons do to it. */
typedef struct {
  int32_t instance; /* -1 when missing */
  size_t first_mesh;
  mat4 left;        /* where editing began */
  void *body;       /* its static collider */
  mat4 rest;
  float center[3];
  float turn, turning, spin; /* degrees, eased and wanted degrees per second */
  float speed, pace;         /* of its clip: wanted and eased */
  bool once;                 /* stop where the clip began */
  ObsGltfVariants *variants;
  int choice;
} Stage;

typedef struct {
  size_t mesh;
  float size, speed[3], quiet;
  bool moving;
} Body;

static struct {
  bool ready;
  Font *title_font, *note_font, *wall_font;
  ObsCharacter *visitor;
  float yaw, pitch;
  float clock, wall_clock;
  Spot spots[EXHIBIT_COUNT];
  Stage stages[EXHIBIT_COUNT];
  int32_t caption;
  float caption_alpha, hint_alpha;

  float focus; /* dioptres, which is how lenses and eyes move evenly */
  FocusMode focus_mode;
  float focus_wanted, focus_shown;
  ObsAutofocus lens_motor;
  float aperture, restless; /* as wanted; how fast the picture is moving */
  int hovered;
  float hover_alpha;

  Body bodies[BALLS + CRATES + 3 + DOMINOES];
  size_t body_count, balls, crates, dominoes;
  float crate_home[CRATES][3], domino_home[DOMINOES][4];
  uint32_t next_ball;
  bool light_gravity;
  float flash, embers;  /* light of the camera and of the coals */
  bool bare, music, engine, filament, blowing;
  size_t filament_mesh, coal_mesh;
  float rev;

  size_t chart[21], glows[GLOWS], lamps[LAMPS], lab, orbit_ball, lantern_mesh;
  int chart_palette, lab_color;
  bool lab_metal, lab_glass, glow_pulse, lamp_on, orbiting, clay;
  float lab_roughness, glow_clock, orbit_angle, flame;

  struct {
    size_t mesh;
    float at[3], hz, swing, swing_speed, rest;
  } bars[BARS];
  ObsSurface bar_material;
  float tune;  /* seconds into the melody; negative when silent */
  int tune_note;

  int32_t sculpture[4];
  SdfPrimitive sculpture_left[4];
  float sculpture_shift[4][3], sculpture_size[4][4], sculpture_rough[4];
  float sculpture_at[3], sculpture_clock, melt;
  bool sculpture_moves;

  int hour, hour_shown; /* the second lags while its light is baked */
  float hour_mix;
  struct Daylight {
    float sun[3], color[4], shade[3], haze[3], look[4], night;
    float degrees, damp; /* of the air; sound travels through it */
  }
      day, day_from;
  float wind, wind_wanted;
  bool headphones, echo;

  size_t stand_in; /* unseen; takes the place of whatever was deleted */
  ObsMeshLinks links;
  ObsSceneBuffer *home;
  ObsDofSettings lens;
  LightingData light_left;
  float view[3], view_left[3]; /* angle, near and far */

  bool capture, captured, escape_held, focus_held, click_held;
  double cursor[2], wheel;
  GLFWscrollfun editor_wheel;
} museum = {.caption = -1, .hovered = -1, .lab = SIZE_MAX, .orbit_ball = SIZE_MAX,
            .lantern_mesh = SIZE_MAX, .filament_mesh = SIZE_MAX,
            .coal_mesh = SIZE_MAX, .tune = -1.0f};

/// Building blocks

static const float PLASTER[3] = {0.80f, 0.78f, 0.75f};
static const float FLOOR[3] = {0.52f, 0.485f, 0.445f};
static const float TIMBER[3] = {0.36f, 0.24f, 0.15f};
static const float STONE[3] = {0.48f, 0.47f, 0.45f};
static const float ACCENT[3] = {0.80f, 0.16f, 0.06f};

/* A box you can see, stand on, hear and be shaded by. */
static void solid(float x0, float y0, float z0, float x1, float y1, float z1,
                  const float color[3], float roughness, ObsFinish finish,
                  ObsSurface surface) {
  (void)obs_build_solid((float[]){x0, y0, z0}, (float[]){x1, y1, z1}, color,
                        roughness, finish, surface);
}

static void wall(float x0, float y0, float z0, float x1, float y1, float z1) {
  solid(x0, y0, z0, x1, y1, z1, PLASTER, 0.9f, OBS_FINISH_PLASTER,
        OBS_SURFACE_STONE);
}

static void slab(float x0, float x1, float z0, float z1) {
  solid(x0, -0.9f, z0, x1, 0.0f, z1, FLOOR, 0.40f, OBS_FINISH_TILE,
        OBS_SURFACE_STONE);
}

static void build_pavilion(void) {
  const float t = WALL, north = HALL_NORTH - t;
  slab(HALL_WEST - t, HALL_EAST + 0.4f, north, HALL_SOUTH + 0.6f);
  /* West wall, with a doorway into each room of the wing. */
  static const float solid_run[][2] = {
      {HALL_NORTH - WALL, -24.3f}, {-22.6f, -12.0f}, {-9.6f, -1.2f}, {1.0f, HALL_SOUTH}};
  static const float door[][2] = {{-24.3f, -22.6f}, {-12.0f, -9.6f}, {-1.2f, 1.0f}};
  for (int i = 0; i < 4; ++i)
    wall(HALL_WEST - t, 0.0f, solid_run[i][0], HALL_WEST, CEILING, solid_run[i][1]);
  for (int i = 0; i < 3; ++i)
    wall(HALL_WEST - t, 2.8f, door[i][0], HALL_WEST, CEILING, door[i][1]);
  /* North wall, with the way on to the last rooms. */
  wall(HALL_WEST, 0.0f, north, 5.3f, CEILING, HALL_NORTH);
  wall(5.3f, 2.8f, north, 7.5f, CEILING, HALL_NORTH);
  wall(7.5f, 0.0f, north, HALL_EAST + 0.1f, CEILING, HALL_NORTH);
  /* Two staggered partitions. */
  wall(HALL_WEST, 0.0f, -9.3f, 2.2f, CEILING, -9.0f);
  wall(-2.6f, 0.0f, -18.9f, HALL_EAST - 1.4f, CEILING, -18.6f);
  /* Roof slabs part to let bands of sunlight cross the floor. */
  static const float roof[][2] = {{HALL_WEST - WALL, -4.0f},
                                  {-3.45f, 1.0f},
                                  {1.55f, HALL_EAST + 1.3f}};
  for (int i = 0; i < 3; ++i)
    wall(roof[i][0], CEILING, north, roof[i][1], CEILING + 0.3f, HALL_SOUTH + 0.6f);
  for (float z = HALL_SOUTH - 0.3f; z > HALL_NORTH; z -= 3.3f)
    wall(HALL_EAST - 0.1f, 0.0f, z - 0.55f, HALL_EAST + 0.1f, CEILING, z);

  /* The wing: a long window south, a slot of sky, two rooms. */
  const float w = WING_WEST, e = HALL_WEST - t, s = WING_SOUTH;
  slab(w - t, e, north, s);
  wall(w - t, 0.0f, north, w, CEILING, s);
  wall(w, 0.0f, north, e, CEILING, HALL_NORTH);
  wall(w, 0.0f, s - t, w + 1.2f, CEILING, s);
  wall(e - 1.2f, 0.0f, s - t, e, CEILING, s);
  wall(w + 1.2f, 0.0f, s - t, e - 1.2f, 0.45f, s);
  wall(w + 1.2f, 3.1f, s - t, e - 1.2f, CEILING, s);
  wall(w, 0.0f, -18.9f, -11.2f, CEILING, -18.6f);
  wall(w - t, CEILING, north, -15.7f, CEILING + 0.3f, s + 0.6f);
  wall(-14.7f, CEILING, north, e, CEILING + 0.3f, s + 0.6f);

  /* The annex: objects to the east, the workshop to the west. */
  const float end = ANNEX_NORTH, back = ANNEX_NORTH - t;
  slab(w - t, HALL_EAST + 0.4f, back, north);
  wall(w - t, 0.0f, back, w, CEILING, north);
  wall(w, 0.0f, back, HALL_EAST + 0.1f, CEILING, end);
  static const float between[][2] = {
      {ANNEX_NORTH, -42.6f}, {-39.4f, -33.4f}, {-30.2f, HALL_NORTH - WALL}};
  for (int i = 0; i < 3; ++i)
    wall(HALL_WEST - t, 0.0f, between[i][0], HALL_WEST, CEILING, between[i][1]);
  wall(HALL_WEST - t, 2.8f, -42.6f, HALL_WEST, CEILING, -39.4f);
  wall(HALL_WEST - t, 2.8f, -33.4f, HALL_WEST, CEILING, -30.2f);
  wall(HALL_EAST - 0.2f, 0.0f, end, HALL_EAST + 0.1f, 0.45f, north);
  wall(HALL_EAST - 0.2f, 3.2f, end, HALL_EAST + 0.1f, CEILING, north);
  for (float z = north - 3.0f; z > end + 1.0f; z -= 3.3f)
    wall(HALL_EAST - 0.2f, 0.45f, z - 0.4f, HALL_EAST + 0.1f, 3.2f, z);
  static const float sky[][2] = {{WING_WEST - WALL, -18.9f}, {-18.2f, -12.9f},
                                 {-12.2f, -3.4f},            {-2.8f, 2.9f},
                                 {3.5f, HALL_EAST + 1.3f}};
  for (int i = 0; i < 5; ++i)
    wall(sky[i][0], CEILING, back, sky[i][1], CEILING + 0.3f, north);

  /* Deck boards, collided as one slab so feet do not catch in the gaps. */
  const float west = HALL_EAST + 0.4f, south = HALL_SOUTH + 0.6f;
  const float board = 0.25f;
  for (float x = west; x + board <= DECK_EAST + 0.01f; x += board) {
    const float shade = 0.90f + 0.2f * fabsf(sinf(x * 57.3f));
    const float tone[3] = {TIMBER[0] * shade, TIMBER[1] * shade,
                           TIMBER[2] * shade};
    (void)obs_build_box(
        (float[]){x + board / 2, DECK_TOP - 0.03f, (south - 28.3f) / 2},
        (float[]){board - 0.012f, 0.06f, south + 28.3f}, NULL, tone, 0.75f,
        OBS_FINISH_WOOD);
  }
  const float deck_mid[3] = {(west + DECK_EAST) / 2, DECK_TOP - 0.25f,
                             (south - 28.3f) / 2};
  physics_static_box_create(
      deck_mid,
      (float[]){(DECK_EAST - west) / 2, 0.25f, (south + 28.3f) / 2}, NULL,
      OBS_SURFACE_WOOD);
  obs_build_occluder((float[]){west, DECK_TOP - 0.5f, -28.3f},
                     (float[]){DECK_EAST, DECK_TOP, south}, TIMBER,
                     OBS_SURFACE_WOOD);
  /* Broad steps from the deck to the grass, and up from the entrance path. */
  for (int i = 0; i < 2; ++i)
    solid(DECK_EAST + 0.38f * (float)i, -1.2f, -9.5f,
          DECK_EAST + 0.38f * (float)(i + 1), DECK_TOP - 0.16f * (float)(i + 1),
          -2.5f, STONE, 0.8f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
  for (int i = 0; i < 3; ++i)
    solid(-3.0f, -1.2f, south + 0.38f * (float)i, 4.0f,
          -0.16f * (float)(i + 1), south + 0.38f * (float)(i + 1), STONE, 0.8f,
          OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
}

/// Meadow

static float smooth(float a, float b, float x) {
  const float t = fminf(fmaxf((x - a) / (b - a), 0.0f), 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

/* Distance outside a rectangle on the ground; negative inside. */
static float outside_of(float x, float z, float x0, float x1, float z0, float z1) {
  const float dx = fmaxf(x0 - x, x - x1), dz = fmaxf(z0 - z, z - z1);
  return dx > 0 && dz > 0 ? hypotf(dx, dz) : fmaxf(dx, dz);
}

/* Distance outside the building's levelled footprint. */
static float from_building(float x, float z) {
  const float hall = outside_of(x, z, HALL_WEST - 0.4f, DECK_EAST + 0.8f, -28.4f,
                                HALL_SOUTH + 1.8f);
  const float wing = outside_of(x, z, WING_WEST - 0.4f, HALL_WEST, -28.4f,
                                WING_SOUTH + 0.7f);
  const float annex = outside_of(x, z, WING_WEST - 0.4f, HALL_EAST + 1.2f,
                                 ANNEX_NORTH - 0.8f, HALL_NORTH);
  const float force = obs_hall_outside(x, z) - 0.8f;
  return fmaxf(fminf(fminf(fminf(hall, wing), annex), force), 0.0f);
}

static float ground_height(float x, float z) {
  const float open = smooth(0.5f, 9.0f, from_building(x, z));
  float h = 0.55f * sinf(x * 0.16f + 0.7f) * cosf(z * 0.13f) +
            0.22f * sinf(x * 0.37f + z * 0.29f) + 0.35f +
            1.5f * exp2f(-(powf(x - 27.0f, 2) + powf(z + 22.0f, 2)) / 90.0f);
  h = MEADOW + h * open;
  /* The plateau ends in a soft lip and falls away. */
  const float mid_x = FIELD_WEST + 0.5f * FIELD_CELL * (FIELD_NX - 1);
  const float mid_z = FIELD_NORTH + 0.5f * FIELD_CELL * (FIELD_NZ - 1);
  const float half = 0.5f * FIELD_CELL * (FIELD_NX - 1);
  const float px = fabsf(x - mid_x) / half, pz = fabsf(z - mid_z) / half;
  const float ring = powf(powf(px, 5) + powf(pz, 5), 0.2f) +
                     0.02f * sinf(x * 0.45f) + 0.02f * sinf(z * 0.38f + 1.0f);
  const float fall = fmaxf(ring - 0.86f, 0.0f) * half;
  return h - 0.35f * fall * fall;
}

typedef struct { float x, z, half; } Stepping;
static Stepping stepping(int i) {
  const float t = (float)i;
  return (Stepping){13.9f + t * 0.92f,
                    -6.0f - 0.16f * t * t + 0.12f * sinf(t * 2.1f), 0.34f};
}
#define STEPPING_COUNT 9

static float grass_cover(float x, float z) {
  /* Grow right up to the walls and deck, but not on the steps. */
  const float hall = outside_of(x, z, HALL_WEST - 0.35f, DECK_EAST + 0.05f,
                                -28.35f, HALL_SOUTH + 0.65f);
  const float wing = outside_of(x, z, WING_WEST - 0.35f, HALL_WEST, -28.35f,
                                WING_SOUTH + 0.05f);
  const float annex = outside_of(x, z, WING_WEST - 0.35f, HALL_EAST + 0.45f,
                                 ANNEX_NORTH - 0.35f, HALL_NORTH);
  const float force = obs_hall_outside(x, z) - 0.05f;
  float cover = smooth(0.0f, 0.5f, fminf(fminf(fminf(hall, wing), annex), force));
  if (x > HALL_EAST && x < DECK_EAST + 1.0f && z > -9.7f && z < -2.3f)
    cover = 0.0f;
  if (z < HALL_SOUTH + 1.9f && x > -3.2f && x < 4.2f)
    cover = 0.0f;
  for (int i = 0; i < STEPPING_COUNT; ++i) {
    const Stepping s = stepping(i);
    const float gap = fmaxf(fabsf(x - s.x), fabsf(z - s.z)) - s.half;
    cover = fminf(cover, smooth(0.05f, 0.6f, gap));
  }
  /* Nothing grows on the cliff. */
  const float slope = hypotf(ground_height(x + 0.4f, z) - ground_height(x - 0.4f, z),
                             ground_height(x, z + 0.4f) - ground_height(x, z - 0.4f)) /
                      0.8f;
  return cover * (1.0f - smooth(1.1f, 2.4f, slope));
}

static bool build_meadow(void) {
  const uint32_t count = FIELD_NX * FIELD_NZ;
  const uint32_t index_count = (FIELD_NX - 1) * (FIELD_NZ - 1) * 6;
  float *heights = malloc(count * sizeof(float));
  float *cover = malloc(count * sizeof(float));
  float(*points)[3] = malloc(count * sizeof(*points));
  Vertex *vertices = calloc(count, sizeof(*vertices));
  uint32_t *indices = malloc(index_count * sizeof(*indices));
  bool ok = heights && cover && points && vertices && indices;
  Mesh meta = obs_build_mesh_defaults();
  meta.vertexCount = count;
  meta.indexCount = index_count;
  glm_vec4_copy((vec4){0.060f, 0.095f, 0.026f, 1.0f}, meta.baseColorFactor);
  glm_vec3_fill(meta.aabbMin, FLT_MAX);
  glm_vec3_fill(meta.aabbMax, -FLT_MAX);
  for (uint32_t i = 0; ok && i < count; ++i) {
    const float x = FIELD_WEST + (float)(i % FIELD_NX) * FIELD_CELL;
    const float z = FIELD_NORTH + (float)(i / FIELD_NX) * FIELD_CELL;
    const float y = ground_height(x, z);
    heights[i] = y;
    cover[i] = grass_cover(x, z);
    points[i][0] = x;
    points[i][1] = y;
    points[i][2] = z;
    glm_vec3_copy(points[i], vertices[i].pos);
    vec3 normal = {ground_height(x - 0.25f, z) - ground_height(x + 0.25f, z),
                   0.5f,
                   ground_height(x, z - 0.25f) - ground_height(x, z + 0.25f)};
    glm_vec3_normalize(normal);
    glm_vec3_copy(normal, vertices[i].normal);
    glm_vec4_copy((vec4){1, 0, 0, 1}, vertices[i].tangent);
    glm_vec4_copy((vec4){1, 1, 1, 1}, vertices[i].color);
    glm_vec3_minv(meta.aabbMin, points[i], meta.aabbMin);
    glm_vec3_maxv(meta.aabbMax, points[i], meta.aabbMax);
  }
  for (uint32_t z = 0, i = 0; ok && z + 1 < FIELD_NZ; ++z)
    for (uint32_t x = 0; x + 1 < FIELD_NX; ++x) {
      const uint32_t a = z * FIELD_NX + x, b = a + 1, c = a + FIELD_NX;
      const uint32_t quad[6] = {a, c, b, b, c, c + 1};
      memcpy(indices + i, quad, sizeof(quad));
      i += 6;
    }
  ok = ok &&
       obs_renderer_restore_static_mesh(scene, "Meadow", &meta, vertices,
                                        indices) &&
       physics_static_mesh_create((const float(*)[3])points, count, indices,
                                  index_count, OBS_SURFACE_GRASS) &&
       obs_grass_set_field(&context,
                           &(ObsGrassField){.origin = {FIELD_WEST, FIELD_NORTH},
                                            .cell = FIELD_CELL,
                                            .nx = FIELD_NX,
                                            .nz = FIELD_NZ,
                                            .heights = heights,
                                            .cover = cover,
                                            .blade_height = BLADE_HEIGHT,
                                            .blade_width = BLADE_WIDTH});
  free(heights);
  free(cover);
  free(points);
  free(vertices);
  free(indices);
  if (!ok)
    return false;
  for (int i = 0; i < STEPPING_COUNT; ++i) {
    const Stepping s = stepping(i);
    const float top = ground_height(s.x, s.z) + 0.05f;
    const float center[3] = {s.x, top - 0.10f, s.z};
    const float size[3] = {2 * s.half, 0.20f, 2 * s.half};
    (void)obs_build_box(center, size, NULL, STONE, 0.85f, OBS_FINISH_PLASTER);
    physics_static_box_create(center,
                              (float[]){s.half, 0.10f, s.half}, NULL,
                              OBS_SURFACE_STONE);
  }
  return true;
}

/// Placing exhibits

static bool instance_bounds(const GLTFInstance *instance, vec3 low, vec3 high) {
  glm_vec3_fill(low, FLT_MAX);
  glm_vec3_fill(high, -FLT_MAX);
  for (size_t i = 0; i < instance->mesh_count; ++i) {
    Mesh *m = &scene->meshes.items[instance->mesh_start_index + i];
    if (!m->visible)
      continue;
    vec3 box[2], world[2];
    glm_vec3_copy(m->aabbMin, box[0]);
    glm_vec3_copy(m->aabbMax, box[1]);
    glm_aabb_transform(box, m->model, world);
    glm_vec3_minv(low, world[0], low);
    glm_vec3_maxv(high, world[1], high);
  }
  return instance->mesh_count && high[1] > low[1];
}

static void place_exhibit(size_t index) {
  const Exhibit *e = &EXHIBITS[index];
  const bool outside = e->x > DECK_EAST;
  Stage *stage = &museum.stages[index];
  stage->instance = -1;
  stage->speed = stage->pace = 1.0f;
  float base = outside ? ground_height(e->x, e->z) - 0.03f : 0.0f;
  if (e->plinth > 0.0f) {
    const float r = e->footprint / 2;
    solid(e->x - r, base, e->z - r, e->x + r, base + e->plinth, e->z + r,
          PLASTER, 0.85f, OBS_FINISH_PLASTER, OBS_SURFACE_STONE);
    base += e->plinth;
  }
  museum.spots[index] = (Spot){{e->x, base + 0.6f, e->z}, 3.2f};
  if (!e->path)
    return;
  const size_t before = scene->gltf_instance_count;
  if (!load_gltf(e->path, scene) || scene->gltf_instance_count == before) {
    fprintf(stderr, "[Museum] missing exhibit: %s\n", e->path);
    return;
  }
  GLTFInstance *instance = &scene->gltf_instances[before];
  /* The glass samples bring a studio backdrop; the hall serves better. */
  for (size_t i = 0; i < instance->mesh_count; ++i) {
    Mesh *m = &scene->meshes.items[instance->mesh_start_index + i];
    if (m->name && strstr(m->name, "Backdrop"))
      m->visible = false;
  }
  stage->instance = (int32_t)before;
  instance->playback.own_time = true;
  stage->variants = obs_gltf_variants_open(e->path, scene, instance);
  animate_scene(scene, 0.0f);
  vec3 low, high;
  if (!instance_bounds(instance, low, high))
    return;
  const bool plain = e->height < 0.0f;
  const float scale = plain ? -e->height : e->height / (high[1] - low[1]);
  mat4 m;
  glm_translate_make(m, (vec3){e->x, base, e->z});
  glm_rotate_y(m, glm_rad(e->yaw), m);
  glm_scale_uni(m, scale);
  if (!plain) /* skinned bounds are bind-pose, so those keep their origin */
    glm_translate(m, (vec3){-(low[0] + high[0]) / 2, -low[1],
                            -(low[2] + high[2]) / 2});
  glm_mat4_copy(m, instance->instance_transform);
  glm_mat4_copy(m, stage->rest);
  stage->center[0] = e->x;
  stage->center[1] = base;
  stage->center[2] = e->z;
  animate_scene(scene, 0.0f);
  if (plain || !instance_bounds(instance, low, high))
    return;
  /* Something to focus on, bump into and bounce balls off. */
  vec3 center, half;
  glm_vec3_center(low, high, center);
  glm_vec3_sub(high, low, half);
  glm_vec3_scale(half, 0.45f, half);
  stage->body = physics_body_create(2, center, half, 0.0f, 0.7f, 0.0f);
  obs_matter_add_model(physics_body_id(stage->body), e->path,
                       (float[]){high[0] - low[0], high[1] - low[1], high[2] - low[2]},
                       e->feels);
  museum.spots[index].position[1] = center[1];
}

/// Exhibits built here

static size_t sphere_at(const float at[3], float radius, const float color[3]) {
  uv_sphere((vec3){0.0f, 0.0f, 0.0f}, radius, 32, 48,
            (Color){1.0f, 1.0f, 1.0f, 1.0f});
  Mesh *m = &scene->meshes.items[scene->meshes.count - 1];
  glm_translate_make(m->local_transform, (vec3){at[0], at[1], at[2]});
  glm_mat4_copy(m->local_transform, m->model);
  glm_vec3_copy((vec3){color[0], color[1], color[2]}, m->baseColorFactor);
  return scene->meshes.count - 1;
}

static void place_body(size_t mesh, const float at[3], float yaw) {
  Mesh *m = &scene->meshes.items[mesh];
  glm_translate_make(m->local_transform, (vec3){at[0], at[1], at[2]});
  glm_rotate_y(m->local_transform, yaw, m->local_transform);
  glm_mat4_copy(m->local_transform, m->model);
  physics_rebuild_mesh(m);
  markMeshDirty(&context, (uint32_t)mesh);
}

/* Registers a scene mesh as something that falls, rolls and makes noise. */
static void add_body(size_t mesh, bool ball, float size, float mass) {
  Mesh *m = &scene->meshes.items[mesh];
  m->collider_type = ball ? 2 : 1;
  m->mass = mass;
  m->friction = 0.6f;
  m->restitution = ball ? 0.55f : 0.08f;
  museum.bodies[museum.body_count++] = (Body){.mesh = mesh, .size = size};
}

static void add_ball(const float at[3], float size, const float color[3],
                     float mass) {
  const size_t mesh = sphere_at(at, size / 2, color);
  scene->meshes.items[mesh].roughnessFactor = 0.25f;
  add_body(mesh, true, size, mass);
  place_body(mesh, at, 0.0f);
}

/* Three materials across seven roughness steps, floating off the west wall. */
static const struct { float color[3], metallic; } PALETTES[3][3] = {
    {{{1.00f, 0.60f, 0.12f}, 1}, {{0.95f, 0.94f, 0.92f}, 1}, {{0.95f, 0.50f, 0.36f}, 1}},
    {{{0.64f, 0.026f, 0.004f}, 0}, {{0.80f, 0.78f, 0.74f}, 0}, {{0.02f, 0.02f, 0.022f}, 0}},
    {{{0.02f, 0.20f, 0.42f}, 0}, {{0.03f, 0.27f, 0.12f}, 0}, {{0.45f, 0.24f, 0.02f}, 1}}};

static void paint_chart(int palette) {
  museum.chart_palette = palette;
  for (int i = 0; i < 21; ++i) {
    Mesh *m = &scene->meshes.items[museum.chart[i]];
    glm_vec3_copy((float *)PALETTES[palette][i / 7].color, m->baseColorFactor);
    m->metallicFactor = PALETTES[palette][i / 7].metallic;
    obs_authored_repaint(museum.chart[i]);
    markMeshDirty(&context, (uint32_t)museum.chart[i]);
  }
}

static void build_material_chart(void) {
  for (int y = 0; y < 3; ++y)
    for (int x = 0; x < 7; ++x) {
      const float at[3] = {HALL_WEST + 0.32f, 2.35f - 0.62f * (float)y,
                           -4.6f + 0.62f * (float)(3 - x)};
      const size_t mesh = sphere_at(at, 0.22f, PLASTER);
      scene->meshes.items[mesh].roughnessFactor = fmaxf((float)x / 6.0f, 0.04f);
      museum.chart[y * 7 + x] = mesh;
    }
  paint_chart(0);
  physics_static_box_create((float[]){HALL_WEST + 0.32f, 1.73f, -4.6f},
                            (float[]){0.22f, 0.84f, 2.08f}, NULL,
                            OBS_SURFACE_METAL);
}

static void stack_crates(void) {
  for (size_t i = 0; i < CRATES; ++i) {
    Body *b = &museum.bodies[museum.crates + i];
    place_body(b->mesh, museum.crate_home[i], 0.0f);
    physics_mesh_set_surface(&scene->meshes.items[b->mesh], OBS_SURFACE_WOOD);
    b->quiet = 0.5f;
  }
}

static void hide_balls(void) {
  /* Thrown balls wait out of sight beneath the floor, asleep. */
  for (size_t i = 0; i < BALLS; ++i) {
    Body *b = &museum.bodies[museum.balls + i];
    place_body(b->mesh, (float[]){-6.0f + (float)i, -60.0f, 0.0f}, 0.0f);
    Mesh *m = &scene->meshes.items[b->mesh];
    m->visible = false;
    physics_mesh_set_gravity_factor(m, 0.0f);
    b->moving = false;
  }
}

static void build_playground(void) {
  const float size = 0.42f;
  size_t n = 0;
  museum.crates = museum.body_count;
  for (int row = 0; row < 4; ++row)
    for (int i = 0; i < 4 - row; ++i, ++n) {
      float *home = museum.crate_home[n];
      home[0] = 3.4f + ((float)i - (float)(3 - row) / 2.0f) * (size + 0.02f);
      home[1] = size * ((float)row + 0.5f);
      home[2] = -25.4f;
      const bool accent = (row + i) % 3 == 0;
      const size_t mesh = obs_build_box(
          home, (float[]){size, size, size}, NULL,
          accent ? ACCENT : (float[]){0.66f, 0.52f, 0.38f}, 0.6f, OBS_FINISH_WOOD);
      add_body(mesh, false, size, 7.0f);
    }
  stack_crates();
  for (int i = 0; i < 3; ++i)
    add_ball((float[]){1.6f + 1.3f * (float)i, 0.2f, -22.2f}, 0.34f,
             i == 1 ? (float[]){0.64f, 0.026f, 0.004f} : (float[]){0.23f, 0.22f, 0.20f},
             3.0f);
  museum.balls = museum.body_count;
  for (int i = 0; i < BALLS; ++i)
    add_ball((float[]){-6.0f + (float)i, -60.0f, 0.0f}, 0.2f,
             (float[]){0.64f, 0.026f, 0.004f}, 1.5f);
  hide_balls();
}

static void set_up_dominoes(void) {
  for (size_t i = 0; i < DOMINOES; ++i) {
    Body *b = &museum.bodies[museum.dominoes + i];
    place_body(b->mesh, museum.domino_home[i], museum.domino_home[i][3]);
    physics_mesh_set_surface(&scene->meshes.items[b->mesh], OBS_SURFACE_WOOD);
    b->quiet = 0.5f;
  }
}

static void build_dominoes(void) {
  const Exhibit *e = &EXHIBITS[DOMINO];
  museum.dominoes = museum.body_count;
  for (int i = 0; i < DOMINOES; ++i) {
    const float along = (float)i / (DOMINOES - 1);
    const float turn = glm_rad(20.0f + 250.0f * along);
    float *home = museum.domino_home[i];
    home[0] = e->x + 1.75f * cosf(turn);
    home[1] = 0.27f;
    home[2] = e->z + 1.55f * sinf(turn);
    home[3] = -turn - GLM_PI_2f; /* thin side along the curve */
    const float tone = 0.55f + 0.35f * along;
    const size_t mesh = obs_build_box(
        home, (float[]){0.07f, 0.54f, 0.27f}, NULL,
        i ? (float[]){tone, tone * 0.93f, tone * 0.86f} : ACCENT, 0.4f,
        OBS_FINISH_PLAIN);
    add_body(mesh, false, 0.3f, 0.9f);
    scene->meshes.items[mesh].friction = 0.35f;
  }
  set_up_dominoes();
}

static void build_sculpture(void) {
  const Exhibit *e = &EXHIBITS[SCULPTURE];
  const float y = ground_height(e->x, e->z);
  museum.sculpture_at[0] = e->x;
  museum.sculpture_at[1] = y;
  museum.sculpture_at[2] = e->z;
  for (size_t i = 0; i < 4; ++i)
    museum.sculpture[i] = obs_sdf_add_checked(
        scene, "Sculpture", SDF_TYPE_SPHERE, (vec3){e->x, y + 1.5f, e->z},
        (vec4){0.5f, 0.5f, 0.5f, 0.0f}, (vec4){0.86f, 0.84f, 0.80f, 1.0f});
  museum.sculpture_moves = true;
  museum.melt = 0.45f;
  physics_static_box_create((float[]){e->x, y + 1.5f, e->z},
                            (float[]){0.8f, 1.6f, 0.7f}, NULL,
                            OBS_SURFACE_STONE);
  museum.spots[SCULPTURE].position[1] = y + 1.5f;
  museum.spots[SCULPTURE].reach = 5.0f;
}

/* Patches of floor along the window, each its own instrument. */
static const struct {
  ObsSurface surface;
  ObsFinish finish;
  float color[3], roughness;
} PATCHES[7] = {
    {OBS_SURFACE_WOOD, OBS_FINISH_WOOD, {0.62f, 0.42f, 0.26f}, 0.45f},
    {OBS_SURFACE_CARPET, OBS_FINISH_CARPET, {0.52f, 0.20f, 0.17f}, 1.0f},
    {OBS_SURFACE_METAL, OBS_FINISH_STEEL, {0.80f, 0.81f, 0.83f}, 0.38f},
    {OBS_SURFACE_GLASS, OBS_FINISH_PLAIN, {0.42f, 0.60f, 0.58f}, 0.06f},
    {OBS_SURFACE_GRAVEL, OBS_FINISH_GRAVEL, {0.66f, 0.63f, 0.59f}, 0.95f},
    {OBS_SURFACE_WATER, OBS_FINISH_PLAIN, {0.10f, 0.16f, 0.18f}, 0.04f},
    {OBS_SURFACE_STONE, OBS_FINISH_PLASTER, {0.30f, 0.31f, 0.33f}, 0.7f}};

static float patch_x(int i) { return -9.75f - 1.5f * (float)i; }

static void build_floors(void) {
  for (int i = 0; i < 7; ++i) {
    const float x = patch_x(i);
    const size_t mesh = obs_build_solid(
        (float[]){x - 0.73f, -0.2f, -11.9f}, (float[]){x + 0.73f, 0.015f, -9.5f},
        PATCHES[i].color, PATCHES[i].roughness, PATCHES[i].finish,
        PATCHES[i].surface);
    if (mesh != SIZE_MAX && PATCHES[i].surface == OBS_SURFACE_METAL)
      scene->meshes.items[mesh].metallicFactor = 1.0f;
  }
}

static void paint_bars(ObsSurface material) {
  museum.bar_material = material;
  for (int i = 0; i < BARS; ++i) {
    Mesh *m = &scene->meshes.items[museum.bars[i].mesh];
    const bool metal = material == OBS_SURFACE_METAL, glass = material == OBS_SURFACE_GLASS;
    glm_vec3_copy(metal ? (vec3){0.93f, 0.72f, 0.42f}
                  : glass ? (vec3){0.75f, 0.92f, 0.90f} : (vec3){0.34f, 0.15f, 0.06f},
                  m->baseColorFactor);
    m->metallicFactor = metal ? 1.0f : 0.0f;
    m->roughnessFactor = metal ? 0.22f : glass ? 0.05f : 0.5f;
    m->transmissionFactor = glass ? 0.9f : 0.0f;
    m->thicknessFactor = glass ? 0.03f : 0.0f;
    obs_authored_repaint(museum.bars[i].mesh);
    markMeshDirty(&context, (uint32_t)museum.bars[i].mesh);
  }
}

static void strike(int bar, float force) {
  if (bar < 0 || bar >= BARS || museum.bars[bar].rest > 0.0f)
    return;
  museum.bars[bar].rest = 0.09f;
  museum.bars[bar].swing_speed -= 0.35f + 1.1f * force;
  const ObsBody body = obs_matter_of_mesh(&scene->meshes.items[museum.bars[bar].mesh],
                                          museum.bar_material);
  obs_museum_sound_bar(&body.matter, museum.bars[bar].hz, force,
                       museum.bars[bar].at);
}
static void press_bar(int bar) { strike(bar, 0.55f); }

static const float SCALE[BARS] = {1.0f, 1.125f, 1.25f, 1.5f, 1.6667f, 2.0f, 2.25f, 2.5f};
#define BAR_TOP 2.62f
static float bar_length(int i) { return 1.75f / sqrtf(SCALE[i]); }

static void build_chimes(void) {
  const float z = EXHIBITS[CHIMES].z;
  solid(-20.2f, BAR_TOP + 0.10f, z - 0.05f, -12.6f, BAR_TOP + 0.18f, z + 0.05f,
        (float[]){0.2f, 0.2f, 0.21f}, 0.45f, OBS_FINISH_PLAIN, OBS_SURFACE_METAL);
  for (int i = 0; i < BARS; ++i) {
    const float length = bar_length(i);
    const float at[3] = {-19.6f + 0.92f * (float)i, BAR_TOP - length / 2, z};
    memcpy(museum.bars[i].at, at, sizeof(at));
    museum.bars[i].hz = 261.63f * SCALE[i];
    museum.bars[i].mesh = obs_build_box(at, (float[]){0.15f, length, 0.028f}, NULL,
                                        PLASTER, 0.3f, OBS_FINISH_PLAIN);
    physics_static_box_create(at, (float[]){0.085f, length / 2, 0.03f}, NULL,
                              OBS_SURFACE_METAL);
    for (float y = at[1] - length / 2 + 0.12f; y < BAR_TOP; y += 0.26f)
      (void)obs_panel_add_target((float[]){at[0], y, z}, 0.15f,
                                 &(ObsPanelButton){"Strike", press_bar, NULL, i});
  }
  paint_bars(OBS_SURFACE_METAL);
}

static void lamp_glow(size_t mesh, const float color[3], float strength) {
  Mesh *m = &scene->meshes.items[mesh];
  if (m->emissiveStrength == strength && m->emissiveFactor[0] == color[0])
    return;
  glm_vec3_copy((vec3){color[0], color[1], color[2]}, m->emissiveFactor);
  m->emissiveStrength = strength;
  markMeshDirty(&context, (uint32_t)mesh);
}

static const float LAMP_AT[LAMPS][3] = {{-0.6f, 3.15f, -4.4f}, {-1.6f, 3.15f, -13.8f},
                                        {-0.6f, 3.15f, -23.2f}, {-15.2f, 3.15f, -13.4f},
                                        {-15.2f, 3.15f, -23.0f}, {-0.6f, 3.15f, -32.4f},
                                        {-0.6f, 3.15f, -40.4f}, {-15.6f, 3.35f, -32.2f},
                                        {-15.6f, 3.35f, -42.0f},
                                        {-14.6f, 2.35f, -0.4f}, {-12.6f, 2.35f, 10.9f}};
static const float LAMP_COLOR[3] = {1.0f, 0.66f, 0.34f};

static void build_lamps(void) {
  for (int i = 0; i < LAMPS; ++i) {
    const float *at = LAMP_AT[i];
    museum.lamps[i] = sphere_at(at, 0.13f, (float[]){0.80f, 0.77f, 0.70f});
    scene->meshes.items[museum.lamps[i]].roughnessFactor = 0.6f;
    const float above = i < 9 ? CEILING : 3.0f;
    (void)obs_build_box((float[]){at[0], (at[1] + 0.12f + above) / 2, at[2]},
                        (float[]){0.012f, above - at[1] - 0.12f, 0.012f}, NULL,
                        (float[]){0.2f, 0.2f, 0.2f}, 0.6f, OBS_FINISH_PLAIN);
  }
  /* The sound that wanders around hall four. */
  museum.orbit_ball = sphere_at((float[]){EXHIBITS[ORBIT].x, 1.6f, EXHIBITS[ORBIT].z},
                                0.09f, (float[]){0.9f, 0.9f, 0.9f});
}

static void build_glow(void) {
  const Exhibit *e = &EXHIBITS[GLOW];
  for (int i = 0; i < GLOWS; ++i) {
    const float at[3] = {e->x, 1.55f, e->z + 0.72f * ((float)i - 2.0f)};
    museum.glows[i] = sphere_at(at, 0.17f, (float[]){0.05f, 0.05f, 0.05f});
  }
  museum.spots[GLOW].position[1] = 1.55f;
}

static const float LAB_COLORS[5][3] = {{0.64f, 0.026f, 0.004f}, {0.95f, 0.62f, 0.20f},
                                       {0.05f, 0.24f, 0.55f}, {0.06f, 0.36f, 0.16f},
                                       {0.86f, 0.85f, 0.83f}};
static void paint_lab(void) {
  Mesh *m = &scene->meshes.items[museum.lab];
  glm_vec3_copy((float *)LAB_COLORS[museum.lab_color], m->baseColorFactor);
  if (museum.lab_glass) /* tinted glass is nearly clear at its surface */
    glm_vec3_lerp((vec3){1, 1, 1}, m->baseColorFactor, 0.35f, m->baseColorFactor);
  m->roughnessFactor = fmaxf(museum.lab_roughness, 0.03f);
  m->metallicFactor = museum.lab_metal && !museum.lab_glass ? 1.0f : 0.0f;
  m->transmissionFactor = museum.lab_glass ? 1.0f : 0.0f;
  m->thicknessFactor = museum.lab_glass ? 0.5f : 0.0f;
  m->ior = 1.5f;
  obs_authored_repaint(museum.lab);
  markMeshDirty(&context, (uint32_t)museum.lab);
}

static void build_lab(void) {
  const Exhibit *e = &EXHIBITS[LAB];
  const float at[3] = {e->x, e->plinth + 0.42f, e->z};
  museum.lab = sphere_at(at, 0.40f, PLASTER);
  museum.lab_roughness = 0.15f;
  museum.spots[LAB].position[1] = at[1];
  physics_mesh_attach_box(&scene->meshes.items[museum.lab],
                          (float[]){0.3f, 0.36f, 0.3f}, OBS_SURFACE_STONE);
  paint_lab();
}

/// Daylight

static const struct Daylight HOURS[4] = {
    /* sun, colour and intensity, sky removed, haze, {exposure, shafts, air, haze} */
    {{-0.66f, -0.62f, -0.34f}, {1.0f, 0.89f, 0.72f, 6.8f}, {0, 0.02f, 0.05f},
     {0.62f, 0.76f, 0.95f}, {2.0f, 1.0f, 0.008f, 0.0035f}, 0.0f, 13.0f, 0.80f},
    {{-0.24f, -0.92f, -0.30f}, {1.0f, 0.96f, 0.88f, 7.4f}, {0, 0, 0.03f},
     {0.66f, 0.80f, 0.98f}, {1.85f, 0.7f, 0.006f, 0.003f}, 0.0f, 24.0f, 0.45f},
    {{-0.90f, -0.25f, -0.32f}, {1.0f, 0.56f, 0.29f, 6.0f}, {0.38f, 0.46f, 0.47f},
     {0.95f, 0.52f, 0.30f}, {2.3f, 1.6f, 0.012f, 0.006f}, 0.25f, 18.0f, 0.55f},
    {{-0.45f, -0.72f, -0.38f}, {0.62f, 0.76f, 1.0f, 0.20f}, {0.985f, 0.981f, 0.970f},
     {0.009f, 0.012f, 0.019f}, {1.9f, 1.0f, 0.006f, 0.004f}, 1.0f, 9.0f, 0.88f}};
static const char *const HOUR_NAMES[4] = {"Morning", "Noon", "Dusk", "Night"};

static void apply_daylight(const struct Daylight *d) {
  LightingData *lighting = CTX_LIGHTING(&context);
  vec3 sun = {d->sun[0], d->sun[1], d->sun[2]};
  glm_vec3_normalize(sun);
  glm_vec3_copy(sun, lighting->sun.direction);
  memcpy(lighting->sun.color, d->color, sizeof(d->color));
  memcpy(lighting->skyShade, d->shade, sizeof(d->shade));
  memcpy(postSettings.haze, d->haze, sizeof(d->haze));
  postSettings.exposure = d->look[0];
  postSettings.shafts = d->look[1];
  postSettings.air_density = d->look[2];
  postSettings.haze_density = d->look[3];
  const ObsAir air = {.temperature = d->degrees, .humidity = d->damp, .pressure = 101.325f};
  obs_spatial_set_air(&air);
}

static void bake_ambient(void) {
  const ObsSkyGrid grid = {{-23.1f, -0.9f, -46.4f}, 0.25f, {145, 34, 238}};
  ObsSkyLight lights[4];
  for (int h = 0; h < 4; ++h) {
    lights[h] = (ObsSkyLight){.sky = {0.9f, 1.0f, 1.1f}};
    for (int a = 0; a < 3; ++a) {
      lights[h].sun_direction[a] = HOURS[h].sun[a];
      /* The shader dims bounced light along with the sky; undo that here. */
      lights[h].sun[a] = HOURS[h].color[a] * HOURS[h].color[3] /
                         (1.0f - HOURS[h].shade[a]);
    }
  }
  /* After dark the rooms are lit by lamps, and walls return some of that. */
  memcpy(lights[3].sky, (float[]){21.0f, 14.0f, 8.0f}, sizeof(lights[3].sky));
  if (!obs_build_ambient(&grid, lights, 4))
    fprintf(stderr, "[Museum] interior ambient light unavailable\n");
}

/// What the buttons do

#define PAIR(id, choice) ((int)(id) * 16 + (choice))

static GLTFInstance *instance_of(ExhibitId id) {
  const int32_t i = museum.stages[id].instance;
  return i < 0 ? NULL : &scene->gltf_instances[i];
}

static void press_spin(int id) {
  museum.stages[id].spin = museum.stages[id].spin > 0.0f ? 0.0f : 32.0f;
}
static bool lit_spin(int id) { return museum.stages[id].spin > 0.0f; }
static bool lit_choice(int pair) {
  return museum.stages[pair / 16].choice == pair % 16;
}

static void press_variant(int pair) {
  Stage *stage = &museum.stages[pair / 16];
  const GLTFInstance *instance = instance_of((ExhibitId)(pair / 16));
  if (instance && obs_gltf_variants_apply(stage->variants, scene, instance,
                                          (uint32_t)(pair % 16))) {
    stage->choice = pair % 16;
    for (size_t i = 0; i < instance->mesh_count; ++i)
      obs_authored_repaint(instance->mesh_start_index + i);
    obs_museum_sound_swell(330.0f * (1.0f + 0.25f * (float)(pair % 16)));
  }
}

static void press_clip(int pair) {
  Stage *stage = &museum.stages[pair / 16];
  GLTFInstance *instance = instance_of((ExhibitId)(pair / 16));
  if (!instance || stage->choice == pair % 16)
    return;
  ObsClipPlayback *play = &instance->playback;
  play->from = play->clip;
  play->from_time = play->time;
  play->clip = (uint32_t)(pair % 16);
  play->time = 0.0f;
  play->fade = 1.0f;
  stage->choice = pair % 16;
}

static const float PACES[4] = {0.0f, 0.22f, 1.0f, -1.0f};
static void press_pace(int pair) {
  museum.stages[pair / 16].choice = pair % 16;
  museum.stages[pair / 16].speed = PACES[pair % 16];
}

/* Applies a value to every glass mesh of an exhibit. */
static void press_dispersion(int pair) {
  static const float amount[3] = {0.0f, 1.0f, 4.0f};
  static float original[EXHIBIT_COUNT][64];
  static bool known[EXHIBIT_COUNT];
  const ExhibitId id = (ExhibitId)(pair / 16);
  const GLTFInstance *instance = instance_of(id);
  for (size_t i = 0; instance && i < instance->mesh_count && i < 64; ++i) {
    Mesh *m = &scene->meshes.items[instance->mesh_start_index + i];
    if (!known[id])
      original[id][i] = m->dispersion;
    m->dispersion = original[id][i] * amount[pair % 16];
    markMeshDirty(&context, (uint32_t)(instance->mesh_start_index + i));
  }
  known[id] = true;
  museum.stages[id].choice = pair % 16;
}

static void press_ior(int choice) {
  static const float ior[4] = {1.0f, 1.33f, 1.55f, 2.42f};
  const GLTFInstance *instance = instance_of(AMBER);
  for (size_t i = 0; instance && i < instance->mesh_count; ++i) {
    Mesh *m = &scene->meshes.items[instance->mesh_start_index + i];
    if (m->transmissionFactor > 0.0f) {
      m->ior = ior[choice];
      markMeshDirty(&context, (uint32_t)(instance->mesh_start_index + i));
    }
  }
  museum.stages[AMBER].choice = choice;
}
static bool lit_ior(int choice) { return museum.stages[AMBER].choice == choice; }

/* Peels texture maps off a model: 1 only the normal map, 2 everything. */
static void press_strip(int pair) {
  static struct { int32_t color, normal, rough, ao; vec4 tint; } kept[EXHIBIT_COUNT][8];
  const ExhibitId id = (ExhibitId)(pair / 16);
  Stage *stage = &museum.stages[id];
  const GLTFInstance *instance = instance_of(id);
  const bool peel = !stage->choice;
  for (size_t i = 0; instance && i < instance->mesh_count && i < 8; ++i) {
    Mesh *m = &scene->meshes.items[instance->mesh_start_index + i];
    if (peel) {
      kept[id][i].color = m->textureIndex;
      kept[id][i].normal = m->normalMapIndex;
      kept[id][i].rough = m->metallicRoughIndex;
      kept[id][i].ao = m->aoIndex;
      glm_vec4_copy(m->baseColorFactor, kept[id][i].tint);
      m->normalMapIndex = -1;
      if (pair % 16 == 2) {
        m->textureIndex = m->metallicRoughIndex = m->aoIndex = -1;
        m->texture = NULL;
        glm_vec4_copy((vec4){0.42f, 0.38f, 0.34f, 1.0f}, m->baseColorFactor);
        m->metallicFactor = 0.0f;
      }
    } else {
      m->textureIndex = kept[id][i].color;
      m->normalMapIndex = kept[id][i].normal;
      m->metallicRoughIndex = kept[id][i].rough;
      m->aoIndex = kept[id][i].ao;
      m->texture = m->textureIndex >= 0 ? texture_pool_get(m->textureIndex) : NULL;
      m->metallicFactor = 1.0f;
      glm_vec4_copy(kept[id][i].tint, m->baseColorFactor);
    }
    obs_authored_repaint(instance->mesh_start_index + i);
    markMeshDirty(&context, (uint32_t)(instance->mesh_start_index + i));
  }
  stage->choice = peel;
}
static bool lit_strip(int pair) { return museum.stages[pair / 16].choice != 0; }

static void press_palette(int palette) { paint_chart(palette); }
static bool lit_palette(int palette) { return museum.chart_palette == palette; }

/* How wide the sun appears, in degrees. */
static const float SOFTNESS[3] = {0.25f, 1.1f, 5.0f};
static void press_softness(int choice) {
  shadowSettings.sun_angle_deg = SOFTNESS[choice];
}
static bool lit_softness(int choice) {
  const float now = shadowSettings.sun_angle_deg;
  return choice == (now < 0.6f ? 0 : now < 3.0f ? 1 : 2);
}

static void press_lens(int part) {
  switch (part) {
  case 0:
    museum.focus_mode = museum.focus_mode == FOCUS_OFF ? FOCUS_AUTO : FOCUS_OFF;
    break;
  case 1: museum.day.look[1] = museum.day.look[1] > 0 ? 0 : HOURS[museum.hour].look[1]; break;
  case 2: postSettings.occlusion = postSettings.occlusion > 0 ? 0 : 0.85f; break;
  case 3: postSettings.bloom = postSettings.bloom > 0 ? 0 : 0.055f; break;
  case 4:
    postSettings.curve = postSettings.curve == OBS_TONE_AGX ? OBS_TONE_ACES : OBS_TONE_AGX;
    break;
  }
}
static bool lit_lens(int part) {
  switch (part) {
  case 0: return museum.focus_mode != FOCUS_OFF;
  case 1: return museum.day.look[1] > 0;
  case 2: return postSettings.occlusion > 0;
  case 3: return postSettings.bloom > 0;
  default: return postSettings.curve == OBS_TONE_AGX;
  }
}

static void press_hour(int hour) {
  if (hour == museum.hour)
    return;
  museum.day_from = museum.day;
  museum.hour = hour;
  museum.hour_mix = 0.0f;
  museum.lamp_on = hour >= 2;
  static const float pitch[4] = {392.0f, 523.25f, 293.66f, 220.0f};
  obs_museum_sound_swell(pitch[hour]);
}
static bool lit_hour(int hour) { return museum.hour == hour; }

static void press_crates(int what) {
  if (what == 0) {
    stack_crates();
  } else if (what == 1) {
    museum.light_gravity = !museum.light_gravity;
    physics_set_gravity((float[]){0, museum.light_gravity ? -1.62f : -9.81f, 0});
    for (size_t i = 0; i < museum.body_count; ++i) /* wake what was resting */
      if (scene->meshes.items[museum.bodies[i].mesh].visible)
        physics_mesh_set_active(&scene->meshes.items[museum.bodies[i].mesh], true);
  } else {
    hide_balls();
  }
}
static bool lit_gravity(int unused) { (void)unused; return museum.light_gravity; }

static void press_domino(int push) {
  if (!push) {
    set_up_dominoes();
    return;
  }
  const float yaw = museum.domino_home[0][3];
  Mesh *first = &scene->meshes.items[museum.bodies[museum.dominoes].mesh];
  physics_mesh_set_active(first, true);
  /* Along the curve, and tipping about the bottom edge. */
  physics_mesh_set_velocity(first, false,
                            (float[]){0.9f * cosf(yaw), 0.0f, -0.9f * sinf(yaw)});
  physics_mesh_set_velocity(first, true,
                            (float[]){3.2f * -sinf(yaw), 0.0f, 3.2f * -cosf(yaw)});
}

static void press_listen(int unused) {
  (void)unused;
  museum.wall_clock = museum.wall_clock > 0.0f ? 0.0f : 0.001f;
}
static bool lit_listen(int unused) { (void)unused; return museum.wall_clock > 0.0f; }

static void press_bars(int material) { paint_bars((ObsSurface)material); strike(2, 0.4f); }
static bool lit_bars(int material) { return (int)museum.bar_material == material; }
static void press_tune(int unused) {
  (void)unused;
  museum.tune = museum.tune < 0.0f ? 0.0f : -1.0f;
  museum.tune_note = 0;
}
static bool lit_tune(int unused) { (void)unused; return museum.tune >= 0.0f; }

static void press_sound(int what) {
  if (what == 0) {
    museum.orbiting = !museum.orbiting;
  } else if (what == 1) {
    museum.headphones = !museum.headphones;
    obs_spatial_set_binaural(museum.headphones);
  } else {
    museum.echo = !museum.echo;
    obs_spatial_set_reverb(museum.echo ? 1.0f : 0.0f);
  }
}
static bool lit_sound(int what) {
  return what == 0 ? museum.orbiting : what == 1 ? museum.headphones : museum.echo;
}

static void press_glow(int unused) { (void)unused; museum.glow_pulse = !museum.glow_pulse; }
static bool lit_glow(int unused) { (void)unused; return museum.glow_pulse; }

static void press_lab(int what) {
  switch (what) {
  case 0:
  case 1: /* only that: its colour may have been chosen in the editor */
    museum.lab_roughness =
        glm_clamp(museum.lab_roughness + (what ? 0.15f : -0.15f), 0.0f, 1.0f);
    scene->meshes.items[museum.lab].roughnessFactor =
        fmaxf(museum.lab_roughness, 0.03f);
    obs_authored_repaint(museum.lab);
    markMeshDirty(&context, (uint32_t)museum.lab);
    return;
  case 2: museum.lab_metal = !museum.lab_metal; museum.lab_glass = false; break;
  case 3: museum.lab_glass = !museum.lab_glass; museum.lab_metal = false; break;
  case 4: museum.lab_color = (museum.lab_color + 1) % 5; break;
  }
  paint_lab();
}
static bool lit_lab(int what) { return what == 2 ? museum.lab_metal : museum.lab_glass; }

static const float WINDS[3] = {0.05f, 0.42f, 1.0f};
static void press_wind(int choice) { museum.wind_wanted = WINDS[choice]; }
static bool lit_wind(int choice) { return museum.wind_wanted == WINDS[choice]; }

static void press_lamp(int unused) { (void)unused; museum.lamp_on = !museum.lamp_on; }
static bool lit_lamp(int unused) { (void)unused; return museum.lamp_on; }

static void press_sculpture(int what) {
  if (what == 0)
    museum.sculpture_moves = !museum.sculpture_moves;
  else if (what == 1)
    museum.melt = museum.melt > 0.6f ? 0.02f : museum.melt > 0.2f ? 1.0f : 0.45f;
  else
    for (int i = 0; i < 4; ++i)
      if (museum.sculpture[i] >= 0) {
        SdfPrimitive *p = &scene->sdfs[museum.sculpture[i]];
        p->metallic = 1.0f - p->metallic;
      }
}
static bool lit_sculpture(int what) {
  return what == 0 ? museum.sculpture_moves
                   : museum.sculpture[0] >= 0 &&
                         scene->sdfs[museum.sculpture[0]].metallic > 0.5f;
}

/* A small steel rod against the exhibit, wherever its visitors stand. */
static void press_tap(int id) {
  const Exhibit *e = &EXHIBITS[id];
  const float turn = glm_rad(e->facing);
  const float at[3] = {e->x, museum.spots[id].position[1], e->z};
  const float from[3] = {at[0] + 2.0f * cosf(turn), at[1], at[2] + 2.0f * sinf(turn)};
  const ObsGround struck =
      obs_matter_touched(from, (float[]){-cosf(turn), 0.0f, -sinf(turn)}, 3.0f);
  const ObsPbr steel = {.color = {0.56f, 0.57f, 0.58f}, .metallic = 1.0f, .roughness = 0.2f};
  const ObsBody rod = {.matter = obs_matter_from_pbr(&steel, OBS_SURFACE_METAL),
                       .size = {0.16f, 0.010f, 0.010f}, .damping = 30.0f};
  obs_museum_sound_hit(&struck, &rod, 4.5f, at);
}

static void press_shutter(int unused) {
  (void)unused;
  museum.flash = 1.0f;
  const float at[3] = {EXHIBITS[CAMERA].x, 1.5f, EXHIBITS[CAMERA].z};
  obs_museum_sound_button(true, at);
  press_tap(CAMERA);
}

static void press_music(int unused) {
  (void)unused;
  museum.music = !museum.music;
  obs_museum_sound_music(museum.music, (float[]){EXHIBITS[BOOMBOX].x, 1.25f,
                                                 EXHIBITS[BOOMBOX].z + 0.2f});
}
static bool lit_music(int unused) { (void)unused; return museum.music; }

static void press_door(int id) {
  museum.stages[id].once = true;
  museum.stages[id].speed = 1.0f;
}
static bool lit_door(int id) { return museum.stages[id].speed > 0.0f; }

static void press_coals(int unused) { (void)unused; museum.blowing = !museum.blowing; }
static bool lit_coals(int unused) { (void)unused; return museum.blowing; }
static void press_filament(int unused) { (void)unused; museum.filament = !museum.filament; }
static bool lit_filament(int unused) { (void)unused; return museum.filament; }

static void press_paint(int coat) {
  press_variant(PAIR(GARAGE, coat));
  press_variant(PAIR(RAISED, coat));
}
static void press_armour(int unused) {
  (void)unused;
  museum.bare = !museum.bare;
  for (int car = GARAGE; car <= RAISED; ++car) {
    const GLTFInstance *instance = instance_of((ExhibitId)car);
    for (size_t i = 0; instance && i < instance->mesh_count; ++i) {
      Mesh *m = &scene->meshes.items[instance->mesh_start_index + i];
      if (m->name && strstr(m->name, "Armour")) {
        m->visible = !museum.bare;
        obs_authored_repaint(instance->mesh_start_index + i);
        markMeshDirty(&context, (uint32_t)(instance->mesh_start_index + i));
      }
    }
  }
  press_tap(GARAGE);
}
static bool lit_armour(int unused) { (void)unused; return !museum.bare; }
static void press_engine(int unused) {
  (void)unused;
  museum.engine = !museum.engine;
  museum.rev = museum.engine ? 1.0f : 0.0f;
}
static bool lit_engine(int unused) { (void)unused; return museum.engine; }
static void press_rev(int unused) {
  (void)unused;
  museum.engine = true;
  museum.rev = 1.6f;
}

#define ON_PLINTH NAN
static void add_panel(ExhibitId id, float x, float z, float facing,
                      const ObsPanelButton *buttons, size_t count) {
  const Exhibit *e = &EXHIBITS[id];
  ObsPanelPlace place = {{x, 0.98f, z}, facing, 0.0f};
  if (isnan(x)) {
    const float r = e->footprint / 2 + 0.07f, turn = glm_rad(e->facing);
    place = (ObsPanelPlace){{e->x + r * cosf(turn), e->plinth - 0.13f,
                             e->z + r * sinf(turn)}, e->facing, INFINITY};
  } else if (x > DECK_EAST) {
    place.floor = ground_height(x, z) - 0.05f;
  } else if (x > HALL_EAST + 0.4f) {
    place.floor = DECK_TOP;
  }
  if (!isnan(x))
    place.position[1] = place.floor + 0.98f;
  if (!obs_panel_add(&place, buttons, count))
    fprintf(stderr, "[Museum] too many buttons at %s\n", e->title);
}
#define PANEL(id, x, z, facing, ...)                                           \
  add_panel(id, x, z, facing, (const ObsPanelButton[]){__VA_ARGS__},           \
            sizeof((const ObsPanelButton[]){__VA_ARGS__}) / sizeof(ObsPanelButton))

static void build_panels(void) {
  PANEL(CHART, -6.7f, -2.0f, 45, {"Metals", press_palette, lit_palette, 0},
        {"Paint", press_palette, lit_palette, 1},
        {"Lacquer", press_palette, lit_palette, 2});
  PANEL(AVOCADO, ON_PLINTH, 0, 0, {"Turn", press_spin, lit_spin, AVOCADO},
        {"Bare clay", press_strip, lit_strip, PAIR(AVOCADO, 2)});
  PANEL(CORSET, ON_PLINTH, 0, 0, {"Turn", press_spin, lit_spin, CORSET},
        {"Without normal map", press_strip, lit_strip, PAIR(CORSET, 1)});
  PANEL(SHOE, ON_PLINTH, 0, 0,
        {"Midnight", press_variant, lit_choice, PAIR(SHOE, 0)},
        {"Beach", press_variant, lit_choice, PAIR(SHOE, 1)},
        {"Street", press_variant, lit_choice, PAIR(SHOE, 2)},
        {"Turn", press_spin, lit_spin, SHOE});
  PANEL(LENS, EXHIBITS[LENS].x, EXHIBITS[LENS].z, 90,
        {"Depth of field", press_lens, lit_lens, 0},
        {"Sun shafts", press_lens, lit_lens, 1},
        {"Contact shade", press_lens, lit_lens, 2},
        {"Bloom", press_lens, lit_lens, 3}, {"Film response", press_lens, lit_lens, 4});
  PANEL(CLOCK, EXHIBITS[CLOCK].x, EXHIBITS[CLOCK].z, 90,
        {HOUR_NAMES[0], press_hour, lit_hour, 0}, {HOUR_NAMES[1], press_hour, lit_hour, 1},
        {HOUR_NAMES[2], press_hour, lit_hour, 2}, {HOUR_NAMES[3], press_hour, lit_hour, 3});
  PANEL(DRAGON, ON_PLINTH, 0, 0,
        {"Tinted by depth", press_variant, lit_choice, PAIR(DRAGON, 0)},
        {"Tinted at the surface", press_variant, lit_choice, PAIR(DRAGON, 1)},
        {"Turn", press_spin, lit_spin, DRAGON});
  PANEL(PRISM, ON_PLINTH, 0, 0,
        {"No dispersion", press_dispersion, lit_choice, PAIR(PRISM, 0)},
        {"Natural", press_dispersion, lit_choice, PAIR(PRISM, 1)},
        {"Exaggerated", press_dispersion, lit_choice, PAIR(PRISM, 2)},
        {"Turn", press_spin, lit_spin, PRISM});
  PANEL(CHESS, ON_PLINTH, 0, 0, {"Hard sun", press_softness, lit_softness, 0},
        {"Real sun", press_softness, lit_softness, 1},
        {"Soft sun", press_softness, lit_softness, 2},
        {"Turn", press_spin, lit_spin, CHESS});
  PANEL(AMBER, ON_PLINTH, 0, 0, {"Air", press_ior, lit_ior, 0},
        {"Water", press_ior, lit_ior, 1}, {"Amber", press_ior, lit_ior, 2},
        {"Diamond", press_ior, lit_ior, 3});
  PANEL(FOX, -3.7f, -20.4f, 0, {"Look around", press_clip, lit_choice, PAIR(FOX, 0)},
        {"Walk", press_clip, lit_choice, PAIR(FOX, 1)},
        {"Run", press_clip, lit_choice, PAIR(FOX, 2)});
  PANEL(WALKER, -4.0f, -24.6f, 0, {"Freeze", press_pace, lit_choice, PAIR(WALKER, 0)},
        {"Slow motion", press_pace, lit_choice, PAIR(WALKER, 1)},
        {"Real time", press_pace, lit_choice, PAIR(WALKER, 2)},
        {"Backwards", press_pace, lit_choice, PAIR(WALKER, 3)});
  PANEL(SPHERE, ON_PLINTH, 0, 0, {"Freeze", press_pace, lit_choice, PAIR(SPHERE, 0)},
        {"Slow motion", press_pace, lit_choice, PAIR(SPHERE, 1)},
        {"Real time", press_pace, lit_choice, PAIR(SPHERE, 2)},
        {"Turn", press_spin, lit_spin, SPHERE});
  PANEL(LOOSE, 5.8f, -21.4f, 90, {"Stack them again", press_crates, NULL, 0},
        {"Moon gravity", press_crates, lit_gravity, 1},
        {"Clear the balls", press_crates, NULL, 2});
  PANEL(FLOORS, -9.0f, -12.4f, 45, {"Walk it for me", press_listen, lit_listen, 0});
  PANEL(CHIMES, -12.5f, -17.4f, 90, {"Brass", press_bars, lit_bars, OBS_SURFACE_METAL},
        {"Wood", press_bars, lit_bars, OBS_SURFACE_WOOD},
        {"Glass", press_bars, lit_bars, OBS_SURFACE_GLASS},
        {"Play something", press_tune, lit_tune, 0});
  PANEL(ORBIT, -11.6f, -14.6f, 0, {"Let it wander", press_sound, lit_sound, 0},
        {"Headphone 3D", press_sound, lit_sound, 1},
        {"Room echo", press_sound, lit_sound, 2});
  PANEL(GLOW, -19.6f, -21.2f, 0, {"Breathe", press_glow, lit_glow, 0},
        {"Bloom", press_lens, lit_lens, 3});
  PANEL(WAVES, ON_PLINTH, 0, 0, {"One by one", press_clip, lit_choice, PAIR(WAVES, 0)},
        {"The wave", press_clip, lit_choice, PAIR(WAVES, 1)},
        {"Pulse", press_clip, lit_choice, PAIR(WAVES, 2)});
  PANEL(PRISMS, ON_PLINTH, 0, 0,
        {"No dispersion", press_dispersion, lit_choice, PAIR(PRISMS, 0)},
        {"Natural", press_dispersion, lit_choice, PAIR(PRISMS, 1)},
        {"Exaggerated", press_dispersion, lit_choice, PAIR(PRISMS, 2)});
  PANEL(LAB, ON_PLINTH, 0, 0, {"Smoother", press_lab, NULL, 0},
        {"Rougher", press_lab, NULL, 1}, {"Metal", press_lab, lit_lab, 2},
        {"Clear glass", press_lab, lit_lab, 3}, {"Next colour", press_lab, NULL, 4});
  PANEL(DOMINO, -12.2f, -21.8f, 0, {"Push", press_domino, NULL, 1},
        {"Set up again", press_domino, NULL, 0});
  PANEL(BOOMBOX, ON_PLINTH, 0, 0, {"Play", press_music, lit_music, 0},
        {"Turn", press_spin, lit_spin, BOOMBOX});
  PANEL(BOTTLE, ON_PLINTH, 0, 0, {"Tap", press_tap, NULL, BOTTLE},
        {"Turn", press_spin, lit_spin, BOTTLE},
        {"Without normal map", press_strip, lit_strip, PAIR(BOTTLE, 1)});
  PANEL(CAMERA, 0.75f, -31.4f, 90, {"Take a photograph", press_shutter, NULL, 0},
        {"Turn", press_spin, lit_spin, CAMERA});
  PANEL(FISH, ON_PLINTH, 0, 0, {"Turn", press_spin, lit_spin, FISH},
        {"Bare clay", press_strip, lit_strip, PAIR(FISH, 2)});
  PANEL(WATCH, ON_PLINTH, 0, 0, {"White", press_variant, lit_choice, PAIR(WATCH, 0)},
        {"Midnight gold", press_variant, lit_choice, PAIR(WATCH, 1)},
        {"Green", press_variant, lit_choice, PAIR(WATCH, 2)},
        {"Red", press_variant, lit_choice, PAIR(WATCH, 3)},
        {"Turn", press_spin, lit_spin, WATCH});
  PANEL(TOYCAR, ON_PLINTH, 0, 0, {"Tap", press_tap, NULL, TOYCAR},
        {"Turn", press_spin, lit_spin, TOYCAR},
        {"Without normal map", press_strip, lit_strip, PAIR(TOYCAR, 1)});
  PANEL(CONCEPT, 1.2f, -35.6f, 90, {"Carmine", press_variant, lit_choice, PAIR(CONCEPT, 0)},
        {"Pearl", press_variant, lit_choice, PAIR(CONCEPT, 1)},
        {"Graphite", press_variant, lit_choice, PAIR(CONCEPT, 2)},
        {"Turn", press_spin, lit_spin, CONCEPT});
  PANEL(TEACUP, ON_PLINTH, 0, 0, {"Tap", press_tap, NULL, TEACUP},
        {"Turn", press_spin, lit_spin, TEACUP});
  PANEL(CHAIR, -4.75f, -41.7f, 90, {"Mango", press_variant, lit_choice, PAIR(CHAIR, 0)},
        {"Peacock", press_variant, lit_choice, PAIR(CHAIR, 1)},
        {"Turn", press_spin, lit_spin, CHAIR});
  PANEL(SOFA, -2.4f, -41.5f, 90, {"Champagne", press_variant, lit_choice, PAIR(SOFA, 0)},
        {"Navy", press_variant, lit_choice, PAIR(SOFA, 1)},
        {"Grey", press_variant, lit_choice, PAIR(SOFA, 2)},
        {"Black", press_variant, lit_choice, PAIR(SOFA, 3)},
        {"Rose", press_variant, lit_choice, PAIR(SOFA, 4)});
  PANEL(OPAL, ON_PLINTH, 0, 0, {"Tap", press_tap, NULL, OPAL},
        {"Turn", press_spin, lit_spin, OPAL});
  PANEL(BARN, ON_PLINTH, 0, 0, {"Switch on", press_filament, lit_filament, 0},
        {"Turn", press_spin, lit_spin, BARN});
  PANEL(FRIDGE, 4.6f, -42.4f, 90, {"Open the door", press_door, lit_door, FRIDGE});
  PANEL(GARAGE, -15.9f, -33.0f, 90, {"Scrap", press_paint, lit_choice, PAIR(GARAGE, 0)},
        {"Yellow", press_paint, lit_choice, PAIR(GARAGE, 1)},
        {"Blue", press_paint, lit_choice, PAIR(GARAGE, 2)},
        {"Armour", press_armour, lit_armour, 0},
        {"Engine", press_engine, lit_engine, 0}, {"Rev it", press_rev, NULL, 0});
  PANEL(COALS, ON_PLINTH, 0, 0, {"Blow on them", press_coals, lit_coals, 0},
        {"Tap the pot", press_tap, NULL, COALS});
  PANEL(PLANT, ON_PLINTH, 0, 0, {"Freeze", press_pace, lit_choice, PAIR(PLANT, 0)},
        {"Slow motion", press_pace, lit_choice, PAIR(PLANT, 1)},
        {"Real time", press_pace, lit_choice, PAIR(PLANT, 2)});
  PANEL(SKELETONS, -18.5f, -42.0f, 90,
        {"Freeze", press_pace, lit_choice, PAIR(SKELETONS, 0)},
        {"Slow motion", press_pace, lit_choice, PAIR(SKELETONS, 1)},
        {"Real time", press_pace, lit_choice, PAIR(SKELETONS, 2)},
        {"Backwards", press_pace, lit_choice, PAIR(SKELETONS, 3)});
  PANEL(FIGURE, -11.3f, -42.2f, 90, {"Freeze", press_pace, lit_choice, PAIR(FIGURE, 0)},
        {"Slow motion", press_pace, lit_choice, PAIR(FIGURE, 1)},
        {"Real time", press_pace, lit_choice, PAIR(FIGURE, 2)},
        {"Turn", press_spin, lit_spin, FIGURE});
  PANEL(WIND, EXHIBITS[WIND].x, EXHIBITS[WIND].z, 180, {"Still", press_wind, lit_wind, 0},
        {"Breeze", press_wind, lit_wind, 1}, {"Gale", press_wind, lit_wind, 2});
  PANEL(ARENA, -15.1f, 1.62f, 270, {"Let the big ball go", obs_hall_arena, NULL, 0},
        {"Whole again", obs_hall_arena, NULL, 1},
        {"Invincible", obs_hall_arena, obs_hall_arena_lit, 2},
        {"Throw iron, fast", obs_hall_arena, obs_hall_arena_lit, 3});
  PANEL(BOTTLES, -17.75f, -1.15f, 90, {"Clear", obs_hall_bottle, NULL, 0},
        {"Green", obs_hall_bottle, NULL, 1}, {"Amber", obs_hall_bottle, NULL, 2},
        {"Steel", obs_hall_bottle, NULL, 3});
  PANEL(CRUSHER, -10.25f, -1.1f, 90, {"Glass", obs_hall_sample, obs_hall_sample_lit, 0},
        {"Stone", obs_hall_sample, obs_hall_sample_lit, 1},
        {"Timber", obs_hall_sample, obs_hall_sample_lit, 2},
        {"Steel", obs_hall_sample, obs_hall_sample_lit, 3},
        {"Invincible", obs_hall_sample, obs_hall_sample_lit, 4},
        {"Press", obs_hall_sample, obs_hall_sample_lit, 5});
  PANEL(WEIGHTS, -16.75f, 10.45f, 270, {"Add 20 kg", obs_hall_weight, NULL, 0},
        {"New glass", obs_hall_weight, NULL, 1},
        {"Twice as thick", obs_hall_weight, obs_hall_weight_lit, 2});
  PANEL(LANTERN, 16.1f, -5.0f, 180, {"Light it", press_lamp, lit_lamp, 0});
  PANEL(SCULPTURE, 20.4f, -17.3f, 90, {"Move", press_sculpture, lit_sculpture, 0},
        {"Melt", press_sculpture, NULL, 1},
        {"Chrome", press_sculpture, lit_sculpture, 2});
}

/// Lifecycle

bool obs_museum_requested(int argc, char **argv) {
  const char *value = getenv("OBSIDIAN_MUSEUM");
  return (argc == 2 && !strcmp(argv[1], "--museum")) ||
         (value && !strcmp(value, "1"));
}

static void go_home(void) {
  obs_museum_place((float[]){0.5f, ground_height(0.5f, 7.5f) + 0.02f, 7.5f},
                   -90.0f, 2.0f);
}

/* Loaders name a mesh after its node, or after its place in the file. */
static size_t part_of(ExhibitId id, const char *word) {
  const GLTFInstance *instance = instance_of(id);
  for (size_t i = 0; instance && i < instance->mesh_count; ++i) {
    const Mesh *m = &scene->meshes.items[instance->mesh_start_index + i];
    if (m->name && strstr(m->name, word))
      return instance->mesh_start_index + i;
  }
  return SIZE_MAX;
}

static void find_lantern(void) {
  const GLTFInstance *instance = instance_of(LANTERN);
  for (size_t i = 0; instance && i < instance->mesh_count; ++i) {
    const Mesh *m = &scene->meshes.items[instance->mesh_start_index + i];
    if (m->name && strstr(m->name, "LanternPole_Lantern"))
      museum.lantern_mesh = instance->mesh_start_index + i;
  }
}

static void lantern_position(float out[3]) {
  if (museum.lantern_mesh == SIZE_MAX) {
    out[0] = EXHIBITS[LANTERN].x;
    out[1] = 1.4f;
    out[2] = EXHIBITS[LANTERN].z;
    return;
  }
  Mesh *m = &scene->meshes.items[museum.lantern_mesh];
  vec3 middle, at;
  glm_vec3_center(m->aabbMin, m->aabbMax, middle);
  glm_mat4_mulv3(m->model, middle, 1.0f, at);
  memcpy(out, at, sizeof(vec3));
}

/* The cars share one origin, so each gets its shape by hand. */
static void build_garage(void) {
  static const float middle[2][3] = {{-1.35f, 0.85f, -0.75f}, {1.05f, 1.35f, 0.80f}};
  static const float half[2][3] = {{1.02f, 0.72f, 2.25f}, {1.02f, 1.30f, 2.25f}};
  const Exhibit *e = &EXHIBITS[GARAGE];
  for (int i = 0; i < 2 && instance_of(GARAGE); ++i) {
    const float at[3] = {e->x + middle[i][0], middle[i][1], e->z + middle[i][2]};
    void *body = physics_body_create(2, at, half[i], 0.0f, 0.7f, 0.0f);
    museum.stages[GARAGE + i].body = body;
    obs_matter_add_model(physics_body_id(body), e->path,
                         (float[]){2 * half[i][0], 2 * half[i][1], 2 * half[i][2]},
                         OBS_SURFACE_METAL);
  }
  museum.spots[GARAGE] = (Spot){{e->x - 1.3f, 1.0f, e->z - 0.5f}, 5.0f};
  museum.spots[RAISED] = (Spot){{e->x + 1.3f, 2.0f, e->z + 0.8f}, 4.6f};
  museum.spots[PROPS].reach = 3.6f;
}

static void build_arena(void) { obs_hall_exhibit(OBS_HALL_ARENA); }
static void build_bottles(void) { obs_hall_exhibit(OBS_HALL_BOTTLES); }
static void build_press(void) { obs_hall_exhibit(OBS_HALL_PRESS); }
static void build_weights(void) { obs_hall_exhibit(OBS_HALL_WEIGHTS); }

/* Exhibits made here rather than loaded. */
static void (*const BUILDERS[EXHIBIT_COUNT])(void) = {
    [CHART] = build_material_chart, [LOOSE] = build_playground,
    [DOMINO] = build_dominoes,      [SCULPTURE] = build_sculpture,
    [FLOORS] = build_floors,        [CHIMES] = build_chimes,
    [GLOW] = build_glow,            [LAB] = build_lab,
    [GARAGE] = build_garage,        [ARENA] = build_arena,
    [BOTTLES] = build_bottles,      [CRUSHER] = build_press,
    [WEIGHTS] = build_weights};

static void see_with(const float view[3]) {
  camera.fov = view[0];
  camera.near_plane = view[1];
  camera.far_plane = view[2];
}

bool obs_museum_init(void) {
  if (museum.ready)
    return true;
  const float unit = fmaxf((float)context.drawExtent.height / 1080.0f, 0.6f);
  museum.wall_font = load_interface_font(160);
  museum.title_font = load_interface_font((int)lroundf(28.0f * unit));
  museum.note_font = load_interface_font((int)lroundf(17.0f * unit));
  physics_init();
  if (!physics_is_initialized())
    return false;

  CTX_LIGHTING(&context)->ambientIntensity = 0.4f;
  shadowSettings.max_distance = 90.0f;
  shadowSettings.sun_angle_deg = 1.1f;
  postSettings = (ObsPostSettings){.curve = OBS_TONE_AGX,
                                   .auto_exposure = true,
                                   .saturation = 1.18f,
                                   .bloom = 0.055f,
                                   .vignette = 0.28f,
                                   .grain = 0.012f,
                                   .occlusion = 0.85f};
  museum.day = HOURS[0];
  museum.hour_mix = 1.0f;
  apply_daylight(&museum.day);

  obs_build_finishes();
  SceneTree *tree = &scene->tree;
  int32_t first = tree->count;
  build_pavilion();
  obs_hall_build();
  if (!build_meadow())
    return false;
  build_lamps();
  scene_tree_group(tree, "Building", first);

  sceneAnimationLooping = true;
  const int32_t exhibits = tree->count;
  for (size_t i = 0; i < EXHIBIT_COUNT; ++i) {
    first = tree->count;
    place_exhibit(i);
    if (BUILDERS[i])
      BUILDERS[i]();
    scene_tree_group(tree, EXHIBITS[i].title, first);
  }
  scene_tree_group(tree, "Exhibits", exhibits);
  museum.stages[FRIDGE].speed = museum.stages[FRIDGE].pace = 0.0f;
  museum.stages[PLANT].choice = museum.stages[SKELETONS].choice =
      museum.stages[FIGURE].choice = 2;
  /* Files may open on another edition than the first button names. */
  static const ExhibitId editions[] = {WATCH, CONCEPT, CHAIR, SOFA, GARAGE, RAISED};
  for (size_t i = 0; i < sizeof(editions) / sizeof(editions[0]); ++i)
    if (instance_of(editions[i]))
      (void)obs_gltf_variants_apply(museum.stages[editions[i]].variants, scene,
                                    instance_of(editions[i]), 0);
  museum.filament_mesh = part_of(BARN, "Filament");
  museum.coal_mesh = part_of(COALS, "Coals");
  museum.stages[WALKER].choice = museum.stages[SPHERE].choice = 2;
  museum.stages[PRISM].choice = museum.stages[PRISMS].choice = 1;
  museum.stages[AMBER].choice = 2;
  find_lantern();
  first = tree->count;
  museum.stand_in = sphere_at((float[]){0.0f, -8.0f, 0.0f}, 0.01f, PLASTER);
  scene->meshes.items[museum.stand_in].visible = false;
  build_panels();
  scene_tree_group(tree, "Buttons", first);
  press_ior(2);
  bake_ambient();
  museum.wind = museum.wind_wanted = WINDS[1];
  museum.headphones = museum.echo = museum.orbiting = true;

  camera.active = false; /* the editor's fly camera stays out of the way */
  camera.use_look_at = false;
  memcpy(museum.view, (float[]){62.0f, 0.04f, 400.0f}, sizeof(museum.view));
  see_with(museum.view);
  dofSettings = OBS_DOF_SETTINGS_DEFAULT;
  museum.focus = 1.0f / 6.0f;
  museum.lens_motor = OBS_AUTOFOCUS_DEFAULT;
  museum.aperture = dofSettings.aperture;
  museum.focus_wanted = 6.0f;

  museum.visitor = obs_character_create((float[]){0.5f, MEADOW, 6.5f}, NULL);
  if (!museum.visitor)
    return false;
  go_home();
  ObsMuseumPlaces places = {.breeze = {{19.0f, 2.5f, -4.0f}, {17.0f, 3.0f, -24.0f},
                                       {-14.0f, 2.5f, 2.0f}},
                            .crickets = {16.0f, 0.0f, -14.0f}};
  lantern_position(places.flame);
  memcpy(places.coals, (float[]){EXHIBITS[COALS].x, 1.1f, EXHIBITS[COALS].z},
         sizeof(places.coals));
  obs_matter_measure();
  obs_museum_sound_init(&places);
  obs_build_acoustics();
  museum.hint_alpha = 1.0f;
  museum.ready = true;
  printf("[Museum] %d exhibits, %d buttons, sound: %s\n", EXHIBIT_COUNT,
         obs_panel_count(), obs_spatial_backend());
  return true;
}

void obs_museum_shutdown(void) {
  obs_museum_sound_shutdown();
  obs_matter_shutdown();
  obs_hall_clear();
  obs_shatter_shutdown();
  obs_character_destroy(museum.visitor);
  museum.visitor = NULL;
  vkDeviceWaitIdle(context.device); /* the last frame may still draw text */
  obs_build_shutdown();
  obs_panel_clear();
  obs_mesh_links_clear(&museum.links);
  obs_authored_clear();
  for (size_t i = 0; i < EXHIBIT_COUNT; ++i) {
    obs_gltf_variants_close(museum.stages[i].variants);
    museum.stages[i].variants = NULL;
  }
  destroy_font(museum.title_font);
  destroy_font(museum.note_font);
  destroy_font(museum.wall_font);
  museum.title_font = museum.note_font = museum.wall_font = NULL;
  museum.ready = false;
}

/// Input

static void on_wheel(GLFWwindow *window, double x, double y) {
  if (!obs_play_mode_available() || obs_playing())
    museum.wheel += y;
  else if (museum.editor_wheel)
    museum.editor_wheel(window, x, y);
}

ObsMuseumInput obs_museum_poll(GLFWwindow *window) {
  ObsMuseumInput in = {0};
  const bool focused = glfwGetWindowAttrib(window, GLFW_FOCUSED);
  const bool tapped = obs_play_escape_take();
  const bool escape =
      tapped || glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS;
  const bool click =
      glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
  double x, y;
  if (museum.clock == 0.0f) {
    museum.editor_wheel = glfwSetScrollCallback(window, on_wheel);
    museum.capture = true;
  }
  if (tapped || (escape && !museum.escape_held)) {
    if (obs_play_mode_available()) {
      museum.escape_held = true;
      obs_set_playing(false);
      return in;
    }
    if (museum.captured) {
      glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
      museum.captured = false;
    } else {
      glfwSetWindowShouldClose(window, GLFW_TRUE);
    }
  }
  museum.escape_held = escape;
  /* Capture on the first frame and again after a click. */
  if (!museum.captured && focused &&
      ((click && !museum.click_held) || museum.capture)) {
    museum.capture = false;
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
    if (glfwRawMouseMotionSupported())
      glfwSetInputMode(window, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
    glfwGetCursorPos(window, &museum.cursor[0], &museum.cursor[1]);
    museum.captured = true;
    museum.click_held = click;
  }
  const float wheel = (float)museum.wheel;
  museum.wheel = 0.0;
  if (!museum.captured || !focused) {
    museum.click_held = click;
    glfwGetCursorPos(window, &museum.cursor[0], &museum.cursor[1]);
    return in;
  }
  glfwGetCursorPos(window, &x, &y);
  in.look[0] = (float)(x - museum.cursor[0]) * 0.055f;
  in.look[1] = (float)(museum.cursor[1] - y) * 0.055f;
  museum.cursor[0] = x;
  museum.cursor[1] = y;
#define HELD(key) (glfwGetKey(window, GLFW_KEY_##key) == GLFW_PRESS)
  in.move[0] = (float)(HELD(D) || HELD(RIGHT)) - (float)(HELD(A) || HELD(LEFT));
  in.move[1] = (float)(HELD(W) || HELD(UP)) - (float)(HELD(S) || HELD(DOWN));
  in.jump = HELD(SPACE);
  in.sprint = HELD(LEFT_SHIFT);
  in.crouch = HELD(LEFT_CONTROL) || HELD(C);
  in.toggle_focus = HELD(F) && !museum.focus_held;
  museum.focus_held = HELD(F);
#undef HELD
  if (glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS)
    in.lens = wheel;
  else
    in.focus = wheel;
  in.click = click && !museum.click_held;
  museum.click_held = click;
  return in;
}

/// Frame

void obs_museum_place(const float feet[3], float yaw, float pitch) {
  obs_character_teleport(museum.visitor, feet);
  museum.yaw = yaw;
  museum.pitch = pitch;
}

static ObsGround under(const float feet[3]) {
  return obs_matter_touched((float[]){feet[0], feet[1] + 0.25f, feet[2]},
                            (float[]){0.0f, -1.0f, 0.0f}, 0.9f);
}

static void throw_ball(const float eye[3], const vec3 aim) {
  Body *b = &museum.bodies[museum.balls + museum.next_ball];
  Mesh *m = &scene->meshes.items[b->mesh];
  museum.next_ball = (museum.next_ball + 1) % BALLS;
  if (obs_hall_iron() != (m->mass > 2.0f)) {
    const bool iron = obs_hall_iron();
    m->mass = iron ? 33.0f : 1.5f; /* what a ball of that size weighs */
    m->metallicFactor = iron ? 1.0f : 0.0f;
    glm_vec3_copy(iron ? (vec3){0.28f, 0.28f, 0.30f} : (vec3){0.64f, 0.026f, 0.004f},
                  m->baseColorFactor);
  }
  place_body(b->mesh, (float[]){eye[0] + aim[0] * 0.5f, eye[1] + aim[1] * 0.5f - 0.1f,
                                eye[2] + aim[2] * 0.5f}, 0.0f);
  m->visible = true;
  const float lift = museum.light_gravity ? 0.4f : 1.6f;
  const float fast = obs_hall_iron() ? 24.0f : 9.0f;
  const float v[3] = {aim[0] * fast, aim[1] * fast + (obs_hall_iron() ? 0.4f : lift),
                      aim[2] * fast};
  (void)physics_mesh_set_motion_quality(m, 1); /* it covers its own length in a step */
  physics_mesh_set_velocity(m, false, v);
  memcpy(b->speed, v, sizeof(v));
  b->moving = true;
  b->quiet = 0.0f;
  obs_museum_sound_throw(fast, b->size);
}

/* Whatever changes speed faster than gravity can explain has hit something. */
static void listen_for_impacts(float dt) {
  const float gravity = museum.light_gravity ? -1.62f : -9.81f;
  int voices = 0;
  for (size_t i = 0; i < museum.body_count; ++i) {
    Body *b = &museum.bodies[i];
    Mesh *m = &scene->meshes.items[b->mesh];
    bool active = false;
    if (!m->visible || !physics_mesh_is_active(m, &active) || !active) {
      b->moving = false;
      continue;
    }
    float v[3];
    if (!physics_mesh_get_velocity(m, false, v))
      continue;
    vec3 change = {v[0] - b->speed[0], v[1] - b->speed[1] - gravity * dt,
                   v[2] - b->speed[2]};
    memcpy(b->speed, v, sizeof(v));
    b->quiet = fmaxf(b->quiet - dt, 0.0f);
    const float force = glm_vec3_norm(change);
    if (!b->moving) { /* just woken: nothing to compare with yet */
      b->moving = true;
      continue;
    }
    if (force < 0.75f || b->quiet > 0.0f || voices >= 4)
      continue;
    b->quiet = 0.07f;
    ++voices;
    const float *at = m->model[3];
    for (int k = 0; k < BARS; ++k)
      if (fabsf(at[2] - museum.bars[k].at[2]) < 0.4f &&
          fabsf(at[0] - museum.bars[k].at[0]) < 0.24f &&
          fabsf(at[1] - museum.bars[k].at[1]) < bar_length(k) / 2 + 0.15f) {
        strike(k, fminf(force / 11.0f, 1.0f));
        goto next;
      }
    /* The push came from the surface, so look for it the other way. */
    vec3 toward, from;
    glm_vec3_scale(change, -1.0f / force, toward);
    glm_vec3_scale(toward, b->size * 0.62f, from);
    glm_vec3_add(from, (float *)at, from);
    const ObsGround struck = obs_matter_touched(from, toward, 0.35f);
    const bool ball = m->collider_type == 2;
    const ObsBody striker =
        obs_matter_of_mesh(m, ball ? OBS_SURFACE_COUNT : OBS_SURFACE_WOOD);
    obs_museum_sound_hit(&struck, &striker, force, at);
  next:;
  }
}

static void update_stages(float dt) {
  for (size_t i = 0; i < EXHIBIT_COUNT; ++i) {
    Stage *stage = &museum.stages[i];
    GLTFInstance *instance = instance_of((ExhibitId)i);
    if (!EXHIBITS[i].path || !instance)
      continue;
    stage->turning += (stage->spin - stage->turning) * (1.0f - expf(-2.5f * dt));
    if (fabsf(stage->turning) > 0.02f) {
      stage->turn = fmodf(stage->turn + stage->turning * dt, 360.0f);
      mat4 m;
      glm_translate_make(m, stage->center);
      glm_rotate_y(m, glm_rad(stage->turn), m);
      glm_translate(m, (vec3){-stage->center[0], -stage->center[1],
                              -stage->center[2]});
      glm_mat4_mul(m, stage->rest, instance->instance_transform);
    }
    ObsClipPlayback *play = &instance->playback;
    const OmdlSceneGraph *graph = (const OmdlSceneGraph *)instance->gltf_data;
    if (!graph || !graph->anim_count)
      continue;
    /* Time has momentum, so stopping looks like stopping. */
    stage->pace += (stage->speed - stage->pace) * (1.0f - expf(-4.0f * dt));
    const float length =
        graph->anims[play->clip < graph->anim_count ? play->clip : 0].duration;
    play->time += stage->pace * dt;
    if (stage->once && length > 0.0f && play->time >= length) {
      stage->once = false; /* back where it began: stay there */
      stage->speed = stage->pace = 0.0f;
      play->time = 0.0f;
    }
    if (length > 0.0f)
      play->time -= length * floorf(play->time / length);
    play->from_time += stage->pace * dt;
    play->fade = fmaxf(play->fade - dt / 0.35f, 0.0f);
  }
}

/* Offers a light; once the shader has all it can take, the farthest gives way. */
static void add_light(const float at[3], float radius, const float color[3],
                      float power) {
  LightingData *lighting = CTX_LIGHTING(&context);
  if (power <= 0.0f)
    return;
  int slot = lighting->pointLightCount;
  if (slot >= LIGHTS) {
    float farthest = glm_vec3_distance2((float *)at, camera.position);
    for (int i = 0; i < LIGHTS; ++i) {
      const float away =
          glm_vec3_distance2(lighting->pointLights[i].position, camera.position);
      if (away > farthest) {
        farthest = away;
        slot = i;
      }
    }
    if (slot >= LIGHTS)
      return;
  } else {
    ++lighting->pointLightCount;
  }
  PointLight *p = &lighting->pointLights[slot];
  glm_vec4_copy((vec4){at[0], at[1], at[2], radius}, p->position);
  glm_vec4_copy((vec4){color[0], color[1], color[2], power}, p->color);
}

/* The light a mesh throws, as that mesh was moved, tinted and dimmed. */
static void light_of(size_t mesh, const float at[3], float radius,
                     const float color[3], float power) {
  vec3 place = {at[0], at[1], at[2]}, tint = {color[0], color[1], color[2]};
  obs_authored_follow(mesh, place, tint, &power);
  if (power > 0.0f && scene->meshes.items[mesh].visible)
    add_light(place, radius, tint, power);
}

static void update_small_lights(float dt) {
  museum.flash *= expf(-14.0f * dt);
  if (museum.flash > 0.01f)
    add_light((float[]){EXHIBITS[CAMERA].x + 0.3f, 1.9f, EXHIBITS[CAMERA].z + 0.5f},
              14.0f, (float[]){0.9f, 0.95f, 1.0f}, 420.0f * museum.flash);
  /* Coals breathe by themselves and flare when blown on. */
  museum.embers += ((museum.blowing ? 1.0f : 0.25f) - museum.embers) *
                   (1.0f - expf(-1.6f * dt));
  const float heat = museum.embers * (1.0f + 0.10f * sinf(museum.clock * 1.7f) +
                                      0.06f * sinf(museum.clock * 5.3f));
  if (museum.coal_mesh != SIZE_MAX) {
    scene->meshes.items[museum.coal_mesh].emissiveStrength = 9.0f * heat;
    markMeshDirty(&context, (uint32_t)museum.coal_mesh);
    light_of(museum.coal_mesh,
             (float[]){EXHIBITS[COALS].x, 1.45f, EXHIBITS[COALS].z}, 4.0f,
             (float[]){1.0f, 0.34f, 0.08f}, 5.0f * heat);
  }
  if (museum.filament_mesh != SIZE_MAX) {
    Mesh *m = &scene->meshes.items[museum.filament_mesh];
    const float glow = museum.filament ? 26.0f : 0.0f;
    if (m->emissiveStrength != glow) {
      m->emissiveStrength = glow;
      markMeshDirty(&context, (uint32_t)museum.filament_mesh);
    }
    if (museum.filament)
      light_of(museum.filament_mesh,
               (float[]){EXHIBITS[BARN].x, 1.25f, EXHIBITS[BARN].z + 0.25f}, 6.0f,
               (float[]){1.0f, 0.62f, 0.28f}, 9.0f);
  }
}

static void update_daylight(float dt) {
  if (museum.hour != museum.hour_shown && museum.hour_mix > 0.4f &&
      obs_build_ambient_show((size_t)museum.hour))
    museum.hour_shown = museum.hour;
  if (museum.hour_mix < 1.0f) {
    museum.hour_mix = fminf(museum.hour_mix + dt / 1.8f, 1.0f);
    const float t = smooth(0.0f, 1.0f, museum.hour_mix);
    const float *a = (const float *)&museum.day_from;
    const float *b = (const float *)&HOURS[museum.hour];
    float *mixed = (float *)&museum.day;
    for (size_t i = 0; i < sizeof(museum.day) / sizeof(float); ++i)
      mixed[i] = a[i] + (b[i] - a[i]) * t;
  }
  apply_daylight(&museum.day);

  LightingData *lighting = CTX_LIGHTING(&context);
  lighting->pointLightCount = 0;
  /* By day the lamps only give shaded exhibits some shape. */
  const float lamps = 0.12f + 0.88f * smooth(0.15f, 1.0f, museum.day.night);
  for (int i = 0; i < LAMPS; ++i) {
    lamp_glow(museum.lamps[i], LAMP_COLOR, 0.8f + 5.0f * lamps);
    light_of(museum.lamps[i],
             (float[]){LAMP_AT[i][0], LAMP_AT[i][1] - 0.15f, LAMP_AT[i][2]}, 11.0f,
             LAMP_COLOR, 44.0f * lamps);
  }
  museum.flame += ((museum.lamp_on ? 1.0f : 0.0f) - museum.flame) *
                  (1.0f - expf(-5.0f * dt));
  if (museum.lantern_mesh != SIZE_MAX) {
    /* Two slow beats and a quick one never quite repeat. */
    const float flicker = 1.0f + 0.05f * sinf(museum.clock * 11.3f) +
                          0.05f * sinf(museum.clock * 7.1f) +
                          0.03f * sinf(museum.clock * 23.0f);
    const float level = museum.flame < 0.01f ? 0.0f : museum.flame * flicker;
    Mesh *m = &scene->meshes.items[museum.lantern_mesh];
    if (m->emissiveStrength != 9.0f * level) {
      m->emissiveStrength = 9.0f * level;
      markMeshDirty(&context, (uint32_t)museum.lantern_mesh);
    }
    if (level > 0.0f) {
      float at[3];
      lantern_position(at);
      at[1] -= 0.25f;
      light_of(museum.lantern_mesh, at, 13.0f, (float[]){1.0f, 0.52f, 0.20f},
               22.0f * level);
    }
  }
  update_small_lights(dt);
}

static void update_moving_parts(float dt) {
  /* Bars swing from the rail and settle. */
  for (int i = 0; i < BARS; ++i) {
    museum.bars[i].rest = fmaxf(museum.bars[i].rest - dt, 0.0f);
    float *swing = &museum.bars[i].swing, *speed = &museum.bars[i].swing_speed;
    if (fabsf(*swing) < 1.0e-4f && fabsf(*speed) < 1.0e-3f)
      continue;
    *speed += (-22.0f * *swing - 1.1f * *speed) * dt;
    *swing += *speed * dt;
    Mesh *m = &scene->meshes.items[museum.bars[i].mesh];
    const float half = bar_length(i) / 2;
    glm_translate_make(m->model, (vec3){museum.bars[i].at[0], BAR_TOP,
                                        museum.bars[i].at[2]});
    glm_rotate_x(m->model, *swing, m->model);
    glm_translate(m->model, (vec3){0.0f, -half, 0.0f});
    glm_mat4_copy(m->model, m->local_transform);
    markMeshDirty(&context, (uint32_t)museum.bars[i].mesh);
  }
  if (museum.tune >= 0.0f) {
    /* note, beat; an eighth is 0.21 s */
    static const struct { int8_t bar; uint8_t at; } tune[] = {
        {4, 0}, {2, 2}, {3, 4}, {4, 6}, {5, 8}, {0, 8}, {7, 11}, {6, 12}, {5, 14},
        {4, 16}, {1, 16}, {3, 19}, {2, 20}, {1, 22}, {2, 24}, {3, 26}, {0, 28},
        {4, 28}, {5, 30}, {7, 32}, {2, 32}, {6, 35}, {5, 36}, {4, 38}, {5, 40},
        {3, 40}, {0, 44}, {5, 44}};
    const int notes = (int)(sizeof(tune) / sizeof(tune[0]));
    museum.tune += dt;
    while (museum.tune_note < notes &&
           museum.tune >= 0.21f * (float)tune[museum.tune_note].at) {
      strike(tune[museum.tune_note].bar, 0.38f);
      ++museum.tune_note;
    }
    if (museum.tune_note >= notes)
      museum.tune = -1.0f;
  }
  if (museum.wall_clock > 0.0f) { /* an unseen visitor crosses the floors */
    const int before = (int)(museum.wall_clock / 0.52f);
    museum.wall_clock += dt;
    const int step = (int)(museum.wall_clock / 0.52f);
    if (step >= 21) {
      museum.wall_clock = 0.0f;
    } else if (step != before) {
      const int patch = step / 3;
      const ObsCharacterEvent event = {.type = OBS_CHARACTER_FOOTSTEP,
                                       .surface = PATCHES[patch].surface,
                                       .foot = step & 1, .intensity = 0.45f};
      const ObsCharacterView ghost = {
          .feet = {patch_x(patch) + 0.5f - 0.5f * (float)(step % 3), 0.0f, -10.7f}};
      const ObsGround floor = under(ghost.feet);
      obs_museum_sound_character(&event, &ghost, &floor);
    }
  }
  if (museum.orbiting)
    museum.orbit_angle = fmodf(museum.orbit_angle + 0.75f * dt, GLM_PIf * 2.0f);
  const float orbit[3] = {
      EXHIBITS[ORBIT].x + 2.3f * cosf(museum.orbit_angle),
      1.55f + 0.35f * sinf(museum.orbit_angle * 2.0f),
      EXHIBITS[ORBIT].z + 2.0f * sinf(museum.orbit_angle)};
  Mesh *ball = &scene->meshes.items[museum.orbit_ball];
  glm_vec3_copy((float *)orbit, ball->model[3]);
  glm_vec3_copy((float *)orbit, ball->local_transform[3]);
  if (museum.orbiting)
    markMeshDirty(&context, (uint32_t)museum.orbit_ball);
  lamp_glow(museum.orbit_ball, (float[]){0.30f, 0.62f, 1.0f},
            museum.orbiting ? 3.0f : 0.0f);
  obs_museum_sound_hum(museum.orbiting, orbit);
  museum.rev += ((museum.engine ? 0.0f : -1.0f) - museum.rev) * (1.0f - expf(-1.3f * dt));
  obs_museum_sound_engine(museum.engine, museum.rev,
                          (float[]){EXHIBITS[GARAGE].x - 1.35f, 0.8f,
                                    EXHIBITS[GARAGE].z + 1.6f});

  if (museum.glow_pulse)
    museum.glow_clock += dt;
  for (int i = 0; i < GLOWS; ++i) {
    static const float hue[GLOWS][3] = {{1.0f, 0.22f, 0.10f}, {1.0f, 0.55f, 0.16f},
                                        {1.0f, 0.86f, 0.62f}, {0.30f, 0.75f, 1.0f},
                                        {0.42f, 0.34f, 1.0f}};
    const float breath = 0.55f + 0.45f * cosf(museum.glow_clock * 1.7f - 0.8f * (float)i);
    lamp_glow(museum.glows[i], hue[i], 0.6f * exp2f((float)i) * breath);
  }

  if (museum.sculpture_moves && museum.sculpture[0] >= 0) {
    museum.sculpture_clock += dt;
    const float t = museum.sculpture_clock;
    static const float part[4][4] = {{0.0f, 0.80f, 0.0f, 0.80f},
                                     {0.62f, 1.55f, 0.2f, 0.58f},
                                     {-0.45f, 2.05f, -0.15f, 0.52f},
                                     {0.25f, 2.75f, 0.05f, 0.36f}};
    for (int i = 0; i < 4; ++i) {
      if (museum.sculpture[i] < 0)
        continue;
      const float phase = t * (0.55f + 0.13f * (float)i) + 1.9f * (float)i;
      const float reach = i ? 0.42f : 0.08f;
      SdfPrimitive *p = &scene->sdfs[museum.sculpture[i]];
      glm_translate_make(
          p->inverseTransform,
          (vec3){-(museum.sculpture_at[0] + museum.sculpture_shift[i][0] + part[i][0] * cosf(0.4f * t) + reach * sinf(phase)),
                 -(museum.sculpture_at[1] + museum.sculpture_shift[i][1] + part[i][1] + 0.28f * reach * sinf(1.6f * phase)),
                 -(museum.sculpture_at[2] + museum.sculpture_shift[i][2] + part[i][2] + reach * cosf(phase * 0.9f))});
      if (museum.sculpture_size[i][0] > 0.0f)
        glm_vec4_copy(museum.sculpture_size[i], p->size);
      else
        glm_vec4_copy((vec4){part[i][3], part[i][3], part[i][3], 0.0f}, p->size);
    }
  }
  if (museum.sculpture[0] >= 0) {
    for (int i = 0; i < 4; ++i)
      if (museum.sculpture[i] >= 0) {
        SdfPrimitive *p = &scene->sdfs[museum.sculpture[i]];
        p->roughness = museum.sculpture_rough[i] > 0.0f ? museum.sculpture_rough[i] : 0.16f;
        p->smoothness += (museum.melt - p->smoothness) * (1.0f - expf(-4.0f * dt));
      }
    flushSdfSSBO();
  }

  museum.wind += (museum.wind_wanted - museum.wind) * (1.0f - expf(-1.2f * dt));
  obs_grass_set_wind(WIND_WAY[0], WIND_WAY[1], museum.wind);
}

static void update_focus(const ObsMuseumInput *input, float hit, float dt) {
  if (input->toggle_focus)
    museum.focus_mode = museum.focus_mode == FOCUS_AUTO ? FOCUS_OFF : FOCUS_AUTO;
  if (input->focus != 0.0f) {
    if (museum.focus_mode != FOCUS_MANUAL)
      museum.focus_wanted = fminf(1.0f / museum.focus, 60.0f);
    museum.focus_mode = FOCUS_MANUAL;
    museum.focus_wanted =
        glm_clamp(museum.focus_wanted * powf(1.14f, input->focus), 0.2f, 60.0f);
  }
  if (input->lens != 0.0f) {
    if (museum.focus_mode == FOCUS_OFF)
      museum.focus_mode = FOCUS_AUTO;
    museum.aperture =
        glm_clamp(museum.aperture * powf(1.18f, input->lens), 0.002f, 0.09f);
  }
  if (input->focus != 0.0f || input->lens != 0.0f || input->toggle_focus)
    museum.focus_shown = 1.8f;
  museum.focus_shown = fmaxf(museum.focus_shown - dt, 0.0f);

  /* Turning or running smears the picture anyway; a wide lens makes it worse. */
  const float turned = hypotf(input->look[0], input->look[1]) / fmaxf(dt, 1.0e-3f);
  const float busy = fmaxf(fminf(turned / 140.0f, 1.0f),
                           input->sprint && input->move[1] != 0.0f ? 0.6f : 0.0f);
  museum.restless += (busy - museum.restless) *
                     (1.0f - expf(-(busy > museum.restless ? 14.0f : 3.0f) * dt));
  float opening = 1.0f;
  if (museum.focus_mode == FOCUS_MANUAL) {
    museum.focus += (1.0f / museum.focus_wanted - museum.focus) *
                    (1.0f - expf(-16.0f * dt));
    /* Handing back to the automatic lens starts from here. */
    museum.lens_motor.dioptres = museum.lens_motor.target = museum.focus;
  } else {
    /* The picture itself says how far things are; a ray would only meet the
     * simple shapes that stand in for them when something is bumped into. */
    float seen[OBS_FOCUS_POINTS];
    if (!obs_post_focus_distances(seen))
      for (uint32_t i = 0; i < OBS_FOCUS_POINTS; ++i)
        seen[i] = fmaxf(hit, 0.35f);
    const float blur = 0.25f * museum.aperture *
                       fabsf(camera.projection_matrix[1][1]);
    obs_autofocus_update(&museum.lens_motor, seen, museum.restless, blur, dt);
    museum.focus = fmaxf(museum.lens_motor.dioptres, 1.0f / 200.0f);
    opening = museum.lens_motor.opening;
  }
  dofSettings.focus_distance = 1.0f / museum.focus;
  dofSettings.aperture = museum.aperture * opening;
  dofSettings.enabled = museum.focus_mode != FOCUS_OFF;
}

static void update_caption(const float eye[3], const vec3 aim, float dt) {
  int32_t best = -1;
  float best_score = 0.62f; /* roughly a 50 degree cone */
  for (size_t i = 0; i < EXHIBIT_COUNT; ++i) {
    vec3 to;
    for (int a = 0; a < 3; ++a)
      to[a] = museum.spots[i].position[a] - eye[a];
    const float distance = glm_vec3_norm(to);
    if (distance > museum.spots[i].reach + (museum.caption == (int32_t)i ? 0.5f : 0.0f))
      continue;
    const float score =
        glm_vec3_dot(to, (float *)aim) / fmaxf(distance, 0.1f) - 0.05f * distance;
    if (score > best_score) {
      best_score = score;
      best = (int32_t)i;
    }
  }
  /* Fade out before switching so titles never cross. */
  const float target = best >= 0 && best == museum.caption ? 1.0f : 0.0f;
  const float rate = target > museum.caption_alpha ? 5.0f : 9.0f;
  museum.caption_alpha += fminf(rate * dt, 1.0f) * (target - museum.caption_alpha);
  if (best != museum.caption && museum.caption_alpha < 0.05f)
    museum.caption = best;
}

static void hear_from(const float eye[3], float dt) {
  const float hall = outside_of(eye[0], eye[2], -40.0f, HALL_EAST, HALL_NORTH,
                                HALL_SOUTH);
  const float wing = outside_of(eye[0], eye[2], WING_WEST, HALL_WEST, HALL_NORTH,
                                WING_SOUTH);
  const float annex = outside_of(eye[0], eye[2], WING_WEST, HALL_EAST, ANNEX_NORTH,
                                 HALL_NORTH);
  const float force = obs_hall_roofless(eye[0], eye[2]);
  const float inside = fminf(fminf(fminf(hall, wing), annex), force);
  ObsMuseumScene heard = {.outside = smooth(-0.5f, 3.0f, inside - 0.4f),
                          .wind = museum.wind,
                          .night = museum.day.night,
                          .flame = museum.flame,
                          .embers = museum.embers};
  for (int a = 0; a < 3; ++a) {
    heard.ears.position[a] = eye[a];
    heard.ears.forward[a] = camera.front[a];
  }
  heard.ears.up[1] = 1.0f;
  obs_museum_sound_update(&heard, dt);
}

static void remember_changed(size_t mesh) {
  markMeshDirty(&context, (uint32_t)mesh);
}

void obs_museum_update(const ObsMuseumInput *input, float dt) {
  if (!museum.ready || !input)
    return;
  dt = fminf(fmaxf(dt, 0.0f), 0.1f);
  museum.clock += dt;
  g_anim_editor.time = museum.clock;
  obs_grass_advance(dt);
  obs_post_advance(dt);

  museum.yaw = fmodf(museum.yaw + input->look[0], 360.0f);
  museum.pitch = glm_clamp(museum.pitch + input->look[1], -LOOK_LIMIT, LOOK_LIMIT);
  const ObsCharacterInput walk = {
      .move = {input->move[0], input->move[1]},
      .yaw = glm_rad(museum.yaw),
      .jump = input->jump,
      .sprint = input->sprint,
      .crouch = input->crouch};
  obs_character_update(museum.visitor, &walk, dt);
  ObsCharacterView view;
  obs_character_view(museum.visitor, &view);
  if (view.feet[1] < -14.0f) { /* stepped off the plateau */
    go_home();
    obs_character_view(museum.visitor, &view);
  }

  glm_vec3_copy(view.eye, camera.position);
  camera.yaw = museum.yaw;
  camera.pitch = museum.pitch;
  camera_update(&camera);
  mat4 roll;
  glm_mat4_identity(roll);
  glm_rotate_z(roll, view.roll, roll);
  glm_mat4_mul(roll, camera.view_matrix, camera.view_matrix);
  obs_grass_set_visitor(view.feet, VISITOR_REACH);

  update_daylight(dt);
  update_stages(dt);
  update_moving_parts(dt);

  hear_from(view.eye, dt); /* first: what follows is heard from here */
  ObsCharacterEvent event;
  while (obs_character_poll_event(museum.visitor, &event)) {
    const ObsGround ground = under(view.feet);
    obs_museum_sound_character(&event, &view, &ground);
  }
  listen_for_impacts(dt);
  obs_hall_update(view.eye, camera.front, dt);

  float distance, hit[3];
  if (!physics_raycast(view.eye, camera.front, 80.0f, &distance, hit))
    distance = 80.0f;
  museum.hovered = obs_panel_pick(view.eye, camera.front, distance);
  if (input->click) {
    if (museum.hovered >= 0)
      obs_panel_press(museum.hovered);
    else if (!obs_hall_click(view.eye, camera.front))
      throw_ball(view.eye, camera.front);
  }
  obs_panel_update(museum.hovered, dt);
  obs_authored_apply(scene, remember_changed); /* after everything that writes */
  museum.hover_alpha += ((museum.hovered >= 0 || obs_hall_hint() ? 1.0f : 0.0f) - museum.hover_alpha) *
                        (1.0f - expf(-16.0f * dt));
  update_focus(input, distance, dt);
  update_caption(view.eye, camera.front, dt);
  if (museum.clock > 9.0f)
    museum.hint_alpha = fmaxf(museum.hint_alpha - dt * 0.8f, 0.0f);
}

/// Play and edit

static void link_everything(void) {
  ObsMeshLinks *links = &museum.links;
  obs_mesh_links_clear(links);
  for (size_t i = 0; i < EXHIBIT_COUNT; ++i) {
    Stage *stage = &museum.stages[i];
    const GLTFInstance *instance = instance_of((ExhibitId)i);
    stage->first_mesh = instance ? instance->mesh_start_index : SIZE_MAX;
    if (EXHIBITS[i].path && instance) {
      glm_mat4_copy(((GLTFInstance *)instance)->instance_transform, stage->left);
      (void)obs_mesh_links_add(links, scene, &stage->first_mesh);
    }
  }
  for (size_t i = 0; i < museum.body_count; ++i)
    (void)obs_mesh_links_add(links, scene, &museum.bodies[i].mesh);
  for (int i = 0; i < 21; ++i)
    (void)obs_mesh_links_add(links, scene, &museum.chart[i]);
  for (int i = 0; i < GLOWS; ++i)
    (void)obs_mesh_links_add(links, scene, &museum.glows[i]);
  for (int i = 0; i < LAMPS; ++i)
    (void)obs_mesh_links_add(links, scene, &museum.lamps[i]);
  for (int i = 0; i < BARS; ++i)
    (void)obs_mesh_links_add(links, scene, &museum.bars[i].mesh);
  (void)obs_mesh_links_add(links, scene, &museum.lab);
  (void)obs_mesh_links_add(links, scene, &museum.orbit_ball);
  (void)obs_mesh_links_add(links, scene, &museum.lantern_mesh);
  (void)obs_mesh_links_add(links, scene, &museum.stand_in);
  obs_hall_link(links);
  obs_panel_link(links);
}

static void begin_edit(void) {
  museum.home = obs_scene_buffer_current();
  museum.captured = false;
  /* What is edited is how things rest, so nothing is left half way: not the
   * button that was looked at, nor an hour that was still turning. */
  obs_panel_rest();
  obs_hall_let_go();
  obs_authored_apply(scene, remember_changed);
  if (museum.hour_mix < 1.0f) {
    museum.hour_mix = 1.0f;
    museum.day = HOURS[museum.hour];
    apply_daylight(&museum.day);
  }
  if (!obs_authored_begin(scene))
    fprintf(stderr, "[Museum] no memory to tell edits from scripts\n");
  for (int i = 0; i < 4; ++i)
    if (museum.sculpture[i] >= 0)
      museum.sculpture_left[i] = scene->sdfs[museum.sculpture[i]];
  memcpy(museum.view_left,
         (float[]){camera.fov, camera.near_plane, camera.far_plane},
         sizeof(museum.view_left));
  dofSettings.aperture = museum.aperture;
  museum.lens = dofSettings;
  museum.light_left = *CTX_LIGHTING(&context);
  dofSettings.enabled = false; /* one inspects a sharp picture */
  link_everything();
  inspector_deselect();
  /* Orbit around whatever was being looked at. */
  extern vec3 orbitPivot;
  extern float orbitDistance;
  orbitDistance = glm_clamp(1.0f / museum.focus, 0.8f, 12.0f);
  glm_vec3_copy(camera.position, orbitPivot);
  glm_vec3_muladds(camera.front, orbitDistance, orbitPivot);
}

/* An exhibit that was moved turns about its new place from now on. */
static void adopt_stage(ExhibitId id) {
  Stage *stage = &museum.stages[id];
  if (!EXHIBITS[id].path || stage->instance < 0)
    return;
  stage->instance = -1;
  for (size_t i = 0; i < scene->gltf_instance_count; ++i) {
    const GLTFInstance *g = &scene->gltf_instances[i];
    if (stage->first_mesh != museum.stand_in &&
        stage->first_mesh - g->mesh_start_index < g->mesh_count)
      stage->instance = (int32_t)i;
  }
  GLTFInstance *instance = instance_of(id);
  if (!instance) {
    (void)physics_body_destroy(stage->body);
    stage->body = NULL;
    return;
  }
  if (!memcmp(instance->instance_transform, stage->left, sizeof(mat4)))
    return;
  mat4 moved;
  glm_mat4_inv(stage->left, moved);
  glm_mat4_mul(instance->instance_transform, moved, moved);
  glm_mat4_mul(moved, stage->rest, stage->rest);
  float at[3];
  if (stage->body && physics_body_get_position(stage->body, at)) {
    glm_mat4_mulv3(moved, at, 1.0f, at);
    (void)physics_body_set_position(stage->body, at);
  }
  glm_mat4_mulv3(moved, stage->center, 1.0f, stage->center);
  glm_mat4_mulv3(moved, museum.spots[id].position, 1.0f, museum.spots[id].position);
}

/* The sculpture keeps moving, about where and as large as it was made. */
static void adopt_sculpture(int i) {
  if (museum.sculpture[i] >= (int32_t)scene->sdf_count)
    museum.sculpture[i] = -1;
  if (museum.sculpture[i] < 0)
    return;
  SdfPrimitive *p = &scene->sdfs[museum.sculpture[i]];
  SdfPrimitive *left = &museum.sculpture_left[i];
  if (memcmp(p->inverseTransform, left->inverseTransform, sizeof(mat4))) {
    mat4 now, then;
    glm_mat4_inv(p->inverseTransform, now);
    glm_mat4_inv(left->inverseTransform, then);
    for (int a = 0; a < 3; ++a)
      museum.sculpture_shift[i][a] += now[3][a] - then[3][a];
  }
  if (memcmp(p->size, left->size, sizeof(p->size)))
    glm_vec4_copy(p->size, museum.sculpture_size[i]);
  if (p->roughness != left->roughness)
    museum.sculpture_rough[i] = fmaxf(p->roughness, 0.001f);
  if (p->smoothness != left->smoothness)
    museum.melt = p->smoothness;
}

static void end_edit(void) {
  if (museum.home && museum.home != obs_scene_buffer_current())
    (void)obs_editor_frame_set_buffer(obs_editor_frame_current(), museum.home);
  (void)obs_mesh_links_resolve(&museum.links, scene, museum.stand_in);
  if (museum.stand_in >= scene->meshes.count)
    museum.stand_in = 0;
  for (size_t i = 0; i < EXHIBIT_COUNT; ++i)
    adopt_stage((ExhibitId)i);
  for (int i = 0; i < 4; ++i)
    adopt_sculpture(i);
  (void)obs_authored_end(scene);
  museum.lab_roughness = scene->meshes.items[museum.lab].roughnessFactor;
  for (size_t i = 0; i < museum.body_count; ++i)
    museum.bodies[i].moving = false;

  /* Lights set by hand replace the hour on show, until another is chosen. */
  const LightingData *now = CTX_LIGHTING(&context);
  if (memcmp(&now->sun, &museum.light_left.sun, sizeof(now->sun)) ||
      memcmp(now->skyShade, museum.light_left.skyShade, sizeof(now->skyShade))) {
    memcpy(museum.day.sun, now->sun.direction, sizeof(museum.day.sun));
    memcpy(museum.day.color, now->sun.color, sizeof(museum.day.color));
    memcpy(museum.day.shade, now->skyShade, sizeof(museum.day.shade));
    museum.hour_mix = 1.0f;
  }
  memcpy(museum.day.haze, postSettings.haze, sizeof(museum.day.haze));
  museum.day.look[0] = postSettings.exposure;
  museum.day.look[1] = postSettings.shafts;
  museum.day.look[2] = postSettings.air_density;
  museum.day.look[3] = postSettings.haze_density;
  const ObsAir air = obs_spatial_air();
  museum.day.degrees = air.temperature;
  museum.day.damp = air.humidity;

  if (dofSettings.focus_distance != museum.lens.focus_distance) {
    museum.focus_mode = FOCUS_MANUAL;
    museum.focus_wanted = glm_clamp(dofSettings.focus_distance, 0.2f, 60.0f);
  } else if (dofSettings.enabled && museum.focus_mode == FOCUS_OFF) {
    museum.focus_mode = FOCUS_AUTO;
  }
  museum.lens = dofSettings;
  museum.aperture = dofSettings.aperture;
  dofSettings.enabled = museum.focus_mode != FOCUS_OFF;
  const float view[3] = {camera.fov, camera.near_plane, camera.far_plane};
  for (int i = 0; i < 3; ++i)
    if (view[i] != museum.view_left[i])
      museum.view[i] = view[i];
  see_with(museum.view);
  museum.capture = true;
  museum.escape_held = true; /* the key that brought us here is still down */
  museum.click_held = true;
  museum.wheel = 0.0;
}

void obs_museum_play(bool playing) {
  if (!museum.ready)
    return;
  if (!playing)
    begin_edit();
  else if (museum.home)
    end_edit();
}

static void draw_lettering(void);

void obs_museum_edit_update(float dt) {
  if (!museum.ready || scene != obs_scene_buffer_scene(museum.home))
    return;
  dt = glm_clamp(dt, 0.0f, 0.1f);
  obs_grass_advance(dt);
  obs_post_advance(dt);
  hear_from(camera.position, dt);
  draw_lettering();
}

int obs_museum_button_count(void) { return obs_panel_count(); }

const char *obs_museum_button_label(int index) {
  const ObsPanelButton *b = obs_panel_button(index);
  return b ? b->label : NULL;
}

void obs_museum_press(int index) { obs_panel_press(index); }

/// Interface

/* Glyphs are rasterised at their final size, so draw them one to one. */
static void centered(Font *font, const char *string, float y, float alpha) {
  const float x = ((float)context.drawExtent.width -
                   measure_text_width(font, string, 1.0f)) / 2;
  text_with_size(font, string, roundf(x), roundf(y),
                 (Color){1.0f, 1.0f, 1.0f, alpha}, (float)font->ascent);
}

static void pill(float x, float y, float w, float h, float corner, float alpha) {
  const Color shade = {0.04f, 0.04f, 0.045f, alpha};
  exQuad2D((vec2){x, y}, (vec2){w, h}, (vec4){corner, corner, corner, corner}, 0.0f,
           shade, shade);
}

static void draw_reticle(float width, float height, float unit) {
  const float a = museum.hover_alpha;
  const float r = (2.0f + 9.0f * a) * unit;
  const Color ring = {1.0f, 1.0f, 1.0f, 0.55f + 0.4f * a};
  const Color fill = {1.0f, 1.0f, 1.0f, 0.55f * (1.0f - a)};
  exQuad2D((vec2){width / 2 - r, height / 2 - r}, (vec2){2 * r, 2 * r},
           (vec4){r, r, r, r}, 1.8f * unit * a, ring, fill);
  const ObsPanelButton *b = obs_panel_button(museum.hovered);
  const char *label = b ? b->label : obs_hall_hint();
  if (!label || a < 0.05f)
    return;
  const float w = measure_text_width(museum.note_font, label, 1.0f);
  const float h = 34.0f * unit, y = height / 2 - 58.0f * unit;
  pill((width - w) / 2 - 16.0f * unit, y, w + 32.0f * unit, h, h / 2, 0.72f * a);
  centered(museum.note_font, label, y + 11.0f * unit, a);
}

/* A focus ring laid flat: near on the left, far on the right. */
static void draw_focus(float width, float height, float unit) {
  const float alpha = fminf(museum.focus_shown / 0.4f, 1.0f);
  if (alpha <= 0.02f)
    return;
  char line[64];
  const float metres = 1.0f / museum.focus;
  if (museum.focus_mode == FOCUS_OFF)
    snprintf(line, sizeof(line), "Everything in focus");
  else
    snprintf(line, sizeof(line), "%s  %.*f m   f/%.1f",
             museum.focus_mode == FOCUS_MANUAL ? "Focus" : "Autofocus",
             metres < 10.0f ? 1 : 0, (double)metres,
             (double)(0.05f / museum.aperture));
  const float w = 300.0f * unit, x = (width - w) / 2, y = height * 0.80f;
  pill(x - 22.0f * unit, y - 18.0f * unit, w + 44.0f * unit, 62.0f * unit,
       10.0f * unit, 0.62f * alpha);
  centered(museum.note_font, line, y + 18.0f * unit, alpha);
  const float at = glm_clamp(logf(metres / 0.2f) / logf(300.0f), 0.0f, 1.0f);
  const Color track = {1.0f, 1.0f, 1.0f, 0.25f * alpha};
  const Color knob = {1.0f, 0.42f, 0.16f, alpha};
  const float thin = 2.0f * unit, r = 5.0f * unit;
  exQuad2D((vec2){x, y}, (vec2){w, thin}, (vec4){0, 0, 0, 0}, 0.0f, track, track);
  if (museum.focus_mode != FOCUS_OFF)
    exQuad2D((vec2){x + at * w - r, y + thin / 2 - r}, (vec2){2 * r, 2 * r},
             (vec4){r, r, r, r}, 0.0f, knob, knob);
}

/* On the partitions, facing whoever walks in. */
static void draw_lettering(void) {
  if (museum.wall_font) {
    const float metre = (float)museum.wall_font->height / (float)museum.wall_font->ascent;
    const Color ink = {0.10f, 0.10f, 0.11f, 1.0f};
    text3D(museum.wall_font, "obsidian", (vec3){-3.2f, 2.35f, -8.985f}, 0.62f * metre, ink);
    text3D(museum.wall_font, "motion", (vec3){1.6f, 2.35f, -18.585f}, 0.40f * metre, ink);
    text3D(museum.wall_font, "sound", (vec3){-16.4f, 3.12f, -18.585f}, 0.40f * metre, ink);
    text3D(museum.wall_font, "objects", (vec3){-7.4f, 2.7f, -44.985f}, 0.40f * metre, ink);
    text3D(museum.wall_font, "workshop", (vec3){-16.6f, 2.9f, -44.985f}, 0.40f * metre, ink);
    text3D(museum.wall_font, "matter", (vec3){-14.6f, 2.7f, -27.985f}, 0.40f * metre, ink);
    text3D(museum.wall_font, "force", (vec3){-18.6f, 4.55f, 1.315f}, 1.7f * metre, ink);
    float at[3];
    const char *sign = obs_hall_sign(at);
    const float size = 0.10f * metre;
    text3D(museum.wall_font, sign, (vec3){at[0], at[1], at[2]}, size,
           (Color){1.0f, 0.62f, 0.18f, 1.0f});
  }
}

void obs_museum_draw(void) {
  if (!museum.ready || !museum.title_font || !museum.note_font)
    return;
  draw_lettering();
  const float width = (float)context.drawExtent.width;
  const float height = (float)context.drawExtent.height;
  const float unit = fmaxf(height / 1080.0f, 0.6f);
  draw_reticle(width, height, unit);
  draw_focus(width, height, unit);

  const char *title = NULL, *note = NULL;
  float alpha = 0.0f;
  if (museum.hint_alpha > 0.02f) {
    title = "Obsidian";
    note = "WASD walk    Shift run    Space jump    C crouch    "
           "Click press, pick up or throw    Scroll focus    F autofocus    Esc edit";
    alpha = museum.hint_alpha;
  } else if (museum.caption >= 0 && museum.caption_alpha > 0.02f) {
    title = EXHIBITS[museum.caption].title;
    note = EXHIBITS[museum.caption].note;
    alpha = museum.caption_alpha;
  }
  if (!title)
    return;
  const float text_width = fmaxf(measure_text_width(museum.title_font, title, 1.0f),
                                 measure_text_width(museum.note_font, note, 1.0f));
  const float pad = 26.0f * unit, base = 54.0f * unit;
  pill((width - text_width) / 2 - pad, base, text_width + 2 * pad, 86.0f * unit,
       10.0f * unit, 0.62f * alpha);
  centered(museum.title_font, title, base + 48.0f * unit, alpha);
  centered(museum.note_font, note, base + 22.0f * unit, 0.78f * alpha);
}

/// Export

/* What the web edition may move or light by itself; "static" for the rest. */
static void role_of(size_t mesh, char *out, size_t size) {
  snprintf(out, size, "static");
#define ROLE(name, list, count)                                                \
  for (int i = 0; i < (int)(count); ++i)                                       \
    if (mesh == (list)[i])                                                     \
      snprintf(out, size, name "%d", i);
  ROLE("lamp", museum.lamps, LAMPS)
  ROLE("glow", museum.glows, GLOWS)
  ROLE("chart", museum.chart, 21)
#undef ROLE
  for (int i = 0; i < BARS; ++i)
    if (mesh == museum.bars[i].mesh)
      snprintf(out, size, "bar%d", i);
  if (mesh == museum.lab)
    snprintf(out, size, "lab");
  if (mesh == museum.orbit_ball)
    snprintf(out, size, "orbit");
  for (size_t i = 0; i < museum.body_count; ++i)
    if (mesh == museum.bodies[i].mesh)
      snprintf(out, size, "body%zu", i);
  const Mesh *m = &scene->meshes.items[mesh];
  for (int i = 0; i < obs_panel_count(); ++i) {
    vec3 at;
    obs_panel_position(i, at);
    if (glm_vec3_distance(at, (float *)m->model[3]) < 0.004f)
      snprintf(out, size, "cap%d", i);
  }
}

static bool export_meshes(FILE *json, FILE *geometry) {
  bool first = true;
  uint64_t at = 0;
  fputs("\"meshes\":[", json);
  for (size_t i = 0; i < scene->meshes.count; ++i) {
    const Mesh *m = &scene->meshes.items[i];
    bool imported = !m->visible || !m->vertexCount || !m->indexCount;
    for (size_t g = 0; g < scene->gltf_instance_count; ++g)
      imported |= i >= scene->gltf_instances[g].mesh_start_index &&
                  i < scene->gltf_instances[g].mesh_start_index +
                          scene->gltf_instances[g].mesh_count;
    if (imported)
      continue;
    Vertex *v = malloc(m->vertexCount * sizeof(*v));
    uint32_t *index = malloc(m->indexCount * sizeof(*index));
    bool ok = v && index &&
              megaBufferReadbackRange(&context, context.megaVertexBuffer,
                                      (VkDeviceSize)m->megaBaseVertex * sizeof(*v),
                                      m->vertexCount * sizeof(*v), v) &&
              megaBufferReadbackRange(&context, context.megaIndexBuffer,
                                      (VkDeviceSize)m->megaBaseIndex * sizeof(*index),
                                      m->indexCount * sizeof(*index), index);
    for (uint32_t k = 0; ok && k < m->vertexCount; ++k)
      ok = fwrite(v[k].pos, 4, 3, geometry) == 3 &&
           fwrite(v[k].normal, 4, 3, geometry) == 3 &&
           fwrite(v[k].texCoord, 4, 2, geometry) == 2;
    ok = ok && fwrite(index, 4, m->indexCount, geometry) == m->indexCount;
    free(v);
    free(index);
    if (!ok)
      return false;
    char role[24];
    role_of(i, role, sizeof(role));
    fprintf(json, "%s\n{\"role\":\"%s\",\"at\":%llu,\"vertices\":%u,\"indices\":%u,"
            "\"finish\":%d,\"color\":[%g,%g,%g],\"rough\":%g,\"metal\":%g,\"matrix\":[",
            first ? "" : ",", role, (unsigned long long)at, m->vertexCount,
            m->indexCount, (int)obs_build_finish_of(m), (double)m->baseColorFactor[0],
            (double)m->baseColorFactor[1], (double)m->baseColorFactor[2],
            (double)m->roughnessFactor, (double)m->metallicFactor);
    for (int k = 0; k < 16; ++k)
      fprintf(json, "%s%g", k ? "," : "", (double)m->model[k / 4][k % 4]);
    fputs("]}", json);
    at += m->vertexCount * 32ull + m->indexCount * 4ull;
    first = false;
  }
  fputs("],\n", json);
  return true;
}

static const char *action_of(void (*press)(int)) {
  static const struct { void (*press)(int); const char *name; } names[] = {
      {press_palette, "palette"}, {press_spin, "spin"},     {press_strip, "strip"},
      {press_variant, "variant"}, {press_lens, "lens"},     {press_hour, "hour"},
      {press_dispersion, "dispersion"}, {press_softness, "softness"},
      {press_ior, "ior"},         {press_clip, "clip"},     {press_pace, "pace"},
      {press_crates, "crates"},   {press_listen, "listen"}, {press_bars, "bars"},
      {press_bar, "bar"},         {press_tune, "tune"},     {press_sound, "sound"},
      {press_glow, "glow"},       {press_lab, "lab"},       {press_domino, "domino"},
      {press_music, "music"},     {press_tap, "tap"},       {press_shutter, "shutter"},
      {press_filament, "filament"}, {press_door, "door"},   {press_coals, "coals"},
      {obs_hall_arena, "arena"}, {obs_hall_bottle, "bottle"},
      {obs_hall_sample, "sample"}, {obs_hall_weight, "weight"}, {press_wind, "wind"},       {press_lamp, "lamp"},     {press_sculpture, "sculpture"}};
  for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
    if (names[i].press == press)
      return names[i].name;
  return "";
}

bool obs_museum_export(const char *dir) {
  char path[1024];
  snprintf(path, sizeof(path), "%s/museum.json", dir);
  FILE *json = museum.ready ? fopen(path, "w") : NULL;
  snprintf(path, sizeof(path), "%s/geometry.bin", dir);
  FILE *geometry = json ? fopen(path, "wb") : NULL;
  if (!geometry) {
    if (json)
      fclose(json);
    return false;
  }
  fputs("{\n", json);
  bool ok = obs_build_export(json, dir) && export_meshes(json, geometry);
  fputs("\"exhibits\":[", json);
  for (int i = 0; i < EXHIBIT_COUNT; ++i) {
    const Exhibit *e = &EXHIBITS[i];
    const Stage *s = &museum.stages[i];
    fprintf(json, "%s\n{\"id\":%d,\"title\":\"%s\",\"note\":\"%s\",\"path\":\"%s\","
            "\"spot\":[%g,%g,%g],\"solid\":%s,\"matrix\":[", i ? "," : "", i, e->title,
            e->note, e->path ? e->path : "", (double)museum.spots[i].position[0],
            (double)museum.spots[i].position[1], (double)museum.spots[i].position[2],
            s->body ? "true" : "false");
    for (int k = 0; k < 16; ++k)
      fprintf(json, "%s%g", k ? "," : "", (double)s->rest[k / 4][k % 4]);
    fputs("]}", json);
  }
  fputs("],\n\"buttons\":[", json);
  for (int i = 0; i < obs_panel_count(); ++i) {
    const ObsPanelButton *b = obs_panel_button(i);
    float at[3];
    obs_panel_position(i, at);
    fprintf(json, "%s\n[\"%s\",\"%s\",%d,%g,%g,%g]", i ? "," : "", b->label,
            action_of(b->press), b->argument, (double)at[0], (double)at[1],
            (double)at[2]);
  }
  fputs("],\n\"hours\":[", json);
  for (int i = 0; i < 4; ++i) {
    const struct Daylight *d = &HOURS[i];
    fprintf(json, "%s\n{\"sun\":[%g,%g,%g],\"color\":[%g,%g,%g,%g],\"shade\":[%g,%g,%g],"
            "\"haze\":[%g,%g,%g],\"look\":[%g,%g,%g,%g],\"night\":%g}",
            i ? "," : "", (double)d->sun[0], (double)d->sun[1], (double)d->sun[2],
            (double)d->color[0], (double)d->color[1], (double)d->color[2],
            (double)d->color[3], (double)d->shade[0], (double)d->shade[1],
            (double)d->shade[2], (double)d->haze[0], (double)d->haze[1],
            (double)d->haze[2], (double)d->look[0], (double)d->look[1], (double)d->look[2],
            (double)d->look[3], (double)d->night);
  }
  const ObsPostSettings *p = &postSettings;
  fprintf(json, "],\n\"look\":{\"ambient\":%g,\"saturation\":%g,\"bloom\":%g,\"vignette\":%g,"
          "\"grain\":%g,\"occlusion\":%g,\"aperture\":%g,\"max_blur\":%g,\"fov\":%g,"
          "\"softness\":[%g,%g,%g]},\n\"grass\":{\"height\":%g,\"width\":%g,\"wind\":[%g,%g],\"reach\":%g",
          (double)CTX_LIGHTING(&context)->ambientIntensity, (double)p->saturation,
          (double)p->bloom, (double)p->vignette, (double)p->grain, (double)p->occlusion,
          (double)museum.aperture, (double)dofSettings.max_blur, (double)camera.fov,
          (double)SOFTNESS[0], (double)SOFTNESS[1], (double)SOFTNESS[2], (double)BLADE_HEIGHT,
          (double)BLADE_WIDTH, (double)WIND_WAY[0], (double)WIND_WAY[1], (double)VISITOR_REACH);
  fprintf(json, "},\n\"field\":{\"west\":%g,\"north\":%g,\"cell\":%g,\"nx\":%u,\"nz\":%u}\n}\n",
          (double)FIELD_WEST, (double)FIELD_NORTH, (double)FIELD_CELL, FIELD_NX, FIELD_NZ);
  snprintf(path, sizeof(path), "%s/field.f32", dir);
  FILE *field = fopen(path, "wb");
  for (uint32_t i = 0; field && i < FIELD_NX * FIELD_NZ; ++i) {
    const float x = FIELD_WEST + (float)(i % FIELD_NX) * FIELD_CELL;
    const float z = FIELD_NORTH + (float)(i / FIELD_NX) * FIELD_CELL;
    const float pair[2] = {ground_height(x, z), grass_cover(x, z)};
    ok &= fwrite(pair, sizeof(pair), 1, field) == 1;
  }
  ok = field && fclose(field) == 0 && ok;
  ok = fclose(geometry) == 0 && ok;
  return fclose(json) == 0 && ok;
}
