/// physics_internal — Jolt access for sibling files of the physics subsystem
#pragma once
#include "joltc.h"

/* NULL until physics_init() succeeds. Borrowed; never destroy it. */
JPH_PhysicsSystem *physics_internal_system(void);

#define OBS_PHYSICS_LAYER_STATIC ((JPH_ObjectLayer)0)
#define OBS_PHYSICS_LAYER_MOVING ((JPH_ObjectLayer)1)
