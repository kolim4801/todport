/* SPDX-License-Identifier: GPL-3.0-or-later */
/* test_components -- L0-1 skeleton gate: the src/ tree must mirror
 * ARCHITECTURE.md exactly. Verifies the component registry (order + count +
 * NULL terminator), that every component library links and answers its id,
 * and that the version string is an x.y.z triplet. Fails when a component is
 * added or removed without updating core.c, CMakeLists.txt and
 * ARCHITECTURE.md together. */
#include <stdio.h>
#include <string.h>

#include "core/core.h"
#include "platform/platform.h"
#include "vfs/vfs.h"
#include "fmt/fmt.h"
#include "sim/sim.h"
#include "ai/ai.h"
#include "input/input.h"
#include "ui/ui.h"
#include "render/render.h"
#include "audio/audio.h"

#define CHECK(cond) do { \
    if (!(cond)) { \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      return 1; \
    } \
  } while (0)

int main(void)
{
  static const char *const arch[] = {
    "core", "platform", "vfs", "fmt", "sim", "ai",
    "input", "ui", "render", "audio",
  };
  const size_t n = sizeof arch / sizeof arch[0];
  const char *const *got = tod_components();
  size_t i;

  CHECK(tod_component_count() == n);
  for (i = 0; i < n; i++)
    CHECK(got[i] && strcmp(got[i], arch[i]) == 0);
  CHECK(got[n] == NULL); /* NULL-terminated registry */

  CHECK(strcmp(tod_core_component(), "core") == 0);
  CHECK(strcmp(tod_platform_component(), "platform") == 0);
  CHECK(strcmp(tod_vfs_component(), "vfs") == 0);
  CHECK(strcmp(tod_fmt_component(), "fmt") == 0);
  CHECK(strcmp(tod_sim_component(), "sim") == 0);
  CHECK(strcmp(tod_ai_component(), "ai") == 0);
  CHECK(strcmp(tod_input_component(), "input") == 0);
  CHECK(strcmp(tod_ui_component(), "ui") == 0);
  CHECK(strcmp(tod_render_component(), "render") == 0);
  CHECK(strcmp(tod_audio_component(), "audio") == 0);

  { /* version is a digits.digits.digits triplet */
    int a, b, c;
    CHECK(sscanf(tod_version(), "%d.%d.%d", &a, &b, &c) == 3);
    CHECK(a >= 0 && b >= 0 && c >= 0);
  }
  return 0;
}
