/// field — a world as one ordered list of shapes that melt into, cut and stain each other
#pragma once
#include <stdbool.h>
#include <stdint.h>

/// Edits

/* The first three agree with SDF_TYPE_* of a scene. Metres, in their own frame. */
typedef enum {
    OBS_EDIT_BALL,     /* radius */
    OBS_EDIT_BOX,      /* half extents, rounding */
    OBS_EDIT_TERRAIN,  /* scale, gain, lacunarity, height: a height field of octaves */
    OBS_EDIT_CAPSULE,  /* radius, half length along y */
    OBS_EDIT_RING,     /* radius, thickness, around y */
    OBS_EDIT_CYLINDER, /* radius, half height, rounding */
    OBS_EDIT_LAND,     /* scale, height and size of lumps: hills of the same octaves, and on
                          them octaves of balls in all three directions */
    OBS_EDIT_THINGS,   /* radius of the place, spacing, size, share of balls: on the land below */
    OBS_EDIT_KINDS
} ObsEditKind;

/* The first three agree with SDF_OP_*. */
typedef enum { OBS_EDIT_ADD, OBS_EDIT_MELT, OBS_EDIT_CUT, OBS_EDIT_STAIN } ObsEditOp;

enum { OBS_EDIT_LIVE = 1 }; /* a body of its own: not part of what others collide with */

/* As the GPU reads it, 112 bytes. */
typedef struct {
    float row[3][4]; /* world to own frame, without scale */
    float size[4];
    float color[3], rough;
    float glow[3], metal; /* of things, the colour of the balls */
    float soft;           /* metres over which it blends */
    float scale;          /* own metres to metres of the world */
    uint32_t kind;
    uint32_t op; /* 0..7 operation, 8..15 octaves, 16..23 flags */
} ObsEdit;
_Static_assert(sizeof(ObsEdit) == 112, "agrees with field.glsl");

/* A plain edit, upright and of its own size. */
ObsEdit obs_edit(ObsEditKind kind, ObsEditOp op, const float at[3], const float size[4],
                 const float color[3], float soft);
/* Turned by a quaternion xyzw. */
void obs_edit_place(ObsEdit *edit, const float at[3], const float turn[4]);
void obs_edit_where(const ObsEdit *edit, float at[3]);
/* Everything it can touch; false when that is everywhere. */
bool obs_edit_bounds(const ObsEdit *edit, float low[3], float high[3]);

/// Field

#define OBS_FIELD_SLOTS 4096
#define OBS_FIELD_NEAR 96 /* edits that may meet in one place */

typedef struct { float low[3]; int32_t left; float high[3]; int32_t right; } ObsFieldNode; /* leaf: left = -1 - slot */
typedef struct { float low[3], high[3]; } ObsFieldBox;
typedef struct { float d, color[3], rough, glow[3], metal; int32_t slot; } ObsFieldAt;
typedef struct ObsField ObsField;

ObsField *obs_field_open(void);
void obs_field_close(ObsField *field);
/* Slots are in the order in which edits apply. NULL takes one out. */
void obs_field_set(ObsField *field, uint32_t slot, const ObsEdit *edit);
const ObsEdit *obs_field_get(const ObsField *field, uint32_t slot);
uint32_t obs_field_count(const ObsField *field);

/* Which places changed since `cursor`, which moves on. When too much happened
 * to remember, `everything` is set instead. */
uint32_t obs_field_changes(const ObsField *field, uint64_t *cursor, ObsFieldBox *boxes, uint32_t most, bool *everything);

/* The bounding boxes as a tree, for the GPU: nodes from `root`, -1 for none.
 * `wide` are the slots without bounds. `version` says when to send it again. */
typedef struct {
    const ObsFieldNode *nodes;
    uint32_t node_count;
    int32_t root;
    uint32_t wide[8], wide_count;
    const ObsEdit *edits;
    uint32_t slots; /* as many as are in use, with gaps */
    uint64_t version;
} ObsFieldView;
void obs_field_view(const ObsField *field, ObsFieldView *view);
int obs_field_depth(const ObsField *field); /* of the tree */

/// Asking

/* The slots that can touch a box, in order. */
uint32_t obs_field_gather(const ObsField *field, const float low[3], const float high[3], bool live, uint32_t *slots, uint32_t most);
/* Distance and material from those. Detail finer than `fine` metres is left out. */
void obs_field_eval(const ObsEdit *const *edits, const uint32_t *slots, uint32_t count, const float p[3], float fine, ObsFieldAt *at);
/* The same for a single point; true distances up to `reach`. */
void obs_field_at(const ObsField *field, const float p[3], float reach, ObsFieldAt *at);
bool obs_field_ray(const ObsField *field, const float from[3], const float way[3], float most, bool live, float *distance, float normal[3], ObsFieldAt *at);
/* Height of the bare land, before anything was done to it. */
float obs_field_land(const ObsEdit *land, float x, float z);

/// Bodies' surface

/* A coarse mesh of the zero level, by surface nets: `cells` cells of `cell`
 * metres each way. Neighbouring pieces fit. Free both arrays. */
typedef struct { float (*points)[3]; uint32_t *indices; uint32_t point_count, index_count; } ObsFieldMesh;
bool obs_field_mesh(const ObsEdit *const *edits, const uint32_t *slots, uint32_t count, const float origin[3], float cell, int cells, ObsFieldMesh *mesh);
