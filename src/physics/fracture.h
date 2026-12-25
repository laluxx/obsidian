/// fracture — a closed mesh cut into the pieces it would break into
#pragma once
#include "renderer.h"
#include <stdbool.h>
#include <stdint.h>

/// Public interface

typedef struct {
  Vertex *vertices; /* three for each triangle, around `centre` */
  uint32_t count;
  float centre[3];  /* of mass, in the space of the whole */
  float volume;
  float low[3], high[3];
} ObsPiece;

/* Cuts along the planes half way between `sites` seeds strewn over the mesh,
 * more of them in some places than in others, so that few pieces are big and
 * many small. Cuts are closed with new faces: the pieces of something hollow
 * are as hollow. `stretch` above 1 makes them longer along axis `grain`, like
 * splinters. Same seed, same pieces. Returns how many are in `pieces`, which
 * takes `sites`; 0 when out of memory. */
uint32_t obs_fracture(const Vertex *vertices, uint32_t vertex_count,
                      const uint32_t *indices, uint32_t index_count,
                      uint32_t sites, int grain, float stretch, uint32_t seed,
                      ObsPiece *pieces);
void obs_fracture_free(ObsPiece *pieces, uint32_t count);
/* What is enclosed; negative when its faces look inward. */
float obs_fracture_volume(const Vertex *corners, uint32_t count);
