#include "../../src/editor/modeline_format.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  const ObsModelineMetrics metrics = {
      .name = "Scene A",
      .path = "/tmp/scene-a.glb",
      .asset_status = "Ready",
      .mesh_count = 3,
      .triangle_count = 42,
      .instance_count = 2,
      .selected_mesh = 1,
      .fps = 59.4f,
  };
  const char *format =
      "%% %b (%f) m=%m t=%t i=%i fps=%fps sel=%v file=%p state=%s %-4 %x";
  char output[256];
  ObsModelineSpan spans[8];
  size_t span_count = 0;
  assert(obs_modeline_format(format, &metrics, output, sizeof(output), spans, 8,
                             &span_count));
  assert(strcmp(output, "% Scene A (scene-a.glb) m=3 t=42 i=2 fps=59 sel=1 "
                        "file=scene-a.glb state=Ready ---- %x") == 0);
  assert(span_count == 7);
  const char *fps = strstr(output, "fps=59");
  assert(fps);
  assert(spans[4].style == OBS_MODELINE_SPAN_FPS);
  assert(spans[4].start == (size_t)(fps + 4 - output));
  assert(spans[4].end == spans[4].start + 2);
  assert(spans[0].style == OBS_MODELINE_SPAN_ACCENT);
  assert(spans[1].style == OBS_MODELINE_SPAN_COUNT);
  assert(spans[2].style == OBS_MODELINE_SPAN_COUNT);
  assert(spans[3].style == OBS_MODELINE_SPAN_COUNT);
  assert(spans[5].style == OBS_MODELINE_SPAN_COUNT);
  assert(spans[6].style == OBS_MODELINE_SPAN_SUCCESS);

  ObsModelineMetrics failed = metrics;
  failed.asset_failed = true;
  failed.asset_status = "Failed";
  assert(obs_modeline_format("%s", &failed, output, sizeof(output), spans, 4,
                             &span_count));
  assert(strcmp(output, "Failed") == 0);
  assert(span_count == 1);
  assert(spans[0].style == OBS_MODELINE_SPAN_ERROR);
  assert(spans[0].start == 0 && spans[0].end == 6);

  ObsModelineMetrics loading = metrics;
  loading.asset_status = "Loading";
  loading.asset_loading = true;
  assert(obs_modeline_format("%s", &loading, output, sizeof(output), spans, 8,
                             &span_count));
  assert(span_count == 1 && spans[0].style == OBS_MODELINE_SPAN_WARNING);

  char truncated[5];
  assert(obs_modeline_format("%b", &metrics, truncated, sizeof(truncated), NULL,
                             0, &span_count));
  assert(strcmp(truncated, "Scen") == 0);
  puts("Scene modeline format directives, semantic spans and bounds PASS");
  return 0;
}
